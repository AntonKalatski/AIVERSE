#pragma once
// Durable local correlation records, not an agent runner or task authority.
#include "apps/studio-native/StudioMarkupAgentRequest.h"
#include "engine/platform/StagedWrite.h"
#include "engine/markup/MarkupFrameKey.h"
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <string_view>
#include <filesystem>
#include <fstream>
#include <random>
#include <vector>

namespace aiverse::studio {
class StudioMarkupAgentJournal {
public:
    enum class State { Prepared, Submitted, Refused, Exited };
    enum class Verdict { Pass, Fail, Unresolved };
    enum class Retention { Run, Reference, Verdict, Receipt };
    struct Recheck {
        std::string captureId;
        Verdict verdict=Verdict::Unresolved;
        bool nativeFresh=false;
        friend bool operator==(const Recheck&,const Recheck&)=default;
    };
    struct FreshCapture {
        std::string captureId;
        markup::FrameKey frame{};
        friend bool operator==(const FreshCapture&,const FreshCapture&)=default;
    };
    struct Run {
        std::string id,feedback,client;
        State state=State::Prepared;
        int exitCode=0; // meaningful only for Exited
        // Explicit local user assertions; never inferred from agent output.
        std::vector<std::string> references{};
        std::vector<Recheck> rechecks{};
        std::vector<FreshCapture> freshCaptures{};
        friend bool operator==(const Run&,const Run&)=default;
    };
    static constexpr std::size_t MaxRuns=128,MaxReferences=8,MaxReferenceBytes=256;
    static constexpr std::size_t MaxRechecks=8,MaxFreshCaptures=8;
    static constexpr std::size_t MaxRecordBytes=256+MaxReferences*(MaxReferenceBytes+16)+MaxRechecks*112+MaxFreshCaptures*160;
    static constexpr std::string_view ReferenceProvenance="user-confirmed";
    explicit StudioMarkupAgentJournal(std::filesystem::path dir):dir_(std::move(dir)){}
    static bool validRunId(std::string_view s) noexcept {
        return s.size()==32&&s.find_first_not_of("0123456789abcdef")==std::string_view::npos;
    }
    static const char* stateName(State s) noexcept {
        switch(s){
        case State::Prepared:return "prepared";
        case State::Submitted:return "submitted";
        case State::Refused:return "refused";
        case State::Exited:return "exited";
        }
        return "invalid";
    }
    // Only canonical HTTPS GitHub object URLs. No query, fragment, credentials,
    // percent escaping, local path, shortened hash or arbitrary provider URL.
    static std::string_view referenceKind(std::string_view url) noexcept {
        constexpr std::string_view prefix="https://github.com/";
        if(url.size()>MaxReferenceBytes||!url.starts_with(prefix))return {};
        url.remove_prefix(prefix.size());
        const auto take=[&](std::string_view& out){
            const auto slash=url.find('/');
            if(slash==std::string_view::npos)return false;
            out=url.substr(0,slash);url.remove_prefix(slash+1);return true;
        };
        std::string_view owner,repo,kind;
        if(!take(owner)||!take(repo)||!take(kind))return {};
        constexpr std::string_view alpha="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
        const auto allowed=[&](std::string_view value,std::string_view extra,std::size_t max){
            if(value.empty()||value.size()>max||value=="."||value=="..")return false;
            for(char c:value)if(alpha.find(c)==std::string_view::npos&&extra.find(c)==std::string_view::npos)return false;
            return true;
        };
        if(!allowed(owner,"-",39)||!allowed(repo,"-_.",100))return {};
        if(kind=="commit")
            return url.size()==40&&url.find_first_not_of("0123456789abcdef")==std::string_view::npos?"commit":"";
        if(kind!="issues"&&kind!="pull")return {};
        if(url.empty()||url.front()=='0'||url.find_first_not_of("0123456789")!=std::string_view::npos)return {};
        std::uint64_t number=0;
        const auto parsed=std::from_chars(url.data(),url.data()+url.size(),number);
        if(parsed.ec!=std::errc{}||parsed.ptr!=url.data()+url.size()||!number)return {};
        return kind=="issues"?"issue":"pull";
    }
    static bool sameReference(std::string_view a,std::string_view b) noexcept {
        if(a.size()!=b.size())return false;
        const auto lower=[](char c){return c>='A'&&c<='Z'?char(c-'A'+'a'):c;};
        for(std::size_t i=0;i<a.size();++i)if(lower(a[i])!=lower(b[i]))return false;
        return true;
    }
    static std::string_view verdictName(Verdict v) noexcept {
        switch(v){
        case Verdict::Pass:return "pass";
        case Verdict::Fail:return "fail";
        case Verdict::Unresolved:return "unresolved";
        }
        return {};
    }
    static Verdict parseVerdict(std::string_view value) {
        if(value=="pass")return Verdict::Pass;
        if(value=="fail")return Verdict::Fail;
        if(value=="unresolved")return Verdict::Unresolved;
        throw std::runtime_error("Invalid MARKUP visual verdict");
    }
    static bool validRecheck(std::string_view source,const Recheck& check) noexcept {
        return markupAgentRecordId(source)&&markupAgentRecordId(check.captureId)&&
            source!=check.captureId&&!verdictName(check.verdict).empty();
    }
    static bool hasFreshCapture(const Run& r,std::string_view id) noexcept {
        return std::any_of(r.freshCaptures.begin(),r.freshCaptures.end(),[&](const auto& c){return c.captureId==id;});
    }
    static std::string frameStamp(markup::FrameKey key) {
        if(!key.valid())throw std::runtime_error("Invalid MARKUP fresh frame");
        return std::to_string(key.epoch)+":"+std::to_string(key.serial)+":"+
            std::to_string(key.width)+":"+std::to_string(key.height);
    }
    static markup::FrameKey parseFrameStamp(std::string_view stamp) {
        const auto invalid=[] {return std::runtime_error("Invalid MARKUP fresh frame stamp");};
        auto number=[&](auto& value,bool last){
            const auto pos=stamp.find(':');
            if(last!=(pos==std::string_view::npos))throw invalid();
            const auto token=stamp.substr(0,pos);
            if(token.empty()||(token.size()>1&&token.front()=='0'))throw invalid();
            auto parsed=std::from_chars(token.data(),token.data()+token.size(),value);
            if(parsed.ec!=std::errc{}||parsed.ptr!=token.data()+token.size())throw invalid();
            if(!last)stamp.remove_prefix(pos+1);
        };
        markup::FrameKey frame{};
        number(frame.epoch,false);number(frame.serial,false);number(frame.width,false);number(frame.height,true);
        if(!frame.valid())throw invalid();
        return frame;
    }
    static bool valid(const Run& r) noexcept {
        if(!validRunId(r.id)||!markupAgentRecordId(r.feedback)||
           (r.client!="codex"&&r.client!="claude-code")||
           !(r.state==State::Exited||((r.state==State::Prepared||r.state==State::Submitted||
               r.state==State::Refused)&&r.exitCode==0))||
           r.references.size()>MaxReferences||r.rechecks.size()>MaxRechecks||r.freshCaptures.size()>MaxFreshCaptures)return false;
        if((!r.rechecks.empty()||!r.freshCaptures.empty())&&r.state!=State::Exited)return false;
        if(!r.references.empty()&&r.state!=State::Submitted&&r.state!=State::Exited)return false;
        for(std::size_t i=0;i<r.references.size();++i){
            if(referenceKind(r.references[i]).empty())return false;
            for(std::size_t j=0;j<i;++j)if(sameReference(r.references[i],r.references[j]))return false;
        }
        for(std::size_t i=0;i<r.freshCaptures.size();++i){
            const auto& c=r.freshCaptures[i];
            if(!markupAgentRecordId(c.captureId)||c.captureId==r.feedback||!c.frame.valid())return false;
            for(std::size_t j=0;j<i;++j)if(c.captureId==r.freshCaptures[j].captureId)return false;
        }
        for(std::size_t i=0;i<r.rechecks.size();++i){
            if(!validRecheck(r.feedback,r.rechecks[i])||
               r.rechecks[i].nativeFresh!=hasFreshCapture(r,r.rechecks[i].captureId))return false;
            for(std::size_t j=0;j<i;++j)if(r.rechecks[i].captureId==r.rechecks[j].captureId)return false;
        }
        return true;
    }
    static bool canTransition(State from,State to) noexcept {
        return (from==State::Prepared&&(to==State::Submitted||to==State::Refused||to==State::Exited))||
            (from==State::Submitted&&to==State::Exited);
    }
    static std::string encode(const Run& r) {
        if(!valid(r))throw std::runtime_error("Invalid MARKUP agent run");
        std::string bytes=(!r.freshCaptures.empty()?"AIVMARKRUN4\n":!r.rechecks.empty()?"AIVMARKRUN3\n":r.references.empty()?"AIVMARKRUN1\n":"AIVMARKRUN2\n")+r.id+"\n"+r.feedback+"\n"+r.client+"\n"+stateName(r.state)+"\n"+
            std::to_string(r.exitCode)+"\n";
        for(const auto& url:r.references){bytes+=ReferenceProvenance;bytes+='\n';bytes+=url;bytes+='\n';}
        for(const auto& capture:r.freshCaptures){
            bytes+="native-fresh-capture\n";bytes+=capture.captureId;bytes+='\n';bytes+=frameStamp(capture.frame);bytes+='\n';
        }
        for(const auto& check:r.rechecks){
            bytes+=check.nativeFresh?"visual-native-fresh\n":"visual-user-confirmed\n";
            bytes+=check.captureId;bytes+='\n';bytes+=verdictName(check.verdict);bytes+='\n';
        }
        if(bytes.size()>MaxRecordBytes)throw std::runtime_error("Invalid MARKUP run size");
        return bytes;
    }
    static Run decode(std::string_view s) {
        if(s.size()>MaxRecordBytes)throw std::runtime_error("Invalid MARKUP run size");
        auto line=[&]{
            const auto end=s.find('\n');
            if(end==std::string_view::npos)throw std::runtime_error("Invalid MARKUP run record");
            auto part=s.substr(0,end);s.remove_prefix(end+1);return part;
        };
        const auto version=line();
        if(version!="AIVMARKRUN1"&&version!="AIVMARKRUN2"&&version!="AIVMARKRUN3"&&version!="AIVMARKRUN4")throw std::runtime_error("Unknown MARKUP run format");
        Run r{std::string(line()),std::string(line()),std::string(line())};
        const auto state=line();
        if(state=="submitted")r.state=State::Submitted;
        else if(state=="refused")r.state=State::Refused;
        else if(state=="exited")r.state=State::Exited;
        else if(state!="prepared")throw std::runtime_error("Invalid MARKUP run state");
        const auto code=line();
        auto parsed=std::from_chars(code.data(),code.data()+code.size(),r.exitCode);
        if(parsed.ec!=std::errc{}||parsed.ptr!=code.data()+code.size()||
           std::to_string(r.exitCode)!=code)throw std::runtime_error("Invalid MARKUP run record");
        if(version!="AIVMARKRUN1"){
            const bool v4=version=="AIVMARKRUN4";
            while(!s.empty()){
                const auto tag=line();
                if(tag==ReferenceProvenance&&r.freshCaptures.empty()&&r.rechecks.empty()&&r.references.size()<MaxReferences){
                    r.references.emplace_back(line());
                }else if(v4&&tag=="native-fresh-capture"&&r.rechecks.empty()&&r.freshCaptures.size()<MaxFreshCaptures){
                    const std::string capture(line());
                    r.freshCaptures.push_back({capture,parseFrameStamp(line())});
                }else if((v4||version=="AIVMARKRUN3")&&
                         (tag=="visual-user-confirmed"||(v4&&tag=="visual-native-fresh"))&&r.rechecks.size()<MaxRechecks){
                    const std::string capture(line());
                    r.rechecks.push_back({capture,parseVerdict(line()),tag=="visual-native-fresh"});
                }else throw std::runtime_error("Invalid MARKUP journal entry");
            }
            if((version=="AIVMARKRUN2"&&r.references.empty())||(version=="AIVMARKRUN3"&&r.rechecks.empty())||
               (v4&&r.freshCaptures.empty()))throw std::runtime_error("Empty MARKUP journal extension");
        }
        if(!s.empty()||!valid(r))throw std::runtime_error("Invalid MARKUP run record");
        return r;
    }
    static std::string newId() {
        std::random_device random;
        if(!(random.entropy()>0))throw std::runtime_error("Native MARKUP run identity unavailable");
        constexpr char hex[]="0123456789abcdef";
        std::uniform_int_distribution<unsigned int> nibble(0,15);
        std::string id;id.reserve(32);
        for(unsigned i=0;i<32;++i)id+=hex[nibble(random)];
        return id;
    }
    void begin(const Run& r) {
        if(!valid(r)||r.state!=State::Prepared)throw std::runtime_error("Invalid MARKUP run admission");
        if(inventory().size()>=MaxRuns)throw std::runtime_error("MARKUP agent run journal is full");
        std::error_code ec;
        const auto status=std::filesystem::symlink_status(dir_/(r.id+".run"),ec);
        if((ec&&ec!=std::errc::no_such_file_or_directory)||std::filesystem::exists(status))
            throw std::runtime_error("MARKUP run identity already exists");
        publish(r);
    }
    Run load(const std::string& id) const {
        if(!validRunId(id)||!platform::plainDirectory(dir_))throw std::runtime_error("Invalid MARKUP run identity");
        const auto path=dir_/(id+".run");
        std::error_code ec;
        const auto status=std::filesystem::symlink_status(path,ec);
        if(ec||!std::filesystem::is_regular_file(status)||std::filesystem::is_symlink(status))
            throw std::runtime_error("MARKUP run unavailable");
        const auto size=std::filesystem::file_size(path,ec);
        if(ec||!size||size>MaxRecordBytes)throw std::runtime_error("Invalid MARKUP run size");
        std::ifstream in(path,std::ios::binary);
        std::string bytes(static_cast<std::size_t>(size),'\0');
        if(!in.read(bytes.data(),static_cast<std::streamsize>(size))||
           in.peek()!=std::char_traits<char>::eof()||in.bad())throw std::runtime_error("MARKUP run read failed");
        auto r=decode(bytes);
        if(r.id!=id)throw std::runtime_error("MARKUP run identity mismatch");
        return r;
    }
    void transition(const std::string& id,State state,int exitCode=0) {
        auto r=load(id);
        if(!canTransition(r.state,state))throw std::runtime_error("MARKUP run transition refused");
        r.state=state;r.exitCode=exitCode;publish(r);
    }
    // The native caller is responsible for obtaining explicit user confirmation.
    // Scope is checked again here; an unrelated run cannot be linked by ID alone.
    bool addReference(const std::string& id,std::string_view feedback,const std::string& url) {
        if(referenceKind(url).empty()||!markupAgentRecordId(feedback))
            throw std::runtime_error("Invalid MARKUP GitHub reference");
        auto r=load(id);
        if(r.feedback!=feedback||(r.state!=State::Submitted&&r.state!=State::Exited))
            throw std::runtime_error("MARKUP reference run scope or state changed");
        for(const auto& old:r.references)if(sameReference(old,url))return false;
        if(r.references.size()>=MaxReferences)throw std::runtime_error("MARKUP run reference limit reached");
        r.references.push_back(url);
        publish(r);
        return true;
    }
    // Only the native post-exit capture/save receipt path may call this.
    bool recordFreshCapture(const std::string& id,std::string_view feedback,const FreshCapture& capture) {
        if(!markupAgentRecordId(feedback)||!markupAgentRecordId(capture.captureId)||
           feedback==capture.captureId||!capture.frame.valid())throw std::runtime_error("Invalid MARKUP fresh capture");
        auto r=load(id);
        if(r.feedback!=feedback||r.state!=State::Exited)throw std::runtime_error("MARKUP fresh capture run scope or state changed");
        for(const auto& old:r.freshCaptures)if(old.captureId==capture.captureId){
            if(old==capture)return false;
            throw std::runtime_error("This archive ID already has a native capture receipt");
        }
        for(const auto& old:r.rechecks)if(old.captureId==capture.captureId)
            throw std::runtime_error("This archive ID already has a manual verdict");
        if(r.freshCaptures.size()>=MaxFreshCaptures)throw std::runtime_error("MARKUP fresh capture limit reached");
        r.freshCaptures.push_back(capture);publish(r);return true;
    }
    // Only the native reviewed archive path may call this after validating both records.
    bool addRecheck(const std::string& id,std::string_view feedback,const Recheck& check) {
        if(!validRecheck(feedback,check))throw std::runtime_error("Invalid MARKUP visual recheck");
        auto r=load(id);
        if(r.feedback!=feedback||r.state!=State::Exited||check.nativeFresh!=hasFreshCapture(r,check.captureId))
            throw std::runtime_error("MARKUP recheck run scope, state or provenance changed");
        for(const auto& old:r.rechecks)if(old.captureId==check.captureId){
            if(old==check)return false;
            throw std::runtime_error("This capture already has a verdict; save another reviewed capture");
        }
        if(r.rechecks.size()>=MaxRechecks)throw std::runtime_error("MARKUP run recheck limit reached");
        r.rechecks.push_back(check);publish(r);return true;
    }
    // A native confirmation must name the exact current snapshot. Never cascade
    // from one image to a different run, or silently remove a receipt's verdict.
    static std::optional<Run> retentionCandidate(const Run& snapshot,Retention kind,
                                                  std::string_view target,std::string_view protectedRun) {
        if(!valid(snapshot)||snapshot.id==protectedRun)
            throw std::runtime_error("MARKUP run is active or unavailable for removal");
        auto candidate=snapshot;
        if(kind==Retention::Run){
            if(!target.empty())throw std::runtime_error("Unexpected MARKUP run removal target");
            return {};
        }
        if(kind==Retention::Reference){
            const auto it=std::find(candidate.references.begin(),candidate.references.end(),target);
            if(it==candidate.references.end())throw std::runtime_error("MARKUP reference changed");
            candidate.references.erase(it);
        }else if(kind==Retention::Verdict){
            const auto it=std::find_if(candidate.rechecks.begin(),candidate.rechecks.end(),[&](const auto& c){return c.captureId==target;});
            if(it==candidate.rechecks.end())throw std::runtime_error("MARKUP verdict changed");
            candidate.rechecks.erase(it);
        }else if(kind==Retention::Receipt){
            if(std::any_of(candidate.rechecks.begin(),candidate.rechecks.end(),[&](const auto& c){return c.captureId==target;}))
                throw std::runtime_error("Remove the dependent visual verdict before removing its native receipt");
            const auto it=std::find_if(candidate.freshCaptures.begin(),candidate.freshCaptures.end(),[&](const auto& c){return c.captureId==target;});
            if(it==candidate.freshCaptures.end())throw std::runtime_error("MARKUP receipt changed");
            candidate.freshCaptures.erase(it);
        }else throw std::runtime_error("Unknown MARKUP retention action");
        if(!valid(candidate))throw std::runtime_error("Invalid MARKUP retention candidate");
        return candidate;
    }
    void applyRetention(const Run& expected,Retention kind,std::string_view target,std::string_view protectedRun) {
        const auto current=load(expected.id);
        if(current!=expected)throw std::runtime_error("MARKUP run changed during confirmation; refresh and review again");
        auto candidate=retentionCandidate(current,kind,target,protectedRun);
        if(candidate){publish(*candidate);return;}
        std::error_code ec;
        const auto path=dir_/(current.id+".run");
        const auto status=std::filesystem::symlink_status(path,ec);
        if(ec||!std::filesystem::is_regular_file(status)||std::filesystem::is_symlink(status)||
           !std::filesystem::remove(path,ec)||ec)throw std::runtime_error("Cannot remove MARKUP run");
    }
    std::vector<Run> listAll() const {
        auto files=inventory();
        std::sort(files.begin(),files.end(),[](const File& a,const File& b){
            return a.time!=b.time?a.time>b.time:a.id<b.id;
        });
        std::vector<Run> out;
        for(const auto& file:files)out.push_back(load(file.id));
        return out;
    }
    std::vector<Run> list(std::string_view feedback) const {
        if(!markupAgentRecordId(feedback))throw std::runtime_error("Invalid MARKUP feedback identity");
        auto all=listAll();
        all.erase(std::remove_if(all.begin(),all.end(),[&](const auto& r){return r.feedback!=feedback;}),all.end());
        return all;
    }
    // Scan the whole bounded journal, including runs whose source was deleted
    // by an older binary. Fail closed if any record is damaged.
    std::vector<std::string> dependentRuns(std::string_view archiveId) const {
        if(!markupAgentRecordId(archiveId))throw std::runtime_error("Invalid MARKUP archive identity");
        std::vector<std::string> ids;
        for(const auto& r:listAll()){
            if(r.feedback==archiveId||hasFreshCapture(r,archiveId)||
               std::any_of(r.rechecks.begin(),r.rechecks.end(),[&](const auto& c){return c.captureId==archiveId;}))
                ids.push_back(r.id);
        }
        return ids;
    }
private:
    struct File {std::string id;std::filesystem::file_time_type time;};
    std::filesystem::path dir_;
    void publish(const Run& r) {
        platform::stagedWrite(dir_,r.id+".run",r.id+".pending",encode(r),"MARKUP agent run");
    }
    std::vector<File> inventory() const {
        if(!platform::plainDirectory(dir_))throw std::runtime_error("MARKUP agent journal unavailable");
        std::error_code ec;
        std::vector<File> out;
        std::size_t scanned=0;
        for(std::filesystem::directory_iterator it(dir_,ec),end;!ec&&it!=end;it.increment(ec)){
            if(++scanned>2*MaxRuns)throw std::runtime_error("MARKUP agent journal directory limit exceeded");
            const auto path=it->path();
            if(path.extension()!=".run")continue;
            const auto id=path.stem().string();
            const auto status=it->symlink_status(ec);
            if(ec)break;
            if(!validRunId(id)||!std::filesystem::is_regular_file(status)||std::filesystem::is_symlink(status))
                throw std::runtime_error("Invalid MARKUP run file");
            if(out.size()>=MaxRuns)throw std::runtime_error("MARKUP agent journal limit exceeded");
            const auto time=it->last_write_time(ec);
            if(ec)break;
            out.push_back({id,time});
        }
        if(ec)throw std::runtime_error("Cannot read MARKUP agent journal");
        return out;
    }
};
} // namespace aiverse::studio
