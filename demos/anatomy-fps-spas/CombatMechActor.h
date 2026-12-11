#pragma once
// Combat Mech IRangeTarget actor composing:
//   - ArchetypeRigBuilders::buildCombatMech (6-zone PBR rig + detachable outer armor shells)
//   - MechPoseController + ArticulatedRagdoll + ActorHitboxSync (6-DOF OBB boxes, hydraulic limp, Box3D topple)
//   - Voronoi metal armor plate shatter via lib_mesh_fracture + FractureMeshAdapter + SchismPhysicsWorld
//   - Charred armor holes, glowing sheared-conduit stumps, sparks, dark oil puddles, and reactor core flare.

#include "ActorHitboxSync.h"
#include "ArchetypeRigBuilders.h"
#include "FractureMeshAdapter.h"
#include "IRangeTarget.h"
#include "MechPoseController.h"
#include "OrganicGoreMeshes.h"
#include "VividGoreSpawner.h"
#include "engine/geometry/fracture/MeshFracture.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct MechOutcomeSummary {
    bool anyFracture = false;
    bool anyCleanSever = false;
    bool anyGib = false;
    bool anyArmorBroken = false;
    bool hitArmorOnly = false;
    bool becameFatal = false;
    render::float3 mainImpactWorld{};
};

class CombatMechActor final : public IRangeTarget {
public:
    bool init(gfx::Device& device,
              const SchismMaterialBank& bank,
              const lib::mechanics::AnatomyProfileDef& profile,
              render::float3 startPos,
              float startYawRad,
              uint64_t seed,
              uint64_t id) {
        id_ = id;
        profile_ = profile;
        homePos_ = startPos;
        worldPos_ = startPos;
        yawRad_ = startYawRad;

        rigBundle_ = ArchetypeRigBuilders::buildCombatMech(device, bank);
        if (!rigBundle_.model) {
            return false;
        }
        materials_ = rigBundle_.model->materials;
        render::bindPose(*rigBundle_.model, pose_);
        liveNodeMask_.assign(rigBundle_.model->nodes.size(), 1u);

        poseCtrl_.init(*rigBundle_.model, profile_);
        hitboxSync_.bind(profile_, *rigBundle_.model, rigBundle_.zoneAnchorNode);

        resetTarget(seed, &device);
        return true;
    }

    RangeTargetKind targetKind() const noexcept override { return RangeTargetKind::CombatMech; }
    uint64_t targetId() const noexcept override { return id_; }

    render::float3 worldPos() const noexcept override {
        return poseCtrl_.isRagdollActive() ? poseCtrl_.ragdoll().rootWorldPos(worldPos_) : worldPos_;
    }

    render::mat4 bodyFrameMatrix() const noexcept override {
        return render::mat4::translate(worldPos_) * render::mat4::rotateY(yawRad_);
    }

    render::mat4 inverseBodyFrameMatrix() const noexcept override {
        return render::mat4::rotateY(-yawRad_) *
               render::mat4::translate({-worldPos_.x, -worldPos_.y, -worldPos_.z});
    }

    const lib::mechanics::AnatomyProfileDef* anatomyProfile() const noexcept override { return &profile_; }
    const lib::mechanics::AnatomyProfileDef* cachedPosedProfile() const noexcept override {
        return &hitboxSync_.posedProfile();
    }
    lib::mechanics::AnatomyBodyState* anatomyState() noexcept override { return &anatomy_; }
    const lib::mechanics::AnatomyBodyState* anatomyState() const noexcept override { return &anatomy_; }
    const ActorHitboxSync& hitboxSync() const noexcept { return hitboxSync_; }

    bool isObliterated() const noexcept override {
        for (const auto& [zid, zs] : anatomy_.zones) {
            (void)zid;
            if (zs.isAlive()) return false;
        }
        return !anatomy_.zones.empty();
    }

