#pragma once
// Combat Mech hydraulic stance, asymmetric limp, heavy armor recoil, detached armored part
// Box3D spawning, and groaning hydraulic Box3D topple handover for combat_mech.json.
// Reuses native solveTwoBoneIK (when articulated knee/foot nodes exist) and ArticulatedRagdoll.

#include "ArticulatedRagdoll.h"
#include "VividEnemyPose.h"
#include "engine/render/Animation.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct MechRigHandles {
    int root = -1;
    int chassis = -1;
    int reactorCore = -1;
    int cannonArmL = -1;
    int missilePodR = -1;
    int strutLegL = -1;
    int kneeL = -1;
    int footL = -1;
    int strutLegR = -1;
    int kneeR = -1;
    int footR = -1;

    void bindFromModel(const render::Model& model) {
        auto findAny = [&](std::initializer_list<const char*> names) -> int {
            for (const char* n : names) {
                const int idx = model.findNode(n);
                if (idx >= 0) return idx;
            }
            return -1;
        };
        root        = findAny({"root", "chassis", "body"});
        chassis     = findAny({"chassis", "pelvis", "body", "root"});
        reactorCore = findAny({"reactor_core", "core"});
        cannonArmL  = findAny({"cannon_arm_l", "arm_l", "upperarm_l"});
        missilePodR = findAny({"missile_pod_r", "pod_r", "upperarm_r"});
        strutLegL   = findAny({"strut_leg_l", "leg_l", "thigh_l"});
        kneeL       = findAny({"knee_l", "calf_l", "shin_l"});
        footL       = findAny({"foot_l", "ankle_l"});
        strutLegR   = findAny({"strut_leg_r", "leg_r", "thigh_r"});
        kneeR       = findAny({"knee_r", "calf_r", "shin_r"});
        footR       = findAny({"foot_r", "ankle_r"});
    }
};

enum class MechFallState : uint8_t {
    Operational     = 0,
    TopplingPhysics = 1,
    Wrecked         = 2
};

struct MechDetachedPartBody {
    int64_t zoneId = 0;
    uint32_t shardId = 0;
};

class MechPoseController final {
public:
    void init(const render::Model& model, const lib::mechanics::AnatomyProfileDef& profile) {
        rig_.bindFromModel(model);
        ragdollSpecs_ = ArticulatedRagdoll::buildCombatMechSpecs(model, profile);
        reset();
    }

    void reset() {
        ragdoll_.deactivate();
        fallState_ = MechFallState::Operational;
        dead_ = false;
        strideTime_ = 0.0f;
        animTime_ = 0.0f;
        limpFactor_ = 0.0f;
        balanceShiftX_ = 1.0f;
        recoilTimer_ = 0.0f;
        impactZoneId_ = 0;
        impactLocalDir_ = {0.0f, 0.0f, -1.0f};
        locomotionMilli_ = 1000;
        lostLeftStrut_ = false;
        lostRightStrut_ = false;
        lostCannonL_ = false;
        lostPodR_ = false;
    }

