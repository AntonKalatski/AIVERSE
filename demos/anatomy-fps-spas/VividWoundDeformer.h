#pragma once
// Per-actor localized mesh wound deformer & bone-anchored PBR wound patch renderer.
// Uses AIVERSE's ModelDraw::vertexOverride (immutable Storage vertex buffer) + AlphaMode::Mask
// vertex alpha cutout to carve real holes/cavities and localized blood-soaked cloth/skin halos
// without recoloring whole limbs or floating exterior ribs outside clothing.
//
// Wave 1 upgrades:
//   - Canonical GPU-fenced retirement (GpuResourceRetirement + AsyncResourceRetirementQueue)
//     replacing guessed CPU frame-counter delays.
//   - Per-zone vertex bucketing (~10-14x fewer vertex scans per bullet hit) + per-frame upload coalescing.
//   - Strictly upright spine-aligned recessed ribcage placement (zero diagonal tilt on sloped collars).
//   - Higher-contrast entry/exit wound patches readable on dark-navy clothing.

#include "VividEnemyTypes.h"
#include "engine/render/AsyncResourceRetirementQueue.h"
#include "engine/render/GpuResourceRetirement.h"
#include "engine/render/ModelVertexStreamOverride.h"
#include "engine/render/Renderer3D.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

class VividWoundDeformer final {
public:
    static constexpr std::size_t kMaxWoundPatches = 40;

    void reset(gfx::Device* device, const std::shared_ptr<VividModelBundle>& bundle) {
        retireActiveBuffer(device);
        patches_.clear();
        deformedVertices_.clear();
        allWoundableVerts_.clear();
        for (auto& bucket : zoneWoundableVerts_) {
            bucket.clear();
        }
        dirty_ = false;
        hasDeformation_ = false;
        hasCutoutHoles_ = false;
        if (bundle && bundle->isSkinnedActor && !bundle->baseVertices.empty()) {
            deformedVertices_ = bundle->baseVertices;
            buildZoneVertexBuckets(*bundle);
        }
        if (device) {
            flushRetired(*device, true);
        }
    }

    void shutdown(gfx::Device& device) {
        retireActiveBuffer(&device);
        flushRetired(device, true);
        patches_.clear();
        deformedVertices_.clear();
        allWoundableVerts_.clear();
        for (auto& bucket : zoneWoundableVerts_) {
            bucket.clear();
        }
        dirty_ = false;
        hasDeformation_ = false;
        hasCutoutHoles_ = false;
    }

    void tickRetirement(gfx::Device& device) {
        flushRetired(device, false);
    }

    void removePatchesForZone(int64_t zoneId) {
        std::erase_if(patches_, [zoneId](const ActiveWoundPatch& p) {
            return p.zoneId == zoneId;
        });
    }

