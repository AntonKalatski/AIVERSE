#pragma once
// Articulated Box3D physics ragdoll and arena collider world for VividEnemyActor.
// Reuses AIVERSE's native box3d::box3d rigidbody/joint solver and official
// aiverse::lib::animation::blendPhysicalPose readback adapter.

#include "SofArenaLevel.h"
#include "VividEnemyPose.h"
#include "engine/animation/PhysicalPoseBlend.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <box3d/box3d.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aiverse::demo::anatomy_fps {

class VividRagdollWorld final {
public:
    VividRagdollWorld() = default;
    ~VividRagdollWorld() { shutdown(); }
    VividRagdollWorld(const VividRagdollWorld&) = delete;
    VividRagdollWorld& operator=(const VividRagdollWorld&) = delete;

    void init(const SofArenaLevel& level) {
        shutdown();
        b3WorldDef wdef = b3DefaultWorldDef();
        wdef.gravity = {0.0f, -9.81f, 0.0f};
        wdef.workerCount = 1u;
        world_ = b3CreateWorld(&wdef);
        if (!b3World_IsValid(world_)) {
            return;
        }

        // Static asphalt floor slab (top face strictly at y = 0.0).
        addStaticBox({0.0f, -0.5f, 0.0f}, {45.0f, 0.5f, 45.0f});
        // Perimeter walls + tactical arena cover boxes so ragdolls collide with real geometry.
        for (const auto& box : level.solids()) {
            const render::float3 c = (box.minPt + box.maxPt) * 0.5f;
            const render::float3 h = (box.maxPt - box.minPt) * 0.5f;
            if (h.x > 0.02f && h.y > 0.02f && h.z > 0.02f) {
                addStaticBox(c, h);
            }
        }
        accumulator_ = 0.0f;
    }

    void shutdown() {
        if (b3World_IsValid(world_)) {
            b3DestroyWorld(world_);
            world_ = {};
        }
        accumulator_ = 0.0f;
    }

    void step(float dt) {
        if (!b3World_IsValid(world_) || dt <= 0.0f) {
            return;
        }
        constexpr float kFixedStep = 1.0f / 60.0f;
        accumulator_ = std::min(accumulator_ + dt, 0.1f);
        int sub = 0;
        while (accumulator_ >= kFixedStep && sub < 4) {
            b3World_Step(world_, kFixedStep, 4);
            accumulator_ -= kFixedStep;
            ++sub;
        }
    }

    b3WorldId handle() const noexcept { return world_; }
    bool valid() const noexcept { return b3World_IsValid(world_); }

    int allocateActorGroup() noexcept {
        return ++nextActorGroup_;
    }

private:
    void addStaticBox(render::float3 center, render::float3 half) {
        b3BodyDef bd = b3DefaultBodyDef();
        bd.type = b3_staticBody;
        bd.position = {center.x, center.y, center.z};
        const b3BodyId body = b3CreateBody(world_, &bd);
        if (!b3Body_IsValid(body)) {
            return;
        }
        b3ShapeDef sd = b3DefaultShapeDef();
        sd.baseMaterial.friction = 0.72f;
        sd.baseMaterial.restitution = 0.06f;
        const b3BoxHull hull = b3MakeBoxHull(half.x, half.y, half.z);
        (void)b3CreateHullShape(body, &sd, &hull.base);
    }

    b3WorldId world_{};
    float accumulator_ = 0.0f;
    int nextActorGroup_ = 10;
};

class VividRagdollInstance final {
public:
    static constexpr int kPartCount = 12;

    ~VividRagdollInstance() { deactivate(); }

    bool active() const noexcept { return active_; }

    void deactivate() {
        if (!active_) {
            return;
        }
        for (auto& p : parts_) {
            if (b3Joint_IsValid(p.joint)) {
                b3DestroyJoint(p.joint, false);
                p.joint = {};
            }
        }
        for (auto& p : parts_) {
            if (b3Body_IsValid(p.body)) {
                b3DestroyBody(p.body);
                p.body = {};
            }
            p.alive = false;
        }
        world_ = {};
        active_ = false;
        blendWeight_ = 0.0f;
    }