    // Consumes AnatomyStepResult to update hydraulic limp/recoil, spawn heavy Box3D detached
    // armored limbs, and initiate heavy Box3D topple upon leg sever or reactor destruction.
    void applyAnatomyOutcome(const lib::mechanics::AnatomyProfileDef& profile,
                             const lib::mechanics::AnatomyBodyState& anatomy,
                             const lib::mechanics::AnatomyStepResult& result,
                             SchismPhysicsWorld* physWorld,
                             const render::Model& model,
                             const render::mat4& bodyWorld,
                             const render::mat4& modelWorld,
                             const std::vector<render::mat4>& liveNodeWorld,
                             std::vector<MechDetachedPartBody>* outDetachedBodies = nullptr) {
        using namespace lib::mechanics;
        using namespace render;

        if (result.capabilities.slotsMilli.contains(1)) {
            locomotionMilli_ = result.capabilities.slotsMilli.at(1);
        }
        const auto& sup = result.capabilities.support;
        limpFactor_ = std::clamp(static_cast<float>(sup.limpFactorMilli) / 1000.0f, 0.0f, 1.0f);
        if (std::abs(sup.balanceShiftMilli.x.toDouble()) > 10.0) {
            balanceShiftX_ = (sup.balanceShiftMilli.x.toDouble() >= 0.0) ? 1.0f : -1.0f;
        }
        if (sup.lastImpactZoneId > 0) {
            impactZoneId_ = sup.lastImpactZoneId;
            const float3 rawDir{
                static_cast<float>(sup.lastImpactDirection.x.toDouble()),
                static_cast<float>(sup.lastImpactDirection.y.toDouble()),
                static_cast<float>(sup.lastImpactDirection.z.toDouble())
            };
            impactLocalDir_ = (length(rawDir) > 1e-4f) ? normalize(rawDir) : float3{0.0f, 0.0f, -1.0f};
        }
        if (!result.surfaceCues.empty() || !result.fractures.empty() || !result.severedFragments.empty()) {
            recoilTimer_ = std::max(recoilTimer_, result.capabilities.staggered ? 0.22f : 0.14f);
        }

        auto zoneDead = [&](int64_t zid) -> bool {
            const auto it = anatomy.zones.find(zid);
            return it != anatomy.zones.end() && !it->second.isAlive();
        };
        lostCannonL_    = zoneDead(3);
        lostPodR_       = zoneDead(4);
        lostLeftStrut_  = zoneDead(5);
        lostRightStrut_ = zoneDead(6);

        if (result.fatal || anatomy.dead) {
            dead_ = true;
            ragdoll_.setAliveMuscleTone(false);
        }

        const float3 worldImpactDir = normalize(bodyWorld.transformDir(impactLocalDir_));
        const float impulseMag = std::clamp(static_cast<float>(sup.lastImpactImpulseMilli) * 0.22f, 45.0f, 380.0f);
        const float3 worldImpulse = worldImpactDir * impulseMag + float3{0.0f, 22.0f, 0.0f};

        // Spawn heavy Box3D rigid bodies for newly detached armored parts (120-210 kg).
        if (physWorld != nullptr) {
            for (const auto& frag : result.severedFragments) {
                const float massKg = std::clamp(static_cast<float>(frag.totalMassMilli) * 0.001f, 12.0f, 600.0f);
                const float3 localVel{
                    static_cast<float>(frag.linearImpulse.x.toDouble()),
                    static_cast<float>(frag.linearImpulse.y.toDouble()),
                    static_cast<float>(frag.linearImpulse.z.toDouble())
                };
                float3 velW = bodyWorld.transformDir(localVel);
                const float spd = length(velW);
                if (spd > 6.5f) velW = velW * (6.5f / spd);
                else if (spd < 1.2f) velW = worldImpactDir * 2.2f;
                velW.y = std::clamp(velW.y + 1.1f, 0.4f, 3.5f);

                DynamicShardDesc sd;
                sd.material = SchismPhysicsMaterial::Metal;
                sd.massOverrideKg = massKg;
                sd.linearVelocity = velW;
                sd.angularVelocity = {1.8f * balanceShiftX_, 2.4f, -1.6f};
                sd.halfExtents = halfExtentsForZone(profile, frag.rootZoneId);
                sd.userTag = static_cast<uint32_t>(frag.rootZoneId);

                const int nodeIdx = nodeForZone(frag.rootZoneId);
                if (nodeIdx >= 0 && static_cast<std::size_t>(nodeIdx) < liveNodeWorld.size()) {
                    const mat4 nw = modelWorld * liveNodeWorld[static_cast<std::size_t>(nodeIdx)];
                    sd.position = {nw.m[12], nw.m[13], nw.m[14]};
                    sd.rotation = qnormalize(rotationOf(nw));
                } else {
                    const float3 locOrigin{
                        static_cast<float>(frag.localOrigin.x.toDouble()),
                        static_cast<float>(frag.localOrigin.y.toDouble()),
                        static_cast<float>(frag.localOrigin.z.toDouble())
                    };
                    sd.position = bodyWorld.transformPoint(locOrigin);
                }

                const uint32_t shardId = physWorld->spawnDynamicShard(sd);
                if (shardId != 0u && outDetachedBodies != nullptr) {
                    outDetachedBodies->push_back({frag.rootZoneId, shardId});
                }
            }
        }

        for (int64_t hiddenId : result.hiddenZoneIds) {
            (void)ragdoll_.detachZone(hiddenId);
        }

        const bool needsTopple =
            dead_ ||
            lostLeftStrut_ || lostRightStrut_ ||
            sup.collapseReason != AnatomyCollapseReason::None;

        if (ragdoll_.active()) {
            ragdoll_.applyImpactImpulse(impactZoneId_, worldImpulse);
        } else if (needsTopple && fallState_ == MechFallState::Operational) {
            if (physWorld != nullptr && !ragdollSpecs_.empty()) {
                // Heavy sideways gravitational topple torque toward the missing strut side.
                const float side = lostLeftStrut_ ? 1.0f : (lostRightStrut_ ? -1.0f : balanceShiftX_);
                const float3 toppleTorqueLocal{impactLocalDir_.z * 320.0f, 0.0f, -side * 680.0f};
                const float3 toppleTorqueWorld = bodyWorld.transformDir(toppleTorqueLocal);
                const float3 initVel = bodyWorld.transformDir({side * 0.45f, -0.35f, impactLocalDir_.z * 0.45f});

                if (ragdoll_.activate(*physWorld, model, ragdollSpecs_, anatomy, modelWorld,
                                      liveNodeWorld, !dead_, initVel, impactZoneId_,
                                      worldImpulse * 2.4f, toppleTorqueWorld)) {
                    fallState_ = MechFallState::TopplingPhysics;
                    return;
                }
            }
            fallState_ = MechFallState::Wrecked;
        }
    }

