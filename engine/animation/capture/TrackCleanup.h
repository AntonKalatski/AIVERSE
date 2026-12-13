#pragma once
// MIMIC (video mocap) — cleanup of a canonical capture track: outlier rejection, gap filling, smoothing and
// bone-length normalisation. Offline clips use a zero-lag local quadratic fit (LOESS with tricube x confidence
// weights): it removes estimator jitter without flattening fast limb motion. Live capture uses the causal One Euro
// filter (low lag at speed, strong smoothing at rest).
//
// Each step is written as a per-joint kernel over the frame sequence (joints and tracks are independent, time is
// sequential). GPU twins in GpuCapture.h (loess, boneNormalize; tolerance: presentation data, float).
// GPU-TWIN: exempt — live One Euro (a per-joint recurrence over time, 26 joints per frame), outlier medians and gap
// runs are sequential / selection work (catalog animation.capture_one_euro).
#include "CaptureSkeleton.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace aiverse::animation::capture {

struct OneEuroSettings {
    float minCutoff = 3.0f;          // Hz: lower = smoother at rest
    float beta = 2.0f;               // speed coefficient (per metre/second): higher = less lag in fast moves
    float dCutoff = 1.0f;            // Hz, cutoff of the speed estimate
};

struct CleanupSettings {
    float minConfidence = 0.3f;      // below this a point is treated as missing
    int maxGapFrames = 12;           // longer gaps stay missing
    float outlierFactor = 6.f;       // residual > factor * median residual is an outlier
    float outlierFloor = 0.05f;      // metres (scaled by image height / 1.7 m for image tracks)
    bool rejectOutliers = true;
    bool fillGaps = true;
    bool smooth = true;
    bool causal = false;             // false: offline LOESS (no lag); true: live One Euro
    float windowSeconds = 0.15f;     // LOESS half window
    bool normalizeBones = true;      // world tracks only
    OneEuroSettings oneEuro{};
};

struct CleanupReport {
    int rejected = 0, filled = 0, missing = 0;  // missing: still-absent points of joints the track provides
    std::array<float, kCaptureJointCount> boneLength{};   // median length to the parent (0 for root / unknown)
    float jitterBefore = 0, jitterAfter = 0;             // mean |second difference| of present joints
};

// ---- kernels (CPU reference; the GPU twin mirrors these bodies)

inline float oneEuroAlpha(float cutoff, float dt) {
    const float tau = 1.f / (2.f * std::numbers::pi_v<float> * std::max(cutoff, 1e-4f));
    return 1.f / (1.f + tau / std::max(dt, 1e-6f));
}

struct OneEuroState {
    float3 x{}, dx{};
    bool init = false;
};

// One filter step for a 3D point. `speedScale` converts track units to metres for the beta term.
inline float3 oneEuroStep(OneEuroState& s, float3 v, float dt, const OneEuroSettings& o, float speedScale = 1.f) {
    if (!s.init) { s.x = v; s.dx = {}; s.init = true; return v; }
    const float3 dxRaw = (v - s.x) * (1.f / std::max(dt, 1e-6f));
    const float ad = oneEuroAlpha(o.dCutoff, dt);
    s.dx = s.dx + (dxRaw - s.dx) * ad;
    const float cutoff = o.minCutoff + o.beta * render::length(s.dx) * speedScale;
    const float a = oneEuroAlpha(cutoff, dt);
    s.x = s.x + (v - s.x) * a;
    return s.x;
}

namespace cleanup_detail {
inline bool present(const CaptureFrame& f, size_t j, float minConf) { return f.confidence[j] >= minConf; }
inline float median(std::vector<float> v) {
    if (v.empty()) return 0;
    const size_t m = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(m), v.end());
    return v[m];
}
inline float unitPerMetre(const CaptureTrack& t) {
    return t.space == CaptureSpace::Image ? float(std::max(t.imageHeight, 1)) / 1.7f : 1.f;
}
} // namespace cleanup_detail

