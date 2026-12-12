// MIMIC (video mocap) stage C5 (face): blendshape import, 68-point landmark fallback calibrated on the clip,
// smoothing that keeps blinks, parameter output in the VIVID channel order.
#include "engine/animation/capture/FaceJson.h"
#include <cmath>
#include <cstdio>
#include <numbers>

namespace aiverse::platform { bool readContentFile(const std::string&, std::string&) { return false; } }

using namespace aiverse;
using namespace aiverse::animation::capture;
using render::float3;

static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "video_mocap_face: FAIL %s\n", what); ++failures; }
}
static int ch(const char* n) { return findFaceChannel(n); }

struct Expr { float blinkL = 0, blinkR = 0, jaw = 0, smile = 0, brow = 0; };

// Synthetic 68-point face (iBUG layout) for an expression, moved, scaled and rolled in the image.
static std::vector<float3> face68(const Expr& e, float3 at, float scale, float roll) {
    std::vector<float3> p(68);
    const float pi = std::numbers::pi_v<float>;
    for (int i = 0; i <= 16; ++i) { const float a = pi * (1.1f + 0.8f * float(i) / 16.f); p[size_t(i)] = {std::cos(a), 0.2f + std::sin(a) * 1.1f, 0}; }
    const float browLift = 0.25f * e.brow * 0.25f;   // inner brow 0.25 above the eye corner at rest
    for (int i = 0; i < 5; ++i) {
        const float x = 0.15f + 0.12f * float(i);
        const float lift = i == 0 ? browLift : browLift * (1.f - 0.2f * float(i));
        p[size_t(21 - i)] = {-x, 0.55f + 0.02f * float(i) + lift, 0};   // subject's right brow, 21 inner
        p[size_t(22 + i)] = {x, 0.55f + 0.02f * float(i) + lift, 0};    // left brow, 22 inner
    }
    for (int i = 0; i < 9; ++i) p[size_t(27 + i)] = {i < 4 ? 0.f : -0.12f + 0.06f * float(i - 4), 0.3f - 0.08f * float(std::min(i, 4)), 0};
    auto eye = [&](int base, float cx, float blink, bool right) {
        const float w = 0.25f, h = 0.09f * (1.f - blink);
        (void)right;   // corner order does not change the eye aspect ratio
        p[size_t(base + 0)] = {cx - w / 2, 0.3f, 0};
        p[size_t(base + 1)] = {cx - w / 6, 0.3f + h / 2, 0};
        p[size_t(base + 2)] = {cx + w / 6, 0.3f + h / 2, 0};
        p[size_t(base + 3)] = {cx + w / 2, 0.3f, 0};
        p[size_t(base + 4)] = {cx + w / 6, 0.3f - h / 2, 0};
        p[size_t(base + 5)] = {cx - w / 6, 0.3f - h / 2, 0};
    };
    eye(36, -0.35f, e.blinkR, true);
    eye(42, 0.35f, e.blinkL, false);
    // iod = 0.7. Inner lip gap / iod = 0.02 + 0.5 * jaw; width / iod = (0.5 / 0.7) * (1 + 0.25 * smile).
    const float gap = 0.7f * (0.02f + 0.5f * e.jaw), w = 0.5f * (1.f + 0.25f * e.smile);
    const float my = -0.45f;
    for (int i = 0; i < 12; ++i) { const float a = pi + 2 * pi * float(i) / 12.f; p[size_t(48 + i)] = {std::cos(a) * w / 2, my + std::sin(-a) * (0.08f + gap / 2), 0}; }
    p[60] = {-w * 0.42f, my, 0}; p[64] = {w * 0.42f, my, 0};
    for (int i = 0; i < 3; ++i) {
        const float x = -w * 0.2f + w * 0.2f * float(i);
        p[size_t(61 + i)] = {x, my + gap / 2, 0};
        p[size_t(67 - i)] = {x, my - gap / 2, 0};
    }
    const float c = std::cos(roll), s = std::sin(roll);
    for (auto& q : p) q = float3{(q.x * c - q.y * s) * scale, (q.x * s + q.y * c) * scale, 0} + at;
    return p;
}

static Expr truthAt(float t) {
    Expr e;
    const float pi = std::numbers::pi_v<float>;
    auto pulse = [&](float period, float phase, float len) { const float u = std::fmod(t + phase, period); return u < len ? std::sin(pi * u / len) : 0.f; };
    e.blinkL = e.blinkR = pulse(1.3f, 0.f, 0.2f);
    e.blinkR = std::max(e.blinkR, pulse(2.9f, 1.f, 0.2f));   // a wink of the right eye
    e.jaw = std::max(0.f, std::sin(2 * pi * 1.7f * t)) * (t > 2.f && t < 5.f ? 0.8f : 0.f);
    e.smile = std::clamp((t - 5.f) * 0.8f, 0.f, 1.f) * (t < 7.f ? 1.f : 0.f);
    e.brow = pulse(4.f, 0.5f, 0.8f) * 0.9f;
    return e;
}

