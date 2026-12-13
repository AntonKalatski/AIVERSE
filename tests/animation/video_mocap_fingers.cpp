// MIMIC (video mocap) stage C5 (fingers): 21-point hands solved onto rig finger chains after the body.
// Ground truth: the procedural humanoid with curled fingers and a rotated hand; landmarks from its joints.
#include "engine/animation/capture/FingerSolver.h"
#include "engine/render/ProceduralHumanoid.h"
#include <cmath>
#include <cstdio>
#include <numbers>

namespace aiverse::platform { bool readContentFile(const std::string&, std::string&) { return false; } }

using namespace aiverse;
using namespace aiverse::animation::capture;
using render::float3;
using render::quat;

static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "video_mocap_fingers: FAIL %s\n", what); ++failures; }
}
static float3 pos(const render::mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }
static float angleDeg(float3 a, float3 b) {
    return std::acos(std::clamp(render::dot(render::normalize(a), render::normalize(b)), -1.f, 1.f)) * 180.f / std::numbers::pi_v<float>;
}

int main() {
    render::humanoid::HumanoidBones b;
    const render::Model m = render::humanoid::makeHumanoidSkeleton(&b);
    const FingerChains chains = suggestFingerChains(m, b.hand[0], b.hand[1]);
    check(chains.node[0][0][0] == b.fingers[0] && chains.node[1][4][2] == b.fingers[29], "finger chains suggested in node order");

    float worst = 0;
    for (int trial = 0; trial < 6; ++trial) {
        // Ground truth: hand rotated, each finger curled differently, thumb abducted.
        render::Pose gt; render::bindPose(m, gt);
        for (int s = 0; s < 2; ++s) {
            gt[size_t(b.hand[s])].r = quat::axisAngle({0.3f, 1, 0.2f * float(trial)}, 0.4f * float(trial) - 0.8f) * gt[size_t(b.hand[s])].r;
            for (int f = 0; f < 5; ++f)
                for (int j = 0; j < 3; ++j) {
                    const int n = b.fingers[size_t(s * 15 + f * 3 + j)];
                    const float curl = 0.25f * float((trial + f + j) % 5);
                    gt[size_t(n)].r = quat::axisAngle(f == 0 ? float3{0, 0, 1} : float3{1, 0, 0}, curl) * gt[size_t(n)].r;
                }
        }
        std::vector<render::mat4> w; render::worldMatrices(m, gt, w);
        std::array<HandPose, 2> hands{};
        for (int s = 0; s < 2; ++s) {
            HandPose& h = hands[size_t(s)];
            h.point[0] = pos(w[size_t(b.hand[s])]);
            for (int f = 0; f < 5; ++f) {
                const int base = 1 + 4 * f;
                for (int j = 0; j < 3; ++j) h.point[size_t(base + j)] = pos(w[size_t(b.fingers[size_t(s * 15 + f * 3 + j)])]);
                const int last = b.fingers[size_t(s * 15 + f * 3 + 2)];
                h.point[size_t(base + 3)] = pos(w[size_t(last)]) + render::rotationOf(w[size_t(last)]).rotate({0, -0.025f, 0});
            }
            h.confidence.fill(0.9f);
        }
        // Body solved (hand rotation known), fingers at bind; solve the fingers.
        render::Pose pose; render::bindPose(m, pose);
        for (int s = 0; s < 2; ++s) pose[size_t(b.hand[s])].r = gt[size_t(b.hand[s])].r;
        solveFingers(m, pose, chains, b.hand[0], b.hand[1], {&hands[0], &hands[1]});
        std::vector<render::mat4> sw; render::worldMatrices(m, pose, sw);
        for (int s = 0; s < 2; ++s)
            for (int f = 0; f < 5; ++f)
                for (int j = 0; j < 3; ++j) {
                    const int n = b.fingers[size_t(s * 15 + f * 3 + j)];
                    const float3 tipGt = j < 2 ? pos(w[size_t(n + 1)]) : pos(w[size_t(n)]) + render::rotationOf(w[size_t(n)]).rotate({0, -0.025f, 0});
                    const float3 tipS = j < 2 ? pos(sw[size_t(n + 1)]) : pos(sw[size_t(n)]) + render::rotationOf(sw[size_t(n)]).rotate({0, -0.025f, 0});
                    worst = std::max(worst, angleDeg(tipGt - pos(w[size_t(n)]), tipS - pos(sw[size_t(n)])));
                }
    }
    std::printf("video_mocap_fingers: max finger bone direction error %.3f deg\n", worst);
    check(worst < 1.f, "finger directions within 1 degree");

    // A hand that is not fully visible leaves the fingers alone.
    {
        render::Pose pose; render::bindPose(m, pose);
        HandPose h{}; h.confidence.fill(0.9f); h.confidence[8] = 0.1f;
        for (size_t k = 0; k < kHandPoints; ++k) h.point[k] = {float(k) * 0.01f, 0, 0};
        const render::Pose before = pose;
        solveFingers(m, pose, chains, b.hand[0], b.hand[1], {&h, nullptr});
        bool same = true;
        for (size_t i = 0; i < pose.size(); ++i) same &= std::abs(render::dot(pose[i].r, before[i].r)) > 0.99999f;
        check(same, "partial hand skipped");
    }
    // Named chains win over node order.
    {
        render::Model named = m;
        named.nodes[size_t(b.fingers[0])].name = "pinky_01";
        named.nodes[size_t(b.fingers[12])].name = "thumb_01";
        const FingerChains c = suggestFingerChains(named, b.hand[0], b.hand[1]);
        check(c.node[0][4][0] == b.fingers[0] && c.node[0][0][0] == b.fingers[12], "finger names recognised");
    }
    // Whole-body hands: points 91-111 left, 112-132 right.
    {
        std::vector<float3> pts(133); std::vector<float> conf(133, 0.8f);
        for (size_t i = 0; i < 133; ++i) pts[i] = {float(i), 10.f, 1.f};
        const auto hb = handsFromWholeBody(pts, conf, CaptureSpace::World);
        check(hb[0].point[0].x == 91.f && hb[1].point[20].x == 132.f && hb[0].point[0].y == -10.f && hb[0].point[0].z == -1.f, "whole-body hand points and basis");
    }
    if (failures) { std::fprintf(stderr, "video_mocap_fingers: %d failure(s)\n", failures); return 1; }
    std::printf("video_mocap_fingers: OK\n");
    return 0;
}
