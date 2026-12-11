#pragma once
// Presentation locomotion & collapse adapter bridging deterministic AnatomySupportReport
// (disabledSupportZoneIds, limpFactorMilli, balanceShiftMilli, collapseReason)
// to AIVERSE's native engine/render/SurfaceLocomotion controller and Box3D ragdoll.
// Strictly presentation-side: never writes float rig state into deterministic simulation.

#include "ArticulatedRagdoll.h"
#include "SofArenaLevel.h"
#include "engine/data/Json.h"
#include "engine/render/AnimationContacts.h"
#include "engine/render/AnimationGraph.h"
#include "engine/render/SurfaceLocomotion.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct SpiderLegBinding {
    int legIndex = 0;
    int hipNode = -1;
    int kneeNode = -1;
    int footNode = -1;
    std::string enabledParam;
    std::vector<int64_t> zoneIds;
};

struct SpiderLocomotionConfig {
    std::string bodyBone = "body";
    float clearance = 0.48f;
    float bodyRadius = 0.20f;
    float probe = 0.85f;
    float stepDistance = 0.18f;
    float stepHeight = 0.12f;
    float stepDuration = 0.20f;
    float turnSpeed = 4.5f;
    float maxSpeed = 1.6f;
    int minSupport = 0;   // 0 = auto (half of leg count: 8->4, 6->3, 4->2)
    int maxSwing = 0;     // 0 = auto (8->2, 6->1, 4->1)
    bool followSurface = false;
};

// Read-only AnimationEnvironment wrapping SofArenaLevel::solids() + asphalt floor (y = 0)
// with stable surface IDs (1 = floor, 2 + i = solid box i) for SurfaceLocomotion.
inline std::shared_ptr<render::AnimationEnvironment> makeArenaLocomotionEnvironment(
    const SofArenaLevel* level,
    const render::mat4& modelToWorld = render::mat4::identity()) {
    using namespace render;
    auto env = std::make_shared<AnimationEnvironment>();
    env->modelToWorld = modelToWorld;

    env->raycast = [level](float3 start, float3 end, IKHit& outHit) -> bool {
        const float3 delta = end - start;
        const float segLen = length(delta);
        if (segLen < 1e-6f) {
            return false;
        }
        bool found = false;
        float bestFrac = 2.0f;
        IKHit best{};

        // 1) Asphalt floor slab at y = 0 (surface ID = 1).
        if (std::abs(delta.y) > 1e-6f) {
            const float t = -start.y / delta.y;
            if (t >= 0.0f && t <= 1.0f && delta.y < 0.0f) {
                bestFrac = t;
                best.point = start + delta * t;
                best.normal = {0.0f, 1.0f, 0.0f};
                best.depth = 0.0f;
                best.surface = 1u;
                found = true;
            }
        }

        // 2) Arena solids (perimeter walls, tactical cover, Bay C concrete climb block).
        if (level != nullptr) {
            const auto& solids = level->solids();
            const mat4 ident = mat4::identity();
            for (std::size_t i = 0; i < solids.size(); ++i) {
                IKHit h{};
                if (ikRayBox(start, end, solids[i].minPt, solids[i].maxPt, ident, h)) {
                    const float frac = length(h.point - start) / segLen;
                    if (!found || frac < bestFrac) {
                        bestFrac = frac;
                        best = h;
                        best.surface = static_cast<uint64_t>(2u + i);
                        found = true;
                    }
                }
            }
        }

        if (found) {
            outHit = best;
        }
        return found;
    };

    env->sphereContact = [level](float3 center, float radius, IKHit& outHit) -> bool {
        bool found = false;
        IKHit best{};

        IKHit floorHit{};
        if (ikSpherePlane(center, radius, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, floorHit)) {
            floorHit.surface = 1u;
            best = floorHit;
            found = true;
        }

        if (level != nullptr) {
            const auto& solids = level->solids();
            for (std::size_t i = 0; i < solids.size(); ++i) {
                IKHit h{};
                if (ikSphereBox(center, radius, solids[i].minPt, solids[i].maxPt, h)) {
                    h.surface = static_cast<uint64_t>(2u + i);
                    if (!found || h.depth > best.depth) {
                        best = h;
                        found = true;
                    }
                }
            }
        }

        if (found) {
            outHit = best;
        }
        return found;
    };

    env->surfaceTransform = [level](uint64_t surfaceId, mat4& frame) -> bool {
        if (surfaceId == 1u) {
            frame = mat4::identity();
            return true;
        }
        if (level != nullptr && surfaceId >= 2u &&
            (surfaceId - 2u) < level->solids().size()) {
            frame = mat4::identity();
            return true;
        }
        return false;
    };

    return env;
}

