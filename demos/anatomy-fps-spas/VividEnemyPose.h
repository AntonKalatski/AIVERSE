#pragma once
// Articulated 20-bone combat/trauma pose evaluator and rig handle cache for VividEnemyActor.

#include "VividEnemyTypes.h"
#include "engine/render/Animation.h"
#include <algorithm>
#include <cmath>

namespace aiverse::demo::anatomy_fps {

struct VividRigHandles {
    int root = -1;
    int pelvis = -1;
    int spine01 = -1;
    int spine02 = -1;
    int spine03 = -1;
    int neck = -1;
    int head = -1;
    int clavicleL = -1;
    int upperArmL = -1;
    int lowerArmL = -1;
    int clavicleR = -1;
    int upperArmR = -1;
    int lowerArmR = -1;
    int thighL = -1;
    int calfL = -1;
    int footL = -1;
    int thighR = -1;
    int calfR = -1;
    int footR = -1;

    void bindFromModel(const render::Model& model) {
        root = model.findNode("root");
        pelvis = model.findNode("pelvis");
        spine01 = model.findNode("spine_01");
        spine02 = model.findNode("spine_02");
        spine03 = model.findNode("spine_03");
        neck = model.findNode("neck_01");
        head = model.findNode("head");
        clavicleL = model.findNode("clavicle_l");
        upperArmL = model.findNode("upperarm_l");
        lowerArmL = model.findNode("lowerarm_l");
        clavicleR = model.findNode("clavicle_r");
        upperArmR = model.findNode("upperarm_r");
        lowerArmR = model.findNode("lowerarm_r");
        thighL = model.findNode("thigh_l");
        calfL = model.findNode("calf_l");
        footL = model.findNode("foot_l");
        thighR = model.findNode("thigh_r");
        calfR = model.findNode("calf_r");
        footR = model.findNode("foot_r");
    }
};

struct VividPoseState {
    EnemyFallState fallState = EnemyFallState::Standing;
    bool dead = false;
    float animTime = 0.0f;
    float hopTimer = 0.0f;
    float hopSideSign = 1.0f;
    float easedFall = 0.0f;
    float staggerTimer = 0.0f;
    float staggerSide = 0.0f;
    float deathHeadRollSign = 1.0f;
};

struct VividEnemyPose final {
    // Applies a character/model-space world rotation delta around a bone's bind parent frame,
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

