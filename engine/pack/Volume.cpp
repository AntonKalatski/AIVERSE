#include "VolumeFormat.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace aiverse::volume {
namespace {
std::string verified(pack::Pack& pack,std::string_view path,uint64_t limit) {
    const auto* entry=pack.find(path);
    if (!entry || !entry->rawSize || entry->rawSize>limit || entry->storedSize>limit+1024)
        throw std::runtime_error("Missing or oversized volume entry: "+std::string(path));
    if (!pack.ready(*entry)) throw std::runtime_error("Volume chunk unavailable: "+std::to_string(entry->chunk));
    std::string data;
    if (!pack.read(*entry,data,true)) throw std::runtime_error("Corrupt volume entry: "+std::string(path));
    return data;
}
}

uint32_t Layout::sampleBytes() const {
    switch (scalar) {
    case Scalar::U8: case Scalar::I8: return 1;
    case Scalar::U16: case Scalar::I16: return 2;
    case Scalar::U32: case Scalar::I32: case Scalar::F32: return 4;
    }
    throw std::invalid_argument("Unsupported scalar format");
}

frames::Frame Layout::coordinates() const {
    auto result=frames::Frame::calibrate(1,axes);
    if (!result) throw std::invalid_argument("Degenerate volume axes");
    return *result;
}
void Layout::validate() const {
    auto valid=[](uint32_t n){return n && n<=32768;};
    if (!valid(size.x) || !valid(size.y) || !valid(size.z) || !channels || channels>16 ||
        !frames || frames>65536 || !std::isfinite(scale) || !scale || !std::isfinite(offset))
        throw std::invalid_argument("Invalid volume dimensions or scaling");
    if (frameBytes()>(uint64_t(1)<<40)/frames) throw std::length_error("Volume exceeds 1 TiB");
    const auto transform=coordinates();
    for (unsigned mask=0;mask<8;++mask) {
        auto axis=[&](unsigned bit,uint32_t size){return Real::fromInt(mask&bit?int(size-1):0);};
        if (!transform.toWorld({axis(1,size.x),axis(2,size.y),axis(4,size.z)}))
            throw std::invalid_argument("Volume exceeds coordinate range");
    }
}
uint32_t Layout::levels() const {
    auto longest=std::max({size.x,size.y,size.z});
    return longest?1+std::bit_width(longest-1):0;
}
Size Layout::dimensions(uint32_t level) const {
    if (level>=levels() || level>15) throw std::out_of_range("Invalid volume LOD");
    auto dim=[&](uint32_t n){return ((n-1)>>level)+1;};
    return {dim(size.x),dim(size.y),dim(size.z)};
}
double Layout::decode(std::span<const uint8_t> voxel,uint32_t channel) const {
    const auto width=sampleBytes();
    if (channel>=channels || voxel.size()<uint64_t(width)*(channel+1ull))
        throw std::out_of_range("Invalid volume channel");
    uint32_t bits=0;
    for (uint32_t i=0;i<width;++i) bits|=uint32_t(voxel[channel*width+i])<<(8*i);
    double value=bits;
    switch (scalar) {
    case Scalar::I8: value=std::bit_cast<int8_t>(uint8_t(bits)); break;
    case Scalar::I16: value=std::bit_cast<int16_t>(uint16_t(bits)); break;
    case Scalar::I32: value=std::bit_cast<int32_t>(bits); break;
    case Scalar::F32: value=std::bit_cast<float>(bits); break;
    default: break;
    }
    value=value*scale+offset;
    if (!std::isfinite(value)) throw std::runtime_error("Non-finite volume sample");
    return value;
}
void Field::validate() const {
    layout.validate();
    if (bytes.size()!=layout.frameBytes()*layout.frames) throw std::invalid_argument("Volume byte count mismatch");
}
double Field::sample(uint32_t x,uint32_t y,uint32_t z,uint32_t channel,uint32_t frame) const {
    if (frame>=layout.frames) throw std::out_of_range("Invalid volume frame");
    auto offset=layout.frameBytes()*frame+detail::position(layout.size,x,y,z)*layout.stride();
    if (offset>=bytes.size()) throw std::out_of_range("Truncated volume");
    return layout.decode(std::span(bytes).subspan(size_t(offset)),channel);
}

