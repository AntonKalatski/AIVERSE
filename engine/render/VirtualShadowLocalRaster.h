// Opt-in local shadow bank raster owner. The host supplies a complete,
// immutable caster roster and a checked depth encoder; no camera/game
// dependency, no second allocator and no hidden scene traversal.
#pragma once
#include "VirtualShadowLocalProjection.h"
#include <functional>
#include <span>
#include <vector>

namespace aiverse::render {
struct LocalShadowProjectionSet {
    LocalShadowFrame frame{};
    std::array<LocalShadowProjection,kLocalShadowLayers> projections{};
    bool valid()const{
        if(!frame.valid())return false;
        for(size_t i=0;i<frame.maps.size();++i){
            const auto& id=frame.maps[i];
            if(!id.valid()){
                if(projections[i].map.valid())return false;
            }else if(!projections[i].valid()||projections[i].map!=id)return false;
        }
        return true;
    }
    const LocalShadowProjection* find(LocalShadowPage page)const{
        return frame.contains(page)?&projections[size_t(page.layer)]:nullptr;
    }
};
inline bool localShadowSameProjection(const LocalShadowProjection& a,const LocalShadowProjection& b){
    mat4 x,y;
    if(a.map!=b.map||!a.matrix(true,x)||!b.matrix(true,y))return false;
    return std::equal(x.m,x.m+16,y.m);
}
struct LocalShadowRasterCaster {
    uint64_t token=0; // host-owned draw identity, current update only
    LocalShadowWorldBounds bounds{};
};
struct LocalShadowRasterStats {
    size_t projectedCasters=0,testedCasters=0,encodedCasters=0;
};
class LocalShadowRasterBank {
public:
    using Binding=VirtualShadowDepthBinding<LocalShadowFrame>;
    using Change=VirtualShadowCasterChange<LocalShadowBounds>;
    using Draw=std::function<bool(gfx::Device&,uint64_t,const mat4&)>;
    // Optional page-aware consumer of the same certified caster token.
    // It may select exact subranges, never omit an uncertified caster.
    using PageDraw=std::function<bool(gfx::Device&,uint64_t,const mat4&,LocalShadowPage)>;
    using PageBoundary=std::function<bool(const mat4&)>;
    bool initialize(gfx::Device& d,int physicalPages){
        if(device_)return false;
        // Keep ownership even when initialization is partial; explicit
        // releaseAfterIdle is required before reuse.
        device_=&d;return atlas_.initialize(d,physicalPages);
    }
    const VirtualShadowDepthStats& depthStats()const{return atlas_.stats();}
    const LocalShadowRasterStats& rasterStats()const{return stats_;}

    // Complete changes/exclusions are explicitly host-certified. An invalid
    // update poisons history, so a later valid update cannot reuse old depth.
    Binding update(gfx::Device& d,const LocalShadowProjectionSet& set,
            std::span<const LocalShadowRequest> requests,size_t budget,
            std::span<const LocalShadowRasterCaster> casters,
            std::span<const Change> changes,std::span<const LocalShadowBounds> excluded,
            bool complete,bool invalidateAll,const Draw& draw,const PageDraw& pageDraw={},
            const PageBoundary& beginPage={},const PageBoundary& finishPage={}){
        stats_={};
        const bool reset=!historyValid_||invalidateAll;
        historyValid_=false;
        if(device_!=&d||!d.gpuHealthy()||!complete||!draw||!set.valid()||casters.size()>65536||
           changes.size()>256||excluded.size()>kVirtualShadowMaxExcludedBounds)return {};
        // An unchanged identity is a promise of an unchanged projection.
        // Refuse rather than publish an old page with a different matrix.
        if(previous_.frame.valid()){
            for(size_t i=0;i<set.frame.maps.size();++i){
                const auto& id=set.frame.maps[i];
                if(!id.valid())continue;
                for(size_t j=0;j<previous_.frame.maps.size();++j)
                    if(id==previous_.frame.maps[j]&&
                       !localShadowSameProjection(set.projections[i],previous_.projections[j]))
                        return {};
            }
        }
        struct Projected {uint64_t token;LocalShadowBounds bounds;};
        std::array<std::vector<Projected>,kLocalShadowLayers> projected;
        try{
            for(const auto& caster:casters){
                if(!caster.token||!caster.bounds.valid())return {};
                for(size_t i=0;i<set.frame.maps.size();++i){
                    if(!set.frame.maps[i].valid())continue;
                    LocalShadowBounds bounds;
                    const auto coverage=set.projections[i].projectBounds(caster.bounds,bounds);
                    if(coverage==LocalShadowCoverage::Invalid)return {};
                    if(coverage==LocalShadowCoverage::Intersects){
                        projected[i].push_back({caster.token,bounds});++stats_.projectedCasters;
                    }
                }
            }
        }catch(...){return {};}
        const auto binding=atlas_.update(set.frame,requests,budget,changes,reset,
            [&](gfx::Device& gpu,const LocalShadowDepthAtlas::RasterPage& page){
                const auto* projection=set.find(page.page);
                mat4 matrix;
                if(!projection||!projection->pageMatrix(page.page,gpu.info().clipDepthZeroToOne,matrix))
                    return false;
                if(beginPage&&!beginPage(matrix))return false;
                for(const auto& caster:projected[size_t(page.page.layer)]){
                    ++stats_.testedCasters;
                    if(!caster.bounds.touches(page.page))continue;
                    if(!(pageDraw?pageDraw(gpu,caster.token,matrix,page.page):
                                    draw(gpu,caster.token,matrix)))return false;
                    ++stats_.encodedCasters;
                }
                return !finishPage||finishPage(matrix);
            },excluded);
        // Only a sampleable frame certifies this history. During warm-up
        // pending pages must survive: an accepted update without a ready
        // binding is still valid when its page-table transfer completed.
        if(atlas_.stats().frameFence==d.gpuSubmissionFence()&&atlas_.stats().tableReady){
            previous_=set;historyValid_=true;
        }
        return binding;
    }
    void releaseAfterIdle(){atlas_.releaseAfterIdle();device_=nullptr;previous_={};historyValid_=false;stats_={};}
private:
    gfx::Device* device_=nullptr;
    LocalShadowDepthAtlas atlas_;
    LocalShadowProjectionSet previous_{};
    bool historyValid_=false;
    LocalShadowRasterStats stats_{};
};
} // namespace aiverse::render
