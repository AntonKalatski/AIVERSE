// MIMIC (video mocap) stage C2: solving rig rotations from a world capture track, retargeted onto rigs with other
// proportions, bind poses and bone axes. Ground truth: the procedural humanoid's Walk / TurnLeft clips; the capture
// track is built from its joint positions, solved back, and the joint positions are compared.
#include "engine/animation/capture/PoseSolver.h"
#include "engine/animation/capture/TrackCleanup.h"
#include "engine/render/ProceduralHumanoid.h"
#include <cmath>
#include <cstdio>
#include <numbers>

namespace aiverse::platform { bool readContentFile(const std::string&, std::string&) { return false; } }

using namespace aiverse;
using namespace aiverse::animation::capture;
using render::float3;
using render::quat;
using J = CaptureJoint;

static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "video_mocap_solve: FAIL %s\n", what); ++failures; }
}
static float3 pos(const render::mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }

struct Rig {
    render::Model model;
    render::humanoid::HumanoidBones b;
    std::map<std::string, std::string> roles() const {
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
    std::vector<render::mat4> world(const render::Pose& p) const { std::vector<render::mat4> w; render::worldMatrices(model, p, w); return w; }
    std::vector<render::mat4> sample(const render::AnimClip& c, float t) const {
        render::Pose p; render::bindPose(model, p); render::sampleClip(c, t, p, 1.f); return world(p);
    }
};

// Canonical capture joints from the rig's world matrices (what a perfect 3D estimator would report).
static CaptureFrame captureFrom(const Rig& r, const std::vector<render::mat4>& w, float time) {
    CaptureFrame f; f.time = time;
    auto set = [&](J j, float3 p) { f.position[size_t(j)] = p; f.confidence[size_t(j)] = 0.95f; };
    auto R = [&](int n) { return render::rotationOf(w[size_t(n)]); };
    const auto& b = r.b;
    for (int s = 0; s < 2; ++s) {
        const bool L = s == 0;
        set(L ? J::LeftHip : J::RightHip, pos(w[size_t(b.thigh[s])]));
        set(L ? J::LeftKnee : J::RightKnee, pos(w[size_t(b.shin[s])]));
        set(L ? J::LeftAnkle : J::RightAnkle, pos(w[size_t(b.foot[s])]));
        set(L ? J::LeftToe : J::RightToe, pos(w[size_t(b.toe[s])]));
        set(L ? J::LeftHeel : J::RightHeel, pos(w[size_t(b.foot[s])]) + R(b.foot[s]).rotate({0, -0.06f, -0.05f}));
        set(L ? J::LeftShoulder : J::RightShoulder, pos(w[size_t(b.upperArm[s])]));
        set(L ? J::LeftElbow : J::RightElbow, pos(w[size_t(b.foreArm[s])]));
        set(L ? J::LeftWrist : J::RightWrist, pos(w[size_t(b.hand[s])]));
        set(L ? J::LeftHand : J::RightHand, pos(w[size_t(b.hand[s])]) + R(b.hand[s]).rotate({0, -0.08f, 0}));
    }
    set(J::Pelvis, (f.position[size_t(J::LeftHip)] + f.position[size_t(J::RightHip)]) * 0.5f);
    set(J::Neck, (f.position[size_t(J::LeftShoulder)] + f.position[size_t(J::RightShoulder)]) * 0.5f);
    const float3 top = pos(w[size_t(b.head)]) + R(b.head).rotate({0, 0.1f, 0});
    set(J::Head, top);
    set(J::LeftEar, top + R(b.head).rotate({0.075f, 0, 0}));
    set(J::RightEar, top + R(b.head).rotate({-0.075f, 0, 0}));
    set(J::Nose, top + R(b.head).rotate({0, -0.02f, 0.1f}));
    set(J::LeftEye, top + R(b.head).rotate({0.035f, 0.02f, 0.08f}));
    set(J::RightEye, top + R(b.head).rotate({-0.035f, 0.02f, 0.08f}));
    return f;
}

// Same skeleton, other proportions, T-pose arms and random bone axes (world bind positions are kept).
static Rig variantRig(float scale) {
    Rig r;
    r.model = render::humanoid::makeHumanoidSkeleton(&r.b);
    for (int s = 0; s < 2; ++s) {
        const float x = s == 0 ? 1.f : -1.f;
        r.model.nodes[size_t(r.b.foreArm[s])].t = {0.28f * x, 0, 0};
        r.model.nodes[size_t(r.b.hand[s])].t = {0.25f * x, 0, 0};
    }
    for (auto& n : r.model.nodes) { n.t = n.t * scale; n.name = "mix_" + n.name; }
    // Random world bind rotations q_n: r_n = conj(q_parent) q_n, t_n = conj(q_parent) t_n.
    uint64_t seed = 12345;
    auto uni = [&] { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return float((seed >> 40) & 0xFFFFFF) / float(0x1000000); };
    std::vector<quat> q(r.model.nodes.size());
    for (auto& v : q) v = quat::axisAngle({uni() - 0.5f, uni() - 0.5f, uni() - 0.5f}, (uni() - 0.5f) * 3.f);
    for (size_t i = 0; i < r.model.nodes.size(); ++i) {
        auto& n = r.model.nodes[i];
        const quat qp = n.parent >= 0 ? q[size_t(n.parent)] : quat{};
        const quat cp{-qp.x, -qp.y, -qp.z, qp.w};
        n.r = render::qnormalize(cp * q[i]);
        n.t = cp.rotate(n.t);
    }
    return r;
}

static float angleDeg(float3 a, float3 b) {
    const float c = render::dot(render::normalize(a), render::normalize(b));
    return std::acos(std::clamp(c, -1.f, 1.f)) * 180.f / std::numbers::pi_v<float>;
}

static void solveBack(const Rig& src, const render::AnimClip& clip, const char* label) {
    CaptureTrack t; t.fps = 30;
    for (int i = 0; i <= 45; ++i) { const float tm = std::min(clip.duration, float(i) / 30.f); t.frames.push_back(captureFrom(src, src.sample(clip, tm), float(i) / 30.f)); }

    // Same rig: joint positions relative to the hips match the ground truth.
    PoseSolveResult r = solveTrack(t, src.model, src.roles());
    check(r.ok, "solve on the source rig");
    if (!r.ok) { std::fprintf(stderr, "  %s\n", r.error.c_str()); return; }
    check(std::abs(r.scale - 1.f) < 0.01f, "automatic scale on the source rig is 1");
    float worst = 0, worstRoot = 0;
    const auto& b = src.b;
    const int joints[] = {b.shin[0], b.shin[1], b.foot[0], b.foot[1], b.toe[0], b.toe[1], b.foreArm[0], b.foreArm[1], b.hand[0], b.hand[1], b.head};
    for (size_t i = 0; i < t.frames.size(); ++i) {
        const auto gw = src.sample(clip, std::min(clip.duration, float(i) / 30.f));
        const auto sw = src.world(r.poses[i]);
        for (int j : joints) {
            const float3 g = pos(gw[size_t(j)]) - pos(gw[size_t(b.hips)]), s = pos(sw[size_t(j)]) - pos(sw[size_t(b.hips)]);
            worst = std::max(worst, render::length(g - s));
        }
        const float3 gr = pos(gw[size_t(b.hips)]) - pos(src.sample(clip, 0)[size_t(b.hips)]);
        const float3 sr = pos(sw[size_t(b.hips)]) - pos(src.world(r.poses[0])[size_t(b.hips)]);
        worstRoot = std::max(worstRoot, render::length(gr - sr));
    }
    std::printf("video_mocap_solve: %s source rig: max joint error %.4f m, root %.4f m\n", label, worst, worstRoot);
    check(worst < 0.03f, "joint positions on the source rig within 3 cm");
    check(worstRoot < 0.005f, "root motion follows the pelvis");
    check(!r.clip.channels.empty() && std::abs(r.clip.duration - 1.5f) < 1e-4f, "clip baked");

    // Other rig: limb directions and bend planes match the capture.
    const Rig v = variantRig(1.2f);
    PoseSolveResult rv = solveTrack(t, v.model, v.roles());
    check(rv.ok && std::abs(rv.scale - 1.2f) < 0.01f, "solve on a variant rig with scale 1.2");
    if (!rv.ok) return;
    float worstDir = 0, worstPlane = 0, worstPos = 0;
    for (size_t i = 0; i < t.frames.size(); ++i) {
        const auto w = v.world(rv.poses[i]);
        const auto& f = t.frames[i];
        const auto& vb = v.b;
        struct Seg { int a, c; J ja, jc; } segs[] = {
            {vb.thigh[0], vb.shin[0], J::LeftHip, J::LeftKnee}, {vb.shin[0], vb.foot[0], J::LeftKnee, J::LeftAnkle},
            {vb.thigh[1], vb.shin[1], J::RightHip, J::RightKnee}, {vb.shin[1], vb.foot[1], J::RightKnee, J::RightAnkle},
            {vb.upperArm[0], vb.foreArm[0], J::LeftShoulder, J::LeftElbow}, {vb.foreArm[0], vb.hand[0], J::LeftElbow, J::LeftWrist},
            {vb.upperArm[1], vb.foreArm[1], J::RightShoulder, J::RightElbow}, {vb.foreArm[1], vb.hand[1], J::RightElbow, J::RightWrist},
            {vb.foot[0], vb.toe[0], J::LeftAnkle, J::LeftToe}, {vb.foot[1], vb.toe[1], J::RightAnkle, J::RightToe}};
        for (const auto& sg : segs)
            worstDir = std::max(worstDir, angleDeg(pos(w[size_t(sg.c)]) - pos(w[size_t(sg.a)]), f.position[size_t(sg.jc)] - f.position[size_t(sg.ja)]));
        for (int s = 0; s < 2; ++s) {
            const float3 rigFoot = pos(w[size_t(vb.foot[s])]) - pos(w[size_t(vb.hips)]);
            const float3 capFoot = (f.position[size_t(s ? J::RightAnkle : J::LeftAnkle)] - f.position[size_t(J::Pelvis)]) * 1.2f;
            const float3 rigHipMid = (pos(w[size_t(vb.thigh[0])]) + pos(w[size_t(vb.thigh[1])])) * 0.5f - pos(w[size_t(vb.hips)]);
            worstPos = std::max(worstPos, render::length(rigFoot - rigHipMid - capFoot));
            // bend plane of the knee
            const float3 n1 = render::cross(pos(w[size_t(vb.shin[s])]) - pos(w[size_t(vb.thigh[s])]), pos(w[size_t(vb.foot[s])]) - pos(w[size_t(vb.shin[s])]));
            const J h = s ? J::RightHip : J::LeftHip, k = s ? J::RightKnee : J::LeftKnee, a = s ? J::RightAnkle : J::LeftAnkle;
            const float3 n2 = render::cross(f.position[size_t(k)] - f.position[size_t(h)], f.position[size_t(a)] - f.position[size_t(k)]);
            if (render::length(n2) > 0.02f) worstPlane = std::max(worstPlane, angleDeg(n1, n2));
        }
    }
    std::printf("video_mocap_solve: %s variant rig: max limb direction error %.3f deg, knee plane %.3f deg, foot %.4f m\n", label, worstDir, worstPlane, worstPos);
    check(worstDir < 1.f, "limb directions on the variant rig within 1 degree");
    check(worstPlane < 2.f, "knee bend planes on the variant rig within 2 degrees");
    check(worstPos < 0.01f, "scaled foot positions on the variant rig within 1 cm");
}

static void sparseFormat(const Rig& src, const render::AnimClip& clip) {
    // COCO 17 has no heels, toes, hands or neck point of its own: feet and hands follow the shins / forearms.
    CaptureTrack t; t.fps = 30;
    for (int i = 0; i < 20; ++i) {
        CaptureFrame f = captureFrom(src, src.sample(clip, float(i) / 30.f), float(i) / 30.f);
        for (J j : {J::LeftHeel, J::RightHeel, J::LeftToe, J::RightToe, J::LeftHand, J::RightHand}) f.confidence[size_t(j)] = 0;
        t.frames.push_back(f);
    }
    PoseSolveResult r = solveTrack(t, src.model, src.roles());
    check(r.ok, "solve without feet and hand points");
    if (r.ok) {
        render::Pose bind; render::bindPose(src.model, bind);
        const int foot = src.b.foot[0];
        float d = 0;
        for (const auto& p : r.poses) d = std::max(d, std::abs(std::abs(render::dot(p[size_t(foot)].r, bind[size_t(foot)].r)) - 1.f));
        check(d < 1e-5f, "feet keep their bind local rotation without toe points");
    }
}

static void noisyEndToEnd(const Rig& src, const render::AnimClip& clip) {
    // Estimator-like noise (1 cm per axis) and dropouts, cleaned, then solved: joints stay within 4 cm.
    uint64_t seed = 99;
    auto g = [&] { float a = 0; for (int k = 0; k < 4; ++k) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; a += float((seed >> 40) & 0xFFFFFF) / float(0x1000000) - 0.5f; } return a * 1.732f; };
    CaptureTrack t; t.fps = 30;
    for (int i = 0; i < 60; ++i) {
        CaptureFrame f = captureFrom(src, src.sample(clip, std::fmod(float(i) / 30.f, clip.duration)), float(i) / 30.f);
        for (size_t j = 0; j < kCaptureJointCount; ++j) { f.position[j] += float3{g(), g(), g()} * 0.01f; if (i % 17 == int(j % 17)) f.confidence[j] = 0.05f; }
        t.frames.push_back(f);
    }
    cleanTrack(t);
    PoseSolveResult r = solveTrack(t, src.model, src.roles());
    check(r.ok, "noisy end to end solve");
    if (!r.ok) return;
    float worst = 0; double sum = 0; size_t n = 0;
    const auto& b = src.b;
    for (size_t i = 0; i < t.frames.size(); ++i) {
        const auto gw = src.sample(clip, std::fmod(float(i) / 30.f, clip.duration));
        const auto sw = src.world(r.poses[i]);
        for (int j : {b.foot[0], b.foot[1], b.hand[0], b.hand[1]}) {
            const float e = render::length((pos(gw[size_t(j)]) - pos(gw[size_t(b.hips)])) - (pos(sw[size_t(j)]) - pos(sw[size_t(b.hips)])));
            worst = std::max(worst, e); sum += double(e); ++n;
        }
    }
    std::printf("video_mocap_solve: noisy end to end: mean hand/foot error %.4f m, max %.4f m\n", float(sum / double(n)), worst);
    check(sum / double(n) < 0.04, "noisy end to end mean error under 4 cm");
}