    // Spawns articulated Box3D rigid bodies & anatomical cone/twist-limited joints directly
    // from the actor's live VIVID bone transforms for a zero-pop handover.
    bool activate(VividRagdollWorld& ragWorld,
                  const render::Model& model,
                  const VividRigHandles& rig,
                  const lib::mechanics::AnatomyBodyState& anatomy,
                  const render::mat4& modelWorld,
                  const std::vector<render::mat4>& facePose,
                  bool aliveMuscleTone,
                  render::float3 initialLinearVel,
                  int64_t impactZoneId,
                  render::float3 impactWorldImpulse) {
        using namespace render;
        deactivate();
        if (!ragWorld.valid() || facePose.size() < model.nodes.size()) {
            return false;
        }
        world_ = ragWorld.handle();
        const int groupIdx = -ragWorld.allocateActorGroup();

        struct PartSpec {
            int nodeIdx;
            int childHintIdx;
            int parentPart;
            int64_t zoneId;
            float fallbackLen;
            float radius;
            float coneAngle;
            float twistLimit;
            float massDensity;
        };

        const std::array<PartSpec, kPartCount> specs = {{
            {rig.pelvis,    rig.spine02,  -1, 1,  0.18f, 0.115f, 0.00f, 0.00f, 1150.0f},
            {rig.spine02,   rig.spine03,   0, 2,  0.18f, 0.110f, 0.42f, 0.35f, 1050.0f},
            {rig.spine03,   rig.neck,      1, 3,  0.22f, 0.125f, 0.45f, 0.35f, 1150.0f},
            {rig.head,      -1,            2, 4,  0.17f, 0.095f, 0.68f, 0.55f,  950.0f},
            {rig.upperArmL, rig.lowerArmL, 2, 5,  0.26f, 0.052f, 1.25f, 0.65f,  850.0f},
            {rig.lowerArmL, -1,            4, 6,  0.24f, 0.044f, 0.95f, 0.25f,  800.0f},
            {rig.upperArmR, rig.lowerArmR, 2, 8,  0.26f, 0.052f, 1.25f, 0.65f,  850.0f},
            {rig.lowerArmR, -1,            6, 9,  0.24f, 0.044f, 0.95f, 0.25f,  800.0f},
            {rig.thighL,    rig.calfL,     0, 11, 0.38f, 0.075f, 1.05f, 0.45f, 1000.0f},
            {rig.calfL,     rig.footL,     8, 12, 0.38f, 0.056f, 0.90f, 0.20f,  900.0f},
            {rig.thighR,    rig.calfR,     0, 13, 0.38f, 0.075f, 1.05f, 0.45f, 1000.0f},
            {rig.calfR,     rig.footR,    10, 14, 0.38f, 0.056f, 0.90f, 0.20f,  900.0f}
        }};

        auto isZoneAlive = [&](int64_t zid) -> bool {
            const auto it = anatomy.zones.find(zid);
            return it == anatomy.zones.end() || it->second.isAlive();
        };

        auto nodeWorldPos = [&](int idx) -> float3 {
            const mat4 m = modelWorld * facePose[static_cast<std::size_t>(idx)];
            return {m.m[12], m.m[13], m.m[14]};
        };
        auto nodeWorldRot = [&](int idx) -> quat {
            return qnormalize(rotationOf(modelWorld * facePose[static_cast<std::size_t>(idx)]));
        };

        for (int i = 0; i < kPartCount; ++i) {
            const auto& sp = specs[static_cast<std::size_t>(i)];
            auto& pt = parts_[static_cast<std::size_t>(i)];
            pt = {};
            pt.nodeIdx = sp.nodeIdx;
            pt.parentPart = sp.parentPart;
            pt.zoneId = sp.zoneId;

            if (sp.nodeIdx < 0 || static_cast<std::size_t>(sp.nodeIdx) >= facePose.size()) {
                continue;
            }
            if (!isZoneAlive(sp.zoneId)) {
                continue;
            }
            if (sp.parentPart >= 0 && !parts_[static_cast<std::size_t>(sp.parentPart)].alive) {
                continue;
            }

            const float3 jPos = nodeWorldPos(sp.nodeIdx);
            const quat jRot = nodeWorldRot(sp.nodeIdx);
            float3 endPos = jPos + float3{0.0f, (sp.zoneId <= 4) ? sp.fallbackLen : -sp.fallbackLen, 0.0f};
            if (sp.childHintIdx >= 0 && static_cast<std::size_t>(sp.childHintIdx) < facePose.size()) {
                const float3 cPos = nodeWorldPos(sp.childHintIdx);
                if (length(cPos - jPos) > 0.04f) {
                    endPos = cPos;
                }
            }

            const float3 centerWorld = (jPos + endPos) * 0.5f;
            const float3 safeCenter{centerWorld.x, std::max(sp.radius + 0.02f, centerWorld.y), centerWorld.z};

            b3BodyDef bd = b3DefaultBodyDef();
            bd.type = b3_dynamicBody;
            bd.position = {safeCenter.x, safeCenter.y, safeCenter.z};
            bd.rotation = toB3Quat(jRot);
            bd.linearVelocity = {initialLinearVel.x, initialLinearVel.y, initialLinearVel.z};
            bd.linearDamping = 0.65f;
            bd.angularDamping = 2.6f;
            bd.enableSleep = true;

            pt.body = b3CreateBody(world_, &bd);
            if (!b3Body_IsValid(pt.body)) {
                continue;
            }

            // Compute capsule endpoints inside the body's local frame (body.q == jRot).
            const quat invJ = qconjugate(jRot);
            const float3 c1Local = invJ.rotate(jPos - centerWorld);
            const float3 c2Local = invJ.rotate(endPos - centerWorld);
            const float segLen = length(c2Local - c1Local);
            const float3 mid = (c1Local + c2Local) * 0.5f;
            const float shrink = segLen > sp.radius * 1.4f ? 0.78f : 0.45f;
            const float3 p1 = mid + (c1Local - mid) * shrink;
            const float3 p2 = mid + (c2Local - mid) * shrink;

            b3ShapeDef sd = b3DefaultShapeDef();
            sd.density = sp.massDensity;
            sd.baseMaterial.friction = 0.68f;
            sd.baseMaterial.restitution = 0.06f;
            sd.filter.groupIndex = groupIdx;

            b3Capsule cap{};
            cap.center1 = {p1.x, p1.y, p1.z};
            cap.center2 = {p2.x, p2.y, p2.z};
            cap.radius = sp.radius;
            (void)b3CreateCapsuleShape(pt.body, &sd, &cap);

            // Offset from body COM back to the bone's joint pivot in body-local coordinates.
            pt.jointOffsetLocal = c1Local;
            pt.alive = true;

            if (sp.parentPart >= 0 && parts_[static_cast<std::size_t>(sp.parentPart)].alive) {
                const auto& par = parts_[static_cast<std::size_t>(sp.parentPart)];
                const b3WorldTransform tA = b3Body_GetTransform(par.body);
                const b3WorldTransform tB = b3Body_GetTransform(pt.body);
                const quat qA = fromB3Quat(tA.q);
                const quat qB = fromB3Quat(tB.q);
                const float3 pA{tA.p.x, tA.p.y, tA.p.z};
                const float3 pB{tB.p.x, tB.p.y, tB.p.z};
                const float3 locA = qconjugate(qA).rotate(jPos - pA);
                const float3 locB = qconjugate(qB).rotate(jPos - pB);

                b3SphericalJointDef jd = b3DefaultSphericalJointDef();
                jd.base.bodyIdA = par.body;
                jd.base.bodyIdB = pt.body;
                jd.base.localFrameA.p = {locA.x, locA.y, locA.z};
                jd.base.localFrameA.q = toB3Quat(qnormalize(qconjugate(qA) * jRot));
                jd.base.localFrameB.p = {locB.x, locB.y, locB.z};
                jd.base.localFrameB.q = toB3Quat(qnormalize(qconjugate(qB) * jRot));
                jd.enableConeLimit = true;
                jd.coneAngle = sp.coneAngle;
                jd.enableTwistLimit = true;
                jd.lowerTwistAngle = -sp.twistLimit;
                jd.upperTwistAngle = sp.twistLimit;
                jd.enableSpring = aliveMuscleTone;
                jd.hertz = aliveMuscleTone ? 1.8f : 0.0f;
                jd.dampingRatio = 0.85f;
                jd.targetRotation = b3Quat_identity;
                pt.joint = b3CreateSphericalJoint(world_, &jd);
            }
        }

        if (!parts_[0].alive) {
            deactivate();
            return false;
        }
        active_ = true;
        blendWeight_ = 0.0f;
        applyImpactImpulse(impactZoneId, impactWorldImpulse);
        return true;
    }

