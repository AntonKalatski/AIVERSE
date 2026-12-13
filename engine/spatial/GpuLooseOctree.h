#pragma once
#include "GpuComputeKernel.h"
#include "SpatialTree.h"
#include <unordered_map>

namespace aiverse::spatial {

// GPU twin of the loose octree query (SpatialTree<3,Id,true>::query, SPATIUM
// stage 45). packGpuLooseOctree flattens a tree snapshot (preorder nodes with
// their loose regions, the ids each node holds and their exact bounds); one
// GPU thread per query box walks it with the same region and entry overlap
// tests in exact integers and returns the sorted ids, so rows equal the CPU
// query bit for bit. Coordinates must fit in int32 (packing fails otherwise),
// rows hold the maxResults smallest ids (count is the full count).
struct alignas(16) GpuLooseNode {
    std::array<int32_t,4> lo{},hi{};        // loose region
    std::array<uint32_t,4> info{};          // first entry, entry count, first child, child count
};
struct alignas(16) GpuLooseEntry {
    std::array<int32_t,4> lo{},hi{};        // exact bounds
    std::array<uint32_t,4> info{};          // id (uint32)
};
static_assert(sizeof(GpuLooseNode)==48&&sizeof(GpuLooseEntry)==48);
struct GpuLoosePacket {
    std::vector<GpuLooseNode> nodes;
    std::vector<uint32_t> children;
    std::vector<GpuLooseEntry> entries;
};
struct alignas(16) GpuLooseParams {
    std::array<uint32_t,4> info{}; // queries, max results, nodes, 0
};
template<class Id>
bool packGpuLooseOctree(const lib::algorithms::SpatialTree<3,Id,true>& tree,GpuLoosePacket& out){
    out={};
    bool ok=true;
    auto fits=[&](int64_t v){if(v<INT32_MIN||v>INT32_MAX)ok=false;return int32_t(std::clamp<int64_t>(v,INT32_MIN,INT32_MAX));};
    std::unordered_map<size_t,uint32_t> slot;
    std::vector<std::vector<size_t>> kids;
    tree.visitNodes([&](size_t index,const auto& region,const auto& ids,const std::vector<size_t>& children){
        slot[index]=uint32_t(out.nodes.size());
        GpuLooseNode n;
        for(int a=0;a<3;++a){n.lo[size_t(a)]=fits(region.min[size_t(a)]);n.hi[size_t(a)]=fits(region.max[size_t(a)]);}
        n.info={uint32_t(out.entries.size()),uint32_t(ids.size()),0,uint32_t(children.size())};
        for(auto id:ids){
            if(uint64_t(id)>0xffffffffull)ok=false;
            const auto& b=tree.bounds(id);GpuLooseEntry e;
            for(int a=0;a<3;++a){e.lo[size_t(a)]=fits(b.min[size_t(a)]);e.hi[size_t(a)]=fits(b.max[size_t(a)]);}
            e.info={uint32_t(id),0,0,0};out.entries.push_back(e);
        }
        out.nodes.push_back(n);kids.push_back(children);
    });
    for(size_t i=0;i<out.nodes.size();++i){
        out.nodes[i].info[2]=uint32_t(out.children.size());
        for(size_t c:kids[i])out.children.push_back(slot.at(c));
    }
    return ok;
}

namespace gpu_loose_detail {
inline constexpr char kDecl[]=R"S(
struct LNode { ivec4 lo,hi; uvec4 info; };
struct LEntry { ivec4 lo,hi; uvec4 info; };
struct QBox { ivec4 lo,hi; };
bool overlapsI(ivec4 alo,ivec4 ahi,ivec4 blo,ivec4 bhi){
    return !(ahi.x<blo.x||bhi.x<alo.x||ahi.y<blo.y||bhi.y<alo.y||ahi.z<blo.z||bhi.z<alo.z);
}
)S";
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    QBox q=queries[i];
    uint cap=p.info.y,stride=cap+1u,row=i*stride;
    uint count=0u;
    uint stack[160];uint top=0u;
    if(p.info.z>0u){stack[0]=0u;top=1u;}
    while(top>0u){
        --top;LNode n=nodes[stack[top]];
        if(!overlapsI(n.lo,n.hi,q.lo,q.hi))continue;
        for(uint j=n.info.x;j<n.info.x+n.info.y;++j){
            LEntry e=entries[j];
            if(!overlapsI(e.lo,e.hi,q.lo,q.hi))continue;
            {   // keep the cap smallest ids, ascending
                uint id=e.info.x;uint kept=min(count,cap);
                if(kept<cap||rows[row+kept]>id){
                    uint pos=row+(kept<cap?kept+1u:kept);
                    while(pos>row+1u&&rows[pos-1u]>id){rows[pos]=rows[pos-1u];--pos;}
                    rows[pos]=id;
                }
            }
            ++count;
        }
        for(uint c=n.info.w;c>0u;--c){if(top<160u){stack[top]=children[n.info.z+c-1u];++top;}}
    }
    rows[row]=count;
)S";
inline std::string source(bool metal){
    return gpuKernelSource(metal,{{"LNode","nodes"},{"uint","children"},{"LEntry","entries"},{"QBox","queries"},{"uint","rows",false}},
                           "uvec4 info;",kDecl,kBody);
}
} // namespace gpu_loose_detail

class GpuLooseOctree {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,5);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,{{gpu_loose_detail::source(true),gpu_loose_detail::source(false),5}},"SPATIUM GPU loose octree");
    }
    // queries: int4 lo, int4 hi per box; rows: queries*(maxResults+1) uints [count, ids ascending...].
    bool query(gfx::Device& d,gfx::BufferHandle nodes,gfx::BufferHandle children,gfx::BufferHandle entries,gfx::BufferHandle queries,
               gfx::BufferHandle rows,const GpuLooseParams& p){
        if(!set_.ready(d)||!d.frameSerial()||!p.info[0]||!p.info[1]||p.info[1]>4096||!p.info[2]||
           !gpuBuffersDistinct({nodes,children,entries,queries,rows}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,nodes,size_t(p.info[2])*sizeof(GpuLooseNode))||!bufferFits(d,queries,size_t(p.info[0])*32)||
           !bufferFits(d,rows,size_t(p.info[0])*(p.info[1]+1)*4))return false;
        return set_.encode(d,0,{nodes,children,entries,queries,rows},&p,sizeof p,p.info[0]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
