#pragma once
#include "GpuQueryTypes.h"
#include <algorithm>
#include <map>
#include <span>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial {

inline constexpr uint32_t kGridBlockSize=64;
struct alignas(16) GpuGridEntry {
    GpuBounds bounds{};
    std::array<uint32_t,4> info{}; // original input index, padding
};
struct alignas(16) GpuGridBlock {
    GpuBounds bounds{};
    std::array<uint32_t,4> info{}; // first, count, bypass coarse test, level
};
struct alignas(16) GpuGridParams {
    GpuQueryParams query{};
    std::array<uint32_t,4> grid{}; // block count, remaining reserved
};
static_assert(sizeof(GpuGridEntry)==48 && sizeof(GpuGridBlock)==48);
static_assert(offsetof(GpuGridEntry,info)==32 && offsetof(GpuGridBlock,info)==32);
static_assert(sizeof(GpuGridParams)==160 && offsetof(GpuGridParams,grid)==144);

struct GpuGridPacket {
    std::vector<GpuGridEntry> entries;
    std::vector<GpuGridBlock> blocks;
};
struct GpuGridConfig {
    double baseSize=64;
    uint32_t levels=16;
};

// CPU-cooked sparse grid snapshot. Assign each input once to a level and
// lower-corner cell. Use the actual union of bounds (not nominal cell bounds)
// so objects crossing cell edges remain visible. Large buckets are split.
inline GpuGridPacket buildGpuGrid(std::span<const GpuBounds> input,GpuGridConfig c={}) {
    if(input.size()>kMaxGpuQueryEntries || !(c.baseSize>=1e-6&&c.baseSize<=1e15) ||
       c.levels==0||c.levels>32)
        throw std::invalid_argument("invalid GPU grid configuration");
    using Key=std::array<int64_t,4>; // level, cell xyz
    std::map<Key,std::vector<uint32_t>> cells;
    for(uint32_t i=0;i<input.size();++i) {
        const auto& b=input[i];
        Key key{int64_t(c.levels)+1,0,0,0}; // malformed -> always test
        if(validGpuBounds(b)) {
            double extent=0;
            for(size_t a=0;a<3;++a)
                extent=std::max(extent,double(b.hi[a])-double(b.lo[a]));
            uint32_t level=0;
            double size=c.baseSize;
            while(level<c.levels && extent>size){++level;size*=2;}
            key={int64_t(level),0,0,0};
            if(level<c.levels) {
                for(size_t a=0;a<3;++a) {
                    const double v=std::floor(double(b.lo[a])/size);
                    if(!(v>=-0x1p62&&v<0x1p62)){
                        key={int64_t(c.levels),0,0,0};break;
                    }
                    key[a+1]=static_cast<int64_t>(v);
                }
            }
        }
        cells[key].push_back(i);
    }
    GpuGridPacket out;
    out.entries.reserve(input.size());
    for(const auto& [key,ids]:cells) {
        const bool invalid=key[0]==int64_t(c.levels)+1;
        for(size_t start=0;start<ids.size();start+=kGridBlockSize) {
            const size_t count=std::min<size_t>(kGridBlockSize,ids.size()-start);
            GpuGridBlock block{};
            block.info={uint32_t(out.entries.size()),uint32_t(count),
                        invalid?1u:0u,uint32_t(key[0])};
            if(!invalid)block.bounds=input[ids[start]];
            for(size_t j=start;j<start+count;++j) {
                const uint32_t i=ids[j];
                const auto& b=input[i];
                out.entries.push_back({b,{i,0,0,0}});
                if(!invalid)for(size_t a=0;a<3;++a) {
                    block.bounds.lo[a]=std::min(block.bounds.lo[a],b.lo[a]);
                    block.bounds.hi[a]=std::max(block.bounds.hi[a],b.hi[a]);
                }
            }
            out.blocks.push_back(block);
        }
    }
    return out;
}

// Conservative coarse test: margin bounds the largest absolute term of ANY
// child, not just the support point of the block. Leaf predicate is unchanged.
inline bool gridBlockVisible(const GpuGridBlock& b,const GpuQueryParams& p) {
    if(b.info[2]||!validGpuBounds(b.bounds))return true;
    if(p.info[1]==uint32_t(QueryMode::Aabb))return gpuQueryVisible(b.bounds,p);
    for(uint32_t i=0;i<p.info[2];++i) {
        const auto& n=p.planes[i];
        float support[3]{},magnitude[3]{};
        for(size_t a=0;a<3;++a) {
            support[a]=n[a]*(n[a]>=0?b.bounds.hi[a]:b.bounds.lo[a]);
            magnitude[a]=std::abs(n[a])*std::max(std::abs(b.bounds.lo[a]),std::abs(b.bounds.hi[a]));
        }
        const float margin=(magnitude[0]+magnitude[1]+magnitude[2]+std::abs(n[3]))*8e-6f+4e-6f;
        if(((support[0]+support[1])+support[2])+n[3]<-margin)return false;
    }
    return true;
}

} // namespace aiverse::spatial
