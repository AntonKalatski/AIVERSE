#pragma once
// Optional single-authority Box3D -> PHYSIS snow load producer. Reads the
// existing scene after its step, never steps/creates a scene, infers a hit
// from movement, or persists native handles into deterministic ECS state.
#include "engine/physics/PhysisBox3D.h"
#include "engine/physics/Character.h"
#include "engine/physis/PhysisPlanarSnowContacts.h"
#include "engine/physis/PhysisSnowContactFootprint.h"
#include "engine/physis/PhysisSnowNativeLoad.h"
#include "PhysisPlanetSnowContacts.h"
#include <functional>
#include <map>
#include <span>

namespace aiverse::physics {
struct SnowBoxLoadSource {
    BodyHandle body=kNoBody;
    uint64_t footprintAreaCm2=0; // authored total effective area, not measured manifold area
};
struct SnowBoxSite {
    physis::SnowContactSite site{};
    Vec3 up{}; // actual local support up, in scene axes
    uint64_t binAreaCm2=0;
};
struct SnowBoxContactBatch {
    uint64_t sceneTick=0,completedTick=0;
    uint64_t acceptedLoadMilliN=0,requestedAreaCm2=0,coveredAreaCm2=0;
    std::vector<physis::SnowLoadContact> samples;
};
using SnowGroundOwner=std::function<bool(BodyHandle)>;
using SnowBoxSiteResolver=std::function<std::optional<SnowBoxSite>(BodyHandle,Vec3)>;
constexpr size_t snowBoxMaxSources=128,snowBoxMaxContactsPerBody=256,snowBoxMaxPoints=4096;

// These locators only map a real solver/host contact. The ground-owner
// predicate must identify the current snow-covered terrain collider, not
// all static shapes. Translation-only body-local scenes use anchor offset.
inline std::optional<SnowBoxSite> planarSnowBoxSite(const aiverse::World& world,
                                                   Vec3 point,uint64_t tick){
    const auto site=physis::locatePlanarSnowContact(world,point);
    const auto* state=world.resourceConst<physis::SnowContactState>();
    physis::SnowContactColumnInput input;
    if(!site||!state||!physis::readPlanarSnowContactColumn(world,site->column,tick,input)||
       !input.active||!input.bulk.bulk)return {};
    const auto area=physis::snowContactBinArea(input.bulk.area,state->config.subdivisions,site->u,site->v);
    if(!area)return {};
    return SnowBoxSite{*site,{Real{},1_fx,Real{}},area};
}
inline std::optional<SnowBoxSite> planetSnowBoxSite(const aiverse::World& world,
        const game::Surface& surface,const std::string& bodyId,Vec3 bodyLocalPoint,uint64_t tick){
    const int body=surface.findBody(bodyId);
    if(body<0)return {};
    const auto point=game::Surface::anchor(body)+bodyLocalPoint;
    const auto loc=physis::locatePlanetSnowContact(world,surface,bodyId,point);
    const auto* state=world.resourceConst<physis::SnowContactState>();
    physis::SnowContactColumnInput input;
    if(!loc||!state||!physis::readPlanetSnowContactColumn(world,surface,loc->site.column,tick,input)||
       !input.bulk.bulk)return {};
    const auto area=physis::snowContactBinArea(input.bulk.area,state->config.subdivisions,loc->site.u,loc->site.v);
    if(!area)return {};
    return SnowBoxSite{loc->site,surface.up(point),area};
}
namespace snow_box_detail {
inline bool boundedUnit(Vec3 v){
    const auto one=1_fx;
    for(auto c:{v.x,v.y,v.z})if(c< -one||c>one)return false;
    return v.lengthSq()>=Real::fromRatio(9,10)&&v.lengthSq()<=Real::fromRatio(11,10);
}
inline bool validSite(const SnowBoxSite& s,const physis::SnowContactConfig& c){
    return physis::validSnowContactSite(s.site,c)&&boundedUnit(s.up)&&
           s.binAreaCm2>0&&s.binAreaCm2<=physis::snowMaxAreaCm2;
}
struct Bin {uint64_t impulseMicroNs=0,area=0;};
}
// Call after Scene::step and BEFORE any collider destruction/replacement.
// Manifold pointers are read synchronously; nothing survives this call.
// Read totalNormalImpulse over all substeps, not the last-substep impulse
// or begin/hit events. Sleeping bodies are skipped (their cached impulse
// is not fresh). Speculative points without a positive impulse are ignored.
// Filter normal projection to support up >= 0.5 to reject walls/ceilings.
// Floats are quantized at the single native authority; replay/replication
// must use recorded SnowLoadContact values, not rerun float manifolds on peers.
inline std::optional<SnowBoxContactBatch> collectSnowBoxContacts(
        const Scene& scene,const aiverse::World& world,uint64_t completedTick,uint64_t expectedSceneTick,
        std::span<const SnowBoxLoadSource> sources,const SnowGroundOwner& ownsGround,
        const SnowBoxSiteResolver& resolve){
    using namespace physis;
    const auto* state=world.resourceConst<SnowContactState>();
    if(!state||!validSnowContactState(*state)||!ownsGround||!resolve||
       state->lastTick==UINT64_MAX||completedTick!=state->lastTick+1||
       !expectedSceneTick||scene.tick()!=expectedSceneTick||
       uint32_t(scene.tickRate())!=state->config.tickRate||sources.size()>snowBoxMaxSources)return {};
    if(state->topology==SnowContactTopology::Plane?!planarSnowContactTick(world,completedTick):
       !planetSnowContactTick(world,completedTick))return {};
    auto sorted=std::vector<SnowBoxLoadSource>(sources.begin(),sources.end());
    std::sort(sorted.begin(),sorted.end(),[](auto a,auto b){return a.body<b.body;});
    for(size_t i=0;i<sorted.size();++i){
        const auto& s=sorted[i];
        if(!scene.valid(s.body)||scene.motion(s.body)!=Motion::Dynamic||ownsGround(s.body)||
           !s.footprintAreaCm2||s.footprintAreaCm2>snowMaxAreaCm2||
           (i&&sorted[i-1].body==s.body))return {};
    }
    SnowBoxContactBatch batch;batch.sceneTick=expectedSceneTick;batch.completedTick=completedTick;
    size_t visited=0;
    for(const auto& source:sorted){
        if(!scene.awake(source.body))continue;
        const auto native=scene.native(source.body);
        const int cap=b3Body_GetContactCapacity(native);
        if(cap<0||cap>int(snowBoxMaxContactsPerBody))return {};
        if(!cap)continue;
        std::vector<b3ContactData> contacts(size_t(cap),b3ContactData{});
        const int count=b3Body_GetContactData(native,contacts.data(),cap);
        if(count<0||count>cap)return {};
        std::map<SnowContactSite,snow_box_detail::Bin> bins;
        for(int i=0;i<count;++i){
            const auto& data=contacts[size_t(i)];
            if(!b3Shape_IsValid(data.shapeIdA)||!b3Shape_IsValid(data.shapeIdB))return {};
            if(b3Shape_IsSensor(data.shapeIdA)||b3Shape_IsSensor(data.shapeIdB))continue;
            const auto a=b3Shape_GetBody(data.shapeIdA),b=b3Shape_GetBody(data.shapeIdB);
            const bool sourceA=B3_ID_EQUALS(a,native),sourceB=B3_ID_EQUALS(b,native);
            if(sourceA==sourceB)return {};
            const auto groundNative=sourceA?b:a;
            const auto ground=Scene::handleOf(groundNative);
            if(!scene.valid(ground)||!B3_ID_EQUALS(scene.native(ground),groundNative))return {};
            if(scene.motion(ground)!=Motion::Static||!ownsGround(ground))continue;
            if(data.manifoldCount<0||size_t(data.manifoldCount)>snowBoxMaxPoints-visited||
               (data.manifoldCount&&!data.manifolds))return {};
            const auto center=b3Body_GetWorldCenter(groundNative);
            for(int j=0;j<data.manifoldCount;++j){
                const auto& manifold=data.manifolds[j];
                if(manifold.pointCount<0||manifold.pointCount>B3_MAX_MANIFOLD_POINTS||
                   size_t(manifold.pointCount)>snowBoxMaxPoints-visited)return {};
                visited+=size_t(manifold.pointCount);
                if(!manifold.pointCount)continue;
                Vec3 normal;
                const auto n=manifold.normal;
                if(!physisVec3(sourceA?b3Vec3{-n.x,-n.y,-n.z}:n,normal)||
                   !snow_box_detail::boundedUnit(normal))return {};
                for(int k=0;k<manifold.pointCount;++k){
                    const auto& p=manifold.points[k];
                    if(!std::isfinite(p.totalNormalImpulse)||!std::isfinite(p.separation))return {};
                    if(p.totalNormalImpulse<=0.f||p.separation>.02f)continue;
                    const auto anchor=sourceA?p.anchorB:p.anchorA;
                    Vec3 point;
                    if(!physisVec3({center.x+anchor.x,center.y+anchor.y,center.z+anchor.z},point))return {};
                    const auto site=resolve(ground,point);
                    if(!site)continue; // actual terrain contact outside snowy coverage
                    if(!snow_box_detail::validSite(*site,state->config)||!world.alive(site->site.column))return {};
                    const auto cosine=fxClamp(normal.dot(site->up),Real{},1_fx);
                    if(cosine<Real::fromRatio(1,2))continue;
                    const double impulse=double(p.totalNormalImpulse)*cosine.toDouble()*1000000.0;
                    constexpr uint64_t maxImpulse=snowContactMaxForceMilliN*1000;
                    if(!std::isfinite(impulse)||impulse>double(maxImpulse))return {};
                    const auto raw=uint64_t(std::llround(impulse));
                    if(!raw)continue;
                    auto& bin=bins[site->site];
                    if((bin.area&&bin.area!=site->binAreaCm2)||raw>maxImpulse-bin.impulseMicroNs)return {};
                    bin.area=site->binAreaCm2;bin.impulseMicroNs+=raw;
                    if(bins.size()>snowNativeMaxBins)return {};
                }
            }
        }
        std::vector<SnowContactSite> sites;
        std::vector<NativeSnowBinLoad> loads;
        for(const auto& [key,bin]:bins){
            uint64_t force=0;
            if(!nativeSnowLoadFromImpulse(bin.impulseMicroNs,state->config.tickRate,force))return {};
            if(force){sites.push_back(key);loads.push_back({force,bin.area,0});}
        }
        if(loads.empty())continue;
        uint64_t area=0;
        if(!allocateNativeSnowArea(loads,source.footprintAreaCm2,area)||
           loads.size()>snowContactMaxSamples-batch.samples.size())return {};
        batch.requestedAreaCm2+=source.footprintAreaCm2;batch.coveredAreaCm2+=area;
        for(size_t i=0;i<loads.size();++i){
            batch.acceptedLoadMilliN+=loads[i].normalLoadMilliN;
            batch.samples.push_back({sites[i],completedTick,loads[i].normalLoadMilliN,loads[i].coveredAreaCm2,true});
        }
    }
    return batch;
}

// Character proxies have no native solver contacts. Consume the existing
// grounded motor result and an explicitly supplied supported normal load
// (e.g. mass times support acceleration, from the movement owner).
// This is an estimated/static support load, NOT a measured impulse or
// automatic animated left/right foot reconstruction.
inline std::optional<physis::SnowLoadContact> supportedSnowCharacterContact(
        const Scene& scene,const CharacterState& character,uint64_t tick,
        uint64_t normalLoadMilliN,uint64_t footprintAreaCm2,
        const physis::SnowContactConfig& config,const SnowGroundOwner& ownsGround,
        const SnowBoxSiteResolver& resolve){
    if(!character.grounded||!scene.valid(character.ground)||!ownsGround||!resolve||
       !ownsGround(character.ground)||scene.motion(character.ground)!=Motion::Static||
       !normalLoadMilliN||normalLoadMilliN>physis::snowContactMaxForceMilliN||
       !footprintAreaCm2||footprintAreaCm2>physis::snowMaxAreaCm2)return {};
    Vec3 point;
    if(!physisVec3(character.position,point))return {};
    const auto site=resolve(character.ground,point);
    if(!site||!snow_box_detail::validSite(*site,config))return {};
    return physis::SnowLoadContact{site->site,tick,normalLoadMilliN,
                                 std::min(footprintAreaCm2,site->binAreaCm2),true};
}
// Runtime convenience; the native host must record quantized samples for
// deterministic replay, own one producer/slot set, and hold the scene
// step/contact barrier. This never advances the simulation or Box3D.
inline bool publishSnowBoxContacts(Simulation& sim,const SnowBoxContactBatch& batch,
                                  std::span<const Entity> slots){
    return sim.config().singleAuthorityPhysics&&batch.sceneTick&&
           batch.completedTick==uint64_t(sim.tick())+1&&
           physis::publishSnowContactSamples(sim.world(),batch.completedTick,slots,batch.samples);
}
} // namespace aiverse::physics
