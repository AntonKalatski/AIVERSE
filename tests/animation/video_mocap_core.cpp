// MIMIC (video mocap) stage C1: landmark sets → canonical joints, JSON import (native, raw sets, MediaPipe,
// OpenPose), cleanup (outliers, gaps, LOESS / One Euro smoothing, bone lengths) on a synthetic walk with known ground truth.
#include "engine/animation/capture/LandmarkJson.h"
#include "engine/animation/capture/TrackCleanup.h"
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <numbers>

namespace aiverse::platform { bool readContentFile(const std::string&, std::string&) { return false; } }

using namespace aiverse;
using namespace aiverse::animation::capture;
using render::float3;
using render::quat;
using J = CaptureJoint;

static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "video_mocap_core: FAIL %s\n", what); ++failures; }
}

// Deterministic noise (LCG + Box-Muller), so the test is stable on every machine.
struct Rng {
    uint64_t s = 0x9E3779B97F4A7C15ull;
    float uni() { s = s * 6364136223846793005ull + 1442695040888963407ull; return float((s >> 40) & 0xFFFFFF) / float(0x1000000); }
    float gauss() { const float u = std::max(uni(), 1e-7f), v = uni(); return std::sqrt(-2.f * std::log(u)) * std::cos(2.f * std::numbers::pi_v<float> * v); }
};

// Synthetic walk: canonical joints by forward kinematics, facing +Z (toward the camera), walking along +X.
static CaptureFrame groundTruth(float t) {
    const float w = 2.f * std::numbers::pi_v<float> * 0.9f;   // stride frequency
    CaptureFrame f;
    f.time = t;
    auto& P = f.position;
    const float3 pelvis{1.1f * t, 0.95f + 0.02f * std::cos(2 * w * t), 0};
    const quat yaw = quat::axisAngle({0, 1, 0}, 0.15f * std::sin(w * t));
    auto at = [&](J j, float3 p) { P[size_t(j)] = p; f.confidence[size_t(j)] = 0.95f; };
    at(J::Pelvis, pelvis);
    at(J::Neck, pelvis + yaw.rotate({0, 0.52f, 0.02f}));
    at(J::Head, P[size_t(J::Neck)] + float3{0, 0.17f, 0.02f});
    at(J::Nose, P[size_t(J::Head)] + float3{0, -0.02f, 0.10f});
    at(J::LeftEye, P[size_t(J::Head)] + float3{0.035f, 0.02f, 0.08f});
    at(J::RightEye, P[size_t(J::Head)] + float3{-0.035f, 0.02f, 0.08f});
    at(J::LeftEar, P[size_t(J::Head)] + float3{0.075f, 0, 0});
    at(J::RightEar, P[size_t(J::Head)] + float3{-0.075f, 0, 0});
    for (int side = 0; side < 2; ++side) {
        const float sx = side == 0 ? 1.f : -1.f;            // subject's left is +X when facing +Z
        const float ph = side == 0 ? 0.f : std::numbers::pi_v<float>;
        const float hipFlex = 0.45f * std::sin(w * t + ph);
        const float knee = 0.6f * std::max(0.f, std::sin(w * t + ph + 1.2f));
        const quat qh = yaw * quat::axisAngle({1, 0, 0}, -hipFlex);
        const quat qk = qh * quat::axisAngle({1, 0, 0}, knee);
        const float3 hip = pelvis + yaw.rotate({0.1f * sx, 0, 0});
        const float3 kneeP = hip + qh.rotate({0, -0.43f, 0});
        const float3 ankle = kneeP + qk.rotate({0, -0.42f, 0});
        at(side == 0 ? J::LeftHip : J::RightHip, hip);
        at(side == 0 ? J::LeftKnee : J::RightKnee, kneeP);
        at(side == 0 ? J::LeftAnkle : J::RightAnkle, ankle);
        at(side == 0 ? J::LeftHeel : J::RightHeel, ankle + qk.rotate({0, -0.05f, -0.05f}));
        at(side == 0 ? J::LeftToe : J::RightToe, ankle + qk.rotate({0, -0.07f, 0.15f}));
        const float arm = -0.4f * std::sin(w * t + ph);
        const quat qs = yaw * quat::axisAngle({1, 0, 0}, -arm);
        const quat qe = qs * quat::axisAngle({1, 0, 0}, -0.3f);
        const float3 sh = P[size_t(J::Neck)] + yaw.rotate({0.18f * sx, 0, 0});
        const float3 el = sh + qs.rotate({0, -0.29f, 0});
        const float3 wr = el + qe.rotate({0, -0.26f, 0});
        at(side == 0 ? J::LeftShoulder : J::RightShoulder, sh);
        at(side == 0 ? J::LeftElbow : J::RightElbow, el);
        at(side == 0 ? J::LeftWrist : J::RightWrist, wr);
        at(side == 0 ? J::LeftHand : J::RightHand, wr + qe.rotate({0, -0.08f, 0}));
    }
    // The canonical skeleton defines neck/pelvis/head as midpoints; keep the ground truth consistent with that.
    P[size_t(J::Pelvis)] = (P[size_t(J::LeftHip)] + P[size_t(J::RightHip)]) * 0.5f;
    P[size_t(J::Neck)] = (P[size_t(J::LeftShoulder)] + P[size_t(J::RightShoulder)]) * 0.5f;
    P[size_t(J::Head)] = (P[size_t(J::LeftEar)] + P[size_t(J::RightEar)]) * 0.5f;
    return f;
}

