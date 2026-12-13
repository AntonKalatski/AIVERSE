#pragma once
// MIMIC (video mocap) — lifting an image (2D) capture track to 3D camera space.
//
// Reconstruction from known bone lengths (after Taylor 2000, with full perspective) with the depth ambiguity resolved
// by anatomy and time:
//   * bone lengths: anthropometric fractions of the subject height (or given lengths);
//   * scale (pixels per metre) per frame from the torso and limbs, median-filtered over time; the pelvis depth is
//     focal / scale, so the root trajectory (including motion toward / away from the camera) comes from the image;
//   * full perspective: each joint is one of the two points of its pixel ray at the bone length from its parent; the
//     near / far choice is made per group (torso, each limb, feet, head) by
//     elbow / knee hinge direction, toes and nose pointing forward, an estimator depth hint when the format has one
//     (MediaPipe image landmarks carry z), and continuity with the previous frame;
//   * limb / torso proportions are calibrated on the clip when only the template is known;
//   * the body yaw follows the walking direction when the subject moves (pelvis positions do not depend on the
//     depth choices), and a two-pass mirror check covers the rest.
// Accuracy on the synthetic walk (tests/animation/video_mocap_lift.cpp): 1.8-3.6 cm mean joint error with exact
// lengths, 8-12 cm with template lengths and 1.5 px noise. 3D estimators (RTMW3D, MediaPipe world) stay the
// preferred input; lifting is the fallback for 2D-only formats.
// Output: a World track in camera space (X right, Y up, Z toward the camera; the subject is at negative Z).
// GPU twin: frameScale (GpuCapture.h, tolerance).
// GPU-TWIN: exempt — liftFrame near/far search: each frame depends on the previous one (continuity) and the result is
// a discrete choice per group (at most 8 candidates, 11 groups per frame); calibrateLimbLengths and the scale median are
// percentile selections (catalog animation.capture_lift_search).
#include "CaptureSkeleton.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace aiverse::animation::capture {

struct LiftSettings {
    float subjectHeight = 1.7f;      // metres; sets absolute scale and camera distance
    float verticalFovDegrees = 55.f; // used when focalPixels is 0 (typical phone video)
    float focalPixels = 0;
    float minConfidence = 0.3f;
    int scaleWindow = 9;             // frames of the median filter on the per-frame scale
    bool useDepthHint = true;        // use the estimator's own relative z (sign only) when present
    bool calibrateLimbs = true;      // adapt limb/torso proportions to the subject from the clip (template lengths only)
    std::array<float, kCaptureJointCount> boneLength{};   // metres to the parent; 0 = anthropometric default
};

struct LiftReport {
    bool ok = false;
    std::string error;
    float focalPixels = 0;
    float meanDepth = 0;             // metres from the camera
    int yawMirrored = 0;             // 1 when the walking direction chose the mirrored solution
};

// Anthropometric bone lengths (fractions of standing height) for the canonical joints.
inline std::array<float, kCaptureJointCount> defaultBoneLengths(float height) {
    using J = CaptureJoint;
    std::array<float, kCaptureJointCount> f{};
    auto set = [&](J j, float frac) { f[size_t(j)] = frac * height; };
    set(J::Neck, 0.29f); set(J::Head, 0.12f);
    set(J::LeftHip, 0.055f); set(J::RightHip, 0.055f);
    set(J::LeftKnee, 0.245f); set(J::RightKnee, 0.245f); set(J::LeftAnkle, 0.246f); set(J::RightAnkle, 0.246f);
    set(J::LeftHeel, 0.045f); set(J::RightHeel, 0.045f); set(J::LeftToe, 0.09f); set(J::RightToe, 0.09f);
    set(J::LeftShoulder, 0.11f); set(J::RightShoulder, 0.11f);
    set(J::LeftElbow, 0.17f); set(J::RightElbow, 0.17f); set(J::LeftWrist, 0.147f); set(J::RightWrist, 0.147f);
    set(J::LeftHand, 0.05f); set(J::RightHand, 0.05f);
    set(J::Nose, 0.065f); set(J::LeftEye, 0.06f); set(J::RightEye, 0.06f); set(J::LeftEar, 0.045f); set(J::RightEar, 0.045f);
    return f;
}

