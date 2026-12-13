#pragma once
// Motion Director GPU twin (engine/animation/director/GpuMotionEval.h) against the unchanged CPU reference
// (evaluateStubFrame). Check: Tolerance (presentation clip, float). Bounds as stated in GpuMotionEval.h; the measured
// maxima are printed. Data: the procedural humanoid with its walk clip speed-matched to a curved path, a synthetic clip
// with step and cubic channels, key poses from bones and from a sampled clip (blend and hold), a pelvis target, two hand
// targets (world and root space, one with an end rotation), a foot plant; a short and a dense sequence
// (one dispatch slice holds about four million frames, so chunking is not reached here).
#include "compute_gpu_common.h"
#include "engine/animation/director/GpuMotionEval.h"
#include "engine/render/ProceduralHumanoid.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <numbers>

namespace aiverse::computegpu::test {
namespace motion_director {
using namespace aiverse::animation::director;
using render::float3;
using render::quat;

// Angle of a * conj(b) via atan2: robust to tiny magnitude differences between
// the CPU and GPU quaternions (acos of the dot product would exaggerate those).
inline float angleDeg(quat a, quat b) {
    const double ax = a.x, ay = a.y, az = a.z, aw = a.w, bx = -double(b.x), by = -double(b.y), bz = -double(b.z), bw = b.w;
    const double w = aw * bw - ax * bx - ay * by - az * bz;
    const double x = aw * bx + ax * bw + ay * bz - az * by;
    const double y = aw * by - ax * bz + ay * bw + az * bx;
    const double z = aw * bz + ax * by - ay * bx + az * bw;
    return float(2.0 * std::atan2(std::sqrt(x * x + y * y + z * z), std::abs(w)) * 180.0 / std::numbers::pi);
}

// Step translation + cubic rotation channel on the head and the left forearm.
inline render::AnimClip extraClip(const render::Model& m, const render::humanoid::HumanoidBones& b) {
    render::AnimClip c; c.name = "Extra"; c.duration = 2.f;
    render::AnimChannel step; step.node = b.head; step.path = render::AnimChannel::Translation; step.interp = render::AnimChannel::Step;
    step.comps = 3; step.times = {0.f, 0.7f, 1.4f};
    for (float k : {0.f, 1.f, 2.f}) { const auto t = m.nodes[size_t(b.head)].t; step.values.insert(step.values.end(), {t.x + 0.01f * k, t.y, t.z}); }
    render::AnimChannel cubic; cubic.node = b.foreArm[0]; cubic.path = render::AnimChannel::Rotation; cubic.interp = render::AnimChannel::CubicSpline;
    cubic.comps = 4; cubic.times = {0.f, 1.f, 2.f};
    for (float a : {0.f, 0.6f, 0.2f}) {
        const quat q = render::quat::axisAngle({1, 0, 0}, a);
        cubic.values.insert(cubic.values.end(), {0.1f, 0.f, 0.f, 0.f, q.x, q.y, q.z, q.w, 0.f, 0.2f, 0.f, 0.f});
    }
    c.channels = {step, cubic};
    return c;
}

inline MotionSequence sequence(const render::Model& m, const render::humanoid::HumanoidBones& b, float duration, float fps) {
    MotionSequence s; s.name = "gpu"; s.duration = duration; s.fps = fps;
    s.root.enabled = true;
    s.root.path.points = {{0, 0, 0}, {0.5f, 0, 2}, {2, 0, 3}, {3, 0, 1.5f}};
    std::string error;
    if (!s.root.path.build(&error)) throw std::runtime_error("path: " + error);
    s.clips.push_back({"Walk", 0.f, 0.f, 1.f, 1.f, true});
    s.clips.push_back({"Extra", 0.2f, 0.f, 1.f, 0.6f, true});
    auto name = [&](int node) { return m.nodes[size_t(node)].name; };
    KeyPose nod; nod.id = "nod"; nod.time = duration * 0.3f; nod.hold = duration * 0.1f;
    nod.bones.push_back({name(b.head), render::quat::axisAngle({1, 0, 0}, 0.35f), std::nullopt});
    nod.bones.push_back({name(b.spine), render::quat::axisAngle({0, 0, 1}, 0.15f), float3{0, 0.12f, 0.02f}});
    KeyPose idle; idle.id = "idle"; idle.time = duration * 0.6f; idle.sourceClip = "Idle"; idle.sourceTime = 0.5f;
    s.keyPoses = {nod, idle};
    EffectorTrack hips; hips.id = "hips"; hips.bone = name(b.hips); hips.fade = 0.3f;
    hips.keys = {{duration * 0.5f, {0.4f, 0.85f, 2.4f}, std::nullopt, 0.7f, false}};
    EffectorTrack reach; reach.id = "reach"; reach.bone = name(b.hand[1]); reach.fade = 0.4f;
    reach.keys = {{duration * 0.25f, {0.3f, 1.3f, 1.3f}, render::quat::axisAngle({0, 1, 0}, 0.8f), 1.f, false},
                  {duration * 0.45f, {0.9f, 1.5f, 2.6f}, std::nullopt, 1.f, false}};
    EffectorTrack wave; wave.id = "wave"; wave.bone = name(b.hand[0]); wave.space = EffectorSpace::Root; wave.fade = 0.3f;
    wave.keys = {{duration * 0.7f, {0.35f, 1.45f, 0.25f}, std::nullopt, 1.f, false}};
    EffectorTrack foot; foot.id = "plant"; foot.bone = name(b.foot[1]); foot.fade = 0.2f;
    foot.keys = {{duration * 0.8f, {2.6f, 0.08f, 2.2f}, std::nullopt, 1.f, true}, {duration * 0.9f, {2.6f, 0.08f, 2.2f}, std::nullopt, 1.f, false}};
    s.effectors = {reach, wave, foot, hips};   // the plan moves the pelvis first
    s.providerParams.set("referenceSpeed", Json::object());
    return s;
}

inline void runCase(gfx::Device& d, GpuMotionEval& gpu, const render::Model& m, const render::humanoid::HumanoidBones& b,
                    float duration, float fps, const char* label) {
    const MotionSequence s = sequence(m, b, duration, fps);
    std::string why;
    MotionRequest req; req.sequence = &s; req.skeleton = &m;
    StubMotionProvider stub;
    StubPlan plan; MotionResult diag;
    require(stub.plan(req, plan, diag), "plan: " + diag.error, d);
    const GpuMotionPack pk = gpuPackMotionPlan(plan);
    require(pk.error.empty(), "pack: " + pk.error, d);
    Buffers buf(d);
    const auto meta = buf.upload(pk.meta), data = buf.upload(pk.data), planBuf = buf.upload(pk.plan);
    const size_t slots = size_t(pk.frames) * pk.nodes * 3;
    const auto pose = buf.make(slots * 16), world = buf.make(slots * 16);
    submit(d, [&] { return gpu.evaluate(d, pk, meta, data, planBuf, pose, world); });
    std::vector<render::Pose> got;
    gpuUnpackMotionPoses(buf.read<GpuMotionVec4>(pose, slots), pk.frames, pk.nodes, got);
    float tErr = 0, rErr = 0, sErr = 0;
    render::Pose want; std::vector<render::mat4> w;
    size_t worstFrame = 0, worstNode = 0;
    for (size_t f = 0; f < plan.frames.size(); ++f) {
        evaluateStubFrame(plan, f, want, w);
        for (size_t n = 0; n < want.size(); ++n) {
            tErr = std::max(tErr, render::length(got[f][n].t - want[n].t));
            sErr = std::max(sErr, render::length(got[f][n].s - want[n].s));
            const float a = angleDeg(got[f][n].r, want[n].r);
            if (a > rErr) { rErr = a; worstFrame = f; worstNode = n; }
        }
    }
    std::printf("  motion director %s: %u frames x %u nodes, translation %.2e m, rotation %.2e deg (frame %zu, %s), scale %.2e\n",
                label, pk.frames, pk.nodes, double(tErr), double(rErr), worstFrame, m.nodes[worstNode].name.c_str(), double(sErr));
    if (std::getenv("MD_GPU_DEBUG")) {
        evaluateStubFrame(plan, worstFrame, want, w);
        for (size_t n = 0; n < want.size(); ++n) {
            const float a = angleDeg(got[worstFrame][n].r, want[n].r);
            if (a > 1e-3f) std::printf("    %s %.4f  cpu %f %f %f %f gpu %f %f %f %f\n", m.nodes[n].name.c_str(), double(a), want[n].r.x, want[n].r.y, want[n].r.z, want[n].r.w,
                                      got[worstFrame][n].r.x, got[worstFrame][n].r.y, got[worstFrame][n].r.z, got[worstFrame][n].r.w);
        }
    }
    require(tErr <= 1e-4f, std::string(label) + " translation error " + std::to_string(tErr), d);
    require(rErr <= 0.02f, std::string(label) + " rotation error " + std::to_string(rErr) + " deg", d);
    require(sErr <= 1e-5f, std::string(label) + " scale error " + std::to_string(sErr), d);
}

} // namespace motion_director

inline int runMotionDirectorGpu(gfx::Device& d) {
    using namespace motion_director;
    try {
        GpuMotionEval gpu;
        if (!gpu.initialize(d)) { std::cout << "SKIP Motion Director GPU kernel unsupported: " << d.lastError() << '\n'; return 77; }
        render::humanoid::HumanoidBones b;
        render::Model m = render::humanoid::makeHumanoid(&b);
        m.clips.push_back(extraClip(m, b));
        runCase(d, gpu, m, b, 4.f, 30.f, "4 s at 30 fps");
        runCase(d, gpu, m, b, 12.f, 120.f, "12 s at 120 fps");
        gpu.shutdown(d);
    } catch (const std::exception& e) {
        std::cout << "MOTION DIRECTOR GPU FAIL: " << e.what() << '\n';
        return 1;
    }
    std::cout << "MOTION DIRECTOR GPU twin PASS\n";
    return 0;
}

} // namespace aiverse::computegpu::test