class SpiderLocomotionAdapter final {
public:
    bool init(const render::Model& model,
              const lib::mechanics::AnatomyProfileDef& profile,
              const SofArenaLevel* level,
              const SpiderLocomotionConfig& cfg = {}) {
        using namespace render;
        shutdown();
        config_ = cfg;

        int bodyIdx = model.findNode(config_.bodyBone);
        if (bodyIdx < 0) bodyIdx = model.findNode("cephalothorax");
        if (bodyIdx < 0) bodyIdx = model.findNode("root");
        if (bodyIdx < 0) {
            return false;
        }
        config_.bodyBone = model.nodes[static_cast<std::size_t>(bodyIdx)].name;

        discoverLegBindings(model, profile);
        const int legCount = static_cast<int>(legBindings_.size());
        if (legCount < 3 || legCount > 16) {
            legBindings_.clear();
            return false;
        }

        minSupport_ = (config_.minSupport > 0)
            ? std::clamp(config_.minSupport, 1, legCount - 1)
            : std::max(1, legCount / 2);
        maxSwing_ = (config_.maxSwing > 0)
            ? std::clamp(config_.maxSwing, 1, std::max(1, legCount - minSupport_))
            : std::clamp(legCount >= 8 ? 2 : 1, 1, std::max(1, legCount - minSupport_));

        params_ = AnimationParameters{};
        params_.set("velocity", float3{0.0f, 0.0f, 0.0f});
        params_.set("adhesion", 1.0f);
        params_.set("reset", 0.0f);
        params_.set("clearanceScale", 1.0f);
        params_.set("bodyTilt", float3{0.0f, 0.0f, 0.0f});

        Json legsJson = Json::array();
        std::vector<ArticulatedRagdoll::SpiderLegChainDesc> ragChains;
        ragChains.reserve(legBindings_.size());
        for (const auto& b : legBindings_) {
            params_.set(b.enabledParam, 1.0f);
            Json leg = Json::object();
            leg.set("hip", Json::string(model.nodes[static_cast<std::size_t>(b.hipNode)].name));
            leg.set("knee", Json::string(model.nodes[static_cast<std::size_t>(b.kneeNode)].name));
            leg.set("foot", Json::string(model.nodes[static_cast<std::size_t>(b.footNode)].name));
            leg.set("enabledParameter", Json::string(b.enabledParam));
            legsJson.push(leg);
            ragChains.push_back({b.hipNode, b.kneeNode, b.footNode, b.zoneIds.empty() ? 0 : b.zoneIds.front()});
        }

        Json unit = Json::object();
        unit.set("op", Json::string("surfaceLocomotion"));
        unit.set("bone", Json::string(config_.bodyBone));
        unit.set("velocity", Json::string("velocity"));
        unit.set("adhesion", Json::string("adhesion"));
        unit.set("resetParameter", Json::string("reset"));
        unit.set("clearanceScaleParameter", Json::string("clearanceScale"));
        unit.set("bodyTiltParameter", Json::string("bodyTilt"));
        unit.set("clearance", Json::number(static_cast<double>(config_.clearance)));
        unit.set("bodyRadius", Json::number(static_cast<double>(std::min(config_.bodyRadius, config_.clearance * 0.95f))));
        unit.set("probe", Json::number(static_cast<double>(config_.probe)));
        unit.set("stepDistance", Json::number(static_cast<double>(config_.stepDistance)));
        unit.set("stepHeight", Json::number(static_cast<double>(config_.stepHeight)));
        unit.set("stepDuration", Json::number(static_cast<double>(config_.stepDuration)));
        unit.set("turnSpeed", Json::number(static_cast<double>(config_.turnSpeed)));
        unit.set("maxSpeed", Json::number(static_cast<double>(config_.maxSpeed)));
        unit.set("minSupport", Json::number(static_cast<int64_t>(minSupport_)));
        unit.set("maxSwing", Json::number(static_cast<int64_t>(maxSwing_)));
        unit.set("followSurface", Json::fromBool(config_.followSurface));
        unit.set("world", Json::fromBool(true));
        unit.set("legs", legsJson);

        controller_ = SurfaceLocomotion::compile(model, unit, params_);
        env_ = makeArenaLocomotionEnvironment(level, mat4::identity());
        params_.environment = env_;

        int64_t bodyZoneId = 1;
        for (const auto& [zid, zdef] : profile.zones) {
            if (zdef.parentId == 0) {
                bodyZoneId = zid;
                break;
            }
        }
        ragdollSpecs_ = ArticulatedRagdoll::buildSpiderSpecs(model, ragChains, bodyZoneId);

        aliveLegCount_ = legCount;
        reset(mat4::identity());
        return controller_ != nullptr;
    }