    // Applies a structured library wound record (entry hole/cavity + optional exit wound)
    // onto the actor's bind-space mesh vertices and registers bone-anchored PBR wound patches.
    // Multiple hits in the same tick coalesce into one GPU upload inside attachToModelDraw().
    void applyWound(const VividModelBundle& bundle,
                    const lib::mechanics::AnatomyWoundRecord& wound,
                    int anchorNodeIdx,
                    const render::mat4& bodyToModel,
                    const std::vector<render::mat4>& nodeWorld,
                    bool enableMeshCutouts,
                    bool enableExitWounds) {
        using namespace render;
        using namespace lib::mechanics;
        if (!bundle.asset.head) {
            return;
        }
        const auto& model = *bundle.asset.head;
        const bool hasSkinnedVerts =
            bundle.isSkinnedActor &&
            !deformedVertices_.empty() &&
            deformedVertices_.size() == bundle.woundableVertexMask.size();

        mat4 toBind = bodyToModel;
        if (anchorNodeIdx >= 0 &&
            static_cast<std::size_t>(anchorNodeIdx) < nodeWorld.size() &&
            static_cast<std::size_t>(anchorNodeIdx) < model.bindWorld.size()) {
            toBind = model.bindWorld[static_cast<std::size_t>(anchorNodeIdx)] *
                     nodeWorld[static_cast<std::size_t>(anchorNodeIdx)].inverse() *
                     bodyToModel;
        }

        const float invScale = bundle.modelScale > 1e-4f ? (1.0f / bundle.modelScale) : 1.0f;
        const float3 entryBody{
            static_cast<float>(wound.localPoint.x.toDouble()),
            static_cast<float>(wound.localPoint.y.toDouble()),
            static_cast<float>(wound.localPoint.z.toDouble())};
        const float3 entryNrmBody{
            static_cast<float>(wound.localNormal.x.toDouble()),
            static_cast<float>(wound.localNormal.y.toDouble()),
            static_cast<float>(wound.localNormal.z.toDouble())};

        const float3 entryBind = toBind.transformPoint(entryBody);
        float3 entryNrmBind = normalize(toBind.transformDir(entryNrmBody));
        if (length(entryNrmBind) < 1e-4f) {
            entryNrmBind = {0.0f, 0.0f, 1.0f};
        }

        const float radiusMeters = std::clamp(static_cast<float>(wound.radiusMilli) * 0.001f, 0.012f, 0.085f);
        const float radiusModel = radiusMeters * invScale;
        const float depthModel = std::clamp(static_cast<float>(wound.depthMilli) * 0.00025f, 0.003f, 0.018f) * invScale;
        const bool isArmor = (wound.kind == AnatomyWoundKind::ArmorBreach);
        const bool isCavity = !isArmor &&
            (wound.kind == AnatomyWoundKind::Cavity ||
             wound.kind == AnatomyWoundKind::FractureOpening ||
             wound.radiusMilli >= 26);
        const bool carveHole = enableMeshCutouts && isCavity;

        const std::vector<uint32_t>& scanBucket = bucketForZone(wound.zoneId);

        float3 surfPos = entryBind;
        float3 surfNrm = entryNrmBind;
        if (hasSkinnedVerts) {
            if (!findNearestSurfaceVertex(bundle, scanBucket, entryBind, entryNrmBind, 0.22f * invScale, surfPos, surfNrm)) {
                (void)findNearestSurfaceVertex(bundle, allWoundableVerts_, entryBind, entryNrmBind, 0.24f * invScale, surfPos, surfNrm);
            }
            paintAndDeformMesh(bundle, scanBucket, surfPos, surfNrm, radiusModel, depthModel, carveHole, isArmor);
        }

        ActiveWoundPatch entryPatch;
        entryPatch.woundId = wound.woundId;
        entryPatch.zoneId = wound.zoneId;
        entryPatch.anchorNodeIdx = anchorNodeIdx;
        entryPatch.bindLocalPos = surfPos;
        entryPatch.bindLocalNormal = surfNrm;
        entryPatch.radiusMeters = isCavity ? std::clamp(radiusMeters * 1.18f, 0.026f, 0.072f)
                                           : std::clamp(radiusMeters * 1.50f, 0.020f, 0.042f);
        entryPatch.isExit = false;
        entryPatch.isCavity = carveHole;
        entryPatch.isFracture = (wound.kind == AnatomyWoundKind::FractureOpening);
        entryPatch.isArmor = isArmor;
        pushPatch(entryPatch);

        if (enableExitWounds && wound.hasExit && !isArmor) {
            const float3 exitBody{
                static_cast<float>(wound.exitLocalPoint.x.toDouble()),
                static_cast<float>(wound.exitLocalPoint.y.toDouble()),
                static_cast<float>(wound.exitLocalPoint.z.toDouble())};
            const float3 exitBind = toBind.transformPoint(exitBody);
            const float3 exitNrmBind = entryNrmBind * -1.0f;
            float3 exitSurfPos = exitBind;
            float3 exitSurfNrm = exitNrmBind;
            bool foundBack = false;
            if (hasSkinnedVerts) {
                foundBack = findNearestSurfaceVertex(
                    bundle, scanBucket, exitBind, exitNrmBind, 0.24f * invScale, exitSurfPos, exitSurfNrm);
                if (!foundBack) {
                    foundBack = findNearestSurfaceVertex(
                        bundle, allWoundableVerts_, exitBind, exitNrmBind, 0.26f * invScale, exitSurfPos, exitSurfNrm);
                }
                if (foundBack && length(exitSurfPos - surfPos) > 0.055f * invScale) {
                    const float exitRadiusModel = radiusModel * 1.28f;
                    paintAndDeformMesh(
                        bundle, scanBucket, exitSurfPos, exitSurfNrm, exitRadiusModel,
                        depthModel * 0.85f, carveHole, false);
                }
            }
            if (!hasSkinnedVerts || (foundBack && length(exitSurfPos - surfPos) > 0.055f * invScale)) {
                ActiveWoundPatch exitPatch;
                exitPatch.woundId = wound.woundId;
                exitPatch.zoneId = wound.zoneId;
                exitPatch.anchorNodeIdx = anchorNodeIdx;
                exitPatch.bindLocalPos = exitSurfPos;
                exitPatch.bindLocalNormal = exitSurfNrm;
                exitPatch.radiusMeters = std::clamp(radiusMeters * 1.62f, 0.024f, 0.060f);
                exitPatch.isExit = true;
                exitPatch.isCavity = carveHole;
                pushPatch(exitPatch);
            }
        }
    }

