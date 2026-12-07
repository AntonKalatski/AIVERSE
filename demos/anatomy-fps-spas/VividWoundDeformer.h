#pragma once
// Per-actor localized mesh wound deformer & bone-anchored PBR wound patch renderer.
// Uses AIVERSE's ModelDraw::vertexOverride (immutable Storage vertex buffer) + AlphaMode::Mask
// vertex alpha cutout to carve real holes/cavities and localized blood-soaked cloth/skin halos
// without recoloring whole limbs or floating exterior ribs outside clothing.

#include "VividEnemyTypes.h"
#include "engine/render/ModelVertexStreamOverride.h"
#include "engine/render/Renderer3D.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aiverse::demo::anatomy_fps {

class VividWoundDeformer final {
public:
    static constexpr std::size_t kMaxWoundPatches = 40;

    void reset(gfx::Device* device, const std::shared_ptr<VividModelBundle>& bundle) {
        retireActiveBuffer();
        patches_.clear();
        deformedVertices_.clear();
        dirty_ = false;
        hasDeformation_ = false;
        if (bundle && bundle->isSkinnedActor && !bundle->baseVertices.empty()) {
            deformedVertices_ = bundle->baseVertices;
        }
        if (device) {
            flushRetired(*device, true);
        }
    }

    void shutdown(gfx::Device& device) {
        retireActiveBuffer();
        flushRetired(device, true);
        patches_.clear();
        deformedVertices_.clear();
        dirty_ = false;
        hasDeformation_ = false;
    }

    void tickRetirement(gfx::Device& device) {
        ++frameCounter_;
        flushRetired(device, false);
    }

    void removePatchesForZone(int64_t zoneId) {
        std::erase_if(patches_, [zoneId](const ActiveWoundPatch& p) {
            return p.zoneId == zoneId;
        });
    }

    // Applies a structured library wound record (entry hole/cavity + optional exit wound)
    // onto the actor's bind-space mesh vertices and registers bone-anchored PBR wound patches.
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