    void shutdown() {
        ragdoll_.deactivate();
        controller_.reset();
        env_.reset();
        locoState_.reset();
        legBindings_.clear();
        ragdollSpecs_.clear();
        collapsed_ = false;
        aliveLegCount_ = 0;
        limpFactor_ = 0.0f;
        targetClearanceScale_ = 1.0f;
        smoothedClearanceScale_ = 1.0f;
        targetTilt_ = {};
        smoothedTilt_ = {};
    }

    void reset(const render::mat4& modelWorld) {
        ragdoll_.deactivate();
        collapsed_ = false;
        limpFactor_ = 0.0f;
        targetClearanceScale_ = 1.0f;
        smoothedClearanceScale_ = 1.0f;
        targetTilt_ = {};
        smoothedTilt_ = {};
        aliveLegCount_ = static_cast<int>(legBindings_.size());
        resetCounter_ += 1.0f;
        params_.set("adhesion", 1.0f);
        params_.set("reset", resetCounter_);
        params_.set("clearanceScale", 1.0f);
        params_.set("bodyTilt", render::float3{0.0f, 0.0f, 0.0f});
        params_.set("velocity", render::float3{0.0f, 0.0f, 0.0f});
        for (const auto& b : legBindings_) {
            params_.set(b.enabledParam, 1.0f);
        }
        if (env_) {
            env_->modelToWorld = modelWorld;
        }
        locoState_.reset();
    }

