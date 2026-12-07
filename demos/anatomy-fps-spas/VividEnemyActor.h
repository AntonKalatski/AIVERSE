#pragma once
// Native 3D enemy presentation wrapping AIVERSE's canonical VIVID digital human pipeline:
//   - Real rigged VividActors (CC0 MakeHuman pack) with Studio shader graphs & ARKit MorphBinding
//   - Fallback to vivid::generateHumanFigure (High PBR skin/eye/hair + draped groom cards)
//   - Real CMU Motion Capture BVH walking via vivid::humanMocapWalk + render::BvhWalkStanceLock
//   - Full 20-bone articulated combat/trauma poses: directional hit-flinch, one-leg hop & grab stump,
//     gravity-eased collapse onto back with writhing limbs, and limp relaxed death pose
//   - 14-zone skinned mesh slicing + 3 spatial character-matched textured sub-chunks per zone
//     for zero-stretch dismemberment AND character-matched shredded limb/torso gore!

#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include "engine/character/vivid/Face.h"
#include "engine/character/vivid/HumanAppearance.h"
#include "engine/character/vivid/HumanDNA.h"
#include "engine/character/vivid/HumanFaceShape.h"
#include "engine/character/vivid/HumanHairFringe.h"
#include "engine/character/vivid/HumanIdleFace.h"
#include "engine/character/vivid/HumanPreview.h"
#include "engine/character/vivid/HumanPreviewAnimation.h"
#include "engine/character/vivid/HumanRig.h"
#include "engine/character/vivid/HumanWalkPreview.h"
#include "engine/character/vivid/MorphBinding.h"
#include "engine/render/Animation.h"
#include "engine/render/BvhWalkCycle.h"
#include "engine/render/BvhWalkRetarget.h"
#include "engine/render/Model.h"
#include "engine/render/Renderer3D.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

enum class EnemyBehaviorMode : int {
    StandTarget = 0,
    PatrolYard = 1,
    AdvanceToPlayer = 2
};

enum class EnemyFallState : uint8_t {
    Standing = 0,
    HoppingGrabStump = 1,
    FallenOnBack = 2
};

// Shared CMU MotionBuilder BVH library loaded once from mocap/ (outside git).
struct VividMocapLibrary {
    render::BvhMotion walkMotion;
    render::BvhMotion walkAltMotion;
    render::BvhMotion advanceMotion;
    bool hasWalk = false;
    bool hasWalkAlt = false;
    bool hasAdvance = false;

    void loadFromDir(const std::string& dir) {
        hasWalk = hasWalkAlt = hasAdvance = false;
        if (dir.empty()) {
            return;
        }
        namespace fs = std::filesystem;
        auto tryLoad = [&](const std::initializer_list<const char*>& candidates,
                           render::BvhMotion& out) -> bool {
            std::error_code ec;
            for (const char* file : candidates) {
                const fs::path p = fs::path(dir) / file;
                if (!fs::is_regular_file(p, ec)) {
                    continue;
                }
                std::ifstream in(p, std::ios::binary);
                if (!in) {
                    continue;
                }
                const std::string text(std::istreambuf_iterator<char>(in), {});
                try {
                    out = render::parseBvhMotion(text);
                    if (out.frames.size() >= 10) {
                        return true;
                    }
                } catch (const std::exception& ex) {
                    std::cerr << "[anatomy-fps-spas] BVH parse skip (" << file << "): " << ex.what() << "\n";
                }
            }
            return false;
        };

        hasWalk = tryLoad({"cmu_35_01.bvh", "walk.bvh", "cmu_16_15.bvh"}, walkMotion);
        hasWalkAlt = tryLoad({"cmu_16_15.bvh", "walk2.bvh", "walk.bvh"}, walkAltMotion);
        hasAdvance = tryLoad({"advance.bvh", "walk2.bvh", "cmu_16_15.bvh"}, advanceMotion);
    }

    bool loadedAny() const noexcept { return hasWalk || hasWalkAlt || hasAdvance; }
};

// Shared GPU-resident VIVID model bundle so severed limbs and textured character sub-chunks
// persist on the floor even if the source enemy is later removed or replaced.
struct VividModelBundle {
    vivid::HumanPreviewAsset asset;
    std::vector<render::Material> materials;
    int fleshMaterialIndex = -1;
    int boneMaterialIndex = -1;
    int headNodeIndex = -1;
    int portraitNodeIndex = -1;
    bool isSkinnedActor = false;
    vivid::MorphBinding morphBinding;
    std::map<int64_t, std::vector<int>> zoneRenderNodes;
    std::map<int64_t, std::array<std::vector<int>, 3>> zoneSubChunkNodes;
    std::map<int64_t, std::array<render::float3, 3>> zoneSubChunkBindCenter;
    std::vector<uint8_t> subChunkNodeFlags;
    vivid::HumanMocapWalk mocapWalk;
    vivid::HumanMocapWalk mocapAdvance;
    bool hasMocapWalk = false;
    bool hasMocapAdvance = false;
    std::string sourceLabel;
    float modelScale = 1.0f;
    float modelFloorOffsetY = 0.0f;

    void releaseGpu(gfx::Device& device) {
        if (asset.head) {
            render::releaseModel(device, *asset.head);
        }
        if (asset.hair) {
            render::releaseModel(device, *asset.hair);
        }
        asset = {};
    }
};

struct SeveredLimbPiece {
    render::float3 pos{};
    render::float3 vel{};
    render::float3 rot{};
    render::float3 angVel{};
    float restRadius = 0.09f;
    float hitRadius = 0.16f;
    float age = 0.0f;
    bool settled = false;
    bool playedImpactSound = false;
    bool spawnedPool = false;

    // 0 = whole detached VIVID limb/head
    // 1 = sculpted PBR meat+bone gib chunk
    // 2 = shattered FLESH armor plate shard
    // 3 = character-matched textured VividActors sub-chunk (shredded limb/torso piece)
    int pieceKind = 0;
    render::float3 gibScale{0.11f, 0.08f, 0.13f};
    int gibVariant = 0;

    // Real VIVID model subset when pieceKind == 0 or pieceKind == 3:
    std::shared_ptr<VividModelBundle> bundle;
    std::vector<int64_t> includedZones;
    std::map<int64_t, int> zoneAnchorNodes;
    std::vector<render::mat4> localNodeMatrices;
    std::vector<int> nodeMaterials;
    std::vector<uint8_t> nodeMask;
    render::Pose frozenPose;
    bool includeHair = false;
    render::mat4 hairLocalMatrix = render::mat4::identity();
    render::float3 cutCapLocalPos{};
    float cutCapRadius = 0.055f;
};

struct BloodParticle {
    render::float3 pos{};
    render::float3 vel{};
    float size = 0.020f;
    float age = 0.0f;
    float maxAge = 0.55f;
};

struct BloodPool {
    render::float3 pos{};
    float currentRadius = 0.08f;
    float targetRadius = 0.34f;
    float yaw = 0.0f;
};

struct ActiveStump {
    int64_t parentZoneId = 0;
    int64_t detachedZoneId = 0;
    int anchorNodeIdx = -1;
    render::float3 fallbackLocalOffset{};
    float radius = 0.062f;
};

struct EnemyOverlayMeshes {
    const render::Model* stumpFleshModel = nullptr;
    const render::Model* stumpBoneModel = nullptr;
    const render::Model* exposedRibsModel = nullptr;
    const render::Mesh* armorVest = nullptr;
};

struct VividArchetypeSpec {
    const char* label;
    const char* dnaPreset;
    const char* actorRelPath;   // Relative path inside VividActors/ (CC0 MakeHuman pack)
    const char* actorIdentity;  // VIVID_ID_<actorIdentity> morph target name
    float heightMeters;
    float shoulderWidth;
    float bodyBuild;
    float hairLengthMeters;
    float hairMelanin;
    float hairGray;
    std::array<float, 3> clothTint;
    std::array<float, 3> hairColor;
    vivid::HumanFigureOutfit outfit;
};

inline const std::array<VividArchetypeSpec, 6>& vividEnemyArchetypes() {
    static const std::array<VividArchetypeSpec, 6> kSpecs = {{
        {"Luca (Operative)", "neutral", "Male/luca-short.gltf", "luca", 1.79f, 0.56f, 0.54f, 0.18f, 0.52f, 0.0f,
         {0.78f, 0.86f, 0.72f}, {0.14f, 0.09f, 0.06f},
         {{0.20f, 0.24f, 0.17f}, {0.09f, 0.10f, 0.09f}, {0.04f, 0.035f, 0.03f}, 0.80f, 0.86f, 0.45f}},
        {"Omar (Mercenary)", "warm", "Male/omar-short.gltf", "omar", 1.82f, 0.62f, 0.62f, 0.19f, 0.86f, 0.08f,
         {0.68f, 0.78f, 0.92f}, {0.22f, 0.13f, 0.06f},
         {{0.15f, 0.21f, 0.30f}, {0.08f, 0.09f, 0.11f}, {0.04f, 0.04f, 0.04f}, 0.78f, 0.85f, 0.42f}},
        {"Kofi (Bruiser)", "warm", "Male/kofi-curls.gltf", "kofi", 1.85f, 0.82f, 0.84f, 0.17f, 0.96f, 0.0f,
         {0.92f, 0.66f, 0.62f}, {0.10f, 0.07f, 0.05f},
         {{0.34f, 0.15f, 0.13f}, {0.11f, 0.10f, 0.10f}, {0.04f, 0.035f, 0.03f}, 0.80f, 0.86f, 0.45f}},
        {"Mateo (Veteran)", "cool", "Male/mateo-short.gltf", "mateo", 1.80f, 0.66f, 0.60f, 0.18f, 0.60f, 0.70f,
         {0.72f, 0.75f, 0.78f}, {0.50f, 0.51f, 0.54f},
         {{0.14f, 0.18f, 0.16f}, {0.08f, 0.09f, 0.08f}, {0.04f, 0.038f, 0.035f}, 0.80f, 0.86f, 0.45f}},
        {"Iris (Specialist)", "cool", "Female/iris-waves.gltf", "iris", 1.72f, 0.50f, 0.48f, 0.20f, 0.40f, 0.0f,
         {0.82f, 0.84f, 0.90f}, {0.42f, 0.34f, 0.22f},
         {{0.26f, 0.27f, 0.29f}, {0.10f, 0.10f, 0.11f}, {0.05f, 0.045f, 0.04f}, 0.82f, 0.86f, 0.44f}},
        {"Ama (Recon)", "neutral", "Female/ama-curls.gltf", "ama", 1.74f, 0.44f, 0.38f, 0.24f, 0.95f, 0.0f,
         {0.86f, 0.80f, 0.66f}, {0.09f, 0.08f, 0.07f},
         {{0.25f, 0.22f, 0.15f}, {0.10f, 0.09f, 0.08f}, {0.045f, 0.04f, 0.035f}, 0.82f, 0.86f, 0.45f}}
    }};
    return kSpecs;
}

inline int64_t mapBoneNameToAnatomyZoneId(const std::string& rawName) {
    std::string s;
    s.reserve(rawName.size());
    for (unsigned char c : rawName) {
        s.push_back(static_cast<char>(std::tolower(c)));
    }
    if (s == "pelvis" || s == "hips" || s == "root") return 1;
    if (s == "spine_01" || s == "spine_02" || s == "spine" || s == "spine1") return 2;
    if (s == "spine_03" || s == "spine_04" || s == "spine_05" || s == "spine2" ||
        s == "chest" || s == "clavicle_l" || s == "clavicle_r" ||
        s == "leftshoulder" || s == "rightshoulder") return 3;
    if (s == "head" || s == "neck_01" || s == "neck_02" || s == "neck" || s == "jaw" ||
        s.rfind("vivideye", 0) == 0 || s.rfind("vividlock", 0) == 0 || s.rfind("facial_", 0) == 0) return 4;
    if (s == "upperarm_l" || s == "leftarm") return 5;
    if (s == "lowerarm_l" || s == "leftforearm") return 6;
    if (s == "hand_l" || s == "lefthand" || s.find("hand_l") != std::string::npos) return 7;
    if (s == "upperarm_r" || s == "rightarm") return 8;
    if (s == "lowerarm_r" || s == "rightforearm") return 9;
    if (s == "hand_r" || s == "righthand" || s.find("hand_r") != std::string::npos) return 10;
    if (s == "thigh_l" || s == "leftupleg") return 11;
    if (s == "calf_l" || s == "foot_l" || s == "leftleg" || s == "leftfoot" || s == "lefttoebase") return 12;
    if (s == "thigh_r" || s == "rightupleg") return 13;
    if (s == "calf_r" || s == "foot_r" || s == "rightleg" || s == "rightfoot" || s == "righttoebase") return 14;
    return 0;
}

