// MIMIC (video mocap) stage C3: ground plane, foot contacts, root trajectory of hip-centred tracks and foot locking.
// Ground truth: the procedural humanoid's Walk clip with its root motion accumulated over several cycles.
#include "engine/animation/capture/FootContacts.h"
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
    if (!ok) { std::fprintf(stderr, "video_mocap_feet: FAIL %s\n", what); ++failures; }
}
static float3 pos(const render::mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }

struct Walk {
    render::Model model;
    render::humanoid::HumanoidBones b;
    const render::AnimClip* clip = nullptr;
    float3 cycleShift{};
    Walk() {
        model = render::humanoid::makeHumanoid(&b);
        for (const auto& c : model.clips) if (c.name == "Walk") clip = &c;
        cycleShift = pos(world(clip->duration)[size_t(b.root)]) - pos(world(0)[size_t(b.root)]);
    }
    std::vector<render::mat4> world(float t) const {
        render::Pose p; render::bindPose(model, p); render::sampleClip(*clip, t, p, 1.f);
        std::vector<render::mat4> w; render::worldMatrices(model, p, w); return w;
    }
    // Continuous walk: the clip loops, root motion accumulates.
    CaptureFrame frame(float t) const {
        const float cycles = std::floor(t / clip->duration);
        const auto w = world(t - cycles * clip->duration);
        const float3 shift = cycleShift * cycles;
        CaptureFrame f; f.time = t;
        auto set = [&](J j, float3 p) { f.position[size_t(j)] = p + shift; f.confidence[size_t(j)] = 0.95f; };
        auto R = [&](int n) { return render::rotationOf(w[size_t(n)]); };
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
        }
        set(J::Pelvis, (f.position[size_t(J::LeftHip)] + f.position[size_t(J::RightHip)]) * 0.5f - shift);
        set(J::Neck, (f.position[size_t(J::LeftShoulder)] + f.position[size_t(J::RightShoulder)]) * 0.5f - shift);
        set(J::Head, pos(w[size_t(b.head)]) + R(b.head).rotate({0, 0.1f, 0}));
        return f;
    }
};

static CaptureTrack makeTrack(const Walk& w, float seconds, float noise, uint64_t seed) {
    auto g = [&] { float a = 0; for (int k = 0; k < 4; ++k) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; a += float((seed >> 40) & 0xFFFFFF) / float(0x1000000) - 0.5f; } return a * 1.732f; };
    CaptureTrack t; t.fps = 30;
    for (int i = 0; float(i) / 30.f <= seconds; ++i) {
        CaptureFrame f = w.frame(float(i) / 30.f);
        for (auto& p : f.position) p += float3{g(), g(), g()} * noise;
        t.frames.push_back(f);
    }
    return t;
}

static void transformTrack(CaptureTrack& t, quat q, float3 shift) {
    for (auto& f : t.frames) for (auto& p : f.position) p = q.rotate(p) + shift;
}

static void groundAndLock(const Walk& w) {
    const CaptureTrack truth = makeTrack(w, 3.f, 0.f, 1);
    // Ground truth contacts and slide of the clean clip.
    ContactSettings cs;
    const FootContacts gc = detectContacts(truth, cs);
    const float truthSlide = footSlide(truth, gc);
    int gtSegments = 0;
    for (int s = 0; s < 2; ++s) for (size_t i = 0; i < gc.side(s).size(); ++i) if (gc.side(s)[i] && (i == 0 || !gc.side(s)[i - 1])) ++gtSegments;
    std::printf("video_mocap_feet: clean clip: %d contact segments, slide %.3f m/s\n", gtSegments, truthSlide);
    check(gtSegments >= 5, "clean walk has stance phases on both feet");

    // Tilted, raised camera space + 1 cm noise, cleaned.
    CaptureTrack t = makeTrack(w, 3.f, 0.01f, 7);
    const quat tilt = quat::axisAngle({1, 0, 0.3f}, 0.21f);
    transformTrack(t, tilt, {0.2f, 0.35f, -0.1f});
    cleanTrack(t);
    const GroundPlane g = fitGround(t);
    const float3 up = tilt.rotate({0, 1, 0});
    const float tiltErr = std::acos(std::clamp(render::dot(g.normal, up), -1.f, 1.f)) * 180.f / std::numbers::pi_v<float>;
    check(g.ok && tiltErr < 1.5f, "ground normal follows the tilted camera");

    FootSettings fs;
    const FootReport r = processFeet(t, fs);
    int agree = 0, total = 0;
    for (int s = 0; s < 2; ++s) for (size_t i = 0; i < gc.side(s).size(); ++i) { agree += gc.side(s)[i] == r.contacts.side(s)[i]; ++total; }
    const float agreement = float(agree) / float(total);
    std::printf("video_mocap_feet: tilt %.2f deg, contacts agree %.1f %%, %d segments, slide %.3f -> %.3f m/s, penetration %.4f m\n",
                tiltErr, agreement * 100.f, r.contactSegments, r.slideBefore, r.slideAfter, r.penetrationAfter);
    check(agreement > 0.85f, "contacts agree with the clean clip");
    check(r.slideAfter < 0.02f && r.slideAfter < r.slideBefore * 0.25f, "planted feet do not slide after locking");
    check(r.penetrationAfter < 1e-3f, "no foot below the ground");
    // Bone lengths survive the knee IK.
    float worst = 0;
    const float thigh = render::length(t.frames[0].position[size_t(J::LeftKnee)] - t.frames[0].position[size_t(J::LeftHip)]);
    for (const auto& f : t.frames) worst = std::max(worst, std::abs(render::length(f.position[size_t(J::LeftKnee)] - f.position[size_t(J::LeftHip)]) - thigh));
    check(worst < 1e-3f, "thigh length kept by the foot lock");
}

