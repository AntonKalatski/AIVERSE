#pragma once
#include "GpuMortonBvhTypes.h"
#include "GpuQuantizedBvhTypes.h"

namespace aiverse::spatial {

struct MortonDirtyPlan {
    uint64_t inverseBytes=0,flagBytes=0,work=0,compressionBytes=0;
};
inline MortonDirtyPlan planMortonMaintenance(const MortonBvhPlan& p,uint32_t dirtyCount) {
    if(!p.valid||dirtyCount>p.entries)throw std::invalid_argument("invalid dirty count");
    // Include a full-refit worst case (invalid dirty ordinal forces all).
    return {uint64_t(p.entries)*4,uint64_t(p.leaves+1)*4,
            uint64_t(dirtyCount)+p.leaves+1+p.refitWork,
            uint64_t(p.nodes)*sizeof(GpuQuantizedNode)};
}
inline uint32_t mortonLeafNode(const MortonBvhPlan& p,uint32_t leaf) {
    const uint32_t r=leaf/64,local=leaf%64;
    const uint32_t count=std::min(64u,p.leaves-r*64);
    const uint32_t start=p.roots+r*73;
    if(count==1)return start;
    if(count<=8)return start+1+local;
    const uint32_t g=local/8*8;
    return start+1+g+g/8+(std::min(8u,count-g)>1?1u:0u)+(local-g);
}
inline std::vector<uint32_t> mortonInverseCpu(std::span<const MortonKey> keys) {
    if(keys.size()>kMortonMaxEntries)throw std::invalid_argument("invalid inverse size");
    std::vector<uint32_t> inverse(keys.size(),UINT32_MAX);
    for(uint32_t i=0;i<keys.size();++i){
        const auto id=keys[i].index;
        if(id>=keys.size()||inverse[id]!=UINT32_MAX)throw std::invalid_argument("invalid inverse permutation");
        inverse[id]=i;
    }
    return inverse;
}
struct MortonDirtyStats {uint32_t leaves=0,parents=0,roots=0;bool fullFallback=false;};
// CPU oracle for the selective GPU algorithm. The packet and inverse must
// belong to the same trusted topology. A bad dirty ordinal forces all leaves.
inline MortonDirtyStats refitMortonDirtyCpu(GpuWidePacket& packet,
        std::span<const GpuBounds> source,std::span<const uint32_t> inverse,
        std::span<const uint32_t> dirty) {
    if(source.size()>kMortonMaxEntries||inverse.size()!=source.size()||
       packet.entries.size()!=source.size()||dirty.size()>source.size())
        throw std::invalid_argument("invalid dirty source");
    const auto p=planMortonBvh(uint32_t(source.size()));
    if(packet.width!=8||packet.roots!=p.roots||packet.nodes.size()!=p.nodes)
        throw std::invalid_argument("invalid Morton topology");
    MortonDirtyStats stats{};
    std::vector<uint8_t> flags(p.leaves);
    for(auto id:dirty){
        if(id>=source.size()||inverse[id]>=source.size()||packet.entries[inverse[id]].info[0]!=id){
            stats.fullFallback=true;break;
        }
        flags[inverse[id]/8]=1;
    }
    if(stats.fullFallback)std::fill(flags.begin(),flags.end(),1);
    for(uint32_t l=0;l<p.leaves;++l){
        if(!flags[l])continue;
        ++stats.leaves;
        const uint32_t first=l*8,count=std::min(8u,p.entries-first);
        const uint32_t at=mortonLeafNode(p,l);
        GpuWideNode leaf{};leaf.info={first,count,at+1,0};
        for(uint32_t j=0;j<count;++j){
            auto& e=packet.entries[first+j];
            if(e.info[0]>=source.size())throw std::invalid_argument("invalid trusted entry");
            e.bounds=source[e.info[0]];
            GpuWideNode child{};
            if(validGpuBounds(e.bounds)){
                child.bounds=e.bounds;child.bounds.lo[3]=child.bounds.hi[3]=0;
            }else child.info[3]=1;
            mortonUnion(leaf,child,j==0);
        }
        packet.nodes[at]=leaf;
    }
    for(uint32_t r=0;r<p.roots;++r){
        const uint32_t first=r*64,count=std::min(64u,p.leaves-first);
        if(std::none_of(flags.begin()+first,flags.begin()+first+count,[](auto x){return x!=0;}))continue;
        ++stats.roots;
        if(count==1)continue;
        const uint32_t start=p.roots+r*73,end=start+mortonRootNodes(count);
        GpuWideNode root{};
        const uint32_t groupSize=count<=8?1u:8u;
        for(uint32_t g=0;g<count;g+=groupSize){
            const uint32_t n=std::min(groupSize,count-g);
            const uint32_t leafAt=mortonLeafNode(p,first+g);
            GpuWideNode parent{};
            if(n==1)parent=packet.nodes[leafAt];
            else{
                const uint32_t groupAt=leafAt-1;
                if(std::any_of(flags.begin()+first+g,flags.begin()+first+g+n,[](auto x){return x!=0;})){
                    for(uint32_t j=0;j<n;++j)mortonUnion(parent,packet.nodes[leafAt+j],j==0);
                    parent.info[2]=leafAt+n;packet.nodes[groupAt]=parent;++stats.parents;
                }else parent=packet.nodes[groupAt];
            }
            mortonUnion(root,parent,g==0);
        }
        root.info[2]=end;packet.nodes[start]=root;
    }
    return stats;
}
} // namespace aiverse::spatial
