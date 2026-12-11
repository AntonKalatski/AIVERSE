#pragma once
// Procedural 4-bay tactical showcase yard, RuntimeBuildingGenerator perimeter buildings,
// and TerraWeaveArbor trees for SofArenaLevel.
// Merges procedural box geometry per material (reducing primitive & draw-call count by ~6x)
// and builds dedicated Bay B destructible-prop pedestals + Bay C Spider climbing blocks.

#include "SofArenaTextures.h"
#include "engine/buildings/BuildingMaterialAssets.h"
#include "engine/render/Renderer3D.h"
#include "engine/render/TerraWeaveModelAdapter.h"
#include "engine/systems/RuntimeBuildingGenerator.h"
#include "engine/world/TerraWeaveTreePresets.h"
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct SolidBox {
    render::float3 minPt{};
    render::float3 maxPt{};
    bool metallic = false;
};

struct SofArenaBuildingPlacement {
    std::unique_ptr<render::Model> model;
    render::mat4 world = render::mat4::identity();
};

struct SofArenaTreePlacement {
    std::size_t modelIndex = 0;
    render::mat4 world = render::mat4::identity();
};

struct SofArenaSceneData {
    std::unique_ptr<render::Model> groundModel;
    std::unique_ptr<render::Model> propsModel;
    std::vector<SofArenaBuildingPlacement> buildings;
    std::vector<std::unique_ptr<render::Model>> treeModels;
    std::vector<SofArenaTreePlacement> treePlacements;
    render::Mesh markingsMesh{};
    render::Mesh lampFixturesMesh{};
    render::Mesh lampBulbsMesh{};
    std::vector<SolidBox> solids;
};

struct SofArenaBuilder final {
    static constexpr float kYardMinX = -15.4f;
    static constexpr float kYardMaxX = 15.4f;
    static constexpr float kYardMinZ = -13.6f;
    static constexpr float kYardMaxZ = 15.4f;

    static void buildAll(gfx::Device& device,
                         const std::string& stylesDir,
                         SofArenaSceneData& out) {
        buildGroundModel(device, out);
        buildCoverAndProps(device, out);
        buildProceduralBuildings(device, stylesDir, out);
        buildTerraWeaveTrees(device, out);
    }

    static void appendBoxToModel(render::Model& model,
                                 int materialIndex,
                                 render::float3 center,
                                 render::float3 size,
                                 float uvTile = 1.0f) {
        using namespace render;
        const uint32_t firstVertex = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstIndex = static_cast<uint32_t>(model.indices.size());
        emitBoxGeometry(model.vertices, model.indices, center, size, uvTile);
        Primitive prim;
        prim.material = materialIndex;
        prim.firstVertex = firstVertex;
        prim.vertexCount = static_cast<uint32_t>(model.vertices.size()) - firstVertex;
        prim.firstIndex = firstIndex;
        prim.indexCount = static_cast<uint32_t>(model.indices.size()) - firstIndex;
        model.meshes[0].primitives.push_back(prim);
    }

private:
    struct StagedBox {
        render::float3 center{};
        render::float3 size{};
        float uvTile = 1.0f;
    };

    // Groups boxes by materialIndex so each material emits exactly ONE merged Primitive.
    struct MaterialBoxBatcher {
        std::map<int, std::vector<StagedBox>> buckets;

        void add(int matIdx, render::float3 center, render::float3 size, float uvTile) {
            buckets[matIdx].push_back({center, size, uvTile});
        }

        void flushToModel(render::Model& model) const {
            using namespace render;
            for (const auto& [matIdx, boxes] : buckets) {
                if (boxes.empty()) continue;
                const uint32_t firstVertex = static_cast<uint32_t>(model.vertices.size());
                const uint32_t firstIndex = static_cast<uint32_t>(model.indices.size());
                for (const auto& b : boxes) {
                    emitBoxGeometry(model.vertices, model.indices, b.center, b.size, b.uvTile);
                }
                Primitive prim;
                prim.material = matIdx;
                prim.firstVertex = firstVertex;
                prim.vertexCount = static_cast<uint32_t>(model.vertices.size()) - firstVertex;
                prim.firstIndex = firstIndex;
                prim.indexCount = static_cast<uint32_t>(model.indices.size()) - firstIndex;
                model.meshes[0].primitives.push_back(prim);
            }
        }
    };