    bool isDead() const noexcept override { return dead_; }
    bool isRagdollActive() const noexcept override { return poseCtrl_.isRagdollActive(); }
    bool isToppling() const noexcept { return poseCtrl_.isToppling(); }
    std::size_t detachedPartCount() const noexcept { return detachedParts_.size(); }
    std::size_t armorPlateShardCount() const noexcept { return armorShardBodies_.size(); }

    RangeTargetHudStatus hudStatus() const override {
        RangeTargetHudStatus st;
        st.kind = RangeTargetKind::CombatMech;
        st.displayName = "Combat Mech (Mk-IV)";
        st.stateTag = isObliterated() ? "WRECKED"
            : (dead_ ? (isRagdollActive() ? "DESTROYED/TOPPL" : "DESTROYED")
                : (isRagdollActive() ? "TOPPLED"
                    : (poseCtrl_.speedMultiplier() < 0.9f ? "LIMPING" : "OPERATIONAL")));
        st.woundOrShardCount = armorHoles_.size() + detachedParts_.size();
        st.locomotionMilli = static_cast<int32_t>(std::round(poseCtrl_.speedMultiplier() * 1000.0f));
        int32_t intactLegs = 0;
        if (anatomy_.zones.contains(5) && anatomy_.zones.at(5).isAlive()) ++intactLegs;
        if (anatomy_.zones.contains(6) && anatomy_.zones.at(6).isAlive()) ++intactLegs;
        st.supportActive = intactLegs;
        st.supportTotal = 2;
        st.isRagdoll = isRagdollActive();
        st.isDead = dead_;
        return st;
    }

    render::float3 animatedZoneCenterWorld(int64_t zoneId) const override {
        return hitboxSync_.zoneCenterWorld(zoneId, bodyFrameMatrix(), {0.0f, 1.8f, 0.0f});
    }

    void resetTarget(uint64_t seed, gfx::Device* device) override {
        (void)device;
        auto st = lib::mechanics::makeAnatomyBodyState(profile_, seed);
        if (st) {
            anatomy_ = *st;
        }
        worldPos_ = homePos_;
        dead_ = false;
        reactorFlare_ = 0.0f;
        patrolPhase_ = static_cast<float>(seed % 37u) * 0.19f;
        armorBrokenZones_.clear();
        stumps_.clear();
        armorHoles_.clear();
        clearDetachedVisuals(nullptr, nullptr);
        poseCtrl_.reset();
        if (rigBundle_.model) {
            materials_ = rigBundle_.model->materials;
            render::bindPose(*rigBundle_.model, pose_);
            render::worldMatrices(*rigBundle_.model, pose_, liveNodeWorld_);
            hitboxSync_.syncFromLivePose(render::mat4::identity(), liveNodeWorld_);
            rebuildNodeMask();
        }
    }

    void clearDetachedVisuals(SchismPhysicsWorld* physWorld,
                              SchismGpuRetirementManager* retireMgr,
                              gfx::Device* device = nullptr,
                              render::Renderer3D* renderer = nullptr) {
        if (physWorld) {
            for (const auto& dp : detachedParts_) {
                (void)physWorld->destroyDynamicShard(dp.shardId);
            }
            for (const auto& sb : armorShardBodies_) {
                (void)physWorld->destroyDynamicShard(sb.shardId);
            }
        }
        detachedParts_.clear();
        armorShardBodies_.clear();
        if (retireMgr && device) {
            for (auto& pm : armorShardModels_) {
                retireMgr->untrackLiveFracture(pm.gpuBytes);
                retireMgr->retireModel(*device, renderer, std::move(pm.model), pm.gpuBytes);
            }
        }
        armorShardModels_.clear();
    }