// Splits skinned body meshes into:
//   1) 14 per-anatomy-zone skinned sub-meshes (`outZoneNodes`) for clean whole-limb dismemberment, AND
//   2) 3 spatial textured sub-chunks per zone (`outSubChunkNodes`) sharing the exact same vertices,
//      textures, clothing & skin so shredding a limb or gibbing a torso spawns authentic pieces of THAT actor!
inline void sliceSkinnedModelByAnatomyZone(render::Model& model,
                                           std::map<int64_t, std::vector<int>>& outZoneNodes,
                                           std::map<int64_t, std::array<std::vector<int>, 3>>& outSubChunkNodes,
                                           std::map<int64_t, std::array<render::float3, 3>>& outSubChunkBindCenter,
                                           std::vector<uint8_t>& outSubChunkFlags,
                                           int& outPortraitNode) {
    outZoneNodes.clear();
    outSubChunkNodes.clear();
    outSubChunkBindCenter.clear();
    outPortraitNode = -1;

    std::array<std::array<render::float3, 3>, 15> subCenterSum{};
    std::array<std::array<uint32_t, 3>, 15> subCenterCount{};

    const std::size_t origNodeCount = model.nodes.size();
    struct SliceJob {
        int nodeIdx;
        int meshIdx;
        int skinIdx;
        int parentIdx;
        render::float3 t;
        render::quat r;
        render::float3 s;
    };
    std::vector<SliceJob> jobs;

    for (std::size_t ni = 0; ni < origNodeCount; ++ni) {
        auto& nd = model.nodes[ni];
        if (nd.mesh < 0 || static_cast<std::size_t>(nd.mesh) >= model.meshes.size()) {
            continue;
        }
        const auto& mesh = model.meshes[static_cast<std::size_t>(nd.mesh)];
        const bool isPortraitHead =
            (mesh.name == "VividHead" || nd.name == "Portrait" || !mesh.morphTargetNames.empty());
        if (isPortraitHead) {
            nd.runtimeMutable = true;
            outZoneNodes[4].push_back(static_cast<int>(ni));
            outPortraitNode = static_cast<int>(ni);
            continue;
        }
        if (nd.skin < 0 || static_cast<std::size_t>(nd.skin) >= model.skins.size()) {
            int64_t z = 0;
            int cur = static_cast<int>(ni);
            while (z == 0 && cur >= 0 && static_cast<std::size_t>(cur) < model.nodes.size()) {
                z = mapBoneNameToAnatomyZoneId(model.nodes[static_cast<std::size_t>(cur)].name);
                cur = model.nodes[static_cast<std::size_t>(cur)].parent;
            }
            if (z == 0) z = 3;
            nd.runtimeMutable = true;
            outZoneNodes[z].push_back(static_cast<int>(ni));
            continue;
        }
        jobs.push_back({static_cast<int>(ni), nd.mesh, nd.skin, nd.parent, nd.t, nd.r, nd.s});
    }

    std::vector<int> createdSubChunkNodes;

    for (const auto& job : jobs) {
        const auto& skin = model.skins[static_cast<std::size_t>(job.skinIdx)];
        std::vector<int64_t> skinJointZone(skin.joints.size(), 1);
        for (std::size_t j = 0; j < skin.joints.size(); ++j) {
            int64_t z = 0;
            int cur = skin.joints[j];
            while (z == 0 && cur >= 0 && static_cast<std::size_t>(cur) < model.nodes.size()) {
                z = mapBoneNameToAnatomyZoneId(model.nodes[static_cast<std::size_t>(cur)].name);
                cur = model.nodes[static_cast<std::size_t>(cur)].parent;
            }
            skinJointZone[j] = (z > 0) ? z : 1;
        }

        const std::vector<render::Primitive> origPrims =
            model.meshes[static_cast<std::size_t>(job.meshIdx)].primitives;
        std::array<std::vector<render::Primitive>, 15> zonePrims;
        std::array<std::array<std::vector<render::Primitive>, 3>, 15> subChunkPrims;

        // Pass 1: bucket triangles by dominant anatomy zone and track per-zone bounding box.
        struct PrimZoneBuckets {
            render::Primitive basePrim;
            std::array<std::vector<uint32_t>, 15> tris;
        };
        std::vector<PrimZoneBuckets> primBuckets;
        primBuckets.reserve(origPrims.size());

        std::array<render::float3, 15> zoneMin;
        std::array<render::float3, 15> zoneMax;
        for (int z = 0; z < 15; ++z) {
            zoneMin[static_cast<std::size_t>(z)] = {
                std::numeric_limits<float>::max(),
                std::numeric_limits<float>::max(),
                std::numeric_limits<float>::max()
            };
            zoneMax[static_cast<std::size_t>(z)] = {
                std::numeric_limits<float>::lowest(),
                std::numeric_limits<float>::lowest(),
                std::numeric_limits<float>::lowest()
            };
        }

        for (const auto& prim : origPrims) {
            if (prim.indexCount < 3 || prim.firstIndex + prim.indexCount > model.indices.size()) {
                continue;
            }
            PrimZoneBuckets pb;
            pb.basePrim = prim;
            for (uint32_t t = 0; t + 2 < prim.indexCount; t += 3) {
                const uint32_t i0 = model.indices[prim.firstIndex + t + 0];
                const uint32_t i1 = model.indices[prim.firstIndex + t + 1];
                const uint32_t i2 = model.indices[prim.firstIndex + t + 2];
                if (i0 >= model.vertices.size() || i1 >= model.vertices.size() || i2 >= model.vertices.size()) {
                    continue;
                }
                std::array<float, 15> zw{};
                const uint32_t tri[3] = {i0, i1, i2};
                for (uint32_t vi : tri) {
                    const auto& v = model.vertices[vi];
                    for (int k = 0; k < 4; ++k) {
                        const uint8_t w = v.weights[k];
                        if (w == 0) continue;
                        const uint16_t rawJ = v.joints[k];
                        const uint16_t sj = prim.jointPalette.empty()
                            ? rawJ
                            : (rawJ < prim.jointPalette.size() ? prim.jointPalette[rawJ] : 0u);
                        const int64_t zid = (sj < skinJointZone.size()) ? skinJointZone[sj] : 1;
                        if (zid >= 1 && zid <= 14) {
                            zw[static_cast<std::size_t>(zid)] += static_cast<float>(w);
                        }
                    }
                }
                int bestZone = 1;
                float bestW = -1.0f;
                for (int z = 1; z <= 14; ++z) {
                    if (zw[static_cast<std::size_t>(z)] >= bestW && zw[static_cast<std::size_t>(z)] > 0.0f) {
                        bestW = zw[static_cast<std::size_t>(z)];
                        bestZone = z;
                    }
                }
                auto& b = pb.tris[static_cast<std::size_t>(bestZone)];
                b.push_back(i0);
                b.push_back(i1);
                b.push_back(i2);

                const render::float3 c =
                    (model.vertices[i0].pos + model.vertices[i1].pos + model.vertices[i2].pos) * (1.0f / 3.0f);
                auto& zmn = zoneMin[static_cast<std::size_t>(bestZone)];
                auto& zmx = zoneMax[static_cast<std::size_t>(bestZone)];
                zmn.x = std::min(zmn.x, c.x); zmn.y = std::min(zmn.y, c.y); zmn.z = std::min(zmn.z, c.z);
                zmx.x = std::max(zmx.x, c.x); zmx.y = std::max(zmx.y, c.y); zmx.z = std::max(zmx.z, c.z);
            }
            primBuckets.push_back(std::move(pb));
        }

        // Pass 2: emit both whole-zone index ranges AND 3 spatial sub-chunk index ranges per zone!
        for (const auto& pb : primBuckets) {
            for (int z = 1; z <= 14; ++z) {
                const auto& b = pb.tris[static_cast<std::size_t>(z)];
                if (b.empty()) {
                    continue;
                }
                render::Primitive slice = pb.basePrim;
                slice.firstIndex = static_cast<uint32_t>(model.indices.size());
                slice.indexCount = static_cast<uint32_t>(b.size());
                slice.shadowBatched = false;
                model.indices.insert(model.indices.end(), b.begin(), b.end());
                zonePrims[static_cast<std::size_t>(z)].push_back(std::move(slice));

                // Split triangles along the zone's longest bounding-box axis into 3 organic fragments.
                const render::float3 mn = zoneMin[static_cast<std::size_t>(z)];
                const render::float3 mx = zoneMax[static_cast<std::size_t>(z)];
                const float ex = mx.x - mn.x;
                const float ey = mx.y - mn.y;
                const float ez = mx.z - mn.z;
                int splitAxis = (ey >= ex && ey >= ez) ? 1 : (ex >= ez ? 0 : 2);
                const float lo = splitAxis == 0 ? mn.x : (splitAxis == 1 ? mn.y : mn.z);
                const float span = std::max(1e-4f, splitAxis == 0 ? ex : (splitAxis == 1 ? ey : ez));

                std::array<std::vector<uint32_t>, 3> subTris;
                for (std::size_t ti = 0; ti + 2 < b.size(); ti += 3) {
                    const uint32_t i0 = b[ti + 0];
                    const uint32_t i1 = b[ti + 1];
                    const uint32_t i2 = b[ti + 2];
                    const render::float3 c =
                        (model.vertices[i0].pos + model.vertices[i1].pos + model.vertices[i2].pos) * (1.0f / 3.0f);
                    const float coord = splitAxis == 0 ? c.x : (splitAxis == 1 ? c.y : c.z);
                    const int slot = std::clamp(static_cast<int>(((coord - lo) / span) * 3.0f), 0, 2);
                    auto& sb = subTris[static_cast<std::size_t>(slot)];
                    sb.push_back(i0);
                    sb.push_back(i1);
                    sb.push_back(i2);
                    subCenterSum[static_cast<std::size_t>(z)][static_cast<std::size_t>(slot)] += c;
                    ++subCenterCount[static_cast<std::size_t>(z)][static_cast<std::size_t>(slot)];
                }
                for (int sc = 0; sc < 3; ++sc) {
                    const auto& sb = subTris[static_cast<std::size_t>(sc)];
                    if (sb.empty()) {
                        continue;
                    }
                    render::Primitive sPrim = pb.basePrim;
                    sPrim.firstIndex = static_cast<uint32_t>(model.indices.size());
                    sPrim.indexCount = static_cast<uint32_t>(sb.size());
                    sPrim.shadowBatched = false;
                    model.indices.insert(model.indices.end(), sb.begin(), sb.end());
                    subChunkPrims[static_cast<std::size_t>(z)][static_cast<std::size_t>(sc)].push_back(std::move(sPrim));
                }
            }
        }

        // Disable original unsplit mesh node and attach 14 per-zone + 3x sub-chunk skinned slice nodes.
        model.nodes[static_cast<std::size_t>(job.nodeIdx)].mesh = -1;
        for (int z = 1; z <= 14; ++z) {
            if (!zonePrims[static_cast<std::size_t>(z)].empty()) {
                render::MeshDef zMesh;
                zMesh.name = "anatomy_zone_" + std::to_string(z);
                zMesh.primitives = std::move(zonePrims[static_cast<std::size_t>(z)]);
                zMesh.deformable = true;
                const int newMeshIdx = static_cast<int>(model.meshes.size());
                model.meshes.push_back(std::move(zMesh));

                render::Node zNode;
                zNode.name = "anatomy_zone_" + std::to_string(z);
                zNode.parent = job.parentIdx;
                zNode.t = job.t;
                zNode.r = job.r;
                zNode.s = job.s;
                zNode.mesh = newMeshIdx;
                zNode.skin = job.skinIdx;
                zNode.runtimeMutable = true;
                const int newNodeIdx = static_cast<int>(model.nodes.size());
                model.nodes.push_back(std::move(zNode));
                if (job.parentIdx >= 0 && static_cast<std::size_t>(job.parentIdx) < model.nodes.size()) {
                    model.nodes[static_cast<std::size_t>(job.parentIdx)].children.push_back(newNodeIdx);
                }
                outZoneNodes[z].push_back(newNodeIdx);
            }

            for (int sc = 0; sc < 3; ++sc) {
                auto& scPrims = subChunkPrims[static_cast<std::size_t>(z)][static_cast<std::size_t>(sc)];
                if (scPrims.empty()) {
                    continue;
                }
                render::MeshDef sMesh;
                sMesh.name = "anatomy_sub_" + std::to_string(z) + "_" + std::to_string(sc);
                sMesh.primitives = std::move(scPrims);
                sMesh.deformable = true;
                const int newMeshIdx = static_cast<int>(model.meshes.size());
                model.meshes.push_back(std::move(sMesh));

                render::Node sNode;
                sNode.name = "anatomy_sub_" + std::to_string(z) + "_" + std::to_string(sc);
                sNode.parent = job.parentIdx;
                sNode.t = job.t;
                sNode.r = job.r;
                sNode.s = job.s;
                sNode.mesh = newMeshIdx;
                sNode.skin = job.skinIdx;
                sNode.runtimeMutable = true;
                const int newNodeIdx = static_cast<int>(model.nodes.size());
                model.nodes.push_back(std::move(sNode));
                if (job.parentIdx >= 0 && static_cast<std::size_t>(job.parentIdx) < model.nodes.size()) {
                    model.nodes[static_cast<std::size_t>(job.parentIdx)].children.push_back(newNodeIdx);
                }
                outSubChunkNodes[z][static_cast<std::size_t>(sc)].push_back(newNodeIdx);
                createdSubChunkNodes.push_back(newNodeIdx);
            }
        }
    }

    for (int z = 1; z <= 14; ++z) {
        for (int sc = 0; sc < 3; ++sc) {
            const uint32_t cnt = subCenterCount[static_cast<std::size_t>(z)][static_cast<std::size_t>(sc)];
            if (cnt > 0) {
                outSubChunkBindCenter[z][static_cast<std::size_t>(sc)] =
                    subCenterSum[static_cast<std::size_t>(z)][static_cast<std::size_t>(sc)] * (1.0f / float(cnt));
            }
        }
    }

    model.finalize();
    outSubChunkFlags.assign(model.nodes.size(), 0u);
    for (int ni : createdSubChunkNodes) {
        if (ni >= 0 && static_cast<std::size_t>(ni) < outSubChunkFlags.size()) {
            outSubChunkFlags[static_cast<std::size_t>(ni)] = 1u;
        }
    }
}

inline void retargetBundleMocap(VividModelBundle& bundle,
                                const VividMocapLibrary* mocapLib,
                                int archetypeIndex) {
    if (!mocapLib || !bundle.asset.head) {
        return;
    }
    const auto& model = *bundle.asset.head;
    const render::BvhMotion* walkSrc = nullptr;
    if ((archetypeIndex & 1) != 0 && mocapLib->hasWalkAlt) {
        walkSrc = &mocapLib->walkAltMotion;
    } else if (mocapLib->hasWalk) {
        walkSrc = &mocapLib->walkMotion;
    } else if (mocapLib->hasWalkAlt) {
        walkSrc = &mocapLib->walkAltMotion;
    }
    if (walkSrc) {
        try {
            render::BvhWalkCycleOptions opts;
            opts.name = "mocap_walk";
            bundle.mocapWalk = vivid::humanMocapWalk(model, *walkSrc, opts);
            bundle.hasMocapWalk = (bundle.mocapWalk.clip.duration > 0.1f);
        } catch (const std::exception& ex) {
            std::cerr << "[anatomy-fps-spas] Mocap walk retarget note: " << ex.what() << "\n";
            bundle.hasMocapWalk = false;
        }
    }
    if (mocapLib->hasAdvance) {
        try {
            render::BvhWalkCycleOptions opts;
            opts.name = "mocap_advance";
            opts.minCycleSeconds = 0.55f;
            opts.maxCycleSeconds = 1.6f;
            bundle.mocapAdvance = vivid::humanMocapWalk(model, mocapLib->advanceMotion, opts);
            bundle.hasMocapAdvance = (bundle.mocapAdvance.clip.duration > 0.1f);
        } catch (const std::exception&) {
            bundle.hasMocapAdvance = false;
        }
    }
}