    static void emitBoxGeometry(std::vector<render::ModelVertex>& verts,
                                std::vector<uint32_t>& inds,
                                render::float3 center,
                                render::float3 size,
                                float uvTile) {
        using namespace render;
        const float hx = size.x * 0.5f;
        const float hy = size.y * 0.5f;
        const float hz = size.z * 0.5f;

        auto addFace = [&](float3 a, float3 b, float3 c, float3 d, float3 n, float uScale, float vScale) {
            const uint32_t base = static_cast<uint32_t>(verts.size());
            const float3 pts[4] = {a, b, c, d};
            const float2 uvs[4] = {{0, 0}, {uScale, 0}, {uScale, vScale}, {0, vScale}};
            for (int i = 0; i < 4; ++i) {
                ModelVertex v;
                v.pos = center + pts[i];
                v.nrm = n;
                v.uv = uvs[i];
                v.color = 0xffffffffu;
                verts.push_back(v);
            }
            inds.push_back(base + 0);
            inds.push_back(base + 1);
            inds.push_back(base + 2);
            inds.push_back(base + 0);
            inds.push_back(base + 2);
            inds.push_back(base + 3);
        };

        addFace({-hx,  hy, -hz}, {-hx,  hy,  hz}, { hx,  hy,  hz}, { hx,  hy, -hz}, {0,  1, 0}, size.x * uvTile, size.z * uvTile);
        addFace({-hx, -hy,  hz}, {-hx, -hy, -hz}, { hx, -hy, -hz}, { hx, -hy,  hz}, {0, -1, 0}, size.x * uvTile, size.z * uvTile);
        addFace({-hx, -hy,  hz}, { hx, -hy,  hz}, { hx,  hy,  hz}, {-hx,  hy,  hz}, {0, 0,  1}, size.x * uvTile, size.y * uvTile);
        addFace({ hx, -hy, -hz}, {-hx, -hy, -hz}, {-hx,  hy, -hz}, { hx,  hy, -hz}, {0, 0, -1}, size.x * uvTile, size.y * uvTile);
        addFace({ hx, -hy,  hz}, { hx, -hy, -hz}, { hx,  hy, -hz}, { hx,  hy,  hz}, { 1, 0, 0}, size.z * uvTile, size.y * uvTile);
        addFace({-hx, -hy, -hz}, {-hx, -hy,  hz}, {-hx,  hy,  hz}, {-hx,  hy, -hz}, {-1, 0, 0}, size.z * uvTile, size.y * uvTile);
    }

    static void addSolidBox(SofArenaSceneData& out,
                            MaterialBoxBatcher& batcher,
                            int matIdx,
                            render::float3 center,
                            render::float3 size,
                            float uvTile,
                            bool metallic,
                            bool collide = true) {
        batcher.add(matIdx, center, size, uvTile);
        if (collide) {
            const render::float3 half = size * 0.5f;
            out.solids.push_back({center - half, center + half, metallic});
        }
    }