    // Uploads the modified per-actor vertex stream once per frame when dirty and attaches it
    // to ModelDraw if the backend supports compute-readable vertex overrides (Vulkan / Metal).
    void attachToModelDraw(gfx::Device& device,
                           const render::Model& model,
                           render::ModelDraw& draw) {
        if (!hasDeformation_ || deformedVertices_.empty()) {
            return;
        }
        if (dirty_) {
            retireActiveBuffer(&device);
            gfx::BufferDesc desc{};
            desc.type = gfx::BufferType::Storage;
            desc.usage = gfx::Usage::Immutable;
            desc.size = deformedVertices_.size() * sizeof(render::ModelVertex);
            desc.data = deformedVertices_.data();
            desc.label = "anatomy_wound_vertex_override";
            activeVb_ = device.createBuffer(desc);
            activeVbBytes_ = desc.size;
            dirty_ = false;
        }
        if (activeVb_.valid() &&
            render::modelVertexOverrideGpuReady(
                device, model, activeVb_, static_cast<uint32_t>(deformedVertices_.size()))) {
            draw.vertexOverride = activeVb_;
            draw.vertexOverrideCount = static_cast<uint32_t>(deformedVertices_.size());
        }
    }

    void drawWoundPatches(render::Renderer3D& renderer,
                          const VividModelBundle& bundle,
                          const lib::mechanics::AnatomyBodyState& anatomy,
                          const std::vector<render::mat4>& facePose,
                          const render::mat4& modelWorld,
                          const EnemyOverlayMeshes& overlays) const {
        using namespace render;
        if (patches_.empty() || !bundle.asset.head) {
            return;
        }
        const auto& model = *bundle.asset.head;
        for (const auto& patch : patches_) {
            const auto stIt = anatomy.zones.find(patch.zoneId);
            if (stIt == anatomy.zones.end() || !stIt->second.isAlive()) {
                continue;
            }
            mat4 skinXf = modelWorld;
            if (patch.anchorNodeIdx >= 0 &&
                static_cast<std::size_t>(patch.anchorNodeIdx) < facePose.size() &&
                static_cast<std::size_t>(patch.anchorNodeIdx) < model.bindWorld.size()) {
                skinXf = modelWorld * facePose[static_cast<std::size_t>(patch.anchorNodeIdx)] *
                         model.bindWorld[static_cast<std::size_t>(patch.anchorNodeIdx)].inverse();
            }

            const float3 wPos = skinXf.transformPoint(patch.bindLocalPos);
            float3 wNrm = normalize(skinXf.transformDir(patch.bindLocalNormal));
            if (length(wNrm) < 1e-4f) {
                wNrm = {0.0f, 0.0f, 1.0f};
            }

            if (patch.isCavity && overlays.cavityPlugModel) {
                // Seat concave dark muscle pocket recessed INSIDE the cutout hole.
                ModelDraw cavDraw;
                cavDraw.model = overlays.cavityPlugModel;
                cavDraw.world = orientFromZAxis(wPos - wNrm * 0.004f, wNrm) *
                                mat4::scale({patch.radiusMeters * 1.05f,
                                             patch.radiusMeters * 1.05f,
                                             std::clamp(patch.radiusMeters * 1.15f, 0.022f, 0.058f)});
                renderer.drawModel(cavDraw);

                // For deep torso/chest cavities, seat exposed ribs STRICTLY UPRIGHT along spine_03's
                // vertical axis (flattening z orthogonal to spineUp eliminates diagonal roll on sloped collars!)
                // and recessed deeply inside the cavity so ribs never float outside clothing.
                if (patch.zoneId == 3 && !patch.isExit && overlays.exposedRibsModel) {
                    const float3 rawUp = normalize(skinXf.transformDir({0.0f, 1.0f, 0.0f}));
                    const float3 safeUp = length(rawUp) > 0.1f ? rawUp : float3{0.0f, 1.0f, 0.0f};
                    float3 zFlat = wNrm - safeUp * dot(wNrm, safeUp);
                    if (length(zFlat) < 0.18f) {
                        const float3 torsoFwd = skinXf.transformDir({0.0f, 0.0f, 1.0f});
                        zFlat = torsoFwd - safeUp * dot(torsoFwd, safeUp);
                    }
                    const float3 z = normalize(length(zFlat) > 0.1f ? zFlat : float3{0.0f, 0.0f, 1.0f});
                    const float3 x = normalize(cross(safeUp, z));
                    const float3 y = cross(z, x); // Strictly aligned with spineUp (zero sideways roll!)

                    mat4 ribBasis = mat4::identity();
                    ribBasis.m[0] = x.x; ribBasis.m[1] = x.y; ribBasis.m[2] = x.z;
                    ribBasis.m[4] = y.x; ribBasis.m[5] = y.y; ribBasis.m[6] = y.z;
                    ribBasis.m[8] = z.x; ribBasis.m[9] = z.y; ribBasis.m[10] = z.z;
                    const float3 ribPos = wPos - z * 0.008f;
                    ribBasis.m[12] = ribPos.x; ribBasis.m[13] = ribPos.y; ribBasis.m[14] = ribPos.z;

                    ModelDraw ribDraw;
                    ribDraw.model = overlays.exposedRibsModel;
                    const float ribScale = std::clamp(patch.radiusMeters / 0.095f, 0.34f, 0.62f);
                    ribDraw.world = ribBasis * mat4::scale({ribScale, ribScale, ribScale});
                    renderer.drawModel(ribDraw);
                }

                // For fractured limb open wounds, show a small bone splinter recessed inside the opening.
                if (patch.isFracture && patch.zoneId > 4 && overlays.stumpBoneModel) {
                    ModelDraw boneDraw;
                    boneDraw.model = overlays.stumpBoneModel;
                    boneDraw.world = orientFromZAxis(wPos - wNrm * 0.007f, wNrm) *
                                     mat4::rotateX(1.18f) *
                                     mat4::scale({0.011f, 0.042f, 0.011f});
                    renderer.drawModel(boneDraw);
                }
            } else {
                const Model* decal = patch.isExit
                    ? (overlays.exitWoundModel ? overlays.exitWoundModel : overlays.bulletHoleModel)
                    : overlays.bulletHoleModel;
                if (decal) {
                    ModelDraw holeDraw;
                    holeDraw.model = decal;
                    holeDraw.world = orientFromZAxis(wPos + wNrm * 0.0045f, wNrm) *
                                     mat4::scale({patch.radiusMeters, patch.radiusMeters, patch.radiusMeters});
                    renderer.drawModel(holeDraw);
                }
            }
        }
    }