    static void applyCombatTraumaPose(const render::Model& model,
                                      const VividRigHandles& rig,
                                      const VividPoseState& st,
                                      render::Pose& pose) {
        if (!st.dead && st.fallState == EnemyFallState::Standing) {
            if (st.staggerTimer > 0.0f) {
                const float k = std::sin(std::clamp(st.staggerTimer / 0.36f, 0.0f, 1.0f) * 3.14159265f);
                applyModelSpaceJointDelta(model, pose, rig.spine01, {1, 0, 0}, -0.14f * k);
                applyModelSpaceJointDelta(model, pose, rig.spine02, {1, 0, 0}, -0.16f * k);
                applyModelSpaceJointDelta(model, pose, rig.spine03, {1, 0, 0}, -0.18f * k);
                applyModelSpaceJointDelta(model, pose, rig.spine02, {0, 1, 0}, st.staggerSide * 0.28f * k);
                applyModelSpaceJointDelta(model, pose, rig.neck, {1, 0, 0}, -0.26f * k);
                applyModelSpaceJointDelta(model, pose, rig.upperArmL, {0, 0, 1}, 0.34f * k);
                applyModelSpaceJointDelta(model, pose, rig.upperArmR, {0, 0, 1}, -0.34f * k);
                applyModelSpaceJointDelta(model, pose, rig.thighL, {1, 0, 0}, -0.16f * k);
                applyModelSpaceJointDelta(model, pose, rig.calfL, {1, 0, 0}, 0.28f * k);
                applyModelSpaceJointDelta(model, pose, rig.thighR, {1, 0, 0}, -0.16f * k);
                applyModelSpaceJointDelta(model, pose, rig.calfR, {1, 0, 0}, 0.28f * k);
            }
        } else if (!st.dead && st.fallState == EnemyFallState::HoppingGrabStump) {
            const float u = std::clamp(st.hopTimer / 0.70f, 0.0f, 1.0f);
            const float hopFlex = 0.5f + 0.5f * std::cos(u * 6.2831853f * 1.5f);
            const float spasm = 0.09f * std::sin(st.animTime * 14.0f);
            const bool lostLeft = st.hopSideSign > 0.0f;

            applyModelSpaceJointDelta(model, pose, rig.spine01, {1, 0, 0}, 0.22f);
            applyModelSpaceJointDelta(model, pose, rig.spine02, {1, 0, 0}, 0.24f);
            applyModelSpaceJointDelta(model, pose, rig.spine03, {1, 0, 0}, 0.20f);
            applyModelSpaceJointDelta(model, pose, rig.spine02, {0, 1, 0}, st.hopSideSign * 0.26f);
            applyModelSpaceJointDelta(model, pose, rig.neck, {1, 0, 0}, 0.36f);
            applyModelSpaceJointDelta(model, pose, rig.head, {1, 0, 0}, 0.20f);

            if (lostLeft) {
                applyModelSpaceJointDelta(model, pose, rig.thighR, {1, 0, 0}, -0.42f * hopFlex);
                applyModelSpaceJointDelta(model, pose, rig.calfR, {1, 0, 0}, 0.72f * hopFlex);
                applyModelSpaceJointDelta(model, pose, rig.thighL, {1, 0, 0}, -0.48f + spasm);
            } else {
                applyModelSpaceJointDelta(model, pose, rig.thighL, {1, 0, 0}, -0.42f * hopFlex);
                applyModelSpaceJointDelta(model, pose, rig.calfL, {1, 0, 0}, 0.72f * hopFlex);
                applyModelSpaceJointDelta(model, pose, rig.thighR, {1, 0, 0}, -0.48f - spasm);
            }

            applyModelSpaceJointDelta(model, pose, rig.upperArmL, {1, 0, 0}, -0.62f + spasm);
            applyModelSpaceJointDelta(model, pose, rig.upperArmL, {0, 0, 1}, -0.28f);
            applyModelSpaceJointDelta(model, pose, rig.lowerArmL, {1, 0, 0}, -0.78f);
            applyModelSpaceJointDelta(model, pose, rig.upperArmR, {1, 0, 0}, -0.62f - spasm);
            applyModelSpaceJointDelta(model, pose, rig.upperArmR, {0, 0, 1}, 0.28f);
            applyModelSpaceJointDelta(model, pose, rig.lowerArmR, {1, 0, 0}, -0.78f);
        } else if (!st.dead && st.fallState == EnemyFallState::FallenOnBack) {
            const float writhe = std::sin(st.animTime * 4.8f);
            const float twitch = 0.08f * std::sin(st.animTime * 8.2f);
            const float ef = st.easedFall;

            applyModelSpaceJointDelta(model, pose, rig.spine02, {1, 0, 0}, (0.14f + 0.05f * writhe) * ef);
            applyModelSpaceJointDelta(model, pose, rig.spine03, {1, 0, 0}, (0.16f + 0.04f * writhe) * ef);
            applyModelSpaceJointDelta(model, pose, rig.neck, {1, 0, 0}, (0.30f + 0.06f * writhe) * ef);
            applyModelSpaceJointDelta(model, pose, rig.head, {0, 1, 0}, 0.16f * std::sin(st.animTime * 2.1f) * ef);

            applyModelSpaceJointDelta(model, pose, rig.thighL, {1, 0, 0}, (-0.65f + 0.10f * writhe) * ef);
            applyModelSpaceJointDelta(model, pose, rig.calfL, {1, 0, 0}, (1.05f - 0.12f * writhe) * ef);
            applyModelSpaceJointDelta(model, pose, rig.thighR, {1, 0, 0}, (-0.52f - 0.08f * writhe) * ef);
            applyModelSpaceJointDelta(model, pose, rig.calfR, {1, 0, 0}, (0.88f + 0.10f * writhe) * ef);

            applyModelSpaceJointDelta(model, pose, rig.upperArmL, {1, 0, 0}, (-0.58f + twitch) * ef);
            applyModelSpaceJointDelta(model, pose, rig.upperArmL, {0, 0, 1}, -0.32f * ef);
            applyModelSpaceJointDelta(model, pose, rig.lowerArmL, {1, 0, 0}, -0.82f * ef);
            applyModelSpaceJointDelta(model, pose, rig.upperArmR, {1, 0, 0}, (-0.58f - twitch) * ef);
            applyModelSpaceJointDelta(model, pose, rig.upperArmR, {0, 0, 1}, 0.32f * ef);
            applyModelSpaceJointDelta(model, pose, rig.lowerArmR, {1, 0, 0}, -0.82f * ef);
        } else if (st.dead) {
            const float ef = st.easedFall;
            applyModelSpaceJointDelta(model, pose, rig.head, {0, 1, 0}, st.deathHeadRollSign * 0.44f * ef);
            applyModelSpaceJointDelta(model, pose, rig.neck, {0, 0, 1}, st.deathHeadRollSign * 0.16f * ef);
            applyModelSpaceJointDelta(model, pose, rig.upperArmL, {0, 0, 1}, 0.56f * ef);
            applyModelSpaceJointDelta(model, pose, rig.upperArmL, {1, 0, 0}, -0.14f * ef);
            applyModelSpaceJointDelta(model, pose, rig.lowerArmL, {1, 0, 0}, -0.34f * ef);
            applyModelSpaceJointDelta(model, pose, rig.upperArmR, {0, 0, 1}, -0.52f * ef);
            applyModelSpaceJointDelta(model, pose, rig.upperArmR, {1, 0, 0}, -0.18f * ef);
            applyModelSpaceJointDelta(model, pose, rig.lowerArmR, {1, 0, 0}, -0.28f * ef);
            applyModelSpaceJointDelta(model, pose, rig.thighL, {1, 0, 0}, -0.20f * ef);
            applyModelSpaceJointDelta(model, pose, rig.thighL, {0, 0, 1}, 0.14f * ef);
            applyModelSpaceJointDelta(model, pose, rig.calfL, {1, 0, 0}, 0.34f * ef);
            applyModelSpaceJointDelta(model, pose, rig.thighR, {1, 0, 0}, -0.14f * ef);
            applyModelSpaceJointDelta(model, pose, rig.thighR, {0, 0, 1}, -0.12f * ef);
            applyModelSpaceJointDelta(model, pose, rig.calfR, {1, 0, 0}, 0.22f * ef);
        }
    }
};

} // namespace aiverse::demo::anatomy_fps
