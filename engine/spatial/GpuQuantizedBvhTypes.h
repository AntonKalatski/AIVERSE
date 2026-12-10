#pragma once
#include "GpuWideBvhTypes.h"
#include "SpatialSimd.h"
#include <bit>

namespace aiverse::spatial {

// One 32-byte record per node or root directory entry. In the directory,
// words 0..5 are the exact float32 root endpoints, 6..7 the tree interval.
// In nodes, each of words 0..2 packs a 16-bit low and high endpoint;
// word 3 is reserved and words 4..7 preserve the original node metadata.
struct alignas(16) GpuQuantizedNode {
    std::array<uint32_t,4> a{},b{};
};
static_assert(sizeof(GpuQuantizedNode)==32 && offsetof(GpuQuantizedNode,b)==16);
struct GpuQuantizedPacket {
    std::vector<GpuGridEntry> entries;
    std::vector<GpuQuantizedNode> nodes;
    uint32_t roots=0,width=8;
};
inline GpuBounds quantizedRootBounds(const GpuQuantizedNode& root) {
    return {{std::bit_cast<float>(root.a[0]),std::bit_cast<float>(root.a[1]),
             std::bit_cast<float>(root.a[2]),0},
            {std::bit_cast<float>(root.a[3]),std::bit_cast<float>(root.b[0]),
             std::bit_cast<float>(root.b[1]),0}};
}
inline std::array<uint32_t,4> quantizedRootInfo(const GpuQuantizedNode& root) {
    return {root.b[2],0,root.b[3],0};
}

// One guard bin on each side of the mathematically outward-rounded code.
// Root endpoints are exact floats, so double host arithmetic is sufficient
// for cooking; decoder also expands to cover float32 arithmetic/FTZ error.
// This host cook is NOT bit-identical to the GPU Morton compress pass
// (GpuMortonMaintenance.h packWide), which quantizes in float32 and uses two
// guard bins plus a containment check. Both are conservative; compare query
// results across the two paths, never packed node codes.
inline uint32_t quantizeAxis(float lo,float hi,float rootLo,float rootHi) {
    const double extent=double(rootHi)-double(rootLo);
    if(!(extent>0))return 0;
    const auto code=[&](float x){
        return std::clamp((double(x)-double(rootLo))*65535.0/extent,0.0,65535.0);
    };
    const auto low=uint32_t(std::max(0.0,std::floor(code(lo))-1.0));
    const auto high=uint32_t(std::min(65535.0,std::ceil(code(hi))+1.0));
    return low|(high<<16);
}
inline GpuWideNode decodeQuantizedNode(const GpuQuantizedNode& node,
                                       const GpuBounds& root) {
    GpuWideNode out{};
    out.info=node.b;
    if(out.info[3])return out; // explicit fail-open node
    if(!validGpuBounds(root)){out.info[3]=1;return out;}
    for(size_t a=0;a<3;++a){
        const uint32_t low=node.a[a]&65535u,high=node.a[a]>>16;
        if(low>high){out.info[3]=1;return out;}
        const float lo=root.lo[a],hi=root.hi[a];
        const float extent=hi-lo;
        // A weighted coordinate can be rounded differently by FMA and
        // non-FMA implementations. Expand based on the root scale, including
        // a normal-number floor to cover subnormal flushing.
        const float pad=(std::abs(lo)+std::abs(hi)+std::abs(extent))*2e-6f+1e-30f;
        out.bounds.lo[a]=lo+extent*(float(low)*(1.f/65535.f))-pad;
        out.bounds.hi[a]=lo+extent*(float(high)*(1.f/65535.f))+pad;
    }
    return out;
}

// Only accept packets produced by the trusted wide builder. Invalid bounds
// are retained as bypass nodes; if any decoded axis cannot enclose the
// original node, bypass that node rather than clipping a visible object.
inline GpuQuantizedPacket quantizeTrustedWidePacket(GpuWidePacket wide) {
    GpuQuantizedPacket out;
    out.entries=std::move(wide.entries);
    out.roots=wide.roots;out.width=wide.width;
    out.nodes.resize(wide.nodes.size());
    for(uint32_t r=0;r<out.roots;++r){
        const auto info=wide.nodes[r].info;
        const auto root=wide.nodes[info[0]].bounds;
        auto& dir=out.nodes[r];
        dir.a={std::bit_cast<uint32_t>(root.lo[0]),std::bit_cast<uint32_t>(root.lo[1]),
               std::bit_cast<uint32_t>(root.lo[2]),std::bit_cast<uint32_t>(root.hi[0])};
        dir.b={std::bit_cast<uint32_t>(root.hi[1]),std::bit_cast<uint32_t>(root.hi[2]),info[0],info[2]};
        for(uint32_t i=info[0];i<info[2];++i){
            const auto& original=wide.nodes[i];
            auto& packed=out.nodes[i];
            packed.b=original.info;
            if(packed.b[3])continue;
            if(!validGpuBounds(root)||!validGpuBounds(original.bounds)){
                packed.b[3]=1;continue;
            }
            for(size_t a=0;a<3;++a){
                if(original.bounds.lo[a]<root.lo[a]||original.bounds.hi[a]>root.hi[a]){
                    packed.b[3]=1;break;
                }
                packed.a[a]=quantizeAxis(original.bounds.lo[a],original.bounds.hi[a],root.lo[a],root.hi[a]);
            }
            const auto decoded=decodeQuantizedNode(packed,root);
            for(size_t a=0;a<3;++a)
                if(decoded.info[3]||!(decoded.bounds.lo[a]<=original.bounds.lo[a] &&
                                      decoded.bounds.hi[a]>=original.bounds.hi[a]))
                    packed.b[3]=1;
        }
    }
    return out;
}
inline GpuQuantizedPacket buildGpuQuantizedBvh(std::span<const GpuBounds> input,
                                              uint32_t width=8,GpuGridConfig config={}) {
    return quantizeTrustedWidePacket(buildGpuWideBvh(input,width,config));
}
struct QuantizedCpuStats {
    size_t visitedNodes=0,testedEntries=0,invalidBounds=0;
};

// CPU presentation backend for the same compact immutable packet. Its
// leaf tests use exact input bounds; quantization affects only broad phase.
// Root directory and visited ranges are checked, but callers must supply
// a trusted builder packet (not arbitrary externally serialized nodes).
inline QuantizedCpuStats queryQuantizedBvhCpu(const GpuQuantizedPacket& packet,
                                              const GpuQueryParams& p,
                                              std::vector<uint32_t>& out) {
    if(!validGpuQuery(p)||p.info[0]!=packet.entries.size()||
       (packet.width!=4&&packet.width!=8)||packet.roots>packet.nodes.size()||
       packet.nodes.size()>2*packet.entries.size()||
       (packet.entries.empty()!=packet.nodes.empty())||
       (packet.entries.empty()!=(packet.roots==0)))
        throw std::invalid_argument("invalid compact BVH query packet");
    std::vector<uint32_t> result;
    QuantizedCpuStats stats{};
    uint32_t previous=packet.roots;
    for(uint32_t r=0;r<packet.roots;++r){
        const auto info=quantizedRootInfo(packet.nodes[r]);
        const auto root=quantizedRootBounds(packet.nodes[r]);
        uint32_t at=info[0],end=info[2];
        if(at!=previous||at>=end||end>packet.nodes.size()||end-at>kWideRootNodeBudget)
            throw std::invalid_argument("invalid compact BVH root");
        while(at<end){
            const auto n=decodeQuantizedNode(packet.nodes[at],root);
            const auto first=n.info[0],count=n.info[1],escape=n.info[2];
            if(escape<=at||escape>end||n.info[3]>1||
               (!count&&(first||escape-at<3))||
               (count&&(count>kGridBlockSize||first>packet.entries.size()||
                        count>packet.entries.size()-first||escape!=at+1)))
                throw std::invalid_argument("invalid compact BVH node");
            ++stats.visitedNodes;
            const bool visible=n.info[3]||
                (p.info[1]==uint32_t(QueryMode::Aabb)?spatialVisibleSimd(n.bounds,p):wideNodeVisible(n,p));
            if(!visible){at=escape;continue;}
            if(!count){++at;continue;}
            stats.testedEntries+=count;
            for(uint32_t j=0;j<count;++j){
                const auto& e=packet.entries[first+j];
                if(e.info[0]>=packet.entries.size())
                    throw std::invalid_argument("invalid compact BVH entry");
                if(!validGpuBounds(e.bounds))++stats.invalidBounds;
                if(spatialVisibleSimd(e.bounds,p))result.push_back(e.info[0]);
            }
            at=escape;
        }
        previous=end;
    }
    if(previous!=packet.nodes.size())throw std::invalid_argument("uncovered compact BVH nodes");
    std::sort(result.begin(),result.end());
    if(result.size()>packet.entries.size()||
       std::adjacent_find(result.begin(),result.end())!=result.end())
        throw std::invalid_argument("duplicate compact BVH result");
    out.swap(result);
    return stats;
}
} // namespace aiverse::spatial