    static void buildGroundModel(gfx::Device& device, SofArenaSceneData& out) {
        using namespace render;
        out.groundModel = std::make_unique<Model>();
        out.groundModel->path = "sof-arena/ground";
        out.groundModel->batching.autoLod = false;
        out.groundModel->meshes.push_back({"ground"});

        out.groundModel->images.push_back(SofArenaTextures::makeAsphaltTexture(256));
        out.groundModel->images.push_back(SofArenaTextures::makeGrassTexture(128));

        Material asphalt;
        asphalt.name = "sof.asphalt";
        asphalt.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
        asphalt.roughness = 0.86f;
        asphalt.metallic = 0.0f;
        asphalt.baseTex = 0;
        out.groundModel->materials.push_back(asphalt);

        Material grass;
        grass.name = "sof.grass";
        grass.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
        grass.roughness = 0.92f;
        grass.metallic = 0.0f;
        grass.baseTex = 1;
        out.groundModel->materials.push_back(grass);

        MaterialBoxBatcher batcher;
        batcher.add(0, {0.0f, -0.10f, 1.0f}, {36.0f, 0.20f, 34.0f}, 0.22f);
        batcher.add(1, {0.0f, -0.14f, 2.0f}, {120.0f, 0.20f, 120.0f}, 0.14f);
        batcher.add(1, {-13.5f, 0.03f, 13.5f}, {4.2f, 0.06f, 4.2f}, 0.4f);
        batcher.add(1, { 13.5f, 0.03f, 13.5f}, {4.2f, 0.06f, 4.2f}, 0.4f);
        batcher.add(1, {-13.8f, 0.03f, -11.2f}, {3.8f, 0.06f, 4.0f}, 0.4f);
        batcher.add(1, { 13.8f, 0.03f, -11.2f}, {3.8f, 0.06f, 4.0f}, 0.4f);
        batcher.flushToModel(*out.groundModel);

        Node root;
        root.name = "ground";
        root.mesh = 0;
        out.groundModel->nodes.push_back(root);
        for (const auto& p : out.groundModel->meshes[0].primitives) {
            generateTangents(out.groundModel->vertices, out.groundModel->indices, p.firstIndex, p.indexCount);
        }
        out.groundModel->finalize();
        (void)uploadModel(device, *out.groundModel);
    }

