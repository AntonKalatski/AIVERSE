#pragma once
// Data-driven articulated Box3D ragdoll supporting heterogeneous Schism archetypes
// (VIVID Humanoid, Combat Mech heavy rigid limbs, and 6/8-legged Spider / Quadruped).
// Reads back bone transforms via the canonical aiverse::lib::animation::blendPhysicalPose adapter.

#include "SchismPhysicsWorld.h"
#include "VividEnemyPose.h"
#include "engine/animation/PhysicalPoseBlend.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

enum class RagdollShapeKind : uint8_t {
    Capsule = 0,
    Box     = 1,
    Sphere  = 2
};

enum class RagdollJointKind : uint8_t {
    None      = 0,
    Spherical = 1,
    Revolute  = 2,
    Weld      = 3
};

struct RagdollPartSpec {
    int nodeIdx = -1;
    int childHintIdx = -1;
    int parentPart = -1;
    int64_t zoneId = 0;
    RagdollShapeKind shapeKind = RagdollShapeKind::Capsule;
    RagdollJointKind jointKind = RagdollJointKind::Spherical;
    float fallbackLen = 0.25f;
    float radius = 0.08f;
    render::float3 boxHalfExtents{0.15f, 0.15f, 0.15f};
    render::float3 hingeAxisLocal{1.0f, 0.0f, 0.0f};
    float coneOrUpperLimit = 0.90f;
    float twistOrLowerLimit = 0.40f;
    float massDensity = 1000.0f;
    float massOverrideKg = 0.0f;
    float linearDamping = 0.65f;
    float angularDamping = 2.60f;
    float springHertz = 1.8f;
    float springDamping = 0.85f;
    float motorMaxTorque = 0.0f;
    SchismPhysicsMaterial material = SchismPhysicsMaterial::Organic;
};

struct DetachedRagdollPartSnapshot {
    int64_t zoneId = 0;
    int nodeIdx = -1;
    render::float3 position{};
    render::quat rotation{};
    render::float3 linearVelocity{};
    render::float3 angularVelocity{};
    float massKg = 10.0f;
};

class ArticulatedRagdoll final {
public:
    ~ArticulatedRagdoll() { deactivate(); }

    bool active() const noexcept { return active_; }

    // Canonical 12-part VIVID Humanoid ragdoll spec.
    static std::vector<RagdollPartSpec> buildHumanoidSpecs(const VividRigHandles& rig) {
        auto mk = [](int node, int child, int par, int64_t zid,
                     float len, float rad, float cone, float twist, float dens) {
            RagdollPartSpec sp;
            sp.nodeIdx = node;
            sp.childHintIdx = child;
            sp.parentPart = par;
            sp.zoneId = zid;
            sp.shapeKind = RagdollShapeKind::Capsule;
            sp.jointKind = (par < 0) ? RagdollJointKind::None : RagdollJointKind::Spherical;
            sp.fallbackLen = len;
            sp.radius = rad;
            sp.coneOrUpperLimit = cone;
            sp.twistOrLowerLimit = twist;
            sp.massDensity = dens;
            sp.material = SchismPhysicsMaterial::Organic;
            return sp;
        };
        return {
            mk(rig.pelvis,    rig.spine02,  -1, 1,  0.18f, 0.115f, 0.00f, 0.00f, 1150.0f),
            mk(rig.spine02,   rig.spine03,   0, 2,  0.18f, 0.110f, 0.42f, 0.35f, 1050.0f),
            mk(rig.spine03,   rig.neck,      1, 3,  0.22f, 0.125f, 0.45f, 0.35f, 1150.0f),
            mk(rig.head,      -1,            2, 4,  0.17f, 0.095f, 0.68f, 0.55f,  950.0f),
            mk(rig.upperArmL, rig.lowerArmL, 2, 5,  0.26f, 0.052f, 1.25f, 0.65f,  850.0f),
            mk(rig.lowerArmL, -1,            4, 6,  0.24f, 0.044f, 0.95f, 0.25f,  800.0f),
            mk(rig.upperArmR, rig.lowerArmR, 2, 8,  0.26f, 0.052f, 1.25f, 0.65f,  850.0f),
            mk(rig.lowerArmR, -1,            6, 9,  0.24f, 0.044f, 0.95f, 0.25f,  800.0f),
            mk(rig.thighL,    rig.calfL,     0, 11, 0.38f, 0.075f, 1.05f, 0.45f, 1000.0f),
            mk(rig.calfL,     rig.footL,     8, 12, 0.38f, 0.056f, 0.90f, 0.20f,  900.0f),
            mk(rig.thighR,    rig.calfR,     0, 13, 0.38f, 0.075f, 1.05f, 0.45f, 1000.0f),
            mk(rig.calfR,     rig.footR,    10, 14, 0.38f, 0.056f, 0.90f, 0.20f,  900.0f)
        };
    }