    // Consumes AnatomySupportReport to disable amputated legs, drive asymmetric sag/tilt,
    // and perform zero-pop Box3D ragdoll handover upon SupportLost / VitalFailure.
    void applySupportReport(const lib::mechanics::AnatomyBodyState& anatomy,
                            const lib::mechanics::AnatomySupportReport& support,
                            bool dead,
                            SchismPhysicsWorld* physWorld,
                            const render::Model& model,
                            const render::mat4& bodyWorld,
                            const render::mat4& modelWorld,
                            const std::vector<render::mat4>& liveNodeWorld) {
        using namespace lib::mechanics;
        using namespace render;

        int aliveLegs = 0;
        for (const auto& b : legBindings_) {
            bool legAlive = true;
            for (int64_t zid : b.zoneIds) {
                const auto it = anatomy.zones.find(zid);
                if (it != anatomy.zones.end() && !it->second.isAlive()) {
                    legAlive = false;
                    break;
                }
                if (std::find(support.disabledSupportZoneIds.begin(),
                              support.disabledSupportZoneIds.end(),
                              zid) != support.disabledSupportZoneIds.end()) {
                    legAlive = false;
                    break;
                }
            }
            params_.set(b.enabledParam, legAlive ? 1.0f : 0.0f);
            if (legAlive) {
                ++aliveLegs;
            }
        }
        aliveLegCount_ = aliveLegs;

        limpFactor_ = std::clamp(static_cast<float>(support.limpFactorMilli) / 1000.0f, 0.0f, 1.0f);
        const float3 shiftLocal{
            static_cast<float>(support.balanceShiftMilli.x.toDouble()) * 0.001f,
            0.0f,
            static_cast<float>(support.balanceShiftMilli.z.toDouble()) * 0.001f
        };
        const float shiftLen = length(shiftLocal);
        const float3 shiftDir = (shiftLen > 1e-4f) ? (shiftLocal * (1.0f / shiftLen)) : float3{};

        // Sag body clearance and tilt asymmetrically toward missing/fractured legs (pre-IK).
        targetClearanceScale_ = std::clamp(1.0f - 0.28f * limpFactor_, 0.55f, 1.0f);
        const float maxTiltRad = 0.24f * limpFactor_;
        // Right-hand rule: +X pitch tilts +Y toward +Z; -Z roll tilts +Y toward +X.
        targetTilt_ = {shiftDir.z * maxTiltRad, 0.0f, -shiftDir.x * maxTiltRad};

        const float3 impactLocal{
            static_cast<float>(support.lastImpactDirection.x.toDouble()),
            static_cast<float>(support.lastImpactDirection.y.toDouble()),
            static_cast<float>(support.lastImpactDirection.z.toDouble())
        };
        const float3 worldImpactDir = (length(impactLocal) > 1e-4f)
            ? normalize(bodyWorld.transformDir(impactLocal))
            : bodyWorld.transformDir({0.0f, 0.0f, -1.0f});
        const float impulseMag = std::clamp(static_cast<float>(support.lastImpactImpulseMilli) * 0.015f, 4.0f, 28.0f);
        const float3 worldImpulse = worldImpactDir * impulseMag + float3{0.0f, 1.5f, 0.0f};

        for (int64_t zid : support.disabledSupportZoneIds) {
            (void)ragdoll_.detachZone(zid);
        }

        const bool shouldCollapse =
            dead ||
            support.collapseReason != AnatomyCollapseReason::None ||
            aliveLegCount_ < minSupport_;

        if (ragdoll_.active()) {
            ragdoll_.setAliveMuscleTone(!dead);
            ragdoll_.applyImpactImpulse(support.lastImpactZoneId, worldImpulse);
        } else if (shouldCollapse) {
            collapsed_ = true;
            params_.set("adhesion", 0.0f);
            params_.set("velocity", float3{0.0f, 0.0f, 0.0f});

            // Rollover torque leans spider onto the missing-leg side during Box3D collapse.
            const float3 torqueLocal{shiftDir.z * 9.5f, 0.0f, -shiftDir.x * 11.0f};
            const float3 worldTorque = bodyWorld.transformDir(torqueLocal);
            if (physWorld != nullptr && !ragdollSpecs_.empty()) {
                (void)ragdoll_.activate(
                    *physWorld, model, ragdollSpecs_, anatomy, modelWorld, liveNodeWorld,
                    !dead, worldImpactDir * 1.1f, support.lastImpactZoneId, worldImpulse, worldTorque);
            }
        }
    }

