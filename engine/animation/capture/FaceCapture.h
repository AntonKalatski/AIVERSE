#pragma once
// MIMIC (video mocap) — facial capture: 52 ARKit-style blendshape channels per frame.
//
// Sources:
//   * blendshape scores from an estimator (MediaPipe FaceLandmarker "faceBlendshapes", ARKit-style dumps, native
//     "aiverse.face" files) — parseFaceJson in FaceJson.h;
//   * 68-point face landmarks (iBUG layout; COCO-WholeBody / RTMW points 23-90) when no blendshapes exist —
//     faceFromLandmarks68 estimates blink, eye wide, jaw open, smile, pucker and brows from ratios that do not depend
//     on the face size, calibrated on the clip's own neutral range.
// Cleanup: per-channel zero-lag smoothing with a short window that keeps blinks.
// Output: channel order and names equal vivid::Channel (engine/character/vivid/Face.h), so a frame feeds the VIVID
// FaceController Tracking layer as is; speech from LipSync goes on its Speech layer, which overrides the mouth
// channels it sets (no second mixer here). faceParameters() gives the names for FacialControlRig parameters.
// Per frame and channel the work is independent (smoothing is per channel over time): GPU twin GpuCapture.h
// (faceChannels, faceSmooth; tolerance). calibrateFace is a percentile over the clip (CPU, selection).
#include "../../render/Math3D.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::animation::capture {

inline constexpr size_t kFaceChannelCount = 52;
// Same order as vivid::Channel.
inline constexpr std::array<const char*, kFaceChannelCount> kFaceChannelNames = {
    "browDownLeft", "browDownRight", "browInnerUp", "browOuterUpLeft", "browOuterUpRight",
    "cheekPuff", "cheekSquintLeft", "cheekSquintRight",
    "eyeBlinkLeft", "eyeBlinkRight", "eyeLookDownLeft", "eyeLookDownRight",
    "eyeLookInLeft", "eyeLookInRight", "eyeLookOutLeft", "eyeLookOutRight",
    "eyeLookUpLeft", "eyeLookUpRight", "eyeSquintLeft", "eyeSquintRight",
    "eyeWideLeft", "eyeWideRight",
    "jawForward", "jawLeft", "jawOpen", "jawRight",
    "mouthClose", "mouthDimpleLeft", "mouthDimpleRight", "mouthFrownLeft",
    "mouthFrownRight", "mouthFunnel", "mouthLeft", "mouthLowerDownLeft",
    "mouthLowerDownRight", "mouthPressLeft", "mouthPressRight", "mouthPucker",
    "mouthRight", "mouthRollLower", "mouthRollUpper", "mouthShrugLower",
    "mouthShrugUpper", "mouthSmileLeft", "mouthSmileRight", "mouthStretchLeft",
    "mouthStretchRight", "mouthUpperUpLeft", "mouthUpperUpRight",
    "noseSneerLeft", "noseSneerRight", "tongueOut",
};
inline int findFaceChannel(std::string_view name) {
    for (size_t i = 0; i < kFaceChannelCount; ++i) if (name == kFaceChannelNames[i]) return int(i);
    return -1;
}

struct FaceCaptureFrame {
    float time = 0;
    std::array<float, kFaceChannelCount> value{};
    float confidence = 0;            // 0: no face this frame
};
struct FaceTrack {
    float fps = 30;
    std::string source;              // "blendshapes", "landmarks68", "aiverse"
    std::vector<FaceCaptureFrame> frames;
};

// ---- 68-point landmarks (iBUG: jaw 0-16, brows 17-26, nose 27-35, subject's right eye 36-41, left eye 42-47,
// mouth outer 48-59, inner 60-67). 2D image points are enough: every measure is a ratio to the eye distance.

struct FaceMeasures {
    float earLeft = 0, earRight = 0;   // eye aspect ratio
    float lipGap = 0;                  // inner lip opening / eye distance
    float mouthWidth = 0;              // corner to corner / eye distance
    float browLeft = 0, browRight = 0; // inner brow to eye corner / eye distance
    bool ok = false;
};