    // Heavy armored Combat Mech ragdoll spec matching combat_mech.json (6 zones + optional knee nodes).
    static std::vector<RagdollPartSpec> buildCombatMechSpecs(
        const render::Model& model,
        const lib::mechanics::AnatomyProfileDef& profile) {
        auto findZoneMass = [&](int64_t zid, float fallbackKg) -> float {
            const auto it = profile.zones.find(zid);
            if (it == profile.zones.end() || it->second.massMilli <= 0) {
                return fallbackKg;
            }
            return std::clamp(static_cast<float>(it->second.massMilli) * 0.001f, 5.0f, 2500.0f);
        };
        auto findAnyNode = [&](std::initializer_list<const char*> names) -> int {
            for (const char* n : names) {
                const int idx = model.findNode(n);
                if (idx >= 0) return idx;
            }
            return -1;
        };

        std::vector<RagdollPartSpec> specs;
        const int chassisNode = findAnyNode({"chassis", "pelvis", "root", "body"});
        if (chassisNode < 0) {
            return specs;
        }

        // Part 0: heavy armored chassis box (800 kg).
        {
            RagdollPartSpec sp;
            sp.nodeIdx = chassisNode;
            sp.parentPart = -1;
            sp.zoneId = 1;
            sp.shapeKind = RagdollShapeKind::Box;
            sp.jointKind = RagdollJointKind::None;
            sp.boxHalfExtents = {0.72f, 0.56f, 0.62f};
            sp.massDensity = 2400.0f;
            sp.massOverrideKg = findZoneMass(1, 800.0f);
            sp.linearDamping = 0.22f;
            sp.angularDamping = 0.85f;
            sp.material = SchismPhysicsMaterial::Metal;
            specs.push_back(sp);
        }

        // Reactor core (welded inside chassis).
        if (const int coreNode = findAnyNode({"reactor_core", "core"}); coreNode >= 0) {
            RagdollPartSpec sp;
            sp.nodeIdx = coreNode;
            sp.parentPart = 0;
            sp.zoneId = 2;
            sp.shapeKind = RagdollShapeKind::Sphere;
            sp.jointKind = RagdollJointKind::Weld;
            sp.radius = 0.30f;
            sp.massDensity = 2800.0f;
            sp.massOverrideKg = findZoneMass(2, 220.0f);
            sp.linearDamping = 0.25f;
            sp.angularDamping = 0.90f;
            sp.material = SchismPhysicsMaterial::Metal;
            specs.push_back(sp);
        }

        // Left cannon arm (stiff revolute shoulder pivot).
        if (const int armL = findAnyNode({"cannon_arm_l", "arm_l"}); armL >= 0) {
            RagdollPartSpec sp;
            sp.nodeIdx = armL;
            sp.parentPart = 0;
            sp.zoneId = 3;
            sp.shapeKind = RagdollShapeKind::Capsule;
            sp.jointKind = RagdollJointKind::Revolute;
            sp.fallbackLen = 0.65f;
            sp.radius = 0.20f;
            sp.hingeAxisLocal = {1.0f, 0.0f, 0.0f};
            sp.twistOrLowerLimit = -0.55f;
            sp.coneOrUpperLimit = 0.70f;
            sp.massDensity = 2600.0f;
            sp.massOverrideKg = findZoneMass(3, 140.0f);
            sp.linearDamping = 0.25f;
            sp.angularDamping = 1.10f;
            sp.springHertz = 3.2f;
            sp.springDamping = 0.92f;
            sp.motorMaxTorque = 180.0f;
            sp.material = SchismPhysicsMaterial::Metal;
            specs.push_back(sp);
        }

        // Right missile pod (rigid welded shoulder mount).
        if (const int podR = findAnyNode({"missile_pod_r", "pod_r"}); podR >= 0) {
            RagdollPartSpec sp;
            sp.nodeIdx = podR;
            sp.parentPart = 0;
            sp.zoneId = 4;
            sp.shapeKind = RagdollShapeKind::Box;
            sp.jointKind = RagdollJointKind::Weld;
            sp.boxHalfExtents = {0.26f, 0.24f, 0.30f};
            sp.massDensity = 2400.0f;
            sp.massOverrideKg = findZoneMass(4, 120.0f);
            sp.linearDamping = 0.25f;
            sp.angularDamping = 0.90f;
            sp.material = SchismPhysicsMaterial::Metal;
            specs.push_back(sp);
        }

        // Left & right hydraulic leg struts (damped revolute hip pitch joints).
        auto addStrut = [&](std::initializer_list<const char*> hipNames,
                            std::initializer_list<const char*> footNames,
                            int64_t zid) {
            const int legNode = findAnyNode(hipNames);
            if (legNode < 0) return;
            RagdollPartSpec sp;
            sp.nodeIdx = legNode;
            sp.childHintIdx = findAnyNode(footNames);
            sp.parentPart = 0;
            sp.zoneId = zid;
            sp.shapeKind = RagdollShapeKind::Capsule;
            sp.jointKind = RagdollJointKind::Revolute;
            sp.fallbackLen = 1.05f;
            sp.radius = 0.21f;
            sp.hingeAxisLocal = {1.0f, 0.0f, 0.0f};
            sp.twistOrLowerLimit = -0.65f;
            sp.coneOrUpperLimit = 0.85f;
            sp.massDensity = 2800.0f;
            sp.massOverrideKg = findZoneMass(zid, 210.0f);
            sp.linearDamping = 0.25f;
            sp.angularDamping = 1.35f;
            sp.springHertz = 2.6f;
            sp.springDamping = 0.95f;
            sp.motorMaxTorque = 420.0f;
            sp.material = SchismPhysicsMaterial::Metal;
            specs.push_back(sp);
        };
        addStrut({"strut_leg_l", "leg_l", "thigh_l"}, {"foot_l", "ankle_l"}, 5);
        addStrut({"strut_leg_r", "leg_r", "thigh_r"}, {"foot_r", "ankle_r"}, 6);
        return specs;
    }