        // Map body-local hit point and normal back to bind-pose model space via the anchor bone.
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
            float(wound.localPoint.x.toDouble()),
            float(wound.localPoint.y.toDouble()),
            float(wound.localPoint.z.toDouble())};
        const float3 entryNrmBody{
            float(wound.localNormal.x.toDouble()),
            float(wound.localNormal.y.toDouble()),
            float(wound.localNormal.z.toDouble())};

        float3 entryBind = toBind.transformPoint(entryBody);
        float3 entryNrmBind = normalize(toBind.transformDir(entryNrmBody));
        if (length(entryNrmBind) < 1e-4f) {
            entryNrmBind = {0.0f, 0.0f, 1.0f};
        }

        const float radiusMeters = std::clamp(float(wound.radiusMilli) * 0.001f, 0.011f, 0.085f);
        const float radiusModel = radiusMeters * invScale;
        const float depthModel = std::clamp(float(wound.depthMilli) * 0.00025f, 0.003f, 0.018f) * invScale;
        const bool isArmor = wound.kind == AnatomyWoundKind::ArmorBreach;
        const bool isCavity = !isArmor &&
            (wound.kind == AnatomyWoundKind::Cavity ||
             wound.kind == AnatomyWoundKind::FractureOpening ||
             wound.radiusMilli >= 26);
        const bool carveHole = enableMeshCutouts && isCavity;

        float3 surfPos = entryBind;
        float3 surfNrm = entryNrmBind;
        if (hasSkinnedVerts) {
            findNearestSurfaceVertex(bundle, entryBind, entryNrmBind, 0.22f * invScale, surfPos, surfNrm);
            paintAndDeformMesh(bundle, surfPos, surfNrm, radiusModel, depthModel, carveHole, isArmor);
        }

        ActiveWoundPatch entryPatch;
        entryPatch.woundId = wound.woundId;
        entryPatch.zoneId = wound.zoneId;
        entryPatch.anchorNodeIdx = anchorNodeIdx;
        entryPatch.bindLocalPos = surfPos;
        entryPatch.bindLocalNormal = surfNrm;
        entryPatch.radiusMeters = isCavity ? std::clamp(radiusMeters * 1.15f, 0.024f, 0.072f)
                                           : std::clamp(radiusMeters * 1.35f, 0.016f, 0.036f);
        entryPatch.isExit = false;
        entryPatch.isCavity = carveHole;
        entryPatch.isFracture = wound.kind == AnatomyWoundKind::FractureOpening;
        entryPatch.isArmor = isArmor;
        pushPatch(entryPatch);

        if (enableExitWounds && wound.hasExit && !isArmor) {
            const float3 exitBody{
                float(wound.exitLocalPoint.x.toDouble()),
                float(wound.exitLocalPoint.y.toDouble()),
                float(wound.exitLocalPoint.z.toDouble())};
            float3 exitBind = toBind.transformPoint(exitBody);
            float3 exitNrmBind = entryNrmBind * -1.0f;
            float3 exitSurfPos = exitBind;
            float3 exitSurfNrm = exitNrmBind;
            bool foundBack = false;
            if (hasSkinnedVerts) {
                foundBack = findNearestSurfaceVertex(
                    bundle, exitBind, exitNrmBind, 0.24f * invScale, exitSurfPos, exitSurfNrm);
                if (foundBack && length(exitSurfPos - surfPos) > 0.055f * invScale) {
                    const float exitRadiusModel = radiusModel * 1.28f;
                    paintAndDeformMesh(
                        bundle, exitSurfPos, exitSurfNrm, exitRadiusModel,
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
                exitPatch.radiusMeters = std::clamp(radiusMeters * 1.55f, 0.022f, 0.058f);
                exitPatch.isExit = true;
                exitPatch.isCavity = carveHole;
                pushPatch(exitPatch);
            }
        }
    }

    // Uploads the modified per-actor vertex stream when dirty and attaches it to ModelDraw
    // if the backend supports compute-readable vertex overrides (Vulkan / Metal).
    void attachToModelDraw(gfx::Device& device,
                           const render::Model& model,
                           render::ModelDraw& draw) {
        if (!hasDeformation_ || deformedVertices_.empty()) {
            return;
        }
        if (dirty_) {
            retireActiveBuffer();
            gfx::BufferDesc desc{};
            desc.type = gfx::BufferType::Storage;
            desc.usage = gfx::Usage::Immutable;
            desc.size = deformedVertices_.size() * sizeof(render::ModelVertex);
            desc.data = deformedVertices_.data();
            desc.label = "anatomy_wound_vertex_override";
            activeVb_ = device.createBuffer(desc);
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
                cavDraw.world = orientFromZAxis(wPos - wNrm * 0.002f, wNrm) *
                                mat4::scale({patch.radiusMeters * 1.08f,
                                             patch.radiusMeters * 1.08f,
                                             std::clamp(patch.radiusMeters * 1.15f, 0.020f, 0.060f)});
                renderer.drawModel(cavDraw);

                // For deep torso/chest cavities, reveal fractured ribs recessed INSIDE the cutout,
                // aligned upright along the character's spine axis (never diagonal).
                if (patch.zoneId == 3 && !patch.isExit && overlays.exposedRibsModel) {
                    const float3 spineUp = normalize(skinXf.transformDir({0.0f, 1.0f, 0.0f}));
                    const float3 z = normalize(wNrm);
                    const float3 x = normalize(cross(length(spineUp) > 0.1f ? spineUp : float3{0, 1, 0}, z));
                    const float3 y = cross(z, x);
                    mat4 ribBasis = mat4::identity();
                    ribBasis.m[0] = x.x; ribBasis.m[1] = x.y; ribBasis.m[2] = x.z;
                    ribBasis.m[4] = y.x; ribBasis.m[5] = y.y; ribBasis.m[6] = y.z;
                    ribBasis.m[8] = z.x; ribBasis.m[9] = z.y; ribBasis.m[10] = z.z;
                    const float3 ribPos = wPos - z * 0.014f;
                    ribBasis.m[12] = ribPos.x; ribBasis.m[13] = ribPos.y; ribBasis.m[14] = ribPos.z;

                    ModelDraw ribDraw;
                    ribDraw.model = overlays.exposedRibsModel;
                    const float ribScale = std::clamp(patch.radiusMeters / 0.088f, 0.36f, 0.68f);
                    ribDraw.world = ribBasis * mat4::scale({ribScale, ribScale, ribScale});
                    renderer.drawModel(ribDraw);
                }

                // For fractured limb open wounds, show a small bone splinter recessed inside the opening.
                if (patch.isFracture && patch.zoneId > 4 && overlays.stumpBoneModel) {
                    ModelDraw boneDraw;
                    boneDraw.model = overlays.stumpBoneModel;
                    boneDraw.world = orientFromZAxis(wPos - wNrm * 0.006f, wNrm) *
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
                    holeDraw.world = orientFromZAxis(wPos + wNrm * 0.0035f, wNrm) *
                                     mat4::scale({patch.radiusMeters, patch.radiusMeters, patch.radiusMeters});
                    renderer.drawModel(holeDraw);
                }
            }
        }
    }

    std::size_t patchCount() const noexcept { return patches_.size(); }