    static void buildCoverAndProps(gfx::Device& device, SofArenaSceneData& out) {
        using namespace render;
        out.propsModel = std::make_unique<Model>();
        out.propsModel->path = "sof-arena/props";
        out.propsModel->batching.autoLod = false;
        out.propsModel->meshes.push_back({"props"});

        out.propsModel->images.push_back(SofArenaTextures::makeAsphaltTexture(128));
        out.propsModel->images.push_back(SofArenaTextures::makeCorrugatedTexture(128, 165, 58, 44, 511u));
        out.propsModel->images.push_back(SofArenaTextures::makeCorrugatedTexture(128, 52, 92, 138, 613u));
        out.propsModel->images.push_back(SofArenaTextures::makeCrateTexture(128));

        Material concrete;
        concrete.name = "sof.concrete";
        concrete.baseColor = {1.15f, 1.13f, 1.08f, 1.0f};
        concrete.roughness = 0.88f;
        concrete.baseTex = 0;
        out.propsModel->materials.push_back(concrete); // 0

        Material redContainer;
        redContainer.name = "sof.container.red";
        redContainer.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
        redContainer.metallic = 0.45f;
        redContainer.roughness = 0.52f;
        redContainer.baseTex = 1;
        out.propsModel->materials.push_back(redContainer); // 1

        Material blueContainer;
        blueContainer.name = "sof.container.blue";
        blueContainer.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
        blueContainer.metallic = 0.45f;
        blueContainer.roughness = 0.52f;
        blueContainer.baseTex = 2;
        out.propsModel->materials.push_back(blueContainer); // 2

        Material woodCrate;
        woodCrate.name = "sof.crate";
        woodCrate.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
        woodCrate.roughness = 0.82f;
        woodCrate.baseTex = 3;
        out.propsModel->materials.push_back(woodCrate); // 3

        Material darkSteel;
        darkSteel.name = "sof.steel";
        darkSteel.baseColor = {0.16f, 0.19f, 0.22f, 1.0f};
        darkSteel.metallic = 0.72f;
        darkSteel.roughness = 0.40f;
        out.propsModel->materials.push_back(darkSteel); // 4

        MaterialBoxBatcher batcher;

        // Perimeter concrete walls & buttresses
        addSolidBox(out, batcher, 0, {0.0f, 1.25f, 16.2f}, {33.0f, 2.5f, 0.6f}, 0.35f, false);
        addSolidBox(out, batcher, 0, {0.0f, 1.25f, -14.2f}, {33.0f, 2.5f, 0.6f}, 0.35f, false);
        addSolidBox(out, batcher, 0, {-16.2f, 1.25f, 1.0f}, {0.6f, 2.5f, 30.8f}, 0.35f, false);
        addSolidBox(out, batcher, 0, { 16.2f, 1.25f, 1.0f}, {0.6f, 2.5f, 30.8f}, 0.35f, false);
        for (float px = -12.0f; px <= 12.0f; px += 6.0f) {
            batcher.add(0, {px, 1.45f, 16.0f}, {0.7f, 2.9f, 0.9f}, 0.5f);
            batcher.add(0, {px, 1.45f, -14.0f}, {0.7f, 2.9f, 0.9f}, 0.5f);
        }

        // Flanking shipping containers framing the 4-bay range
        addSolidBox(out, batcher, 1, {-9.2f, 1.35f, 6.2f}, {2.6f, 2.7f, 6.2f}, 0.5f, true);
        addSolidBox(out, batcher, 2, { 9.2f, 1.35f, 4.4f}, {2.6f, 2.7f, 6.2f}, 0.5f, true);

        // Tactical low cover shifted slightly outward so Bay B & Bay C stay cleanly visible from player start
        addSolidBox(out, batcher, 0, {-7.6f, 0.52f, -2.4f}, {2.1f, 1.04f, 0.66f}, 0.5f, false);
        addSolidBox(out, batcher, 0, { 7.6f, 0.52f, -2.0f}, {2.1f, 1.04f, 0.66f}, 0.5f, false);
        // Bay D rear blast berm
        addSolidBox(out, batcher, 0, { 0.0f, 0.52f, 11.8f}, {4.2f, 1.04f, 0.72f}, 0.5f, false);

        // Bay B (Left Fracture Stand, X = -4.8):
        //   1) Steel mounting gantry for Tempered Glass Pane (aperture center {-4.8, 1.55, 1.8}, 1.65m x 1.40m)
        addSolidBox(out, batcher, 4, {-4.8f, 0.42f, 1.8f}, {1.90f, 0.84f, 0.34f}, 0.8f, true);  // base plinth
        addSolidBox(out, batcher, 4, {-5.68f, 1.56f, 1.8f}, {0.11f, 1.46f, 0.14f}, 0.8f, true); // left post
        addSolidBox(out, batcher, 4, {-3.92f, 1.56f, 1.8f}, {0.11f, 1.46f, 0.14f}, 0.8f, true); // right post
        addSolidBox(out, batcher, 4, {-4.8f, 2.31f, 1.8f}, {1.88f, 0.10f, 0.14f}, 0.8f, true);  // top header
        //   2) Concrete foundation curb for Destructible Concrete Wall slab (center {-4.8, 1.15, 4.4})
        addSolidBox(out, batcher, 0, {-4.8f, 0.07f, 4.4f}, {2.02f, 0.14f, 0.46f}, 0.6f, false);

        // Bay C (Right Heavy & Climbing Pad, X = +4.6):
        //   Two-tier concrete climb block so 8-legged Spider SurfaceLocomotion climbs real arena solids!
        addSolidBox(out, batcher, 0, {4.6f, 0.15f, 5.15f}, {2.40f, 0.30f, 0.60f}, 0.6f, false);
        addSolidBox(out, batcher, 0, {4.6f, 0.30f, 6.20f}, {2.40f, 0.60f, 1.50f}, 0.6f, false);

        // Side crates & steel drums outside the 4 active test bays
        addSolidBox(out, batcher, 3, {-7.8f, 0.55f, 1.2f}, {1.15f, 1.10f, 1.15f}, 0.9f, false);
        addSolidBox(out, batcher, 3, { 7.4f, 0.58f, 1.0f}, {1.20f, 1.16f, 1.20f}, 0.9f, false);
        addSolidBox(out, batcher, 3, { 7.3f, 1.56f, 0.9f}, {0.82f, 0.80f, 0.82f}, 1.0f, false);
        addSolidBox(out, batcher, 3, {-7.6f, 0.50f, -6.5f}, {1.10f, 1.00f, 1.10f}, 0.9f, false);
        addSolidBox(out, batcher, 4, {-7.8f, 0.48f, -0.2f}, {0.62f, 0.96f, 0.62f}, 1.0f, true);
        addSolidBox(out, batcher, 4, { 7.5f, 0.48f, 2.5f}, {0.62f, 0.96f, 0.62f}, 1.0f, true);

        // Corner planter curbs
        batcher.add(0, {-13.5f, 0.10f, 11.4f}, {4.4f, 0.20f, 0.25f}, 0.6f);
        batcher.add(0, {-11.4f, 0.10f, 13.5f}, {0.25f, 0.20f, 4.4f}, 0.6f);
        batcher.add(0, { 13.5f, 0.10f, 11.4f}, {4.4f, 0.20f, 0.25f}, 0.6f);
        batcher.add(0, { 11.4f, 0.10f, 13.5f}, {0.25f, 0.20f, 4.4f}, 0.6f);

        batcher.flushToModel(*out.propsModel);

        Node root;
        root.name = "props";
        root.mesh = 0;
        out.propsModel->nodes.push_back(root);
        for (const auto& p : out.propsModel->meshes[0].primitives) {
            generateTangents(out.propsModel->vertices, out.propsModel->indices, p.firstIndex, p.indexCount);
        }
        out.propsModel->finalize();
        (void)uploadModel(device, *out.propsModel);

        // Painted 4-bay range markings & hazard stripes (y=0.008, safely below blood pools at y=0.014+).
        MeshBuilder marks;
        const uint32_t hazardYellow = rgba(212, 174, 58);
        const uint32_t fadedWhite = rgba(196, 200, 205);
        const uint32_t bayCyan = rgba(68, 176, 208);
        const uint32_t bayAmber = rgba(216, 128, 48);

        // Firing line & Bay A (Center Humanoid Lane)
        marks.color(hazardYellow).box({0.0f, 0.008f, -3.5f}, {12.8f, 0.012f, 0.14f});
        marks.color(hazardYellow).box({0.0f, 0.008f,  0.8f}, { 6.8f, 0.012f, 0.10f});
        marks.color(fadedWhite).box({-3.6f, 0.008f, 3.0f}, {0.10f, 0.012f, 13.0f});
        marks.color(fadedWhite).box({ 3.6f, 0.008f, 3.0f}, {0.10f, 0.012f, 13.0f});
        marks.color(fadedWhite).box({ 0.0f, 0.008f, 7.2f}, {12.0f, 0.012f, 0.10f}); // Bay D patrol boundary

        // Bay B (Left Destructible Prop Bay outline in cyan)
        marks.color(bayCyan).box({-4.8f, 0.008f, 0.6f}, {2.6f, 0.012f, 0.09f});
        marks.color(bayCyan).box({-4.8f, 0.008f, 5.6f}, {2.6f, 0.012f, 0.09f});
        marks.color(bayCyan).box({-6.1f, 0.008f, 3.1f}, {0.09f, 0.012f, 5.1f});

        // Bay C (Right Heavy Mech / Spider Climbing Pad outline in amber)
        marks.color(bayAmber).box({ 4.6f, 0.008f, 0.6f}, {2.8f, 0.012f, 0.09f});
        marks.color(bayAmber).box({ 4.6f, 0.008f, 7.1f}, {2.8f, 0.012f, 0.09f});
        marks.color(bayAmber).box({ 6.0f, 0.008f, 3.85f}, {0.09f, 0.012f, 6.6f});
        out.markingsMesh = marks.upload(device);

        MeshBuilder poles;
        MeshBuilder bulbs;
        const uint32_t poleSteel = rgba(48, 52, 58);
        const float3 lampCoords[4] = {
            {-11.2f, 0.0f, -4.8f},
            { 11.2f, 0.0f, -4.8f},
            {-11.2f, 0.0f,  8.8f},
            { 11.2f, 0.0f,  8.8f}
        };
        for (const auto& lp : lampCoords) {
            const float inward = lp.x < 0.0f ? 0.65f : -0.65f;
            poles.color(poleSteel).cylinder(lp, 0.11f, 6.2f, 10, true, 0.07f);
            poles.color(poleSteel).box({lp.x + inward * 0.5f, 6.15f, lp.z}, {1.2f, 0.10f, 0.14f});
            bulbs.color(rgba(255, 240, 200)).box({lp.x + inward, 5.98f, lp.z}, {0.55f, 0.12f, 0.34f});
            out.solids.push_back({{lp.x - 0.18f, 0.0f, lp.z - 0.18f},
                                  {lp.x + 0.18f, 6.2f, lp.z + 0.18f}, true});
        }
        out.lampFixturesMesh = poles.upload(device);
        out.lampBulbsMesh = bulbs.upload(device);
    }