inline std::shared_ptr<VividModelBundle> loadRealVividActorBundle(
    gfx::Device& device,
    const std::string& gltfPath,
    const VividArchetypeSpec& spec,
    bool isVividActorsLibrary,
    const VividMocapLibrary* mocapLib,
    int archetypeIndex) {
    using namespace render;
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::is_regular_file(gltfPath, ec)) {
        return nullptr;
    }

    auto readFile = [](const std::string& path, std::string& out) -> bool {
        std::ifstream f(path, std::ios::binary);
        if (!f) return false;
        f.seekg(0, std::ios::end);
        const auto sz = f.tellg();
        if (sz < 0) return false;
        out.resize(static_cast<std::size_t>(sz));
        f.seekg(0, std::ios::beg);
        if (sz > 0) f.read(out.data(), sz);
        return static_cast<bool>(f);
    };

    try {
        std::vector<std::string> warnings;
        auto model = loadModel(gltfPath, readFile, &warnings);
        if (!model || model->nodes.empty() || model->vertices.empty()) {
            return nullptr;
        }

        if (isVividActorsLibrary) {
            vivid::addHumanHairFringes(*model, [](const Material& m) {
                return m.alpha == AlphaMode::Mask &&
                       (m.name == "Hair" || m.name == "Brows" || m.name == "Lashes");
            });

            if (spec.actorIdentity && spec.actorIdentity[0] != '\0') {
                vivid::HumanFaceShape shape;
                shape.meshes = {"VividHead"};
                shape.identities[spec.actorIdentity] = 1.0f;
                try {
                    vivid::applyHumanFaceShape(*model, shape);
                } catch (const std::exception& ex) {
                    std::cerr << "[anatomy-fps-spas] applyHumanFaceShape note: " << ex.what() << "\n";
                }
            }

            vivid::HumanAppearance look;
            auto assignRoleIfPresent = [&](const char* matName, const char* role) {
                if (model->findMaterial(matName) >= 0) {
                    look.materials[matName] = role;
                }
            };
            assignRoleIfPresent("Skin", "skin");
            assignRoleIfPresent("Eyes", "eyes");
            assignRoleIfPresent("Brows", "brows");
            assignRoleIfPresent("Lashes", "lashes");
            assignRoleIfPresent("Teeth", "teeth");
            assignRoleIfPresent("Tongue", "oral");
            assignRoleIfPresent("Hair", "hair");
            assignRoleIfPresent("Outfit", "cloth");
            assignRoleIfPresent("Shoes", "cloth");
            look.values["skin.roughness"] = 0.56f;
            look.values["skin.scatter"] = 0.85f;
            look.values["skin.normal"] = 1.05f;
            look.values["eyes.roughness"] = 0.36f;
            look.values["eyes.tearFilm"] = 0.47f;
            look.values["eyes.irisSize"] = 0.103f;
            look.values["eyes.pupilSize"] = 0.038f;
            look.values["eyes.scleraLightness"] = 0.53f;
            look.values["eyes.scleraDetail"] = 0.31f;
            look.values["eyes.redness"] = 0.18f;
            look.values["eyes.lidShadow"] = 0.69f;
            look.values["eyes.bakedIris"] = 1.0f;
            look.values["hair.melanin"] = spec.hairMelanin;
            look.values["hair.gray"] = spec.hairGray;
            look.values["hair.diffuseDetail"] = 0.90f;
            look.values["brows.melanin"] = std::min(1.0f, spec.hairMelanin + 0.1f);
            look.values["brows.gray"] = spec.hairGray;
            look.values["cloth.tintR"] = spec.clothTint[0];
            look.values["cloth.tintG"] = spec.clothTint[1];
            look.values["cloth.tintB"] = spec.clothTint[2];
            look.values["cloth.roughness"] = 0.86f;
            try {
                vivid::applyHumanAppearance(*model, look);
                vivid::syncHumanHairFringes(model->materials, vivid::HairCardLayout::FittedQuarterAtlas);
            } catch (const std::exception& ex) {
                std::cerr << "[anatomy-fps-spas] applyHumanAppearance note: " << ex.what() << "\n";
            }
        }

        auto bundle = std::make_shared<VividModelBundle>();
        bundle->isSkinnedActor = true;
        bundle->sourceLabel = isVividActorsLibrary ? "VividActors (CC0)" : "Custom VIVID GLB/glTF";

        sliceSkinnedModelByAnatomyZone(
            *model,
            bundle->zoneRenderNodes,
            bundle->zoneSubChunkNodes,
            bundle->zoneSubChunkBindCenter,
            bundle->subChunkNodeFlags,
            bundle->portraitNodeIndex);

        const auto routes = vivid::namedMorphRoutes(*model);
        if (!routes.empty()) {
            try {
                bundle->morphBinding = vivid::MorphBinding::compile(*model, routes);
            } catch (const std::exception&) {}
        }

        const float modelH = std::max(0.1f, model->boundsMax.y - model->boundsMin.y);
        bundle->modelScale = spec.heightMeters / modelH;
        bundle->modelFloorOffsetY = -model->boundsMin.y * bundle->modelScale;
        bundle->headNodeIndex = model->findNode("head");

        if (!uploadModel(device, *model)) {
            return nullptr;
        }

        bundle->asset.head = std::move(model);
        bundle->materials = bundle->asset.head->materials;

        bundle->fleshMaterialIndex = static_cast<int>(bundle->materials.size());
        Material fleshMat;
        fleshMat.name = "anatomy.flesh_exposed";
        fleshMat.baseColor = {0.26f, 0.012f, 0.014f, 1.0f};
        fleshMat.roughness = 0.22f;
        fleshMat.metallic = 0.0f;
        bundle->materials.push_back(fleshMat);

        bundle->boneMaterialIndex = static_cast<int>(bundle->materials.size());
        Material boneMat;
        boneMat.name = "anatomy.bone_exposed";
        boneMat.baseColor = {0.36f, 0.022f, 0.020f, 1.0f};
        boneMat.roughness = 0.28f;
        boneMat.metallic = 0.0f;
        bundle->materials.push_back(boneMat);

        retargetBundleMocap(*bundle, mocapLib, archetypeIndex);
        return bundle;
    } catch (const std::exception& ex) {
        std::cerr << "[anatomy-fps-spas] VividActors load fallback (" << ex.what() << ")\n";
        return nullptr;
    }
}

class VividEnemyActor final {
public:
    bool init(gfx::Device& device,
              const lib::mechanics::AnatomyProfileDef& profile,
              int archetypeIndex,
              render::float3 startPos,
              float startYawRad,
              uint64_t seed,
              std::vector<std::shared_ptr<VividModelBundle>>& bundleRegistry,
              std::map<std::string, std::shared_ptr<VividModelBundle>>& bundleCache,
              const std::string& vividActorsDir = {},
              const std::string& customActorFile = {},
              const VividMocapLibrary* mocapLib = nullptr) {
        using namespace render;
        const auto& specs = vividEnemyArchetypes();
        archetypeIndex_ = std::clamp(archetypeIndex, 0, static_cast<int>(specs.size()) - 1);
        const auto& spec = specs[static_cast<std::size_t>(archetypeIndex_)];

        const uint32_t smallSeed = static_cast<uint32_t>(101u + (seed % 2048u) * 7u);
        deathHeadRollSign_ = ((seed & 1u) == 0u) ? 1.0f : -1.0f;
        std::shared_ptr<VividModelBundle> bundle;

        // 1) Try loading real skinned VividActors (CC0 MakeHuman pack) or custom --vivid-actor glTF/GLB.
        std::string actorPath;
        bool isVividActorsLib = false;
        if (!customActorFile.empty()) {
            actorPath = customActorFile;
        } else if (!vividActorsDir.empty() && spec.actorRelPath && spec.actorRelPath[0] != '\0') {
            actorPath = (std::filesystem::path(vividActorsDir) / spec.actorRelPath).string();
            isVividActorsLib = true;
        }
        if (!actorPath.empty()) {
            const std::string cacheKey = actorPath + "#" + std::to_string(archetypeIndex_);
            if (auto it = bundleCache.find(cacheKey); it != bundleCache.end()) {
                bundle = it->second;
            } else {
                bundle = loadRealVividActorBundle(device, actorPath, spec, isVividActorsLib, mocapLib, archetypeIndex_);
                if (bundle) {
                    bundleCache[cacheKey] = bundle;
                    bundleRegistry.push_back(bundle);
                }
            }
        }

        // 2) Fallback: native procedural VIVID figure when no external VividActors pack is installed.
        if (!bundle) {
            const std::string procKey = "procedural#" + std::to_string(archetypeIndex_);
            if (auto it = bundleCache.find(procKey); it != bundleCache.end()) {
                bundle = it->second;
            } else {
                vivid::HumanDNA dna = vivid::HumanDNA::preset(spec.dnaPreset);
                dna.id = "enemy_" + std::to_string(archetypeIndex_);
                dna.displayName = spec.label;
                dna.seed = static_cast<uint32_t>(101u + archetypeIndex_ * 53u);
                dna.anatomy.heightMeters = spec.heightMeters;
                dna.anatomy.shoulderWidth = spec.shoulderWidth;
                dna.anatomy.bodyBuild = spec.bodyBuild;
                dna.anatomy.eyeScale = 0.84f;
                dna.anatomy.cheekFullness = 0.34f;
                dna.anatomy.browHeight = 0.38f;
                dna.eyes.irisRadius = 0.68f;
                dna.eyes.pupil = 0.45f;
                dna.groom.lengthMeters = spec.hairLengthMeters;
                dna.groom.color = spec.hairColor;
                dna.groom.density = 0.84f;
                dna.groom.guideCount = 768;
                dna.groom.segments = 8;

                bundle = std::make_shared<VividModelBundle>();
                bundle->sourceLabel = "VIVID Procedural";
                bundle->asset = vivid::generateHumanFigure(
                    dna, vivid::GroomQuality::High, vivid::HumanMaterialQuality::High, spec.outfit);
                if (!bundle->asset.head) {
                    return false;
                }

                const float modelH = std::max(0.1f, bundle->asset.head->boundsMax.y - bundle->asset.head->boundsMin.y);
                bundle->modelScale = dna.anatomy.heightMeters / modelH;
                bundle->modelFloorOffsetY = -bundle->asset.head->boundsMin.y * bundle->modelScale;
                bundle->headNodeIndex = bundle->asset.rig.head >= 0
                    ? bundle->asset.rig.head
                    : bundle->asset.head->findNode("head");

                vivid::GroomShape groomShape;
                groomShape.unitsPerMeter = 1.0f / bundle->modelScale;
                groomShape.drape = true;
                groomShape.cardHalfWidthMeters = 0.0105f;
                bundle->asset.groom.generate(dna, vivid::GroomQuality::High, groomShape);
                bundle->asset.hair = bundle->asset.groom.makeCardModel(dna, vivid::HumanMaterialQuality::High);

                if (!uploadModel(device, *bundle->asset.head)) {
                    bundle->releaseGpu(device);
                    return false;
                }
                if (bundle->asset.hair && !uploadModel(device, *bundle->asset.hair)) {
                    render::releaseModel(device, *bundle->asset.hair);
                    bundle->asset.hair.reset();
                }

                bundle->materials = bundle->asset.head->materials;
                bundle->fleshMaterialIndex = static_cast<int>(bundle->materials.size());
                Material fleshMat;
                fleshMat.name = "anatomy.flesh_exposed";
                fleshMat.baseColor = {0.26f, 0.012f, 0.014f, 1.0f};
                fleshMat.roughness = 0.22f;
                fleshMat.metallic = 0.0f;
                bundle->materials.push_back(fleshMat);

                bundle->boneMaterialIndex = static_cast<int>(bundle->materials.size());
                Material boneMat;
                boneMat.name = "anatomy.bone_exposed";
                boneMat.baseColor = {0.36f, 0.022f, 0.020f, 1.0f};
                boneMat.roughness = 0.28f;
                boneMat.metallic = 0.0f;
                bundle->materials.push_back(boneMat);

                retargetBundleMocap(*bundle, mocapLib, archetypeIndex_);
                bundleCache[procKey] = bundle;
                bundleRegistry.push_back(bundle);
            }
        }

        bundle_ = std::move(bundle);

        WalkCycleSettings walkCfg;
        walkCfg.duration = 1.12f;
        try {
            walkClip_ = vivid::humanWalkPreviewClip(*bundle_->asset.head, walkCfg);
        } catch (const std::exception&) {
            walkClip_ = {};
        }
        try {
            idleClip_ = vivid::humanPreviewClip(*bundle_->asset.head, 0, true);
        } catch (const std::exception&) {
            idleClip_ = {};
        }
        bindPose(*bundle_->asset.head, pose_);

        // Cache all 20 humanoid rig joints for full-body articulated combat/trauma poses.
        auto findBone = [&](const char* name) -> int {
            return bundle_->asset.head->findNode(name);
        };
        nodeRoot_ = findBone("root");
        nodePelvis_ = findBone("pelvis");
        nodeSpine01_ = findBone("spine_01");
        nodeSpine02_ = findBone("spine_02");
        nodeSpine03_ = findBone("spine_03");
        nodeNeck_ = findBone("neck_01");
        nodeHead_ = findBone("head");
        nodeClavicleL_ = findBone("clavicle_l");
        nodeUpperArmL_ = findBone("upperarm_l");
        nodeLowerArmL_ = findBone("lowerarm_l");
        nodeClavicleR_ = findBone("clavicle_r");
        nodeUpperArmR_ = findBone("upperarm_r");
        nodeLowerArmR_ = findBone("lowerarm_r");
        nodeThighL_ = findBone("thigh_l");
        nodeCalfL_ = findBone("calf_l");
        nodeFootL_ = findBone("foot_l");
        nodeThighR_ = findBone("thigh_r");
        nodeCalfR_ = findBone("calf_r");
        nodeFootR_ = findBone("foot_r");

        nodeMaterials_.assign(bundle_->asset.head->nodes.size(), -1);
        liveNodeMask_.assign(bundle_->asset.head->nodes.size(), 1u);
        buildNodeZoneMapping(profile);

        idleFaceCfg_.seed = smallSeed;
        idleFaceCfg_.saccades = true;
        idleFaceCfg_.expressions = true;
        idleFaceCfg_.microMotion = 0.85f;
        idleFaceCfg_.lidRest = 0.14f;
        idleFaceCfg_.subtle = true;

        homePos_ = startPos;
        worldPos_ = startPos;
        yawRad_ = startYawRad;
        resetAnatomy(profile, seed);
        evaluateLivePose(0.0f);
        return true;
    }