    std::size_t patchCount() const noexcept { return patches_.size(); }
    bool hasCutoutHoles() const noexcept { return hasCutoutHoles_; }

private:
    static int64_t mapJointNameToZoneId(const std::string& rawName) {
        std::string s;
        s.reserve(rawName.size());
        for (unsigned char c : rawName) s.push_back(static_cast<char>(std::tolower(c)));
        if (s == "pelvis" || s == "hips" || s == "root") return 1;
        if (s == "spine_01" || s == "spine_02" || s == "spine" || s == "spine1") return 2;
        if (s == "spine_03" || s == "spine_04" || s == "spine_05" || s == "spine2" ||
            s == "chest" || s == "clavicle_l" || s == "clavicle_r") return 3;
        if (s == "head" || s == "neck_01" || s == "neck_02" || s == "neck" || s == "jaw") return 4;
        if (s == "upperarm_l" || s == "leftarm") return 5;
        if (s == "lowerarm_l" || s == "leftforearm") return 6;
        if (s == "hand_l" || s == "lefthand" || s.find("hand_l") != std::string::npos) return 7;
        if (s == "upperarm_r" || s == "rightarm") return 8;
        if (s == "lowerarm_r" || s == "rightforearm") return 9;
        if (s == "hand_r" || s == "righthand" || s.find("hand_r") != std::string::npos) return 10;
        if (s == "thigh_l" || s == "leftupleg") return 11;
        if (s == "calf_l" || s == "foot_l" || s == "leftleg" || s == "leftfoot") return 12;
        if (s == "thigh_r" || s == "rightupleg") return 13;
        if (s == "calf_r" || s == "foot_r" || s == "rightleg" || s == "rightfoot") return 14;
        return 0;
    }