static void landmarks() {
    std::vector<std::vector<float3>> frames;
    std::vector<float> times;
    std::vector<Expr> truth;
    for (int i = 0; i < 270; ++i) {
        const float t = float(i) / 30.f;
        const Expr e = truthAt(t);
        truth.push_back(e);
        times.push_back(t);
        frames.push_back(face68(e, {640.f + 40.f * std::sin(t), 360.f + 10.f * t, 0}, 120.f + 20.f * std::sin(0.5f * t), 0.2f * std::sin(0.7f * t)));
    }
    frames[100].clear();   // a frame without a face
    FaceTrack ft = faceFromLandmarks68(frames, times);
    check(ft.frames.size() == 270 && ft.frames[100].confidence == 0.f, "face track with a missing frame");
    smoothFace(ft);
    check(ft.frames[100].confidence > 0, "missing frame filled by smoothing");
    double e[5] = {}; int n = 0;
    float peakBlink = 0;
    for (size_t i = 0; i < ft.frames.size(); ++i) {
        if (i == 100) continue;
        const auto& v = ft.frames[i].value;
        const Expr& x = truth[i];
        e[0] += std::abs(v[size_t(ch("eyeBlinkLeft"))] - x.blinkL);
        e[1] += std::abs(v[size_t(ch("eyeBlinkRight"))] - x.blinkR);
        e[2] += std::abs(v[size_t(ch("jawOpen"))] - x.jaw);
        e[3] += std::abs(v[size_t(ch("mouthSmileLeft"))] - x.smile);
        e[4] += std::abs(v[size_t(ch("browInnerUp"))] - x.brow);
        ++n;
        if (std::abs(ft.frames[i].time - 1.3f - 0.1f) < 0.02f) peakBlink = v[size_t(ch("eyeBlinkLeft"))];
    }
    for (double& x : e) x /= n;
    std::printf("video_mocap_face: landmarks68 mean abs error blinkL %.3f blinkR %.3f jaw %.3f smile %.3f brow %.3f, blink peak %.2f\n",
                e[0], e[1], e[2], e[3], e[4], peakBlink);
    check(e[0] < 0.06 && e[1] < 0.06, "blinks recovered");
    check(e[2] < 0.06, "jaw recovered");
    check(e[3] < 0.08, "smile recovered");
    check(e[4] < 0.08, "brow recovered");
    check(peakBlink > 0.75f, "smoothing keeps the blink peak");
    // the wink is on the right eye only
    const auto& wink = ft.frames[size_t((1.9f + 0.1f) * 30.f)].value;
    check(wink[size_t(ch("eyeBlinkRight"))] > 0.6f && wink[size_t(ch("eyeBlinkLeft"))] < 0.2f, "wink stays on one eye");
    // in-plane roll, scale and translation do not create expressions
    check(measureFace68(face68({}, {0, 0, 0}, 50.f, 0.f)).earLeft > 0 &&
          std::abs(measureFace68(face68({}, {0, 0, 0}, 50.f, 0.f)).mouthWidth - measureFace68(face68({}, {300, 20, 0}, 200.f, 0.9f)).mouthWidth) < 1e-4f,
          "measures do not depend on face size, position or roll");
}

static void blendshapeJson() {
    const std::string mp = R"([{"timestamp_ms":0,"faceBlendshapes":[[{"categoryName":"_neutral","score":0.9},{"categoryName":"jawOpen","score":0.4},{"categoryName":"eyeBlinkLeft","score":0.95}]]},
                             {"timestamp_ms":33,"faceBlendshapes":[]},
                             {"timestamp_ms":66,"blendshapes":{"jawOpen":0.6,"mouthSmileRight":1.4}}])";
    const FaceImportResult r = parseFaceJson(mp);
    check(r.ok && r.detected == "blendshapes" && r.track.frames.size() == 3, "MediaPipe blendshapes parse");
    if (r.ok) {
        check(std::abs(r.track.frames[0].value[size_t(ch("jawOpen"))] - 0.4f) < 1e-5f && std::abs(r.track.frames[0].value[size_t(ch("eyeBlinkLeft"))] - 0.95f) < 1e-5f, "scores read");
        check(r.track.frames[1].confidence == 0.f, "frame without a face");
        check(std::abs(r.track.frames[2].time - 0.066f) < 1e-5f && r.track.frames[2].value[size_t(ch("mouthSmileRight"))] == 1.f, "map form, clamped");
        const auto mid = sampleFace(r.track, 0.0495f);
        check(std::abs(mid[size_t(ch("jawOpen"))] - 0.3f) < 0.02f, "sampling between frames");
        const FaceImportResult back = parseFaceJson(toJson(r.track).dump(-1));
        check(back.ok && back.detected == "aiverse" && std::abs(back.track.frames[2].value[size_t(ch("jawOpen"))] - 0.6f) < 1e-4f, "native round trip");
        const auto params = faceParameters(r.track.frames[0]);
        check(params.size() == kFaceChannelCount && std::abs(params.at("jawOpen") - 0.4f) < 1e-5f, "FacialControlRig parameters");
    }
    check(!parseFaceJson("{\"x\":1}").ok && !parseFaceJson("nope").ok, "bad files rejected");
    // Channel order is the VIVID / ARKit order (spot checks against engine/character/vivid/Face.h).
    check(ch("browDownLeft") == 0 && ch("eyeBlinkLeft") == 8 && ch("jawOpen") == 24 && ch("tongueOut") == 51, "VIVID channel order");
}

int main() {
    landmarks();
    blendshapeJson();
    if (failures) { std::fprintf(stderr, "video_mocap_face: %d failure(s)\n", failures); return 1; }
    std::printf("video_mocap_face: OK\n");
    return 0;
}