inline FaceMeasures measureFace68(const std::vector<render::float3>& p) {
    FaceMeasures m;
    if (p.size() < 68) return m;
    auto d = [&](int a, int b) { const render::float3 v = p[size_t(a)] - p[size_t(b)]; return std::sqrt(v.x * v.x + v.y * v.y); };
    auto centre = [&](int a) { render::float3 c{}; for (int k = 0; k < 6; ++k) c += p[size_t(a + k)]; return c * (1.f / 6.f); };
    const render::float3 eyeR = centre(36), eyeL = centre(42);
    const float iod = std::sqrt((eyeL.x - eyeR.x) * (eyeL.x - eyeR.x) + (eyeL.y - eyeR.y) * (eyeL.y - eyeR.y));
    if (iod < 1e-6f) return m;
    auto ear = [&](int a) { const float w = d(a, a + 3); return w > 1e-6f ? (d(a + 1, a + 5) + d(a + 2, a + 4)) / (2.f * w) : 0.f; };
    m.earRight = ear(36); m.earLeft = ear(42);
    m.lipGap = (d(61, 67) + d(62, 66) + d(63, 65)) / (3.f * iod);
    m.mouthWidth = d(48, 54) / iod;
    m.browRight = d(21, 39) / iod; m.browLeft = d(22, 42) / iod;
    m.ok = true;
    return m;
}

// Channels from measures and the clip's neutral (median) / open (90th percentile) references.
struct FaceNeutral { float earOpen = 0.3f, lipGap = 0.02f, mouthWidth = 1.0f, browLeft = 0.5f, browRight = 0.5f; };

inline FaceNeutral calibrateFace(const std::vector<FaceMeasures>& ms) {
    FaceNeutral n;
    auto pct = [&](auto get, float q) {
        std::vector<float> v;
        for (const auto& m : ms) if (m.ok) v.push_back(get(m));
        if (v.empty()) return 0.f;
        const size_t k = std::min(v.size() - 1, size_t(float(v.size()) * q));
        std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(k), v.end());
        return v[k];
    };
    n.earOpen = 0.5f * (pct([](const FaceMeasures& m) { return m.earLeft; }, 0.6f) + pct([](const FaceMeasures& m) { return m.earRight; }, 0.6f));
    n.lipGap = pct([](const FaceMeasures& m) { return m.lipGap; }, 0.1f);
    n.mouthWidth = pct([](const FaceMeasures& m) { return m.mouthWidth; }, 0.5f);
    n.browLeft = pct([](const FaceMeasures& m) { return m.browLeft; }, 0.5f);
    n.browRight = pct([](const FaceMeasures& m) { return m.browRight; }, 0.5f);
    return n;
}

inline std::array<float, kFaceChannelCount> channelsFromMeasures(const FaceMeasures& m, const FaceNeutral& n) {
    std::array<float, kFaceChannelCount> v{};
    if (!m.ok) return v;
    auto set = [&](const char* name, float x) { v[size_t(findFaceChannel(name))] = std::clamp(x, 0.f, 1.f); };
    auto blink = [&](float ear) { return (n.earOpen - ear) / std::max(1e-4f, n.earOpen * 0.75f); };
    set("eyeBlinkLeft", blink(m.earLeft));
    set("eyeBlinkRight", blink(m.earRight));
    set("eyeWideLeft", (m.earLeft / std::max(1e-4f, n.earOpen) - 1.f) / 0.3f);
    set("eyeWideRight", (m.earRight / std::max(1e-4f, n.earOpen) - 1.f) / 0.3f);
    set("jawOpen", (m.lipGap - n.lipGap) / 0.5f);
    const float w = m.mouthWidth / std::max(1e-4f, n.mouthWidth);
    set("mouthSmileLeft", (w - 1.f) / 0.25f);
    set("mouthSmileRight", (w - 1.f) / 0.25f);
    set("mouthPucker", (1.f - w) / 0.2f);
    const float bl = m.browLeft / std::max(1e-4f, n.browLeft), br = m.browRight / std::max(1e-4f, n.browRight);
    set("browInnerUp", (0.5f * (bl + br) - 1.f) / 0.25f);
    set("browDownLeft", (1.f - bl) / 0.2f);
    set("browDownRight", (1.f - br) / 0.2f);
    return v;
}