    // Evaluates either Box3D ragdoll readback (when collapsed) or native SurfaceLocomotion gait.
    void updateAndSolve(float dt,
                        const render::Model& model,
                        const render::mat4& modelWorld,
                        render::float3 desiredLocalVelocity,
                        render::Pose& pose) {
        using namespace render;
        if (collapsed_ && ragdoll_.active()) {
            ragdoll_.syncToPose(dt, model, modelWorld, pose);
            return;
        }
        if (!controller_) {
            return;
        }

        const float smooth = (dt > 0.0f) ? std::min(1.0f, dt * 8.0f) : 1.0f;
        smoothedClearanceScale_ += (targetClearanceScale_ - smoothedClearanceScale_) * smooth;
        smoothedTilt_ = lerp(smoothedTilt_, targetTilt_, smooth);

        const float speedScale = std::max(0.25f, 1.0f - 0.55f * limpFactor_);
        const float3 scaledVel = collapsed_ ? float3{} : (desiredLocalVelocity * speedScale);

        if (env_) {
            env_->modelToWorld = modelWorld;
        }
        params_.set("velocity", scaledVel);
        params_.set("clearanceScale", smoothedClearanceScale_);
        params_.set("bodyTilt", smoothedTilt_);
        params_.set("adhesion", collapsed_ ? 0.0f : 1.0f);

        controller_->solve(model, params_, pose, dt, locoState_, 1.0f);
    }