// Marks points whose residual against the mean of their present neighbours is far above the joint's median residual.
inline int rejectOutliersJoint(CaptureTrack& t, size_t j, const CleanupSettings& s) {
    using namespace cleanup_detail;
    std::vector<size_t> idx;
    for (size_t i = 0; i < t.frames.size(); ++i) if (present(t.frames[i], j, s.minConfidence)) idx.push_back(i);
    if (idx.size() < 5) return 0;
    std::vector<float> res(idx.size(), 0.f);
    for (size_t k = 1; k + 1 < idx.size(); ++k) {
        const float3 mid = (t.frames[idx[k - 1]].position[j] + t.frames[idx[k + 1]].position[j]) * 0.5f;
        res[k] = render::length(t.frames[idx[k]].position[j] - mid);
    }
    const float thr = std::max(s.outlierFloor * unitPerMetre(t),
                               s.outlierFactor * median(std::vector<float>(res.begin() + 1, res.end() - 1)));
    int n = 0;
    for (size_t k = 1; k + 1 < idx.size(); ++k) {
        if (res[k] > thr) {
            CaptureFrame& f = t.frames[idx[k]];
            f.confidence[j] = 0; f.flags[j] |= CaptureRejected; ++n;
        }
    }
    return n;
}

// Linear fill of gaps up to maxGapFrames between present points; edges hold the nearest present point.
inline int fillGapsJoint(CaptureTrack& t, size_t j, const CleanupSettings& s) {
    using namespace cleanup_detail;
    const size_t n = t.frames.size();
    int filled = 0;
    size_t i = 0;
    long prev = -1;
    while (i < n) {
        if (present(t.frames[i], j, s.minConfidence)) { prev = long(i); ++i; continue; }
        size_t e = i;
        while (e < n && !present(t.frames[e], j, s.minConfidence)) ++e;
        const size_t len = e - i;
        if (len <= size_t(s.maxGapFrames) && (prev >= 0 || e < n)) {
            for (size_t k = i; k < e; ++k) {
                CaptureFrame& f = t.frames[k];
                float3 p; float c;
                if (prev >= 0 && e < n) {
                    const CaptureFrame &a = t.frames[size_t(prev)], &b = t.frames[e];
                    const float u = float(k - size_t(prev)) / float(e - size_t(prev));
                    p = a.position[j] + (b.position[j] - a.position[j]) * u;
                    c = std::min(a.confidence[j], b.confidence[j]);
                } else {
                    const CaptureFrame& a = t.frames[prev >= 0 ? size_t(prev) : e];
                    p = a.position[j]; c = a.confidence[j];
                }
                f.position[j] = p;
                f.confidence[j] = std::max(s.minConfidence, c * 0.5f);
                f.flags[j] |= CaptureFilled;
                ++filled;
            }
        }
        i = e;
    }
    return filled;
}

// Value of the local quadratic fit at frame i (present neighbours within +-h seconds, tricube x confidence weights).
// Falls back to the weighted mean when the neighbourhood is too small for a quadratic.
inline float3 loessPoint(const CaptureTrack& t, size_t j, size_t i, float h, float minConf) {
    const float ti = t.frames[i].time;
    double m[3][3] = {}, b[3][3] = {};   // normal matrix, right-hand sides per axis
    size_t lo = i, hi = i;
    while (lo > 0 && ti - t.frames[lo - 1].time <= h) --lo;
    while (hi + 1 < t.frames.size() && t.frames[hi + 1].time - ti <= h) ++hi;
    int used = 0;
    for (size_t k = lo; k <= hi; ++k) {
        const CaptureFrame& f = t.frames[k];
        if (f.confidence[j] < minConf) continue;
        const double tau = double(f.time - ti), u = std::min(1.0, std::abs(tau) / double(h) * (1.0 / 1.0001));
        const double tri = (1 - u * u * u), w = tri * tri * tri * double(f.confidence[j]);
        if (w <= 0) continue;
        const double basis[3] = {1, tau, tau * tau};
        const double v[3] = {f.position[j].x, f.position[j].y, f.position[j].z};
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) m[r][c] += w * basis[r] * basis[c];
            for (int a = 0; a < 3; ++a) b[a][r] += w * basis[r] * v[a];
        }
        ++used;
    }
    if (used == 0 || m[0][0] <= 0) return t.frames[i].position[j];
    if (used >= 4) {
        // Solve m * c = b for c[0] (value at tau = 0) with Cramer's rule.
        auto det3 = [](const double a[3][3]) {
            return a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
                   a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
        };
        const double d = det3(m);
        if (std::abs(d) > 1e-12 * std::max(1.0, m[0][0] * m[1][1] * m[2][2])) {
            float out[3];
            for (int a = 0; a < 3; ++a) {
                double mm[3][3];
                for (int r = 0; r < 3; ++r) { mm[r][0] = b[a][r]; mm[r][1] = m[r][1]; mm[r][2] = m[r][2]; }
                out[a] = float(det3(mm) / d);
            }
            return {out[0], out[1], out[2]};
        }
    }
    return {float(b[0][0] / m[0][0]), float(b[1][0] / m[0][0]), float(b[2][0] / m[0][0])};
}