    void resetAnatomy(const lib::mechanics::AnatomyProfileDef& profile, uint64_t seed) {
        auto st = lib::mechanics::makeAnatomyBodyState(profile, seed);
        if (st) {
            anatomy_ = *st;
        }
        buildNodeZoneMapping(profile);
        stumps_.clear();
        crawling_ = false;
        dead_ = false;
        disarmed_ = false;
        fallState_ = EnemyFallState::Standing;
        hopTimer_ = 0.0f;
        hopSideSign_ = 1.0f;
        fallProgress_ = 0.0f;
        staggerTimer_ = 0.0f;
        staggerSide_ = 0.0f;
        painTimer_ = 0.0f;
        bleedDripTimer_ = 0.0f;
        animTime_ = float(seed % 97) * 0.04f;
        walkTime_ = 0.0f;
        movingRatio_ = 0.0f;
        locoBlend_ = 0.0f;
        advancingMode_ = false;
        stanceLock_.reset();
        patrolPhase_ = float(seed % 31) * 0.2f;
        lastLocomotionMilli_ = 1000;
        lastGripLMilli_ = 1000;
        lastGripRMilli_ = 1000;
        hadChestArmor_ = hasIntactChestArmor(profile);
        std::fill(nodeMaterials_.begin(), nodeMaterials_.end(), -1);
        evaluateLivePose(0.0f);
    }

    bool hasIntactChestArmor(const lib::mechanics::AnatomyProfileDef& profile) const noexcept {
        const auto defIt = profile.zones.find(3);
        const auto stIt = anatomy_.zones.find(3);
        if (defIt == profile.zones.end() || stIt == anatomy_.zones.end() || !stIt->second.isAlive()) {
            return false;
        }
        for (std::size_t i = 0; i < defIt->second.layers.size() && i < stIt->second.layerIntegrity.size(); ++i) {
            if (defIt->second.layers[i].kind == lib::mechanics::AnatomyLayerKind::Armor &&
                stIt->second.layerIntegrity[i] > 0) {
                return true;
            }
        }
        return false;
    }

    // Smooth gravity-eased fall curve (starts slow, accelerates into a heavy thud flat onto back).
    float easedFallProgress() const noexcept {
        const float t = std::clamp(fallProgress_, 0.0f, 1.0f);
        // Cubic ease-in-out weighted toward gravity drop
        if (t < 0.78f) {
            const float u = t / 0.78f;
            return u * u * (2.2f - 1.2f * u);
        }
        // Subtle settled thud rebound at the bottom
        const float u = (t - 0.78f) / 0.22f;
        return 1.0f - 0.025f * std::sin(u * 3.14159265f);
    }

    // Exact rigid body frame used BOTH for rendering AND for transforming incoming rays/blasts.
    render::mat4 bodyFrameMatrix() const noexcept {
        using namespace render;
        float pitchAngle = 0.0f;
        float rollAngle = 0.0f;
        float offsetY = 0.0f;

        if (fallState_ == EnemyFallState::HoppingGrabStump) {
            // Dramatic 0.70s one-leg hop & stumble clutching the severed stump before collapsing flat.
            const float u = std::clamp(hopTimer_ / 0.70f, 0.0f, 1.0f);
            offsetY = std::abs(std::sin(u * 6.2831853f * 1.5f)) * 0.14f * (1.0f - u * 0.45f);
            pitchAngle = -0.14f * u + 0.12f * std::sin(u * 9.0f);
            rollAngle = hopSideSign_ * (0.26f * u + 0.10f * std::sin(u * 11.0f));
        } else if (fallState_ == EnemyFallState::FallenOnBack) {
            const float ef = easedFallProgress();
            pitchAngle = -ef * 1.53f;
            offsetY = ef * 0.14f;
        }
        if (staggerTimer_ > 0.0f && fallState_ == EnemyFallState::Standing) {
            const float k = std::clamp(staggerTimer_ / 0.36f, 0.0f, 1.0f);
            pitchAngle -= k * 0.18f;
        }

        return mat4::translate({worldPos_.x, worldPos_.y + offsetY, worldPos_.z}) *
               mat4::rotateY(yawRad_) *
               mat4::rotateX(pitchAngle) *
               mat4::rotateZ(rollAngle);
    }

    render::mat4 inverseBodyFrameMatrix() const noexcept {
        using namespace render;
        float pitchAngle = 0.0f;
        float rollAngle = 0.0f;
        float offsetY = 0.0f;

        if (fallState_ == EnemyFallState::HoppingGrabStump) {
            const float u = std::clamp(hopTimer_ / 0.70f, 0.0f, 1.0f);
            offsetY = std::abs(std::sin(u * 6.2831853f * 1.5f)) * 0.14f * (1.0f - u * 0.45f);
            pitchAngle = -0.14f * u + 0.12f * std::sin(u * 9.0f);
            rollAngle = hopSideSign_ * (0.26f * u + 0.10f * std::sin(u * 11.0f));
        } else if (fallState_ == EnemyFallState::FallenOnBack) {
            const float ef = easedFallProgress();
            pitchAngle = -ef * 1.53f;
            offsetY = ef * 0.14f;
        }
        if (staggerTimer_ > 0.0f && fallState_ == EnemyFallState::Standing) {
            const float k = std::clamp(staggerTimer_ / 0.36f, 0.0f, 1.0f);
            pitchAngle -= k * 0.18f;
        }

        return mat4::rotateZ(-rollAngle) *
               mat4::rotateX(-pitchAngle) *
               mat4::rotateY(-yawRad_) *
               mat4::translate({-worldPos_.x, -(worldPos_.y + offsetY), -worldPos_.z});
    }

    render::mat4 modelWorldMatrix() const noexcept {
        using namespace render;
        return bodyFrameMatrix() *
               mat4::translate({0.0f, bundle_->modelFloorOffsetY, 0.0f}) *
               mat4::scale({bundle_->modelScale, bundle_->modelScale, bundle_->modelScale});
    }

    render::float3 worldPointFromBodyLocal(render::float3 localPt) const noexcept {
        return bodyFrameMatrix().transformPoint(localPt);
    }

    render::float3 bodyLocalPointFromWorld(render::float3 worldPt) const noexcept {
        return inverseBodyFrameMatrix().transformPoint(worldPt);
    }

    struct OutcomeSummary {
        bool anyFracture = false;
        bool anyCleanSever = false;
        bool anyGib = false;
        bool hitArmorOnly = false;
        bool armorShattered = false;
        bool becameFatal = false;
        render::float3 mainImpactWorld{};
    };