    void setAliveMuscleTone(bool alive) {
        if (!active_) {
            return;
        }
        for (const auto& p : parts_) {
            if (p.alive && b3Joint_IsValid(p.joint)) {
                b3SphericalJoint_EnableSpring(p.joint, alive);
            }
        }
    }

    void applyImpactImpulse(int64_t zoneId, render::float3 worldImpulse) {
        if (!active_ || render::length(worldImpulse) < 1e-4f) {
            return;
        }
        b3BodyId target = parts_[0].alive ? parts_[0].body : b3BodyId{};
        for (const auto& p : parts_) {
            if (p.alive && p.zoneId == zoneId && b3Body_IsValid(p.body)) {
                target = p.body;
                break;
            }
        }
        if (b3Body_IsValid(target)) {
            b3Body_ApplyLinearImpulseToCenter(
                target, {worldImpulse.x, worldImpulse.y, worldImpulse.z}, true);
        }
    }

    void detachZone(int64_t zoneId) {
        if (!active_) {
            return;
        }
        for (int i = 0; i < kPartCount; ++i) {
            auto& p = parts_[static_cast<std::size_t>(i)];
            if (!p.alive) {
                continue;
            }
            const bool parentDead = p.parentPart >= 0 && !parts_[static_cast<std::size_t>(p.parentPart)].alive;
            if (p.zoneId == zoneId || parentDead) {
                if (b3Joint_IsValid(p.joint)) {
                    b3DestroyJoint(p.joint, true);
                    p.joint = {};
                }
                if (b3Body_IsValid(p.body)) {
                    b3DestroyBody(p.body);
                    p.body = {};
                }
                p.alive = false;
            }
        }
    }