namespace lift_detail {
using J = CaptureJoint;
inline bool has(const CaptureFrame& f, size_t j, float c) { return f.confidence[j] >= c; }

// Groups whose depth signs are chosen together. Each group is evaluated after its parents.
struct Group { std::array<J, 3> joints; int count; };
inline constexpr Group kGroups[] = {
    {{J::LeftHip, J::RightHip, J::Neck}, 3},
    {{J::LeftShoulder, J::RightShoulder, J::Head}, 3},
    {{J::LeftKnee, J::LeftAnkle, J::Pelvis}, 2},
    {{J::RightKnee, J::RightAnkle, J::Pelvis}, 2},
    {{J::LeftElbow, J::LeftWrist, J::Pelvis}, 2},
    {{J::RightElbow, J::RightWrist, J::Pelvis}, 2},
    {{J::LeftHeel, J::LeftToe, J::Pelvis}, 2},
    {{J::RightHeel, J::RightToe, J::Pelvis}, 2},
    {{J::LeftHand, J::RightHand, J::Pelvis}, 2},
    {{J::Nose, J::LeftEye, J::RightEye}, 3},
    {{J::LeftEar, J::RightEar, J::Pelvis}, 2},
};
} // namespace lift_detail

// Lifts one frame with full perspective: the pelvis sits on its pixel ray at depth focal / scale, and every other
// joint is one of the two points of its own pixel ray at the bone length from its (already lifted) parent; the near or
// far point is chosen per group by the costs above. `prev` (same layout, camera space) gives continuity; `mirror`
// flips the torso yaw prior.
inline CaptureFrame liftFrame(const CaptureFrame& img, float scale, float focal, float cx, float cy,
                              const std::array<float, kCaptureJointCount>& L, const CaptureFrame* prev, bool mirror,
                              const LiftSettings& s, const CaptureFrame* hint = nullptr, float3 travel = {}) {
    using namespace lift_detail;
    CaptureFrame out = img;
    const float c = s.minConfidence;
    std::array<float3, kCaptureJointCount> P{};
    std::array<uint8_t, kCaptureJointCount> done{};
    auto ray = [&](size_t j) { return float3{(img.position[j].x - cx) / focal, (img.position[j].y - cy) / focal, -1.f}; };
    const size_t pel = size_t(J::Pelvis);
    if (!has(img, pel, c)) { for (auto& cc : out.confidence) cc = 0; return out; }
    P[pel] = ray(pel) * (focal / scale);
    done[pel] = 1;
    // Near (toward the camera) or far point of joint j's ray at distance L[j] from its parent.
    auto candidate = [&](const std::array<float3, kCaptureJointCount>& PP, size_t j, bool nearSide) {
        const float3 r = ray(j), q = PP[size_t(captureJointParent(j))];
        // disc = bq^2 - a (|q|^2 - L^2) written as a L^2 - |r x q|^2 (Lagrange identity): the direct form cancels two
        // ~|q|^2 terms, so its rounding (and FMA contraction on arm64) moved near-tangent bones by centimetres.
        const float a = render::dot(r, r), bq = render::dot(r, q);
        const float3 rq = render::cross(r, q);
        const float disc = a * L[j] * L[j] - render::dot(rq, rq);
        const float root = disc > 0 ? std::sqrt(disc) : 0.f;
        const float t = (bq + (nearSide ? -root : root)) / a;
        return r * std::max(t, 1e-3f);
    };
    for (const Group& g : kGroups) {
        std::array<size_t, 3> js{}; int n = 0;
        for (int k = 0; k < g.count; ++k) {
            const size_t j = size_t(g.joints[size_t(k)]);
            const int p = captureJointParent(j);
            if (p >= 0 && has(img, j, c) && (done[size_t(p)] || (n > 0 && size_t(p) == js[0]))) js[size_t(n++)] = j;
        }
        if (n == 0) continue;
        float best = 1e30f; std::array<float3, 3> bestP{};
        for (int combo = 0; combo < (1 << n); ++combo) {
            std::array<float3, kCaptureJointCount> PP = P;
            for (int k = 0; k < n; ++k) PP[js[size_t(k)]] = candidate(PP, js[size_t(k)], (combo >> k) & 1);
            auto Q = [&](J j) { return PP[size_t(j)]; };
            auto rel = [&](size_t j) { return PP[j].z - PP[pel].z; };
            float cost = 0;
            for (int k = 0; k < n; ++k) {
                const size_t j = js[size_t(k)];
                if (prev && has(*prev, j, c) && has(*prev, pel, c)) {
                    const float pz = prev->position[j].z - prev->position[pel].z;
                    cost += (rel(j) - pz) * (rel(j) - pz) * 4.f;
                }
                if (hint && s.useDepthHint && has(*hint, j, c) && has(*hint, size_t(captureJointParent(j)), c)) {
                    const float hz = hint->position[j].z - hint->position[size_t(captureJointParent(j))].z;
                    const float mz = PP[j].z - PP[size_t(captureJointParent(j))].z;
                    if (std::abs(hz) > 1e-4f && hz * mz < 0) cost += 0.02f;
                }
            }
            // Midpoint joints: the pelvis, neck and head are the middle of the hips, shoulders and ears, so the two
            // sides of each pair sit at opposite depths.
            auto mirrored = [&](J a, J b, J mid) {
                const bool ia = std::find(js.begin(), js.begin() + n, size_t(a)) != js.begin() + n;
                const bool ib = std::find(js.begin(), js.begin() + n, size_t(b)) != js.begin() + n;
                if (ia && ib && (PP[size_t(a)].z - PP[size_t(mid)].z) * (PP[size_t(b)].z - PP[size_t(mid)].z) > 1e-8f) cost += 1.f;
            };
            mirrored(J::LeftHip, J::RightHip, J::Pelvis);
            mirrored(J::LeftShoulder, J::RightShoulder, J::Neck);
            mirrored(J::LeftEar, J::RightEar, J::Head);
            const bool hipsKnown = done[size_t(J::LeftHip)] || js[0] == size_t(J::LeftHip);
            const float3 left = hipsKnown ? Q(J::LeftHip) - Q(J::RightHip) : float3{1, 0, 0};
            const float3 up = has(img, size_t(J::Neck), c) ? Q(J::Neck) - Q(J::Pelvis) : float3{0, 1, 0};
            const float3 fwd = render::normalize(render::cross(left, up));
            const J g0 = g.joints[0];
            if (g0 == J::LeftHip) {
                const float yaw = PP[size_t(J::LeftHip)].z - PP[size_t(J::RightHip)].z;
                cost += mirror ? (yaw > 0 ? 0.f : 0.01f) : (yaw > 0 ? 0.01f : 0.f);
                // Walking: the body faces where the pelvis goes (`travel` is a unit horizontal direction or zero).
                if (render::dot(travel, travel) > 0.5f) {
                    float3 fh = fwd; fh.y = 0;
                    if (render::length(fh) > 1e-4f) cost += 0.3f * (1.f - render::dot(render::normalize(fh), travel));
                }
                if (render::dot(render::normalize(up), fwd) < 0) cost += 0.005f;   // slight forward lean
            } else if (g0 == J::LeftShoulder) {
                const float3 sl = Q(J::LeftShoulder) - Q(J::RightShoulder);
                if (render::dot(render::cross(sl, up), fwd) < 0) cost += 1.f;      // shoulders turn with the hips
            } else if (g0 == J::LeftKnee || g0 == J::RightKnee || g0 == J::LeftElbow || g0 == J::RightElbow) {
                if (n == 2) {
                    const J a = J(captureJointParent(js[0])), b = J(js[0]), cc = J(js[1]);
                    const float3 dU = Q(b) - Q(a), dL = Q(cc) - Q(b);
                    const float3 nrm = render::cross(dU, dL);
                    const float bend = render::length(nrm) / std::max(1e-6f, render::length(dU) * render::length(dL));
                    const bool knee = g0 == J::LeftKnee || g0 == J::RightKnee;
                    // hinge: knees n . left > 0, elbows n . left < 0 (PoseSolver conventions)
                    const float side = render::dot(render::normalize(nrm), render::normalize(left)) * (knee ? 1.f : -1.f);
                    if (bend > 0.1f && side < 0) cost += 1.f + bend;
                }
            } else if (g0 == J::LeftHeel || g0 == J::RightHeel) {
                for (int k = 0; k < n; ++k) {
                    const J j = J(js[size_t(k)]);
                    const float d = render::dot(Q(j) - Q(J(captureJointParent(size_t(j)))), fwd);
                    if ((j == J::LeftToe || j == J::RightToe) ? d < 0 : d > 0) cost += 0.5f;
                }
            } else if (g0 == J::Nose) {
                for (int k = 0; k < n; ++k) if (render::dot(Q(J(js[size_t(k)])) - Q(J::Head), fwd) < 0) cost += 0.5f;
            }
            if (cost < best) { best = cost; for (int k = 0; k < n; ++k) bestP[size_t(k)] = PP[js[size_t(k)]]; }
        }
        for (int k = 0; k < n; ++k) { P[js[size_t(k)]] = bestP[size_t(k)]; done[js[size_t(k)]] = 1; }
    }
    for (size_t j = 0; j < kCaptureJointCount; ++j) {
        if (!done[j]) { out.confidence[j] = 0; continue; }
        out.position[j] = P[j];
    }
    return out;
}