    struct SpiderLegChainDesc {
        int hipNode = -1;
        int kneeNode = -1;
        int footNode = -1;
        int64_t zoneId = 0;
    };

    // Articulated Spider / Quadruped ragdoll spec from explicit leg chains (works for any naming).
    static std::vector<RagdollPartSpec> buildSpiderSpecs(
        const render::Model& model,
        const std::vector<SpiderLegChainDesc>& legChains,
        int64_t bodyZoneId = 1) {
        std::vector<RagdollPartSpec> specs;
        int bodyNode = model.findNode("body");
        if (bodyNode < 0) bodyNode = model.findNode("cephalothorax");
        if (bodyNode < 0 && !model.nodes.empty()) bodyNode = 0;
        if (bodyNode < 0) {
            return specs;
        }

        {
            RagdollPartSpec sp;
            sp.nodeIdx = bodyNode;
            sp.parentPart = -1;
            sp.zoneId = bodyZoneId;
            sp.shapeKind = RagdollShapeKind::Box;
            sp.jointKind = RagdollJointKind::None;
            sp.boxHalfExtents = {0.26f, 0.16f, 0.38f};
            sp.massDensity = 1350.0f;
            sp.linearDamping = 0.45f;
            sp.angularDamping = 1.80f;
            sp.material = SchismPhysicsMaterial::Chitin;
            specs.push_back(sp);
        }

        for (const auto& chain : legChains) {
            if (chain.hipNode < 0 || chain.kneeNode < 0) {
                continue;
            }
            const int femurPart = static_cast<int>(specs.size());

            RagdollPartSpec femur;
            femur.nodeIdx = chain.hipNode;
            femur.childHintIdx = chain.kneeNode;
            femur.parentPart = 0;
            femur.zoneId = chain.zoneId;
            femur.shapeKind = RagdollShapeKind::Capsule;
            femur.jointKind = RagdollJointKind::Spherical;
            femur.fallbackLen = 0.36f;
            femur.radius = 0.042f;
            femur.coneOrUpperLimit = 0.95f;
            femur.twistOrLowerLimit = 0.30f;
            femur.massDensity = 1250.0f;
            femur.linearDamping = 0.55f;
            femur.angularDamping = 2.20f;
            femur.springHertz = 2.0f;
            femur.springDamping = 0.90f;
            femur.material = SchismPhysicsMaterial::Chitin;
            specs.push_back(femur);

            RagdollPartSpec tibia;
            tibia.nodeIdx = chain.kneeNode;
            tibia.childHintIdx = chain.footNode;
            tibia.parentPart = femurPart;
            tibia.zoneId = chain.zoneId;
            tibia.shapeKind = RagdollShapeKind::Capsule;
            tibia.jointKind = RagdollJointKind::Spherical;
            tibia.fallbackLen = 0.42f;
            tibia.radius = 0.032f;
            tibia.coneOrUpperLimit = 1.10f;
            tibia.twistOrLowerLimit = 0.20f;
            tibia.massDensity = 1150.0f;
            tibia.linearDamping = 0.55f;
            tibia.angularDamping = 2.40f;
            tibia.springHertz = 1.6f;
            tibia.springDamping = 0.90f;
            tibia.material = SchismPhysicsMaterial::Chitin;
            specs.push_back(tibia);
        }
        return specs;
    }

