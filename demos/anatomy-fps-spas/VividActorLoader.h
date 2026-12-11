#pragma once
// Skinned VividActors loader, 14-zone + 3x sub-chunk mesh slicer, procedural VIVID fallback,
// and CMU MotionBuilder BVH mocap retargeting for the SPAS-12 anatomy demo.

#include "VividEnemyTypes.h"
#include "engine/character/vivid/HumanAppearance.h"
#include "engine/character/vivid/HumanFaceShape.h"
#include "engine/character/vivid/HumanHairFringe.h"
#include "engine/render/BvhWalkRetarget.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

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
//      textures, clothing & skin so shredding a limb or gibbing a torso spawns authentic pieces of THAT actor.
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

                const render::float3 mn = zoneMin[static_cast<std::size_t>(z)];
                const render::float3 mx = zoneMax[static_cast<std::size_t>(z)];
                const float ex = mx.x - mn.x;
                const float ey = mx.y - mn.y;
                const float ez = mx.z - mn.z;
                const int splitAxis = (ey >= ex && ey >= ez) ? 1 : (ex >= ez ? 0 : 2);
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

inline void appendAnatomyDamageMaterials(VividModelBundle& bundle) {
    using namespace render;
    bundle.fleshMaterialIndex = static_cast<int>(bundle.materials.size());
    Material fleshMat;
    fleshMat.name = "anatomy.flesh_exposed";
    fleshMat.baseColor = {0.26f, 0.012f, 0.014f, 1.0f};
    fleshMat.roughness = 0.22f;
    fleshMat.metallic = 0.0f;
    bundle.materials.push_back(fleshMat);

    bundle.boneMaterialIndex = static_cast<int>(bundle.materials.size());
    Material boneMat;
    boneMat.name = "anatomy.bone_exposed";
    boneMat.baseColor = {0.36f, 0.022f, 0.020f, 1.0f};
    boneMat.roughness = 0.28f;
    boneMat.metallic = 0.0f;
    bundle.materials.push_back(boneMat);
}