// Pixels per metre of one frame. The torso (pelvis to neck) is the reference: it is rarely foreshortened and it sits
// at the pelvis depth, so it does not carry the perspective bias of limbs swinging toward the camera. Limbs only
// raise the scale when they would otherwise be longer than their true length by more than `slack` (a torso leaning
// toward the camera).
inline float frameScale(const CaptureFrame& f, const std::array<float, kCaptureJointCount>& L, float minConfidence, float slack = 1.08f) {
    using namespace lift_detail;
    auto ratio = [&](J j) {
        const int p = captureJointParent(size_t(j));
        if (!has(f, size_t(j), minConfidence) || !has(f, size_t(p), minConfidence) || L[size_t(j)] <= 0) return 0.f;
        const float3 d = f.position[size_t(j)] - f.position[size_t(p)];
        return std::sqrt(d.x * d.x + d.y * d.y) / L[size_t(j)];
    };
    float limbs = 0;
    for (J j : {J::LeftKnee, J::RightKnee, J::LeftAnkle, J::RightAnkle, J::LeftElbow, J::RightElbow}) limbs = std::max(limbs, ratio(j));
    const float torso = ratio(J::Neck);
    if (torso <= 0) return limbs;
    return std::max(torso, limbs / slack);
}

// Limb lengths relative to the torso, measured on the clip: a swinging limb passes through poses parallel to the
// image, where its projected length relative to the projected torso is close to the true ratio, so a high percentile
// of that ratio estimates the subject's proportions. Short bones keep the template.
inline void calibrateLimbLengths(const CaptureTrack& t, std::array<float, kCaptureJointCount>& L, float minConfidence) {
    using namespace lift_detail;
    const size_t neck = size_t(J::Neck), pel = size_t(J::Pelvis);
    for (J j : {J::LeftKnee, J::RightKnee, J::LeftAnkle, J::RightAnkle, J::LeftElbow, J::RightElbow, J::LeftWrist, J::RightWrist}) {
        const size_t jj = size_t(j), p = size_t(captureJointParent(jj));
        std::vector<float> r;
        for (const auto& f : t.frames) {
            if (!has(f, jj, minConfidence) || !has(f, p, minConfidence) || !has(f, neck, minConfidence) || !has(f, pel, minConfidence)) continue;
            const float3 d = f.position[jj] - f.position[p], tr = f.position[neck] - f.position[pel];
            const float lt = std::sqrt(tr.x * tr.x + tr.y * tr.y);
            if (lt > 1e-3f) r.push_back(std::sqrt(d.x * d.x + d.y * d.y) / lt);
        }
        if (r.size() < 10) continue;
        const size_t k = std::min(r.size() - 1, size_t(float(r.size()) * 0.9f));
        std::nth_element(r.begin(), r.begin() + std::ptrdiff_t(k), r.end());
        const float est = r[k] * L[neck];
        if (est > 0.6f * L[jj] && est < 1.6f * L[jj]) L[jj] = est;
    }
    // Both sides share one length (estimators label sides reliably, lengths noisily).
    for (auto [a, b] : {std::pair{J::LeftKnee, J::RightKnee}, {J::LeftAnkle, J::RightAnkle}, {J::LeftElbow, J::RightElbow}, {J::LeftWrist, J::RightWrist}}) {
        const float m = 0.5f * (L[size_t(a)] + L[size_t(b)]);
        L[size_t(a)] = L[size_t(b)] = m;
    }
}

