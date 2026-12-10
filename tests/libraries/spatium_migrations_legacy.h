// Verbatim pre-SPATIUM copies of TerraWeave canopy/shore bucket indices,
// kept only as parity references for tests/libraries/spatium_migrations.cpp.
#pragma once
#include "engine/world/TerraWeaveForestEcology.h"
#include "engine/world/TerraWeaveShoreRecovery.h"
#include "engine/render/Math3D.h"
#include <cstdint>
namespace aiverse::terraweave::legacy_spatium {
using namespace aiverse::terraweave;
class LegacyCanopyIndex {
public:
    explicit LegacyCanopyIndex(
            const std::vector<AnchoredPlant>& plants,
            const std::map<uint32_t,ForestEcologySpecies>& traits,
            const std::map<AnchoredPlantId,ForestEcologyPlantState>& states) {
        if(plants.size()>262144u)
            throw std::length_error("TerraWeave canopy index population limit");
        entries_.reserve(plants.size());
        for(const auto& p:plants) {
            if(p.fallen)continue;
            const AnchoredPlantId id{p.anchor.speciesId,p.anchor.plantKey};
            const auto trait=traits.find(id.speciesId);
            if(trait==traits.end())continue;
            if(const auto state=states.find(id);
               state!=states.end() && state->second.dead)continue;
            const uint32_t maturity=plantAppearance(p.environment).sizePermille;
            const int64_t radius=std::clamp<int64_t>(
                int64_t(p.anchor.roots.radiusCm)*
                trait->second.crownRadiusFactorPermille*
                maturity/1000000ll,60,2000);
            if(radius<=0)continue;
            const size_t index=entries_.size();
            const int64_t estimatedHeight=std::clamp<int64_t>(
                int64_t(p.anchor.roots.radiusCm)*
                (p.anchor.roots.habit==PlantHabit::Tree?8ll:3ll)*
                maturity/1000ll,
                p.anchor.roots.habit==PlantHabit::Tree?150ll:40ll,
                30000ll);
            const int64_t canopyTop=
                int64_t(p.anchor.plantedHeightCm)+estimatedHeight;
            entries_.push_back({id,p.anchor.xCm,p.anchor.zCm,
                                radius,canopyTop,
                                p.anchor.roots.habit});
            const int64_t x0=detail::floorDiv(p.anchor.xCm-radius,3200);
            const int64_t x1=detail::floorDiv(p.anchor.xCm+radius,3200);
            const int64_t z0=detail::floorDiv(p.anchor.zCm-radius,3200);
            const int64_t z1=detail::floorDiv(p.anchor.zCm+radius,3200);
            for(int64_t z=z0;z<=z1;++z)
                for(int64_t x=x0;x<=x1;++x) {
                    auto& bucket=buckets_[{x,z}];
                    // Never throw inside the authoritative tick: a bucket
                    // that is already full is marked saturated and further
                    // crowns are skipped in stable (species,key) order.
                    if(bucket.size()>=kMaxCrownsPerBucket) {
                        saturated_.insert({x,z});
                        continue;
                    }
                    bucket.push_back(index);
                }
        }
    }
    uint32_t lightAt(const AnchoredPlant& subject,
                     uint32_t baseSunPermille)const{
        if(baseSunPermille>1000)
            throw std::invalid_argument("TerraWeave canopy sun range");
        const auto bin=std::pair{
            detail::floorDiv(subject.anchor.xCm,3200),
            detail::floorDiv(subject.anchor.zCm,3200)};
        const auto it=buckets_.find(bin);
        if(it==buckets_.end())return baseSunPermille;
        uint32_t blocked=0;
        const AnchoredPlantId subjectId{
            subject.anchor.speciesId,subject.anchor.plantKey};
        for(const size_t index:it->second) {
            const Entry& crown=entries_[index];
            if(crown.id==subjectId)continue;
            // Canopies of older/larger neighbours suppress understory light.
            // For an equally tall tree the overlap is weaker than for a
            // tall neighbour above a seedling. No float/trig or frame clocks.
            const int64_t dx=crown.x-subject.anchor.xCm;
            const int64_t dz=crown.z-subject.anchor.zCm;
            const uint64_t r2=uint64_t(crown.radius)*crown.radius;
            const uint64_t dist2=uint64_t(dx*dx+dz*dz);
            if(dist2>=r2)continue;
            const uint32_t closeness=uint32_t(
                (r2-dist2)*1000u/r2);
            const uint32_t canopyStrength=
                crown.habit==PlantHabit::Tree?650u:300u;
            const int64_t subjectTop=
                int64_t(subject.anchor.plantedHeightCm)+
                int64_t(subject.anchor.roots.radiusCm)*
                (subject.anchor.roots.habit==PlantHabit::Tree?6ll:2ll);
            const uint32_t tall=crown.canopyTopCm>=subjectTop?
                1000u:300u;
            const uint32_t attenuation=uint32_t(
                uint64_t(closeness)*canopyStrength*tall/1000000ull);
            blocked=std::min<uint32_t>(900,blocked+attenuation);
        }
        return uint32_t(uint64_t(baseSunPermille)*(1000-blocked)/1000);
    }
    static constexpr size_t kMaxCrownsPerBucket=2048u;
    bool saturated(int64_t x,int64_t z)const {
        return saturated_.contains(std::pair{
            detail::floorDiv(x,3200),detail::floorDiv(z,3200)});
    }
    bool occupied(int64_t x,int64_t z,uint32_t spacingCm=120)const {
        const auto bin=std::pair{
            detail::floorDiv(x,3200),detail::floorDiv(z,3200)};
        // An overcrowded bucket is treated as fully occupied (no recruits).
        if(saturated_.contains(bin))return true;
        for(int64_t bz=bin.second-1;bz<=bin.second+1;++bz)
            for(int64_t bx=bin.first-1;bx<=bin.first+1;++bx) {
                const auto it=buckets_.find({bx,bz});
                if(it==buckets_.end())continue;
                for(const size_t idx:it->second){
                    const auto& crown=entries_[idx];
                    const int64_t dx=crown.x-x,dz=crown.z-z;
                    const int64_t minimum=int64_t(spacingCm);
                    if(dx*dx+dz*dz<minimum*minimum)return true;
                }
            }
        return false;
    }
private:
    struct Entry {
        AnchoredPlantId id{};
        int64_t x=0,z=0,radius=0;
        int64_t canopyTopCm=0;
        PlantHabit habit=PlantHabit::Tree;
    };
    std::vector<Entry> entries_;
    std::map<std::pair<int64_t,int64_t>,std::vector<size_t>> buckets_;
    std::set<std::pair<int64_t,int64_t>> saturated_;
};

class LegacyShoreCoverIndex {
public:
    explicit LegacyShoreCoverIndex(
            const std::vector<GrassPatch>& grass,
            const ShoreRecoveryResource& recovery){
        validateShoreRecoveryResource(recovery);
        if(grass.size()>GrassCoverRegistry::kMaxPatches)
            throw std::length_error("TerraWeave cover index patch budget");
        std::map<uint64_t,ShoreRecoveryPatchState> recover;
        for(const auto& state:recovery.patches)
            recover.emplace(state.key,state);
        for(const auto& patch:grass){
            (void)prepareGrassPatch(patch);
            const auto it=recover.find(patch.key);
            if(it==recover.end())continue;
            const uint32_t shield=uint32_t(
                uint64_t(it->second.soilCoverPermille)*
                patch.coveragePermille/1000);
            if(!shield)continue;
            const size_t index=patches_.size();
            patches_.push_back({patch.bounds,shield});
            constexpr int64_t spacing=GrassCoverRegistry::kBucketCm;
            const int64_t x0=detail::floorDiv(patch.bounds.minX,spacing);
            const int64_t x1=detail::floorDiv(patch.bounds.maxX-1,spacing);
            const int64_t z0=detail::floorDiv(patch.bounds.minZ,spacing);
            const int64_t z1=detail::floorDiv(patch.bounds.maxZ-1,spacing);
            for(int64_t x=x0;x<=x1;++x)
                for(int64_t z=z0;z<=z1;++z)
                    buckets_[{x,z}].push_back(index);
        }
    }
    uint32_t shieldAt(int64_t x,int64_t z)const {
        constexpr int64_t spacing=GrassCoverRegistry::kBucketCm;
        const auto it=buckets_.find({
            detail::floorDiv(x,spacing),detail::floorDiv(z,spacing)});
        if(it==buckets_.end())return 0;
        uint32_t coverage=0;
        for(const size_t index:it->second){
            const auto& p=patches_[index];
            if(p.bounds.contains(x,z))
                coverage=std::max(coverage,p.shieldPermille);
        }
        return coverage;
    }
private:
    struct Entry {RectCm bounds{};uint32_t shieldPermille=0;};
    std::vector<Entry> patches_;
    std::map<std::pair<int64_t,int64_t>,std::vector<size_t>> buckets_;
};

}