// BlazePose 33 world landmarks in MediaPipe convention (Y down, Z away from the camera) from canonical joints.
static LandmarkFrame toBlazePose(const CaptureFrame& g) {
    auto mp = [&](J j) { const float3 p = g.position[size_t(j)]; return float3{p.x, -p.y, -p.z}; };
    static const J src[33] = {J::Nose, J::LeftEye, J::LeftEye, J::LeftEye, J::RightEye, J::RightEye, J::RightEye,
        J::LeftEar, J::RightEar, J::Nose, J::Nose, J::LeftShoulder, J::RightShoulder, J::LeftElbow, J::RightElbow,
        J::LeftWrist, J::RightWrist, J::LeftHand, J::RightHand, J::LeftHand, J::RightHand, J::LeftHand, J::RightHand,
        J::LeftHip, J::RightHip, J::LeftKnee, J::RightKnee, J::LeftAnkle, J::RightAnkle, J::LeftHeel, J::RightHeel,
        J::LeftToe, J::RightToe};
    LandmarkFrame f;
    f.time = g.time;
    for (J j : src) { f.points.push_back(mp(j)); f.confidence.push_back(0.95f); }
    return f;
}

static float rmsError(const CaptureTrack& t, const std::vector<CaptureFrame>& gt, float minConf = 0.3f) {
    double s = 0; size_t n = 0;
    for (size_t i = 0; i < t.frames.size(); ++i)
        for (size_t j = 0; j < kCaptureJointCount; ++j) {
            if (t.frames[i].confidence[j] < minConf) continue;
            const float3 d = t.frames[i].position[j] - gt[i].position[j];
            s += render::dot(d, d); ++n;
        }
    return n ? float(std::sqrt(s / double(n))) : 1e9f;
}

static void mappingExact(const std::vector<CaptureFrame>& gt) {
    const LandmarkSet set = blazePose33();
    float maxErr = 0;
    for (const auto& g : gt) {
        const CaptureFrame f = toCaptureFrame(set, toBlazePose(g), CaptureSpace::World);
        for (size_t j = 0; j < kCaptureJointCount; ++j) {
            check(f.confidence[j] > 0.9f, "blazepose maps every canonical joint");
            maxErr = std::max(maxErr, render::length(f.position[j] - g.position[j]));
        }
    }
    check(maxErr < 1e-5f, "blazepose world mapping reproduces ground truth");
    for (const auto& s : landmarkSets())
        for (const auto& m : s.map)
            for (uint8_t k = 0; k < m.count; ++k) check(size_t(m.index[k]) < s.pointCount, "landmark index in range");
    check(coco17().map[size_t(J::LeftHeel)].count == 0, "coco17 has no heel");
    check(findLandmarkSet("wholebody133") && findLandmarkSet("body25"), "sets registered");
    for (size_t j = 0; j < kCaptureJointCount; ++j) check(captureJointParent(j) < int(j), "parents precede children");
}