    MechOutcomeSummary applyAnatomyOutcome(const lib::mechanics::AnatomyStepResult& result,
                                           gfx::Device& device,
                                           const SchismMaterialBank& bank,
                                           SchismPhysicsWorld* physWorld,
                                           SchismGpuRetirementManager* retireMgr,
                                           const SofArenaLevel& level,
                                           ProjectedSplatterBuffer& splatters,
                                           Random& rng) {
        using namespace lib::mechanics;
        using namespace render;

        MechOutcomeSummary out;
        const mat4 bodyW = bodyFrameMatrix();
        out.mainImpactWorld = bodyW.transformPoint({0.0f, 1.8f, 0.0f});

        if (result.fatal || anatomy_.dead) {
            if (!dead_) out.becameFatal = true;
            dead_ = true;
        }
        if (!result.fractures.empty()) out.anyFracture = true;

        std::vector<MechDetachedPartBody> newlyDetached;
        if (rigBundle_.model) {
            poseCtrl_.applyAnatomyOutcome(
                profile_, anatomy_, result, physWorld, *rigBundle_.model,
                bodyW, bodyW, liveNodeWorld_, &newlyDetached);
        }

        for (const auto& nb : newlyDetached) {
            DetachedVisual dv;
            dv.zoneId = nb.zoneId;
            dv.shardId = nb.shardId;
            if (const auto rIt = rigBundle_.zoneRenderNodes.find(nb.zoneId);
                rIt != rigBundle_.zoneRenderNodes.end()) {
                dv.nodeMask.assign(rigBundle_.model->nodes.size(), 0u);
                for (int ni : rIt->second) {
                    if (ni >= 0 && static_cast<std::size_t>(ni) < dv.nodeMask.size()) {
                        dv.nodeMask[static_cast<std::size_t>(ni)] = 1u;
                    }
                }
            }
            if (const auto aIt = rigBundle_.zoneAnchorNode.find(nb.zoneId);
                aIt != rigBundle_.zoneAnchorNode.end() &&
                aIt->second >= 0 &&
                static_cast<std::size_t>(aIt->second) < liveNodeWorld_.size()) {
                dv.invAnchorBind = liveNodeWorld_[static_cast<std::size_t>(aIt->second)].inverse();
            }
            dv.frozenNodeWorld = liveNodeWorld_;
            detachedParts_.push_back(std::move(dv));
        }

        for (const auto& frag : result.severedFragments) {
            if (frag.isGib) out.anyGib = true;
            else out.anyCleanSever = true;
            out.mainImpactWorld = bodyW.transformPoint({
                static_cast<float>(frag.localOrigin.x.toDouble()),
                static_cast<float>(frag.localOrigin.y.toDouble()),
                static_cast<float>(frag.localOrigin.z.toDouble())
            });
            splatters.projectExitSplatter(
                level, out.mainImpactWorld, {0.0f, -1.0f, 0.0f},
                TargetVisualStyle::MechOilSparks, rng, 2, 0u);
        }

        // Check if any zone's outer Armor layer just broke -> shatter outer armor shell into Voronoi plates!
        for (const auto& [zid, zdef] : profile_.zones) {
            if (armorBrokenZones_.contains(zid)) continue;
            const auto stIt = anatomy_.zones.find(zid);
            if (stIt == anatomy_.zones.end()) continue;
            if (!zdef.layers.empty() && zdef.layers[0].kind == AnatomyLayerKind::Armor &&
                !stIt->second.layerIntegrity.empty() && stIt->second.layerIntegrity[0] <= 0) {
                armorBrokenZones_.insert(zid);
                out.anyArmorBroken = true;
                spawnArmorPlateShatter(zid, device, bank, physWorld, retireMgr, rng);
            }
        }

        // Track sheared-conduit stumps & charred armor holes.
        for (const auto& st : result.stumpCaps) {
            int anchor = -1;
            if (const auto aIt = rigBundle_.zoneAnchorNode.find(st.parentZoneId);
                aIt != rigBundle_.zoneAnchorNode.end()) {
                anchor = aIt->second;
            }
            stumps_.push_back({
                st.parentZoneId,
                anchor,
                {static_cast<float>(st.localPoint.x.toDouble()),
                 static_cast<float>(st.localPoint.y.toDouble()),
                 static_cast<float>(st.localPoint.z.toDouble())},
                st.detachedZoneId >= 5 ? 0.16f : 0.13f
            });
        }

        bool sawAnyCue = false;
        bool allArmor = true;
        for (const auto& cue : result.surfaceCues) {
            sawAnyCue = true;
            const float3 hitLocal{
                static_cast<float>(cue.localPoint.x.toDouble()),
                static_cast<float>(cue.localPoint.y.toDouble()),
                static_cast<float>(cue.localPoint.z.toDouble())
            };
            const float3 nrmLocal = normalize({
                static_cast<float>(cue.normal.x.toDouble()),
                static_cast<float>(cue.normal.y.toDouble()),
                static_cast<float>(cue.normal.z.toDouble())
            });
            out.mainImpactWorld = bodyW.transformPoint(hitLocal);
            if (cue.exposedKind != AnatomyLayerKind::Armor) {
                allArmor = false;
                splatters.projectExitSplatter(
                    level, out.mainImpactWorld, bodyW.transformDir(nrmLocal * -1.0f),
                    TargetVisualStyle::MechOilSparks, rng, 1, 0u);
            }
            int anchor = rigBundle_.zoneAnchorNode.contains(cue.zoneId)
                ? rigBundle_.zoneAnchorNode.at(cue.zoneId) : -1;
            if (anchor >= 0 && static_cast<std::size_t>(anchor) < liveNodeWorld_.size() &&
                armorHoles_.size() < 28u) {
                const mat4 invNode = liveNodeWorld_[static_cast<std::size_t>(anchor)].inverse();
                armorHoles_.push_back({
                    cue.zoneId, anchor,
                    invNode.transformPoint(hitLocal),
                    normalize(invNode.transformDir(nrmLocal))
                });
            }
        }
        out.hitArmorOnly = sawAnyCue && allArmor && !out.anyFracture &&
                           !out.anyCleanSever && !out.anyGib && !out.anyArmorBroken;

        // Ramp reactor core emissive from cool cyan -> overheated orange-red as reactor takes damage.
        if (const auto rIt = anatomy_.zones.find(2); rIt != anatomy_.zones.end() &&
            rigBundle_.reactorMaterialIndex >= 0 &&
            static_cast<std::size_t>(rigBundle_.reactorMaterialIndex) < materials_.size()) {
            int32_t cur = 0;
            for (int32_t v : rIt->second.layerIntegrity) cur += v;
            const float dmg = 1.0f - std::clamp(static_cast<float>(cur) / 1900.0f, 0.0f, 1.0f);
            reactorFlare_ = dmg;
            auto& mat = materials_[static_cast<std::size_t>(rigBundle_.reactorMaterialIndex)];
            mat.emissive = {
                0.08f + dmg * 0.92f,
                0.78f - dmg * 0.42f,
                1.00f - dmg * 0.90f
            };
            mat.emissiveStrength = 2.6f + dmg * 4.2f;
        }

        rebuildNodeMask();
        return out;
    }