// VIVID MetaHumanAdapter garment any-hit BVH (pre stage 42).
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmisleading-indentation"
#endif
namespace aiverse::vivid::legacy_spatium {
namespace render=aiverse::render;
struct GarmentBvh {
    struct Tri{render::float3 a,e1,e2;};
    struct Node{render::float3 lo,hi;std::uint32_t first=0,count=0,left=0;};
    std::vector<Tri> tris;std::vector<Node> nodes;
    static render::float3 mn(render::float3 a,render::float3 b){return {std::min(a.x,b.x),std::min(a.y,b.y),std::min(a.z,b.z)};}
    static render::float3 mx(render::float3 a,render::float3 b){return {std::max(a.x,b.x),std::max(a.y,b.y),std::max(a.z,b.z)};}
    void build(){
        nodes.clear();if(tris.empty())return;
        nodes.reserve(tris.size()*2/4+2);
        std::vector<std::uint32_t> stack{0};nodes.push_back({});nodes[0].first=0;nodes[0].count=std::uint32_t(tris.size());
        while(!stack.empty()){
            const auto ni=stack.back();stack.pop_back();
            Node n=nodes[ni];render::float3 lo{1e30f,1e30f,1e30f},hi{-1e30f,-1e30f,-1e30f},clo=lo,chi=hi;
            for(std::uint32_t i=n.first;i<n.first+n.count;++i){const auto& t=tris[i];
                for(auto q:{t.a,t.a+t.e1,t.a+t.e2}){lo=mn(lo,q);hi=mx(hi,q);}
                const auto c=t.a+(t.e1+t.e2)*(1.f/3.f);clo=mn(clo,c);chi=mx(chi,c);}
            n.lo=lo;n.hi=hi;
            if(n.count>4){
                const auto ext=chi-clo;const int axis=ext.x>ext.y&&ext.x>ext.z?0:ext.y>ext.z?1:2;
                const auto key=[&](const Tri& t){const auto c=t.a+(t.e1+t.e2)*(1.f/3.f);return axis==0?c.x:axis==1?c.y:c.z;};
                const auto mid=tris.begin()+n.first+n.count/2;
                std::nth_element(tris.begin()+n.first,mid,tris.begin()+n.first+n.count,[&](const Tri& x,const Tri& y){return key(x)<key(y);});
                const std::uint32_t l=std::uint32_t(nodes.size());
                Node a2;a2.first=n.first;a2.count=n.count/2;Node b2;b2.first=n.first+n.count/2;b2.count=n.count-n.count/2;
                nodes.push_back(a2);nodes.push_back(b2);n.left=l;n.count=0;
                stack.push_back(l);stack.push_back(l+1);
            }
            nodes[ni]=n;
        }
    }
    bool occluded(render::float3 o,render::float3 d,float tmax,float tmin=1e-4f) const {
        if(nodes.empty())return false;
        const render::float3 inv{1.f/(std::fabs(d.x)>1e-9f?d.x:1e-9f),1.f/(std::fabs(d.y)>1e-9f?d.y:1e-9f),1.f/(std::fabs(d.z)>1e-9f?d.z:1e-9f)};
        std::uint32_t stack[64];int sp=0;stack[sp++]=0;
        while(sp){
            const Node& n=nodes[stack[--sp]];
            float t0=0,t1=tmax;
            const float lo[3]={n.lo.x,n.lo.y,n.lo.z},hi[3]={n.hi.x,n.hi.y,n.hi.z},oo[3]={o.x,o.y,o.z},ii[3]={inv.x,inv.y,inv.z};
            bool miss=false;
            for(int k=0;k<3&&!miss;++k){float a=(lo[k]-oo[k])*ii[k],b=(hi[k]-oo[k])*ii[k];if(a>b)std::swap(a,b);t0=std::max(t0,a);t1=std::min(t1,b);miss=t0>t1;}
            if(miss)continue;
            if(n.count==0){if(sp<62){stack[sp++]=n.left;stack[sp++]=n.left+1;}continue;}
            for(std::uint32_t i=n.first;i<n.first+n.count;++i){
                const auto& t=tris[i];const auto pv=render::cross(d,t.e2);const float det=render::dot(t.e1,pv);
                if(std::fabs(det)<1e-12f)continue;const float id=1.f/det;const auto tv=o-t.a;
                const float u=render::dot(tv,pv)*id;if(u<0||u>1)continue;
                const auto qv=render::cross(tv,t.e1);const float v=render::dot(d,qv)*id;if(v<0||u+v>1)continue;
                const float tt=render::dot(t.e2,qv)*id;if(tt>tmin&&tt<tmax)return true;
            }
        }
        return false;
    }
};
}
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