inline LiftReport liftTrack(CaptureTrack& t, const LiftSettings& s = {}) {
    LiftReport r;
    if (t.space != CaptureSpace::Image) { r.error = "track is not an image track"; return r; }
    if (t.frames.empty()) { r.error = "track has no frames"; return r; }
    if (t.imageWidth <= 0 || t.imageHeight <= 0) { r.error = "image size unknown"; return r; }
    std::array<float, kCaptureJointCount> L = defaultBoneLengths(s.subjectHeight);
    bool given = false;
    for (size_t j = 0; j < kCaptureJointCount; ++j) if (s.boneLength[j] > 0) { L[j] = s.boneLength[j]; given = true; }
    if (!given && s.calibrateLimbs) calibrateLimbLengths(t, L, s.minConfidence);
    const float focal = s.focalPixels > 0 ? s.focalPixels
        : 0.5f * float(t.imageHeight) / std::tan(0.5f * s.verticalFovDegrees * 3.14159265f / 180.f);
    const float cx = 0.5f * float(t.imageWidth), cy = 0.5f * float(t.imageHeight);
    // Per-frame scale, median filtered.
    std::vector<float> raw(t.frames.size()), scale(t.frames.size());
    for (size_t i = 0; i < t.frames.size(); ++i) raw[i] = frameScale(t.frames[i], L, s.minConfidence);
    const int h = std::max(0, s.scaleWindow / 2);
    for (size_t i = 0; i < raw.size(); ++i) {
        std::vector<float> w;
        for (long k = long(i) - h; k <= long(i) + h; ++k) if (k >= 0 && size_t(k) < raw.size() && raw[size_t(k)] > 0) w.push_back(raw[size_t(k)]);
        if (w.empty()) { scale[i] = 0; continue; }
        std::nth_element(w.begin(), w.begin() + std::ptrdiff_t(w.size() / 2), w.end());
        scale[i] = w[w.size() / 2];
    }
    // Pelvis positions do not depend on the depth signs: the walking direction per frame (central difference over
    // +-5 frames, horizontal, only above 0.3 m/s) guides the body yaw.
    std::vector<float3> pelvis(t.frames.size());
    std::vector<uint8_t> pelvisOk(t.frames.size(), 0);
    for (size_t i = 0; i < t.frames.size(); ++i) {
        const auto& f = t.frames[i];
        if (scale[i] <= 0 || f.confidence[size_t(CaptureJoint::Pelvis)] < s.minConfidence) continue;
        const float3 px = f.position[size_t(CaptureJoint::Pelvis)];
        pelvis[i] = float3{(px.x - cx) / focal, (px.y - cy) / focal, -1.f} * (focal / scale[i]);
        pelvisOk[i] = 1;
    }
    std::vector<float3> travel(t.frames.size());
    for (size_t i = 0; i < t.frames.size(); ++i) {
        const size_t a = i >= 5 ? i - 5 : 0, b = std::min(t.frames.size() - 1, i + 5);
        if (b <= a || !pelvisOk[a] || !pelvisOk[b]) continue;
        float3 v = pelvis[b] - pelvis[a]; v.y = 0;
        const float speed = render::length(v) / std::max(1e-6f, t.frames[b].time - t.frames[a].time);
        if (speed > 0.3f) travel[i] = render::normalize(v);
    }
    // Two solutions (yaw mirror); keep the one whose body forward follows the walking direction.
    auto solve = [&](bool mirror, std::vector<CaptureFrame>& out) {
        out.clear();
        out.reserve(t.frames.size());   // `prev` points into `out`
        const CaptureFrame* prev = nullptr;
        for (size_t i = 0; i < t.frames.size(); ++i) {
            const CaptureFrame& f = t.frames[i];
            if (scale[i] <= 0 || f.confidence[size_t(CaptureJoint::Pelvis)] < s.minConfidence) {
                CaptureFrame e = f; for (auto& cc : e.confidence) cc = 0; out.push_back(e); continue;
            }
            out.push_back(liftFrame(f, scale[i], focal, cx, cy, L, prev, mirror, s, &f, travel[i]));
            prev = &out.back();
        }
    };
    auto agreement = [&](const std::vector<CaptureFrame>& fr) {
        using J = CaptureJoint;
        float sum = 0;
        for (size_t i = 3; i + 3 < fr.size(); ++i) {
            const auto &a = fr[i - 3], &b = fr[i + 3], &f = fr[i];
            if (a.confidence[size_t(J::Pelvis)] < s.minConfidence || b.confidence[size_t(J::Pelvis)] < s.minConfidence) continue;
            if (f.confidence[size_t(J::LeftHip)] < s.minConfidence || f.confidence[size_t(J::RightHip)] < s.minConfidence) continue;
            float3 v = b.position[size_t(J::Pelvis)] - a.position[size_t(J::Pelvis)]; v.y = 0;
            const float speed = render::length(v) / std::max(1e-6f, b.time - a.time);
            if (speed < 0.3f) continue;
            const float3 left = f.position[size_t(J::LeftHip)] - f.position[size_t(J::RightHip)];
            float3 fwd = render::cross(left, {0, 1, 0}); fwd.y = 0;
            sum += render::dot(render::normalize(fwd), render::normalize(v));
        }
        return sum;
    };
    std::vector<CaptureFrame> a, b;
    solve(false, a);
    solve(true, b);
    const bool useMirror = agreement(b) > agreement(a);
    r.yawMirrored = useMirror ? 1 : 0;
    t.frames = useMirror ? std::move(b) : std::move(a);
    t.space = CaptureSpace::World;
    double depthSum = 0; size_t n = 0;
    for (const auto& f : t.frames) if (f.confidence[size_t(CaptureJoint::Pelvis)] >= s.minConfidence) { depthSum -= f.position[size_t(CaptureJoint::Pelvis)].z; ++n; }
    r.meanDepth = n ? float(depthSum / double(n)) : 0.f;
    r.focalPixels = focal;
    r.ok = true;
    return r;
}

} // namespace aiverse::animation::capture