    void buildZoneVertexBuckets(const VividModelBundle& bundle) {
        allWoundableVerts_.clear();
        for (auto& b : zoneWoundableVerts_) b.clear();
        if (!bundle.asset.head) return;

        const auto& model = *bundle.asset.head;
        std::vector<int64_t> jointToZone;
        if (!model.skins.empty()) {
            const auto& skin = model.skins[0];
            jointToZone.assign(skin.joints.size(), 1);
            for (std::size_t j = 0; j < skin.joints.size(); ++j) {
                int64_t z = 0;
                int cur = skin.joints[j];
                while (z == 0 && cur >= 0 && static_cast<std::size_t>(cur) < model.nodes.size()) {
                    z = mapJointNameToZoneId(model.nodes[static_cast<std::size_t>(cur)].name);
                    cur = model.nodes[static_cast<std::size_t>(cur)].parent;
                }
                jointToZone[j] = (z >= 1 && z <= 14) ? z : 1;
            }
        }

        const std::size_t nVerts = std::min(bundle.baseVertices.size(), bundle.woundableVertexMask.size());
        allWoundableVerts_.reserve(nVerts / 2u + 1u);
        for (std::size_t i = 0; i < nVerts; ++i) {
            if (!bundle.woundableVertexMask[i]) continue;
            const uint32_t vi = static_cast<uint32_t>(i);
            allWoundableVerts_.push_back(vi);

            const auto& v = bundle.baseVertices[i];
            std::array<bool, 15> added{};
            bool anyAssigned = false;
            for (int k = 0; k < 4; ++k) {
                if (v.weights[k] == 0u) continue;
                const uint32_t jIdx = v.joints[k];
                const int64_t zid = (jIdx < jointToZone.size()) ? jointToZone[jIdx] : 0;
                if (zid >= 1 && zid <= 14 && !added[static_cast<std::size_t>(zid)]) {
                    zoneWoundableVerts_[static_cast<std::size_t>(zid)].push_back(vi);
                    added[static_cast<std::size_t>(zid)] = true;
                    anyAssigned = true;
                }
            }
            // Share torso-seam vertices across spine_01/02 (2) and spine_03 (3) so cavity borders stay continuous.
            if (added[2] && !added[3]) zoneWoundableVerts_[3].push_back(vi);
            else if (added[3] && !added[2]) zoneWoundableVerts_[2].push_back(vi);
            if (!anyAssigned) {
                zoneWoundableVerts_[3].push_back(vi);
            }
        }
    }

    const std::vector<uint32_t>& bucketForZone(int64_t zoneId) const noexcept {
        if (zoneId >= 1 && zoneId <= 14) {
            const auto& b = zoneWoundableVerts_[static_cast<std::size_t>(zoneId)];
            if (!b.empty()) return b;
        }
        return allWoundableVerts_;
    }