static void cleanupRecovers(const std::vector<CaptureFrame>& gt) {
    Rng rng;
    CaptureTrack t;
    t.fps = 30; t.source = "blazepose33";
    const LandmarkSet set = blazePose33();
    for (const auto& g : gt) {
        LandmarkFrame raw = toBlazePose(g);
        for (auto& p : raw.points) p += float3{rng.gauss(), rng.gauss(), rng.gauss()} * 0.012f;
        t.frames.push_back(toCaptureFrame(set, raw, CaptureSpace::World));
    }
    // Dropouts: random 4 %, one 8-frame occlusion of the left wrist, a 40-frame loss of the right ankle, spikes.
    for (auto& f : t.frames) for (size_t j = 0; j < kCaptureJointCount; ++j) if (rng.uni() < 0.04f) f.confidence[j] = 0.1f;
    for (size_t i = 40; i < 48; ++i) t.frames[i].confidence[size_t(J::LeftWrist)] = 0;
    for (size_t i = 100; i < 140; ++i) t.frames[i].confidence[size_t(J::RightAnkle)] = 0;
    const size_t spikes[] = {20, 77, 150, 201};
    for (size_t i : spikes) t.frames[i].position[size_t(J::LeftKnee)] += float3{0.35f, -0.2f, 0.3f};

    CaptureTrack noisy = t;
    const float before = rmsError(noisy, gt);
    const CleanupReport rep = cleanTrack(t);
    const float after = rmsError(t, gt);
    std::printf("video_mocap_core: rms %.4f -> %.4f m, jitter %.4f -> %.4f, rejected %d filled %d missing %d\n",
                before, after, rep.jitterBefore, rep.jitterAfter, rep.rejected, rep.filled, rep.missing);
    check(after < before * 0.6f, "cleanup reduces position error");
    check(after < 0.02f, "cleaned error under 2 cm");
    check(rep.jitterAfter < rep.jitterBefore * 0.25f, "cleanup removes jitter");
    check(rep.rejected >= 4, "spikes rejected");
    for (size_t i : spikes) check((t.frames[i].flags[size_t(J::LeftKnee)] & CaptureRejected) && (t.frames[i].flags[size_t(J::LeftKnee)] & CaptureFilled), "spike replaced by fill");
    for (size_t i = 40; i < 48; ++i) check(t.frames[i].confidence[size_t(J::LeftWrist)] >= 0.3f, "short occlusion filled");
    check(t.frames[120].confidence[size_t(J::RightAnkle)] < 0.3f, "long loss stays missing");
    check(rep.missing >= 40 - 2 * 12, "missing counted");
    // Bone lengths: thigh 0.43, shin 0.42, upper arm 0.29, forearm 0.26.
    const auto& L = rep.boneLength;
    check(std::abs(L[size_t(J::LeftKnee)] - 0.43f) < 0.01f && std::abs(L[size_t(J::RightKnee)] - 0.43f) < 0.01f, "thigh length");
    check(std::abs(L[size_t(J::LeftAnkle)] - 0.42f) < 0.01f, "shin length");
    check(std::abs(L[size_t(J::LeftElbow)] - 0.29f) < 0.01f && std::abs(L[size_t(J::LeftWrist)] - 0.26f) < 0.01f, "arm lengths");
    // After normalisation every present frame has exactly the median lengths.
    float worst = 0;
    for (const auto& f : t.frames) {
        if (f.confidence[size_t(J::LeftKnee)] < 0.3f || f.confidence[size_t(J::LeftHip)] < 0.3f) continue;
        worst = std::max(worst, std::abs(render::length(f.position[size_t(J::LeftKnee)] - f.position[size_t(J::LeftHip)]) - L[size_t(J::LeftKnee)]));
    }
    check(worst < 1e-4f, "bone lengths normalised");

    // Live (causal) settings still smooth, with lag bounded.
    CaptureTrack live = noisy;
    CleanupSettings ls; ls.causal = true;
    const CleanupReport lr = cleanTrack(live, ls);
    check(lr.jitterAfter < lr.jitterBefore * 0.5f && rmsError(live, gt) < 0.035f, "causal One Euro smooths with bounded lag");
}

