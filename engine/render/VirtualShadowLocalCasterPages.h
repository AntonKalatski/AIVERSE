// Local-light consumer of the same original caster records used by the
// directional reference path. No second scene submission, LOD alias or
// shadow geometry upload. Local cache history is independent of sun space.
#pragma once
#include "SunShadowCasterPages.h"
#include "VirtualShadowLocalRaster.h"
#include <map>

namespace aiverse::render {
inline constexpr int kLocalVsmReferencePhysicalPages=256;
inline size_t virtualShadowDirectionalQuota(size_t total,bool directional,bool local,uint64_t fence){
    if(!directional)return 0;
    if(!local)return total;
    // Alternate the odd job (including a one-job budget).
    return total/2+((total%2)&&(fence%2==0)?1:0);
}
// Per-view budgets. A refusal retains the original full-resolution
// primitive; no upload or residency mutation in a depth encoder.
inline constexpr size_t kLocalVsmMaxProjectedStrataLeaves=65536;
inline constexpr size_t kLocalVsmMaxStrataLeafTests=262144;
struct LocalVsmStrataProjection {
    VirtualShadowMapIdentity map{};
    struct Leaf { LocalShadowCoverage coverage=LocalShadowCoverage::Invalid; LocalShadowBounds bounds{}; };
    std::vector<Leaf> leaves;
};
inline bool localVsmProjectStrataLeaves(std::span<const SunVsmStrataLeaf> leaves,
        const mat4& world,const LocalShadowProjection& projection,LocalVsmStrataProjection& out){
    out={};
    if(leaves.empty()||leaves.size()>kSunVsmMaxStrataLeaves||!projection.valid())return false;
    try{
        LocalVsmStrataProjection staged;staged.map=projection.map;
        staged.leaves.reserve(leaves.size());
        for(size_t i=0;i<leaves.size();++i){
            const auto& leaf=leaves[i];
            if(!leaf.indexCount||leaf.indexCount%3||uint64_t(leaf.firstIndex)+leaf.indexCount>UINT32_MAX||
               (i&&uint64_t(leaves[i-1].firstIndex)+leaves[i-1].indexCount>leaf.firstIndex))return false;
            SunVsmWorldBounds box;
            if(!sunVsmStrataLeafWorldBounds(leaf,world,box))return false;
            LocalVsmStrataProjection::Leaf item;
            item.coverage=projection.projectBounds({box.lo,box.hi},item.bounds);
            if(item.coverage==LocalShadowCoverage::Invalid)return false;
            staged.leaves.push_back(item);
        }
        out=std::move(staged);return true;
    }catch(...){return false;}
}
inline bool localVsmSelectStrataPageRanges(std::span<const SunVsmStrataLeaf> leaves,
        const LocalVsmStrataProjection& projected,LocalShadowPage page,size_t& remainingTests,
        std::vector<SunVsmStrataPageRange>& out){
    out.clear();
    if(!page.valid()||page.map!=projected.map||leaves.empty()||
       leaves.size()!=projected.leaves.size()||leaves.size()>kSunVsmMaxStrataLeaves||
       leaves.size()>remainingTests)return false;
    remainingTests-=leaves.size(); // whole selection or original primitive
    try{
        std::vector<SunVsmStrataPageRange> selected;
        for(size_t i=0;i<leaves.size();++i){
            const auto& leaf=leaves[i];const auto& p=projected.leaves[i];
            if(!leaf.indexCount||leaf.indexCount%3||uint64_t(leaf.firstIndex)+leaf.indexCount>UINT32_MAX||
               (i&&uint64_t(leaves[i-1].firstIndex)+leaves[i-1].indexCount>leaf.firstIndex))return false;
            if(p.coverage==LocalShadowCoverage::Outside)continue;
            if(p.coverage!=LocalShadowCoverage::Intersects||!p.bounds.valid()||p.bounds.map!=page.map)return false;
            if(!p.bounds.touches(page))continue;
            if(!selected.empty()&&uint64_t(selected.back().firstIndex)+selected.back().indexCount==leaf.firstIndex)
                selected.back().indexCount+=leaf.indexCount;
            else selected.push_back({leaf.firstIndex,leaf.indexCount});
        }
        out.swap(selected);return true;
    }catch(...){return false;}
}
struct LocalVsmCasterPageStats{
    size_t casters=0,changedCasters=0,dirtyRegions=0,excludedRegions=0,pageBudget=0;
    bool complete=false,fullInvalidation=false,sampleBindingReady=false;
    VirtualShadowDepthStats depth{};
    LocalShadowRasterStats raster{};
    SunVsmInstanceBatchStats animationBatches{};
    uint64_t encodedTriangles=0,strataTrianglesAvoided=0;
    size_t strataProjectedLeaves=0,strataLeafTests=0,strataPageSelections=0,strataRangeDraws=0;
    size_t strataBudgetFallbacks=0,strataStreamedFallbacks=0;
};
class LocalVsmCasterPages {
public:
    using Binding=LocalShadowRasterBank::Binding;
    using Draw=SunVsmCasterPages::Draw;
    using InstanceDraw=SunVsmCasterPages::InstanceDraw;
    explicit LocalVsmCasterPages(int physicalPages=kLocalVsmReferencePhysicalPages):physicalPages_(physicalPages){}
    void begin(){binding_={};stats_={};}
    void suspend(){begin();previous_.clear();epoch_=0;}
    const LocalVsmCasterPageStats& stats()const{return stats_;}
    Binding bindingForFrame(uint64_t fence)const{
        return binding_.valid()&&binding_.frameFence==fence?binding_:Binding{};
    }
    const LocalShadowProjectionSet& projections()const{return projections_;}
    bool update(gfx::Device& d,const LocalShadowProjectionSet& set,
        std::span<const SunVsmCasterDraw> draws,std::span<const SunVsmWorldBounds> excludedWorld,
        const SunVsmWorldBounds& envelope,uint64_t epoch,
        std::span<const LocalShadowRequest> requests,size_t jobs,bool complete,const Draw& draw,
        const InstanceDraw& instanceDraw={},size_t instanceLimit=0){
        begin();stats_.pageBudget=jobs;
        const auto fence=d.gpuSubmissionFence();
        if(!fence||fence<=lastFence_){suspend();return false;}
        lastFence_=fence;
        if(!complete||!epoch||!set.valid()||!envelope.valid()||!draw||
           draws.size()>kSunVsmMaxCasters){suspend();return false;}
        try{
            std::vector<SunVsmCasterDraw> current(draws.begin(),draws.end());
            std::vector<LocalShadowRasterCaster> casters;
            casters.reserve(current.size());
            for(size_t i=0;i<current.size();++i){
                auto& r=current[i];
                if(!r.valid()||!sunVsmContainsBounds(envelope,r.bounds())){suspend();return false;}
                const auto b=r.bounds();
                casters.push_back({uint64_t(i+1),{b.lo,b.hi}});
                r.strataLeaves={}; // history does not retain sidecar ownership
            }
            std::vector<LocalShadowBounds> excluded;
            for(const auto& b:excludedWorld){
                if(!sunVsmContainsBounds(envelope,b)){suspend();return false;}
                for(size_t i=0;i<set.frame.maps.size();++i){
                    if(!set.frame.maps[i].valid())continue;
                    LocalShadowBounds projected;
                    const auto c=set.projections[i].projectBounds({b.lo,b.hi},projected);
                    if(c==LocalShadowCoverage::Invalid){suspend();return false;}
                    if(c==LocalShadowCoverage::Intersects){
                        if(excluded.size()>=kVirtualShadowMaxExcludedBounds){suspend();return false;}
                        excluded.push_back(projected);
                    }
                }
            }
            std::sort(current.begin(),current.end());
            bool full=epoch_!=epoch;
            std::vector<LocalShadowRasterBank::Change> changes;
            auto dirty=[&](const SunVsmCasterDraw& r){
                ++stats_.changedCasters;
                if(full)return;
                const auto b=r.bounds();
                for(size_t i=0;i<set.frame.maps.size();++i){
                    if(!set.frame.maps[i].valid())continue;
                    LocalShadowBounds projected;
                    const auto c=set.projections[i].projectBounds({b.lo,b.hi},projected);
                    if(c==LocalShadowCoverage::Invalid||changes.size()>=kSunVsmMaxCasterChanges){
                        full=true;changes.clear();return;
                    }
                    if(c==LocalShadowCoverage::Intersects)changes.push_back({projected,projected});
                }
            };
            if(!full){
                size_t i=0,j=0;
                while(i<previous_.size()||j<current.size()){
                    if(j==current.size()||(i<previous_.size()&&previous_[i]<current[j]))dirty(previous_[i++]);
                    else if(i==previous_.size()||current[j]<previous_[i])dirty(current[j++]);
                    else{++i;++j;}
                }
            }
            stats_.casters=current.size();stats_.dirtyRegions=changes.size();
            stats_.excludedRegions=excluded.size();stats_.fullInvalidation=full;stats_.complete=true;
            if(!attempted_&&jobs&&!requests.empty()){
                attempted_=true;ready_=bank_.initialize(d,physicalPages_);
            }
            if(!ready_){previous_.clear();epoch_=0;return false;}
            // Lazy per-caster/per-light-face projection; previous history
            // deliberately has no live leaf binding. No persistent cache of
            // streamed offsets or partial page results.
            std::map<std::pair<size_t,int>,LocalVsmStrataProjection> projected;
            size_t remainingProjection=kLocalVsmMaxProjectedStrataLeaves;
            size_t remainingTests=kLocalVsmMaxStrataLeafTests;
            std::vector<SunVsmStrataPageRange> selected,resolved;
            SunVsmPageAnimationBatch batch(draw,instanceDraw,instanceLimit,stats_.animationBatches);
            auto fullDraw=[&](gfx::Device&,uint64_t token,const mat4& matrix){
                if(!token||token>draws.size())return false;
                const auto& original=draws[size_t(token-1)];
                if(!batch.append(original,matrix))return false;
                stats_.encodedTriangles+=original.indexCount/3;return true;
            };
            binding_=bank_.update(d,set,requests,jobs,casters,changes,excluded,true,full,fullDraw,
                [&](gfx::Device& gpu,uint64_t token,const mat4& matrix,LocalShadowPage page){
                    if(!token||token>draws.size())return false;
                    const size_t slot=size_t(token-1);const auto& original=draws[slot];
                    const auto& leaf=original.strataLeaves;
                    if(original.alphaEpoch||original.vertexStreamRevision||original.animation||!leaf.valid())
                        return fullDraw(gpu,token,matrix);
                    const auto key=std::make_pair(slot,page.layer);
                    auto found=projected.find(key);
                    if(found==projected.end()){
                        if(leaf.leaves->size()>remainingProjection){
                            ++stats_.strataBudgetFallbacks;return fullDraw(gpu,token,matrix);
                        }
                        remainingProjection-=leaf.leaves->size();
                        stats_.strataProjectedLeaves+=leaf.leaves->size();
                        LocalVsmStrataProjection projection;
                        const auto* face=set.find(page);
                        if(face)localVsmProjectStrataLeaves(*leaf.leaves,original.matrix(),*face,projection);
                        found=projected.emplace(key,std::move(projection)).first;
                    }
                    const auto before=remainingTests;
                    if(!localVsmSelectStrataPageRanges(*leaf.leaves,found->second,page,remainingTests,selected)){
                        stats_.strataLeafTests+=before-remainingTests;
                        if(leaf.leaves->size()>before)++stats_.strataBudgetFallbacks;
                        return fullDraw(gpu,token,matrix);
                    }
                    stats_.strataLeafTests+=before-remainingTests;
                    if(!sunVsmResolveStrataRanges(leaf,selected,resolved)){
                        if(leaf.residentRanges)++stats_.strataStreamedFallbacks;
                        return fullDraw(gpu,token,matrix);
                    }
                    uint64_t indices=0;gfx::BufferInfo ib{};
                    bool valid=gpu.bufferInfo(leaf.index,ib);
                    for(const auto& range:resolved){
                        const uint64_t end=uint64_t(range.firstIndex)+range.indexCount;
                        if(end>UINT32_MAX||end*sizeof(uint32_t)>ib.logicalBytes)valid=false;
                        indices+=range.indexCount;
                    }
                    if(!valid||indices>=original.indexCount)return fullDraw(gpu,token,matrix);
                    if(!batch.flush(matrix))return false;
                    // Validate every range before issuing the first draw.
                    // Failed partial encoding invalidates the entire page.
                    for(const auto& range:resolved){
                        auto part=original;part.index=leaf.index;part.firstIndex=range.firstIndex;
                        part.indexCount=range.indexCount;part.strataLeaves={};
                        if(!draw(part,matrix))return false;
                    }
                    ++stats_.strataPageSelections;stats_.strataRangeDraws+=resolved.size();
                    stats_.strataTrianglesAvoided+=(original.indexCount-indices)/3;
                    stats_.encodedTriangles+=indices/3;return true;
                },[&](const mat4&){batch.reset();return true;},
                  [&](const mat4& matrix){return batch.flush(matrix);});
            stats_.depth=bank_.depthStats();stats_.raster=bank_.rasterStats();
            if(stats_.depth.frameFence==fence&&stats_.depth.tableReady){
                previous_.swap(current);epoch_=epoch;projections_=set;
            }else{previous_.clear();epoch_=0;}
            stats_.sampleBindingReady=binding_.valid();return binding_.valid();
        }catch(...){suspend();return false;}
    }
    void releaseAfterIdle(){bank_.releaseAfterIdle();suspend();attempted_=ready_=false;projections_={};lastFence_=0;}
private:
    const int physicalPages_;
    LocalShadowRasterBank bank_;
    Binding binding_{};
    LocalShadowProjectionSet projections_{};
    std::vector<SunVsmCasterDraw> previous_;
    uint64_t epoch_=0,lastFence_=0;
    LocalVsmCasterPageStats stats_{};
    bool attempted_=false,ready_=false;
};
} // namespace aiverse::render