private:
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
                                  render::float3 queryPos,
                                  render::float3 preferNormal,
                                  float maxRadius,
                                  render::float3& outPos,
                                  render::float3& outNormal) const noexcept {
        using namespace render;
        const float maxR2 = maxRadius * maxRadius;
        float bestScore = maxR2;
        int bestIdx = -1;
        for (std::size_t i = 0; i < bundle.baseVertices.size(); ++i) {
            if (!bundle.woundableVertexMask[i]) {
                continue;
            }
            const auto& v = bundle.baseVertices[i];
            const float3 d = v.pos - queryPos;
            const float d2 = dot(d, d);
            if (d2 >= maxR2) {
                continue;
            }
            const float facing = dot(v.nrm, preferNormal);
            // Gently favor vertices facing toward the incoming/outgoing surface normal.
            const float score = d2 * (facing >= 0.0f ? 0.65f : 1.55f);
            if (score < bestScore) {
                bestScore = score;
                bestIdx = static_cast<int>(i);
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
                            render::float3 center,
                            render::float3 surfNrm,
                            float radiusModel,
                            float depthModel,
                            bool carveHole,
                            bool isArmor) {
        using namespace render;
        const float stainR = radiusModel * (carveHole ? 2.75f : 2.35f);
        const float stainR2 = stainR * stainR;
        const float holeR = radiusModel * 0.88f;
        const float indentR = radiusModel * 1.55f;
        bool touched = false;

        for (std::size_t i = 0; i < deformedVertices_.size(); ++i) {
            if (!bundle.woundableVertexMask[i]) {
                continue;
            }
            const float3 basePos = bundle.baseVertices[i].pos;
            const float3 delta = basePos - center;
            const float d2 = dot(delta, delta);
            if (d2 >= stainR2) {
                continue;
            }
            // Only affect the matching side of the torso/limb so an entry wound does not bleed through to the back.
            if (dot(bundle.baseVertices[i].nrm, surfNrm) < -0.15f) {
                continue;
            }

            const float dist = std::sqrt(d2);
            auto& v = deformedVertices_[i];

            uint8_t cr = static_cast<uint8_t>(v.color & 0xFFu);
            uint8_t cg = static_cast<uint8_t>((v.color >> 8) & 0xFFu);
            uint8_t cb = static_cast<uint8_t>((v.color >> 16) & 0xFFu);
            uint8_t ca = static_cast<uint8_t>((v.color >> 24) & 0xFFu);

            // Smooth blood-soaked / charred fabric-skin stain around the wound (preserves cloth/skin texture!).
            const float stainT = std::clamp(1.0f - dist / stainR, 0.0f, 1.0f);
            const float s = stainT * stainT;
            const float targetR = isArmor ? 0.32f : 0.44f;
            const float targetG = isArmor ? 0.30f : 0.055f;
            const float targetB = isArmor ? 0.28f : 0.060f;
            const float rMul = 1.0f - s * (1.0f - targetR);
            const float gMul = 1.0f - s * (1.0f - targetG);
            const float bMul = 1.0f - s * (1.0f - targetB);
            cr = static_cast<uint8_t>(std::clamp(float(cr) * rMul, 24.0f, 255.0f));
            cg = static_cast<uint8_t>(std::clamp(float(cg) * gMul, 8.0f, 255.0f));
            cb = static_cast<uint8_t>(std::clamp(float(cb) * bMul, 8.0f, 255.0f));

            // Push wound lip slightly inward along the surface normal for tactile bullet-channel depth.
            if (dist < indentR) {
                const float indT = std::clamp(1.0f - dist / indentR, 0.0f, 1.0f);
                const float push = depthModel * indT * indT;
                const float3 targetPos = basePos - surfNrm * push;
                // Keep the deeper displacement if multiple bullets overlap.
                if (dot(v.pos - basePos, surfNrm) > dot(targetPos - basePos, surfNrm)) {
                    v.pos = targetPos;
                }
            }

            // Real AlphaMode::Mask vertex cutout hole for deep cavities / fractures / large slugs.
            if (carveHole && dist < holeR) {
                ca = 0u;
                cr = 48u;
                cg = 8u;
                cb = 8u;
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

    void retireActiveBuffer() {
        if (activeVb_.valid()) {
            retiredVbs_.push_back({activeVb_, frameCounter_ + 4u});
            activeVb_ = {};
        }
    }

    void flushRetired(gfx::Device& device, bool forceIdle) {
        if (retiredVbs_.empty()) {
            return;
        }
        if (forceIdle) {
            (void)device.waitForResourceIdle();
            for (const auto& [h, readyFrame] : retiredVbs_) {
                (void)readyFrame;
                if (h.valid()) {
                    device.destroyBuffer(h);
                }
            }
            retiredVbs_.clear();
            return;
        }
        std::erase_if(retiredVbs_, [&](const std::pair<gfx::BufferHandle, uint32_t>& entry) {
            if (frameCounter_ >= entry.second) {
                if (entry.first.valid()) {
                    device.destroyBuffer(entry.first);
                }
                return true;
            }
            return false;
        });
    }

    std::vector<render::ModelVertex> deformedVertices_;
    std::vector<ActiveWoundPatch> patches_;
    gfx::BufferHandle activeVb_{};
    std::vector<std::pair<gfx::BufferHandle, uint32_t>> retiredVbs_;
    uint32_t frameCounter_ = 0;
    bool dirty_ = false;
    bool hasDeformation_ = false;
};

} // namespace aiverse::demo::anatomy_fps