    render::float3 pelvisWorldPos(render::float3 fallback) const noexcept {
        if (!active_ || !parts_[0].alive || !b3Body_IsValid(parts_[0].body)) {
            return fallback;
        }
        const b3WorldTransform t = b3Body_GetTransform(parts_[0].body);
        const render::quat q = fromB3Quat(t.q);
        const render::float3 p{t.p.x, t.p.y, t.p.z};
        return p + q.rotate(parts_[0].jointOffsetLocal);
    }

    // Reads Box3D bone transforms back into a skeleton Pose and blends via the engine's
    // canonical aiverse::lib::animation::blendPhysicalPose adapter.
    void syncToPose(float dt,
                    const render::Model& model,
                    const render::mat4& modelWorld,
                    render::Pose& pose) {
        using namespace render;
        if (!active_ || !parts_[0].alive) {
            return;
        }
        blendWeight_ = std::min(1.0f, blendWeight_ + std::max(0.016f, dt) * 6.5f);

        Pose physPose = pose;
        std::vector<mat4> curWorld;
        worldMatrices(model, physPose, curWorld);

        const mat4 invModelWorld = modelWorld.inverse();
        const quat invModelWorldQ = qconjugate(qnormalize(rotationOf(modelWorld)));

        for (int i = 0; i < kPartCount; ++i) {
            const auto& pt = parts_[static_cast<std::size_t>(i)];
            if (!pt.alive || pt.nodeIdx < 0 ||
                static_cast<std::size_t>(pt.nodeIdx) >= physPose.size() ||
                !b3Body_IsValid(pt.body)) {
                continue;
            }
            const b3WorldTransform bt = b3Body_GetTransform(pt.body);
            const quat bodyWorldQ = fromB3Quat(bt.q);
            const float3 bodyWorldP{bt.p.x, bt.p.y, bt.p.z};
            const float3 jointWorldP = bodyWorldP + bodyWorldQ.rotate(pt.jointOffsetLocal);

            const int parentNode = model.nodes[static_cast<std::size_t>(pt.nodeIdx)].parent;
            const mat4 parentModelM = (parentNode >= 0 && static_cast<std::size_t>(parentNode) < curWorld.size())
                ? curWorld[static_cast<std::size_t>(parentNode)]
                : mat4::identity();
            const quat parentModelQ = qnormalize(rotationOf(parentModelM));
            const quat desiredModelQ = qnormalize(invModelWorldQ * bodyWorldQ);
            physPose[static_cast<std::size_t>(pt.nodeIdx)].r =
                qnormalize(qconjugate(parentModelQ) * desiredModelQ);

            if (i == 0) {
                const float3 jointModelP = invModelWorld.transformPoint(jointWorldP);
                physPose[static_cast<std::size_t>(pt.nodeIdx)].t =
                    parentModelM.inverse().transformPoint(jointModelP);
            }
            worldMatrices(model, physPose, curWorld);
        }

        (void)lib::animation::blendPhysicalPose(pose, physPose, {}, blendWeight_);
    }

private:
    struct RagPart {
        int nodeIdx = -1;
        int parentPart = -1;
        int64_t zoneId = 0;
        b3BodyId body{};
        b3JointId joint{};
        render::float3 jointOffsetLocal{};
        bool alive = false;
    };

    static b3Quat toB3Quat(render::quat q) noexcept {
        const render::quat n = render::qnormalize(q);
        return {{n.x, n.y, n.z}, n.w};
    }

    static render::quat fromB3Quat(b3Quat q) noexcept {
        return render::qnormalize({q.v.x, q.v.y, q.v.z, q.s});
    }

    static render::quat qconjugate(render::quat q) noexcept {
        return {-q.x, -q.y, -q.z, q.w};
    }

    b3WorldId world_{};
    std::array<RagPart, kPartCount> parts_{};
    bool active_ = false;
    float blendWeight_ = 0.0f;
};

} // namespace aiverse::demo::anatomy_fps
