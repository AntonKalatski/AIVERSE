#include "engine/world/TerraWeaveForestScene.h"
#include "engine/world/TerraWeaveForestManifest.h"
#include "engine/render/WindRigModel.h"
#include <algorithm>
#include <cmath>
#include <string>
#include "AlwaysCheck.h"
#include <cstdint>
#include <stdexcept>
#include <vector>

using namespace aiverse::terraweave;

namespace {
std::vector<FoliageInstance> flatten(const TerraWeaveForestScene& scene) {
    std::vector<FoliageInstance> result;
    for (const auto& batch : scene.visibleBatches())
        result.insert(result.end(), batch.instances.begin(), batch.instances.end());
    return result;
}

// WorldScene manifest: botanical presets + textures + GPU wind -> merged,
// textured near trees and an impostor baked from them.
void manifestBotanical() {
    using namespace aiverse::terraweave;
    using aiverse::render::AlphaMode;
    using aiverse::render::wind::findWindRig;
    // 2x2 BGRA TGA (decodeImage detects it by content, not by name).
    std::string tga(18, '\0');
    tga[2] = 2; tga[12] = 2; tga[14] = 2; tga[16] = 32; tga[17] = 8;
    for (int i = 0; i < 4; ++i) tga += std::string("\x20\x80\x30\xff", 4);
    std::vector<std::string> reads;
    aiverse::world::AssetReader reader = [&](const std::string& path, std::string& bytes) {
        reads.push_back(path);
        if (path.rfind("tex/", 0) != 0) return false;
        bytes = tga;
        return true;
    };
    const auto manifest = aiverse::Json::parse(R"({"terraweaveForest":{"hierarchicalWind":true,
        "botanicalTextures":"tex","species":[{"id":5,"preset":"oak"},{"id":6,"shape":"conifer"}]}})");
    auto scene = aiverse::world::forestSceneFromManifest(manifest, reader);
    AIVERSE_TEST_CHECK(scene != nullptr);
    const auto* oak = scene->adapter().prototype(5);
    const auto* plain = scene->adapter().prototype(6);
    AIVERSE_TEST_CHECK(oak && plain);
    AIVERSE_TEST_CHECK(oak->nodes.size() == 1 && plain->nodes.size() == 1);   // GPU wind -> merged
    // Wind-rig textures live in model images too: compare, do not expect 0.
    AIVERSE_TEST_CHECK(oak->images.size() >= plain->images.size() + 2);
    AIVERSE_TEST_CHECK(plain->materials[0].baseTex < 0 || plain->materials[0].baseTex >= int(plain->images.size()) ||
           plain->images[size_t(plain->materials[0].baseTex)].name.rfind("tex/", 0) != 0);
    AIVERSE_TEST_CHECK(oak->materials[1].alpha == AlphaMode::Mask && oak->materials[1].baseTex >= 0);
    AIVERSE_TEST_CHECK(std::any_of(reads.begin(), reads.end(), [](const std::string& r) { return r == "tex/oak_leaves_basecolor.png"; }));
    AIVERSE_TEST_CHECK(findWindRig(*oak).has_value());
    // Impostor baked from the textured near tree: some opaque texels carry
    // the leaf texture colour (green > red).
    const auto* far = scene->adapter().billboardPrototype(5);
    AIVERSE_TEST_CHECK(far && !far->images.empty());
    size_t green = 0;
    for (size_t i = 0; far && i + 3 < far->images[0].rgba.size(); i += 4)
        if (far->images[0].rgba[i + 3] && far->images[0].rgba[i + 1] > far->images[0].rgba[i]) ++green;
    AIVERSE_TEST_CHECK(green > 100);
    bool unknown = false;
    try {
        (void)aiverse::world::forestSceneFromManifest(aiverse::Json::parse(
            R"({"terraweaveForest":{"species":[{"id":1,"preset":"baobab"}]}})"));
    } catch (const std::exception&) { unknown = true; }
    AIVERSE_TEST_CHECK(unknown);
}