    static std::string readTextFile(const std::filesystem::path& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f) {
            return {};
        }
        std::ostringstream ss;
        ss << f.rdbuf();
        return ss.str();
    }

    static std::string embeddedIndustrialStyleJson() {
        return R"({
  "id": "industrial-steel",
  "name": "Industrial Tactical Warehouse",
  "materials": {
    "hull":     {"color": [0.46, 0.50, 0.54], "metallic": 0.42, "roughness": 0.52, "surfacePattern": "corrugated", "surfaceSeed": 7101, "uvScale": [0.95, 0.95], "normalScale": 0.9, "occlusionStrength": 1},
    "steel":    {"color": [0.22, 0.25, 0.29], "metallic": 0.78, "roughness": 0.42, "surfacePattern": "metal",      "surfaceSeed": 7102, "uvScale": [1.0, 1.0],   "normalScale": 0.6, "occlusionStrength": 1},
    "concrete": {"color": [0.48, 0.48, 0.46], "metallic": 0.04, "roughness": 0.86, "surfacePattern": "concrete",   "surfaceSeed": 7104, "uvScale": [0.75, 0.75], "normalScale": 0.85,"occlusionStrength": 1},
    "trim":     {"color": [0.16, 0.18, 0.20], "metallic": 0.72, "roughness": 0.44, "surfacePattern": "metal",      "surfaceSeed": 7106, "uvScale": [2.0, 2.0],   "normalScale": 0.6, "occlusionStrength": 1},
    "deck":     {"color": [0.30, 0.34, 0.39], "metallic": 0.55, "roughness": 0.50, "surfacePattern": "corrugated", "surfaceSeed": 7108, "uvScale": [1.0, 1.0],   "normalScale": 0.9, "occlusionStrength": 1},
    "glass":    {"color": [0.14, 0.21, 0.26], "metallic": 0.18, "roughness": 0.14, "surfacePattern": "glass",      "surfaceSeed": 7109, "uvScale": [2.0, 2.0],   "normalScale": 0.4, "occlusionStrength": 1},
    "glassLit": {"color": [0.58, 0.62, 0.55], "metallic": 0.10, "roughness": 0.18, "surfacePattern": "glass",      "surfaceSeed": 7110, "uvScale": [2.0, 2.0],   "normalScale": 0.4, "occlusionStrength": 1, "emissive": [0.90, 0.86, 0.66], "emissiveStrength": 1.1}
  },
  "palette": {
    "shell": "hull", "roof": "deck", "trim": "trim", "accent": "steel",
    "base": "concrete", "glass": "glass", "glassLit": "glassLit", "door": "steel"
  },
  "functions": {
    "workshop":   {"size": [18, 12], "height": [7.5, 9.0], "massing": "bastion", "taper": 0, "chamfer": 0.08, "roofRise": 1.8, "bands": 2, "door": {"width": 0.22, "height": 0.55, "count": 1}, "pad": 0.4, "body": "shed",  "facadeBay": 6.0, "facadeStorey": 3.8, "glazingFraction": 0.65, "profileRoofScale": 0.75},
    "hall":       {"size": [22, 14], "height": [9.0, 11.0],"massing": "bastion", "taper": 0, "chamfer": 0.08, "roofRise": 2.4, "bands": 2, "door": {"width": 0.18, "height": 0.50, "count": 2}, "pad": 0.4, "body": "gable", "facadeBay": 6.0, "facadeStorey": 4.2, "glazingFraction": 0.70, "profileRoofScale": 0.85},
    "watchtower": {"size": [8, 8],   "height": [11.5,13.5],"massing": "bastion", "taper": 0, "chamfer": 0.08, "roofRise": 0.6, "bands": 3, "door": {"width": 0.24, "height": 0.26, "count": 1}, "pad": 0.6, "body": "flat",  "facadeBay": 4.0, "facadeStorey": 3.6, "glazingFraction": 0.60, "profileRoofScale": 0.60}
  }
})";
    }

    static void buildProceduralBuildings(gfx::Device& device,
                                         const std::string& stylesDir,
                                         SofArenaSceneData& out) {
        using namespace lib::systems;
        RuntimeBuildingGenerator gen;
        std::string err;

        std::string styleJson;
        if (!stylesDir.empty()) {
            styleJson = readTextFile(std::filesystem::path(stylesDir) / "industrial-steel.json");
        }
        if (styleJson.empty() || !gen.registerStyleJson(styleJson, &err)) {
            (void)gen.registerStyleJson(embeddedIndustrialStyleJson(), &err);
        }

        bool hasModern = false;
        if (!stylesDir.empty()) {
            const std::string modernJson = readTextFile(std::filesystem::path(stylesDir) / "modern.json");
            if (!modernJson.empty() && gen.registerStyleJson(modernJson, &err)) {
                hasModern = true;
            }
        }

        BuildingSurfaceCache surfaceCache;
        struct Spec {
            const char* style;
            const char* func;
            uint64_t seed;
            StructureSize size;
            render::float3 pos;
            float yawRad;
        };
        const Spec specs[5] = {
            {"industrial-steel", "hall",       101u, {26.0f, 9.5f, 12.0f}, {-13.0f, 0.0f, 21.0f}, 0.0f},
            {"industrial-steel", "watchtower", 202u, { 7.0f, 13.0f, 7.0f}, { 22.5f, 0.0f, 21.5f}, 0.0f},
            {hasModern ? "modern" : "industrial-steel",
             hasModern ? "residence" : "workshop", 303u, {11.0f, 11.5f, 22.0f}, {-33.5f, 0.0f, -10.0f}, 0.0f},
            {"industrial-steel", "workshop",   404u, {11.0f, 9.0f, 20.0f}, { 23.0f, 0.0f, -9.0f}, 0.0f},
            {hasModern ? "modern" : "industrial-steel",
             hasModern ? "workshop" : "hall",  505u, {28.0f, 9.5f, 10.0f}, {-14.0f, 0.0f, -29.0f}, 0.0f}
        };

        for (std::size_t i = 0; i < 5; ++i) {
            RuntimeBuildingRequest req;
            req.style = specs[i].style;
            req.function = specs[i].func;
            req.seed = specs[i].seed;
            req.size = specs[i].size;
            const RuntimeBuildingResult res = gen.generate(req);
            if (!res) {
                continue;
            }
            std::string bindErr;
            auto model = building::runtimeTexturedBuildingModel(
                res.building, {}, "sof-building-" + std::to_string(i), &bindErr, &surfaceCache);
            if (!model) {
                model = building::runtimeBuildingModel(res.building, "sof-building-" + std::to_string(i));
            }
            if (!model) {
                continue;
            }
            render::generateTangents(model->vertices, model->indices, 0,
                                     static_cast<uint32_t>(model->indices.size()));
            model->finalize();
            if (render::uploadModel(device, *model)) {
                SofArenaBuildingPlacement bp;
                bp.model = std::move(model);
                bp.world = render::mat4::translate(specs[i].pos) * render::mat4::rotateY(specs[i].yawRad);
                out.buildings.push_back(std::move(bp));
            }
        }
    }

    static void buildTerraWeaveTrees(gfx::Device& device, SofArenaSceneData& out) {
        using namespace terraweave;
        struct SpeciesCfg {
            const char* name;
            uint64_t seed;
            bool conifer;
        };
        const SpeciesCfg species[3] = {
            {"oak",   4101u, false},
            {"pine",  4202u, true},
            {"birch", 4303u, false}
        };

        for (std::size_t i = 0; i < 3; ++i) {
            const TreePreset* preset = findBotanicalPreset(species[i].name);
            if (!preset) {
                continue;
            }
            ArborMeshSettings cfg;
            cfg.radialSegments = 8;
            cfg.doubleSidedLeaves = true;
            cfg.leafPlanes = 2;
            cfg.naturalConifer = species[i].conifer;
            cfg.naturalBroadleaf = !species[i].conifer;
            cfg.organicBranches = true;
            cfg.trunkFlare = true;
            std::unique_ptr<render::Model> model;
            try {
                model = makeArborModel(preset->profile, species[i].seed, cfg);
            } catch (const std::exception&) {
                ArborMeshSettings fallbackCfg;
                fallbackCfg.radialSegments = 6;
                fallbackCfg.doubleSidedLeaves = true;
                model = makeArborModel(preset->profile, species[i].seed, fallbackCfg);
            }
            if (!model) {
                continue;
            }

            model->images.push_back(SofArenaTextures::makeBarkTexture(128));
            model->images.push_back(SofArenaTextures::makeFoliageCutoutTexture(
                128, species[i].conifer, 900u + uint32_t(i) * 31u));
            if (model->materials.size() >= 2) {
                model->materials[0].baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
                model->materials[0].baseTex = 0;
                model->materials[0].roughness = 0.90f;

                model->materials[1].baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
                model->materials[1].baseTex = 1;
                model->materials[1].alpha = render::AlphaMode::Mask;
                model->materials[1].alphaCutoff = 0.42f;
                model->materials[1].doubleSided = true;
                model->materials[1].roughness = 0.82f;
            }
            if (render::uploadModel(device, *model)) {
                out.treeModels.push_back(std::move(model));
            }
        }

        if (out.treeModels.empty()) {
            return;
        }

        struct Spot {
            std::size_t kind;
            render::float3 pos;
            float scale;
            float yaw;
        };
        const Spot spots[8] = {
            {0, {-13.4f, 0.0f,  13.2f}, 0.48f, 0.4f},
            {1, { 13.4f, 0.0f,  13.2f}, 0.46f, 1.2f},
            {2, {-13.6f, 0.0f, -11.0f}, 0.48f, 2.1f},
            {0, { 13.6f, 0.0f, -11.0f}, 0.46f, 0.9f},
            {1, {-22.0f, 0.0f,  21.5f}, 0.68f, 1.7f},
            {2, {-22.0f, 0.0f, -19.5f}, 0.64f, 2.8f},
            {1, { 22.0f, 0.0f, -19.0f}, 0.64f, 1.5f},
            {0, { -1.5f, 0.0f,  38.0f}, 0.78f, 2.4f}
        };

        for (const auto& s : spots) {
            const std::size_t idx = s.kind % out.treeModels.size();
            SofArenaTreePlacement tp;
            tp.modelIndex = idx;
            tp.world = render::mat4::translate(s.pos) *
                       render::mat4::rotateY(s.yaw) *
                       render::mat4::scale({s.scale, s.scale, s.scale});
            out.treePlacements.push_back(tp);
            if (s.pos.x > kYardMinX && s.pos.x < kYardMaxX &&
                s.pos.z > kYardMinZ && s.pos.z < kYardMaxZ) {
                out.solids.push_back({{s.pos.x - 0.45f, 0.0f, s.pos.z - 0.45f},
                                      {s.pos.x + 0.45f, 3.8f, s.pos.z + 0.45f}, false});
            }
        }
    }
};

} // namespace aiverse::demo::anatomy_fps