static void jsonFormats(const std::vector<CaptureFrame>& gt) {
    // Native round trip.
    CaptureTrack t; t.fps = 30; t.source = "blazepose33";
    for (size_t i = 0; i < 10; ++i) t.frames.push_back(gt[i]);
    const std::string text = toJson(t).dump(-1);
    const LandmarkImportResult back = parseLandmarkJson(text);
    check(back.ok && back.detected == "aiverse" && back.track.frames.size() == 10, "native parse");
    float err = 0;
    for (size_t i = 0; back.ok && i < 10; ++i)
        for (size_t j = 0; j < kCaptureJointCount; ++j)
            err = std::max(err, render::length(back.track.frames[i].position[j] - gt[i].position[j]));
    check(err < 2e-5f, "native round trip");

    // MediaPipe world dump (array of frames with worldLandmarks).
    std::string mp = "[";
    for (size_t i = 0; i < 3; ++i) {
        const LandmarkFrame raw = toBlazePose(gt[i]);
        mp += (i ? "," : "") + std::string("{\"timestamp_ms\":") + std::to_string(int(gt[i].time * 1000)) + ",\"worldLandmarks\":[";
        for (size_t k = 0; k < raw.points.size(); ++k) {
            char buf[160];
            std::snprintf(buf, sizeof buf, "%s{\"x\":%.6f,\"y\":%.6f,\"z\":%.6f,\"visibility\":0.9}", k ? "," : "", raw.points[k].x, raw.points[k].y, raw.points[k].z);
            mp += buf;
        }
        mp += "]}";
    }
    mp += "]";
    const LandmarkImportResult m = parseLandmarkJson(mp);
    check(m.ok && m.detected == "mediapipe" && m.track.space == CaptureSpace::World && m.track.frames.size() == 3, "mediapipe parse");
    if (m.ok) check(render::length(m.track.frames[2].position[size_t(J::LeftKnee)] - gt[2].position[size_t(J::LeftKnee)]) < 1e-5f, "mediapipe basis");

    // OpenPose BODY_25 (image space, rows downward, first person).
    const std::string op = R"([{"people":[{"pose_keypoints_2d":[)"
        "100,50,0.9, 100,80,0.9, 80,80,0.9, 75,110,0.9, 72,140,0.9, 120,80,0.9, 125,110,0.9, 128,140,0.9,"
        "100,150,0.9, 90,150,0.9, 90,200,0.9, 90,250,0.9, 110,150,0.9, 110,200,0.9, 110,250,0.9,"
        "95,45,0.9, 105,45,0.9, 92,48,0.9, 108,48,0.9, 115,262,0.9, 118,260,0.9, 108,255,0.9, 85,262,0.9, 82,260,0.9, 92,255,0.9"
        "]}]}]";
    LandmarkImportOptions oo; oo.imageWidth = 200; oo.imageHeight = 300;
    const LandmarkImportResult o = parseLandmarkJson(op, oo);
    check(o.ok && o.detected == "openpose" && o.track.space == CaptureSpace::Image, "openpose parse");
    if (o.ok) {
        const auto& f = o.track.frames[0];
        check(std::abs(f.position[size_t(J::Pelvis)].y - 150.f) < 1e-4f && std::abs(f.position[size_t(J::Neck)].y - 220.f) < 1e-4f, "openpose flips rows to Y up");
        check(std::abs(f.position[size_t(J::LeftToe)].x - 116.5f) < 1e-4f, "openpose toe average");
    }

    // Raw set file in millimetres.
    const std::string raw = R"({"format":"landmarks","set":"coco17","space":"world","unit":"mm","fps":25,"frames":[{"points":[)"
        "[0,1700,0,1],[30,1720,-80,1],[-30,1720,-80,1],[70,1700,0,1],[-70,1700,0,1],[180,1450,0,1],[-180,1450,0,1],"
        "[200,1160,0,1],[-200,1160,0,1],[210,900,0,1],[-210,900,0,1],[100,950,0,1],[-100,950,0,1],[100,520,0,1],[-100,520,0,1],[100,100,0,1],[-100,100,0,1]"
        "]}]}";
    const LandmarkImportResult c = parseLandmarkJson(raw);
    check(c.ok && c.detected == "landmarks" && std::abs(c.track.fps - 25.f) < 1e-6f, "raw set parse");
    if (c.ok) {
        const auto& f = c.track.frames[0];
        check(std::abs(f.position[size_t(J::Pelvis)].y + 0.95f) < 1e-5f, "raw set mm scale and Y flip");
        check(f.confidence[size_t(J::LeftHeel)] == 0.f, "absent joint stays absent");
    }
    check(!parseLandmarkJson("{\"format\":\"landmarks\",\"set\":\"nope\"}").ok, "unknown set rejected");
    check(!parseLandmarkJson("not json").ok, "invalid JSON rejected");
    check(!parseLandmarkJson("{}").ok, "empty document rejected");
}

int main() {
    std::vector<CaptureFrame> gt;
    for (int i = 0; i < 240; ++i) gt.push_back(groundTruth(float(i) / 30.f));
    mappingExact(gt);
    cleanupRecovers(gt);
    jsonFormats(gt);
    if (failures) { std::fprintf(stderr, "video_mocap_core: %d failure(s)\n", failures); return 1; }
    std::printf("video_mocap_core: OK\n");
    return 0;
}