static void errors(const Rig& src) {
    CaptureTrack t; t.fps = 30; t.frames.push_back(captureFrom(src, src.sample(src.model.clips[0], 0), 0));
    auto roles = src.roles();
    roles.erase("LeftUpperLeg");
    PoseSolveResult r = solveTrack(t, src.model, roles);
    check(!r.ok && r.error.find("LeftUpperLeg") != std::string::npos, "missing required role reported");
    CaptureTrack img = t; img.space = CaptureSpace::Image;
    check(!solveTrack(img, src.model, src.roles()).ok, "image track rejected");
    auto partial = src.roles(); partial.erase("Neck"); partial.erase("UpperChest");
    PoseSolveResult p = solveTrack(t, src.model, partial);
    check(p.ok && p.missingRoles.size() == 2, "optional roles may be missing");
    // Role suggestion hook is used when no roles are given.
    bool called = false;
    PoseSolveResult h = solveTrack(t, src.model, {}, {}, [&](const render::Model&) { called = true; return src.roles(); });
    check(called && h.ok, "suggestRoles hook");
    PoseSolveSettings inPlace; inPlace.rootMotion = RootMotion::InPlace;
    CaptureTrack moving = t; moving.frames.push_back(t.frames[0]); moving.frames.back().time = 1.f / 30.f;
    for (auto& p2 : moving.frames.back().position) p2 += float3{0.5f, 0, 0.2f};
    PoseSolveResult ip = solveTrack(moving, src.model, src.roles(), inPlace);
    check(ip.ok && std::abs(ip.poses[1][size_t(src.b.hips)].t.x - ip.poses[0][size_t(src.b.hips)].t.x) < 1e-5f, "in-place root motion");
}

int main() {
    Rig src;
    src.model = render::humanoid::makeHumanoid(&src.b);
    const render::AnimClip* walk = nullptr; const render::AnimClip* turn = nullptr;
    for (const auto& c : src.model.clips) { if (c.name == "Walk") walk = &c; if (c.name == "TurnLeft") turn = &c; }
    check(walk && turn, "procedural clips present");
    if (walk) solveBack(src, *walk, "Walk");
    if (turn) solveBack(src, *turn, "TurnLeft");
    if (walk) sparseFormat(src, *walk);
    if (walk) noisyEndToEnd(src, *walk);
    errors(src);
    if (failures) { std::fprintf(stderr, "video_mocap_solve: %d failure(s)\n", failures); return 1; }
    std::printf("video_mocap_solve: OK\n");
    return 0;
}