    // Evaluates hydraulic stance/limp/recoil or Box3D topple readback into `pose`.
    void evaluatePose(float dt,
                      const render::Model& model,
                      const render::mat4& modelWorld,
                      float moveSpeedRatio,
                      render::Pose& pose) {
        using namespace render;
        animTime_ += dt;
        recoilTimer_ = std::max(0.0f, recoilTimer_ - dt);

        if (fallState_ == MechFallState::TopplingPhysics && ragdoll_.active()) {
            ragdoll_.updateHydraulicDecay(dt);
            ragdoll_.syncToPose(dt, model, modelWorld, pose);
            return;
        }

        const float move = std::clamp(moveSpeedRatio, 0.0f, 1.0f);
        const float gaitRate = 2.65f - 0.95f * limpFactor_;
        strideTime_ += dt * gaitRate * move;

        const float s = std::sin(strideTime_);
        const float c = std::cos(strideTime_);
        const float stompDrop = -0.055f * std::abs(s) * move;
        const float idleBreath = 0.012f * std::sin(animTime_ * 1.8f);

        // 1) Heavy hydraulic chassis suspension + asymmetric limp list toward damaged strut.
        const float limpRoll = -balanceShiftX_ * 0.17f * limpFactor_;
        const float limpDip = -0.14f * limpFactor_ * (0.55f + 0.45f * std::max(0.0f, s * balanceShiftX_));
        VividEnemyPose::applyModelSpaceTranslation(
            model, pose, rig_.chassis, {0.0f, stompDrop + idleBreath + limpDip, 0.0f});
        VividEnemyPose::applyModelSpaceJointDelta(
            model, pose, rig_.chassis, {0, 0, 1}, limpRoll + 0.035f * s * move);
        VividEnemyPose::applyModelSpaceJointDelta(
            model, pose, rig_.chassis, {0, 1, 0}, -0.055f * c * move);

        // 2) Leg struts: hydraulic stepping (with limp hitch on damaged side) + optional 2-bone IK.
        const float leftAmp  = (balanceShiftX_ > 0.0f) ? (1.0f - 0.48f * limpFactor_) : 1.0f;
        const float rightAmp = (balanceShiftX_ < 0.0f) ? (1.0f - 0.48f * limpFactor_) : 1.0f;
        if (!lostLeftStrut_) {
            VividEnemyPose::applyModelSpaceJointDelta(model, pose, rig_.strutLegL, {1, 0, 0},  0.34f * s * move * leftAmp);
            VividEnemyPose::applyModelSpaceJointDelta(model, pose, rig_.kneeL,     {1, 0, 0}, -0.28f * std::max(0.0f, s) * move * leftAmp);
        }
        if (!lostRightStrut_) {
            VividEnemyPose::applyModelSpaceJointDelta(model, pose, rig_.strutLegR, {1, 0, 0}, -0.34f * s * move * rightAmp);
            VividEnemyPose::applyModelSpaceJointDelta(model, pose, rig_.kneeR,     {1, 0, 0}, -0.28f * std::max(0.0f, -s) * move * rightAmp);
        }

        // Plant stance feet via native solveTwoBoneIK when 2-bone strut chains exist.
        if ((rig_.kneeL >= 0 && rig_.footL >= 0) || (rig_.kneeR >= 0 && rig_.footR >= 0)) {
            std::vector<mat4> tmpWorld;
            worldMatrices(model, pose, tmpWorld);
            auto groundStrut = [&](int hip, int knee, int foot, bool lost, float sideSign) {
                if (lost || hip < 0 || knee < 0 || foot < 0 ||
                    static_cast<std::size_t>(foot) >= tmpWorld.size()) {
                    return;
                }
                const mat4& fm = tmpWorld[static_cast<std::size_t>(foot)];
                float3 target{fm.m[12], std::max(0.0f, fm.m[13]), fm.m[14]};
                if (move < 0.05f) {
                    target.y = model.bindWorld[static_cast<std::size_t>(foot)].m[13];
                }
                const float3 pole = target + float3{sideSign * 0.15f, 0.55f, 0.75f};
                solveTwoBoneIK(model, pose, tmpWorld, hip, knee, foot, target, pole, 0.85f);
            };
            groundStrut(rig_.strutLegL, rig_.kneeL, rig_.footL, lostLeftStrut_,  1.0f);
            groundStrut(rig_.strutLegR, rig_.kneeR, rig_.footR, lostRightStrut_, -1.0f);
        }

        // 3) Heavy damped armor recoil jolt (stiffer and shorter than organic flinch).
        if (recoilTimer_ > 0.0f) {
            const float u = std::clamp(recoilTimer_ / 0.22f, 0.0f, 1.0f);
            const float k = std::sin(u * 3.14159265f) * u;
            if (impactZoneId_ == 3 && !lostCannonL_) {
                VividEnemyPose::applyModelSpaceJointDelta(model, pose, rig_.cannonArmL, {1, 0, 0}, -0.28f * k);
                VividEnemyPose::applyModelSpaceJointDelta(model, pose, rig_.chassis,    {0, 1, 0}, -0.10f * k);
            } else if (impactZoneId_ == 4 && !lostPodR_) {
                VividEnemyPose::applyModelSpaceJointDelta(model, pose, rig_.missilePodR, {1, 0, 0}, -0.24f * k);
                VividEnemyPose::applyModelSpaceJointDelta(model, pose, rig_.chassis,     {0, 1, 0},  0.10f * k);
            } else {
                VividEnemyPose::applyModelSpaceJointDelta(model, pose, rig_.chassis, {1, 0, 0}, impactLocalDir_.z * 0.11f * k);
                VividEnemyPose::applyModelSpaceJointDelta(model, pose, rig_.chassis, {0, 0, 1}, -impactLocalDir_.x * 0.09f * k);
            }
        }
    }