    RangePlaneSliceResult applyPlaneSlice(const SlicerPlaneQuery& query,
                                          gfx::Device& device,
                                          Random& visualRng) override {
        (void)device;
        (void)visualRng;
        RangePlaneSliceResult res;
        if (isObliterated()) return res;
        const auto hits = hitboxSync_.resolveRayHits(
            anatomy_, inverseBodyFrameMatrix(),
            query.origin, query.origin + query.aimDir * query.maxRangeMeters,
            lib::mechanics::AnatomyDamageType::Slash, 2400, 1u, 100, 1600);
        if (!hits || hits->empty()) return res;
        res.hit = true;
        res.sliced = true;
        res.impactWorld = worldPointFromBodyLocal({
            static_cast<float>(hits->front().localPoint.x.toDouble()),
            static_cast<float>(hits->front().localPoint.y.toDouble()),
            static_cast<float>(hits->front().localPoint.z.toDouble())
        });
        res.summary = "Plasma slice cut Combat Mech zone";
        return res;
    }

    template <typename SlideFn>
    void update(float dt,
                const render::float3& playerPos,
                EnemyBehaviorMode behavior,
                SchismPhysicsWorld* physWorld,
                SlideFn&& slideOnYard) {
        if (!rigBundle_.model) return;

        float moveRatio = 0.0f;
        if (!dead_ && !poseCtrl_.isToppling()) {
            const float speed = 1.35f * poseCtrl_.speedMultiplier();
            auto steerYaw = [&](float dx, float dz, float rate) {
                const float targetYaw = std::atan2(dx, dz);
                float diff = targetYaw - yawRad_;
                while (diff > 3.14159265f) diff -= 6.2831853f;
                while (diff < -3.14159265f) diff += 6.2831853f;
                yawRad_ += diff * std::min(1.0f, dt * rate);
            };
            if (behavior == EnemyBehaviorMode::StandTarget) {
                const render::float3 toP = playerPos - worldPos_;
                if (std::hypot(toP.x, toP.z) > 0.1f) steerYaw(toP.x, toP.z, 2.8f);
            } else if (behavior == EnemyBehaviorMode::PatrolYard && speed > 0.1f) {
                patrolPhase_ += dt * 0.42f * poseCtrl_.speedMultiplier();
                const render::float3 tgt{
                    homePos_.x + std::sin(patrolPhase_) * 2.2f,
                    0.0f,
                    homePos_.z + std::cos(patrolPhase_ * 0.7f) * 1.4f
                };
                const render::float3 d = tgt - worldPos_;
                const float dist = std::hypot(d.x, d.z);
                if (dist > 0.12f) {
                    steerYaw(d.x, d.z, 2.5f);
                    worldPos_.x += (d.x / dist) * speed * dt;
                    worldPos_.z += (d.z / dist) * speed * dt;
                    worldPos_ = slideOnYard(worldPos_, 0.95f);
                    moveRatio = 1.0f;
                }
            } else if (behavior == EnemyBehaviorMode::AdvanceToPlayer && speed > 0.1f) {
                const render::float3 toP = playerPos - worldPos_;
                const float dist = std::hypot(toP.x, toP.z);
                if (dist > 0.1f) steerYaw(toP.x, toP.z, 3.0f);
                if (dist > 3.2f) {
                    worldPos_.x += (toP.x / dist) * speed * dt;
                    worldPos_.z += (toP.z / dist) * speed * dt;
                    worldPos_ = slideOnYard(worldPos_, 0.95f);
                    moveRatio = 1.0f;
                }
            }
        }

        render::bindPose(*rigBundle_.model, pose_);
        const render::mat4 bodyW = bodyFrameMatrix();
        poseCtrl_.evaluatePose(dt, *rigBundle_.model, bodyW, moveRatio, pose_);
        render::worldMatrices(*rigBundle_.model, pose_, liveNodeWorld_);
        hitboxSync_.syncFromLivePose(render::mat4::identity(), liveNodeWorld_);

        // Sync detached Box3D armored limb pieces & Voronoi armor shards.
        if (physWorld) {
            for (auto& dp : detachedParts_) {
                render::float3 p{};
                render::quat q{};
                if (physWorld->getShardTransform(dp.shardId, p, q)) {
                    dp.worldXf = render::mat4::translate(p) * render::mat4::rotate(q) * dp.invAnchorBind;
                    dp.validTransform = true;
                }
            }
            for (auto& sb : armorShardBodies_) {
                render::float3 p{};
                render::quat q{};
                if (physWorld->getShardTransform(sb.shardId, p, q)) {
                    sb.worldXf = render::mat4::translate(p) * render::mat4::rotate(q) * sb.meshAlignXf;
                }
            }
        }
    }

