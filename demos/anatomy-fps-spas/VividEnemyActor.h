#pragma once
// Native 3D enemy actor wrapping AIVERSE's canonical VIVID digital human pipeline:
//   - Types/settings/archetypes in VividEnemyTypes.h
//   - Skinned VividActors loader, 14-zone + 3x sub-chunk slicer & mocap in VividActorLoader.h
//   - Localized vertex-cutout wound deformer & bone-anchored PBR patches in VividWoundDeformer.h
//   - Biomechanical limp, directional flinch & pelvis-drop IK collapse in VividEnemyPose.h
//   - Articulated Box3D physics ragdoll + blendPhysicalPose readback in VividRagdoll.h
//   - Persistent severed limbs, character-matched chunks & fine arterial spray in VividGoreSpawner.h

#include "VividActorLoader.h"
#include "VividEnemyPose.h"
#include "VividGoreSpawner.h"
#include "VividRagdoll.h"
#include "VividWoundDeformer.h"
#include "engine/character/vivid/Face.h"
#include "engine/character/vivid/HumanIdleFace.h"
#include "engine/character/vivid/HumanPreviewAnimation.h"
#include "engine/character/vivid/HumanRig.h"
#include "engine/render/Renderer3D.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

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

        if (!bundle) {
            const std::string procKey = "procedural#" + std::to_string(archetypeIndex_);
            if (auto it = bundleCache.find(procKey); it != bundleCache.end()) {
                bundle = it->second;
            } else {
                bundle = buildProceduralVividBundle(device, spec, mocapLib, archetypeIndex_);
                if (!bundle) {
                    return false;
                }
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
        rig_.bindFromModel(*bundle_->asset.head);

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
        resetAnatomy(profile, seed, &device);
        evaluateLivePose(0.0f);
        return true;
    }

    void shutdownGpu(gfx::Device& device) {
        ragdoll_.deactivate();
        woundDeformer_.shutdown(device);
    }

    void resetAnatomy(const lib::mechanics::AnatomyProfileDef& profile,
                      uint64_t seed,
                      gfx::Device* device = nullptr) {
        auto st = lib::mechanics::makeAnatomyBodyState(profile, seed);
        if (st) {
            anatomy_ = *st;
        }
        buildNodeZoneMapping(profile);
        ragdoll_.deactivate();
        woundDeformer_.reset(device, bundle_);
        stumps_.clear();
        crawling_ = false;
        dead_ = false;
        disarmed_ = false;
        fallState_ = EnemyFallState::Standing;
        ragdollHandoverPending_ = false;
        collapseProgress_ = 0.0f;
        balanceShiftX_ = 1.0f;
        limpFactor_ = 0.0f;
        limpSideSign_ = 1.0f;
        impactZoneId_ = 0;
        impactLocalDir_ = {0.0f, 0.0f, -1.0f};
        pendingImpactWorldImpulse_ = {};
        staggerTimer_ = 0.0f;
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

    // Body anchor stays upright on the asphalt plane; all collapse, pelvis drop, IK knee-buckle,
    // and Box3D ragdoll motion lives strictly inside the articulated skeleton bones!
    render::mat4 bodyFrameMatrix() const noexcept {
        return render::mat4::translate(worldPos_) * render::mat4::rotateY(yawRad_);
    }

    render::mat4 inverseBodyFrameMatrix() const noexcept {
        return render::mat4::rotateY(-yawRad_) *
               render::mat4::translate({-worldPos_.x, -worldPos_.y, -worldPos_.z});
    }

    render::mat4 modelToBodyMatrix() const noexcept {
        return render::mat4::translate({0.0f, bundle_->modelFloorOffsetY, 0.0f}) *
               render::mat4::scale({bundle_->modelScale, bundle_->modelScale, bundle_->modelScale});
    }

    render::mat4 modelWorldMatrix() const noexcept {
        return bodyFrameMatrix() * modelToBodyMatrix();
    }

    render::float3 worldPointFromBodyLocal(render::float3 localPt) const noexcept {
        return bodyFrameMatrix().transformPoint(localPt);
    }

    render::float3 bodyLocalPointFromWorld(render::float3 worldPt) const noexcept {
        return inverseBodyFrameMatrix().transformPoint(worldPt);
    }

    // Returns a copy of baseProfile whose zone CombatShapes follow live animated / IK / Ragdoll bones.
    lib::mechanics::AnatomyProfileDef buildAnimatedHitboxProfile(
        const lib::mechanics::AnatomyProfileDef& baseProfile) const {
        using namespace render;
        using namespace lib::mechanics;
        if (!bundle_ || !bundle_->asset.head || nodeWorld_.empty()) {
            return baseProfile;
        }
        const auto& model = *bundle_->asset.head;
        const mat4 modelToBody = modelToBodyMatrix();
        const mat4 bodyToModel = modelToBody.inverse();

        auto toFixedVec = [](float3 v) -> Vec3 {
            return {
                Fixed::fromRatio(static_cast<int64_t>(std::round(v.x * 1000.0f)), 1000),
                Fixed::fromRatio(static_cast<int64_t>(std::round(v.y * 1000.0f)), 1000),
                Fixed::fromRatio(static_cast<int64_t>(std::round(v.z * 1000.0f)), 1000)
            };
        };

        AnatomyProfileDef posed = baseProfile;
        for (auto& [zoneId, zoneDef] : posed.zones) {
            if (!zoneDef.hasLocalShape) continue;
            const auto anchorIt = zoneToAnchorNode_.find(zoneId);
            if (anchorIt == zoneToAnchorNode_.end()) continue;
            const int anchor = anchorIt->second;
            if (anchor < 0 ||
                static_cast<std::size_t>(anchor) >= nodeWorld_.size() ||
                static_cast<std::size_t>(anchor) >= model.bindWorld.size()) {
                continue;
            }
            const mat4 deltaBody =
                modelToBody * nodeWorld_[static_cast<std::size_t>(anchor)] *
                model.bindWorld[static_cast<std::size_t>(anchor)].inverse() * bodyToModel;

            auto xform = [&](Vec3 p) -> Vec3 {
                const float3 pf{float(p.x.toDouble()), float(p.y.toDouble()), float(p.z.toDouble())};
                return toFixedVec(deltaBody.transformPoint(pf));
            };

            if (zoneDef.localShape.kind == ShapeKind::Sphere ||
                zoneDef.localShape.kind == ShapeKind::Box) {
                zoneDef.localShape.a = xform(zoneDef.localShape.a);
            } else if (zoneDef.localShape.kind == ShapeKind::Capsule) {
                zoneDef.localShape.a = xform(zoneDef.localShape.a);
                zoneDef.localShape.b = xform(zoneDef.localShape.b);
            }
        }
        return posed;
    }

    render::float3 animatedZoneCenterWorld(const lib::mechanics::AnatomyProfileDef& baseProfile,
                                           int64_t zoneId) const {
        const auto posed = buildAnimatedHitboxProfile(baseProfile);
        const auto it = posed.zones.find(zoneId);
        if (it == posed.zones.end() || !it->second.hasLocalShape) {
            return worldPointFromBodyLocal({0.0f, 1.2f, 0.0f});
        }
        const auto& s = it->second.localShape;
        render::float3 localCenter{
            float(s.a.x.toDouble()), float(s.a.y.toDouble()), float(s.a.z.toDouble())};
        if (s.kind == lib::mechanics::ShapeKind::Capsule) {
            localCenter = (localCenter + render::float3{
                float(s.b.x.toDouble()), float(s.b.y.toDouble()), float(s.b.z.toDouble())}) * 0.5f;
        }
        return worldPointFromBodyLocal(localCenter);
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
                                       const DemoGoreSettings& goreSettings,
                                       VividRagdollWorld* ragWorld,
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
        const mat4 bodyToModel = modelToBodyMatrix().inverse();

        const bool armorStillIntact = hasIntactChestArmor(profile);
        if (hadChestArmor_ && !armorStillIntact) {
            hadChestArmor_ = false;
            summary.armorShattered = true;
            VividGoreSpawner::spawnArmorShards(bodyWorld, pieces, visualRng, maxPiecesBudget);
        }

        if (result.capabilities.slotsMilli.contains(1)) lastLocomotionMilli_ = result.capabilities.slotsMilli.at(1);
        if (result.capabilities.slotsMilli.contains(2)) lastGripLMilli_ = result.capabilities.slotsMilli.at(2);
        if (result.capabilities.slotsMilli.contains(3)) lastGripRMilli_ = result.capabilities.slotsMilli.at(3);
        if (result.capabilities.crawling) crawling_ = true;
        if (!result.capabilities.disarmedSlots.empty()) disarmed_ = true;

        // Read morphology-agnostic support, limp, balance shift & directional impact telemetry.
        const auto& sup = result.capabilities.support;
        limpFactor_ = std::clamp(float(sup.limpFactorMilli) / 1000.0f, 0.0f, 1.0f);
        if (std::abs(sup.balanceShiftMilli.x.toDouble()) > 10.0) {
            balanceShiftX_ = sup.balanceShiftMilli.x.toDouble() >= 0.0 ? 1.0f : -1.0f;
            limpSideSign_ = balanceShiftX_;
        }
        if (sup.lastImpactZoneId > 0) {
            impactZoneId_ = sup.lastImpactZoneId;
            impactLocalDir_ = normalize({
                float(sup.lastImpactDirection.x.toDouble()),
                float(sup.lastImpactDirection.y.toDouble()),
                float(sup.lastImpactDirection.z.toDouble())
            });
            if (length(impactLocalDir_) < 1e-4f) {
                impactLocalDir_ = {0.0f, 0.0f, -1.0f};
            }
        }

        const float3 worldImpactDir = normalize(bodyWorld.transformDir(impactLocalDir_));
        const float impulseMag = std::clamp(float(sup.lastImpactImpulseMilli) * 0.018f, 6.0f, 38.0f);
        const float3 worldImpulse = worldImpactDir * impulseMag + float3{0.0f, 2.0f, 0.0f};

        if (result.capabilities.staggered || result.capabilities.knockedDown || !result.surfaceCues.empty()) {
            staggerTimer_ = std::max(staggerTimer_, result.capabilities.staggered ? 0.34f : 0.22f);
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
        const bool needsCollapse =
            result.fatal || anatomy_.dead ||
            sup.collapseReason != AnatomyCollapseReason::None ||
            lostLeftLeg || lostRightLeg;

        if (result.fatal || anatomy_.dead) {
            if (!dead_) {
                summary.becameFatal = true;
                const float3 hipSpot = bodyWorld.transformPoint({0.0f, 0.8f, 0.0f});
                VividGoreSpawner::spawnBloodPool(bloodPools, {hipSpot.x, 0.018f, hipSpot.z}, 0.42f, visualRng);
            }
            dead_ = true;
            ragdoll_.setAliveMuscleTone(false);
        }

        // Remove wound patches & physics joints for any detached zones.
        for (int64_t hiddenId : result.hiddenZoneIds) {
            woundDeformer_.removePatchesForZone(hiddenId);
            ragdoll_.detachZone(hiddenId);
        }

        // Apply neat localized wounds/cutout holes/exit wounds for every surviving struck zone.
        for (const auto& w : result.wounds) {
            const auto stIt = anatomy_.zones.find(w.zoneId);
            if (stIt == anatomy_.zones.end() || !stIt->second.isAlive()) {
                continue;
            }
            int anchorNode = -1;
            if (const auto aIt = zoneToAnchorNode_.find(w.zoneId); aIt != zoneToAnchorNode_.end()) {
                anchorNode = aIt->second;
            }
            woundDeformer_.applyWound(
                *bundle_, w, anchorNode, bodyToModel, nodeWorld_,
                goreSettings.meshCutoutHoles, goreSettings.exitWounds);
        }

        // Transition into the selected reaction mode (Hybrid IK->Ragdoll / Pure IK / Full Ragdoll / Clips).
        if (ragdoll_.active()) {
            ragdoll_.applyImpactImpulse(impactZoneId_, worldImpulse);
        } else if (needsCollapse && fallState_ == EnemyFallState::Standing) {
            stanceLock_.reset();
            if (lostLeftLeg || lostRightLeg) {
                crawling_ = true;
            }
            const bool immediateRagdoll =
                (goreSettings.reactionMode == EnemyReactionMode::FullBox3DRagdoll) ||
                (goreSettings.reactionMode == EnemyReactionMode::HybridIkRagdoll && dead_);
            if (immediateRagdoll && ragWorld && bundle_ && bundle_->asset.head &&
                ragdoll_.activate(*ragWorld, *bundle_->asset.head, rig_, anatomy_,
                                  modelWorld, facePose_, !dead_,
                                  worldImpactDir * 1.15f, impactZoneId_, worldImpulse)) {
                fallState_ = EnemyFallState::RagdollActive;
                ragdollHandoverPending_ = false;
            } else {
                fallState_ = EnemyFallState::CollapsingIK;
                collapseProgress_ = 0.0f;
                ragdollHandoverPending_ = (goreSettings.reactionMode == EnemyReactionMode::HybridIkRagdoll);
                pendingImpactWorldImpulse_ = worldImpulse;
            }
        }

        updateDamageMaterials(profile);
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
            float stumpRad = 0.048f;
            if (const auto nIt = zoneToName_.find(stump.detachedZoneId); nIt != zoneToName_.end()) {
                if (nIt->second == "head") stumpRad = 0.056f;
                else if (nIt->second.find("thigh") != std::string::npos) stumpRad = 0.068f;
                else if (nIt->second.find("calf") != std::string::npos) stumpRad = 0.046f;
                else if (nIt->second.find("hand") != std::string::npos) stumpRad = 0.032f;
            }
            stumps_.push_back({
                stump.parentZoneId,
                stump.detachedZoneId,
                anchorNode,
                {float(stump.localPoint.x.toDouble()),
                 float(stump.localPoint.y.toDouble()),
                 float(stump.localPoint.z.toDouble())},
                {float(stump.axis.x.toDouble()),
                 float(stump.axis.y.toDouble()),
                 float(stump.axis.z.toDouble())},
                stumpRad
            });
        }

        // Deduplicate per-zone gibs so AnatomyPipeline's N gib fragments NEVER multiply chunk counts by N!
        std::set<int64_t> gibbedZonesHandled;
        const float goreIntensity = std::clamp(goreSettings.goreChunkIntensity, 0.0f, 1.0f);

        for (const auto& frag : result.severedFragments) {
            const float3 hitWorld = toWorldPt(frag.localOrigin);
            summary.mainImpactWorld = hitWorld;

            float3 rawVel = toWorldVec(frag.linearImpulse);
            const float rawSpeed = length(rawVel);
            const float maxSpeed = frag.isGib ? 5.8f : 4.2f;
            const float minSpeed = frag.isGib ? 1.8f : 1.2f;
            if (rawSpeed > maxSpeed) rawVel = rawVel * (maxSpeed / rawSpeed);
            else if (rawSpeed > 1e-4f && rawSpeed < minSpeed) rawVel = rawVel * (minSpeed / rawSpeed);
            rawVel.y = std::clamp(rawVel.y + (frag.isGib ? 1.3f : 0.8f), 0.45f, 3.2f);

            if (!frag.isGib) {
                summary.anyCleanSever = true;
                VividGoreSpawner::spawnDetachedLimbPiece(
                    bundle_, frag, zoneToNodes_, zoneToName_, zoneToAnchorNode_,
                    facePose_, nodeMaterials_, pose_, modelWorld, hitWorld, rawVel,
                    pieces, visualRng, maxPiecesBudget);
                // Realistic Tactical default (<=0.35): ZERO extra meat chunks on clean limb sever!
                if (goreIntensity > 0.35f) {
                    const int extraMeat = goreIntensity > 0.75f ? 2 : 1;
                    VividGoreSpawner::spawnExtraMeatChunks(
                        hitWorld, rawVel, extraMeat, pieces, visualRng, maxPiecesBudget);
                }
                VividGoreSpawner::spawnBloodBurst(
                    hitWorld, normalize(rawVel), 14 + int(10.0f * goreIntensity), particles, visualRng);
                VividGoreSpawner::spawnBloodPool(bloodPools, {hitWorld.x, 0.018f, hitWorld.z}, 0.34f, visualRng);
            } else {
                summary.anyGib = true;
                if (!gibbedZonesHandled.insert(frag.rootZoneId).second) {
                    continue;
                }
                const int texturedLimit = std::clamp(
                    static_cast<int>(std::round(1.0f + 2.0f * goreIntensity)), 1, 3);
                VividGoreSpawner::spawnTexturedGibSubChunks(
                    bundle_, frag, zoneToAnchorNode_, facePose_, pose_, modelWorld,
                    hitWorld, rawVel, texturedLimit, pieces, visualRng, maxPiecesBudget);
                if (goreIntensity > 0.45f) {
                    const int meatChunks = std::clamp(
                        static_cast<int>(std::round(2.5f * goreIntensity)), 1, 3);
                    VividGoreSpawner::spawnExtraMeatChunks(
                        hitWorld, rawVel, meatChunks, pieces, visualRng, maxPiecesBudget);
                }
                VividGoreSpawner::spawnBloodBurst(
                    hitWorld, normalize(rawVel), 16 + int(14.0f * goreIntensity), particles, visualRng);
                VividGoreSpawner::spawnBloodPool(bloodPools, {hitWorld.x, 0.018f, hitWorld.z}, 0.46f, visualRng);
            }
        }

        bool sawAnyCue = false;
        bool allArmor = true;
        int sprayBudget = 0;
        for (const auto& cue : result.surfaceCues) {
            sawAnyCue = true;
            const float3 hitWorld = toWorldPt(cue.localPoint);
            const float3 hitNorm = toWorldVec(cue.normal);
            summary.mainImpactWorld = hitWorld;
            if (cue.exposedKind != AnatomyLayerKind::Armor) {
                allArmor = false;
                if (sprayBudget < 16) {
                    VividGoreSpawner::spawnBloodBurst(hitWorld, hitNorm, 5, particles, visualRng);
                    sprayBudget += 5;
                }
            }
        }
        summary.hitArmorOnly = sawAnyCue && allArmor && !summary.anyFracture &&
                               !summary.anyCleanSever && !summary.anyGib && !summary.armorShattered;
        return summary;
    }

    static void shredWholeFloorLimb(const SeveredLimbPiece& limb,
                                    render::float3 blastDir,
                                    std::vector<SeveredLimbPiece>& pieces,
                                    Random& rng,
                                    std::size_t maxPiecesBudget = 280) {
        VividGoreSpawner::shredWholeFloorLimb(limb, blastDir, pieces, rng, maxPiecesBudget);
    }

    static void spawnExtraMeatChunks(render::float3 origin,
                                     render::float3 baseVel,
                                     int count,
                                     std::vector<SeveredLimbPiece>& pieces,
                                     Random& rng,
                                     std::size_t maxPiecesBudget = 280) {
        VividGoreSpawner::spawnExtraMeatChunks(origin, baseVel, count, pieces, rng, maxPiecesBudget);
    }

    static void spawnBloodPool(std::vector<BloodPool>& pools,
                               render::float3 pos,
                               float targetRadius,
                               Random& rng) {
        VividGoreSpawner::spawnBloodPool(pools, pos, targetRadius, rng);
    }

    static void spawnBloodBurst(render::float3 origin,
                                render::float3 dir,
                                int count,
                                std::vector<BloodParticle>& particles,
                                Random& rng) {
        VividGoreSpawner::spawnBloodBurst(origin, dir, count, particles, rng);
    }

    template <typename SlideFn>
    void update(float dt,
                const render::float3& playerPos,
                EnemyBehaviorMode behavior,
                EnemyReactionMode reactionMode,
                VividRagdollWorld* ragWorld,
                SlideFn&& slideOnYard,
                std::vector<BloodPool>& bloodPools,
                Random& visualRng) {
        animTime_ += dt;
        staggerTimer_ = std::max(0.0f, staggerTimer_ - dt);
        painTimer_ = std::max(0.0f, painTimer_ - dt);

        if (fallState_ == EnemyFallState::CollapsingIK) {
            collapseProgress_ = std::min(1.0f, collapseProgress_ + dt * 1.72f);
            // In Hybrid mode, hand over seamlessly from live biomechanical knee-buckle into Box3D Ragdoll!
            if (reactionMode == EnemyReactionMode::HybridIkRagdoll &&
                ragdollHandoverPending_ && collapseProgress_ >= 0.36f &&
                ragWorld && bundle_ && bundle_->asset.head) {
                ragdollHandoverPending_ = false;
                const render::mat4 bodyW = bodyFrameMatrix();
                const render::float3 sideW = bodyW.transformDir({balanceShiftX_ * 0.65f, -1.45f, impactLocalDir_.z * 0.55f});
                if (ragdoll_.activate(*ragWorld, *bundle_->asset.head, rig_, anatomy_,
                                      modelWorldMatrix(), facePose_, !dead_,
                                      sideW, impactZoneId_, pendingImpactWorldImpulse_ * 0.45f)) {
                    fallState_ = EnemyFallState::RagdollActive;
                }
            } else if (collapseProgress_ >= 1.0f) {
                fallState_ = EnemyFallState::Downed;
                const render::float3 hipSpot = bodyFrameMatrix().transformPoint({balanceShiftX_ * 0.16f, 0.02f, 0.0f});
                VividGoreSpawner::spawnBloodPool(bloodPools, {hipSpot.x, 0.018f, hipSpot.z}, 0.36f, visualRng);
            }
        } else if (fallState_ == EnemyFallState::RagdollActive && ragdoll_.active()) {
            // Keep audio/distance anchor loosely tracking ragdoll pelvis without perturbing modelWorld.
            if (reactionMode == EnemyReactionMode::BiomechanicalIK ||
                reactionMode == EnemyReactionMode::ClipsOnly) {
                ragdoll_.deactivate();
                fallState_ = EnemyFallState::Downed;
                collapseProgress_ = 1.0f;
            }
        }

        movingRatio_ = 0.0f;
        advancingMode_ = false;
        if (!dead_ && fallState_ == EnemyFallState::Standing) {
            const float speedFactor = static_cast<float>(lastLocomotionMilli_) / 1000.0f;
            const float limpSlowdown = 1.0f - limpFactor_ * 0.42f;
            const float naturalWalkSpeed = (bundle_ && bundle_->hasMocapWalk && bundle_->mocapWalk.speed > 0.1f)
                ? std::clamp(bundle_->mocapWalk.speed * bundle_->modelScale, 0.85f, 1.85f)
                : 1.15f;
            const float naturalAdvanceSpeed = (bundle_ && bundle_->hasMocapAdvance && bundle_->mocapAdvance.speed > 0.1f)
                ? std::clamp(bundle_->mocapAdvance.speed * bundle_->modelScale, 1.35f, 2.85f)
                : (naturalWalkSpeed * 1.45f);

            auto steerYawToward = [&](float dx, float dz, float rate) {
                const float targetYaw = std::atan2(dx, dz);
                float diff = targetYaw - yawRad_;
                while (diff > 3.14159265f) diff -= 6.2831853f;
                while (diff < -3.14159265f) diff += 6.2831853f;
                yawRad_ += diff * std::min(1.0f, dt * rate);
            };

            if (behavior == EnemyBehaviorMode::StandTarget) {
                const render::float3 toPlayer = playerPos - worldPos_;
                if (std::hypot(toPlayer.x, toPlayer.z) > 0.05f) {
                    steerYawToward(toPlayer.x, toPlayer.z, 6.5f);
                }
            } else if (behavior == EnemyBehaviorMode::PatrolYard && staggerTimer_ <= 0.0f) {
                const float moveSpeed = naturalWalkSpeed * std::max(0.32f, speedFactor * limpSlowdown);
                patrolPhase_ += dt * 0.55f * limpSlowdown;
                const render::float3 target{
                    homePos_.x + std::sin(patrolPhase_) * 3.4f,
                    0.0f,
                    homePos_.z + std::cos(patrolPhase_ * 0.7f) * 1.8f
                };
                const render::float3 delta = target - worldPos_;
                const float d = std::hypot(delta.x, delta.z);
                if (d > 0.08f) {
                    steerYawToward(delta.x, delta.z, 5.0f);
                    worldPos_.x += (delta.x / d) * moveSpeed * dt;
                    worldPos_.z += (delta.z / d) * moveSpeed * dt;
                    worldPos_ = slideOnYard(worldPos_, 0.45f);
                    walkTime_ += dt * std::max(0.42f, speedFactor * limpSlowdown);
                    movingRatio_ = 1.0f;
                }
            } else if (behavior == EnemyBehaviorMode::AdvanceToPlayer) {
                advancingMode_ = true;
                const render::float3 toPlayer = playerPos - worldPos_;
                const float dist = std::hypot(toPlayer.x, toPlayer.z);
                if (dist > 0.05f) {
                    steerYawToward(toPlayer.x, toPlayer.z, 6.5f);
                }
                if (dist > 2.4f && staggerTimer_ <= 0.0f) {
                    const float moveSpeed = naturalAdvanceSpeed * std::max(0.32f, speedFactor * limpSlowdown);
                    worldPos_.x += (toPlayer.x / dist) * moveSpeed * dt;
                    worldPos_.z += (toPlayer.z / dist) * moveSpeed * dt;
                    worldPos_ = slideOnYard(worldPos_, 0.45f);
                    walkTime_ += dt * std::max(0.45f, speedFactor * limpSlowdown);
                    movingRatio_ = 1.0f;
                }
            }
        }

        locoBlend_ += (movingRatio_ - locoBlend_) * std::min(1.0f, dt * 7.5f);
        if (locoBlend_ < 0.01f) {
            locoBlend_ = 0.0f;
            stanceLock_.reset();
        }

        if (!dead_ && (fallState_ == EnemyFallState::Downed || fallState_ == EnemyFallState::RagdollActive)) {
            bleedDripTimer_ += dt;
            if (bleedDripTimer_ >= 2.2f) {
                bleedDripTimer_ = 0.0f;
                const render::float3 pW = ragdoll_.active()
                    ? ragdoll_.pelvisWorldPos(worldPos_)
                    : worldPointFromBodyLocal({0.0f, 0.2f, 0.0f});
                VividGoreSpawner::spawnBloodPool(bloodPools, {pW.x, 0.018f, pW.z}, 0.30f, visualRng);
            }
        }

        evaluateLivePose(dt);
    }

    void draw(gfx::Device& device,
              render::Renderer3D& renderer,
              const lib::mechanics::AnatomyProfileDef& profile,
              const EnemyOverlayMeshes& overlays) {
        using namespace render;
        woundDeformer_.tickRetirement(device);
        if (!bundle_ || !bundle_->asset.head || isObliterated()) {
            return;
        }
        const mat4 worldTransform = modelWorldMatrix();

        if (bundle_->isSkinnedActor) {
            liveNodeMask_.assign(facePose_.size(), 1u);
            for (std::size_t i = 0; i < bundle_->subChunkNodeFlags.size() && i < liveNodeMask_.size(); ++i) {
                if (bundle_->subChunkNodeFlags[i]) {
                    liveNodeMask_[i] = 0u;
                }
            }
            for (const auto& [zoneId, zs] : anatomy_.zones) {
                if (zs.isAlive()) continue;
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
            woundDeformer_.attachToModelDraw(device, *bundle_->asset.head, bodyDraw);
            renderer.drawModel(bodyDraw);
        } else {
            drawNodeWorld_ = facePose_;
            bool headDetached = false;
            for (const auto& [zoneId, zs] : anatomy_.zones) {
                if (zs.isAlive()) continue;
                if (const auto zIt = zoneToName_.find(zoneId);
                    zIt != zoneToName_.end() && zIt->second == "head") {
                    headDetached = true;
                }
                const auto nodesIt = zoneToNodes_.find(zoneId);
                if (nodesIt == zoneToNodes_.end()) continue;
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

        woundDeformer_.drawWoundPatches(renderer, *bundle_, anatomy_, facePose_, worldTransform, overlays);
        drawWoundOverlays(renderer, profile, overlays, worldTransform);
    }

    void drawHitboxes(render::Renderer3D& renderer,
                      const lib::mechanics::AnatomyProfileDef& profile) const {
        using namespace render;
        using namespace lib::mechanics;
        if (isObliterated()) return;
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

        const AnatomyProfileDef posed = buildAnimatedHitboxProfile(profile);
        for (const auto& [zoneId, def] : posed.zones) {
            if (!def.hasLocalShape) continue;
            const auto stIt = anatomy_.zones.find(zoneId);
            if (stIt == anatomy_.zones.end() || !stIt->second.isAlive()) continue;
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
                    {0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7}
                };
                for (const auto& e : edges) {
                    renderer.line(corners[e[0]], corners[e[1]], col);
                }
            }
        }
    }

    lib::mechanics::AnatomyBodyState& anatomyState() noexcept { return anatomy_; }
    const lib::mechanics::AnatomyBodyState& anatomyState() const noexcept { return anatomy_; }
    bool isDead() const noexcept { return dead_; }
    bool isRagdollActive() const noexcept { return ragdoll_.active(); }
    std::size_t woundPatchCount() const noexcept { return woundDeformer_.patchCount(); }
    bool isObliterated() const noexcept {
        if (anatomy_.zones.empty()) return false;
        for (const auto& [zid, zs] : anatomy_.zones) {
            (void)zid;
            if (zs.isAlive()) return false;
        }
        return true;
    }
    bool isCrawling() const noexcept { return crawling_; }
    bool isFallen() const noexcept { return fallState_ != EnemyFallState::Standing; }
    bool isDisarmed() const noexcept { return disarmed_; }
    int32_t locomotionMilli() const noexcept { return lastLocomotionMilli_; }
    int32_t gripLMilli() const noexcept { return lastGripLMilli_; }
    int32_t gripRMilli() const noexcept { return lastGripRMilli_; }
    render::float3 worldPos() const noexcept {
        return ragdoll_.active() ? ragdoll_.pelvisWorldPos(worldPos_) : worldPos_;
    }
    bool isSkinnedActor() const noexcept { return bundle_ && bundle_->isSkinnedActor; }
    bool hasMocapWalk() const noexcept { return bundle_ && bundle_->hasMocapWalk; }
    const VividModelBundle* modelBundle() const noexcept { return bundle_.get(); }
    const char* sourceLabel() const noexcept {
        return bundle_ ? bundle_->sourceLabel.c_str() : "none";
    }
    const char* archetypeName() const noexcept {
        const auto& specs = vividEnemyArchetypes();
        const int idx = std::clamp(archetypeIndex_, 0, static_cast<int>(specs.size()) - 1);
        return specs[static_cast<std::size_t>(idx)].label;
    }

private:
    void updateDamageMaterials(const lib::mechanics::AnatomyProfileDef& profile) {
        using namespace lib::mechanics;
        // For skinned VividActors, localized blood halos and cutout cavities live inside
        // VividWoundDeformer so clothing and skin textures NEVER turn into a solid red plastic doll.
        if (bundle_->isSkinnedActor) {
            std::fill(nodeMaterials_.begin(), nodeMaterials_.end(), -1);
            return;
        }
        for (const auto& [zoneId, zs] : anatomy_.zones) {
            int matIdx = -1;
            const auto defIt = profile.zones.find(zoneId);
            const bool hasArmorFirst = defIt != profile.zones.end() &&
                                       !defIt->second.layers.empty() &&
                                       defIt->second.layers[0].kind == AnatomyLayerKind::Armor;
            const uint8_t fleshStartIdx = hasArmorFirst ? 2u : 1u;
            const auto nodesIt = zoneToNodes_.find(zoneId);
            if (nodesIt == zoneToNodes_.end()) continue;
            if (zs.fractured) matIdx = bundle_->boneMaterialIndex;
            else if (zs.exposedLayerIndex >= fleshStartIdx) matIdx = bundle_->fleshMaterialIndex;
            for (int nodeIdx : nodesIt->second) {
                if (nodeIdx >= 0 && static_cast<std::size_t>(nodeIdx) < nodeMaterials_.size()) {
                    nodeMaterials_[static_cast<std::size_t>(nodeIdx)] = matIdx;
                }
            }
        }
    }

    void drawWoundOverlays(render::Renderer3D& renderer,
                           const lib::mechanics::AnatomyProfileDef& profile,
                           const EnemyOverlayMeshes& overlays,
                           const render::mat4& worldTransform) const {
        using namespace render;
        const mat4 bodyFrame = bodyFrameMatrix();

        // Anchor the tactical chest vest to live spine_03 bone so it follows IK collapse & ragdoll!
        if (overlays.armorVest && hasIntactChestArmor(profile)) {
            mat4 vestWorld = bodyFrame * mat4::translate({0.0f, 1.33f, 0.0f});
            if (bundle_ && bundle_->asset.head &&
                rig_.spine03 >= 0 &&
                static_cast<std::size_t>(rig_.spine03) < facePose_.size() &&
                static_cast<std::size_t>(rig_.spine03) < bundle_->asset.head->bindWorld.size()) {
                const mat4 modelToBody = modelToBodyMatrix();
                const mat4 skinDelta =
                    bodyFrame * modelToBody * facePose_[static_cast<std::size_t>(rig_.spine03)] *
                    bundle_->asset.head->bindWorld[static_cast<std::size_t>(rig_.spine03)].inverse() *
                    modelToBody.inverse();
                vestWorld = skinDelta * mat4::translate({0.0f, 1.33f, 0.0f});
            }
            renderer.drawMesh(*overlays.armorVest, vestWorld, {1.0f, 1.0f, 1.0f, 1.0f}, 0, 0.48f, 0.0f);
        }

        // Draw compact, bone-oriented anatomical stump caps ONLY for actually severed limbs.
        if (overlays.stumpFleshModel && overlays.stumpBoneModel) {
            for (const auto& stump : stumps_) {
                const auto parentIt = anatomy_.zones.find(stump.parentZoneId);
                if (parentIt == anatomy_.zones.end() || !parentIt->second.isAlive()) continue;

                mat4 stumpBasis = mat4::translate(bodyFrame.transformPoint(stump.fallbackLocalOffset)) *
                                  mat4::rotateY(yawRad_);
                if (stump.anchorNodeIdx >= 0 &&
                    static_cast<std::size_t>(stump.anchorNodeIdx) < facePose_.size()) {
                    const mat4 boneW = worldTransform * facePose_[static_cast<std::size_t>(stump.anchorNodeIdx)];
                    stumpBasis = vivid::humanRigidMatrix(boneW);
                }

                ModelDraw fleshDraw;
                fleshDraw.model = overlays.stumpFleshModel;
                fleshDraw.world = stumpBasis *
                                  mat4::scale({stump.radius, stump.radius * 0.72f, stump.radius});
                renderer.drawModel(fleshDraw);

                ModelDraw boneDraw;
                boneDraw.model = overlays.stumpBoneModel;
                boneDraw.world = stumpBasis *
                                 mat4::scale({stump.radius * 0.30f, stump.radius * 1.05f, stump.radius * 0.30f});
                renderer.drawModel(boneDraw);
            }
        }
    }

    void evaluateLivePose(float dt) {
        using namespace render;
        if (!bundle_ || !bundle_->asset.head) {
            return;
        }
        const auto& model = *bundle_->asset.head;
        bindPose(model, pose_);

        if (idleClip_.duration > 0.0f) {
            const float sampleT = (!dead_ && fallState_ == EnemyFallState::Standing)
                ? std::fmod(animTime_, idleClip_.duration)
                : 0.0f;
            sampleClip(idleClip_, sampleT, pose_);
        }

        if (!dead_ && fallState_ == EnemyFallState::Standing && locoBlend_ > 0.01f) {
            const bool useAdvance = advancingMode_ && bundle_->hasMocapAdvance;
            if (useAdvance || bundle_->hasMocapWalk) {
                const auto& mocap = useAdvance ? bundle_->mocapAdvance : bundle_->mocapWalk;
                const float ct = std::fmod(walkTime_, mocap.clip.duration);
                sampleClip(mocap.clip, ct, pose_, locoBlend_);
                if (rig_.root >= 0 && static_cast<std::size_t>(rig_.root) < pose_.size()) {
                    pose_[static_cast<std::size_t>(rig_.root)].t =
                        model.nodes[static_cast<std::size_t>(rig_.root)].t;
                }
                const std::array<float, 2> weights{
                    bvhWalkStanceAt(mocap.stance, mocap.keyTime, mocap.clip.duration, 0, ct) * locoBlend_,
                    bvhWalkStanceAt(mocap.stance, mocap.keyTime, mocap.clip.duration, 1, ct) * locoBlend_
                };
                (void)stanceLock_.apply(model, pose_, modelWorldMatrix(), mocap.legs, weights);
            } else if (walkClip_.duration > 0.0f) {
                sampleClip(walkClip_, std::fmod(walkTime_, walkClip_.duration), pose_, locoBlend_);
            }
        }

        const bool lostLeftLeg =
            (anatomy_.zones.contains(11) && !anatomy_.zones.at(11).isAlive()) ||
            (anatomy_.zones.contains(12) && !anatomy_.zones.at(12).isAlive());
        const bool lostRightLeg =
            (anatomy_.zones.contains(13) && !anatomy_.zones.at(13).isAlive()) ||
            (anatomy_.zones.contains(14) && !anatomy_.zones.at(14).isAlive());
        const bool lostLeftArm =
            (anatomy_.zones.contains(5) && !anatomy_.zones.at(5).isAlive()) ||
            (anatomy_.zones.contains(6) && !anatomy_.zones.at(6).isAlive());
        const bool lostRightArm =
            (anatomy_.zones.contains(8) && !anatomy_.zones.at(8).isAlive()) ||
            (anatomy_.zones.contains(9) && !anatomy_.zones.at(9).isAlive());

        if (ragdoll_.active()) {
            ragdoll_.syncToPose(dt, model, modelWorldMatrix(), pose_);
        } else {
            const VividPoseState poseSt{
                fallState_, dead_, animTime_, walkTime_, locoBlend_,
                collapseProgress_, balanceShiftX_,
                impactLocalDir_.x, impactLocalDir_.z, impactZoneId_,
                staggerTimer_, limpFactor_, limpSideSign_,
                lostLeftLeg, lostRightLeg, lostLeftArm, lostRightArm,
                bundle_->modelScale, deathHeadRollSign_
            };
            VividEnemyPose::applyCombatTraumaPose(model, rig_, poseSt, pose_);
        }

        worldMatrices(model, pose_, nodeWorld_);

        (void)vivid::humanIdleFace(face_, animTime_, idleFaceCfg_);
        if ((painTimer_ > 0.0f || fallState_ != EnemyFallState::Standing) && !dead_) {
            const float k = std::clamp(std::max(painTimer_ / 0.95f, 0.45f), 0.0f, 1.0f);
            face_.setEmotion(vivid::Emotion::Surprise, 0.72f * k);
            face_.set(vivid::Layer::Tracking, vivid::Channel::JawOpen, 0.52f * k);
        } else if (dead_) {
            face_.set(vivid::Layer::Tracking, vivid::Channel::EyeBlinkLeft, 1.0f);
            face_.set(vivid::Layer::Tracking, vivid::Channel::EyeBlinkRight, 1.0f);
            face_.set(vivid::Layer::Tracking, vivid::Channel::JawOpen, 0.14f);
        }
        if (dt <= 0.0f || dt > 0.5f) face_.snap();
        else face_.advance(dt);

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
        if (!bundle_ || !bundle_->asset.head) return;
        const auto& nodes = bundle_->asset.head->nodes;
        std::map<std::string, int64_t> nameToZone;
        for (const auto& [zoneId, def] : profile.zones) {
            zoneToName_[zoneId] = def.name;
            if (!def.name.empty()) nameToZone[def.name] = zoneId;
        }
        auto findZone = [&](const char* semantic) -> int64_t {
            const auto it = nameToZone.find(semantic);
            return it == nameToZone.end() ? 0 : it->second;
        };
        auto matchZoneForNode = [&](const std::string& nodeName) -> int64_t {
            if (const auto it = nameToZone.find(nodeName); it != nameToZone.end()) return it->second;
            if (nodeName == "head" || nodeName == "jaw" || nodeName == "nose" ||
                nodeName == "neck" || nodeName == "teeth" || nodeName == "tongue" ||
                nodeName.find("cheek") != std::string::npos || nodeName.find("ear") != std::string::npos ||
                nodeName.find("Lip") != std::string::npos || nodeName.find("eye") != std::string::npos ||
                nodeName.find("Eye") != std::string::npos || nodeName.find("iris") != std::string::npos ||
                nodeName.find("cornea") != std::string::npos || nodeName.find("lid") != std::string::npos ||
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
    VividRigHandles rig_;
    VividWoundDeformer woundDeformer_;
    VividRagdollInstance ragdoll_;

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
    bool ragdollHandoverPending_ = false;
    float collapseProgress_ = 0.0f;
    float balanceShiftX_ = 1.0f;
    float limpFactor_ = 0.0f;
    float limpSideSign_ = 1.0f;
    int64_t impactZoneId_ = 0;
    render::float3 impactLocalDir_{0.0f, 0.0f, -1.0f};
    render::float3 pendingImpactWorldImpulse_{};
    float staggerTimer_ = 0.0f;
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