Size Block::extent(const Layout& layout) const {
    if (frame>=layout.frames) throw std::out_of_range("Invalid frame index");
    const Size s=layout.dimensions(level);
    auto edge=[](uint32_t n,uint32_t i){
        if (i>(n-1)/blockEdge) throw std::out_of_range("Invalid volume block");
        return std::min(blockEdge,n-i*blockEdge);
    };
    return {edge(s.x,x),edge(s.y,y),edge(s.z,z)};
}
std::string Block::path() const {
    return "volume/"+std::to_string(frame)+"/"+std::to_string(level)+"/"+
        std::to_string(z)+"_"+std::to_string(y)+"_"+std::to_string(x)+".bin";
}

Reader::Reader(std::shared_ptr<pack::Pack> source,size_t cacheBytes)
    :source_(std::move(source)),budget_(cacheBytes) {
    if (!source_) throw std::invalid_argument("Missing volume pack");
    auto data=verified(*source_,detail::manifest,256);
    Archive archive(data);
    detail::index(archive,layout_);
    if (budget_<Block{}.extent(layout_).count()*layout_.stride())
        throw std::invalid_argument("Volume cache cannot fit a block");
}
std::span<const uint8_t> Reader::read(Block key) {
    auto it=cache_.find(key);
    if (it!=cache_.end()) {
        order_.splice(order_.begin(),order_,it->second.pos);
        ++stats_.hits;
    } else {
        const auto size=key.extent(layout_).count()*layout_.stride();
        auto data=verified(*source_,key.path(),size);
        if (data.size()!=size) throw std::runtime_error("Truncated volume block");
        while (stats_.residentBytes>budget_-size) {
            auto old=cache_.find(order_.back());
            stats_.residentBytes-=old->second.bytes.size();
            cache_.erase(old);
            order_.pop_back();
            ++stats_.evictions;
        }
        order_.push_front(key);
        it=cache_.emplace(key,Cached{std::move(data),order_.begin()}).first;
        stats_.residentBytes+=size;
        ++stats_.loads;
    }
    const auto& data=it->second.bytes;
    return {reinterpret_cast<const uint8_t*>(data.data()),data.size()};
}
double Reader::sample(uint32_t x,uint32_t y,uint32_t z,uint32_t channel,uint32_t frame,uint32_t level) {
    const Block key{frame,level,x/blockEdge,y/blockEdge,z/blockEdge};
    const size_t index=detail::position(key.extent(layout_),x%blockEdge,y%blockEdge,z%blockEdge);
    return layout_.decode(read(key).subspan(index*layout_.stride()),channel);
}
Field Reader::frame(uint32_t index,uint32_t level,size_t maxBytes) {
    if (index>=layout_.frames) throw std::out_of_range("Invalid volume frame");
    Field result{layout_,{}};
    auto& out=result.layout;
    out.frames=1;
    out.size=layout_.dimensions(level);
    if (out.frameBytes()>maxBytes) throw std::length_error("Frame exceeds decode budget");
    auto& a=out.axes;
    for (auto axis:{&a.x,&a.y,&a.z}) *axis=a.origin+(*axis-a.origin)*Real::fromInt(1<<level);
    out.validate();
    result.bytes.resize(size_t(out.frameBytes()));
    for (uint32_t z=0;z<out.size.z;z+=blockEdge)
        for (uint32_t y=0;y<out.size.y;y+=blockEdge)
            for (uint32_t x=0;x<out.size.x;x+=blockEdge) {
                const Block key{index,level,x/blockEdge,y/blockEdge,z/blockEdge};
                const auto s=key.extent(layout_);
                const auto block=read(key);
                const size_t row=s.x*out.stride();
                for (uint32_t k=0;k<s.z;++k)
                    for (uint32_t j=0;j<s.y;++j)
                        std::memcpy(result.bytes.data()+detail::position(out.size,x,y+j,z+k)*out.stride(),
                                    block.data()+(k*s.y+j)*row,row);
            }
    return result;
}
} // namespace aiverse::volume