    static render::mat4 orientFromZAxis(render::float3 pos, render::float3 zAxis) noexcept {
        using namespace render;
        const float3 z = normalize(zAxis);
        const float3 upRef = std::abs(z.y) < 0.92f ? float3{0.0f, 1.0f, 0.0f} : float3{1.0f, 0.0f, 0.0f};
        const float3 x = normalize(cross(upRef, z));
        const float3 y = cross(z, x);
        mat4 m = mat4::identity();
        m.m[0] = x.x; m.m[1] = x.y; m.m[2] = x.z;  m.m[3] = 0.0f;
        m.m[4] = y.x; m.m[5] = y.y; m.m[6] = y.z;  m.m[7] = 0.0f;
        m.m[8] = z.x; m.m[9] = z.y; m.m[10] = z.z; m.m[11] = 0.0f;
        m.m[12] = pos.x; m.m[13] = pos.y; m.m[14] = pos.z; m.m[15] = 1.0f;
        return m;
    }

    bool findNearestSurfaceVertex(const VividModelBundle& bundle,
                                  const std::vector<uint32_t>& candidates,
                                  render::float3 queryPos,
                                  render::float3 preferNormal,
                                  float maxRadius,
                                  render::float3& outPos,
                                  render::float3& outNormal) const noexcept {
        using namespace render;
        const float maxR2 = maxRadius * maxRadius;
        float bestScore = maxR2;
        int bestIdx = -1;
        for (uint32_t vi : candidates) {
            const auto& v = bundle.baseVertices[vi];
            const float3 d = v.pos - queryPos;
            const float d2 = dot(d, d);
            if (d2 >= maxR2) {
                continue;
            }
            const float facing = dot(v.nrm, preferNormal);
            const float score = d2 * (facing >= 0.0f ? 0.65f : 1.55f);
            if (score < bestScore) {
                bestScore = score;
                bestIdx = static_cast<int>(vi);
            }
        }
        if (bestIdx >= 0) {
            outPos = bundle.baseVertices[static_cast<std::size_t>(bestIdx)].pos;
            const float3 n = bundle.baseVertices[static_cast<std::size_t>(bestIdx)].nrm;
            outNormal = length(n) > 1e-4f ? normalize(n) : preferNormal;
            return true;
        }
        return false;
    }

    void paintAndDeformMesh(const VividModelBundle& bundle,
                            const std::vector<uint32_t>& candidates,
                            render::float3 center,
                            render::float3 surfNrm,
                            float radiusModel,
                            float depthModel,
                            bool carveHole,
                            bool isArmor) {
        using namespace render;
        const float stainR = radiusModel * (carveHole ? 2.75f : 2.40f);
        const float stainR2 = stainR * stainR;
        const float holeR = radiusModel * 0.92f;
        const float indentR = radiusModel * 1.55f;
        bool touched = false;

        for (uint32_t vi : candidates) {
            const float3 basePos = bundle.baseVertices[vi].pos;
            const float3 delta = basePos - center;
            const float d2 = dot(delta, delta);
            if (d2 >= stainR2) {
                continue;
            }
            if (dot(bundle.baseVertices[vi].nrm, surfNrm) < -0.15f) {
                continue;
            }

            const float dist = std::sqrt(d2);
            auto& v = deformedVertices_[vi];

            uint8_t cr = static_cast<uint8_t>(v.color & 0xFFu);
            uint8_t cg = static_cast<uint8_t>((v.color >> 8) & 0xFFu);
            uint8_t cb = static_cast<uint8_t>((v.color >> 16) & 0xFFu);
            uint8_t ca = static_cast<uint8_t>((v.color >> 24) & 0xFFu);

            const float stainT = std::clamp(1.0f - dist / stainR, 0.0f, 1.0f);
            const float s = stainT * stainT;
            const float targetR = isArmor ? 0.36f : 0.62f;
            const float targetG = isArmor ? 0.34f : 0.075f;
            const float targetB = isArmor ? 0.32f : 0.080f;
            const float rMul = 1.0f - s * (1.0f - targetR);
            const float gMul = 1.0f - s * (1.0f - targetG);
            const float bMul = 1.0f - s * (1.0f - targetB);
            cr = static_cast<uint8_t>(std::clamp(static_cast<float>(cr) * rMul, 32.0f, 255.0f));
            cg = static_cast<uint8_t>(std::clamp(static_cast<float>(cg) * gMul, 10.0f, 255.0f));
            cb = static_cast<uint8_t>(std::clamp(static_cast<float>(cb) * bMul, 10.0f, 255.0f));

            if (dist < indentR) {
                const float indT = std::clamp(1.0f - dist / indentR, 0.0f, 1.0f);
                const float push = depthModel * indT * indT;
                const float3 targetPos = basePos - surfNrm * push;
                if (dot(v.pos - basePos, surfNrm) > dot(targetPos - basePos, surfNrm)) {
                    v.pos = targetPos;
                }
            }

            if (carveHole && dist < holeR) {
                ca = 0u;
                cr = 62u;
                cg = 10u;
                cb = 10u;
                hasCutoutHoles_ = true;
            }

            v.color = rgba(cr, cg, cb, ca);
            touched = true;
        }

        if (touched) {
            dirty_ = true;
            hasDeformation_ = true;
        }
    }