    OutcomeSummary applyAnatomyOutcome(const lib::mechanics::AnatomyProfileDef& profile,
                                       const lib::mechanics::AnatomyStepResult& result,
                                       std::vector<SeveredLimbPiece>& pieces,
                                       std::vector<BloodParticle>& particles,
                                       std::vector<BloodPool>& bloodPools,
                                       Random& visualRng,
                                       std::size_t maxPiecesBudget = 280) {
        using namespace lib::mechanics;
        using namespace render;

        OutcomeSummary summary;
        summary.mainImpactWorld = worldPointFromBodyLocal({0.0f, 1.35f, 0.0f});

        evaluateLivePose(0.0f);
        const mat4 bodyWorld = bodyFrameMatrix();
        const mat4 modelWorld = modelWorldMatrix();

        // Detect FLESH chest armor shattering -> spawn flying dark Kevlar/ceramic armor plate shards!
        const bool armorStillIntact = hasIntactChestArmor(profile);
        if (hadChestArmor_ && !armorStillIntact) {
            hadChestArmor_ = false;
            summary.armorShattered = true;
            const float3 chestW = bodyWorld.transformPoint({0.0f, 1.36f, 0.14f});
            for (int k = 0; k < 5; ++k) {
                SeveredLimbPiece shard;
                shard.pieceKind = 2;
                shard.pos = chestW + float3{
                    (float(visualRng.below(201)) - 100.0f) * 0.0014f,
                    (float(visualRng.below(201)) - 100.0f) * 0.0014f,
                    0.05f
                };
                shard.vel = bodyWorld.transformDir({
                    (float(visualRng.below(2001)) - 1000.0f) * 0.0032f,
                    1.2f + float(visualRng.below(1500)) * 0.0014f,
                    2.2f + float(visualRng.below(1800)) * 0.0014f
                });
                shard.angVel = {
                    (float(visualRng.below(2001)) - 1000.0f) * 0.012f,
                    (float(visualRng.below(2001)) - 1000.0f) * 0.012f,
                    (float(visualRng.below(2001)) - 1000.0f) * 0.012f
                };
                shard.gibScale = {0.10f, 0.025f, 0.09f};
                shard.restRadius = 0.028f;
                shard.hitRadius = 0.10f;
                shard.gibVariant = k % 3;
                pieces.push_back(std::move(shard));
            }
        }

        if (result.capabilities.slotsMilli.contains(1)) {
            lastLocomotionMilli_ = result.capabilities.slotsMilli.at(1);
        }
        if (result.capabilities.slotsMilli.contains(2)) {
            lastGripLMilli_ = result.capabilities.slotsMilli.at(2);
        }
        if (result.capabilities.slotsMilli.contains(3)) {
            lastGripRMilli_ = result.capabilities.slotsMilli.at(3);
        }

        if (result.capabilities.crawling) {
            crawling_ = true;
        }
        if (!result.capabilities.disarmedSlots.empty()) {
            disarmed_ = true;
        }
        if (result.capabilities.staggered || result.capabilities.knockedDown || !result.surfaceCues.empty()) {
            staggerTimer_ = std::max(staggerTimer_, result.capabilities.staggered ? 0.36f : 0.24f);
            if (!result.surfaceCues.empty()) {
                const float lx = float(result.surfaceCues.front().localPoint.x.toDouble());
                staggerSide_ = std::clamp(lx * 3.2f, -1.0f, 1.0f);
            }
        }
        if (!result.surfaceCues.empty() || !result.fractures.empty() || !result.severedFragments.empty()) {
            painTimer_ = 0.95f;
        }

        const bool lostLeftLeg =
            (anatomy_.zones.contains(11) && !anatomy_.zones.at(11).isAlive()) ||
            (anatomy_.zones.contains(12) && !anatomy_.zones.at(12).isAlive());
        const bool lostRightLeg =
            (anatomy_.zones.contains(13) && !anatomy_.zones.at(13).isAlive()) ||
            (anatomy_.zones.contains(14) && !anatomy_.zones.at(14).isAlive());

        if (result.fatal || anatomy_.dead) {
            if (!dead_) {
                summary.becameFatal = true;
                fallState_ = EnemyFallState::FallenOnBack;
                stanceLock_.reset();
                const float3 torsoSpot = bodyWorld.transformPoint({0.0f, 1.0f, -0.5f});
                spawnBloodPool(bloodPools, {torsoSpot.x, 0.018f, torsoSpot.z}, 0.50f, visualRng);
            }
            dead_ = true;
        } else if (lostLeftLeg && lostRightLeg) {
            fallState_ = EnemyFallState::FallenOnBack;
            stanceLock_.reset();
            crawling_ = true;
        } else if ((lostLeftLeg || lostRightLeg) && fallState_ == EnemyFallState::Standing) {
            fallState_ = EnemyFallState::HoppingGrabStump;
            stanceLock_.reset();
            hopTimer_ = 0.0f;
            hopSideSign_ = lostLeftLeg ? 1.0f : -1.0f;
            crawling_ = true;
        }

        // Update exposed FLESH / Bone damage materials per node on the living actor.
        for (const auto& [zoneId, zs] : anatomy_.zones) {
            int matIdx = -1;
            const auto defIt = profile.zones.find(zoneId);
            const bool hasArmorFirst = defIt != profile.zones.end() &&
                                       !defIt->second.layers.empty() &&
                                       defIt->second.layers[0].kind == AnatomyLayerKind::Armor;
            const uint8_t fleshStartIdx = hasArmorFirst ? 2u : 1u;
            if (bundle_->isSkinnedActor) {
                if (zs.fractured && zoneId != 4) {
                    matIdx = bundle_->boneMaterialIndex;
                }
                const auto rIt = bundle_->zoneRenderNodes.find(zoneId);
                if (rIt != bundle_->zoneRenderNodes.end()) {
                    for (int nodeIdx : rIt->second) {
                        if (nodeIdx >= 0 && nodeIdx != bundle_->portraitNodeIndex &&
                            static_cast<std::size_t>(nodeIdx) < nodeMaterials_.size()) {
                            nodeMaterials_[static_cast<std::size_t>(nodeIdx)] = matIdx;
                        }
                    }
                }
            } else {
                const auto nodesIt = zoneToNodes_.find(zoneId);
                if (nodesIt == zoneToNodes_.end()) {
                    continue;
                }
                if (zs.fractured) {
                    matIdx = bundle_->boneMaterialIndex;
                } else if (zs.exposedLayerIndex >= fleshStartIdx) {
                    matIdx = bundle_->fleshMaterialIndex;
                }
                for (int nodeIdx : nodesIt->second) {
                    if (nodeIdx >= 0 && static_cast<std::size_t>(nodeIdx) < nodeMaterials_.size()) {
                        nodeMaterials_[static_cast<std::size_t>(nodeIdx)] = matIdx;
                    }
                }
            }
        }

        if (!result.fractures.empty()) {
            summary.anyFracture = true;
        }

        auto toWorldPt = [&](Vec3 localPt) -> float3 {
            return bodyWorld.transformPoint(
                {float(localPt.x.toDouble()), float(localPt.y.toDouble()), float(localPt.z.toDouble())});
        };
        auto toWorldVec = [&](Vec3 localVec) -> float3 {
            return bodyWorld.transformDir(
                {float(localVec.x.toDouble()), float(localVec.y.toDouble()), float(localVec.z.toDouble())});
        };

        for (const auto& stump : result.stumpCaps) {
            int anchorNode = -1;
            if (const auto zIt = zoneToAnchorNode_.find(stump.detachedZoneId); zIt != zoneToAnchorNode_.end()) {
                anchorNode = zIt->second;
            }
            float stumpRad = 0.064f;
            if (const auto nIt = zoneToName_.find(stump.detachedZoneId); nIt != zoneToName_.end()) {
                if (nIt->second == "head") stumpRad = 0.072f;
                else if (nIt->second.find("thigh") != std::string::npos) stumpRad = 0.088f;
                else if (nIt->second.find("hand") != std::string::npos) stumpRad = 0.044f;
            }
            stumps_.push_back({
                stump.parentZoneId,
                stump.detachedZoneId,
                anchorNode,
                {float(stump.localPoint.x.toDouble()),
                 float(stump.localPoint.y.toDouble()),
                 float(stump.localPoint.z.toDouble())},
                stumpRad
            });
        }

        auto pushPiece = [&](SeveredLimbPiece&& p) {
            pieces.push_back(std::move(p));
            if (pieces.size() > maxPiecesBudget) {
                pieces.erase(pieces.begin());
            }
        };

        for (const auto& frag : result.severedFragments) {
            const float3 hitWorld = toWorldPt(frag.localOrigin);
            summary.mainImpactWorld = hitWorld;

            float3 rawVel = toWorldVec(frag.linearImpulse);
            const float rawSpeed = length(rawVel);
            const float maxSpeed = frag.isGib ? 7.4f : 5.2f;
            const float minSpeed = frag.isGib ? 2.2f : 1.5f;
            if (rawSpeed > maxSpeed) {
                rawVel = rawVel * (maxSpeed / rawSpeed);
            } else if (rawSpeed > 1e-4f && rawSpeed < minSpeed) {
                rawVel = rawVel * (minSpeed / rawSpeed);
            }
            rawVel.y = std::clamp(rawVel.y + (frag.isGib ? 1.8f : 1.1f), 0.7f, 4.4f);

            if (!frag.isGib) {
                summary.anyCleanSever = true;
                SeveredLimbPiece piece;
                piece.pieceKind = 0;
                piece.bundle = bundle_;
                piece.includedZones = frag.includedZones;
                piece.zoneAnchorNodes = zoneToAnchorNode_;
                piece.nodeMaterials = nodeMaterials_;

                std::vector<int> detachedNodes;
                bool includesHead = false;
                for (int64_t zid : frag.includedZones) {
                    if (const auto nIt = zoneToName_.find(zid);
                        nIt != zoneToName_.end() && nIt->second == "head") {
                        includesHead = true;
                    }
                    if (bundle_->isSkinnedActor) {
                        if (const auto rIt = bundle_->zoneRenderNodes.find(zid); rIt != bundle_->zoneRenderNodes.end()) {
                            for (int idx : rIt->second) {
                                detachedNodes.push_back(idx);
                            }
                        }
                    } else if (const auto it = zoneToNodes_.find(zid); it != zoneToNodes_.end()) {
                        for (int idx : it->second) {
                            detachedNodes.push_back(idx);
                        }
                    }
                }
                std::sort(detachedNodes.begin(), detachedNodes.end());
                detachedNodes.erase(std::unique(detachedNodes.begin(), detachedNodes.end()), detachedNodes.end());

                float3 pivotWorld{0.0f, 0.0f, 0.0f};
                int pivotSamples = 0;
                if (bundle_->isSkinnedActor) {
                    for (int64_t zid : frag.includedZones) {
                        if (const auto aIt = zoneToAnchorNode_.find(zid);
                            aIt != zoneToAnchorNode_.end() &&
                            aIt->second >= 0 && static_cast<std::size_t>(aIt->second) < facePose_.size()) {
                            const mat4 nw = modelWorld * facePose_[static_cast<std::size_t>(aIt->second)];
                            pivotWorld += nw.transformPoint({0.0f, 0.0f, 0.0f});
                            ++pivotSamples;
                        }
                    }
                } else {
                    for (int idx : detachedNodes) {
                        if (idx >= 0 && static_cast<std::size_t>(idx) < facePose_.size()) {
                            const mat4 nw = modelWorld * facePose_[static_cast<std::size_t>(idx)];
                            pivotWorld += nw.transformPoint({0.0f, 0.0f, 0.0f});
                            ++pivotSamples;
                        }
                    }
                }
                if (pivotSamples > 0) {
                    pivotWorld = pivotWorld * (1.0f / float(pivotSamples));
                } else {
                    pivotWorld = hitWorld;
                }
                pivotWorld.y = std::max(0.20f, pivotWorld.y);

                piece.pos = pivotWorld;
                piece.vel = rawVel;
                piece.angVel = {
                    (float(visualRng.below(2001)) - 1000.0f) * 0.0085f,
                    (float(visualRng.below(2001)) - 1000.0f) * 0.0065f,
                    (float(visualRng.below(2001)) - 1000.0f) * 0.0085f
                };
                piece.includeHair = !bundle_->isSkinnedActor && includesHead && (bundle_->asset.hair != nullptr);
                piece.cutCapLocalPos = hitWorld - pivotWorld;
                piece.cutCapRadius = includesHead ? 0.068f : 0.056f;
                piece.restRadius = includesHead ? 0.125f : 0.085f;
                piece.hitRadius = includesHead ? 0.22f : 0.24f;

                const mat4 recenter = mat4::translate(-pivotWorld) * modelWorld;
                if (bundle_->isSkinnedActor) {
                    piece.localNodeMatrices.resize(facePose_.size());
                    for (std::size_t i = 0; i < facePose_.size(); ++i) {
                        piece.localNodeMatrices[i] = recenter * facePose_[i];
                    }
                    piece.nodeMask.assign(facePose_.size(), 0u);
                    for (int idx : detachedNodes) {
                        if (idx >= 0 && static_cast<std::size_t>(idx) < piece.nodeMask.size()) {
                            piece.nodeMask[static_cast<std::size_t>(idx)] = 1u;
                        }
                    }
                    piece.frozenPose = pose_;
                } else {
                    piece.localNodeMatrices.assign(facePose_.size(), mat4::scale({0.0f, 0.0f, 0.0f}));
                    for (int idx : detachedNodes) {
                        if (idx >= 0 && static_cast<std::size_t>(idx) < facePose_.size()) {
                            piece.localNodeMatrices[static_cast<std::size_t>(idx)] =
                                recenter * facePose_[static_cast<std::size_t>(idx)];
                        }
                    }
                    if (piece.includeHair && bundle_->headNodeIndex >= 0 &&
                        static_cast<std::size_t>(bundle_->headNodeIndex) < facePose_.size()) {
                        piece.hairLocalMatrix =
                            recenter * vivid::humanRigidMatrix(facePose_[static_cast<std::size_t>(bundle_->headNodeIndex)]);
                    }
                }

                pushPiece(std::move(piece));

                // Spawn 3 sculpted PBR meat+bone splinters right from the tear seam!
                spawnExtraMeatChunks(hitWorld, rawVel, 3, pieces, visualRng, maxPiecesBudget);
                spawnBloodBurst(hitWorld, normalize(rawVel), 26, particles, visualRng);
                spawnBloodPool(bloodPools, {hitWorld.x, 0.018f, hitWorld.z}, 0.40f, visualRng);
            } else {
                summary.anyGib = true;
                const bool isTorsoZone = frag.rootZoneId >= 1 && frag.rootZoneId <= 3;

                // Spawn real character-matched textured sub-chunks (actual torn clothes/skin of THIS actor!)
                int spawnedTextured = 0;
                if (bundle_->isSkinnedActor && bundle_->asset.head) {
                    const auto& mdl = *bundle_->asset.head;
                    for (int64_t zid : frag.includedZones) {
                        if (spawnedTextured >= (isTorsoZone ? 4 : 3)) {
                            break;
                        }
                        const auto scIt = bundle_->zoneSubChunkNodes.find(zid);
                        const auto cenIt = bundle_->zoneSubChunkBindCenter.find(zid);
                        if (scIt == bundle_->zoneSubChunkNodes.end() || cenIt == bundle_->zoneSubChunkBindCenter.end()) {
                            continue;
                        }
                        int anchor = -1;
                        if (const auto aIt = zoneToAnchorNode_.find(zid); aIt != zoneToAnchorNode_.end()) {
                            anchor = aIt->second;
                        }
                        for (int sc = 0; sc < 3; ++sc) {
                            const auto& nodes = scIt->second[static_cast<std::size_t>(sc)];
                            if (nodes.empty()) {
                                continue;
                            }
                            float3 subWorld = hitWorld;
                            if (anchor >= 0 && static_cast<std::size_t>(anchor) < facePose_.size() &&
                                static_cast<std::size_t>(anchor) < mdl.bindWorld.size()) {
                                const mat4 skinXf = modelWorld * facePose_[static_cast<std::size_t>(anchor)] *
                                                    mdl.bindWorld[static_cast<std::size_t>(anchor)].inverse();
                                subWorld = skinXf.transformPoint(cenIt->second[static_cast<std::size_t>(sc)]);
                            }
                            subWorld.y = std::max(0.18f, subWorld.y);

                            SeveredLimbPiece sub;
                            sub.pieceKind = 3; // Character-matched textured sub-chunk!
                            sub.bundle = bundle_;
                            sub.nodeMaterials.assign(mdl.nodes.size(), -1); // Keep original clothing/skin textures!
                            sub.pos = subWorld;
                            sub.vel = rawVel * (0.65f + float(visualRng.below(500)) * 0.001f) + float3{
                                (float(visualRng.below(2001)) - 1000.0f) * 0.0026f,
                                1.0f + float(visualRng.below(1800)) * 0.0012f,
                                (float(visualRng.below(2001)) - 1000.0f) * 0.0026f
                            };
                            sub.angVel = {
                                (float(visualRng.below(2001)) - 1000.0f) * 0.012f,
                                (float(visualRng.below(2001)) - 1000.0f) * 0.012f,
                                (float(visualRng.below(2001)) - 1000.0f) * 0.012f
                            };
                            sub.restRadius = 0.068f;
                            sub.hitRadius = 0.14f;
                            sub.cutCapLocalPos = {0.0f, 0.0f, 0.0f};
                            sub.cutCapRadius = 0.040f;
                            const mat4 recenter = mat4::translate(-subWorld) * modelWorld;
                            sub.localNodeMatrices.resize(facePose_.size());
                            for (std::size_t i = 0; i < facePose_.size(); ++i) {
                                sub.localNodeMatrices[i] = recenter * facePose_[i];
                            }
                            sub.nodeMask.assign(facePose_.size(), 0u);
                            for (int idx : nodes) {
                                if (idx >= 0 && static_cast<std::size_t>(idx) < sub.nodeMask.size()) {
                                    sub.nodeMask[static_cast<std::size_t>(idx)] = 1u;
                                }
                            }
                            sub.frozenPose = pose_;
                            pushPiece(std::move(sub));
                            ++spawnedTextured;
                        }
                    }
                }

                // Pair character-matched torn clothing/skin chunks with sculpted PBR meat+bone gore!
                spawnExtraMeatChunks(hitWorld, rawVel, isTorsoZone ? 4 : 2, pieces, visualRng, maxPiecesBudget);
                spawnBloodBurst(hitWorld, normalize(rawVel), isTorsoZone ? 28 : 18, particles, visualRng);
                spawnBloodPool(bloodPools, {hitWorld.x, 0.018f, hitWorld.z}, isTorsoZone ? 0.56f : 0.44f, visualRng);
            }
        }

        bool sawAnyCue = false;
        bool allArmor = true;
        for (const auto& cue : result.surfaceCues) {
            sawAnyCue = true;
            const float3 hitWorld = toWorldPt(cue.localPoint);
            const float3 hitNorm = toWorldVec(cue.normal);
            summary.mainImpactWorld = hitWorld;
            if (cue.exposedKind != AnatomyLayerKind::Armor) {
                allArmor = false;
                spawnBloodBurst(hitWorld, hitNorm, 8, particles, visualRng);
            }
        }
        summary.hitArmorOnly = sawAnyCue && allArmor && !summary.anyFracture &&
                               !summary.anyCleanSever && !summary.anyGib && !summary.armorShattered;
        return summary;
    }

    // Shreds a whole detached VividActors limb (`pieceKind == 0`) lying on the floor into
    // 3 character-matched textured sub-chunks (`pieceKind == 3`) + sculpted PBR meat/bone chunks!
    static void shredWholeFloorLimb(const SeveredLimbPiece& limb,
                                    render::float3 blastDir,
                                    std::vector<SeveredLimbPiece>& pieces,
                                    Random& rng,
                                    std::size_t maxPiecesBudget = 280) {
        using namespace render;
        int texturedCount = 0;
        if (limb.bundle && limb.bundle->isSkinnedActor && limb.bundle->asset.head && !limb.includedZones.empty()) {
            const auto& mdl = *limb.bundle->asset.head;
            const mat4 limbWorld = mat4::translate(limb.pos) *
                                   mat4::rotateY(limb.rot.y) *
                                   mat4::rotateX(limb.rot.x) *
                                   mat4::rotateZ(limb.rot.z);
            for (int64_t zid : limb.includedZones) {
                if (texturedCount >= 3) {
                    break;
                }
                const auto scIt = limb.bundle->zoneSubChunkNodes.find(zid);
                const auto cenIt = limb.bundle->zoneSubChunkBindCenter.find(zid);
                if (scIt == limb.bundle->zoneSubChunkNodes.end() || cenIt == limb.bundle->zoneSubChunkBindCenter.end()) {
                    continue;
                }
                int anchor = -1;
                if (const auto aIt = limb.zoneAnchorNodes.find(zid); aIt != limb.zoneAnchorNodes.end()) {
                    anchor = aIt->second;
                }
                for (int sc = 0; sc < 3; ++sc) {
                    const auto& nodes = scIt->second[static_cast<std::size_t>(sc)];
                    if (nodes.empty()) {
                        continue;
                    }
                    float3 subWorld = limb.pos;
                    if (anchor >= 0 && static_cast<std::size_t>(anchor) < limb.localNodeMatrices.size() &&
                        static_cast<std::size_t>(anchor) < mdl.bindWorld.size()) {
                        const mat4 toPiece = limb.localNodeMatrices[static_cast<std::size_t>(anchor)] *
                                             mdl.bindWorld[static_cast<std::size_t>(anchor)].inverse();
                        subWorld = limbWorld.transformPoint(toPiece.transformPoint(cenIt->second[static_cast<std::size_t>(sc)]));
                    }
                    subWorld.y = std::max(0.10f, subWorld.y);

                    SeveredLimbPiece sub;
                    sub.pieceKind = 3;
                    sub.bundle = limb.bundle;
                    sub.nodeMaterials.assign(mdl.nodes.size(), -1);
                    sub.pos = subWorld;
                    sub.vel = blastDir * (2.6f + float(rng.below(1800)) * 0.001f) + float3{
                        (float(rng.below(2001)) - 1000.0f) * 0.0024f,
                        1.5f + float(rng.below(1800)) * 0.0013f,
                        (float(rng.below(2001)) - 1000.0f) * 0.0024f
                    };
                    sub.angVel = {
                        (float(rng.below(2001)) - 1000.0f) * 0.014f,
                        (float(rng.below(2001)) - 1000.0f) * 0.014f,
                        (float(rng.below(2001)) - 1000.0f) * 0.014f
                    };
                    sub.restRadius = 0.062f;
                    sub.hitRadius = 0.13f;
                    sub.cutCapLocalPos = {0.0f, 0.0f, 0.0f};
                    sub.cutCapRadius = 0.036f;

                    const mat4 recenter = mat4::translate(-subWorld) * limbWorld;
                    sub.localNodeMatrices.resize(limb.localNodeMatrices.size());
                    for (std::size_t i = 0; i < limb.localNodeMatrices.size(); ++i) {
                        sub.localNodeMatrices[i] = recenter * limb.localNodeMatrices[i];
                    }
                    sub.nodeMask.assign(limb.localNodeMatrices.size(), 0u);
                    for (int idx : nodes) {
                        if (idx >= 0 && static_cast<std::size_t>(idx) < sub.nodeMask.size()) {
                            sub.nodeMask[static_cast<std::size_t>(idx)] = 1u;
                        }
                    }
                    sub.frozenPose = limb.frozenPose;
                    pieces.push_back(std::move(sub));
                    if (pieces.size() > maxPiecesBudget) {
                        pieces.erase(pieces.begin());
                    }
                    ++texturedCount;
                }
            }
        }
        // Always accompany shredded limbs with sculpted organic PBR meat + broken bone chunks!
        spawnExtraMeatChunks(
            limb.pos + float3{0.0f, 0.06f, 0.0f},
            blastDir * 3.4f + float3{0.0f, 1.9f, 0.0f},
            texturedCount > 0 ? 3 : 5,
            pieces, rng, maxPiecesBudget);
    }