// Face track from per-frame 68-point landmarks (empty vector = no face that frame).
inline FaceTrack faceFromLandmarks68(const std::vector<std::vector<render::float3>>& frames, const std::vector<float>& times, float fps = 30) {
    FaceTrack t; t.fps = fps; t.source = "landmarks68";
    std::vector<FaceMeasures> ms;
    for (const auto& p : frames) ms.push_back(measureFace68(p));
    const FaceNeutral n = calibrateFace(ms);
    for (size_t i = 0; i < ms.size(); ++i) {
        FaceCaptureFrame f;
        f.time = i < times.size() ? times[i] : float(i) / fps;
        f.value = channelsFromMeasures(ms[i], n);
        f.confidence = ms[i].ok ? 1.f : 0.f;
        t.frames.push_back(f);
    }
    return t;
}

// Zero-lag smoothing per channel: triangular weights over +-halfWindowSeconds, confidence weighted. Short windows
// (default 50 ms) keep blinks; frames without a face are filled from their neighbours.
inline void smoothFace(FaceTrack& t, float halfWindowSeconds = 0.05f) {
    const size_t n = t.frames.size();
    std::vector<FaceCaptureFrame> out = t.frames;
    for (size_t i = 0; i < n; ++i) {
        const float ti = t.frames[i].time;
        std::array<double, kFaceChannelCount> sum{};
        double wsum = 0;
        for (size_t k = i; ; --k) {
            if (ti - t.frames[k].time > halfWindowSeconds) break;
            const double w = (1.0 - (ti - t.frames[k].time) / (halfWindowSeconds * 1.0001)) * t.frames[k].confidence;
            if (w > 0) { for (size_t c = 0; c < kFaceChannelCount; ++c) sum[c] += w * t.frames[k].value[c]; wsum += w; }
            if (k == 0) break;
        }
        for (size_t k = i + 1; k < n && t.frames[k].time - ti <= halfWindowSeconds; ++k) {
            const double w = (1.0 - (t.frames[k].time - ti) / (halfWindowSeconds * 1.0001)) * t.frames[k].confidence;
            if (w > 0) { for (size_t c = 0; c < kFaceChannelCount; ++c) sum[c] += w * t.frames[k].value[c]; wsum += w; }
        }
        if (wsum > 0) {
            for (size_t c = 0; c < kFaceChannelCount; ++c) out[i].value[c] = float(sum[c] / wsum);
            out[i].confidence = std::max(out[i].confidence, 0.5f);
        }
    }
    t.frames = std::move(out);
}

// FacialControlRig / AnimationParameters values for one frame (channel name → value).
inline std::map<std::string, float> faceParameters(const FaceCaptureFrame& f) {
    std::map<std::string, float> m;
    for (size_t c = 0; c < kFaceChannelCount; ++c) m[kFaceChannelNames[c]] = f.value[c];
    return m;
}

// Channel values at time t (linear between frames).
inline std::array<float, kFaceChannelCount> sampleFace(const FaceTrack& t, float time) {
    std::array<float, kFaceChannelCount> v{};
    if (t.frames.empty()) return v;
    if (time <= t.frames.front().time) return t.frames.front().value;
    if (time >= t.frames.back().time) return t.frames.back().value;
    auto it = std::upper_bound(t.frames.begin(), t.frames.end(), time, [](float x, const FaceCaptureFrame& f) { return x < f.time; });
    const auto &b = *it, &a = *(it - 1);
    const float u = (time - a.time) / std::max(1e-6f, b.time - a.time);
    for (size_t c = 0; c < kFaceChannelCount; ++c) v[c] = a.value[c] + (b.value[c] - a.value[c]) * u;
    return v;
}

} // namespace aiverse::animation::capture