    void draw(render::Renderer3D& renderer, const OrganicGoreMeshSet& overlays) const {
        using namespace render;
        if (!rigBundle_.model || isObliterated()) return;
        const mat4 bodyW = bodyFrameMatrix();

        ModelDraw md;
        md.model = rigBundle_.model.get();
        md.world = bodyW;
        md.nodeWorld = &liveNodeWorld_;
        md.nodeMask = &liveNodeMask_;
        md.materials = (reactorFlare_ > 0.01f) ? &materials_ : nullptr;
        renderer.drawModel(md);

        // Glowing hot-cut sheared-conduit stump caps on severed limbs.
        if (overlays.mechStumpCapModel) {
            for (const auto& st : stumps_) {
                const auto pIt = anatomy_.zones.find(st.parentZoneId);
                if (pIt == anatomy_.zones.end() || !pIt->second.isAlive()) continue;
                mat4 w = bodyW * mat4::translate(st.localPos);
                if (st.anchorNode >= 0 && static_cast<std::size_t>(st.anchorNode) < liveNodeWorld_.size()) {
                    const mat4& nm = liveNodeWorld_[static_cast<std::size_t>(st.anchorNode)];
                    w = bodyW * mat4::translate({nm.m[12], nm.m[13], nm.m[14]});
                }
                ModelDraw cap;
                cap.model = overlays.mechStumpCapModel.get();
                cap.world = w * mat4::scale({st.radius, st.radius, st.radius});
                renderer.drawModel(cap);
            }
        }

        // Charred bare-metal armor holes anchored to live mech nodes.
        if (overlays.mechArmorHoleModel) {
            for (const auto& h : armorHoles_) {
                const auto zIt = anatomy_.zones.find(h.zoneId);
                if (zIt == anatomy_.zones.end() || !zIt->second.isAlive()) continue;
                if (h.anchorNode < 0 || static_cast<std::size_t>(h.anchorNode) >= liveNodeWorld_.size()) continue;
                const mat4 nodeW = bodyW * liveNodeWorld_[static_cast<std::size_t>(h.anchorNode)];
                const float3 pos = nodeW.transformPoint(h.nodeLocalPos);
                const float3 nrm = normalize(nodeW.transformDir(h.nodeLocalNormal));
                const float3 ref = (std::abs(nrm.y) < 0.9f) ? float3{0, 1, 0} : float3{1, 0, 0};
                const float3 x = normalize(cross(ref, nrm));
                const float3 y = cross(nrm, x);
                mat4 basis = mat4::identity();
                basis.m[0] = x.x; basis.m[1] = x.y; basis.m[2] = x.z;
                basis.m[4] = y.x; basis.m[5] = y.y; basis.m[6] = y.z;
                basis.m[8] = nrm.x; basis.m[9] = nrm.y; basis.m[10] = nrm.z;
                basis.m[12] = pos.x + nrm.x * 0.008f;
                basis.m[13] = pos.y + nrm.y * 0.008f;
                basis.m[14] = pos.z + nrm.z * 0.008f;
                ModelDraw hd;
                hd.model = overlays.mechArmorHoleModel.get();
                hd.world = basis * mat4::scale({0.075f, 0.075f, 0.055f});
                renderer.drawModel(hd);
            }
        }

        // Detached Box3D heavy armored limb pieces.
        for (const auto& dp : detachedParts_) {
            if (!dp.validTransform) continue;
            ModelDraw dd;
            dd.model = rigBundle_.model.get();
            dd.world = dp.worldXf;
            dd.nodeWorld = &dp.frozenNodeWorld;
            dd.nodeMask = &dp.nodeMask;
            renderer.drawModel(dd);
        }

        // Voronoi-shattered metallic armor plate shards (per-model persistent nodeWorld buffers
        // so queued Renderer3D::ModelDraw pointers never alias when multiple plates shatter).
        if (shardDrawScratch_.size() < armorShardModels_.size()) {
            shardDrawScratch_.resize(armorShardModels_.size());
        }
        for (std::size_t mi = 0; mi < armorShardModels_.size(); ++mi) {
            const auto& pm = armorShardModels_[mi];
            if (!pm.model) continue;
            auto& xfBuf = shardDrawScratch_[mi];
            xfBuf.assign(pm.model->nodes.size(), mat4::identity());
            for (const auto& sb : armorShardBodies_) {
                if (sb.modelIndex == mi && sb.nodeIndex < xfBuf.size()) {
                    xfBuf[sb.nodeIndex] = sb.worldXf;
                }
            }
            FractureMeshAdapter::drawPackedModel(renderer, pm, xfBuf);
        }
    }