    static void spawnExtraMeatChunks(render::float3 origin,
                                     render::float3 baseVel,
                                     int count,
                                     std::vector<SeveredLimbPiece>& pieces,
                                     Random& rng,
                                     std::size_t maxPiecesBudget = 280) {
        for (int i = 0; i < count; ++i) {
            SeveredLimbPiece chunk;
            chunk.pieceKind = 1;
            chunk.pos = origin + render::float3{
                (float(rng.below(241)) - 120.0f) * 0.001f,
                (float(rng.below(181)) - 60.0f) * 0.001f,
                (float(rng.below(241)) - 120.0f) * 0.001f
            };
            chunk.pos.y = std::max(0.14f, chunk.pos.y);
            chunk.vel = baseVel * (0.55f + float(rng.below(600)) * 0.001f) + render::float3{
                (float(rng.below(2001)) - 1000.0f) * 0.0024f,
                0.8f + float(rng.below(1800)) * 0.0012f,
                (float(rng.below(2001)) - 1000.0f) * 0.0024f
            };
            chunk.angVel = {
                (float(rng.below(2001)) - 1000.0f) * 0.013f,
                (float(rng.below(2001)) - 1000.0f) * 0.013f,
                (float(rng.below(2001)) - 1000.0f) * 0.013f
            };
            const float sx = 0.068f + float(rng.below(46)) * 0.001f;
            const float sy = 0.055f + float(rng.below(38)) * 0.001f;
            const float sz = 0.074f + float(rng.below(52)) * 0.001f;
            chunk.gibScale = {sx, sy, sz};
            chunk.restRadius = sy * 0.72f;
            chunk.hitRadius = std::max({sx, sy, sz}) * 1.40f;
            chunk.gibVariant = static_cast<int>(rng.below(3));
            pieces.push_back(std::move(chunk));
            if (pieces.size() > maxPiecesBudget) {
                pieces.erase(pieces.begin());
            }
        }
    }

    template <typename SlideFn>
    void update(float dt,
                const render::float3& playerPos,
                EnemyBehaviorMode behavior,
                SlideFn&& slideOnYard,
                std::vector<BloodPool>& bloodPools,
                Random& visualRng) {
        animTime_ += dt;
        staggerTimer_ = std::max(0.0f, staggerTimer_ - dt);
        painTimer_ = std::max(0.0f, painTimer_ - dt);

        if (fallState_ == EnemyFallState::HoppingGrabStump) {
            hopTimer_ += dt;
            const render::float3 sideDir{std::cos(yawRad_), 0.0f, -std::sin(yawRad_)};
            worldPos_ += sideDir * (hopSideSign_ * 0.42f * dt);
            worldPos_ = slideOnYard(worldPos_, 0.45f);
            if (hopTimer_ >= 0.70f) {
                fallState_ = EnemyFallState::FallenOnBack;
                spawnBloodPool(bloodPools, {worldPos_.x, 0.018f, worldPos_.z}, 0.44f, visualRng);
            }
        } else if (fallState_ == EnemyFallState::FallenOnBack) {
            fallProgress_ = std::min(1.0f, fallProgress_ + dt * 2.6f);
        }

        movingRatio_ = 0.0f;
        advancingMode_ = false;
        if (!dead_ && fallState_ == EnemyFallState::Standing) {
            const float speedFactor = static_cast<float>(lastLocomotionMilli_) / 1000.0f;
            // Sync physical world travel speed directly to the retargeted CMU mocap walk speed
            // so footsteps match the asphalt 1:1 with zero skating!
            const float naturalWalkSpeed = (bundle_ && bundle_->hasMocapWalk && bundle_->mocapWalk.speed > 0.1f)
                ? std::clamp(bundle_->mocapWalk.speed * bundle_->modelScale, 0.85f, 1.85f)
                : 1.15f;
            const float naturalAdvanceSpeed = (bundle_ && bundle_->hasMocapAdvance && bundle_->mocapAdvance.speed > 0.1f)
                ? std::clamp(bundle_->mocapAdvance.speed * bundle_->modelScale, 1.35f, 2.85f)
                : (naturalWalkSpeed * 1.45f);

            if (behavior == EnemyBehaviorMode::StandTarget) {
                const render::float3 toPlayer = playerPos - worldPos_;
                const float dist = std::hypot(toPlayer.x, toPlayer.z);
                if (dist > 0.05f) {
                    const float targetYaw = std::atan2(toPlayer.x, toPlayer.z);
                    float diff = targetYaw - yawRad_;
                    while (diff > 3.14159265f) diff -= 6.2831853f;
                    while (diff < -3.14159265f) diff += 6.2831853f;
                    yawRad_ += diff * std::min(1.0f, dt * 6.5f);
                }
            } else if (behavior == EnemyBehaviorMode::PatrolYard && staggerTimer_ <= 0.0f) {
                const float moveSpeed = naturalWalkSpeed * std::max(0.35f, speedFactor);
                patrolPhase_ += dt * 0.55f;
                const render::float3 target{
                    homePos_.x + std::sin(patrolPhase_) * 3.4f,
                    0.0f,
                    homePos_.z + std::cos(patrolPhase_ * 0.7f) * 1.8f
                };
                const render::float3 delta = target - worldPos_;
                const float d = std::hypot(delta.x, delta.z);
                if (d > 0.08f) {
                    const float targetYaw = std::atan2(delta.x, delta.z);
                    float diff = targetYaw - yawRad_;
                    while (diff > 3.14159265f) diff -= 6.2831853f;
                    while (diff < -3.14159265f) diff += 6.2831853f;
                    yawRad_ += diff * std::min(1.0f, dt * 5.0f);
                    worldPos_.x += (delta.x / d) * moveSpeed * dt;
                    worldPos_.z += (delta.z / d) * moveSpeed * dt;
                    worldPos_ = slideOnYard(worldPos_, 0.45f);
                    walkTime_ += dt * std::max(0.45f, speedFactor);
                    movingRatio_ = 1.0f;
                }
            } else if (behavior == EnemyBehaviorMode::AdvanceToPlayer) {
                advancingMode_ = true;
                const render::float3 toPlayer = playerPos - worldPos_;
                const float dist = std::hypot(toPlayer.x, toPlayer.z);
                if (dist > 0.05f) {
                    const float targetYaw = std::atan2(toPlayer.x, toPlayer.z);
                    float diff = targetYaw - yawRad_;
                    while (diff > 3.14159265f) diff -= 6.2831853f;
                    while (diff < -3.14159265f) diff += 6.2831853f;
                    yawRad_ += diff * std::min(1.0f, dt * 6.5f);
                }
                if (dist > 2.4f && staggerTimer_ <= 0.0f) {
                    const float moveSpeed = naturalAdvanceSpeed * std::max(0.35f, speedFactor);
                    worldPos_.x += (toPlayer.x / dist) * moveSpeed * dt;
                    worldPos_.z += (toPlayer.z / dist) * moveSpeed * dt;
                    worldPos_ = slideOnYard(worldPos_, 0.45f);
                    walkTime_ += dt * std::max(0.50f, speedFactor);
                    movingRatio_ = 1.0f;
                }
            }
        }

        const float blendTarget = movingRatio_;
        locoBlend_ += (blendTarget - locoBlend_) * std::min(1.0f, dt * 7.5f);
        if (locoBlend_ < 0.01f) {
            locoBlend_ = 0.0f;
            stanceLock_.reset();
        }

        if (!dead_ && fallState_ == EnemyFallState::FallenOnBack) {
            bleedDripTimer_ += dt;
            if (bleedDripTimer_ >= 1.6f) {
                bleedDripTimer_ = 0.0f;
                const render::float3 hipW = worldPointFromBodyLocal({0.0f, 0.85f, 0.0f});
                spawnBloodPool(bloodPools, {hipW.x, 0.018f, hipW.z}, 0.36f, visualRng);
            }
        }

        evaluateLivePose(dt);
    }

    void draw(render::Renderer3D& renderer,
              const lib::mechanics::AnatomyProfileDef& profile,
              const EnemyOverlayMeshes& overlays) {
        using namespace render;
        if (!bundle_ || !bundle_->asset.head || isObliterated()) {
            return;
        }

        const mat4 worldTransform = modelWorldMatrix();

        if (bundle_->isSkinnedActor) {
            liveNodeMask_.assign(facePose_.size(), 1u);
            // Always mask out spatial sub-chunk nodes on the intact living actor!
            for (std::size_t i = 0; i < bundle_->subChunkNodeFlags.size() && i < liveNodeMask_.size(); ++i) {
                if (bundle_->subChunkNodeFlags[i]) {
                    liveNodeMask_[i] = 0u;
                }
            }
            for (const auto& [zoneId, zs] : anatomy_.zones) {
                if (zs.isAlive()) {
                    continue;
                }
                if (const auto rIt = bundle_->zoneRenderNodes.find(zoneId);
                    rIt != bundle_->zoneRenderNodes.end()) {
                    for (int nodeIdx : rIt->second) {
                        if (nodeIdx >= 0 && static_cast<std::size_t>(nodeIdx) < liveNodeMask_.size()) {
                            liveNodeMask_[static_cast<std::size_t>(nodeIdx)] = 0u;
                        }
                    }
                }
            }

            ModelDraw bodyDraw;
            bodyDraw.model = bundle_->asset.head.get();
            bodyDraw.world = worldTransform;
            bodyDraw.nodeWorld = &facePose_;
            bodyDraw.pose = &pose_;
            bodyDraw.materials = &bundle_->materials;
            bodyDraw.nodeMaterial = &nodeMaterials_;
            bodyDraw.nodeMask = &liveNodeMask_;
            renderer.drawModel(bodyDraw);
        } else {
            drawNodeWorld_ = facePose_;
            bool headDetached = false;
            for (const auto& [zoneId, zs] : anatomy_.zones) {
                if (zs.isAlive()) {
                    continue;
                }
                const auto zIt = zoneToName_.find(zoneId);
                if (zIt != zoneToName_.end() && zIt->second == "head") {
                    headDetached = true;
                }
                const auto nodesIt = zoneToNodes_.find(zoneId);
                if (nodesIt == zoneToNodes_.end()) {
                    continue;
                }
                for (int nodeIdx : nodesIt->second) {
                    if (nodeIdx >= 0 && static_cast<std::size_t>(nodeIdx) < drawNodeWorld_.size()) {
                        drawNodeWorld_[static_cast<std::size_t>(nodeIdx)] = mat4::scale({0.0f, 0.0f, 0.0f});
                    }
                }
            }

            ModelDraw bodyDraw;
            bodyDraw.model = bundle_->asset.head.get();
            bodyDraw.world = worldTransform;
            bodyDraw.nodeWorld = &drawNodeWorld_;
            bodyDraw.materials = &bundle_->materials;
            bodyDraw.nodeMaterial = &nodeMaterials_;
            renderer.drawModel(bodyDraw);

            if (bundle_->asset.hair && !headDetached &&
                bundle_->headNodeIndex >= 0 &&
                static_cast<std::size_t>(bundle_->headNodeIndex) < facePose_.size()) {
                ModelDraw hairDraw;
                hairDraw.model = bundle_->asset.hair.get();
                hairDraw.world = worldTransform *
                                 vivid::humanRigidMatrix(facePose_[static_cast<std::size_t>(bundle_->headNodeIndex)]);
                renderer.drawModel(hairDraw);
            }
        }

        const mat4 bodyFrame = bodyFrameMatrix();

        // 1) FLESH destructible tactical chest armor vest.
        if (overlays.armorVest && hasIntactChestArmor(profile)) {
            const mat4 vestXf = bodyFrame * mat4::translate({0.0f, 1.33f, 0.0f});
            renderer.drawMesh(*overlays.armorVest, vestXf, {1.0f, 1.0f, 1.0f, 1.0f}, 0, 0.48f, 0.0f);
        }

        // 2) Sculpted PBR exposed bloody chest cavity + curved broken ribs!
        if (overlays.exposedRibsModel) {
            const auto stChest = anatomy_.zones.find(3);
            if (stChest != anatomy_.zones.end() && stChest->second.isAlive()) {
                const bool chestExposed = stChest->second.fractured ||
                                          (!hasIntactChestArmor(profile) && stChest->second.exposedLayerIndex >= 2);
                if (chestExposed) {
                    ModelDraw md;
                    md.model = overlays.exposedRibsModel;
                    md.world = bodyFrame * mat4::translate({0.0f, 1.35f, 0.095f});
                    renderer.drawModel(md);
                }
            }
        }

        // 3) Sculpted PBR open-fracture bone shards & jagged torn-muscle/bone stumps!
        if (overlays.stumpFleshModel && overlays.stumpBoneModel) {
            for (const auto& [zoneId, zs] : anatomy_.zones) {
                if (!zs.isAlive() || !zs.fractured || zoneId <= 3) {
                    continue;
                }
                const auto defIt = profile.zones.find(zoneId);
                if (defIt == profile.zones.end() || !defIt->second.hasLocalShape) {
                    continue;
                }
                const auto& sh = defIt->second.localShape;
                const float3 midLocal = (sh.kind == lib::mechanics::ShapeKind::Capsule)
                    ? float3{float((sh.a.x + sh.b.x).toDouble()) * 0.5f,
                             float((sh.a.y + sh.b.y).toDouble()) * 0.5f,
                             float((sh.a.z + sh.b.z).toDouble()) * 0.5f}
                    : float3{float(sh.a.x.toDouble()), float(sh.a.y.toDouble()), float(sh.a.z.toDouble())};
                const float3 wPos = bodyFrame.transformPoint(midLocal + float3{0.0f, 0.0f, 0.06f});

                ModelDraw woundDraw;
                woundDraw.model = overlays.stumpFleshModel;
                woundDraw.world = mat4::translate(wPos) * mat4::scale({0.052f, 0.052f, 0.052f});
                renderer.drawModel(woundDraw);

                ModelDraw shardDraw;
                shardDraw.model = overlays.stumpBoneModel;
                shardDraw.world = mat4::translate(wPos) *
                                  mat4::rotateY(yawRad_) *
                                  mat4::rotateX(0.95f) *
                                  mat4::scale({0.026f, 0.115f, 0.026f});
                renderer.drawModel(shardDraw);
            }

            for (const auto& stump : stumps_) {
                const auto parentIt = anatomy_.zones.find(stump.parentZoneId);
                if (parentIt == anatomy_.zones.end() || !parentIt->second.isAlive()) {
                    continue;
                }
                float3 stumpWorldPos;
                if (stump.anchorNodeIdx >= 0 &&
                    static_cast<std::size_t>(stump.anchorNodeIdx) < facePose_.size()) {
                    stumpWorldPos = (worldTransform * facePose_[static_cast<std::size_t>(stump.anchorNodeIdx)])
                                        .transformPoint({0.0f, 0.0f, 0.0f});
                } else {
                    stumpWorldPos = bodyFrame.transformPoint(stump.fallbackLocalOffset);
                }

                ModelDraw fleshDraw;
                fleshDraw.model = overlays.stumpFleshModel;
                fleshDraw.world = mat4::translate(stumpWorldPos) *
                                  mat4::rotateY(yawRad_ + float(stump.detachedZoneId) * 0.7f) *
                                  mat4::scale({stump.radius, stump.radius * 0.88f, stump.radius});
                renderer.drawModel(fleshDraw);

                ModelDraw boneDraw;
                boneDraw.model = overlays.stumpBoneModel;
                boneDraw.world = mat4::translate(stumpWorldPos) *
                                 mat4::rotateY(yawRad_) *
                                 mat4::rotateX(fallState_ == EnemyFallState::FallenOnBack ? -1.45f : 0.0f) *
                                 mat4::scale({stump.radius * 0.36f, stump.radius * 1.45f, stump.radius * 0.36f});
                renderer.drawModel(boneDraw);
            }
        }
    }

