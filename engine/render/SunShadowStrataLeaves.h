// Exact full-resolution STRATA leaf coverage for sun-shadow pages.
// No camera LOD, new geometry, GPU allocation or residency mutation.
#pragma once
#include "StrataBuilder.h"
#include "Model.h"
#include "SunShadowProjection.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <memory>
#include <vector>

namespace aiverse::render {
struct SunVsmStrataLeaf {
    uint32_t firstIndex=0,indexCount=0; // relative to primitive sidecar
    SunVsmWorldBounds local{};
    uint32_t node=strata::invalidNode;
};
struct SunVsmStrataPageRange {uint32_t firstIndex=0,indexCount=0;};
struct SunVsmStrataBinding {
    gfx::BufferHandle index{};
    uint32_t firstIndex=0;
    std::shared_ptr<const std::vector<SunVsmStrataLeaf>> leaves;
    // Streamed ranges are absolute GPU index offsets, in proof leaf order.
    // Zero count marks a missing leaf. The owner revokes the epoch before
    // any residency mutation, even when the arena buffer handle is reused.
    std::shared_ptr<const std::vector<SunVsmStrataPageRange>> residentRanges;
    std::weak_ptr<const uint8_t> residencyEpoch;
    bool valid()const{return index.valid()&&leaves&&!leaves->empty()&&
        (!residentRanges||(residentRanges->size()==leaves->size()&&!residencyEpoch.expired()));}
};
inline constexpr size_t kSunVsmMaxStrataLeaves=4096;
inline constexpr size_t kSunVsmMaxStrataProofIndices=3u*1024u*1024u;

// Verify exact oriented triangle multiset, including duplicates. A cyclic
// permutation preserves winding; a reversal does not. Do not accept merely
// equal counts, since a malformed/cooked hierarchy can omit a triangle.
inline std::array<uint32_t,3> sunVsmOrientedTriangle(uint32_t a,uint32_t b,uint32_t c){
    return std::min({std::array<uint32_t,3>{a,b,c},
                     std::array<uint32_t,3>{b,c,a},
                     std::array<uint32_t,3>{c,a,b}});
}
inline bool sunVsmBuildStrataLeaves(const strata::Asset& asset,
        std::span<const uint32_t> original,std::span<const ModelVertex> vertices,
        std::vector<SunVsmStrataLeaf>& out){
    out.clear();
    if(original.empty()||original.size()%3||original.size()>kSunVsmMaxStrataProofIndices||
       vertices.empty()||asset.indices.empty()||asset.nodes.size()>kSunVsmMaxStrataLeaves*8||
       asset.nodes.size()!=asset.bounds.size()||!strata::validate(asset.nodes,asset.roots))return false;
    try{
        std::vector<SunVsmStrataLeaf> leaves;
        std::vector<std::array<uint32_t,3>> expected,actual;
        expected.reserve(original.size()/3);actual.reserve(original.size()/3);
        for(size_t i=0;i<original.size();i+=3){
            if(original[i]>=vertices.size()||original[i+1]>=vertices.size()||original[i+2]>=vertices.size())return false;
            expected.push_back(sunVsmOrientedTriangle(original[i],original[i+1],original[i+2]));
        }
        size_t count=0;
        for(size_t n=0;n<asset.nodes.size();++n){
            const auto& node=asset.nodes[n];
            if(node.childCount)continue;
            if(!node.resident||leaves.size()>=kSunVsmMaxStrataLeaves||
               node.firstIndex>asset.indices.size()||node.indexCount>asset.indices.size()-node.firstIndex||
               node.indexCount>original.size()-count)return false;
            const auto& bounds=asset.bounds[n];
            const SunVsmWorldBounds box{{bounds.min[0],bounds.min[1],bounds.min[2]},
                                        {bounds.max[0],bounds.max[1],bounds.max[2]}};
            if(!box.valid())return false;
            for(size_t i=node.firstIndex;i<size_t(node.firstIndex)+node.indexCount;i+=3){
                const auto a=asset.indices[i],b=asset.indices[i+1],c=asset.indices[i+2];
                for(auto v:{a,b,c}){
                    if(v>=vertices.size())return false;
                    const auto p=vertices[v].pos;
                    if(!sunVsmFinitePoint(p)||p.x<box.lo.x||p.y<box.lo.y||p.z<box.lo.z||
                       p.x>box.hi.x||p.y>box.hi.y||p.z>box.hi.z)return false;
                }
                actual.push_back(sunVsmOrientedTriangle(a,b,c));
            }
            count+=node.indexCount;
            leaves.push_back({node.firstIndex,node.indexCount,box,uint32_t(n)});
        }
        if(count!=original.size())return false;
        std::sort(expected.begin(),expected.end());std::sort(actual.begin(),actual.end());
        if(expected!=actual)return false;
        std::sort(leaves.begin(),leaves.end(),[](const auto& a,const auto& b){return a.firstIndex<b.firstIndex;});
        for(size_t i=1;i<leaves.size();++i)
            if(uint64_t(leaves[i-1].firstIndex)+leaves[i-1].indexCount>leaves[i].firstIndex)return false;
        out.swap(leaves);return true;
    }catch(...){return false;}
}
// Translate selected logical ranges to current absolute GPU offsets. A
// missing leaf or stale epoch refuses the entire primitive/page selection.
// No parent approximation and no demand/upload from the shadow pass.
inline bool sunVsmResolveStrataRanges(const SunVsmStrataBinding& binding,
        std::span<const SunVsmStrataPageRange> selected,
        std::vector<SunVsmStrataPageRange>& out,size_t maxRanges=64){
    out.clear();
    if(!binding.valid())return false;
    try{
        std::vector<SunVsmStrataPageRange> staged;
        auto append=[&](uint64_t first,uint32_t count){
            if(!count||count%3||first+count>UINT32_MAX)return false;
            if(!staged.empty()&&uint64_t(staged.back().firstIndex)+staged.back().indexCount==first)
                staged.back().indexCount+=count;
            else{
                if(staged.size()>=maxRanges)return false;
                staged.push_back({uint32_t(first),count});
            }
            return true;
        };
        for(const auto& range:selected){
            const uint64_t end=uint64_t(range.firstIndex)+range.indexCount;
            if(!range.indexCount||range.indexCount%3||end>UINT32_MAX)return false;
            if(!binding.residentRanges){
                if(!append(uint64_t(binding.firstIndex)+range.firstIndex,range.indexCount))return false;
                continue;
            }
            const auto& leaves=*binding.leaves;
            auto it=std::lower_bound(leaves.begin(),leaves.end(),range.firstIndex,
                [](const auto& leaf,uint32_t first){return leaf.firstIndex<first;});
            uint64_t cursor=range.firstIndex;
            while(cursor<end){
                if(it==leaves.end()||it->firstIndex!=cursor||!it->indexCount||
                   cursor+it->indexCount>end)return false;
                const auto& gpu=(*binding.residentRanges)[size_t(it-leaves.begin())];
                if(gpu.indexCount!=it->indexCount||!append(gpu.firstIndex,gpu.indexCount))return false;
                cursor+=it->indexCount;++it;
            }
        }
        out.swap(staged);return true;
    }catch(...){return false;}
}
// Shared exact leaf world AABB for directional and perspective VSM.
// Parent approximations or camera-selected cuts never enter this proof.
inline bool sunVsmStrataLeafWorldBounds(const SunVsmStrataLeaf& leaf,
        const mat4& world,SunVsmWorldBounds& out){
    out={};
    if(!leaf.local.valid())return false;
    for(float a:world.m)if(!std::isfinite(a))return false;
    if(world.m[3]!=0||world.m[7]!=0||world.m[11]!=0||world.m[15]!=1)return false;
    SunVsmWorldBounds box{{1e30f,1e30f,1e30f},{-1e30f,-1e30f,-1e30f}};
    for(int i=0;i<8;++i){
        const auto v=world.transformPoint({i&1?leaf.local.hi.x:leaf.local.lo.x,
            i&2?leaf.local.hi.y:leaf.local.lo.y,i&4?leaf.local.hi.z:leaf.local.lo.z});
        if(!sunVsmFinitePoint(v))return false;
        box.lo=min3(box.lo,v);box.hi=max3(box.hi,v);
    }
    if(!box.valid())return false;
    out=box;return true;
}
// Preproject once per immutable caster/view, then use the same conservative
// intersection predicate as ordinary VSM caster records.
inline bool sunVsmProjectStrataLeaves(std::span<const SunVsmStrataLeaf> leaves,
        const mat4& world,const SunVsmProjection& projection,std::vector<SunVsmBounds>& out){
    out.clear();
    if(leaves.empty()||leaves.size()>kSunVsmMaxStrataLeaves||!projection.valid())return false;
    for(float a:world.m)if(!std::isfinite(a))return false;
    if(world.m[3]!=0||world.m[7]!=0||world.m[11]!=0||world.m[15]!=1)return false;
    try{
        std::vector<SunVsmBounds> staged;staged.reserve(leaves.size());
        for(const auto& leaf:leaves){
            SunVsmWorldBounds box;
            if(!sunVsmStrataLeafWorldBounds(leaf,world,box))return false;
            const auto bounds=projection.projectBounds(box);
            if(!bounds.valid())return false;
            staged.push_back(bounds);
        }
        out.swap(staged);return true;
    }catch(...){return false;}
}
inline bool sunVsmSelectStrataPageRanges(std::span<const SunVsmStrataLeaf> leaves,
        std::span<const SunVsmBounds> projected,SunVsmPage page,
        std::vector<SunVsmStrataPageRange>& out){
    out.clear();
    if(!page.valid()||leaves.empty()||leaves.size()!=projected.size()||
       leaves.size()>kSunVsmMaxStrataLeaves)return false;
    try{
        std::vector<SunVsmStrataPageRange> selected;
        for(size_t i=0;i<leaves.size();++i){
            const auto& leaf=leaves[i];
            const uint64_t end=uint64_t(leaf.firstIndex)+leaf.indexCount;
            if(!leaf.indexCount||leaf.indexCount%3||end>UINT32_MAX||!projected[i].valid()||
               (i&&uint64_t(leaves[i-1].firstIndex)+leaves[i-1].indexCount>leaf.firstIndex))return false;
            if(!projected[i].touches(page))continue;
            if(!selected.empty()&&uint64_t(selected.back().firstIndex)+selected.back().indexCount==leaf.firstIndex)
                selected.back().indexCount+=leaf.indexCount;
            else selected.push_back({leaf.firstIndex,leaf.indexCount});
        }
        out.swap(selected);return true; // empty is a fully verified empty page
    }catch(...){return false;}
}
// Advisory streaming demand only. Direct feedback requests precede the
// halo in the existing ranked list. Bounds and work budgets are independent
// of GPU upload budgets; missing leaves never change raster completeness.
struct SunVsmStrataDemandHit {uint32_t node=0;float priority=0;};
inline bool sunVsmCollectStrataDemandHits(std::span<const SunVsmStrataLeaf> leaves,
        std::span<const SunVsmBounds> projected,std::span<const SunVsmRequest> requests,
        const SunVsmFrame& frame,size_t& remainingTests,size_t limit,
        std::vector<SunVsmStrataDemandHit>& out){
    out.clear();
    if(!frame.valid()||leaves.empty()||leaves.size()!=projected.size()||
       leaves.size()>kSunVsmMaxStrataLeaves)return false;
    const size_t pageCount=std::min(requests.size(),size_t(32));
    if(!pageCount||!limit)return true;
    try{
        std::vector<SunVsmStrataDemandHit> hits;
        for(size_t i=0;i<leaves.size();++i){
            if(!projected[i].valid()||leaves[i].node==strata::invalidNode)return false;
            for(size_t j=0;j<pageCount;++j){
                if(!remainingTests)return false;
                --remainingTests;
                if(!frame.contains(requests[j].page)||!projected[i].touches(requests[j].page))continue;
                // Always below ordinary camera/shadow/reflection priorities
                // (2 or 3). Rank earlier receiver requests ahead of later ones.
                hits.push_back({leaves[i].node,1.f-float(j)/64.f});
                break;
            }
        }
        std::sort(hits.begin(),hits.end(),[](const auto& a,const auto& b){
            return a.priority!=b.priority?a.priority>b.priority:a.node<b.node;
        });
        if(hits.size()>limit)hits.resize(limit);
        out.swap(hits);return true;
    }catch(...){return false;}
}
// A transient light-plane BVH over already proven full-resolution leaves.
// Spatial partitioning does not depend on index order or camera LOD. Internal
// bounds are unions of projected children, not simplified parent geometry.
class SunVsmStrataPageTree {
public:
    bool build(std::span<const SunVsmStrataLeaf> leaves,
               std::span<const SunVsmBounds> projected){
        nodes_.clear();order_.clear();leafCount_=0;
        if(leaves.empty()||leaves.size()!=projected.size()||
           leaves.size()>kSunVsmMaxStrataLeaves)return false;
        try{
            order_.resize(leaves.size());
            for(size_t i=0;i<leaves.size();++i){
                const auto& leaf=leaves[i];
                if(!projected[i].valid()||!leaf.indexCount||leaf.indexCount%3||
                   uint64_t(leaf.firstIndex)+leaf.indexCount>UINT32_MAX||
                   (i&&uint64_t(leaves[i-1].firstIndex)+leaves[i-1].indexCount>leaf.firstIndex)){
                    nodes_.clear();order_.clear();return false;
                }
                order_[i]=uint32_t(i);
            }
            nodes_.reserve(leaves.size()*2-1);
            buildNode(projected,0,uint32_t(leaves.size()));
            leafCount_=leaves.size();return true;
        }catch(...){nodes_.clear();order_.clear();return false;}
    }
    bool valid()const noexcept{return leafCount_!=0&&!nodes_.empty();}
    // A work-limit refusal is transactional: no partial list may reach raster.
    bool select(std::span<const SunVsmStrataLeaf> leaves,
            std::span<const SunVsmBounds> projected,SunVsmPage page,
            std::vector<SunVsmStrataPageRange>& out,size_t& visits,
            size_t maxVisits=2*kSunVsmMaxStrataLeaves)const{
        out.clear();visits=0;
        if(!valid()||!page.valid()||leaves.size()!=leafCount_||
           projected.size()!=leafCount_)return false;
        try{
            std::vector<uint32_t> hits;
            std::array<uint32_t,32> stack{};
            size_t pending=1;stack[0]=0;
            while(pending){
                if(visits>=maxVisits)return false;
                const auto& n=nodes_[stack[--pending]];++visits;
                if(!n.bounds.touches(page))continue;
                if(n.count){
                    for(uint32_t i=n.first;i<n.first+n.count;++i){
                        if(visits>=maxVisits)return false;
                        ++visits;
                        const auto id=order_[i];
                        if(projected[id].touches(page))hits.push_back(id);
                    }
                }else{
                    if(pending+2>stack.size())return false;
                    stack[pending++]=n.left;stack[pending++]=n.right;
                }
            }
            std::sort(hits.begin(),hits.end()); // original index order
            std::vector<SunVsmStrataPageRange> selected;
            for(const auto id:hits){
                const auto& leaf=leaves[id];
                if(!selected.empty()&&uint64_t(selected.back().firstIndex)+selected.back().indexCount==leaf.firstIndex)
                    selected.back().indexCount+=leaf.indexCount;
                else selected.push_back({leaf.firstIndex,leaf.indexCount});
            }
            out.swap(selected);return true;
        }catch(...){return false;}
    }
private:
    struct Node{
        SunVsmBounds bounds{};
        uint32_t first=0,count=0,left=0,right=0;
    };
    uint32_t buildNode(std::span<const SunVsmBounds> projected,uint32_t first,uint32_t count){
        const auto id=uint32_t(nodes_.size());
        Node n; n.bounds=projected[order_[first]];
        for(uint32_t i=first+1;i<first+count;++i){
            const auto& b=projected[order_[i]];
            n.bounds.minX=std::min(n.bounds.minX,b.minX);n.bounds.minY=std::min(n.bounds.minY,b.minY);
            n.bounds.maxX=std::max(n.bounds.maxX,b.maxX);n.bounds.maxY=std::max(n.bounds.maxY,b.maxY);
        }
        nodes_.push_back(n);
        if(count<=4){nodes_[id].first=first;nodes_[id].count=count;return id;}
        const bool x=n.bounds.maxX-n.bounds.minX>=n.bounds.maxY-n.bounds.minY;
        const uint32_t mid=first+count/2;
        std::nth_element(order_.begin()+first,order_.begin()+mid,order_.begin()+first+count,
            [&](uint32_t a,uint32_t b){
                const auto& aa=projected[a];const auto& bb=projected[b];
                const double ca=x?aa.minX*.5+aa.maxX*.5:aa.minY*.5+aa.maxY*.5;
                const double cb=x?bb.minX*.5+bb.maxX*.5:bb.minY*.5+bb.maxY*.5;
                return ca!=cb?ca<cb:a<b;
            });
        const auto left=buildNode(projected,first,mid-first);
        const auto right=buildNode(projected,mid,first+count-mid);
        nodes_[id].left=left;nodes_[id].right=right;return id;
    }
    std::vector<Node> nodes_;
    std::vector<uint32_t> order_;
    size_t leafCount_=0;
};
} // namespace aiverse::render