    void drawHitboxes(render::Renderer3D& renderer) const override {
        if (!isObliterated()) {
            hitboxSync_.drawDebugHitboxes(renderer, anatomy_, bodyFrameMatrix());
        }
    }

    void shutdownGpu(gfx::Device& device) override {
        poseCtrl_.ragdoll().deactivate();
        for (auto& pm : armorShardModels_) {
            if (pm.model) {
                render::releaseModel(device, *pm.model);
                pm.model.reset();
            }
        }
        armorShardModels_.clear();
        rigBundle_.releaseGpu(device);
    }

    const render::Model* warmupModel() const noexcept { return rigBundle_.model.get(); }

private:
    struct StumpAnchor {
        int64_t parentZoneId = 0;
        int anchorNode = -1;
        render::float3 localPos{};
        float radius = 0.14f;
    };

    struct ArmorHoleDecal {
        int64_t zoneId = 0;
        int anchorNode = -1;
        render::float3 nodeLocalPos{};
        render::float3 nodeLocalNormal{0.0f, 0.0f, 1.0f};
    };

    struct DetachedVisual {
        int64_t zoneId = 0;
        uint32_t shardId = 0;
        render::mat4 invAnchorBind = render::mat4::identity();
        render::mat4 worldXf = render::mat4::identity();
        std::vector<render::mat4> frozenNodeWorld;
        std::vector<uint8_t> nodeMask;
        bool validTransform = false;
    };