    void drawHitboxes(render::Renderer3D& renderer,
                      const lib::mechanics::AnatomyProfileDef& profile) const {
        using namespace render;
        using namespace lib::mechanics;
        if (isObliterated()) {
            return;
        }
        const mat4 bodyWorld = bodyFrameMatrix();

        auto drawCircle = [&](float3 center, float3 uAxis, float3 vAxis, float radius, uint32_t col) {
            constexpr int kSegs = 16;
            for (int i = 0; i < kSegs; ++i) {
                const float a0 = float(i) * 6.2831853f / float(kSegs);
                const float a1 = float(i + 1) * 6.2831853f / float(kSegs);
                const float3 p0 = center + uAxis * (std::cos(a0) * radius) + vAxis * (std::sin(a0) * radius);
                const float3 p1 = center + uAxis * (std::cos(a1) * radius) + vAxis * (std::sin(a1) * radius);
                renderer.line(bodyWorld.transformPoint(p0), bodyWorld.transformPoint(p1), col);
            }
        };

        for (const auto& [zoneId, def] : profile.zones) {
            if (!def.hasLocalShape) {
                continue;
            }
            const auto stIt = anatomy_.zones.find(zoneId);
            if (stIt == anatomy_.zones.end() || !stIt->second.isAlive()) {
                continue;
            }
            const auto& zs = stIt->second;
            uint32_t col = rgba(70, 235, 110, 220);
            if (zs.fractured) col = rgba(255, 80, 50, 235);
            else if (zs.exposedLayerIndex > 0) col = rgba(255, 200, 50, 230);

            const auto& s = def.localShape;
            const float3 a{float(s.a.x.toDouble()), float(s.a.y.toDouble()), float(s.a.z.toDouble())};
            const float3 b{float(s.b.x.toDouble()), float(s.b.y.toDouble()), float(s.b.z.toDouble())};
            const float r = float(s.radius.toDouble());

            if (s.kind == ShapeKind::Sphere) {
                drawCircle(a, {1, 0, 0}, {0, 1, 0}, r, col);
                drawCircle(a, {0, 0, 1}, {0, 1, 0}, r, col);
                drawCircle(a, {1, 0, 0}, {0, 0, 1}, r, col);
            } else if (s.kind == ShapeKind::Capsule) {
                drawCircle(a, {1, 0, 0}, {0, 0, 1}, r, col);
                drawCircle(b, {1, 0, 0}, {0, 0, 1}, r, col);
                const float3 offsets[4] = {{r, 0, 0}, {-r, 0, 0}, {0, 0, r}, {0, 0, -r}};
                for (const auto& o : offsets) {
                    renderer.line(bodyWorld.transformPoint(a + o), bodyWorld.transformPoint(b + o), col);
                }
            } else {
                const float3 h{float(s.half.x.toDouble()), float(s.half.y.toDouble()), float(s.half.z.toDouble())};
                float3 corners[8];
                for (int k = 0; k < 8; ++k) {
                    corners[k] = bodyWorld.transformPoint(
                        a + float3{(k & 1) ? h.x : -h.x, (k & 2) ? h.y : -h.y, (k & 4) ? h.z : -h.z});
                }
                const int edges[12][2] = {
                    {0,1},{2,3},{4,5},{6,7},
                    {0,2},{1,3},{4,6},{5,7},
                    {0,4},{1,5},{2,6},{3,7}
                };
                for (const auto& e : edges) {
                    renderer.line(corners[e[0]], corners[e[1]], col);
                }
            }
        }
    }

    static void spawnBloodPool(std::vector<BloodPool>& pools,
                               render::float3 pos,
                               float targetRadius,
                               Random& rng) {
        BloodPool bp;
        bp.pos = pos;
        bp.pos.y = 0.014f + float(pools.size() % 11) * 0.0005f;
        bp.currentRadius = 0.11f;
        bp.targetRadius = std::clamp(targetRadius * (0.82f + float(rng.below(420)) * 0.001f), 0.22f, 0.68f);
        bp.yaw = float(rng.below(628)) * 0.01f;
        pools.push_back(bp);
        if (pools.size() > 120) {
            pools.erase(pools.begin());
        }
    }

    static void spawnBloodBurst(render::float3 origin,
                                render::float3 dir,
                                int count,
                                std::vector<BloodParticle>& particles,
                                Random& rng) {
        for (int i = 0; i < count; ++i) {
            const float jx = (float(rng.below(2001)) - 1000.0f) * 0.0024f;
            const float jy = (float(rng.below(1501)) + 250.0f) * 0.0024f;
            const float jz = (float(rng.below(2001)) - 1000.0f) * 0.0024f;
            BloodParticle p;
            p.pos = origin;
            p.vel = dir * 2.4f + render::float3{jx, jy, jz};
            p.size = 0.012f + float(rng.below(16)) * 0.001f;
            p.maxAge = 0.40f + float(rng.below(38)) * 0.01f;
            particles.push_back(p);
            if (particles.size() > 520) {
                particles.erase(particles.begin());
            }
        }
    }

    lib::mechanics::AnatomyBodyState& anatomyState() noexcept { return anatomy_; }
    const lib::mechanics::AnatomyBodyState& anatomyState() const noexcept { return anatomy_; }
    bool isDead() const noexcept { return dead_; }
    bool isObliterated() const noexcept {
        if (anatomy_.zones.empty()) {
            return false;
        }
        for (const auto& [zid, zs] : anatomy_.zones) {
            (void)zid;
            if (zs.isAlive()) {
                return false;
            }
        }
        return true;
    }
    bool isCrawling() const noexcept { return crawling_; }
    bool isFallen() const noexcept { return fallState_ != EnemyFallState::Standing; }
    bool isDisarmed() const noexcept { return disarmed_; }
    int32_t locomotionMilli() const noexcept { return lastLocomotionMilli_; }
    int32_t gripLMilli() const noexcept { return lastGripLMilli_; }
    int32_t gripRMilli() const noexcept { return lastGripRMilli_; }
    render::float3 worldPos() const noexcept { return worldPos_; }
    bool isSkinnedActor() const noexcept { return bundle_ && bundle_->isSkinnedActor; }
    bool hasMocapWalk() const noexcept { return bundle_ && bundle_->hasMocapWalk; }
    const char* sourceLabel() const noexcept {
        return bundle_ ? bundle_->sourceLabel.c_str() : "None";
    }
    const char* archetypeName() const noexcept {
        return vividEnemyArchetypes()[static_cast<std::size_t>(archetypeIndex_)].label;
    }

private:
    // Applies a character/model-space world rotation delta cleanly around a bone's bind parent frame,
    // so anatomical rotations work identically on every MakeHuman/UE/VIVID rig regardless of bone roll.
    static void applyModelSpaceJointDelta(const render::Model& model,
                                          render::Pose& pose,
                                          int nodeIdx,
                                          render::float3 axis,
                                          float angleRad) {
        using namespace render;
        if (nodeIdx < 0 || static_cast<std::size_t>(nodeIdx) >= pose.size() ||
            static_cast<std::size_t>(nodeIdx) >= model.nodes.size() ||
            std::abs(angleRad) < 1e-5f) {
            return;
        }
        const int parent = model.nodes[static_cast<std::size_t>(nodeIdx)].parent;
        const quat parentBindQ = (parent >= 0 && static_cast<std::size_t>(parent) < model.bindWorld.size())
            ? rotationOf(model.bindWorld[static_cast<std::size_t>(parent)])
            : quat{};
        const quat invParent{-parentBindQ.x, -parentBindQ.y, -parentBindQ.z, parentBindQ.w};
        const quat delta = quat::axisAngle(axis, angleRad);
        pose[static_cast<std::size_t>(nodeIdx)].r =
            qnormalize(invParent * delta * parentBindQ * pose[static_cast<std::size_t>(nodeIdx)].r);
    }

