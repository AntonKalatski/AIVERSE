#pragma once
// Local reviewed feedback archive, separate from simulation/replay authority.
// No unredacted input, caller paths, automatic export or remote approval.
#include "engine/pack/Sha256.h"
#include "engine/platform/StagedWrite.h"
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::studio {
class StudioMarkupHistory {
public:
    static constexpr std::size_t MaxText=256u*1024u,MaxPng=8u*1024u*1024u,
        MaxRecords=32,MaxBytes=64u*1024u*1024u,HeaderBytes=17,PairHeaderBytes=21;
    static constexpr std::size_t MaxRecordBytes=PairHeaderBytes+MaxText+2*MaxPng;
    struct Record {std::string surface,text,png;std::string finalPng{};};
    struct Entry {std::string id,surface,summary;bool comparison=false;};
    explicit StudioMarkupHistory(std::filesystem::path dir):dir_(std::move(dir)){}
    static std::string digest(std::string_view data) {
        const auto d=pack::sha256(data.data(),data.size());
        return pack::toHex(d.data(),d.size());
    }
    static bool validId(std::string_view id) noexcept {
        return id.size()==64&&id.find_first_not_of("0123456789abcdef")==std::string_view::npos;
    }
    static std::string encode(const Record& record) {
        if((record.surface!="game"&&record.surface!="scene")||record.text.empty()||
           record.text.size()>MaxText||record.text.find('\0')!=std::string::npos||
           !validPng(record.png)||(!record.finalPng.empty()&&
               (record.surface!="game"||!validPng(record.finalPng))))
            throw std::runtime_error("Invalid reviewed MARKUP record");
        // Preserve the exact encoding and content ID of all single-image records.
        std::string bytes=record.finalPng.empty()?"AIVMARK1":"AIVMARK2";
        bytes+=record.surface=="game"?'G':'S';
        put(bytes,static_cast<std::uint32_t>(record.text.size()));
        put(bytes,static_cast<std::uint32_t>(record.png.size()));
        if(!record.finalPng.empty())put(bytes,static_cast<std::uint32_t>(record.finalPng.size()));
        bytes+=record.text;bytes+=record.png;bytes+=record.finalPng;
        return bytes;
    }
    static Record decode(std::string_view bytes) {
        if(bytes.size()<HeaderBytes||(bytes[8]!='G'&&bytes[8]!='S'))
            throw std::runtime_error("Unsupported MARKUP record");
        const bool pair=bytes.substr(0,8)=="AIVMARK2";
        if(!pair&&bytes.substr(0,8)!="AIVMARK1")throw std::runtime_error("Unsupported MARKUP record");
        const auto header=pair?PairHeaderBytes:HeaderBytes;
        if(bytes.size()<header||(pair&&bytes[8]!='G'))throw std::runtime_error("Invalid MARKUP pair header");
        const auto t=get(bytes,9),p=get(bytes,13),f=pair?get(bytes,17):0u;
        if(!t||t>MaxText||p>MaxPng||f>MaxPng||(pair&&!f)||bytes.size()!=header+std::size_t(t)+p+f)
            throw std::runtime_error("Invalid MARKUP record lengths");
        Record record{bytes[8]=='G'?"game":"scene",std::string(bytes.substr(header,t)),
            std::string(bytes.substr(header+t,p)),std::string(bytes.substr(header+t+p,f))};
        if(record.text.find('\0')!=std::string::npos||!validPng(record.png)||(pair&&!validPng(record.finalPng)))
            throw std::runtime_error("Invalid MARKUP record data");
        return record;
    }
    std::string save(const Record& record) {
        const auto bytes=encode(record);
        const auto id=digest(bytes);
        auto files=inventory();
        std::size_t total=0;
        for(const auto& file:files) {
            if(file.id==id){(void)load(id);return id;}
            total+=file.size;
        }
        if(files.size()>=MaxRecords||bytes.size()>MaxBytes-total)
            throw std::runtime_error("MARKUP history is full; delete an older record");
        platform::stagedWrite(dir_,id+".mark",id+".pending",bytes,"MARKUP history");
        return id;
    }
    Record load(const std::string& id)const {
        if(!validId(id)||!platform::plainDirectory(dir_))
            throw std::runtime_error("Invalid MARKUP history ID or folder");
        const auto path=dir_/(id+".mark");
        std::error_code ec;
        const auto status=std::filesystem::symlink_status(path,ec);
        if(ec||!std::filesystem::is_regular_file(status)||std::filesystem::is_symlink(status))
            throw std::runtime_error("MARKUP record unavailable");
        const auto size=std::filesystem::file_size(path,ec);
        if(ec||size<HeaderBytes||size>MaxRecordBytes)
            throw std::runtime_error("Invalid MARKUP record size");
        std::ifstream in(path,std::ios::binary);
        std::string bytes(static_cast<std::size_t>(size),'\0');
        if(!in.read(bytes.data(),static_cast<std::streamsize>(bytes.size()))||
           in.peek()!=std::char_traits<char>::eof()||in.bad()||digest(bytes)!=id)
            throw std::runtime_error("MARKUP record integrity check failed");
        return decode(bytes);
    }
    std::vector<Entry> list()const {
        auto files=inventory();
        std::sort(files.begin(),files.end(),[](const File& a,const File& b){
            return a.time!=b.time?a.time>b.time:a.id<b.id;
        });
        std::vector<Entry> result;
        for(const auto& file:files) {
            // Corrupt records are visible, but never opened as trusted content.
            try {
                auto record=load(file.id);
                result.push_back({file.id,record.surface,summary(record.text),!record.finalPng.empty()});
            }catch(...){result.push_back({file.id,"invalid","Record unavailable or damaged"});}
        }
        return result;
    }
    void erase(const std::string& id) {
        if(!validId(id)||!platform::plainDirectory(dir_))
            throw std::runtime_error("Invalid MARKUP history ID or folder");
        const auto path=dir_/(id+".mark");
        std::error_code ec;
        const auto status=std::filesystem::symlink_status(path,ec);
        if(ec||!std::filesystem::is_regular_file(status)||std::filesystem::is_symlink(status)||
           !std::filesystem::remove(path,ec)||ec)
            throw std::runtime_error("Cannot delete MARKUP record");
    }
private:
    struct File {std::string id;std::size_t size;std::filesystem::file_time_type time;};
    std::filesystem::path dir_;
    static void put(std::string& out,std::uint32_t n) {
        for(unsigned i=0;i<4;++i)out+=static_cast<char>((n>>(8*i))&255u);
    }
    static std::uint32_t get(std::string_view s,std::size_t offset) {
        std::uint32_t n=0;
        for(unsigned i=0;i<4;++i)n|=std::uint32_t(static_cast<unsigned char>(s[offset+i]))<<(8*i);
        return n;
    }
    static bool validPng(std::string_view p) noexcept {
        if(p.size()<33||p.size()>MaxPng||p.substr(0,8)!=std::string_view("\x89PNG\r\n\x1a\n",8)||
           p.substr(12,4)!="IHDR"||get(p,8)!=0x0d000000u)return false;
        const auto be=[&](std::size_t offset){
            std::uint32_t n=0;for(unsigned i=0;i<4;++i)n=(n<<8)|static_cast<unsigned char>(p[offset+i]);return n;
        };
        return be(16)>0&&be(16)<=1280&&be(20)>0&&be(20)<=1280;
    }
    static std::string summary(std::string_view text) {
        constexpr std::string_view marker="Developer comment:\n";
        const auto at=text.find(marker);
        if(at!=std::string_view::npos)text.remove_prefix(at+marker.size());
        std::size_t length=std::min<std::size_t>(text.size(),240);
        // Keep UTF-8 code points whole when clipping native reviewed text.
        while(length<text.size()&&length&&(static_cast<unsigned char>(text[length])&0xc0u)==0x80u)--length;
        return std::string(text.substr(0,length));
    }
    std::vector<File> inventory()const {
        if(!platform::plainDirectory(dir_))throw std::runtime_error("MARKUP history folder unavailable");
        std::vector<File> result;
        std::error_code ec;
        std::filesystem::directory_iterator it(dir_,ec),end;
        std::size_t scanned=0,total=0;
        for(;!ec&&it!=end;it.increment(ec)) {
            if(++scanned>128)throw std::runtime_error("MARKUP history directory limit exceeded");
            const auto path=it->path();
            if(path.extension()!=".mark")continue;
            const auto id=path.stem().string();
            const auto status=it->symlink_status(ec);
            if(ec)break;
            if(!validId(id)||!std::filesystem::is_regular_file(status)||std::filesystem::is_symlink(status))continue;
            const auto size=it->file_size(ec);
            if(ec)break;
            if(size>MaxRecordBytes||size>MaxBytes-total||result.size()>=MaxRecords)
                throw std::runtime_error("MARKUP history exceeds its storage limits");
            const auto time=it->last_write_time(ec);
            if(ec)break;
            total+=static_cast<std::size_t>(size);
            result.push_back({id,static_cast<std::size_t>(size),time});
        }
        if(ec)throw std::runtime_error("Cannot read MARKUP history folder");
        return result;
    }
};
} // namespace aiverse::studio
