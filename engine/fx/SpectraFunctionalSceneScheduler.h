// Native presentation registry and bounded camera admission. No ECS handles or simulation authority.
#pragma once
#include "SpectraFunctionalBatchTiles.h"
#include "SpectraFunctionalAssetTypes.h"
#include "engine/spatial/CenterCellClusters.h"
#include <map>
#include <string>
#include <vector>
namespace aiverse::spectra::functional {
struct SceneFunctionalSource {
    std::string identity,effect;
    uint32_t revision=0;
    float3 anchor{};
    float scale=1;
};
struct SceneFunctionalStats {
    size_t tracked=0,inactive=0,invalid=0,candidates=0,visible=0,admitted=0,deferred=0;
    size_t worldCells=0,visibleCells=0;
    unsigned parts=0,masks=0;
};
struct SceneFunctionalPlan {
    std::array<Definition,kBatchEffects> definitions{};
    std::array<float,kBatchEffects> seconds{},levels{};
    std::array<bool,kBatchEffects> filtered{};
    std::array<std::string,kBatchEffects> identities{};
    size_t count=0;
    unsigned primarySteps=0,shadowSteps=0;
    SceneFunctionalStats stats{};
    // Construct borrowed pointers only after the plan is in its final location.
    std::array<BatchSource,kBatchEffects> sources()const{
        std::array<BatchSource,kBatchEffects> result{};
        for(size_t i=0;i<count;++i)result[i]={&definitions[i],seconds[i],levels[i],filtered[i]};
        return result;
    }
};
// Visibility is a priority hint, not a shadow-culling decision.
// Ambiguous eye-plane projections are always high priority.
inline bool sceneFunctionalOnScreen(float3 lo,float3 hi,const render::mat4& vp){
    bool left=true,right=true,bottom=true,top=true;
    for(unsigned i=0;i<8;++i){
        const auto q=vp*render::float4{(i&1)?hi.x:lo.x,(i&2)?hi.y:lo.y,(i&4)?hi.z:lo.z,1};
        if(!std::isfinite(q.x)||!std::isfinite(q.y)||!std::isfinite(q.w)||q.w<=1e-5f)return true;
        left&=q.x< -1.15f*q.w;right&=q.x>1.15f*q.w;
        bottom&=q.y< -1.15f*q.w;top&=q.y>1.15f*q.w;
    }
    return !(left||right||bottom||top);
}
// Fraction of the projected bounding rectangle inside the viewport.
// Used only for ranking; not a visibility or occlusion proof.
inline float sceneFunctionalCoverage(float3 lo,float3 hi,const render::mat4& vp){
    float minX=1e30f,minY=1e30f,maxX=-1e30f,maxY=-1e30f;
    for(unsigned i=0;i<8;++i){
        const auto q=vp*render::float4{(i&1)?hi.x:lo.x,(i&2)?hi.y:lo.y,(i&4)?hi.z:lo.z,1};
        if(!std::isfinite(q.x)||!std::isfinite(q.y)||!std::isfinite(q.w)||q.w<=1e-5f)return 1;
        const float x=q.x/q.w,y=q.y/q.w;
        if(!std::isfinite(x)||!std::isfinite(y))return 1;
        minX=std::min(minX,x);maxX=std::max(maxX,x);minY=std::min(minY,y);maxY=std::max(maxY,y);
    }
    const auto fraction=[](float a,float b){
        if(b<=a)return a>=-1&&a<=1?1.f:0.f;
        return std::clamp((std::min(1.f,b)-std::max(-1.f,a))/(b-a),0.f,1.f);
    };
    return fraction(minX,maxX)*fraction(minY,maxY);
}
class SceneFunctionalScheduler {
public:
    SceneFunctionalScheduler()=default;
    SceneFunctionalScheduler(const SceneFunctionalScheduler&)=delete;
    SceneFunctionalScheduler& operator=(const SceneFunctionalScheduler&)=delete;
    static constexpr size_t maxSources=4096,maxAssets=256;
    bool registerAsset(const std::string& name,const SceneFunctionalAsset& a){
        if(name.empty()||name.size()>512||!a.valid()||assets_.size()>=maxAssets)return false;
        return assets_.emplace(name,a).second;
    }
    bool hasAsset(const std::string& name)const{return assets_.count(name)!=0;}
    const SceneFunctionalAsset* asset(const std::string& name)const{auto it=assets_.find(name);return it==assets_.end()?nullptr:&it->second;}
    void unregisterAsset(const std::string& name){
        invalidateBounds();
        for(auto it=entries_.begin();it!=entries_.end();)if(it->second.row.effect==name)it=entries_.erase(it);else ++it;
        assets_.erase(name);
    }
    void clear(){invalidateBounds();entries_.clear();clock_=0;}
    size_t size()const{return entries_.size();}
    // A complete visible snapshot replaces the previous snapshot atomically.
    // Failed snapshots fail closed rather than retaining hidden/stale sources.
    bool synchronize(const std::vector<SceneFunctionalSource>& rows){
        invalidateBounds();
        if(rows.size()>maxSources){entries_.clear();return false;}
        std::map<std::string,Entry> next;
        for(const auto& row:rows){
            if(row.identity.empty()||row.identity.size()>512||!hasAsset(row.effect)||
               !volume::bounded(row.anchor,1e6f)||!volume::between(row.scale,.001f,100)){entries_.clear();return false;}
            const auto prior=entries_.find(row.identity);
            const double start=prior!=entries_.end()&&prior->second.row.effect==row.effect&&prior->second.row.revision==row.revision?prior->second.start:clock_;
            if(!next.emplace(row.identity,Entry{row,start}).second){entries_.clear();return false;}
        }
        entries_=std::move(next);return true;
    }
    void advance(float dt){if(std::isfinite(dt)&&dt>0){clock_+=std::min(dt,.1f);invalidateBounds();}}
    bool plan(const render::mat4& vp,float3 camera,unsigned width,unsigned height,
              const ScreenQualityPolicy& policy,unsigned steps,unsigned shadows,SceneFunctionalPlan& out)const{
        if(!width||!height||!volume::bounded(camera,1e7f)||!policy.valid()||!steps||steps>128||shadows>8)return false;
        refreshBounds();
        struct Candidate {const CachedSource* cached;bool visible;double score;float pixels;};
        std::vector<Candidate> candidates;candidates.reserve(bounds_.size());
        SceneFunctionalPlan next;next.stats.tracked=entries_.size();
        next.stats.inactive=inactive_;next.stats.invalid=invalid_;next.stats.worldCells=cells_.size();
        for(const auto& item:cells_.clusters()){
            const auto& cell=item.second;
            const bool cellVisible=sceneFunctionalOnScreen(fromArray(cell.lo),fromArray(cell.hi),vp);
            next.stats.visibleCells+=cellVisible;
            for(size_t id:cell.members){
                const auto& b=bounds_[id];
                const bool visible=cellVisible&&sceneFunctionalOnScreen(b.lo,b.hi,vp);
                const auto delta=(b.lo+b.hi)*.5f-camera;
                const double distance=std::sqrt(double(render::dot(delta,delta)));
                // For offscreen candidates the coarse world-space extent/distance
                // is sufficient to rank reserve shadow contributors.
                const float pixels=visible?projectedVolumePixels(b.lo,b.hi,vp,width,height):
                    float(std::min(4096.,double(render::length(b.hi-b.lo))*std::max(width,height)/(1.+distance)));
                const double coverage=visible?sceneFunctionalCoverage(b.lo,b.hi,vp):0.;
                const double score=b.asset->priority*(1.+std::min(double(pixels),4096.))*(.15+.85*coverage)/(1.+.01*distance);
                candidates.push_back({&b,visible,score,pixels});next.stats.visible+=visible;
            }
        }
        next.stats.candidates=candidates.size();
        std::sort(candidates.begin(),candidates.end(),[](const Candidate& a,const Candidate& b){
            if(a.visible!=b.visible)return a.visible>b.visible;
            if(a.score!=b.score)return a.score>b.score;
            return a.cached->entry->row.identity<b.cached->entry->row.identity;
        });
        // Never split overlapping media into approximate separately composited
        // batches. Retain all logical sources; report deferred optical sources.
        for(const auto& c:candidates){
            if(next.count>=kBatchEffects){++next.stats.deferred;continue;}
            const auto& b=*c.cached;
            auto d=placed(b.entry->row,b.asset->definition);
            float level=b.asset->level;unsigned primary=steps,shadow=shadows,parts=b.parts,masks=b.masks;
            if(policy.enabled){
                // Offscreen ranking was approximate; actual admitted LOD uses projection.
                const float pixels=c.visible?c.pixels:projectedVolumePixels(b.lo,b.hi,vp,width,height);
                ScreenQualityDecision q;
                if(!chooseScreenQuality(policy,pixels,unsigned(std::ceil(level)),steps,shadows,{},q))return false;
                level=std::min(level,q.detailLevel);primary=q.steps;shadow=q.shadowSteps;
                if(level!=b.asset->level){
                    GpuProgram p;if(!compileGpuProgramContinuous(d,b.seconds,level,p)){++next.stats.invalid;continue;}
                    if(!p.count){++next.stats.inactive;continue;}parts=p.count;masks=p.maskCount;
                }
            }
            if(next.stats.parts+parts>kBatchParts||next.stats.masks+masks>kBatchMasks){++next.stats.deferred;continue;}
            const auto i=next.count++;
            next.definitions[i]=std::move(d);next.seconds[i]=b.seconds;next.levels[i]=level;next.filtered[i]=b.asset->filtered;
            next.identities[i]=b.entry->row.identity;next.stats.parts+=parts;next.stats.masks+=masks;
            next.primarySteps=std::max(next.primarySteps,primary);next.shadowSteps=std::max(next.shadowSteps,shadow);
        }
        next.stats.admitted=next.count;out=std::move(next);return true;
    }
private:
    struct Entry {SceneFunctionalSource row;double start=0;};
    static Definition placed(const SceneFunctionalSource& row,const Definition& base){
        auto d=base;d.origin=row.anchor+base.origin*row.scale;d.drift=base.drift*row.scale;d.scale=base.scale*row.scale;return d;
    }
    struct CachedSource {const Entry* entry;const SceneFunctionalAsset* asset;float seconds;float3 lo,hi;unsigned parts,masks;};
    static float3 fromArray(const std::array<float,3>& v){return {v[0],v[1],v[2]};}
    void invalidateBounds(){dirty_=true;bounds_.clear();cells_.clear();}
    // Owner-thread only. Store compact bounds rather than an entire packed
    // program for every instance. Reused across camera plans until next sync/tick.
    void refreshBounds()const{
        if(!dirty_)return;
        bounds_.clear();cells_.clear();inactive_=invalid_=0;bounds_.reserve(entries_.size());
        for(const auto& item:entries_){
            const auto& e=item.second;const auto& a=assets_.at(e.row.effect);
            const auto d=placed(e.row,a.definition);
            const float seconds=float(std::min(double(kMaxTime),std::max(0.,clock_-e.start)));
            GpuProgram p;if(!compileGpuProgramContinuous(d,seconds,a.level,p)){++invalid_;continue;}
            if(!p.count){++inactive_;continue;}
            // SPATIUM loose cluster grid: 32 m cells keyed by bounds centre.
            if(!cells_.insert({p.lo.x,p.lo.y,p.lo.z},{p.hi.x,p.hi.y,p.hi.z},bounds_.size())){++invalid_;continue;}
            bounds_.push_back({&e,&a,seconds,p.lo,p.hi,p.count,p.maskCount});
        }
        dirty_=false;
    }
    mutable bool dirty_=true;
    mutable size_t inactive_=0,invalid_=0;
    mutable std::vector<CachedSource> bounds_;
    mutable spatial::CenterCellClusters<3,float> cells_{32.};
    std::map<std::string,SceneFunctionalAsset> assets_;
    std::map<std::string,Entry> entries_;double clock_=0;
};
} // namespace aiverse::spectra::functional