    void pushPatch(const ActiveWoundPatch& patch) {
        patches_.push_back(patch);
        if (patches_.size() > kMaxWoundPatches) {
            patches_.erase(patches_.begin());
        }
    }

    void retireActiveBuffer(gfx::Device* device) {
        if (!activeVb_.valid()) {
            return;
        }
        if (device && device->gpuSubmissionFence() != 0u) {
            fencedRetirement_.retire(*device, activeVb_, activeVbBytes_);
        } else {
            gfx::BufferHandle moved = activeVb_;
            activeVb_ = {};
            fallbackRetirement_.enqueueFrom(moved);
        }
        activeVbBytes_ = 0u;
    }

    void flushRetired(gfx::Device& device, bool forceIdle) {
        if (!device.gpuHealthy()) {
            fencedRetirement_.abandonDevice(device);
            return;
        }
        if (forceIdle) {
            const bool idleOk = device.waitForResourceIdle();
            if (idleOk) {
                (void)fencedRetirement_.drainAfterGpuIdle(device);
            } else {
                fencedRetirement_.abandonDevice(device);
            }
            (void)fallbackRetirement_.drain(
                [&]() -> bool { return idleOk; },
                [&](uint64_t tok) { device.abandonRetirementTokenAfterIdle(tok); },
                [&](gfx::BufferHandle& h) {
                    if (h.valid()) {
                        device.destroyBuffer(h);
                        h = {};
                    }
                });
            return;
        }
        (void)fencedRetirement_.collect(device);
        (void)fallbackRetirement_.collect(
            [&]() -> uint64_t { return device.beginResourceRetirement(); },
            [&](uint64_t tok) -> bool { return device.resourceRetirementComplete(tok); },
            [&](uint64_t tok) { device.endResourceRetirement(tok); },
            [&]() -> bool { return device.waitForResourceIdle(); },
            [&](gfx::BufferHandle& h) {
                if (h.valid()) {
                    device.destroyBuffer(h);
                    h = {};
                }
            },
            [&](uint64_t tok) -> bool {
                return device.resourceRetirementStatus(tok) == gfx::ResourceRetirementStatus::Failed;
            });
    }

    std::vector<render::ModelVertex> deformedVertices_;
    std::vector<uint32_t> allWoundableVerts_;
    std::array<std::vector<uint32_t>, 15> zoneWoundableVerts_{};
    std::vector<ActiveWoundPatch> patches_;
    gfx::BufferHandle activeVb_{};
    uint64_t activeVbBytes_ = 0u;
    render::GpuResourceRetirement fencedRetirement_;
    render::AsyncResourceRetirementQueue<gfx::BufferHandle> fallbackRetirement_;
    bool dirty_ = false;
    bool hasDeformation_ = false;
    bool hasCutoutHoles_ = false;
};

} // namespace aiverse::demo::anatomy_fps