// Native manifest parser: finite authored cells are independent of observer
// residency, and final landscape providers revoke/rebuild the raw catalog.
void manifestFiniteSunVsm(){
    using aiverse::Json;
    using aiverse::world::forestSceneFromManifest;
    const auto manifest=Json::parse(R"({"terraweaveForest":{
        "hierarchicalWind":true,"retainLumaCasterGeometry":true,
        "explicitRigidLod":true,"lumaImpostorCasters":true,
        "asynchronous":false,"chunkSizeCm":400,"radiusChunks":0,
        "maxResidentChunks":1,"spacingCm":200,"densityPermille":1000,
        "reliefCm":0,"sunVsmFinite":{"cells":[[-1,0],[0,0]],"maxLocalWindPermille":50},
        "species":[{"id":91,"branches":4,"minHeightCm":240,"maxHeightCm":260,
                    "trunkRadiusCm":12,"leafRadiusCm":35,"biomeMask":127}]
    }})");
    auto scene=forestSceneFromManifest(manifest);
    AIVERSE_TEST_CHECK(scene&&scene->hasSunVsmFiniteDomain());
    AIVERSE_TEST_CHECK(scene->settings().sunVsmMaxLocalWind&&
        std::abs(*scene->settings().sunVsmMaxLocalWind-.05f)<.000001f);
    scene->setHeightSource([](int64_t,int64_t){return 123;});
    AIVERSE_TEST_CHECK(scene->refreshSunVsmFiniteDomain());
    scene->streamAt({-200,200});
    AIVERSE_TEST_CHECK(scene->stats().chunks==1&&scene->stats().instances==4);
    for(const auto& v:flatten(*scene))
        AIVERSE_TEST_CHECK(v.xCm<0&&v.heightCm==123);
    scene->streamAt({200,200});
    AIVERSE_TEST_CHECK(scene->stats().chunks==1&&scene->stats().instances==4);
    for(const auto& v:flatten(*scene))
        AIVERSE_TEST_CHECK(v.xCm>=0&&v.heightCm==123);
    scene->streamAt({600,200});
    AIVERSE_TEST_CHECK(scene->stats().chunks==0&&scene->visibleBatches().empty());

    auto rejects=[](const char* finite,const char* policy){
        const std::string json=std::string("{\"terraweaveForest\":{")+
            policy+",\"sunVsmFinite\":"+finite+
            ",\"species\":[{\"id\":92,\"branches\":4}]}}";
        bool refused=false;
        try{(void)forestSceneFromManifest(Json::parse(json));}
        catch(const aiverse::JsonError&){refused=true;}
        AIVERSE_TEST_CHECK(refused);
    };
    const char* qualified=R"("hierarchicalWind":true,"retainLumaCasterGeometry":true,"explicitRigidLod":true,"lumaImpostorCasters":true)";
    rejects(R"({"cells":[[0,0]],"maxLocalWindPermille":50})",R"("hierarchicalWind":false)");
    rejects(R"({"cells":[],"maxLocalWindPermille":50})",qualified);
    rejects(R"({"cells":[[0,0]],"maxLocalWindPermille":1001})",qualified);
    rejects(R"({"cells":[[0,0]],"maxLocalWindPermille":0.5})",qualified);
    rejects(R"({"cells":[[0,0]]})",qualified);
    rejects(R"({"cells":[[0.5,0]],"maxLocalWindPermille":50})",qualified);
    rejects(R"({"cells":[[0,0],[0,0]],"maxLocalWindPermille":50})",qualified);
}
}
int main() {
    manifestBotanical();
    manifestFiniteSunVsm();
    ForestSceneSettings settings;
    settings.chunkSizeCm = 2400;
    settings.radiusChunks = 0;
    settings.maxResidentChunks = 1;
    settings.scatter.spacingCm = 450;
    settings.scatter.densityPermille = 1000;
    settings.terrain.baseHeightCm = 0;
    settings.terrain.reliefCm = 0;

    settings.retainLumaCasterGeometry=true;settings.explicitRigidLod=true;
    TerraWeaveForestScene scene(settings);
    TreeProfile profile;
    profile.speciesId = 77;
    profile.primaryBranches = 5;
    FoliageSpecies placement;
    placement.id = 77;
    placement.biomeMask = kLandBiomes | biomeBit(Biome::Ocean);
    placement.maxSlopePermille = 100000;
    scene.addSpecies(profile, placement, 7);

    scene.setHeightSource([](int64_t x, int64_t z) -> int32_t {
        (void)x; (void)z; return 1234;
    });
    scene.setPlacementFilter([](const FoliageInstance& instance) {
        return instance.xCm >= 600;
    });
    scene.streamAt({600, 600});
    const auto initial = flatten(scene);
    AIVERSE_TEST_CHECK(!initial.empty());
    const auto revision = scene.stats().revision;
    const auto presentation=scene.lumaPresentationRevision();
    scene.setPresentationTick(1);AIVERSE_TEST_CHECK(scene.lumaPresentationRevision()!=presentation);
    auto sample=initial.front();
    std::vector<FloraBatch> tier{{sample.speciesId,TreeLOD::Medium,{sample}}};
    size_t submitted=0;
    scene.adapter().forEachDraw(tier,{},[&](const aiverse::render::ModelDraw& d){
        ++submitted;AIVERSE_TEST_CHECK(d.hostSelectedRigidLod&&d.lodLevel==1);
    });
    AIVERSE_TEST_CHECK(submitted==1);
    for (const auto& v : initial) {
        AIVERSE_TEST_CHECK(v.heightCm == 1234);
        AIVERSE_TEST_CHECK(v.xCm >= 600);
    }
    scene.setHeightSource([](int64_t, int64_t) -> int32_t {
        return 4321;
    });
    AIVERSE_TEST_CHECK(scene.stats().revision > revision);
    scene.streamAt({600, 600});
    const auto changed = flatten(scene);
    AIVERSE_TEST_CHECK(changed.size() == initial.size());
    for (size_t i = 0; i < initial.size(); ++i) {
        AIVERSE_TEST_CHECK(changed[i].key == initial[i].key);
        AIVERSE_TEST_CHECK(changed[i].xCm == initial[i].xCm);
        AIVERSE_TEST_CHECK(changed[i].zCm == initial[i].zCm);
        AIVERSE_TEST_CHECK(changed[i].heightCm == 4321);
    }

    scene.setPlacementFilter([](const FoliageInstance&) { return false; });
    scene.streamAt({600, 600});
    AIVERSE_TEST_CHECK(scene.stats().instances == 0);
    AIVERSE_TEST_CHECK(scene.visibleBatches().empty());

    scene.setPlacementFilter({});
    scene.streamAt({600, 600});
    AIVERSE_TEST_CHECK(scene.stats().instances > 0);

    // Local recruited lookup outside the resident patch, full identity-order
    // fallback, half-open boundaries and removal/replacement lifecycle.
    std::vector<FoliageInstance> recruits;
    for(uint64_t i=0;i<64;++i){
        FoliageInstance plant;
        plant.key=100+i;plant.speciesId=77;
        plant.xCm=100000+int64_t(i)*4800;plant.zCm=-100000;
        recruits.push_back(plant);
    }
    recruits[1].xCm=recruits[0].xCm+20;
    scene.setRecruitedPlants(recruits);
    const RectCm local{99999,-100001,100021,-99999};
    const auto picked=scene.treesInRect(local);
    AIVERSE_TEST_CHECK(picked.size()==2&&picked[0].key==100&&picked[1].key==101);
    const auto nearest=scene.nearestTreeAt(100010,-100000,100);
    AIVERSE_TEST_CHECK(nearest&&nearest->key==100);
    const auto all=scene.treesInRect({90000,-110000,500000,-90000});
    AIVERSE_TEST_CHECK(all.size()==recruits.size());
    AIVERSE_TEST_CHECK(scene.treesInRect({100000,-100000,100020,-99999}).size()==1);
    bool overflow=false;
    try{(void)scene.treesInRect(local,1);}catch(const std::length_error&){overflow=true;}
    AIVERSE_TEST_CHECK(overflow);
    scene.removeTree({100,77});
    const auto next=scene.nearestTreeAt(100010,-100000,100);
    AIVERSE_TEST_CHECK(next&&next->key==101);
    scene.restoreTree({100,77});
    recruits[0].xCm=800000;
    scene.setRecruitedPlants(recruits);
    AIVERSE_TEST_CHECK(scene.treesInRect(local).size()==1);
    const auto moved=scene.nearestTreeAt(800000,-100000,1);
    AIVERSE_TEST_CHECK(moved&&moved->key==100);
    scene.setRecruitedPlants({});

    scene.setHeightSource([](int64_t, int64_t) -> int32_t {
        return INT32_MAX;
    });
    bool threw = false;
    try { scene.streamAt({600, 600}); }
    catch (const std::out_of_range&) { threw = true; }
    AIVERSE_TEST_CHECK(threw);
}
