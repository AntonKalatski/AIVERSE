#include "engine/render/LumaWeaveDirectReference.h"
#include "engine/render/LumaWeaveGpuPacket.h"
#include "engine/render/VirtualShadowLightRegistry.h"
#include "engine/render/VirtualShadowVisibilityProvider.h"
#include "engine/render/LumaWeaveShadowGpuPacket.h"
#include "engine/render/LumaWeaveShadowKernel.h"
#include "engine/render/VirtualShadowHostSettings.h"
#include "engine/render/LumaWeaveShadowGpuUpload.h"
#include "engine/fx/FxLumaBridge.h"
#include "tests/AlwaysCheck.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

using namespace aiverse::render;
static bool near(float a,float b,float eps=.0005f){return std::abs(a-b)<eps;}

int main() {
    {
        const auto defaults=localShadowHostPolicy({});
        AIVERSE_TEST_CHECK(!defaults.diagnostics);
        const LumaVsmGpuCounters valid{20,5,3,2,8};
        const LumaVsmGpuCounters bad{20,5,3,2,9};
        AIVERSE_TEST_CHECK(valid.evaluations()==30&&valid.valid(30)&&!valid.valid(29)&&!bad.valid(30));
        AIVERSE_TEST_CHECK(defaults.mode==ShadowVisibilityMode::RayTraced&&!defaults.certified);
        const auto configured=localShadowHostPolicy(aiverse::Json::parse(R"({"mode":"hybrid","certified":true,"faceBudget":12,"pageJobs":0})"));
        AIVERSE_TEST_CHECK(configured.admitted()&&configured.faceBudget==12&&configured.pageJobs==0);
        LumaLight off;off.key=1;off.shadowMode=ShadowVisibilityMode::Off;off.castsShadows=true;
        const auto gpu=packLumaGpuLight(off);
        AIVERSE_TEST_CHECK(gpu.settings.z==0&&sizeof(gpu)==80);
        off.shadowMode=ShadowVisibilityMode::RayTraced;
        AIVERSE_TEST_CHECK(packLumaGpuLight(off).settings.z==1);
    }
    // All four variants must contain both exact and stochastic lookup
    // anchors. A changed upstream shader must refuse generation, not
    // silently compile a ray-only kernel with a mismatched ABI.
    for(bool pbr:{false,true}){
        const auto m=luma_vsm_kernel::metal(pbr),g=luma_vsm_kernel::glsl(pbr);
        const auto mc=luma_vsm_kernel::metal(pbr,true),gc=luma_vsm_kernel::glsl(pbr,true);
        AIVERSE_TEST_CHECK(!mc.empty()&&!gc.empty()&&mc.find("reinterpret_cast<device atomic_uint*>")!=std::string::npos&&
            gc.find("atomicAdd(cellData[uint(p.prevEye.y)+1u].x,1u)")!=std::string::npos&&
            gc.find("readonly buffer Cells")==std::string::npos&&g.find("readonly buffer Cells")!=std::string::npos);
        AIVERSE_TEST_CHECK(!m.empty()&&!g.empty());
        AIVERSE_TEST_CHECK(m.find("vsmWords [[buffer(6)]]")!=std::string::npos&&
            m.find("lumaVsmLookup(selectedId")!=std::string::npos&&
            (m.find("rgb*visibility")!=std::string::npos)==pbr);
        AIVERSE_TEST_CHECK(g.find("binding=10) uniform sampler2DArray")!=std::string::npos&&
            g.find("cellData[wordBase+(i)]")!=std::string::npos&&
            g.find("lumaVsmLookup(selectedId")!=std::string::npos&&
            g.find("exact+=c*visibility")!=std::string::npos);
    }
    LumaWeaveRegistry registry;
    std::vector<LumaLight> many;
    for(uint64_t i=1;i<=32;++i) {
        LumaLight l;
        l.key=i;
        l.position={0,0,2};
        l.color={1,0.5f,.25f};
        l.radius=8;
        l.intensity=6;
        l.importanceBias=1;
        l.castsShadows=false;
        many.push_back(l);
    }
    (void)registry.publish(many);
    LumaWeaveClusters clusters;
    LumaClusterConfig config;
    config.origin={-4,-4,-4};
    config.cellSize={8,8,8};
    config.nx=config.ny=config.nz=1;
    config.maxFastPerCell=2;
    config.maxFastReferences=2;
    const auto built=clusters.rebuild(registry,config);
    AIVERSE_TEST_CHECK(built.overflows==1);
    LumaDirectQuery q;
    q.position={0,0,0};
    q.normal={0,0,1};
    q.randomSeed=1337;
    const auto exact=LumaWeaveDirectReference::exact(registry,q,nullptr,&clusters);
    AIVERSE_TEST_CHECK(exact.stats.fullScan && exact.stats.candidates==32);
    const auto cheap=LumaWeaveDirectReference::estimate(registry,q,1,nullptr,&clusters);
    AIVERSE_TEST_CHECK(cheap.stats.fullScan && cheap.stats.sourcesVisited==32);
    AIVERSE_TEST_CHECK(cheap.stats.samples==1 && cheap.stats.shadowRays==0);
    AIVERSE_TEST_CHECK(near(exact.direct.x,cheap.direct.x));
    AIVERSE_TEST_CHECK(near(exact.direct.y,cheap.direct.y));
    AIVERSE_TEST_CHECK(near(exact.direct.z,cheap.direct.z));

    // Sampling with non-uniform IMPORTANCE changes variance only, never mean
    // energy. Check convergence across deterministic seeds (not a GPU test).
    many[0].importanceBias=12;
    (void)registry.publish(many);
    clusters.rebuild(registry,config);
    const auto exhaustive=LumaWeaveDirectReference::exact(registry,q,nullptr,&clusters);
    float3 sum{};
    for(uint64_t seed=0;seed<8192;++seed) {
        q.randomSeed=seed;
        sum+=LumaWeaveDirectReference::estimate(registry,q,1,nullptr,&clusters).direct;
    }
    sum=sum*(1.f/8192.f);
    AIVERSE_TEST_CHECK(std::abs(sum.x-exhaustive.direct.x)<exhaustive.direct.x*.04f);

    // Spot light cone must be honored rather than treated as an omni source.
    LumaLight spot;
    spot.key=300;
    spot.kind=LumaLightKind::Spot;
    spot.position={0,0,5};
    spot.direction={0,0,-1};
    spot.radius=10;
    spot.intensity=3;
    spot.cosInner=.92f;
    spot.cosOuter=.65f;
    spot.castsShadows=false;
    (void)registry.publish({spot});
    clusters.rebuild(registry,config);
    q.randomSeed=123;
    const auto bright=LumaWeaveDirectReference::exact(registry,q,nullptr,&clusters);
    AIVERSE_TEST_CHECK(bright.direct.x>0);
    spot.direction={0,0,1};
    (void)registry.publish({spot});
    clusters.rebuild(registry,config);
    const auto off=LumaWeaveDirectReference::exact(registry,q,nullptr,&clusters);
    AIVERSE_TEST_CHECK(off.direct.x==0);

    // Reuse the Hybrid Dynamic GI BVH for shadows. Wall at x=0 blocks the
    // right-side lamp, while the nearer left-side lamp is unobstructed.
    LumaLight left;
    left.key=5;
    left.position={-1,0,0};
    left.color={0,1,0};
    left.radius=10;
    left.intensity=5;
    LumaLight right;
    right.key=6;
    right.position={2,0,0};
    right.color={1,0,0};
    right.radius=10;
    right.intensity=5;
    (void)registry.publish({left,right});
    const GiGpuBvh blockers=GiGpuBvh::fromPackedTriangles({
        {{0,-3,-3,0},{0,3,-3,0},{0,3,3,0},{.5f,.5f,.5f,0}},
        {{0,-3,-3,0},{0,3,3,0},{0,-3,3,0},{.5f,.5f,.5f,0}}
    });
    LumaDirectQuery wallQuery;
    wallQuery.position={-2,0,0};
    wallQuery.normal={1,0,0};
    const auto unshadowed=LumaWeaveDirectReference::exact(registry,wallQuery);
    const auto shadowed=LumaWeaveDirectReference::exact(registry,wallQuery,&blockers);
    AIVERSE_TEST_CHECK(unshadowed.direct.x>0 && unshadowed.direct.y>0);
    AIVERSE_TEST_CHECK(shadowed.stats.shadowRays==2);
    AIVERSE_TEST_CHECK(near(shadowed.direct.x,0));
    AIVERSE_TEST_CHECK(shadowed.direct.y>0);
    const auto bounded=LumaWeaveDirectReference::estimate(registry,wallQuery,8,&blockers);
    AIVERSE_TEST_CHECK(bounded.stats.shadowRays<=8 && bounded.stats.samples==8);

    // Shared shadow provider changes visibility, never source energy.
    {
        LumaWeaveRegistry hybrid;
        LumaLight lamp=right;
        lamp.key=(uint64_t(9)<<32)|6u;
        lamp.kind=LumaLightKind::Spot;lamp.direction={-1,0,0};
        lamp.cosOuter=.6f;lamp.cosInner=.9f;
        lamp.virtualShadowLifetime=17;lamp.shadowMode=ShadowVisibilityMode::Hybrid;
        hybrid.publish({lamp});
        auto query=wallQuery;
        query.shadowStamp={1,2,hybrid.revision(),4};
        VirtualShadowLightRegistry maps;
        AIVERSE_TEST_CHECK(maps.prepare(hybrid,{},1,16)&&maps.stats().selectedFaces==1);
        const auto set=maps.projections();
        bool found=false;
        for(const auto& id:set.frame.maps)if(id.valid()){
            AIVERSE_TEST_CHECK(id.light==lamp.key&&id.lifetime==17&&id.owner==ShadowSourceOwner::Luma);
            found=true;
        }
        AIVERSE_TEST_CHECK(found);
        LocalShadowRasterBank::Binding binding;
        binding.atlas={1};binding.table={2};binding.layout=VirtualShadowAtlasLayout::make(4);
        binding.frame=set.frame;binding.frameFence=4;
        LumaWeaveClusters shadowClusters;
        shadowClusters.rebuild(hybrid,{});
        const auto gpuPacket=packLumaSources(hybrid,shadowClusters);
        LumaVsmGpuPacket sidecar;
        AIVERSE_TEST_CHECK(packLumaVsmGpuPacket(hybrid,gpuPacket,binding,set,query.shadowStamp,sidecar));
        AIVERSE_TEST_CHECK(sidecar.sources.size()==1&&sidecar.maps.size()==1&&
            sidecar.sources[0].identity[0]==6&&sidecar.sources[0].identity[1]==9&&
            sidecar.sources[0].identity[2]==17&&sidecar.sources[0].route[1]==0&&
            sidecar.header.counts[3]==80&&sidecar.serialize().size()==496);
        AIVERSE_TEST_CHECK(sidecar.matches(gpuPacket,2,4)&&!sidecar.matches(gpuPacket,3,4)&&
            !sidecar.matches(gpuPacket,2,5));
        auto tampered=sidecar;tampered.maps[0].position.x+=1;
        AIVERSE_TEST_CHECK(!tampered.matches(gpuPacket,2,4));
        tampered=sidecar;tampered.sources[0].identity[1]^=1;
        AIVERSE_TEST_CHECK(!tampered.matches(gpuPacket,2,4));
        tampered=sidecar;tampered.sources[0].route[1]=1;
        AIVERSE_TEST_CHECK(!tampered.matches(gpuPacket,2,4));
        auto foreign=gpuPacket;foreign.lights[0].positionRadius.x+=1;
        AIVERSE_TEST_CHECK(!packLumaVsmGpuPacket(hybrid,foreign,binding,set,query.shadowStamp,tampered));
        foreign=gpuPacket;foreign.shadowSources[0].lifetime++;
        AIVERSE_TEST_CHECK(!packLumaVsmGpuPacket(hybrid,foreign,binding,set,query.shadowStamp,tampered));
        // Same source revision/ordinal alone cannot prove exact geometry or identity.
        auto wrongStamp=query.shadowStamp;++wrongStamp.frameFence;
        AIVERSE_TEST_CHECK(!packLumaVsmGpuPacket(hybrid,gpuPacket,binding,set,wrongStamp,tampered));
        LocalVsmVisibilityProvider lit(binding,set,query.shadowStamp,
            [](const auto&,const LocalShadowTap&,float& z){z=1;return true;});
        const auto visible=LumaWeaveDirectReference::exact(hybrid,query,&blockers,nullptr,&lit);
        AIVERSE_TEST_CHECK(visible.complete()&&visible.direct.x>0&&visible.stats.virtualMapHits==1&&
            visible.stats.shadowRays==0);
        const auto estimated=LumaWeaveDirectReference::estimate(hybrid,query,8,&blockers,nullptr,&lit);
        AIVERSE_TEST_CHECK(estimated.complete()&&near(estimated.direct.x,visible.direct.x)&&
            estimated.stats.virtualMapHits==8&&estimated.stats.shadowRays==0);
        LocalVsmVisibilityProvider missing(binding,set,query.shadowStamp,
            [](const auto&,const LocalShadowTap&,float&){return false;});
        const auto fallback=LumaWeaveDirectReference::exact(hybrid,query,&blockers,nullptr,&missing);
        AIVERSE_TEST_CHECK(fallback.complete()&&near(fallback.direct.x,0)&&
            fallback.stats.virtualMapMisses==1&&fallback.stats.shadowRays==1);
        const auto unavailable=LumaWeaveDirectReference::exact(hybrid,query,nullptr,nullptr,&missing);
        AIVERSE_TEST_CHECK(!unavailable.complete()&&unavailable.stats.unavailableShadows==1);
        auto stale=query;++stale.shadowStamp.geometryRevision;
        const auto staleResult=LumaWeaveDirectReference::exact(hybrid,stale,&blockers,nullptr,&lit);
        AIVERSE_TEST_CHECK(staleResult.complete()&&staleResult.stats.virtualMapHits==0&&
            staleResult.stats.shadowRays==1&&near(staleResult.direct.x,0));
        struct Fractional final : ShadowVisibilityProvider {
            ShadowVisibilityResult sample(const ShadowVisibilityQuery&)const override{
                return {.25f,ShadowVisibilityPath::VirtualMap};
            }
        } fractional;
        const auto partial=LumaWeaveDirectReference::exact(hybrid,query,&blockers,nullptr,&fractional);
        AIVERSE_TEST_CHECK(partial.complete()&&near(partial.direct.x,visible.direct.x*.25f)&&
            partial.stats.shadowRays==0);
        lamp.shadowMode=ShadowVisibilityMode::RayTraced;
        hybrid.publish({lamp});query.shadowStamp.sourceRevision=hybrid.revision();
        const auto rayOnly=LumaWeaveDirectReference::exact(hybrid,query,&blockers,nullptr,&fractional);
        AIVERSE_TEST_CHECK(rayOnly.complete()&&rayOnly.stats.shadowRays==1&&rayOnly.stats.virtualMapHits==0);
        lamp.shadowMode=ShadowVisibilityMode::Off;
        hybrid.publish({lamp});query.shadowStamp.sourceRevision=hybrid.revision();
        const auto offMode=LumaWeaveDirectReference::exact(hybrid,query,&blockers,nullptr,&fractional);
        AIVERSE_TEST_CHECK(offMode.complete()&&offMode.stats.shadowRays==0&&near(offMode.direct.x,visible.direct.x));
        lamp.shadowMode=ShadowVisibilityMode::Hybrid;lamp.kind=LumaLightKind::Sphere;lamp.sourceRadius=.1f;
        hybrid.publish({lamp});query.shadowStamp.sourceRevision=hybrid.revision();
        const auto areaRay=LumaWeaveDirectReference::exact(hybrid,query,&blockers,nullptr,&fractional);
        AIVERSE_TEST_CHECK(areaRay.complete()&&areaRay.stats.virtualMapHits==0&&areaRay.stats.shadowRays==1);
        AIVERSE_TEST_CHECK(!maps.prepare(hybrid,{},1,16)); // no area map approximation
        // Same numeric key/lifetime from two direct-light owners never aliases.
        const std::array<VirtualShadowLightSource,2> mixed{{
            {{ShadowSourceOwner::Legacy,6,17},VirtualShadowLightKind::Spot,{},{0,0,-1},{1,1,1},10,1,-1,0,.7f},
            {{ShadowSourceOwner::Luma,6,17},VirtualShadowLightKind::Spot,{},{0,0,-1},{1,1,1},10,1,-1,0,.7f}}};
        AIVERSE_TEST_CHECK(maps.prepareSources(mixed,{},1,2)&&maps.stats().selectedFaces==2&&
            maps.stats().duplicateKeys==0);
        AIVERSE_TEST_CHECK(maps.projections().frame.maps[0].owner!=maps.projections().frame.maps[1].owner);
    }

    bool rejected=false;
    try {(void)LumaWeaveDirectReference::estimate(registry,q,0);}
    catch(const std::invalid_argument&){rejected=true;}
    AIVERSE_TEST_CHECK(rejected);
    rejected=false;
    try {(void)LumaWeaveDirectReference::estimate(registry,q,65);}
    catch(const std::invalid_argument&){rejected=true;}
    AIVERSE_TEST_CHECK(rejected);

    // Area sources: sphere falloff clamped at its emitter radius; tube shaded
    // from its closest axis point; both packed with their extra fields.
    {
        LumaWeaveRegistry area;
        LumaLight sphere;sphere.key=1;sphere.kind=LumaLightKind::Sphere;
        sphere.position={0,0,1};sphere.radius=2;sphere.intensity=4;sphere.sourceRadius=1.2f;
        sphere.castsShadows=false;
        LumaLight tube;tube.key=2;tube.kind=LumaLightKind::Tube;tube.position={3,0,1};
        tube.direction={1,0,0};tube.halfLength=3;tube.radius=2;tube.intensity=4;tube.castsShadows=false;
        LumaLight badTube=tube;badTube.key=3;badTube.halfLength=0;
        AIVERSE_TEST_CHECK(lumaValidLight(sphere)&&lumaValidLight(tube)&&!lumaValidLight(badTube));
        LumaLight badSphere=sphere;badSphere.sourceRadius=2;   // must stay inside the falloff radius
        AIVERSE_TEST_CHECK(!lumaValidLight(badSphere));
        LumaDirectQuery at;at.position={0,0,0};at.normal={0,0,1};
        (void)area.publish({sphere});
        const float clamped=4*(1-1.44f/4)*(1-1.44f/4)/(1+1.44f);
        AIVERSE_TEST_CHECK(near(LumaWeaveDirectReference::exact(area,at).direct.x,clamped,.002f));
        (void)area.publish({tube});
        AIVERSE_TEST_CHECK(near(LumaWeaveDirectReference::exact(area,at).direct.x,4*.28125f,.002f));
        const auto bounds=lumaLightBounds(tube);
        AIVERSE_TEST_CHECK(near(bounds.min.x,-2)&&near(bounds.max.x,8)&&near(bounds.max.y,2));
        LumaWeaveClusters cl;cl.rebuild(area,{});
        const auto packet=packLumaSources(area,cl);
        AIVERSE_TEST_CHECK(packet.lights.size()==1&&packet.lights[0].identity[2]==3u&&
                           near(packet.lights[0].directionCone.w,3)&&near(packet.lights[0].settings.w,0));
    }
    // Particle lights -> Luma: stable keys above 2^32, invalid ones dropped.
    {
        std::vector<aiverse::fx::FxPointLight> fx(3);
        fx[0].pos={1,2,3};fx[0].uid=7;fx[0].radius=3;fx[0].color={1,1,1};
        fx[1].uid=9;fx[1].radius=2;fx[1].color={1,0,0};
        fx[2].uid=11;fx[2].radius=std::nanf("");
        std::vector<LumaLight> out;
        aiverse::fx::appendLumaFxLights(out,fx,2,.1f);
        AIVERSE_TEST_CHECK(out.size()==2);
        AIVERSE_TEST_CHECK(out[0].key==((uint64_t(2)<<32)|7)&&out[1].key==((uint64_t(2)<<32)|9));
        AIVERSE_TEST_CHECK(out[0].kind==LumaLightKind::Sphere&&near(out[0].sourceRadius,.1f));
        aiverse::fx::appendLumaFxLights(out,fx,0);
        AIVERSE_TEST_CHECK(out.size()==2);   // namespace 0 is reserved
    }
}
