#pragma once
// MIMIC (video mocap) GPU twins (engine/animation/capture/GpuCapture.h) against the unchanged CPU references.
// Check: Tolerance (presentation data, float). Bounds as stated in GpuCapture.h; the measured maxima are printed.
// Data: the procedural humanoid in random poses with missing joints and estimator noise, a long clip that crosses
// the dispatch slice size, 68-point faces with blinks / smiles, hands with curled fingers.
#include "compute_gpu_common.h"
#include "engine/animation/capture/GpuCapture.h"
#include "engine/animation/capture/GpuPoseImage.h"
#include "engine/render/ProceduralHumanoid.h"
#include <algorithm>
#include <cstdio>
#include <numbers>

namespace aiverse::computegpu::test {
namespace video_mocap {
using namespace aiverse::animation::capture;
using render::float3;
using render::quat;
using J = CaptureJoint;

struct Rand {
    uint64_t s;
    explicit Rand(uint64_t seed) : s(seed * 0x9e3779b97f4a7c15ull + 7u) {}
    float uni() { s = s * 6364136223846793005ull + 1442695040888963407ull; return float((s >> 40) & 0xFFFFFF) / float(0x1000000); }
    float sym() { return uni() * 2.f - 1.f; }
};

inline float3 posOf(const render::mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }

inline std::map<std::string, std::string> rolesOf(const render::Model& model, const render::humanoid::HumanoidBones& b) {
    const auto& n = model.nodes;
    std::map<std::string, std::string> r = {
        {"Hips", n[size_t(b.hips)].name}, {"Spine", n[size_t(b.spine)].name}, {"Chest", n[size_t(b.chest)].name},
        {"UpperChest", n[size_t(b.upperChest)].name}, {"Neck", n[size_t(b.neck)].name}, {"Head", n[size_t(b.head)].name}};
    const char* side[2] = {"Left", "Right"};
    for (int s = 0; s < 2; ++s) {
        const std::string p = side[s];
        r[p + "Shoulder"] = n[size_t(b.clavicle[s])].name; r[p + "UpperArm"] = n[size_t(b.upperArm[s])].name;
        r[p + "LowerArm"] = n[size_t(b.foreArm[s])].name; r[p + "Hand"] = n[size_t(b.hand[s])].name;
        r[p + "UpperLeg"] = n[size_t(b.thigh[s])].name; r[p + "LowerLeg"] = n[size_t(b.shin[s])].name;
        r[p + "Foot"] = n[size_t(b.foot[s])].name; r[p + "Toes"] = n[size_t(b.toe[s])].name;
    }
    return r;
}

// A random but plausible pose: every bone turned up to `amount` rad around a random axis, hips moved.
inline render::Pose randomPose(const render::Model& m, const render::humanoid::HumanoidBones& b, Rand& r, float amount, float time) {
    render::Pose p; render::bindPose(m, p);
    for (size_t i = 0; i < m.nodes.size(); ++i)
        p[i].r = render::qnormalize(quat::axisAngle({r.sym(), r.sym(), r.sym()}, r.sym() * amount) * p[i].r);
    // The subject stays in a capture volume of a few metres (a room / a street shot), whatever the clip length.
    p[size_t(b.hips)].t = p[size_t(b.hips)].t + float3{3.f * std::sin(0.31f * time), 0.05f * r.sym(), 2.f * std::cos(0.23f * time)};
    return p;
}

// Canonical capture joints from world matrices, with dropped joints and noise.
inline CaptureFrame captureFrom(const render::humanoid::HumanoidBones& b, const std::vector<render::mat4>& w, float time, Rand& r, float noise, float drop) {
    CaptureFrame f; f.time = time;
    auto set = [&](J j, float3 p) {
        f.position[size_t(j)] = p + float3{r.sym(), r.sym(), r.sym()} * noise;
        f.confidence[size_t(j)] = r.uni() < drop ? 0.1f : 0.5f + 0.5f * r.uni();
    };
    auto R = [&](int n) { return render::rotationOf(w[size_t(n)]); };
    for (int s = 0; s < 2; ++s) {
        const bool L = s == 0;
        set(L ? J::LeftHip : J::RightHip, posOf(w[size_t(b.thigh[s])]));
        set(L ? J::LeftKnee : J::RightKnee, posOf(w[size_t(b.shin[s])]));
        set(L ? J::LeftAnkle : J::RightAnkle, posOf(w[size_t(b.foot[s])]));
        set(L ? J::LeftToe : J::RightToe, posOf(w[size_t(b.toe[s])]));
        set(L ? J::LeftHeel : J::RightHeel, posOf(w[size_t(b.foot[s])]) + R(b.foot[s]).rotate({0, -0.06f, -0.05f}));
        set(L ? J::LeftShoulder : J::RightShoulder, posOf(w[size_t(b.upperArm[s])]));
        set(L ? J::LeftElbow : J::RightElbow, posOf(w[size_t(b.foreArm[s])]));
        set(L ? J::LeftWrist : J::RightWrist, posOf(w[size_t(b.hand[s])]));
        set(L ? J::LeftHand : J::RightHand, posOf(w[size_t(b.hand[s])]) + R(b.hand[s]).rotate({0, -0.08f, 0}));
    }
    set(J::Pelvis, (f.position[size_t(J::LeftHip)] + f.position[size_t(J::RightHip)]) * 0.5f);
    set(J::Neck, (f.position[size_t(J::LeftShoulder)] + f.position[size_t(J::RightShoulder)]) * 0.5f);
    const float3 top = posOf(w[size_t(b.head)]) + R(b.head).rotate({0, 0.1f, 0});
    set(J::Head, top);
    set(J::LeftEar, top + R(b.head).rotate({0.075f, 0, 0}));
    set(J::RightEar, top + R(b.head).rotate({-0.075f, 0, 0}));
    set(J::Nose, top + R(b.head).rotate({0, -0.02f, 0.1f}));
    set(J::LeftEye, top + R(b.head).rotate({0.035f, 0.02f, 0.08f}));
    set(J::RightEye, top + R(b.head).rotate({-0.035f, 0.02f, 0.08f}));
    return f;
}

// Angle of a * conj(b) in double (acos of a float dot bottoms out at 0.04 deg).
inline float quatAngleDeg(quat a, quat b) {
    const double ax = a.x, ay = a.y, az = a.z, aw = a.w, bx = -double(b.x), by = -double(b.y), bz = -double(b.z), bw = b.w;
    const double x = aw * bx + ax * bw + ay * bz - az * by, y = aw * by - ax * bz + ay * bw + az * bx;
    const double z = aw * bz + ax * by - ay * bx + az * bw, w = aw * bw - ax * bx - ay * by - az * bz;
    return float(2.0 * std::atan2(std::sqrt(x * x + y * y + z * z), std::abs(w)) * 180.0 / std::numbers::pi);
}
inline float maxPosError(const std::vector<GpuVec4>& gpu, const CaptureTrack& cpu) {
    float worst = 0;
    for (size_t i = 0; i < cpu.frames.size(); ++i)
        for (size_t j = 0; j < kCaptureJointCount; ++j) {
            const auto& g = gpu[i * kCaptureJointCount + j];
            worst = std::max(worst, render::length(float3{g[0], g[1], g[2]} - cpu.frames[i].position[j]));
        }
    return worst;
}

inline void runCleanup(gfx::Device& d, GpuCapture& gpu, const render::Model& m, const render::humanoid::HumanoidBones& b) {
    // A long noisy clip (frames x joints crosses the dispatch slice) with irregular timing and dropouts.
    Rand r(11);
    CaptureTrack t; t.fps = 30;
    const size_t frames = spatial::kMaxGpuQueryEntries / kCaptureJointCount + 900;
    float time = 0;
    std::vector<render::mat4> w;
    for (size_t i = 0; i < frames; ++i) {
        Rand pr(i / 8 + 3);   // pose changes every 8 frames, noise every frame
        render::worldMatrices(m, randomPose(m, b, pr, 0.4f, time), w);
        t.frames.push_back(captureFrom(b, w, time, r, 0.01f, 0.08f));
        time += (1.f / 30.f) * (0.8f + 0.4f * r.uni());
    }
    // LOESS (offline smoothing) on world metres, after the CPU reject / fill steps (the twin starts there).
    CleanupSettings cs;
    cs.smooth = false; cs.normalizeBones = false;
    cleanTrack(t, cs);
    CaptureTrack want = t;
    for (size_t j = 0; j < kCaptureJointCount; ++j) smoothJoint(want, j, CleanupSettings{});
    Buffers buf(d);
    const auto packed = gpuPackTrack(t);
    const auto pos = buf.upload(packed), times = buf.upload(gpuPackTimes(t)), out = buf.make(packed.size() * 16);
    submit(d, [&] { return gpu.loess(d, pos, times, out, uint32_t(t.frames.size()), CleanupSettings{}.windowSeconds, CleanupSettings{}.minConfidence); });
    const auto got = buf.read<GpuVec4>(out, packed.size());
    const float loessErr = maxPosError(got, want);
    require(loessErr <= 1e-4f, "GPU loess max error " + std::to_string(loessErr) + " m", d);

    // Same on an image track (pixels).
    CaptureTrack img = t;
    img.space = CaptureSpace::Image; img.imageWidth = 1920; img.imageHeight = 1080;
    for (auto& f : img.frames) for (auto& p : f.position) p = float3{960.f + p.x * 400.f, 200.f + p.y * 400.f, p.z * 400.f};
    CaptureTrack wantImg = img;
    for (size_t j = 0; j < kCaptureJointCount; ++j) smoothJoint(wantImg, j, CleanupSettings{});
    const auto pimg = buf.upload(gpuPackTrack(img)), outImg = buf.make(packed.size() * 16);
    submit(d, [&] { return gpu.loess(d, pimg, times, outImg, uint32_t(img.frames.size()), CleanupSettings{}.windowSeconds, CleanupSettings{}.minConfidence); });
    const float loessPx = maxPosError(buf.read<GpuVec4>(outImg, packed.size()), wantImg);
    require(loessPx <= 2e-2f, "GPU loess image max error " + std::to_string(loessPx) + " px", d);

    // Bone-length normalisation.
    const auto len = estimateBoneLengths(want);
    CaptureTrack wantN = want;
    normalizeBoneLengths(wantN, len);
    const auto smoothed = buf.upload(gpuPackTrack(want)), bones = buf.upload(gpuPackBones(len)), outN = buf.make(packed.size() * 16);
    submit(d, [&] { return gpu.normalizeBones(d, smoothed, bones, outN, uint32_t(want.frames.size()), 0.3f); });
    const float boneErr = maxPosError(buf.read<GpuVec4>(outN, packed.size()), wantN);
    require(boneErr <= 1e-4f, "GPU bone normalisation max error " + std::to_string(boneErr) + " m", d);

    // Lifting frame scale on the image track.
    const auto L = defaultBoneLengths(1.7f);
    const auto bonesL = buf.upload(gpuPackBones(L)), outS = buf.make(img.frames.size() * 4);
    submit(d, [&] { return gpu.frameScale(d, pimg, bonesL, outS, uint32_t(img.frames.size()), 0.3f); });
    const auto gs = buf.read<float>(outS, img.frames.size());
    float scaleErr = 0;
    for (size_t i = 0; i < img.frames.size(); ++i) {
        const float c = frameScale(img.frames[i], L, 0.3f);
        scaleErr = std::max(scaleErr, std::abs(gs[i] - c) / std::max(1.f, std::abs(c)));
    }
    require(scaleErr <= 1e-5f, "GPU frame scale relative error " + std::to_string(scaleErr), d);
    std::printf("  video mocap cleanup: %zu frames, loess %.2e m / %.2e px, bones %.2e m, lift scale rel %.2e\n",
                t.frames.size(), double(loessErr), double(loessPx), double(boneErr), double(scaleErr));
}

inline void runSolve(gfx::Device& d, GpuCapture& gpu, const render::Model& m, const render::humanoid::HumanoidBones& b) {
    Rand r(5);
    CaptureTrack t; t.fps = 30;
    std::vector<std::array<HandPose, 2>> hands;
    std::vector<render::mat4> w;
    for (int i = 0; i < 240; ++i) {
        const float time = float(i) / 30.f;
        render::Pose p = randomPose(m, b, r, 0.5f, time);
        render::worldMatrices(m, p, w);
        t.frames.push_back(captureFrom(b, w, time, r, 0.004f, 0.06f));
        // Hands from the posed finger chains (some frames without hands).
        std::array<HandPose, 2> h{};
        for (int s = 0; s < 2; ++s) {
            h[size_t(s)].point[0] = posOf(w[size_t(b.hand[s])]);
            for (int f = 0; f < 5; ++f) {
                for (int j = 0; j < 3; ++j) h[size_t(s)].point[size_t(1 + 4 * f + j)] = posOf(w[size_t(b.fingers[size_t(s * 15 + f * 3 + j)])]);
                const int last = b.fingers[size_t(s * 15 + f * 3 + 2)];
                h[size_t(s)].point[size_t(4 + 4 * f)] = posOf(w[size_t(last)]) + render::rotationOf(w[size_t(last)]).rotate({0, -0.025f, 0});
            }
            h[size_t(s)].confidence.fill(i % 17 == 3 + s ? 0.1f : 0.9f);
        }
        hands.push_back(h);
    }
    std::string err;
    auto rb = bindRig(m, rolesOf(m, b), &err);
    require(bool(rb), "bind rig: " + err, d);
    const FingerChains chains = suggestFingerChains(m, b.hand[0], b.hand[1]);
    const GpuCaptureRig g = gpuPackRig(*rb);
    const float scale = 1.07f;
    const float3 origin = t.frames[0].position[size_t(J::Pelvis)];
    float worstRot = 0, worstT = 0, worstFinger = 0;
    for (RootMotion mode : {RootMotion::Full, RootMotion::InPlace, RootMotion::None}) {
        PoseSolveSettings ps; ps.rootMotion = mode;
        Buffers buf(d);
        std::vector<GpuVec4> hp;
        for (const auto& h : hands) gpuPackHands(hp, {&h[0], &h[1]});
        const uint32_t n = uint32_t(t.frames.size());
        const auto frames = buf.upload(gpuPackTrack(t)), rig = buf.upload(g.rig), nodes = buf.upload(g.nodes), nodeRot = buf.upload(g.nodeRot);
        const auto world = buf.make(size_t(n) * g.nodeCount * 16), out = buf.make(size_t(n) * (g.nodeCount + 1) * 16);
        const auto hb = buf.upload(hp), fr = buf.upload(gpuPackFingerRig(m, chains, b.hand[0], b.hand[1]));
        submit(d, [&] {
            return gpu.solvePoses(d, frames, rig, nodes, nodeRot, world, out, n, g.nodeCount, scale, origin, ps) &&
                   gpu.solveFingers(d, hb, fr, world, out, n, g.nodeCount, 0.3f);
        });
        const auto got = gpuUnpackPoses(*rb, buf.read<GpuVec4>(out, size_t(n) * (g.nodeCount + 1)), n);
        for (uint32_t i = 0; i < n; ++i) {
            render::Pose want = solveFrame(*rb, t.frames[i], scale, origin, ps);
            render::Pose body = want;
            solveFingers(m, want, chains, b.hand[0], b.hand[1], {&hands[i][0], &hands[i][1]});
            for (size_t k = 0; k < m.nodes.size(); ++k) {
                const float a = quatAngleDeg(got[i][k].r, want[k].r);
                const bool finger = std::find(std::begin(b.fingers), std::end(b.fingers), int(k)) != std::end(b.fingers);
                (finger ? worstFinger : worstRot) = std::max(finger ? worstFinger : worstRot, a);
            }
            const int hips = b.hips;
            worstT = std::max(worstT, render::length(got[i][size_t(hips)].t - want[size_t(hips)].t));
            (void)body;
        }
    }
    require(worstRot <= 0.01f, "GPU pose solve max rotation error " + std::to_string(worstRot) + " deg", d);
    require(worstFinger <= 0.01f, "GPU finger solve max rotation error " + std::to_string(worstFinger) + " deg", d);
    require(worstT <= 1e-4f, "GPU hips translation max error " + std::to_string(worstT) + " m", d);
    std::printf("  video mocap solve: %zu frames x %u bones x 3 root modes, body %.2e deg, fingers %.2e deg, hips %.2e m\n",
                t.frames.size(), g.nodeCount, double(worstRot), double(worstFinger), double(worstT));
}

// Synthetic 68-point face: eyes open / blink, mouth open / smile, brows, moved and scaled in the image.
inline std::vector<float3> face68(float blinkL, float blinkR, float jaw, float smile, float brow, float3 at, float s, Rand& r) {
    std::vector<float3> p(68);
    for (int k = 0; k < 17; ++k) p[size_t(k)] = {-1.f + 2.f * float(k) / 16.f, -0.4f - 0.6f * std::sin(float(k) / 16.f * 3.14159f), 0};
    for (int k = 0; k < 5; ++k) { p[size_t(17 + k)] = {-0.8f + 0.15f * float(k), 0.55f + brow, 0}; p[size_t(22 + k)] = {0.2f + 0.15f * float(k), 0.55f + brow, 0}; }
    for (int k = 0; k < 9; ++k) p[size_t(27 + k)] = {0.05f * float(k % 3 - 1), 0.3f - 0.08f * float(k), 0};
    auto eye = [&](int base, float cx, float blink) {
        const float hgt = 0.09f * (1.f - blink);
        p[size_t(base)] = {cx - 0.15f, 0.3f, 0}; p[size_t(base + 3)] = {cx + 0.15f, 0.3f, 0};
        p[size_t(base + 1)] = {cx - 0.05f, 0.3f + hgt, 0}; p[size_t(base + 2)] = {cx + 0.05f, 0.3f + hgt, 0};
        p[size_t(base + 5)] = {cx - 0.05f, 0.3f - hgt, 0}; p[size_t(base + 4)] = {cx + 0.05f, 0.3f - hgt, 0};
    };
    eye(36, -0.4f, blinkR); eye(42, 0.4f, blinkL);
    const float half = 0.35f * (1.f + 0.3f * smile);
    for (int k = 0; k < 12; ++k) { const float a = float(k) / 12.f * 6.28318f; p[size_t(48 + k)] = {half * std::cos(a + 3.14159f), -0.5f + (0.08f + jaw * 0.3f) * std::sin(a), 0}; }
    for (int k = 0; k < 8; ++k) { const float a = float(k) / 8.f * 6.28318f; p[size_t(60 + k)] = {0.7f * half * std::cos(a + 3.14159f), -0.5f + jaw * 0.25f * std::sin(-a), 0}; }
    for (auto& q : p) q = at + float3{q.x * s + r.sym() * 0.3f, q.y * s + r.sym() * 0.3f, 0};
    return p;
}

inline void runFace(gfx::Device& d, GpuCapture& gpu) {
    Rand r(21);
    std::vector<std::vector<float3>> frames;
    std::vector<float> times;
    for (int i = 0; i < 600; ++i) {
        const float t = float(i) / 30.f;
        times.push_back(t);
        if (i % 97 == 50) { frames.emplace_back(); continue; }   // face lost
        const float blink = (i % 45) < 4 ? 1.f : 0.f;
        frames.push_back(face68(blink, i % 120 < 60 ? blink : 0.f, 0.5f + 0.5f * std::sin(t * 2.f), std::max(0.f, std::sin(t * 0.7f)),
                                0.05f * std::sin(t), {640.f + 40.f * std::sin(t), 360.f, 0}, 120.f + 20.f * std::sin(0.5f * t), r));
    }
    FaceTrack want = faceFromLandmarks68(frames, times);
    std::vector<FaceMeasures> ms;
    for (const auto& p : frames) ms.push_back(measureFace68(p));
    const FaceNeutral neutral = calibrateFace(ms);
    Buffers buf(d);
    const uint32_t n = uint32_t(frames.size());
    const auto pts = buf.upload(gpuPackFace68(frames)), out = buf.make(size_t(n) * kGpuFaceStride * 16);
    submit(d, [&] { return gpu.faceChannels(d, pts, out, n, neutral); });
    FaceTrack got = want;
    gpuUnpackFaceTrack(got, buf.read<GpuVec4>(out, size_t(n) * kGpuFaceStride));
    float chErr = 0;
    for (size_t i = 0; i < n; ++i) {
        chErr = std::max(chErr, std::abs(got.frames[i].confidence - want.frames[i].confidence));
        for (size_t c = 0; c < kFaceChannelCount; ++c) chErr = std::max(chErr, std::abs(got.frames[i].value[c] - want.frames[i].value[c]));
    }
    require(chErr <= 1e-4f, "GPU face channels max error " + std::to_string(chErr), d);
    // Smoothing on the CPU channels.
    FaceTrack sm = want;
    smoothFace(sm);
    const auto face = buf.upload(gpuPackFaceTrack(want)), tb = buf.upload(times), outS = buf.make(size_t(n) * kGpuFaceStride * 16);
    submit(d, [&] { return gpu.smoothFace(d, face, tb, outS, n); });
    FaceTrack gs = want;
    gpuUnpackFaceTrack(gs, buf.read<GpuVec4>(outS, size_t(n) * kGpuFaceStride));
    float smErr = 0;
    for (size_t i = 0; i < n; ++i) {
        smErr = std::max(smErr, std::abs(gs.frames[i].confidence - sm.frames[i].confidence));
        for (size_t c = 0; c < kFaceChannelCount; ++c) smErr = std::max(smErr, std::abs(gs.frames[i].value[c] - sm.frames[i].value[c]));
    }
    require(smErr <= 1e-4f, "GPU face smoothing max error " + std::to_string(smErr), d);
    std::printf("  video mocap face: %u frames, channels %.2e, smoothing %.2e\n", n, double(chErr), double(smErr));
}

inline void runFeet(gfx::Device& d, GpuCapture& gpu, const render::Model& m, const render::humanoid::HumanoidBones& b) {
    // The procedural walk: ground-aligned capture, contacts, lock targets on the CPU; the per-frame lock on both.
    render::humanoid::HumanoidBones wb;
    const render::Model walker = render::humanoid::makeHumanoid(&wb);
    const render::AnimClip* walk = nullptr;
    for (const auto& c : walker.clips) if (c.name == "Walk") walk = &c;
    require(walk != nullptr, "procedural Walk clip", d);
    Rand r(31);
    CaptureTrack t; t.fps = 30;
    std::vector<render::mat4> w;
    for (int i = 0; i < 300; ++i) {
        const float tm = std::fmod(float(i) / 30.f, walk->duration);
        render::Pose p; render::bindPose(walker, p); render::sampleClip(*walk, tm, p, 1.f);
        render::worldMatrices(walker, p, w);
        CaptureFrame f = captureFrom(wb, w, float(i) / 30.f, r, 0.006f, 0.02f);
        for (auto& q : f.position) q.y -= 0.03f * r.uni();   // some points below the ground
        t.frames.push_back(f);
    }
    (void)m; (void)b;
    ContactSettings cs;
    const FootContacts contacts = detectContacts(t, cs);
    CaptureTrack want = t;
    lockFeet(want, contacts, cs);
    Buffers buf(d);
    const auto pos = buf.upload(gpuPackTrack(t)), targets = buf.upload(gpuPackFootTargets(t, contacts, cs));
    submit(d, [&] { return gpu.lockFeet(d, pos, targets, uint32_t(t.frames.size()), cs); });
    const float err = maxPosError(buf.read<GpuVec4>(pos, t.frames.size() * kCaptureJointCount), want);
    require(err <= 1e-4f, "GPU foot lock max error " + std::to_string(err) + " m", d);
    std::printf("  video mocap feet: %zu frames, foot lock + knee IK %.2e m\n", t.frames.size(), double(err));
}


inline void runPoseImage(gfx::Device& d) {
    GpuPoseImage gpu;
    require(gpu.initialize(d), "pose image kernels", d);
    Rand r(41);
    const int W = 641, H = 479;   // odd sizes
    std::vector<uint32_t> pic(size_t(W) * size_t(H));
    for (auto& p : pic) p = uint32_t(r.uni() * 16777215.f) | 0xff000000u;
    Buffers buf(d);
    const auto rgba = buf.upload(pic);
    float tensorErr = 0;
    int cases = 0;
    for (int rot : {0, 90, 180, 270})
        for (int variant = 0; variant < 3; ++variant) {
            const ImageView img{pic.data(), W, H, rot, 0};
            TensorSpec t;
            if (variant == 1) { t.width = 288; t.height = 384; t.bgr = true; }
            if (variant == 2) { t.width = 192; t.height = 256; t.mean = {0, 0, 0}; t.stdev = {255, 255, 255}; }
            // whole picture, a tracked box inside, a box hanging off the picture edge
            const CropBox boxes[3] = {fullFrameBox(img, t),
                                      fitAspect({float(img.displayWidth()) * 0.4f, float(img.displayHeight()) * 0.55f, 120.f, 260.f}, float(t.width) / float(t.height), 1.25f),
                                      fitAspect({-20.f, float(img.displayHeight()) - 10.f, 200.f, 150.f}, float(t.width) / float(t.height), 1.25f)};
            for (const CropBox& box : boxes) {
                std::vector<float> want(size_t(3 * t.width * t.height));
                cropToTensor(img, box, t, want.data());
                const auto out = buf.make(want.size() * 4);
                submit(d, [&] { return gpu.cropToTensor(d, rgba, out, W, H, rot, box, t); });
                const auto got = buf.read<float>(out, want.size());
                for (size_t i = 0; i < want.size(); ++i) tensorErr = std::max(tensorErr, std::abs(got[i] - want[i]));
                ++cases;
            }
        }
    require(tensorErr <= 1e-4f, "GPU crop tensor max error " + std::to_string(tensorErr), d);
    // Heatmaps (17 x 64 x 48) and SimCC (133 keypoints, 576 / 768 bins), random scores with plateaus.
    const int K = 17, HH = 64, HW = 48;
    std::vector<float> hm(size_t(K * HH * HW));
    for (auto& v : hm) v = std::floor(r.uni() * 200.f) / 200.f;   // ties: the first maximum wins on both sides
    TensorSpec t;
    const auto want = decodeHeatmaps(hm.data(), K, HH, HW, t);
    const auto hb = buf.upload(hm), ho = buf.make(size_t(K) * 16);
    submit(d, [&] { return gpu.decodeHeatmaps(d, hb, ho, K, HH, HW, t); });
    const auto gh = buf.read<GpuVec4>(ho, size_t(K));
    float decErr = 0;
    bool scoresEqual = true;
    for (int k = 0; k < K; ++k) {
        decErr = std::max({decErr, std::abs(gh[size_t(k)][0] - want[size_t(k)].u), std::abs(gh[size_t(k)][1] - want[size_t(k)].v)});
        scoresEqual = scoresEqual && gh[size_t(k)][2] == want[size_t(k)].score;
    }
    const int KS = 133, WX = 576, HY = 768;
    std::vector<float> sx(size_t(KS * WX)), sy(size_t(KS * HY));
    for (auto& v : sx) v = std::floor(r.uni() * 500.f) / 500.f;
    for (auto& v : sy) v = std::floor(r.uni() * 500.f) / 500.f;
    const auto ws = decodeSimcc(sx.data(), sy.data(), KS, WX, HY, 2.f);
    const auto bx = buf.upload(sx), by = buf.upload(sy), so = buf.make(size_t(KS) * 16);
    submit(d, [&] { return gpu.decodeSimcc(d, bx, by, so, KS, WX, HY, 2.f); });
    const auto gs = buf.read<GpuVec4>(so, size_t(KS));
    for (int k = 0; k < KS; ++k) {
        decErr = std::max({decErr, std::abs(gs[size_t(k)][0] - ws[size_t(k)].u), std::abs(gs[size_t(k)][1] - ws[size_t(k)].v)});
        scoresEqual = scoresEqual && gs[size_t(k)][2] == ws[size_t(k)].score;
    }
    require(decErr <= 1e-4f && scoresEqual, "GPU keypoint decode max error " + std::to_string(decErr) + (scoresEqual ? "" : ", scores differ"), d);
    gpu.shutdown(d);
    std::printf("  video mocap pose image: %d crops (4 rotations, RGB/BGR, edge boxes) tensor %.2e; heatmap + SimCC decode %.2e px, scores equal\n",
                cases, double(tensorErr), double(decErr));
}

} // namespace video_mocap

inline int runVideoMocapGpu(gfx::Device& d) {
    using namespace video_mocap;
    try {
        GpuCapture gpu;
        if (!gpu.initialize(d)) { std::cout << "SKIP video mocap GPU kernels unsupported: " << d.lastError() << '\n'; return 77; }
        render::humanoid::HumanoidBones b;
        const render::Model m = render::humanoid::makeHumanoidSkeleton(&b);
        runCleanup(d, gpu, m, b);
        runSolve(d, gpu, m, b);
        runFace(d, gpu);
        runFeet(d, gpu, m, b);
        runPoseImage(d);
        gpu.shutdown(d);
    } catch (const std::exception& e) {
        std::cout << "VIDEO MOCAP GPU FAIL: " << e.what() << '\n';
        return 1;
    }
    std::cout << "VIDEO MOCAP GPU twins PASS\n";
    return 0;
}
} // namespace aiverse::computegpu::test
