// Optional real Box3D collision fixture; the renderer callback is a test
// readiness oracle, not a native GameView/Metal acceptance.
#include "aiverselib/world/PlanetSnowTerrainPublication.h"
#include "engine/world/TerraWeavePlanetSnowFineSurface.h"
#include <array>
#include "AlwaysCheck.h"
#include <cmath>
#include <cstdio>
using namespace aiverse;
using namespace aiverse::physis;
using namespace aiverse::lib::worldprocess;
static void fineContactCase(){
    namespace tw=aiverse::terraweave;
    auto source=std::make_shared<game::Surface>();
    game::BodyDef planet;planet.id="planet";planet.radius=100_fx;planet.faceSize=8;
    source->bodies.push_back(planet);source->build();
    const auto original=source->corners;
    const auto& cube=source->cubeOf(0);
    const auto neighbor=cube.cell(cube.neighbor(cube.cellId(0,0,3),-1,0));
    AIVERSE_TEST_CHECK(neighbor.face!=0);
    const PlanetSnowKey key{"planet",0,0,3},otherKey{"planet",neighbor.face,neighbor.x,neighbor.y};
    SnowpackConfig snowConfig;snowConfig.tickRate=1;snowConfig.snowfallMmPerHour=0;
    snowConfig.meltMmPerHourPerC=100000;snowConfig.compactMmPerHour=snowConfig.driftMmPerHour=0;
    const auto swe=Real::fromRatio(3,10);
    const SnowColumn initial{swe,snowDepthFor(swe,snowConfig.freshDensityPermille)};
    World world;
    AIVERSE_TEST_CHECK(initializePlanetSnowpack(world,*source,{{key,initial},{otherKey,initial}},snowConfig));
    SnowContactConfig contacts;contacts.tickRate=1;contacts.subdivisions=8;
    AIVERSE_TEST_CHECK(initializePlanetSnowContacts(world,*source,contacts));
    tw::PlanetSnowFineConfig fineConfig;fineConfig.factor=16;
    const auto before=tw::freezePlanetSnowFineSurface(world,source,fineConfig);
    AIVERSE_TEST_CHECK(before&&!before->fine);
    Entity column=kNullEntity;
    world.eachExistingConst<PlanetSnowCell>([&](Entity e,const PlanetSnowCell& c){if(c.key==key)column=e;});
    AIVERSE_TEST_CHECK(column.valid());
    const auto water=world.tryGetConst<PlanetSnowCell>(column)->column.water;
    const auto area=world.tryGetConst<PlanetSnowCell>(column)->column.areaCm2;
    const auto bin=snowContactBinArea(area,contacts.subdivisions,0,3);
    const auto sample=world.create();
    world.add<SnowLoadContact>(sample,SnowLoadContact{{column,0,3},1,uint64_t(contacts.fullPa)*bin/10,bin,true});
    const auto cold=[](const World&,const PlanetSnowSite& site,uint64_t tick,PlanetSnowWeather& weather){
        weather.key=site.key;weather.climateTick=tick;weather.temperature=Real::fromInt(-5);return true;
    };
    AIVERSE_TEST_CHECK(advancePlanetSnowpack(world,*source,1,cold));
    AIVERSE_TEST_CHECK(!tw::freezePlanetSnowFineSurface(world,source,fineConfig));
    AIVERSE_TEST_CHECK(advancePlanetSnowContacts(world,*source,1));
    AIVERSE_TEST_CHECK(world.tryGetConst<PlanetSnowCell>(column)->column.water==water);
    const auto coarse=tw::freezePlanetSnowSurface(world,source);
    const auto fine=tw::freezePlanetSnowFineSurface(world,source,fineConfig,coarse);
    AIVERSE_TEST_CHECK(fine&&fine->fine&&fine->geometry==coarse->geometry&&fine->fine->valid());
    const auto* mesh=fine->fine->cell(0,{key.face,key.x,key.y});
    const auto* neighborMesh=fine->fine->cell(0,{neighbor.face,neighbor.x,neighbor.y});
    AIVERSE_TEST_CHECK(mesh&&neighborMesh&&((*mesh)->fineEdges&tw::snowEdgeWest));
    const auto repeat=tw::freezePlanetSnowFineSurface(world,source,fineConfig,fine);
    AIVERSE_TEST_CHECK(repeat&&repeat->fine==fine->fine);
    auto tiny=fineConfig;tiny.maxTriangles=1;
    AIVERSE_TEST_CHECK(!tw::freezePlanetSnowFineSurface(world,source,tiny));
    const auto vertex=std::find_if((*mesh)->vertices.begin(),(*mesh)->vertices.end(),[](const auto& p){
        return p.uRaw==4096&&p.vRaw==7*4096; // exact centre of bin (0,3)
    });
    AIVERSE_TEST_CHECK(vertex!=(*mesh)->vertices.end());
    const auto point=tw::planetSnowVec3(vertex->position);
    const auto origin=physics::physisB3(point*Real::fromRatio(11,10));
    const auto delta=physics::physisB3(point*Real::fromRatio(-2,10));
    physics::SceneConfig sceneConfig;sceneConfig.gravity={0,0,0};sceneConfig.maxBodies=64;
    physics::Scene scene(sceneConfig);
    PlanetTerrainCollision terrain;PlanetTerrainCollisionConfig config;config.enabled=true;
    AIVERSE_TEST_CHECK(terrain.publish(scene,coarse->geometry,0,1,config));
    const auto coarseHandle=terrain.handle(0,0,0),farHandle=terrain.handle(1,0,0);
    const auto count=scene.bodyCount();
    const auto oldHit=scene.raycast(origin,delta);AIVERSE_TEST_CHECK(oldHit.body!=physics::kNoBody);
    PlanetSnowTerrainPublication publication;
    std::array<PlanetSnowCollisionTarget,1> targets{{{0,&scene,&terrain,config}}};
    const auto proof=[](){return true;};
    const auto render=[&](auto snapshot){return snapshot->fine==fine->fine;}; // test oracle, not a renderer
    AIVERSE_TEST_CHECK(!publication.publish(fine,2,targets,proof,render));
    AIVERSE_TEST_CHECK(scene.valid(coarseHandle)&&scene.bodyCount()==count);
    bool giReady=false;uint64_t lastGiEpoch=0;
    std::shared_ptr<const tw::PlanetSnowSurfaceSnapshot> giSnapshot;
    const auto gi=[&](auto snapshot,uint64_t epoch){giSnapshot=std::move(snapshot);lastGiEpoch=epoch;return giReady;};
    AIVERSE_TEST_CHECK(!publication.publish(fine,2,targets,proof,render,true,gi)&&!publication.ready());
    const auto pendingHandle=terrain.handle(0,0,0);
    AIVERSE_TEST_CHECK(giSnapshot==fine&&lastGiEpoch==2&&!scene.valid(coarseHandle));
    giReady=true;
    AIVERSE_TEST_CHECK(publication.publish(fine,2,targets,proof,render,true,gi)&&publication.ready());
    AIVERSE_TEST_CHECK(terrain.handle(0,0,0)==pendingHandle);
    const auto fineHit=scene.raycast(origin,delta);
    AIVERSE_TEST_CHECK(fineHit.body!=physics::kNoBody&&fineHit.fraction>oldHit.fraction);
    const auto detailedHandle=terrain.handle(0,0,0);
    AIVERSE_TEST_CHECK(!scene.valid(coarseHandle)&&scene.valid(farHandle)&&scene.bodyCount()==count);
    AIVERSE_TEST_CHECK(publication.publish(repeat,2,targets,proof,render,true,gi)&&terrain.handle(0,0,0)==detailedHandle);
    const auto melt=[](const World&,const PlanetSnowSite& site,uint64_t tick,PlanetSnowWeather& weather){
        weather.key=site.key;weather.climateTick=tick;weather.temperature=80_fx;return true;
    };
    AIVERSE_TEST_CHECK(advancePlanetSnowpack(world,*source,2,melt)&&advancePlanetSnowContacts(world,*source,2));
    const auto dry=tw::freezePlanetSnowFineSurface(world,source,fineConfig,fine);
    AIVERSE_TEST_CHECK(dry&&!dry->fine&&dry->geometry==source);
    AIVERSE_TEST_CHECK(!publication.publish(dry,3,{},proof,[](auto){return true;},false,gi));
    AIVERSE_TEST_CHECK(!publication.publish(dry,3,targets,proof,[](auto){return true;})); // GI cannot be silently omitted
    AIVERSE_TEST_CHECK(publication.publish(dry,3,targets,proof,[](auto){return true;},false,gi));
    AIVERSE_TEST_CHECK(giSnapshot==dry&&lastGiEpoch==3);
    AIVERSE_TEST_CHECK(!scene.valid(detailedHandle)&&scene.valid(farHandle)&&scene.bodyCount()==count&&source->corners==original);
    AIVERSE_TEST_CHECK(terrain.reset(scene)&&scene.bodyCount()==0);
}
int main(){
    auto source=std::make_shared<game::Surface>();
    game::BodyDef planet;planet.id="planet";planet.radius=100_fx;planet.faceSize=8;
    source->bodies.push_back(planet);source->build();
    const auto original=source->corners;
    SnowpackConfig snowConfig;snowConfig.tickRate=1;snowConfig.snowfallMmPerHour=0;
    snowConfig.meltMmPerHourPerC=100000;snowConfig.compactMmPerHour=snowConfig.driftMmPerHour=0;
    const auto swe=Real::fromRatio(3,10);
    World world;
    AIVERSE_TEST_CHECK(initializePlanetSnowpack(world,*source,{{{"planet",0,3,3},
        {swe,snowDepthFor(swe,snowConfig.freshDensityPermille)}}},snowConfig));
    auto snow=terraweave::freezePlanetSnowSurface(world,source);
    AIVERSE_TEST_CHECK(snow&&snow->geometry!=source);
    physics::SceneConfig sceneConfig;sceneConfig.gravity={0,0,0};sceneConfig.maxBodies=64;
    physics::Scene scene(sceneConfig);
    PlanetTerrainCollision terrain;PlanetTerrainCollisionConfig config;config.enabled=true;
    AIVERSE_TEST_CHECK(terrain.publish(scene,source,0,1,config));
    const auto bareHandle=terrain.handle(0,0,0),other=terrain.handle(1,0,0);
    const auto count=scene.bodyCount();
    const auto direction=source->cellDir(source->gridCell(0,0,3,3));
    const auto origin=physics::physisB3(direction*110_fx);
    const auto delta=physics::physisB3(direction*Real::fromInt(-20));
    const auto bare=scene.raycast(origin,delta);AIVERSE_TEST_CHECK(bare.body!=physics::kNoBody);
    PlanetSnowTerrainPublication publication;
    std::array<PlanetSnowCollisionTarget,1> targets{{{0,&scene,&terrain,config}}};
    bool exclusive=true,rendererReady=false;
    const auto proof=[&](){return exclusive;};
    auto render=[&](std::shared_ptr<const terraweave::PlanetSnowSurfaceSnapshot> candidate){
        AIVERSE_TEST_CHECK(candidate==snow);return rendererReady;
    };
    AIVERSE_TEST_CHECK(!publication.publish(snow,2,targets,proof,render)&&!publication.ready());
    AIVERSE_TEST_CHECK(!scene.valid(bareHandle)&&scene.valid(other)&&scene.bodyCount()==count);
    const auto raised=scene.raycast(origin,delta);AIVERSE_TEST_CHECK(raised.body!=physics::kNoBody&&raised.fraction<bare.fraction);
    const auto changed=terrain.handle(0,0,0);
    rendererReady=true;
    AIVERSE_TEST_CHECK(publication.publish(snow,2,targets,proof,render)&&publication.ready());
    AIVERSE_TEST_CHECK(publication.snapshot()==snow&&terrain.handle(0,0,0)==changed);
    AIVERSE_TEST_CHECK(!publication.publish(snow,1,targets,proof,render)&&!publication.ready());
    auto melt=[](const World&,const PlanetSnowSite& site,uint64_t tick,PlanetSnowWeather& weather){
        weather.key=site.key;weather.climateTick=tick;weather.temperature=80_fx;return true;
    };
    AIVERSE_TEST_CHECK(advancePlanetSnowpack(world,*source,1,melt));
    auto dry=terraweave::freezePlanetSnowSurface(world,source,snow);
    AIVERSE_TEST_CHECK(dry&&dry->geometry==source);
    // Previous snow body is still mandatory when all snow disappears.
    AIVERSE_TEST_CHECK(!publication.publish(dry,3,{},proof,[](auto){return true;}));
    AIVERSE_TEST_CHECK(publication.publish(dry,3,targets,proof,[&](auto candidate){return candidate==dry;}));
    const auto cleared=scene.raycast(origin,delta);
    AIVERSE_TEST_CHECK(cleared.body!=physics::kNoBody&&std::abs(cleared.fraction-bare.fraction)<1e-5f);
    AIVERSE_TEST_CHECK(source->corners==original&&scene.bodyCount()==count&&scene.valid(other));
    AIVERSE_TEST_CHECK(terrain.reset(scene)&&scene.bodyCount()==0);
    fineContactCase();
    std::puts("Planet snow collision publication: PASS");
}
