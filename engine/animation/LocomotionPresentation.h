// Presentation locomotion helpers for any rigged character (no game-specific, no gameplay authority):
//  * RootMotionRoute: a looping script of graph states ("walk 2 s", "stop", "idle", "turn")
//    whose host transform advances by the ROOT MOTION of the matching clip (extractClipRootDelta),
//    while the AnimationGraph plays the in-place variants and crossfades between them.
//  * adaptLegsToGround: ground-adaptive two-bone foot IK (steps, kerbs) with pelvis drop.
// The host owns the AnimationGraphInstance, the Pose and the transform; nothing here writes
// simulation state. Root deltas are visual unless the host forwards them to its own motor.
#pragma once
#include "engine/animation/AnimationPlayback.h"
#include "engine/render/Animation.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace aiverse::lib::animation {

struct RootMotionRouteStep {
    std::string parameter;   // graph parameter set to 1 during the step (all other step parameters 0)
    int clip = -1;           // clip whose root motion moves the host (-1: stand still)
    float duration = 1.0f;   // seconds; looping clips repeat, one-shot clips clamp at their end
    bool loop = true;
};

struct RootMotionHost {
    render::float3 position{};
    float yaw = 0;           // radians about +Y; model +Z faces (sin yaw, 0, cos yaw)
    render::mat4 matrix() const { return render::mat4::trs(position, render::quat::axisAngle({0, 1, 0}, yaw), {1, 1, 1}); }
};

class RootMotionRoute {
public:
    RootMotionRoute() = default;
    RootMotionRoute(const render::Model& model, int rootBone, std::vector<RootMotionRouteStep> steps)
        : model_(&model), root_(rootBone), steps_(std::move(steps)) {
        if (rootBone < 0 || size_t(rootBone) >= model.nodes.size()) throw std::invalid_argument("root motion route: invalid root bone");
        if (steps_.empty()) throw std::invalid_argument("root motion route: no steps");
        for (const auto& s : steps_) {
            if (s.parameter.empty() || !std::isfinite(s.duration) || s.duration <= 0)
                throw std::invalid_argument("root motion route: invalid step");
            if (s.clip >= int(model.clips.size())) throw std::invalid_argument("root motion route: invalid clip");
        }
    }
    size_t step() const { return step_; }
    float stepTime() const { return time_; }
    const std::vector<RootMotionRouteStep>& steps() const { return steps_; }
    // 1 for the active step's parameter, 0 for every other one.
    template <class Parameters> void writeParameters(Parameters& p) const {
        for (size_t i = 0; i < steps_.size(); ++i) p.set(steps_[i].parameter, 0.f);
        p.set(steps_[step_].parameter, 1.f);
    }
    // Advances by dt (any size: crosses as many steps as needed) and moves the host.
    void advance(float dt, RootMotionHost& host) {
        if (!model_ || !std::isfinite(dt) || dt < 0) return;
        while (dt > 0) {
            const auto& s = steps_[step_];
            const float slice = std::min(dt, s.duration - time_);
            apply(s, time_, time_ + slice, host);
            time_ += slice; dt -= slice;
            if (time_ >= s.duration - 1e-6f) { time_ = 0; step_ = (step_ + 1) % steps_.size(); ++completedSteps_; }
        }
    }
    uint64_t completedSteps() const { return completedSteps_; }

private:
    void apply(const RootMotionRouteStep& s, float from, float to, RootMotionHost& host) const {
        if (s.clip < 0 || to <= from) return;
        const auto& clip = model_->clips[size_t(s.clip)];
        double a = from, b = to;
        if (!s.loop) { a = std::min<double>(a, clip.duration); b = std::min<double>(b, clip.duration); }
        if (b <= a) return;
        const auto delta = extractClipRootDelta(*model_, clip, root_, a, b, s.loop);
        if (!delta) return;
        const render::quat hostRotation = render::quat::axisAngle({0, 1, 0}, host.yaw);
        host.position = host.position + hostRotation.rotate(delta->position);
        // Yaw of the delta rotation (the clips turn about +Y only).
        const render::float3 f = delta->rotation.rotate({0, 0, 1});
        host.yaw += std::atan2(f.x, f.z);
    }
    const render::Model* model_ = nullptr;
    int root_ = -1;
    std::vector<RootMotionRouteStep> steps_;
    size_t step_ = 0;
    float time_ = 0;
    uint64_t completedSteps_ = 0;
};

struct LegChain { int hip = -1, knee = -1, foot = -1; };

struct GroundAdaptSettings {
    float maxRaise = 0.35f;   // largest step up a foot follows (metres)
    float maxDrop = 0.25f;    // largest step down (pelvis lowers by the deeper foot)
};

struct GroundAdaptResult { float pelvisOffset = 0; float footOffset[2]{0, 0}; };

// `pose`/`world` are the evaluated model-space pose of a character drawn at `host` whose
// feet were animated on a flat floor at host.position.y. `ground(x, z)` returns the world
// floor height. Lowers the pelvis for the deeper foot, then reaches every ankle to its
// animated height above its own floor with two-bone IK (knee pole in front of the leg).
inline GroundAdaptResult adaptLegsToGround(const render::Model& model, render::Pose& pose, std::vector<render::mat4>& world,
                                           int pelvis, std::span<const LegChain> legs, const RootMotionHost& host,
                                           const std::function<float(float, float)>& ground,
                                           const GroundAdaptSettings& settings = {}) {
    GroundAdaptResult result;
    if (pelvis < 0 || size_t(pelvis) >= pose.size() || legs.size() > 2 || !ground) return result;
    const render::mat4 xf = host.matrix();
    std::vector<render::float3> ankles(legs.size());
    float lowest = 0;
    for (size_t i = 0; i < legs.size(); ++i) {
        const auto& m = world[size_t(legs[i].foot)];
        ankles[i] = {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
        const render::float3 w = xf.transformPoint(ankles[i]);
        float offset = ground(w.x, w.z) - host.position.y;
        if (!std::isfinite(offset)) offset = 0;
        offset = std::clamp(offset, -settings.maxDrop, settings.maxRaise);
        result.footOffset[i] = offset;
        lowest = std::min(lowest, offset);
    }
    if (lowest < 0) {
        pose[size_t(pelvis)].t.y += lowest;
        render::worldMatrices(model, pose, world);
        result.pelvisOffset = lowest;
    }
    for (size_t i = 0; i < legs.size(); ++i) {
        if (result.footOffset[i] == 0 && lowest == 0) continue;
        const auto& leg = legs[i];
        const render::float3 target = ankles[i] + render::float3{0, result.footOffset[i], 0};
        const auto& hip = world[size_t(leg.hip)];
        const render::float3 hipPos{hip.at(0, 3), hip.at(1, 3), hip.at(2, 3)};
        const render::quat footRotation = render::rotationOf(world[size_t(leg.foot)]);
        render::float3 forward = footRotation.rotate({0, 0, 1});
        forward = render::normalize(render::float3{forward.x, 0, forward.z} + render::float3{0, 0, 1e-4f});
        const render::float3 pole = (hipPos + target) * 0.5f + forward * 1.0f;
        render::solveTwoBoneIK(model, pose, world, leg.hip, leg.knee, leg.foot, target, pole, 1.f);
        // Keep the animated foot orientation (flat on its floor) after the shin moved.
        const render::quat shin = render::rotationOf(world[size_t(leg.knee)]);
        pose[size_t(leg.foot)].r = render::qnormalize(render::quat{-shin.x, -shin.y, -shin.z, shin.w} * footRotation);
        render::worldMatrices(model, pose, world);
    }
    return result;
}

} // namespace aiverse::lib::animation