    struct ArmorShardBody {
        std::size_t modelIndex = 0;
        std::size_t nodeIndex = 0;
        uint32_t shardId = 0;
        render::mat4 meshAlignXf = render::mat4::identity();
        render::mat4 worldXf = render::mat4::identity();
    };

    void rebuildNodeMask() {
        if (!rigBundle_.model) return;
        liveNodeMask_.assign(rigBundle_.model->nodes.size(), 1u);
        for (const auto& [zid, zs] : anatomy_.zones) {
            if (!zs.isAlive()) {
                if (const auto it = rigBundle_.zoneRenderNodes.find(zid);
                    it != rigBundle_.zoneRenderNodes.end()) {
                    for (int ni : it->second) {
                        if (ni >= 0 && static_cast<std::size_t>(ni) < liveNodeMask_.size()) {
                            liveNodeMask_[static_cast<std::size_t>(ni)] = 0u;
                        }
                    }
                }
            } else if (armorBrokenZones_.contains(zid)) {
                if (const auto it = rigBundle_.zoneArmorNodes.find(zid);
                    it != rigBundle_.zoneArmorNodes.end()) {
                    for (int ni : it->second) {
                        if (ni >= 0 && static_cast<std::size_t>(ni) < liveNodeMask_.size()) {
                            liveNodeMask_[static_cast<std::size_t>(ni)] = 0u;
                        }
                    }
                }
            }
        }
    }