static void hipCentred(const Walk& w) {
    // MediaPipe-style: every frame relative to the pelvis, camera pitched 10 degrees.
    const CaptureTrack truth = makeTrack(w, 3.f, 0.f, 1);
    CaptureTrack t = makeTrack(w, 3.f, 0.006f, 11);
    for (auto& f : t.frames) { const float3 p = f.position[size_t(J::Pelvis)]; for (auto& q : f.position) q = q - p; }
    transformTrack(t, quat::axisAngle({1, 0, 0}, 0.17f), {});
    cleanTrack(t);
    FootSettings fs; fs.hipCentred = true;
    const FootReport r = processFeet(t, fs);
    float3 got = t.frames.back().position[size_t(J::Pelvis)] - t.frames.front().position[size_t(J::Pelvis)];
    float3 want = truth.frames.back().position[size_t(J::Pelvis)] - truth.frames.front().position[size_t(J::Pelvis)];
    got.y = want.y = 0;
    const float lenErr = std::abs(render::length(got) - render::length(want)) / render::length(want);
    const float dirErr = std::acos(std::clamp(render::dot(render::normalize(got), render::normalize(want)), -1.f, 1.f)) * 180.f / std::numbers::pi_v<float>;
    std::printf("video_mocap_feet: hip-centred root: travelled %.3f m (truth %.3f), direction error %.2f deg, slide %.3f m/s\n",
                render::length(got), render::length(want), dirErr, r.slideAfter);
    check(lenErr < 0.1f, "root distance recovered within 10 %");
    check(dirErr < 5.f, "root direction recovered");
    check(r.slideAfter < 0.02f, "no slide after root reconstruction");
}

static void edgeCases() {
    CaptureTrack empty;
    check(processFeet(empty).contactSegments == 0, "empty track is a no-op");
    CaptureTrack img; img.space = CaptureSpace::Image; img.frames.resize(5);
    check(!processFeet(img).ground.ok, "image track is a no-op");
    // Two-bone IK keeps lengths and reaches reachable targets.
    float3 hip{0, 1, 0}, knee{0, 0.55f, 0.05f}, ankle{0, 0.1f, 0};
    captureTwoBoneIK(hip, knee, ankle, {0.2f, 0.2f, 0.1f});
    check(std::abs(render::length(knee - hip) - std::sqrt(0.45f * 0.45f + 0.05f * 0.05f)) < 1e-4f, "IK keeps thigh");
    check(render::length(ankle - float3{0.2f, 0.2f, 0.1f}) < 1e-4f, "IK reaches target");
}

int main() {
    const Walk w;
    check(w.clip && render::length(w.cycleShift) > 0.5f, "walk clip with root motion");
    if (w.clip) { groundAndLock(w); hipCentred(w); }
    edgeCases();
    if (failures) { std::fprintf(stderr, "video_mocap_feet: %d failure(s)\n", failures); return 1; }
    std::printf("video_mocap_feet: OK\n");
    return 0;
}