inline void fixShoeTrouserPokeThrough(render::Model& model) {
    using namespace render;
    if (model.vertices.empty() || model.indices.empty()) return;

    std::vector<uint8_t> isShoeVert(model.vertices.size(), 0u);
    std::vector<uint8_t> isOutfitVert(model.vertices.size(), 0u);
    float shoeMinY = std::numeric_limits<float>::max();
    float shoeMaxY = std::numeric_limits<float>::lowest();
    bool hasShoe = false;
    bool hasOutfit = false;

    for (const auto& mesh : model.meshes) {
        for (const auto& prim : mesh.primitives) {
            if (prim.material < 0 || static_cast<std::size_t>(prim.material) >= model.materials.size()) continue;
            const std::string& mName = model.materials[static_cast<std::size_t>(prim.material)].name;
            const bool isShoe = (mName == "Shoes");
            const bool isOutfit = (mName == "Outfit");
            if (!isShoe && !isOutfit) continue;
            if (prim.firstIndex + prim.indexCount > model.indices.size()) continue;
            for (uint32_t i = 0; i < prim.indexCount; ++i) {
                const uint32_t vi = model.indices[prim.firstIndex + i];
                if (vi >= model.vertices.size()) continue;
                if (isShoe) {
                    isShoeVert[vi] = 1u;
                    shoeMinY = std::min(shoeMinY, model.vertices[vi].pos.y);
                    shoeMaxY = std::max(shoeMaxY, model.vertices[vi].pos.y);
                    hasShoe = true;
                } else {
                    isOutfitVert[vi] = 1u;
                    hasOutfit = true;
                }
            }
        }
    }
    if (!hasShoe || !hasOutfit || (shoeMaxY - shoeMinY) < 0.04f) return;

    const float cuffStartY = shoeMinY + (shoeMaxY - shoeMinY) * 0.50f;
    // Compute ankle centerline (X, Z) per leg side from lower-calf Outfit vertices overlapping the shoe cuff.
    float3 ankleCenter[2]{{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}};
    uint32_t ankleCount[2]{0u, 0u};
    for (std::size_t i = 0; i < model.vertices.size(); ++i) {
        if (!isOutfitVert[i]) continue;
        const float3 p = model.vertices[i].pos;
        if (p.y < cuffStartY - 0.02f || p.y > shoeMaxY + 0.06f) continue;
        const int side = (p.x >= 0.0f) ? 0 : 1;
        ankleCenter[side] += p;
        ++ankleCount[side];
    }
    for (int s = 0; s < 2; ++s) {
        if (ankleCount[s] > 0u) {
            ankleCenter[s] = ankleCenter[s] * (1.0f / static_cast<float>(ankleCount[s]));
        }
    }

    // Gently inset hidden upper shoe-sock/collar vertices tucked inside long trousers so they
    // never poke through the front of the trouser cuff (visible in MakeHuman casualsuit assets).
    const float cuffSpan = std::max(0.02f, shoeMaxY - cuffStartY);
    for (std::size_t i = 0; i < model.vertices.size(); ++i) {
        if (!isShoeVert[i]) continue;
        auto& v = model.vertices[i];
        if (v.pos.y <= cuffStartY) continue;
        const int side = (v.pos.x >= 0.0f) ? 0 : 1;
        if (ankleCount[side] < 16u) continue; // Bare ankle / shorts — leave shoe collar untouched
        const float t = std::clamp((v.pos.y - cuffStartY) / cuffSpan, 0.0f, 1.0f);
        const float dx = v.pos.x - ankleCenter[side].x;
        const float dz = v.pos.z - ankleCenter[side].z;
        const float rad = std::hypot(dx, dz);
        if (rad > 0.015f) {
            const float inset = std::min(rad * 0.22f, 0.015f) * t;
            v.pos.x -= (dx / rad) * inset;
            v.pos.z -= (dz / rad) * inset;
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

        // Prevent hidden upper shoe-lining cuffs from poking through MakeHuman trouser hems.
        fixShoeTrouserPokeThrough(*model);

        // Keep skinned woundable models on dedicated VB/IB so ModelDraw::vertexOverride
        // is guaranteed never to collide with GlobalGeometryPool pages.
        model->batching.autoLod = false;
        model->batching.geometryPoolPolicy = Model::Batching::GeometryPoolPolicy::Dedicated;
        model->batching.allowGeometryPool = false;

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

        // Enable per-vertex alpha cutout + blood tinting on Skin and Outfit materials
        // (clean vertices have COLOR_0 = 0xFFFFFFFF -> fully opaque; wound vertices lower RGB/alpha).
        for (auto& mat : model->materials) {
            if (mat.name == "Skin" || mat.name == "Outfit" || mat.name == "Shoes") {
                mat.alpha = AlphaMode::Mask;
                mat.alphaCutoff = 0.5f;
                mat.vertexColors = true;
                mat.vertexOcclusion = false;
                mat.doubleSided = true;
            }
        }

        // Snapshot CPU vertices and mark Skin/Outfit vertices eligible for localized wound deformation/cutouts
        // BEFORE uploadModel (which may release CPU vertex storage).
        bundle->baseVertices = model->vertices;
        for (auto& v : bundle->baseVertices) {
            v.color = 0xffffffffu;
        }
        bundle->woundableVertexMask.assign(bundle->baseVertices.size(), 0u);
        for (const auto& mesh : model->meshes) {
            for (const auto& prim : mesh.primitives) {
                if (prim.material < 0 || static_cast<std::size_t>(prim.material) >= model->materials.size()) {
                    continue;
                }
                const std::string& mName = model->materials[static_cast<std::size_t>(prim.material)].name;
                if (mName != "Skin" && mName != "Outfit" && mName != "Shoes") {
                    continue;
                }
                if (prim.firstIndex + prim.indexCount <= model->indices.size()) {
                    for (uint32_t i = 0; i < prim.indexCount; ++i) {
                        const uint32_t vi = model->indices[prim.firstIndex + i];
                        if (vi < bundle->woundableVertexMask.size()) {
                            bundle->woundableVertexMask[vi] = 1u;
                        }
                    }
                }
            }
        }
        // Keep base vertex colors strictly white so clean actors look identical to authored VividActors.
        for (auto& v : model->vertices) {
            v.color = 0xffffffffu;
        }

        if (!uploadModel(device, *model)) {
            return nullptr;
        }

        bundle->asset.head = std::move(model);
        bundle->materials = bundle->asset.head->materials;
        appendAnatomyDamageMaterials(*bundle);
        retargetBundleMocap(*bundle, mocapLib, archetypeIndex);
        return bundle;
    } catch (const std::exception& ex) {
        std::cerr << "[anatomy-fps-spas] VividActors load fallback (" << ex.what() << ")\n";
        return nullptr;
    }
}

inline std::shared_ptr<VividModelBundle> buildProceduralVividBundle(
    gfx::Device& device,
    const VividArchetypeSpec& spec,
    const VividMocapLibrary* mocapLib,
    int archetypeIndex) {
    using namespace render;
    vivid::HumanDNA dna = vivid::HumanDNA::preset(spec.dnaPreset);
    dna.id = "enemy_" + std::to_string(archetypeIndex);
    dna.displayName = spec.label;
    dna.seed = static_cast<uint32_t>(101u + archetypeIndex * 53u);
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

    auto bundle = std::make_shared<VividModelBundle>();
    bundle->sourceLabel = "VIVID Procedural";
    bundle->asset = vivid::generateHumanFigure(
        dna, vivid::GroomQuality::High, vivid::HumanMaterialQuality::High, spec.outfit);
    if (!bundle->asset.head) {
        return nullptr;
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
        return nullptr;
    }
    if (bundle->asset.hair && !uploadModel(device, *bundle->asset.hair)) {
        render::releaseModel(device, *bundle->asset.hair);
        bundle->asset.hair.reset();
    }

    bundle->materials = bundle->asset.head->materials;
    appendAnatomyDamageMaterials(*bundle);
    retargetBundleMocap(*bundle, mocapLib, archetypeIndex);
    return bundle;
}

} // namespace aiverse::demo::anatomy_fps
