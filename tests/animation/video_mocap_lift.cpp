// MIMIC (video mocap) stage C4: lifting a 2D image track to 3D camera space. Ground truth: the procedural walk
// seen by a pinhole camera from the side and at an angle; the image track is lifted back and compared.
#include "engine/animation/capture/Lifting.h"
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
    if (!ok) { std::fprintf(stderr, "video_mocap_lift: FAIL %s\n", what); ++failures; }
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


struct Camera {
    float3 eye; quat rot;            // camera to world
    float focal = 0, w = 1280, h = 720;
    float3 toCam(float3 p) const { const quat c{-rot.x, -rot.y, -rot.z, rot.w}; return c.rotate(p - eye); }
};

static void run(const Walk& walk, const Camera& cam, bool exactLengths, float noisePx, const char* label,
                float maxMpjpe, float maxRootErr) {
    // Ground truth in camera space and its projection (rows downward, as estimators report).
    std::vector<CaptureFrame> truth;
    CaptureTrack img; img.space = CaptureSpace::Image; img.fps = 30; img.imageWidth = int(cam.w); img.imageHeight = int(cam.h);
    uint64_t seed = 5;
    auto g = [&] { float a = 0; for (int k = 0; k < 4; ++k) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; a += float((seed >> 40) & 0xFFFFFF) / float(0x1000000) - 0.5f; } return a * 1.732f; };
    for (int i = 0; i <= 75; ++i) {
        CaptureFrame f = walk.frame(float(i) / 30.f);
        // ears / nose for the head group
        f.position[size_t(J::LeftEar)] = f.position[size_t(J::Head)] + float3{0.075f, 0, 0};
        f.position[size_t(J::RightEar)] = f.position[size_t(J::Head)] + float3{-0.075f, 0, 0};
        f.position[size_t(J::Nose)] = f.position[size_t(J::Head)] + float3{0, -0.02f, 0.1f};
        for (J j : {J::LeftEar, J::RightEar, J::Nose}) f.confidence[size_t(j)] = 0.95f;
        CaptureFrame c = f, im = f;
        for (size_t j = 0; j < kCaptureJointCount; ++j) {
            c.position[j] = cam.toCam(f.position[j]);
            const float d = -c.position[j].z;
            im.position[j] = {cam.w * 0.5f + cam.focal * c.position[j].x / d + g() * noisePx,
                              cam.h - (cam.h * 0.5f + cam.focal * c.position[j].y / d) + g() * noisePx, 0};
        }
        truth.push_back(c);
        img.frames.push_back(im);
    }
    // Image rows down -> Y up, as LandmarkSets does on import.
    for (auto& f : img.frames) for (auto& p : f.position) p.y = cam.h - p.y;
    LiftSettings ls; ls.focalPixels = cam.focal;
    if (exactLengths) {
        for (size_t j = 0; j < kCaptureJointCount; ++j) {
            const int p = captureJointParent(j);
            if (p >= 0) ls.boneLength[j] = render::length(truth[0].position[j] - truth[0].position[size_t(p)]);
        }
    }
    CaptureTrack t = img;
    if (noisePx > 0) cleanTrack(t);   // the pipeline cleans the image track before lifting
    const LiftReport r = liftTrack(t, ls);
    check(r.ok && t.space == CaptureSpace::World, "lift succeeds");
    if (!r.ok) return;
    double sum = 0; size_t n = 0; float rootErr = 0;
    for (size_t i = 0; i < t.frames.size(); ++i) {
        const auto &a = t.frames[i], &b = truth[i];
        for (size_t j = 0; j < kCaptureJointCount; ++j) {
            if (a.confidence[j] < 0.3f || b.confidence[j] < 0.3f) continue;
            const float3 ea = a.position[j] - a.position[size_t(J::Pelvis)], eb = b.position[j] - b.position[size_t(J::Pelvis)];
            sum += double(render::length(ea - eb)); ++n;
        }
        rootErr = std::max(rootErr, render::length(a.position[size_t(J::Pelvis)] - b.position[size_t(J::Pelvis)]) / -b.position[size_t(J::Pelvis)].z);
    }
    const float mpjpe = float(sum / double(std::max<size_t>(n, 1)));
    std::printf("video_mocap_lift: %s: MPJPE %.4f m, root error %.1f %% of distance, depth %.2f m, mirror %d\n",
                label, mpjpe, rootErr * 100.f, r.meanDepth, r.yawMirrored);
    check(mpjpe < maxMpjpe, "pelvis-relative joint error");
    check(rootErr < maxRootErr, "root position from scale");
    // The lifted track feeds the foot stage: feet stay planted.
    const FootReport fr = processFeet(t);
    check(fr.ground.ok && fr.contactSegments >= 3 && fr.slideAfter < 0.05f, "lifted track gives foot contacts");
}

int main() {
    const Walk walk;
    check(walk.clip != nullptr, "walk clip");
    if (!walk.clip) return 1;
    Camera side;   // walking across the view
    side.eye = {6.f, 1.1f, 1.2f}; side.rot = quat::axisAngle({0, 1, 0}, 1.5708f); side.focal = 0.5f * 720.f / std::tan(0.5f * 55.f * 3.14159265f / 180.f);
    Camera angled; // walking toward the camera at about 40 degrees
    angled.eye = {4.f, 1.3f, 6.f}; angled.rot = quat::axisAngle({0, 1, 0}, 0.675f) * quat::axisAngle({1, 0, 0}, -0.06f); angled.focal = side.focal;
    run(walk, side, true, 0.f, "side, exact lengths", 0.03f, 0.05f);
    // Angled view: the spine and some limbs lie almost across the rays, so their near/far depth choice is a near tie
    // of the priors (monocular ambiguity, a few cm of lean). Rounding decides some of those ties: 3.6 cm with plain
    // float, 4.9 cm with FMA contraction (gcc arm64). Animation is float presentation data (tolerance twins, no
    // bit-exact contract), so the bound carries that spread instead of pinning one compiler's rounding.
    run(walk, angled, true, 0.f, "angled, exact lengths", 0.06f, 0.05f);
    run(walk, angled, false, 1.5f, "angled, template lengths, 1.5 px noise", 0.13f, 0.15f);
    run(walk, angled, false, 0.f, "angled, template lengths", 0.10f, 0.12f);
    CaptureTrack world; world.space = CaptureSpace::World; world.frames.resize(2);
    check(!liftTrack(world).ok, "world track rejected");
    CaptureTrack noSize; noSize.space = CaptureSpace::Image; noSize.frames.resize(2);
    check(!liftTrack(noSize).ok, "image size required");
    if (failures) { std::fprintf(stderr, "video_mocap_lift: %d failure(s)\n", failures); return 1; }
    std::printf("video_mocap_lift: OK\n");
    return 0;
}