    // Convenience overload matching spider_showcase.py hip{i}/knee{i}/foot{i} naming.
    static std::vector<RagdollPartSpec> buildSpiderSpecs(
        const render::Model& model,
        const std::vector<int64_t>& legZoneIds,
        int64_t bodyZoneId = 1) {
        std::vector<SpiderLegChainDesc> chains;
        chains.reserve(legZoneIds.size());
        for (std::size_t i = 0; i < legZoneIds.size(); ++i) {
            const std::string idxStr = std::to_string(i);
            chains.push_back({
                model.findNode("hip" + idxStr),
                model.findNode("knee" + idxStr),
                model.findNode("foot" + idxStr),
                legZoneIds[i]
            });
        }
        return buildSpiderSpecs(model, chains, bodyZoneId);
    }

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
        parts_.clear();
        world_ = {};
        active_ = false;
        blendWeight_ = 0.0f;
        hydraulicTimer_ = 0.0f;
    }

    bool activate(SchismPhysicsWorld& physWorld,
                  const render::Model& model,
                  const std::vector<RagdollPartSpec>& specs,
                  const lib::mechanics::AnatomyBodyState& anatomy,
                  const render::mat4& modelWorld,
                  const std::vector<render::mat4>& liveNodeWorld,
                  bool aliveMuscleTone,
                  render::float3 initialLinearVel,
                  int64_t impactZoneId,
                  render::float3 impactWorldImpulse,
                  render::float3 toppleTorqueImpulse = {}) {
        using namespace render;
        deactivate();
        if (!physWorld.valid() || specs.empty() || liveNodeWorld.size() < model.nodes.size()) {
            return false;
        }
        world_ = physWorld.handle();
        const int groupIdx = -physWorld.allocateActorGroup();
        parts_.resize(specs.size());

        auto isZoneAlive = [&](int64_t zid) -> bool {
            if (zid <= 0) return true;
            const auto it = anatomy.zones.find(zid);
            return it == anatomy.zones.end() || it->second.isAlive();
        };
        auto nodeWorldPos = [&](int idx) -> float3 {
            const mat4 m = modelWorld * liveNodeWorld[static_cast<std::size_t>(idx)];
            return {m.m[12], m.m[13], m.m[14]};
        };
        auto nodeWorldRot = [&](int idx) -> quat {
            return qnormalize(rotationOf(modelWorld * liveNodeWorld[static_cast<std::size_t>(idx)]));
        };

        for (std::size_t i = 0; i < specs.size(); ++i) {
            const auto& sp = specs[i];
            auto& pt = parts_[i];
            pt = {};
            pt.nodeIdx = sp.nodeIdx;
            pt.parentPart = sp.parentPart;
            pt.zoneId = sp.zoneId;
            pt.jointKind = sp.jointKind;
            pt.baseSpringHertz = sp.springHertz;
            pt.baseMotorTorque = sp.motorMaxTorque;

            if (sp.nodeIdx < 0 || static_cast<std::size_t>(sp.nodeIdx) >= liveNodeWorld.size()) {
                continue;
            }
            if (!isZoneAlive(sp.zoneId)) {
                continue;
            }
            if (sp.parentPart >= 0 &&
                (static_cast<std::size_t>(sp.parentPart) >= parts_.size() ||
                 !parts_[static_cast<std::size_t>(sp.parentPart)].alive)) {
                continue;
            }

            const float3 jPos = nodeWorldPos(sp.nodeIdx);
            const quat jRot = nodeWorldRot(sp.nodeIdx);
            float3 centerWorld = jPos;
            float3 endPos = jPos + float3{0.0f, -sp.fallbackLen, 0.0f};
            if (sp.shapeKind == RagdollShapeKind::Capsule) {
                if (sp.childHintIdx >= 0 && static_cast<std::size_t>(sp.childHintIdx) < liveNodeWorld.size()) {
                    const float3 cPos = nodeWorldPos(sp.childHintIdx);
                    if (length(cPos - jPos) > 0.04f) {
                        endPos = cPos;
                    }
                } else if (sp.zoneId <= 4 && sp.material == SchismPhysicsMaterial::Organic) {
                    endPos = jPos + float3{0.0f, sp.fallbackLen, 0.0f};
                }
                centerWorld = (jPos + endPos) * 0.5f;
            }

            const float minY = (sp.shapeKind == RagdollShapeKind::Box)
                ? (std::max(SchismPhysicsWorld::kMinHalfExtent, sp.boxHalfExtents.y) + 0.02f)
                : (std::max(SchismPhysicsWorld::kMinHalfExtent, sp.radius) + 0.02f);
            const float3 safeCenter{centerWorld.x, std::max(minY, centerWorld.y), centerWorld.z};

            b3BodyDef bd = b3DefaultBodyDef();
            bd.type = b3_dynamicBody;
            bd.position = SchismPhysicsWorld::toB3Vec(safeCenter);
            bd.rotation = SchismPhysicsWorld::toB3Quat(jRot);
            bd.linearVelocity = SchismPhysicsWorld::toB3Vec(initialLinearVel);
            bd.linearDamping = sp.linearDamping;
            bd.angularDamping = sp.angularDamping;
            bd.enableSleep = true;
            bd.isAwake = true;

            pt.body = b3CreateBody(world_, &bd);
            if (!b3Body_IsValid(pt.body)) {
                continue;
            }

            const SchismMaterialProps mp = schismMaterialProps(sp.material);
            b3ShapeDef sd = b3DefaultShapeDef();
            sd.density = sp.massDensity;
            sd.baseMaterial.friction = mp.friction;
            sd.baseMaterial.restitution = mp.restitution;
            sd.baseMaterial.userMaterialId = static_cast<uint64_t>(sp.material);
            sd.enableHitEvents = true;
            sd.filter.categoryBits = kCatRagdoll;
            sd.filter.maskBits = kCatArenaStatic | kCatRagdoll | kCatHeavyDebris;
            sd.filter.groupIndex = groupIdx;

            const quat invJ = SchismPhysicsWorld::qconjugate(jRot);
            if (sp.shapeKind == RagdollShapeKind::Box) {
                const b3BoxHull hull = b3MakeBoxHull(
                    std::max(SchismPhysicsWorld::kMinHalfExtent, sp.boxHalfExtents.x),
                    std::max(SchismPhysicsWorld::kMinHalfExtent, sp.boxHalfExtents.y),
                    std::max(SchismPhysicsWorld::kMinHalfExtent, sp.boxHalfExtents.z));
                (void)b3CreateHullShape(pt.body, &sd, &hull.base);
                pt.jointOffsetLocal = {0.0f, 0.0f, 0.0f};
            } else if (sp.shapeKind == RagdollShapeKind::Sphere) {
                b3Sphere sph{};
                sph.center = {0.0f, 0.0f, 0.0f};
                sph.radius = std::max(SchismPhysicsWorld::kMinHalfExtent, sp.radius);
                (void)b3CreateSphereShape(pt.body, &sd, &sph);
                pt.jointOffsetLocal = {0.0f, 0.0f, 0.0f};
            } else {
                const float3 c1Local = invJ.rotate(jPos - centerWorld);
                const float3 c2Local = invJ.rotate(endPos - centerWorld);
                const float segLen = length(c2Local - c1Local);
                const float3 mid = (c1Local + c2Local) * 0.5f;
                const float shrink = segLen > sp.radius * 1.4f ? 0.78f : 0.45f;
                const float3 p1 = mid + (c1Local - mid) * shrink;
                const float3 p2 = mid + (c2Local - mid) * shrink;
                b3Capsule cap{};
                cap.center1 = SchismPhysicsWorld::toB3Vec(p1);
                cap.center2 = SchismPhysicsWorld::toB3Vec(p2);
                cap.radius = std::max(SchismPhysicsWorld::kMinHalfExtent, sp.radius);
                (void)b3CreateCapsuleShape(pt.body, &sd, &cap);
                pt.jointOffsetLocal = c1Local;
            }

            if (sp.massOverrideKg > 0.0f && std::isfinite(sp.massOverrideKg)) {
                b3MassData md = b3Body_GetMassData(pt.body);
                if (md.mass > 1e-5f) {
                    const float r = sp.massOverrideKg / md.mass;
                    md.mass = sp.massOverrideKg;
                    md.inertia.cx = {md.inertia.cx.x * r, md.inertia.cx.y * r, md.inertia.cx.z * r};
                    md.inertia.cy = {md.inertia.cy.x * r, md.inertia.cy.y * r, md.inertia.cy.z * r};
                    md.inertia.cz = {md.inertia.cz.x * r, md.inertia.cz.y * r, md.inertia.cz.z * r};
                    b3Body_SetMassData(pt.body, md);
                }
            }

            pt.alive = true;

            if (sp.parentPart >= 0 && sp.jointKind != RagdollJointKind::None) {
                createPartJoint(parts_[static_cast<std::size_t>(sp.parentPart)],
                                pt, sp, jPos, jRot, aliveMuscleTone);
            }
        }

        if (parts_.empty() || !parts_[0].alive) {
            deactivate();
            return false;
        }
        active_ = true;
        blendWeight_ = 0.0f;
        hydraulicTimer_ = 0.0f;
        applyImpactImpulse(impactZoneId, impactWorldImpulse);
        if (length(toppleTorqueImpulse) > 1e-4f && b3Body_IsValid(parts_[0].body)) {
            b3Body_ApplyAngularImpulse(parts_[0].body,
                                       SchismPhysicsWorld::toB3Vec(toppleTorqueImpulse), true);
        }
        return true;
    }

    // Decays Combat Mech hydraulic resistance over ~1.4s so heavy limbs groan before slamming down.
    void updateHydraulicDecay(float dt) {
        if (!active_ || dt <= 0.0f) {
            return;
        }
        hydraulicTimer_ += dt;
        const float retain = std::clamp(1.0f - hydraulicTimer_ / 1.4f, 0.0f, 1.0f);
        for (const auto& p : parts_) {
            if (!p.alive || !b3Joint_IsValid(p.joint) || p.jointKind != RagdollJointKind::Revolute) {
                continue;
            }
            if (p.baseMotorTorque > 0.0f) {
                b3RevoluteJoint_SetMaxMotorTorque(p.joint, p.baseMotorTorque * retain);
                if (retain <= 0.01f) {
                    b3RevoluteJoint_EnableMotor(p.joint, false);
                }
            }
            if (p.baseSpringHertz > 0.0f) {
                b3RevoluteJoint_SetSpringHertz(p.joint, p.baseSpringHertz * retain);
                if (retain <= 0.01f) {
                    b3RevoluteJoint_EnableSpring(p.joint, false);
                }
            }
        }
    }

    void setAliveMuscleTone(bool alive) {
        if (!active_) {
            return;
        }
        for (const auto& p : parts_) {
            if (!p.alive || !b3Joint_IsValid(p.joint)) continue;
            if (p.jointKind == RagdollJointKind::Spherical) {
                b3SphericalJoint_EnableSpring(p.joint, alive);
            } else if (p.jointKind == RagdollJointKind::Revolute) {
                b3RevoluteJoint_EnableSpring(p.joint, alive);
            }
        }
    }

    void applyImpactImpulse(int64_t zoneId,
                            render::float3 worldImpulse,
                            const render::float3* worldPoint = nullptr) {
        if (!active_ || render::length(worldImpulse) < 1e-4f) {
            return;
        }
        b3BodyId target = (!parts_.empty() && parts_[0].alive) ? parts_[0].body : b3BodyId{};
        for (const auto& p : parts_) {
            if (p.alive && p.zoneId == zoneId && b3Body_IsValid(p.body)) {
                target = p.body;
                break;
            }
        }
        if (!b3Body_IsValid(target)) {
            return;
        }
        if (worldPoint != nullptr) {
            b3Body_ApplyLinearImpulse(
                target,
                SchismPhysicsWorld::toB3Vec(worldImpulse),
                SchismPhysicsWorld::toB3Vec(*worldPoint),
                true);
        } else {
            b3Body_ApplyLinearImpulseToCenter(
                target, SchismPhysicsWorld::toB3Vec(worldImpulse), true);
        }
    }

    // Breaks joints & removes bodies for a detached zone subtree; returns snapshots for shard spawn.
    std::vector<DetachedRagdollPartSnapshot> detachZone(int64_t zoneId) {
        std::vector<DetachedRagdollPartSnapshot> detached;
        if (!active_) {
            return detached;
        }
        for (auto& p : parts_) {
            if (!p.alive) continue;
            const bool parentDead = p.parentPart >= 0 &&
                                    static_cast<std::size_t>(p.parentPart) < parts_.size() &&
                                    !parts_[static_cast<std::size_t>(p.parentPart)].alive;
            if (p.zoneId == zoneId || parentDead) {
                if (b3Body_IsValid(p.body)) {
                    const b3WorldTransform xf = b3Body_GetTransform(p.body);
                    DetachedRagdollPartSnapshot snap;
                    snap.zoneId = p.zoneId;
                    snap.nodeIdx = p.nodeIdx;
                    snap.position = SchismPhysicsWorld::fromB3Vec(xf.p);
                    snap.rotation = SchismPhysicsWorld::fromB3Quat(xf.q);
                    snap.linearVelocity = SchismPhysicsWorld::fromB3Vec(b3Body_GetLinearVelocity(p.body));
                    snap.angularVelocity = SchismPhysicsWorld::fromB3Vec(b3Body_GetAngularVelocity(p.body));
                    snap.massKg = b3Body_GetMass(p.body);
                    detached.push_back(snap);
                }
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
        return detached;
    }

    render::float3 rootWorldPos(render::float3 fallback) const noexcept {
        if (!active_ || parts_.empty() || !parts_[0].alive || !b3Body_IsValid(parts_[0].body)) {
            return fallback;
        }
        const b3WorldTransform t = b3Body_GetTransform(parts_[0].body);
        const render::quat q = SchismPhysicsWorld::fromB3Quat(t.q);
        const render::float3 p = SchismPhysicsWorld::fromB3Vec(t.p);
        return p + q.rotate(parts_[0].jointOffsetLocal);
    }

    // Reads Box3D bone transforms back into a skeleton Pose and blends via canonical blendPhysicalPose.
    void syncToPose(float dt,
                    const render::Model& model,
                    const render::mat4& modelWorld,
                    render::Pose& pose) {
        using namespace render;
        if (!active_ || parts_.empty() || !parts_[0].alive || pose.size() != model.nodes.size()) {
            return;
        }
        blendWeight_ = std::min(1.0f, blendWeight_ + std::max(0.016f, dt) * 6.5f);

        Pose physPose = pose;
        std::vector<mat4> curWorld;
        worldMatrices(model, physPose, curWorld);

        const mat4 invModelWorld = modelWorld.inverse();
        const quat invModelWorldQ = SchismPhysicsWorld::qconjugate(qnormalize(rotationOf(modelWorld)));

        for (std::size_t i = 0; i < parts_.size(); ++i) {
            const auto& pt = parts_[i];
            if (!pt.alive || pt.nodeIdx < 0 ||
                static_cast<std::size_t>(pt.nodeIdx) >= physPose.size() ||
                !b3Body_IsValid(pt.body)) {
                continue;
            }
            const b3WorldTransform bt = b3Body_GetTransform(pt.body);
            const quat bodyWorldQ = SchismPhysicsWorld::fromB3Quat(bt.q);
            const float3 bodyWorldP = SchismPhysicsWorld::fromB3Vec(bt.p);
            const float3 jointWorldP = bodyWorldP + bodyWorldQ.rotate(pt.jointOffsetLocal);

            const int parentNode = model.nodes[static_cast<std::size_t>(pt.nodeIdx)].parent;
            const mat4 parentModelM = (parentNode >= 0 && static_cast<std::size_t>(parentNode) < curWorld.size())
                ? curWorld[static_cast<std::size_t>(parentNode)]
                : mat4::identity();
            const quat parentModelQ = qnormalize(rotationOf(parentModelM));
            const quat desiredModelQ = qnormalize(invModelWorldQ * bodyWorldQ);
            physPose[static_cast<std::size_t>(pt.nodeIdx)].r =
                qnormalize(SchismPhysicsWorld::qconjugate(parentModelQ) * desiredModelQ);

            if (i == 0u) {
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
        RagdollJointKind jointKind = RagdollJointKind::None;
        b3BodyId body{};
        b3JointId joint{};
        render::float3 jointOffsetLocal{};
        float baseSpringHertz = 0.0f;
        float baseMotorTorque = 0.0f;
        bool alive = false;
    };

    static render::quat quatAlignZToAxis(render::float3 axis) noexcept {
        using namespace render;
        const float len = length(axis);
        if (len < 1e-5f) {
            return {};
        }
        const float3 target = axis * (1.0f / len);
        const float3 zAxis{0.0f, 0.0f, 1.0f};
        const float d = std::clamp(dot(zAxis, target), -1.0f, 1.0f);
        if (d > 0.9999f) return {};
        if (d < -0.9999f) return quat::axisAngle({0.0f, 1.0f, 0.0f}, 3.14159265f);
        return qnormalize(quat::axisAngle(normalize(cross(zAxis, target)), std::acos(d)));
    }

    void createPartJoint(const RagPart& par,
                         RagPart& pt,
                         const RagdollPartSpec& sp,
                         render::float3 jPos,
                         render::quat jRot,
                         bool aliveMuscleTone) {
        using namespace render;
        const b3WorldTransform tA = b3Body_GetTransform(par.body);
        const b3WorldTransform tB = b3Body_GetTransform(pt.body);
        const quat qA = SchismPhysicsWorld::fromB3Quat(tA.q);
        const quat qB = SchismPhysicsWorld::fromB3Quat(tB.q);
        const float3 pA = SchismPhysicsWorld::fromB3Vec(tA.p);
        const float3 pB = SchismPhysicsWorld::fromB3Vec(tB.p);
        const float3 locA = SchismPhysicsWorld::qconjugate(qA).rotate(jPos - pA);
        const float3 locB = SchismPhysicsWorld::qconjugate(qB).rotate(jPos - pB);

        if (sp.jointKind == RagdollJointKind::Weld) {
            b3WeldJointDef jd = b3DefaultWeldJointDef();
            jd.base.bodyIdA = par.body;
            jd.base.bodyIdB = pt.body;
            jd.base.localFrameA.p = SchismPhysicsWorld::toB3Vec(locA);
            jd.base.localFrameA.q = SchismPhysicsWorld::toB3Quat(qnormalize(SchismPhysicsWorld::qconjugate(qA) * jRot));
            jd.base.localFrameB.p = SchismPhysicsWorld::toB3Vec(locB);
            jd.base.localFrameB.q = SchismPhysicsWorld::toB3Quat(qnormalize(SchismPhysicsWorld::qconjugate(qB) * jRot));
            jd.linearHertz = 0.0f;
            jd.angularHertz = 0.0f;
            pt.joint = b3CreateWeldJoint(world_, &jd);
            return;
        }

        if (sp.jointKind == RagdollJointKind::Revolute) {
            // Box3D revolute joints rotate around local frame Z; align Z with hingeAxisLocal.
            const quat hingeFrameW = qnormalize(jRot * quatAlignZToAxis(sp.hingeAxisLocal));
            b3RevoluteJointDef jd = b3DefaultRevoluteJointDef();
            jd.base.bodyIdA = par.body;
            jd.base.bodyIdB = pt.body;
            jd.base.localFrameA.p = SchismPhysicsWorld::toB3Vec(locA);
            jd.base.localFrameA.q = SchismPhysicsWorld::toB3Quat(qnormalize(SchismPhysicsWorld::qconjugate(qA) * hingeFrameW));
            jd.base.localFrameB.p = SchismPhysicsWorld::toB3Vec(locB);
            jd.base.localFrameB.q = SchismPhysicsWorld::toB3Quat(qnormalize(SchismPhysicsWorld::qconjugate(qB) * hingeFrameW));
            jd.enableLimit = true;
            jd.lowerAngle = sp.twistOrLowerLimit;
            jd.upperAngle = sp.coneOrUpperLimit;
            jd.enableSpring = aliveMuscleTone && sp.springHertz > 0.0f;
            jd.hertz = jd.enableSpring ? sp.springHertz : 0.0f;
            jd.dampingRatio = sp.springDamping;
            jd.targetAngle = 0.0f;
            jd.enableMotor = sp.motorMaxTorque > 0.0f;
            jd.motorSpeed = 0.0f;
            jd.maxMotorTorque = sp.motorMaxTorque;
            pt.joint = b3CreateRevoluteJoint(world_, &jd);
            return;
        }

        b3SphericalJointDef jd = b3DefaultSphericalJointDef();
        jd.base.bodyIdA = par.body;
        jd.base.bodyIdB = pt.body;
        jd.base.localFrameA.p = SchismPhysicsWorld::toB3Vec(locA);
        jd.base.localFrameA.q = SchismPhysicsWorld::toB3Quat(qnormalize(SchismPhysicsWorld::qconjugate(qA) * jRot));
        jd.base.localFrameB.p = SchismPhysicsWorld::toB3Vec(locB);
        jd.base.localFrameB.q = SchismPhysicsWorld::toB3Quat(qnormalize(SchismPhysicsWorld::qconjugate(qB) * jRot));
        jd.enableConeLimit = true;
        jd.coneAngle = sp.coneOrUpperLimit;
        jd.enableTwistLimit = true;
        jd.lowerTwistAngle = -sp.twistOrLowerLimit;
        jd.upperTwistAngle = sp.twistOrLowerLimit;
        jd.enableSpring = aliveMuscleTone && sp.springHertz > 0.0f;
        jd.hertz = jd.enableSpring ? sp.springHertz : 0.0f;
        jd.dampingRatio = sp.springDamping;
        jd.targetRotation = b3Quat_identity;
        pt.joint = b3CreateSphericalJoint(world_, &jd);
    }

    b3WorldId world_{};
    std::vector<RagPart> parts_;
    bool active_ = false;
    float blendWeight_ = 0.0f;
    float hydraulicTimer_ = 0.0f;
};

} // namespace aiverse::demo::anatomy_fps
