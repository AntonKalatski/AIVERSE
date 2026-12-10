#pragma once
#include "GpuWideBvhTypes.h"

namespace aiverse::spatial {

inline constexpr uint32_t kMortonMaxEntries=4000000;
// Per-entry passes (and the leaves+1 flag clear) are 1-D dispatches.
static_assert(kMortonMaxEntries+1<=kMaxGpuDispatchThreads);
inline constexpr uint32_t kMortonLeafEntries=8;
inline constexpr uint32_t kMortonRootLeaves=64;
inline constexpr uint32_t kMortonFullRootNodes=73;
struct alignas(8) MortonKey {uint32_t key=0,index=0;};
static_assert(sizeof(MortonKey)==8);
struct MortonBvhPlan {
    uint32_t entries=0,leaves=0,roots=0,nodes=0,mergeRounds=0;
    uint64_t scratchBytes=0,outputBytes=0,buildWork=0,refitWork=0;
    bool valid=false;
};
inline constexpr uint32_t mortonRootNodes(uint32_t leaves) {
    if(!leaves)return 0;
    if(leaves==1)return 1;
    if(leaves<=8)return 1+leaves;
    return 1+leaves+(leaves+7)/8-(leaves%8==1?1u:0u);
}
inline MortonBvhPlan planMortonBvh(uint32_t entries) {
    MortonBvhPlan p{};
    if(entries>kMortonMaxEntries)return p;
    p.valid=true;p.entries=entries;
    if(!entries)return p;
    p.leaves=(entries+7)/8;p.roots=(p.leaves+63)/64;
    p.nodes=p.roots+(p.roots-1)*kMortonFullRootNodes+
            mortonRootNodes(p.leaves-(p.roots-1)*64);
    p.outputBytes=uint64_t(entries)*sizeof(GpuGridEntry)+uint64_t(p.nodes)*sizeof(GpuWideNode);
    p.scratchBytes=uint64_t(entries)*2*sizeof(MortonKey)+uint64_t(p.leaves)*sizeof(GpuWideNode);
    p.refitWork=uint64_t(entries)*2+uint64_t(p.leaves)*3+p.nodes;
    p.buildWork=p.refitWork+entries;
    for(uint32_t width=1;width<entries;width*=2){
        ++p.mergeRounds;
        p.buildWork+=uint64_t(entries)*(p.mergeRounds+4u);
    }
    return p;
}
inline uint32_t spreadMortonBits(uint32_t x) {
    x&=1023u;
    x=(x|(x<<16u))&0x030000ffu;
    x=(x|(x<<8u))&0x0300f00fu;
    x=(x|(x<<4u))&0x030c30c3u;
    return (x|(x<<2u))&0x09249249u;
}
inline MortonKey mortonKey(const GpuBounds& b,const GpuBounds& domain,uint32_t index) {
    if(!validGpuBounds(b))return {UINT32_MAX,index};
    uint32_t q[3]{};
    for(size_t a=0;a<3;++a){
        const float center=b.lo[a]*.5f+b.hi[a]*.5f;
        const float extent=std::max(domain.hi[a]-domain.lo[a],1e-12f);
        q[a]=uint32_t(std::clamp((center-domain.lo[a])/extent,0.f,1.f)*1023.f);
    }
    return {spreadMortonBits(q[0])|(spreadMortonBits(q[1])<<1u)|(spreadMortonBits(q[2])<<2u),index};
}
inline bool mortonLess(MortonKey a,MortonKey b) {
    return a.key<b.key||(a.key==b.key&&a.index<b.index);
}
// Independent CPU equivalent of each merge-rank dispatch. Unique ordinal
// tie-break prevents write collisions even for identical Morton codes.
inline void mergeMortonRound(std::span<const MortonKey> in,std::span<MortonKey> out,uint32_t width) {
    if(in.size()!=out.size()||in.size()>kMortonMaxEntries||!width||
       width>=in.size()||(width&(width-1))||in.data()==out.data())
        throw std::invalid_argument("invalid Morton merge");
    const uint32_t count=uint32_t(in.size());
    for(uint32_t i=0;i<count;++i){
        const uint32_t base=(i/(2*width))*(2*width);
        const uint32_t mid=std::min(base+width,count),end=std::min(base+2*width,count);
        const bool left=i<mid;
        uint32_t lo=left?mid:base,hi=left?end:mid,other=lo;
        while(lo<hi){
            const auto m=lo+(hi-lo)/2;
            if(mortonLess(in[m],in[i]))lo=m+1;else hi=m;
        }
        out[base+i-(left?base:mid)+lo-other]=in[i];
    }
}
inline std::vector<MortonKey> sortMortonCpu(std::span<const GpuBounds> rows,const GpuBounds& domain) {
    if(rows.size()>kMortonMaxEntries||!validGpuBounds(domain))
        throw std::invalid_argument("invalid Morton source");
    std::vector<MortonKey> keys(rows.size()),scratch(rows.size());
    for(uint32_t i=0;i<rows.size();++i)keys[i]=mortonKey(rows[i],domain,i);
    for(uint32_t width=1;width<rows.size();width*=2){
        mergeMortonRound(keys,scratch,width);keys.swap(scratch);
    }
    return keys;
}
inline void mortonUnion(GpuWideNode& n,const GpuWideNode& child,bool first) {
    n.info[3]|=child.info[3];
    for(size_t a=0;a<3;++a){
        n.bounds.lo[a]=first?child.bounds.lo[a]:std::min(n.bounds.lo[a],child.bounds.lo[a]);
        n.bounds.hi[a]=first?child.bounds.hi[a]:std::max(n.bounds.hi[a],child.bounds.hi[a]);
    }
}
// CPU reference for GPU scatter, parallel leaves, root-local assembly.
// Permutation must cover exactly the current source IDs; refit may reuse it.
inline GpuWidePacket buildMortonBvhCpu(std::span<const GpuBounds> rows,std::span<const MortonKey> keys) {
    if(rows.size()!=keys.size()||rows.size()>kMortonMaxEntries)
        throw std::invalid_argument("invalid Morton permutation size");
    const auto p=planMortonBvh(uint32_t(rows.size()));
    GpuWidePacket out;out.roots=p.roots;out.width=8;
    out.entries.resize(p.entries);out.nodes.resize(p.nodes);
    std::vector<uint8_t> seen(rows.size());
    for(uint32_t i=0;i<p.entries;++i){
        const auto j=keys[i].index;
        if(j>=rows.size()||seen[j]++)throw std::invalid_argument("invalid Morton permutation");
        out.entries[i]={rows[j],{j,0,0,0}};
    }
    std::vector<GpuWideNode> leaves(p.leaves);
    for(uint32_t l=0;l<p.leaves;++l){
        auto& leaf=leaves[l];
        const uint32_t first=l*8,count=std::min(8u,p.entries-first);
        leaf.info={first,count,0,0};
        for(uint32_t j=0;j<count;++j){
            const auto& b=out.entries[first+j].bounds;
            GpuWideNode child{};
            if(validGpuBounds(b))child.bounds=b;else child.info[3]=1;
            mortonUnion(leaf,child,j==0);
        }
    }
    for(uint32_t r=0;r<p.roots;++r){
        const uint32_t first=r*64,count=std::min(64u,p.leaves-first);
        const uint32_t start=p.roots+r*kMortonFullRootNodes,end=start+mortonRootNodes(count);
        out.nodes[r].info={start,0,end,0};
        if(count==1){
            auto leaf=leaves[first];leaf.info[2]=end;out.nodes[start]=leaf;continue;
        }
        GpuWideNode root{};uint32_t at=start+1;
        const uint32_t groupSize=count<=8?1u:8u;
        for(uint32_t g=0;g<count;g+=groupSize){
            const uint32_t n=std::min(groupSize,count-g);
            const uint32_t groupAt=at;
            if(n>1)++at;
            GpuWideNode parent{};
            for(uint32_t j=0;j<n;++j){
                auto leaf=leaves[first+g+j];leaf.info[2]=at+1;
                out.nodes[at++]=leaf;mortonUnion(parent,leaf,j==0);
            }
            if(n>1){parent.info[2]=at;out.nodes[groupAt]=parent;}
            mortonUnion(root,parent,g==0);
        }
        root.info[2]=end;out.nodes[start]=root;
        if(at!=end)throw std::logic_error("Morton topology mismatch");
    }
    return out;
}
} // namespace aiverse::spatial