    void spawnArmorPlateShatter(int64_t zoneId,
                                gfx::Device& device,
                                const SchismMaterialBank& bank,
                                SchismPhysicsWorld* physWorld,
                                SchismGpuRetirementManager* retireMgr,
                                Random& rng) {
        using namespace geometry::fracture;
        if (!physWorld || armorShardModels_.size() >= 6u) return;

        const SplitMesh plate = ArchetypeRigBuilders::buildWatertightBoxSplitMesh(0.55f, 0.48f, 0.06f, 1.5f);
        VoronoiFractureParams vp;
        vp.style = FractureStyle::Voronoi3D;
        vp.cellCount = 5u;
        vp.seed = 4001u + static_cast<uint64_t>(zoneId) * 97u + rng.below(10000);
        vp.density = 7800.0f;
        vp.computeConvexHulls = true;
        vp.capPolicy.generateCaps = true;

        const VoronoiFractureResult vr = fractureMeshVoronoi(plate, vp);
        if (!vr.succeeded || vr.shards.empty()) return;

        PackedFractureModel pm = FractureMeshAdapter::uploadPackedShards(
            device, bank, vr.shards,
            SchismMaterialId::MechArmor, SchismMaterialId::MechShearedCap,
            "mech/armor_plate_shards", static_cast<uint64_t>(zoneId), true);
        if (!pm.model) return;
        if (retireMgr) retireMgr->trackLiveFracture(pm.gpuBytes);

        const render::float3 originW = animatedZoneCenterWorld(zoneId);
        const render::mat4 plateW = render::mat4::translate(originW) * render::mat4::rotateY(yawRad_);
        const std::size_t mIdx = armorShardModels_.size();

        for (std::size_t i = 0; i < vr.shards.size(); ++i) {
            const render::float3 blastVel{
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.003f,
                1.4f + static_cast<float>(rng.below(1200)) * 0.0015f,
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.003f
            };
            const render::float3 angVel{
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.008f,
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.008f,
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.008f
            };
            const uint32_t sid = physWorld->spawnFracturedShard(
                vr.shards[i], plateW, blastVel, angVel, SchismPhysicsMaterial::Metal,
                static_cast<uint32_t>(zoneId));
            if (sid != 0u) {
                render::float3 initP{};
                render::quat initQ{};
                render::mat4 alignXf = render::mat4::rotateY(yawRad_);
                if (physWorld->getShardTransform(sid, initP, initQ)) {
                    alignXf = render::mat4::rotate(SchismPhysicsWorld::qconjugate(initQ)) *
                              render::mat4::rotateY(yawRad_);
                }
                armorShardBodies_.push_back({mIdx, i, sid, alignXf, plateW});
            }
        }
        armorShardModels_.push_back(std::move(pm));
    }

    uint64_t id_ = 0;
    lib::mechanics::AnatomyProfileDef profile_;
    lib::mechanics::AnatomyBodyState anatomy_;
    MechRigBundle rigBundle_;
    std::vector<render::Material> materials_;
    render::Pose pose_;
    std::vector<render::mat4> liveNodeWorld_;
    std::vector<uint8_t> liveNodeMask_;
    MechPoseController poseCtrl_;
    ActorHitboxSync hitboxSync_;

    render::float3 homePos_{};
    render::float3 worldPos_{};
    float yawRad_ = 0.0f;
    float patrolPhase_ = 0.0f;
    float reactorFlare_ = 0.0f;
    bool dead_ = false;

    std::set<int64_t> armorBrokenZones_;
    std::vector<StumpAnchor> stumps_;
    std::vector<ArmorHoleDecal> armorHoles_;
    std::vector<DetachedVisual> detachedParts_;
    std::vector<PackedFractureModel> armorShardModels_;
    std::vector<ArmorShardBody> armorShardBodies_;
    mutable std::vector<std::vector<render::mat4>> shardDrawScratch_;
};

} // namespace aiverse::demo::anatomy_fps
