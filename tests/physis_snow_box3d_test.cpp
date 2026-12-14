#include "engine/physics/PhysisSnowBox3D.h"
#include "AlwaysCheck.h"
#include <cstdio>

int main(){
    using namespace aiverse;
    using namespace aiverse::physis;
    namespace phys=aiverse::physics;
    aiverse::World w;
    Settings settings;settings.width=settings.height=1;settings.cellSizeMeters=16;
    initialize(w,settings);
    const auto column=cellAt(w,0,0);
    const auto swe=Real::fromRatio(1,10);
    w.get<Surface>(column).snowpack=swe;
    SnowpackConfig snow;snow.tickRate=60;
    snow.snowfallMmPerHour=snow.meltMmPerHourPerC=snow.compactMmPerHour=snow.driftMmPerHour=0;
    initializeSnowpack(w,snow);
    SnowContactConfig contacts;contacts.tickRate=60;contacts.yieldPa=0;contacts.fullPa=10000;
    AIVERSE_TEST_CHECK(initializePlanarSnowContacts(w,contacts));
    const auto depth=w.tryGetConst<SnowpackLayer>(column)->depth;
    std::vector<Entity> slots;
    for(int i=0;i<64;++i){const auto e=w.create();w.add<SnowLoadContact>(e);slots.push_back(e);}
    phys::SceneConfig sceneConfig;sceneConfig.tickRate=60;sceneConfig.substeps=4;
    phys::Scene scene(sceneConfig);
    phys::BodyDesc groundDesc;groundDesc.motion=phys::Motion::Static;
    groundDesc.size={16.f,1.f,16.f};groundDesc.position={8.f,float(depth.toDouble())-.5f,8.f};
    const auto ground=scene.create(groundDesc);AIVERSE_TEST_CHECK(ground);
    phys::BodyDesc sourceDesc;sourceDesc.size={.3f,.6f,.3f};sourceDesc.density=3000;
    sourceDesc.position={8.125f,float(depth.toDouble())+1.1f,8.125f};sourceDesc.sleep=false;
    const auto body=scene.create(sourceDesc);AIVERSE_TEST_CHECK(body);
    const std::array<phys::SnowBoxLoadSource,1> sources{{{body,400}}};
    const auto owns=[&](phys::BodyHandle h){return h==ground;};
    const auto none=[](phys::BodyHandle){return false;};
    uint64_t loadedTicks=0;
    for(uint64_t tick=1;tick<=120;++tick){
        auto& atmosphere=w.get<Atmosphere>(column);atmosphere.temperature=Real::fromInt(-5);
        atmosphere.snow={};atmosphere.wind={};
        advanceSurface(w,[](const Cell&){return SurfaceParameters{};});
        ++w.resource<State>()->tick;
        scene.step();
        const auto resolve=[&](phys::BodyHandle h,Vec3 p){
            AIVERSE_TEST_CHECK(h==ground);return phys::planarSnowBoxSite(w,p,tick);
        };
        AIVERSE_TEST_CHECK(!phys::collectSnowBoxContacts(scene,w,tick,tick+1,sources,owns,resolve));
        auto excluded=phys::collectSnowBoxContacts(scene,w,tick,tick,sources,none,resolve);
        AIVERSE_TEST_CHECK(excluded&&excluded->samples.empty());
        const auto batch=phys::collectSnowBoxContacts(scene,w,tick,tick,sources,owns,resolve);
        AIVERSE_TEST_CHECK(batch&&batch->completedTick==tick&&batch->sceneTick==tick);
        if(!batch->samples.empty()){
            ++loadedTicks;uint64_t force=0,area=0;
            for(const auto& sample:batch->samples){
                AIVERSE_TEST_CHECK(sample.active&&sample.completedTick==tick&&sample.site.column==column);
                force+=sample.normalLoadMilliN;area+=sample.coveredAreaCm2;
            }
            AIVERSE_TEST_CHECK(force>0&&force==batch->acceptedLoadMilliN&&area==batch->coveredAreaCm2);
            AIVERSE_TEST_CHECK(area<=400&&batch->requestedAreaCm2==400);
        }
        AIVERSE_TEST_CHECK(publishSnowContactSamples(w,tick,slots,batch->samples));
        AIVERSE_TEST_CHECK(advancePlanarSnowContacts(w,tick));
        AIVERSE_TEST_CHECK(w.tryGetConst<Surface>(column)->snowpack==swe);
    }
    AIVERSE_TEST_CHECK(loadedTicks>0&&w.tryGetConst<SnowpackLayer>(column)->depth<depth);
    AIVERSE_TEST_CHECK(!w.resourceConst<SnowContactState>()->tracks.empty());
    // Motor proxy: grounded support force supplied by its actual host.
    phys::CharacterState character;character.position={8.125f,float(depth.toDouble()),8.125f};
    character.ground=ground;
    const auto resolve=[&](phys::BodyHandle,Vec3 p){return phys::planarSnowBoxSite(w,p,120);};
    AIVERSE_TEST_CHECK(!phys::supportedSnowCharacterContact(scene,character,121,500000,200,contacts,owns,resolve));
    character.grounded=true;
    const auto supported=phys::supportedSnowCharacterContact(scene,character,121,500000,200,contacts,owns,resolve);
    AIVERSE_TEST_CHECK(supported&&supported->normalLoadMilliN==500000&&supported->coveredAreaCm2<=200);
    std::printf("PHYSIS Box3D snow contacts: PASS (%llu loaded ticks)\n",(unsigned long long)loadedTicks);
}