// Smooths the present points of one joint: offline LOESS (zero lag) or live One Euro (causal).
inline void smoothJoint(CaptureTrack& t, size_t j, const CleanupSettings& s) {
    using namespace cleanup_detail;
    if (!s.causal) {
        std::vector<float3> out(t.frames.size());
        for (size_t i = 0; i < t.frames.size(); ++i)
            out[i] = present(t.frames[i], j, s.minConfidence) ? loessPoint(t, j, i, s.windowSeconds, s.minConfidence) : t.frames[i].position[j];
        for (size_t i = 0; i < t.frames.size(); ++i) t.frames[i].position[j] = out[i];
        return;
    }
    const float speedScale = 1.f / unitPerMetre(t);
    const float dtDefault = 1.f / std::max(t.fps, 1.f);
    OneEuroState st;
    float lastT = 0;
    for (auto& f : t.frames) {
        if (!present(f, j, s.minConfidence)) { st.init = false; continue; }
        float dt = st.init ? f.time - lastT : dtDefault;
        if (dt <= 0) dt = dtDefault;
        f.position[j] = oneEuroStep(st, f.position[j], dt, s.oneEuro, speedScale);
        lastT = f.time;
    }
}

inline std::array<float, kCaptureJointCount> estimateBoneLengths(const CaptureTrack& t, float minConfidence = 0.3f) {
    using namespace cleanup_detail;
    std::array<float, kCaptureJointCount> len{};
    for (size_t j = 0; j < kCaptureJointCount; ++j) {
        const int p = captureJointParent(j);
        if (p < 0) continue;
        std::vector<float> v;
        for (const auto& f : t.frames)
            if (present(f, j, minConfidence) && present(f, size_t(p), minConfidence))
                v.push_back(render::length(f.position[j] - f.position[size_t(p)]));
        len[j] = median(std::move(v));
    }
    return len;
}

// Rebuilds every frame from the root along parent directions with the median lengths (world tracks only).
inline void normalizeBoneLengths(CaptureTrack& t, const std::array<float, kCaptureJointCount>& len, float minConfidence = 0.3f) {
    using namespace cleanup_detail;
    for (auto& f : t.frames) {
        std::array<float3, kCaptureJointCount> out = f.position;
        for (size_t j = 0; j < kCaptureJointCount; ++j) {
            const int p = captureJointParent(j);
            if (p < 0 || len[j] <= 0 || !present(f, j, minConfidence) || !present(f, size_t(p), minConfidence)) continue;
            const float3 d = f.position[j] - f.position[size_t(p)];
            const float l = render::length(d);
            if (l < 1e-6f) continue;
            out[j] = out[size_t(p)] + d * (len[j] / l);
        }
        f.position = out;
    }
}

inline float trackJitter(const CaptureTrack& t, float minConfidence = 0.3f) {
    using namespace cleanup_detail;
    double sum = 0; size_t n = 0;
    for (size_t i = 1; i + 1 < t.frames.size(); ++i)
        for (size_t j = 0; j < kCaptureJointCount; ++j) {
            const auto &a = t.frames[i - 1], &b = t.frames[i], &c = t.frames[i + 1];
            if (!present(a, j, minConfidence) || !present(b, j, minConfidence) || !present(c, j, minConfidence)) continue;
            sum += render::length(a.position[j] - b.position[j] * 2.f + c.position[j]); ++n;
        }
    return n ? float(sum / double(n)) : 0.f;
}

inline CleanupReport cleanTrack(CaptureTrack& t, const CleanupSettings& s = {}) {
    CleanupReport r;
    r.jitterBefore = trackJitter(t, s.minConfidence);
    for (size_t j = 0; j < kCaptureJointCount; ++j) {
        if (s.rejectOutliers) r.rejected += rejectOutliersJoint(t, j, s);
        if (s.fillGaps) r.filled += fillGapsJoint(t, j, s);
        if (s.smooth) smoothJoint(t, j, s);
    }
    r.boneLength = estimateBoneLengths(t, s.minConfidence);
    if (s.normalizeBones && t.space == CaptureSpace::World) normalizeBoneLengths(t, r.boneLength, s.minConfidence);
    for (size_t j = 0; j < kCaptureJointCount; ++j) {
        int absent = 0; bool seen = false;
        for (const auto& f : t.frames) { if (f.confidence[j] < s.minConfidence) ++absent; else seen = true; }
        if (seen) r.missing += absent;   // joints the format never provides are not counted
    }
    r.jitterAfter = trackJitter(t, s.minConfidence);
    return r;
}

} // namespace aiverse::animation::capture
