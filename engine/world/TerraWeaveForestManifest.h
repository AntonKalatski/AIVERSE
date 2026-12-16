// Optional "terraweaveForest" WorldScene manifest adapter.
// Keeps game-specific JSON outside reusable TerraWeave generation/render code.
#pragma once

#include "engine/mechanics/world/WorldAssets.h"
#include "engine/world/TerraWeaveForestSpeciesManifest.h"
#include "engine/world/TerraWeaveForestScene.h"
#include "engine/render/TerraWeaveBotanicalForest.h"
#include <cstdint>
#include <memory>
#include <string>

namespace aiverse::world {

// reader: content files for optional botanical textures ("botanicalTextures").
inline std::unique_ptr<terraweave::TerraWeaveForestScene>
forestSceneFromManifest(const Json& manifest, AssetReader reader = {}) {
    if (!manifest.has("terraweaveForest")) return {};
    const Json& j = manifest["terraweaveForest"];
    if (!j.isObject())
        throw JsonError("world.terraweaveForest: expected object");
    terraweave::ForestSceneSettings settings;
    settings.retainLumaCasterGeometry=j.getBool("retainLumaCasterGeometry",manifest.getBool("retainLumaCasterGeometry"));
    settings.explicitRigidLod=j.getBool("explicitRigidLod",false);
    settings.lumaImpostorCasters=j.getBool("lumaImpostorCasters",false);
    if(settings.lumaImpostorCasters&&!settings.retainLumaCasterGeometry)
        throw JsonError("world.terraweaveForest.lumaImpostorCasters requires retainLumaCasterGeometry");
    settings.terrain.seed = static_cast<uint64_t>(worldInteger(
        j, "terrainSeed", 1, 0, INT32_MAX));
    settings.terrain.baseHeightCm = static_cast<int32_t>(worldInteger(
        j, "baseHeightCm", 0, -10000000, 10000000));
    settings.terrain.reliefCm = static_cast<int32_t>(worldInteger(
        j, "reliefCm", 6000, 0, 10000000));
    settings.terrain.basePeriodCm = static_cast<int32_t>(worldInteger(
        j, "basePeriodCm", 6400, 1, 10000000));
    settings.terrain.octaves = static_cast<uint32_t>(worldInteger(
        j, "octaves", 5, 1, 12));
    settings.biomes.seed = static_cast<uint64_t>(worldInteger(
        j, "biomeSeed", 2, 0, INT32_MAX));
    settings.biomes.seaLevelCm = static_cast<int32_t>(worldInteger(
        j, "seaLevelCm", -2500, -10000000, 10000000));
    settings.scatter.seed = static_cast<uint64_t>(worldInteger(
        j, "scatterSeed", 3, 0, INT32_MAX));
    settings.scatter.spacingCm = static_cast<int32_t>(worldInteger(
        j, "spacingCm", 450, 1, 100000));
    settings.scatter.densityPermille = static_cast<uint32_t>(worldInteger(
        j, "densityPermille", 850, 0, 1000));
    settings.chunkSizeCm = static_cast<int32_t>(worldInteger(
        j, "chunkSizeCm", 6400, 100, 100000));
    settings.radiusChunks = static_cast<uint32_t>(worldInteger(
        j, "radiusChunks", 4, 0, 8));
    settings.maxResidentChunks = static_cast<uint32_t>(worldInteger(
        j, "maxResidentChunks", 64, 1, 289));
    // WorldScene uses the existing asynchronous chunk scheduler by default;
    // native consumers constructing ForestSceneSettings directly retain the
    // previous synchronous behaviour unless they explicitly opt in.
    settings.asynchronous = j.getBool("asynchronous", true);
    settings.maxPendingJobs = static_cast<uint32_t>(worldInteger(
        j, "maxPendingJobs", 3, 1, 8));
    settings.requestsPerUpdate = static_cast<uint32_t>(worldInteger(
        j, "requestsPerUpdate", 2, 1, 8));
    settings.publicationsPerUpdate = static_cast<uint32_t>(worldInteger(
        j, "publicationsPerUpdate", 2, 1, 8));
    settings.view.highRangeCm = static_cast<int32_t>(worldInteger(
        j, "highRangeCm", 3000, 0, 100000000));
    settings.view.mediumRangeCm = static_cast<int32_t>(worldInteger(
        j, "mediumRangeCm", 9000, 0, 100000000));
    settings.view.lowRangeCm = static_cast<int32_t>(worldInteger(
        j, "lowRangeCm", 12000, 0, 100000000));
    settings.view.cullRangeCm = static_cast<int32_t>(worldInteger(
        j, "cullRangeCm", 24000, 0, 100000000));
    settings.view.farDensityPermille = static_cast<uint32_t>(worldInteger(
        j, "farDensityPermille", 650, 0, 1000));
    settings.view.impostorBlendWidthCm = static_cast<int32_t>(worldInteger(
        j, "impostorBlendWidthCm", 3000, 0, 100000000));

    // "merged": one instanced draw per species/tier/material (whole-tree
    // LOD by projected size); "perBranch": one node per branch; "auto".
    {
        const std::string geometry = j.getStr("treeGeometry", "auto");
        if (geometry == "merged") settings.treeGeometry = terraweave::ArborTreeGeometry::Merged;
        else if (geometry == "perBranch") settings.treeGeometry = terraweave::ArborTreeGeometry::PerBranch;
        else if (geometry != "auto")
            throw JsonError("world.terraweaveForest.treeGeometry: auto | merged | perBranch");
    }
    if (j.has("hierarchicalWind") && j["hierarchicalWind"].type() != Json::Type::Bool)
        throw JsonError("world.terraweaveForest.hierarchicalWind: expected boolean");
    settings.hierarchicalWind = j.getBool("hierarchicalWind", false);
    // The complete authored planar domain is explicit, never inferred
    // from camera range, current resident patches or terrain tile count.
    std::vector<terraweave::TerraWeaveForestScene::SunVsmForestCell> finiteCells;
    if(j.has("sunVsmFinite")){
        const auto& finite=j["sunVsmFinite"];
        if(!finite.isObject()||!finite.has("cells")||!finite["cells"].isArray()||
           !finite["cells"].size()||finite["cells"].size()>terraweave::kForestSunVsmMaxChunks||
           !finite.has("maxLocalWindPermille"))
            throw JsonError("world.terraweaveForest.sunVsmFinite: expected cells and maxLocalWindPermille");
        if(!settings.hierarchicalWind||!settings.retainLumaCasterGeometry||
           !settings.explicitRigidLod||!settings.lumaImpostorCasters||
           settings.treeGeometry==terraweave::ArborTreeGeometry::PerBranch)
            throw JsonError("world.terraweaveForest.sunVsmFinite: requires merged hierarchicalWind, retained geometry, explicitRigidLod and lumaImpostorCasters");
        settings.sunVsmMaxLocalWind=float(worldInteger(finite,"maxLocalWindPermille",0,0,1000))*.001f;
        const int64_t limit=terraweave::kWorldLimitCm/settings.chunkSizeCm+1;
        for(const auto& cell:finite["cells"].items()){
            if(!cell.isArray()||cell.size()!=2)
                throw JsonError("world.terraweaveForest.sunVsmFinite.cells: expected [x,z]");
            for(size_t i=0;i<2;++i)
                if(!cell[i].isNumber()||q16(cell[i].fx())%kQ16One!=0||
                   cell[i].integer()<-limit||cell[i].integer()>limit)
                    throw JsonError("world.terraweaveForest.sunVsmFinite.cells: invalid signed cell coordinate");
            finiteCells.emplace_back(cell[0].integer(),cell[1].integer());
        }
    }
    auto scene = std::make_unique<terraweave::TerraWeaveForestScene>(settings);
    // "botanicalTextures": content folder with <stem>_basecolor/normal/orm.png
    // for species declared with "preset" (oak, birch, spruce, ...).
    if (!j.has("species") || !j["species"].isArray() ||
        j["species"].size() == 0 || j["species"].size() > 64)
        throw JsonError("world.terraweaveForest.species: expected 1..64 entries");
    terraweave::BotanicalMaterialTable botanical;
    botanical.dir = j.getStr("botanicalTextures", "");
    botanical.read = reader;
    if (!botanical.dir.empty() && !reader)
        throw JsonError("world.terraweaveForest.botanicalTextures: no content reader");
    for (const auto& def : j["species"].items())
        if (def.isObject() && def.has("preset") && !botanical.dir.empty()) {
            const auto* preset = terraweave::findBotanicalPreset(def.getStr("preset"));
            if (preset) botanical.add(static_cast<uint32_t>(worldInteger(def, "id", 0, 1, INT32_MAX)), *preset);
        }
    if (!botanical.stems.empty()) scene->setPrototypeDecorator(botanical.decorator());
    for (const auto& def : j["species"].items()) {
        const auto recipe=parseForestSpeciesRecipe(def);
        const auto& profile=recipe.profile;
        terraweave::FoliageSpecies placement;
        placement.id = profile.speciesId;
        placement.weight = static_cast<uint32_t>(worldInteger(
            def, "weight", 1, 1, 100000));
        placement.biomeMask = static_cast<uint32_t>(worldInteger(
            def, "biomeMask", terraweave::kLandBiomes, 0, 127));
        placement.maxSlopePermille = static_cast<int32_t>(worldInteger(
            def, "maxSlopePermille", 800, 0, 100000));
        scene->addSpecies(profile,placement,recipe.seed,recipe.mesh);
    }
    if (j.has("exclusions")) {
        const Json& exclusions = j["exclusions"];
        if (!exclusions.isArray() || exclusions.size() > 4096)
            throw JsonError("world.terraweaveForest.exclusions: invalid");
        std::vector<terraweave::RectCm> rectangles;
        for (const auto& e : exclusions.items()) {
            if (!e.isArray() || e.size() != 4)
                throw JsonError("world.terraweaveForest.exclusions: expected [minX,minZ,maxX,maxZ]");
            terraweave::RectCm r;
            int64_t* parts[] = {&r.minX, &r.minZ, &r.maxX, &r.maxZ};
            for (size_t i = 0; i < 4; ++i) {
                if (!e[i].isNumber() ||
                    q16(e[i].fx()) % kQ16One != 0 ||
                    e[i].integer() < -terraweave::kWorldLimitCm ||
                    e[i].integer() > terraweave::kWorldLimitCm)
                    throw JsonError("world.terraweaveForest.exclusions: invalid centimetre coordinate");
                *parts[i] = e[i].integer();
            }
            rectangles.push_back(r);
        }
        scene->setExclusions(std::move(rectangles));
    }
    if(!finiteCells.empty()&&!scene->configureSunVsmFiniteDomain(finiteCells))
        throw JsonError("world.terraweaveForest.sunVsmFinite: duplicate, out-of-range or over-budget authored domain");
    return scene;
}

} // namespace aiverse::world