    bool valid() const noexcept { return controller_ != nullptr; }
    bool isCollapsed() const noexcept { return collapsed_; }
    bool isRagdollActive() const noexcept { return ragdoll_.active(); }
    int aliveLegCount() const noexcept { return aliveLegCount_; }
    int totalLegCount() const noexcept { return static_cast<int>(legBindings_.size()); }
    int minSupport() const noexcept { return minSupport_; }
    float limpFactor() const noexcept { return limpFactor_; }
    const render::SurfaceLocomotionReport& report() const noexcept { return locoState_.report; }
    const std::vector<SpiderLegBinding>& legBindings() const noexcept { return legBindings_; }
    ArticulatedRagdoll& ragdoll() noexcept { return ragdoll_; }
    const ArticulatedRagdoll& ragdoll() const noexcept { return ragdoll_; }

private:
    void discoverLegBindings(const render::Model& model,
                             const lib::mechanics::AnatomyProfileDef& profile) {
        using namespace render;
        using namespace lib::mechanics;
        legBindings_.clear();

        // Discover hip/knee/foot two-bone chains:
        // 1) spider_showcase.py naming: hip0..15 / knee0..15 / foot0..15
        // 2) spider_arachnid.json paired naming: hip_l1..l4, hip_r1..r4
        // 3) Generic hierarchy fallback: any direct 2-bone chain (body -> hip -> knee -> foot).
        auto tryRegisterChain = [&](int hip, int knee, int foot) {
            if (hip < 0 || knee < 0 || foot < 0) return;
            if (model.nodes[static_cast<std::size_t>(knee)].parent != hip ||
                model.nodes[static_cast<std::size_t>(foot)].parent != knee) return;
            for (const auto& existing : legBindings_) {
                if (existing.hipNode == hip || existing.kneeNode == knee || existing.footNode == foot) {
                    return;
                }
            }
            SpiderLegBinding b;
            b.legIndex = static_cast<int>(legBindings_.size());
            b.hipNode = hip;
            b.kneeNode = knee;
            b.footNode = foot;
            b.enabledParam = "leg" + std::to_string(b.legIndex) + "_alive";
            legBindings_.push_back(std::move(b));
        };

        for (int i = 0; i < 16; ++i) {
            const std::string idx = std::to_string(i);
            tryRegisterChain(model.findNode("hip" + idx),
                             model.findNode("knee" + idx),
                             model.findNode("foot" + idx));
        }
        if (legBindings_.empty()) {
            const char* suffixes[8] = {"_l1", "_l2", "_l3", "_l4", "_r1", "_r2", "_r3", "_r4"};
            for (const char* suf : suffixes) {
                tryRegisterChain(model.findNode(std::string("hip") + suf),
                                 model.findNode(std::string("knee") + suf),
                                 model.findNode(std::string("foot") + suf));
            }
        }
        if (legBindings_.empty()) {
            const int bodyIdx = model.findNode(config_.bodyBone);
            if (bodyIdx >= 0 && static_cast<std::size_t>(bodyIdx) < model.nodes.size()) {
                for (int hip : model.nodes[static_cast<std::size_t>(bodyIdx)].children) {
                    if (hip < 0 || static_cast<std::size_t>(hip) >= model.nodes.size()) continue;
                    const auto& hipChildren = model.nodes[static_cast<std::size_t>(hip)].children;
                    if (hipChildren.empty()) continue;
                    const int knee = hipChildren.front();
                    if (knee < 0 || static_cast<std::size_t>(knee) >= model.nodes.size()) continue;
                    const auto& kneeChildren = model.nodes[static_cast<std::size_t>(knee)].children;
                    if (kneeChildren.empty()) continue;
                    tryRegisterChain(hip, knee, kneeChildren.front());
                }
            }
        }

        if (legBindings_.empty()) {
            return;
        }

        // Collect all support zones from profile (explicit supportRole=Leg, else crawlSlot contributors).
        std::vector<int64_t> supportZones;
        for (const auto& [zid, def] : profile.zones) {
            if (isLocomotionSupportRole(def.supportRole)) {
                supportZones.push_back(zid);
            }
        }
        if (supportZones.empty() && profile.rules.crawlSlotId > 0) {
            for (const auto& [zid, def] : profile.zones) {
                for (const auto& c : def.capabilities) {
                    if (c.slotId == profile.rules.crawlSlotId) {
                        supportZones.push_back(zid);
                        break;
                    }
                }
            }
        }
        if (supportZones.empty()) {
            return;
        }

        // Bind each support zone to the leg chain with matching name or nearest bind-pose mid-leg position.
        Pose bind;
        bindPose(model, bind);
        std::vector<mat4> bindW;
        worldMatrices(model, bind, bindW);

        auto bindPos = [&](int nodeIdx) -> float3 {
            const mat4& m = bindW[static_cast<std::size_t>(nodeIdx)];
            return {m.m[12], m.m[13], m.m[14]};
        };

        for (int64_t zid : supportZones) {
            const auto& zdef = profile.zones.at(zid);
            const Vec3 zc = AnatomyWoundHelper::localShapeCenter(zdef);
            const float3 zonePos{
                static_cast<float>(zc.x.toDouble()),
                static_cast<float>(zc.y.toDouble()),
                static_cast<float>(zc.z.toDouble())
            };

            int bestLeg = -1;
            float bestDistSq = std::numeric_limits<float>::max();
            for (std::size_t li = 0; li < legBindings_.size(); ++li) {
                const auto& lb = legBindings_[li];
                const float3 legMid = (bindPos(lb.hipNode) + bindPos(lb.kneeNode) + bindPos(lb.footNode)) * (1.0f / 3.0f);
                const float3 d = legMid - zonePos;
                const float dSq = dot(d, d);
                if (dSq < bestDistSq) {
                    bestDistSq = dSq;
                    bestLeg = static_cast<int>(li);
                }
            }
            if (bestLeg >= 0) {
                legBindings_[static_cast<std::size_t>(bestLeg)].zoneIds.push_back(zid);
            }
        }
    }

    SpiderLocomotionConfig config_{};
    std::shared_ptr<const render::SurfaceLocomotion> controller_;
    render::AnimationParameters params_;
    render::SurfaceLocomotionState locoState_;
    std::shared_ptr<render::AnimationEnvironment> env_;
    std::vector<SpiderLegBinding> legBindings_;
    std::vector<RagdollPartSpec> ragdollSpecs_;
    ArticulatedRagdoll ragdoll_;
    int minSupport_ = 4;
    int maxSwing_ = 2;
    int aliveLegCount_ = 0;
    bool collapsed_ = false;
    float resetCounter_ = 0.0f;
    float limpFactor_ = 0.0f;
    float targetClearanceScale_ = 1.0f;
    float smoothedClearanceScale_ = 1.0f;
    render::float3 targetTilt_{};
    render::float3 smoothedTilt_{};
};

} // namespace aiverse::demo::anatomy_fps