    float speedMultiplier() const noexcept {
        if (fallState_ != MechFallState::Operational || dead_) {
            return 0.0f;
        }
        const float slotFrac = static_cast<float>(locomotionMilli_) / 1000.0f;
        return std::max(0.25f, slotFrac * (1.0f - 0.45f * limpFactor_));
    }

    MechFallState fallState() const noexcept { return fallState_; }
    bool isToppling() const noexcept { return fallState_ != MechFallState::Operational; }
    bool isRagdollActive() const noexcept { return ragdoll_.active(); }
    const MechRigHandles& rig() const noexcept { return rig_; }
    ArticulatedRagdoll& ragdoll() noexcept { return ragdoll_; }
    const ArticulatedRagdoll& ragdoll() const noexcept { return ragdoll_; }

private:
    int nodeForZone(int64_t zoneId) const noexcept {
        switch (zoneId) {
            case 1: return rig_.chassis;
            case 2: return rig_.reactorCore;
            case 3: return rig_.cannonArmL;
            case 4: return rig_.missilePodR;
            case 5: return rig_.strutLegL;
            case 6: return rig_.strutLegR;
            default: return -1;
        }
    }

    static render::float3 halfExtentsForZone(const lib::mechanics::AnatomyProfileDef& profile,
                                             int64_t zoneId) noexcept {
        const auto it = profile.zones.find(zoneId);
        if (it == profile.zones.end() || !it->second.hasLocalShape) {
            return {0.25f, 0.25f, 0.25f};
        }
        const auto& s = it->second.localShape;
        if (s.kind == lib::mechanics::ShapeKind::Box) {
            return {
                static_cast<float>(s.half.x.toDouble()),
                static_cast<float>(s.half.y.toDouble()),
                static_cast<float>(s.half.z.toDouble())
            };
        }
        if (s.kind == lib::mechanics::ShapeKind::Capsule) {
            const float r = std::max(0.08f, static_cast<float>(s.radius.toDouble()));
            const float dx = static_cast<float>((s.b.x - s.a.x).toDouble());
            const float dy = static_cast<float>((s.b.y - s.a.y).toDouble());
            const float dz = static_cast<float>((s.b.z - s.a.z).toDouble());
            const float halfLen = std::max(r, 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz));
            return {r, halfLen, r};
        }
        const float r = std::max(0.08f, static_cast<float>(s.radius.toDouble()));
        return {r, r, r};
    }

    MechRigHandles rig_{};
    std::vector<RagdollPartSpec> ragdollSpecs_;
    ArticulatedRagdoll ragdoll_;
    MechFallState fallState_ = MechFallState::Operational;
    bool dead_ = false;
    bool lostLeftStrut_ = false;
    bool lostRightStrut_ = false;
    bool lostCannonL_ = false;
    bool lostPodR_ = false;
    float strideTime_ = 0.0f;
    float animTime_ = 0.0f;
    float limpFactor_ = 0.0f;
    float balanceShiftX_ = 1.0f;
    float recoilTimer_ = 0.0f;
    int64_t impactZoneId_ = 0;
    render::float3 impactLocalDir_{0.0f, 0.0f, -1.0f};
    int32_t locomotionMilli_ = 1000;
};

} // namespace aiverse::demo::anatomy_fps