    void evaluateLivePose(float dt) {
        using namespace render;
        if (!bundle_ || !bundle_->asset.head) {
            return;
        }
        const auto& model = *bundle_->asset.head;
        bindPose(model, pose_);

        // 1) Base relaxed breathing / idle posture (lowers A-pose arms naturally with subtle breathing).
        if (idleClip_.duration > 0.0f) {
            const float sampleT = (!dead_ && fallState_ == EnemyFallState::Standing)
                ? std::fmod(animTime_, idleClip_.duration)
                : 0.0f;
            sampleClip(idleClip_, sampleT, pose_);
        }

        // 2) Standing locomotion: real CMU Motion Capture BVH walk + two-bone IK foot stance lock!
        if (!dead_ && fallState_ == EnemyFallState::Standing) {
            if (locoBlend_ > 0.01f) {
                const bool useAdvance = advancingMode_ && bundle_->hasMocapAdvance;
                if (useAdvance || bundle_->hasMocapWalk) {
                    const auto& mocap = useAdvance ? bundle_->mocapAdvance : bundle_->mocapWalk;
                    const float ct = std::fmod(walkTime_, mocap.clip.duration);
                    sampleClip(mocap.clip, ct, pose_, locoBlend_);
                    // Keep root anchored to worldPos_ (host already moves worldPos_ at mocap.speed * scale!)
                    if (nodeRoot_ >= 0 && static_cast<std::size_t>(nodeRoot_) < pose_.size()) {
                        pose_[static_cast<std::size_t>(nodeRoot_)].t =
                            model.nodes[static_cast<std::size_t>(nodeRoot_)].t;
                    }
                    // Pin planted feet onto asphalt on turns & speed changes with native two-bone IK!
                    const std::array<float, 2> weights{
                        bvhWalkStanceAt(mocap.stance, mocap.keyTime, mocap.clip.duration, 0, ct) * locoBlend_,
                        bvhWalkStanceAt(mocap.stance, mocap.keyTime, mocap.clip.duration, 1, ct) * locoBlend_
                    };
                    (void)stanceLock_.apply(model, pose_, modelWorldMatrix(), mocap.legs, weights);
                } else if (walkClip_.duration > 0.0f) {
                    sampleClip(walkClip_, std::fmod(walkTime_, walkClip_.duration), pose_, locoBlend_);
                }
            }

            // Directional shotgun hit-stagger flinch across spine, neck, shoulders & knees!
            if (staggerTimer_ > 0.0f) {
                const float k = std::sin(std::clamp(staggerTimer_ / 0.36f, 0.0f, 1.0f) * 3.14159265f);
                applyModelSpaceJointDelta(model, pose_, nodeSpine01_, {1, 0, 0}, -0.14f * k);
                applyModelSpaceJointDelta(model, pose_, nodeSpine02_, {1, 0, 0}, -0.16f * k);
                applyModelSpaceJointDelta(model, pose_, nodeSpine03_, {1, 0, 0}, -0.18f * k);
                applyModelSpaceJointDelta(model, pose_, nodeSpine02_, {0, 1, 0}, staggerSide_ * 0.28f * k);
                applyModelSpaceJointDelta(model, pose_, nodeNeck_, {1, 0, 0}, -0.26f * k);
                applyModelSpaceJointDelta(model, pose_, nodeUpperArmL_, {0, 0, 1}, 0.34f * k);
                applyModelSpaceJointDelta(model, pose_, nodeUpperArmR_, {0, 0, 1}, -0.34f * k);
                applyModelSpaceJointDelta(model, pose_, nodeThighL_, {1, 0, 0}, -0.16f * k);
                applyModelSpaceJointDelta(model, pose_, nodeCalfL_, {1, 0, 0}, 0.28f * k);
                applyModelSpaceJointDelta(model, pose_, nodeThighR_, {1, 0, 0}, -0.16f * k);
                applyModelSpaceJointDelta(model, pose_, nodeCalfR_, {1, 0, 0}, 0.28f * k);
            }
        } else if (!dead_ && fallState_ == EnemyFallState::HoppingGrabStump) {
            // Articulated one-leg hop & stump-clutching agony pose across all 20 bones!
            const float u = std::clamp(hopTimer_ / 0.70f, 0.0f, 1.0f);
            const float hopFlex = 0.5f + 0.5f * std::cos(u * 6.2831853f * 1.5f);
            const float spasm = 0.09f * std::sin(animTime_ * 14.0f);
            const bool lostLeft = hopSideSign_ > 0.0f;

            // Hunch spine forward & twist toward the blown-off leg
            applyModelSpaceJointDelta(model, pose_, nodeSpine01_, {1, 0, 0}, 0.22f);
            applyModelSpaceJointDelta(model, pose_, nodeSpine02_, {1, 0, 0}, 0.24f);
            applyModelSpaceJointDelta(model, pose_, nodeSpine03_, {1, 0, 0}, 0.20f);
            applyModelSpaceJointDelta(model, pose_, nodeSpine02_, {0, 1, 0}, hopSideSign_ * 0.26f);
            applyModelSpaceJointDelta(model, pose_, nodeNeck_, {1, 0, 0}, 0.36f);
            applyModelSpaceJointDelta(model, pose_, nodeHead_, {1, 0, 0}, 0.20f);

            // Surviving leg bends & pushes off on each hop; severed side lifts in shock
            if (lostLeft) {
                applyModelSpaceJointDelta(model, pose_, nodeThighR_, {1, 0, 0}, -0.42f * hopFlex);
                applyModelSpaceJointDelta(model, pose_, nodeCalfR_, {1, 0, 0}, 0.72f * hopFlex);
                applyModelSpaceJointDelta(model, pose_, nodeThighL_, {1, 0, 0}, -0.48f + spasm);
            } else {
                applyModelSpaceJointDelta(model, pose_, nodeThighL_, {1, 0, 0}, -0.42f * hopFlex);
                applyModelSpaceJointDelta(model, pose_, nodeCalfL_, {1, 0, 0}, 0.72f * hopFlex);
                applyModelSpaceJointDelta(model, pose_, nodeThighR_, {1, 0, 0}, -0.48f - spasm);
            }

            // Both arms reach forward, downward & inward to clutch the severed stump
            applyModelSpaceJointDelta(model, pose_, nodeUpperArmL_, {1, 0, 0}, -0.62f + spasm);
            applyModelSpaceJointDelta(model, pose_, nodeUpperArmL_, {0, 0, 1}, -0.28f);
            applyModelSpaceJointDelta(model, pose_, nodeLowerArmL_, {1, 0, 0}, -0.78f);
            applyModelSpaceJointDelta(model, pose_, nodeUpperArmR_, {1, 0, 0}, -0.62f - spasm);
            applyModelSpaceJointDelta(model, pose_, nodeUpperArmR_, {0, 0, 1}, 0.28f);
            applyModelSpaceJointDelta(model, pose_, nodeLowerArmR_, {1, 0, 0}, -0.78f);
        } else if (!dead_ && fallState_ == EnemyFallState::FallenOnBack) {
            // Alive, collapsed on back: pained chest heave, bent surviving knee, arms clutching wounds!
            const float writhe = std::sin(animTime_ * 4.8f);
            const float twitch = 0.08f * std::sin(animTime_ * 8.2f);
            const float ef = easedFallProgress();

            applyModelSpaceJointDelta(model, pose_, nodeSpine02_, {1, 0, 0}, (0.14f + 0.05f * writhe) * ef);
            applyModelSpaceJointDelta(model, pose_, nodeSpine03_, {1, 0, 0}, (0.16f + 0.04f * writhe) * ef);
            applyModelSpaceJointDelta(model, pose_, nodeNeck_, {1, 0, 0}, (0.30f + 0.06f * writhe) * ef);
            applyModelSpaceJointDelta(model, pose_, nodeHead_, {0, 1, 0}, 0.16f * std::sin(animTime_ * 2.1f) * ef);

            // Intact legs pull up bent at knees while writhing on asphalt
            applyModelSpaceJointDelta(model, pose_, nodeThighL_, {1, 0, 0}, (-0.65f + 0.10f * writhe) * ef);
            applyModelSpaceJointDelta(model, pose_, nodeCalfL_, {1, 0, 0}, (1.05f - 0.12f * writhe) * ef);
            applyModelSpaceJointDelta(model, pose_, nodeThighR_, {1, 0, 0}, (-0.52f - 0.08f * writhe) * ef);
            applyModelSpaceJointDelta(model, pose_, nodeCalfR_, {1, 0, 0}, (0.88f + 0.10f * writhe) * ef);

            // Arms clutch chest / hip wounds
            applyModelSpaceJointDelta(model, pose_, nodeUpperArmL_, {1, 0, 0}, (-0.58f + twitch) * ef);
            applyModelSpaceJointDelta(model, pose_, nodeUpperArmL_, {0, 0, 1}, -0.32f * ef);
            applyModelSpaceJointDelta(model, pose_, nodeLowerArmL_, {1, 0, 0}, -0.82f * ef);
            applyModelSpaceJointDelta(model, pose_, nodeUpperArmR_, {1, 0, 0}, (-0.58f - twitch) * ef);
            applyModelSpaceJointDelta(model, pose_, nodeUpperArmR_, {0, 0, 1}, 0.32f * ef);
            applyModelSpaceJointDelta(model, pose_, nodeLowerArmR_, {1, 0, 0}, -0.82f * ef);
        } else if (dead_) {
            // Natural limp death pose flat on concrete: relaxed bent knees, splayed arms, rolled head!
            const float ef = easedFallProgress();
            applyModelSpaceJointDelta(model, pose_, nodeHead_, {0, 1, 0}, deathHeadRollSign_ * 0.44f * ef);
            applyModelSpaceJointDelta(model, pose_, nodeNeck_, {0, 0, 1}, deathHeadRollSign_ * 0.16f * ef);
            applyModelSpaceJointDelta(model, pose_, nodeUpperArmL_, {0, 0, 1}, 0.56f * ef);
            applyModelSpaceJointDelta(model, pose_, nodeUpperArmL_, {1, 0, 0}, -0.14f * ef);
            applyModelSpaceJointDelta(model, pose_, nodeLowerArmL_, {1, 0, 0}, -0.34f * ef);
            applyModelSpaceJointDelta(model, pose_, nodeUpperArmR_, {0, 0, 1}, -0.52f * ef);
            applyModelSpaceJointDelta(model, pose_, nodeUpperArmR_, {1, 0, 0}, -0.18f * ef);
            applyModelSpaceJointDelta(model, pose_, nodeLowerArmR_, {1, 0, 0}, -0.28f * ef);
            applyModelSpaceJointDelta(model, pose_, nodeThighL_, {1, 0, 0}, -0.20f * ef);
            applyModelSpaceJointDelta(model, pose_, nodeThighL_, {0, 0, 1}, 0.14f * ef);
            applyModelSpaceJointDelta(model, pose_, nodeCalfL_, {1, 0, 0}, 0.34f * ef);
            applyModelSpaceJointDelta(model, pose_, nodeThighR_, {1, 0, 0}, -0.14f * ef);
            applyModelSpaceJointDelta(model, pose_, nodeThighR_, {0, 0, 1}, -0.12f * ef);
            applyModelSpaceJointDelta(model, pose_, nodeCalfR_, {1, 0, 0}, 0.22f * ef);
        }

        worldMatrices(model, pose_, nodeWorld_);

        (void)vivid::humanIdleFace(face_, animTime_, idleFaceCfg_);
        if ((painTimer_ > 0.0f || fallState_ != EnemyFallState::Standing) && !dead_) {
            const float k = fallState_ == EnemyFallState::HoppingGrabStump
                ? 1.0f
                : std::clamp(std::max(painTimer_ / 0.95f, 0.52f), 0.0f, 1.0f);
            face_.setEmotion(vivid::Emotion::Surprise, 0.85f * k);
            face_.set(vivid::Layer::Tracking, vivid::Channel::JawOpen, 0.72f * k);
        } else if (dead_) {
            face_.set(vivid::Layer::Tracking, vivid::Channel::EyeBlinkLeft, 1.0f);
            face_.set(vivid::Layer::Tracking, vivid::Channel::EyeBlinkRight, 1.0f);
            face_.set(vivid::Layer::Tracking, vivid::Channel::JawOpen, 0.16f);
        }
        if (dt <= 0.0f || dt > 0.5f) {
            face_.snap();
        } else {
            face_.advance(dt);
        }

        if (bundle_->isSkinnedActor) {
            if (bundle_->morphBinding.routes() > 0) {
                (void)bundle_->morphBinding.apply(face_.frame(), pose_, 1.0f);
            }
            facePose_ = nodeWorld_;
        } else {
            facePose_.resize(nodeWorld_.size());
            if (!bundle_->asset.rig.compose(nodeWorld_, facePose_, face_.frame())) {
                facePose_ = nodeWorld_;
            }
        }
    }

    void buildNodeZoneMapping(const lib::mechanics::AnatomyProfileDef& profile) {
        zoneToNodes_.clear();
        zoneToName_.clear();
        zoneToAnchorNode_.clear();
        if (!bundle_ || !bundle_->asset.head) {
            return;
        }
        const auto& nodes = bundle_->asset.head->nodes;

        std::map<std::string, int64_t> nameToZone;
        for (const auto& [zoneId, def] : profile.zones) {
            zoneToName_[zoneId] = def.name;
            if (!def.name.empty()) {
                nameToZone[def.name] = zoneId;
            }
        }

        auto findZone = [&](const char* semantic) -> int64_t {
            const auto it = nameToZone.find(semantic);
            return it == nameToZone.end() ? 0 : it->second;
        };

        auto matchZoneForNode = [&](const std::string& nodeName) -> int64_t {
            if (const auto it = nameToZone.find(nodeName); it != nameToZone.end()) {
                return it->second;
            }
            if (nodeName == "head" || nodeName == "jaw" || nodeName == "nose" ||
                nodeName == "neck" || nodeName == "teeth" || nodeName == "tongue" ||
                nodeName.find("cheek") != std::string::npos ||
                nodeName.find("ear") != std::string::npos ||
                nodeName.find("Lip") != std::string::npos ||
                nodeName.find("eye") != std::string::npos ||
                nodeName.find("Eye") != std::string::npos ||
                nodeName.find("iris") != std::string::npos ||
                nodeName.find("cornea") != std::string::npos ||
                nodeName.find("lid") != std::string::npos ||
                nodeName.find("brow") != std::string::npos) {
                return findZone("head");
            }
            if (nodeName == "body.deltoid.L" || nodeName == "body.upperarm.L") return findZone("upperarm_l");
            if (nodeName == "body.forearm.L") return findZone("lowerarm_l");
            if (nodeName == "body.hand.L") return findZone("hand_l") ? findZone("hand_l") : findZone("lowerarm_l");
            if (nodeName == "body.deltoid.R" || nodeName == "body.upperarm.R") return findZone("upperarm_r");
            if (nodeName == "body.forearm.R") return findZone("lowerarm_r");
            if (nodeName == "body.hand.R") return findZone("hand_r") ? findZone("hand_r") : findZone("lowerarm_r");
            if (nodeName == "body.thigh.L") return findZone("thigh_l");
            if (nodeName == "body.shin.L" || nodeName == "body.shoe.L") return findZone("calf_l");
            if (nodeName == "body.thigh.R") return findZone("thigh_r");
            if (nodeName == "body.shin.R" || nodeName == "body.shoe.R") return findZone("calf_r");
            if (nodeName == "body.chest" || nodeName == "body.yoke") return findZone("spine_03");
            if (nodeName == "body.belly") return findZone("spine_01") ? findZone("spine_01") : findZone("spine_03");
            if (nodeName == "body.hips") return findZone("pelvis");
            return 0;
        };

        for (std::size_t i = 0; i < nodes.size(); ++i) {
            const std::string& nName = nodes[i].name;
            if (const auto exact = nameToZone.find(nName); exact != nameToZone.end()) {
                zoneToAnchorNode_[exact->second] = static_cast<int>(i);
            }
            int64_t zoneId = matchZoneForNode(nName);
            int cursor = nodes[i].parent;
            while (zoneId == 0 && cursor >= 0 && static_cast<std::size_t>(cursor) < nodes.size()) {
                zoneId = matchZoneForNode(nodes[static_cast<std::size_t>(cursor)].name);
                cursor = nodes[static_cast<std::size_t>(cursor)].parent;
            }
            if (zoneId > 0) {
                zoneToNodes_[zoneId].push_back(static_cast<int>(i));
            }
        }
    }

    std::shared_ptr<VividModelBundle> bundle_;
    render::AnimClip walkClip_;
    render::AnimClip idleClip_;
    render::BvhWalkStanceLock stanceLock_;
    render::Pose pose_;
    std::vector<render::mat4> nodeWorld_;
    std::vector<render::mat4> facePose_;
    std::vector<render::mat4> drawNodeWorld_;
    std::vector<int> nodeMaterials_;
    std::vector<uint8_t> liveNodeMask_;

    int nodeRoot_ = -1;
    int nodePelvis_ = -1;
    int nodeSpine01_ = -1;
    int nodeSpine02_ = -1;
    int nodeSpine03_ = -1;
    int nodeNeck_ = -1;
    int nodeHead_ = -1;
    int nodeClavicleL_ = -1;
    int nodeUpperArmL_ = -1;
    int nodeLowerArmL_ = -1;
    int nodeClavicleR_ = -1;
    int nodeUpperArmR_ = -1;
    int nodeLowerArmR_ = -1;
    int nodeThighL_ = -1;
    int nodeCalfL_ = -1;
    int nodeFootL_ = -1;
    int nodeThighR_ = -1;
    int nodeCalfR_ = -1;
    int nodeFootR_ = -1;

    vivid::FaceController face_{0.05f};
    vivid::HumanIdleFaceSettings idleFaceCfg_{};

    std::map<int64_t, std::vector<int>> zoneToNodes_;
    std::map<int64_t, std::string> zoneToName_;
    std::map<int64_t, int> zoneToAnchorNode_;
    lib::mechanics::AnatomyBodyState anatomy_;
    std::vector<ActiveStump> stumps_;

    int archetypeIndex_ = 0;
    render::float3 homePos_{};
    render::float3 worldPos_{};
    float yawRad_ = 0.0f;
    float animTime_ = 0.0f;
    float walkTime_ = 0.0f;
    float movingRatio_ = 0.0f;
    float locoBlend_ = 0.0f;
    bool advancingMode_ = false;
    float patrolPhase_ = 0.0f;
    EnemyFallState fallState_ = EnemyFallState::Standing;
    float hopTimer_ = 0.0f;
    float hopSideSign_ = 1.0f;
    float fallProgress_ = 0.0f;
    float staggerTimer_ = 0.0f;
    float staggerSide_ = 0.0f;
    float painTimer_ = 0.0f;
    float bleedDripTimer_ = 0.0f;
    float deathHeadRollSign_ = 1.0f;
    bool hadChestArmor_ = false;
    bool crawling_ = false;
    bool dead_ = false;
    bool disarmed_ = false;
    int32_t lastLocomotionMilli_ = 1000;
    int32_t lastGripLMilli_ = 1000;
    int32_t lastGripRMilli_ = 1000;
};

} // namespace aiverse::demo::anatomy_fps
