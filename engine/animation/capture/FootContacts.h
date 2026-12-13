#pragma once
// MIMIC (video mocap) — ground, foot contacts, root trajectory and foot locking on a world capture track.
//
//   fitGround      robust plane through the lowest foot point of every frame (handles a tilted camera); alignToGround
//                  turns the track so the ground is Y = 0 with +Y up.
//   detectContacts per foot: height above ground + horizontal speed with hysteresis and a minimum duration.
//   reconstructRoot for hip-centred estimators (MediaPipe world landmarks, RTMW3D): the body moves so that planted
//                  feet stay still; flight phases keep the last velocity.
//   lockFeet       during a contact the ankle/heel/toe are pinned to the contact's mean position (eased in and out)
//                  and the knee is re-solved with a two-bone IK that keeps thigh and shin lengths; nothing goes
//                  below the ground.
// Every step but the contact hysteresis is per frame (the hysteresis is a second, sequential pass per foot), which is
// the layout of the GPU twin (GpuCapture.h footLock, tolerance). Presentation data only.
// GPU-TWIN: exempt — fitGround / detectContacts / reconstructRoot / footLockTargets: one robust fit over one point
// per frame, hysteresis runs and root integration are sequential in time and tiny (catalog animation.capture_contacts).
#include "TrackCleanup.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace aiverse::animation::capture {

using render::quat;

struct ContactSettings {
    float heightOn = 0.05f, heightOff = 0.08f;   // metres above ground (lowest of heel / toe / ankle - ankleHeight)
    float speedOn = 0.35f, speedOff = 0.7f;      // horizontal metres per second
    int minFrames = 3;                           // shorter contacts / gaps are removed
    float ankleHeight = 0.08f;                   // used when a foot has no heel or toe point
    float blendSeconds = 0.08f;                  // foot-lock ease in / out
    float minConfidence = 0.3f;
};

struct GroundPlane {
    bool ok = false;
    float3 normal{0, 1, 0};
    float height = 0;                // plane: dot(normal, p) = height
    int inliers = 0;
};

struct FootContacts {
    std::vector<uint8_t> left, right;          // 1 = planted
    std::vector<uint8_t>& side(int s) { return s ? right : left; }
    const std::vector<uint8_t>& side(int s) const { return s ? right : left; }
};

struct FootReport {
    GroundPlane ground;
    FootContacts contacts;
    int contactSegments = 0;
    float slideBefore = 0, slideAfter = 0;     // mean horizontal foot speed while planted, m/s
    float penetrationAfter = 0;                // deepest foot point below ground after locking, metres
    bool lockReverted = false;                 // locking would have increased slide; the unlocked frames were kept
};

namespace foot_detail {
using J = CaptureJoint;
struct FootJoints { J hip, knee, ankle, heel, toe; };
inline constexpr FootJoints kFeet[2] = {{J::LeftHip, J::LeftKnee, J::LeftAnkle, J::LeftHeel, J::LeftToe},
                                       {J::RightHip, J::RightKnee, J::RightAnkle, J::RightHeel, J::RightToe}};
inline bool has(const CaptureFrame& f, J j, float c) { return f.confidence[size_t(j)] >= c; }
// Lowest point of a foot along `up` and its offset below the ankle (heel / toe if present, else ankle - ankleHeight).
inline std::optional<float> footLow(const CaptureFrame& f, int s, float3 up, const ContactSettings& cs) {
    const FootJoints& F = kFeet[s];
    std::optional<float> h;
    for (J j : {F.heel, F.toe}) if (has(f, j, cs.minConfidence)) { const float v = render::dot(f.position[size_t(j)], up); h = h ? std::min(*h, v) : v; }
    if (!h && has(f, F.ankle, cs.minConfidence)) h = render::dot(f.position[size_t(F.ankle)], up) - cs.ankleHeight;
    return h;
}
inline float3 footPoint(const CaptureFrame& f, int s) { return f.position[size_t(kFeet[s].ankle)]; }
inline quat fromTo(float3 a, float3 b) {
    a = render::normalize(a); b = render::normalize(b);
    const float d = render::dot(a, b);
    if (d > 0.999999f) return {};
    if (d < -0.999999f) return quat::axisAngle(std::abs(a.x) < 0.9f ? render::cross(a, {1, 0, 0}) : render::cross(a, {0, 1, 0}), 3.14159265f);
    const float3 c = render::cross(a, b);
    return render::qnormalize(quat{c.x, c.y, c.z, 1.f + d});
}
} // namespace foot_detail

// Plane through the lowest foot point of each frame, refit three times without points more than 3 cm above it.
inline GroundPlane fitGround(const CaptureTrack& t, const ContactSettings& cs = {}) {
    using namespace foot_detail;
    std::vector<float3> pts;
    for (const auto& f : t.frames) {
        std::optional<float3> best; float bestH = 0;
        for (int s = 0; s < 2; ++s) {
            const FootJoints& F = kFeet[s];
            for (J j : {F.heel, F.toe, F.ankle}) {
                if (!has(f, j, cs.minConfidence)) continue;
                float3 p = f.position[size_t(j)];
                if (j == F.ankle && (has(f, F.heel, cs.minConfidence) || has(f, F.toe, cs.minConfidence))) continue;
                if (j == F.ankle) p.y -= cs.ankleHeight;
                if (!best || p.y < bestH) { best = p; bestH = p.y; }
            }
        }
        if (best) pts.push_back(*best);
    }
    GroundPlane g;
    if (pts.size() < 3) return g;
    std::vector<uint8_t> use(pts.size(), 1);
    double a = 0, b = 0, c = 0;
    for (int iter = 0; iter < 4; ++iter) {
        // Least squares y = a x + b z + c (normal equations, 3x3).
        double m[3][3] = {}, r[3] = {};
        int n = 0;
        for (size_t i = 0; i < pts.size(); ++i) {
            if (!use[i]) continue;
            const double v[3] = {pts[i].x, pts[i].z, 1};
            for (int p = 0; p < 3; ++p) { for (int q = 0; q < 3; ++q) m[p][q] += v[p] * v[q]; r[p] += v[p] * pts[i].y; }
            ++n;
        }
        if (n < 3) break;
        // Regularise the slopes (a straight walk gives no information across the path).
        m[0][0] += 1e-3 * n; m[1][1] += 1e-3 * n;
        auto det = [](double x[3][3]) { return x[0][0] * (x[1][1] * x[2][2] - x[1][2] * x[2][1]) - x[0][1] * (x[1][0] * x[2][2] - x[1][2] * x[2][0]) + x[0][2] * (x[1][0] * x[2][1] - x[1][1] * x[2][0]); };
        const double d = det(m);
        if (std::abs(d) < 1e-12) break;
        double s[3];
        for (int k = 0; k < 3; ++k) { double mm[3][3]; for (int p = 0; p < 3; ++p) for (int q = 0; q < 3; ++q) mm[p][q] = q == k ? r[p] : m[p][q]; s[k] = det(mm) / d; }
        a = s[0]; b = s[1]; c = s[2];
        g.inliers = 0;
        for (size_t i = 0; i < pts.size(); ++i) {
            const double res = pts[i].y - (a * pts[i].x + b * pts[i].z + c);
            use[i] = res < 0.03 ? 1 : 0;
            g.inliers += use[i];
        }
    }
    const float3 nrm = render::normalize(float3{float(-a), 1.f, float(-b)});
    g.normal = nrm;
    g.height = float(c) * nrm.y;   // the point (0, c, 0) lies on the plane
    g.ok = true;
    return g;
}

// Rotates the track so the ground normal becomes +Y and moves it so the ground is at Y = 0.
inline void alignToGround(CaptureTrack& t, const GroundPlane& g) {
    if (!g.ok) return;
    const quat q = foot_detail::fromTo(g.normal, {0, 1, 0});
    const float3 onPlane = g.normal * g.height;
    for (auto& f : t.frames)
        for (auto& p : f.position) p = q.rotate(p - onPlane);
}

namespace foot_detail {
inline float3 footVelocity(const CaptureTrack& t, size_t i, int s) {
    const size_t n = t.frames.size();
    const size_t a = i > 0 ? i - 1 : i, b = i + 1 < n ? i + 1 : i;
    if (b <= a) return {};
    float3 d = footPoint(t.frames[b], s) - footPoint(t.frames[a], s);
    d.y = 0;
    return d * (1.f / std::max(1e-6f, t.frames[b].time - t.frames[a].time));
}
// Removes gaps shorter than minFrames, then contacts shorter than minFrames.
inline void cleanRuns(std::vector<uint8_t>& out, int minFrames) {
    const size_t n = out.size();
    auto runs = [&](uint8_t value) {
        size_t i = 0;
        while (i < n) {
            if (out[i] != value) { ++i; continue; }
            size_t e = i; while (e < n && out[e] == value) ++e;
            const bool interior = i > 0 && e < n;
            if (int(e - i) < minFrames && (value == 1 || interior)) for (size_t k = i; k < e; ++k) out[k] = uint8_t(1 - value);
            i = e;
        }
    };
    runs(0);
    runs(1);
}
} // namespace foot_detail

// Contacts on a ground-aligned track (ground Y = 0). Speeds are horizontal, from central differences.
inline FootContacts detectContacts(const CaptureTrack& t, const ContactSettings& cs = {}) {
    using namespace foot_detail;
    FootContacts c;
    const size_t n = t.frames.size();
    c.left.assign(n, 0); c.right.assign(n, 0);
    for (int s = 0; s < 2; ++s) {
        auto& out = c.side(s);
        bool on = false;
        for (size_t i = 0; i < n; ++i) {
            const auto& f = t.frames[i];
            const auto h = footLow(f, s, {0, 1, 0}, cs);
            if (!h || !has(f, kFeet[s].ankle, cs.minConfidence)) { on = false; continue; }
            const float v = render::length(footVelocity(t, i, s));
            if (on) on = !(*h > cs.heightOff || v > cs.speedOff);
            else on = *h < cs.heightOn && v < cs.speedOn;
            out[i] = on ? 1 : 0;
        }
        cleanRuns(out, cs.minFrames);
    }
    return c;
}

// Contacts of a hip-centred track, where foot speeds are relative to the moving pelvis. The lower foot is planted
// when it is near the ground; the other foot too when it is near the ground and moves with the planted one (both
// planted feet share the pelvis' reverse velocity). Running flight (both feet high) gives no contact.
inline FootContacts detectContactsHipCentred(const CaptureTrack& t, const ContactSettings& cs = {}) {
    using namespace foot_detail;
    FootContacts c;
    const size_t n = t.frames.size();
    c.left.assign(n, 0); c.right.assign(n, 0);
    for (size_t i = 0; i < n; ++i) {
        const auto& f = t.frames[i];
        const auto h0 = footLow(f, 0, {0, 1, 0}, cs), h1 = footLow(f, 1, {0, 1, 0}, cs);
        if (!h0 && !h1) continue;
        const int low = !h1 || (h0 && *h0 <= *h1) ? 0 : 1, other = 1 - low;
        const float hl = low ? *h1 : *h0;
        if (hl > cs.heightOff) continue;
        c.side(low)[i] = 1;
        const auto ho = other ? h1 : h0;
        if (ho && *ho < cs.heightOn &&
            render::length(footVelocity(t, i, other) - footVelocity(t, i, low)) < cs.speedOn)
            c.side(other)[i] = 1;
    }
    cleanRuns(c.left, cs.minFrames);
    cleanRuns(c.right, cs.minFrames);
    return c;
}

// Hip-centred tracks: integrates the body offset so planted feet stay in place. Flight keeps the last velocity.
inline void reconstructRoot(CaptureTrack& t, const FootContacts& c) {
    using namespace foot_detail;
    const size_t n = t.frames.size();
    if (n < 2) return;
    std::vector<float3> offset(n, float3{});
    float3 vel{};
    for (size_t i = 1; i < n; ++i) {
        float3 sum{}; int k = 0;
        for (int s = 0; s < 2; ++s) {
            if (!c.side(s)[i] || !c.side(s)[i - 1]) continue;
            float3 d = footPoint(t.frames[i - 1], s) - footPoint(t.frames[i], s);
            d.y = 0;
            sum += d; ++k;
        }
        const float dt = std::max(1e-6f, t.frames[i].time - t.frames[i - 1].time);
        float3 step;
        if (k) { step = sum * (1.f / float(k)); vel = step * (1.f / dt); }
        else step = vel * dt;
        offset[i] = offset[i - 1] + step;
    }
    for (size_t i = 0; i < n; ++i) for (auto& p : t.frames[i].position) p += offset[i];
}

inline float footSlide(const CaptureTrack& t, const FootContacts& c) {
    using namespace foot_detail;
    double sum = 0; size_t k = 0;
    for (int s = 0; s < 2; ++s)
        for (size_t i = 1; i < t.frames.size(); ++i) {
            if (!c.side(s)[i] || !c.side(s)[i - 1]) continue;
            float3 d = footPoint(t.frames[i], s) - footPoint(t.frames[i - 1], s); d.y = 0;
            sum += double(render::length(d) / std::max(1e-6f, t.frames[i].time - t.frames[i - 1].time)); ++k;
        }
    return k ? float(sum / double(k)) : 0.f;
}

// Two-bone IK in capture space: moves the knee so hip→knee→ankle reaches `target` with the original lengths.
inline void captureTwoBoneIK(float3 hip, float3& knee, float3& ankle, float3 target) {
    const float l1 = render::length(knee - hip), l2 = render::length(ankle - knee);
    float3 toT = target - hip;
    float d = render::length(toT);
    if (d < 1e-6f || l1 < 1e-6f || l2 < 1e-6f) return;
    const float maxD = (l1 + l2) * 0.9999f, minD = std::abs(l1 - l2) * 1.0001f;
    d = std::clamp(d, minD, maxD);
    const float3 dir = render::normalize(toT);
    float3 pole = (knee - hip) - dir * render::dot(knee - hip, dir);
    if (render::length(pole) < 1e-6f) pole = render::cross(dir, {1, 0, 0});
    pole = render::normalize(pole);
    const float a = (l1 * l1 - l2 * l2 + d * d) / (2 * d);
    const float hgt = std::sqrt(std::max(0.f, l1 * l1 - a * a));
    knee = hip + dir * a + pole * hgt;
    ankle = hip + dir * d;
}

// Per-frame lock target and weight of one foot: the mean ankle position of each contact, eased in before and out
// after it (smoothstep over blendSeconds). Sequential over contact runs; the per-frame lock below is the GPU twin.
inline void footLockTargets(const CaptureTrack& t, const FootContacts& c, int s, const ContactSettings& cs,
                            std::vector<float3>& target, std::vector<float>& w) {
    using namespace foot_detail;
    const size_t n = t.frames.size();
    const auto& on = c.side(s);
    target.assign(n, float3{});
    w.assign(n, 0.f);
    size_t i = 0;
    while (i < n) {
        if (!on[i]) { ++i; continue; }
        size_t e = i; while (e < n && on[e]) ++e;
        float3 mean{};
        for (size_t k = i; k < e; ++k) mean += footPoint(t.frames[k], s);
        mean = mean * (1.f / float(e - i));
        const float tStart = t.frames[i].time, tEnd = t.frames[e - 1].time;
        // ease in before / out after the contact
        for (size_t k = 0; k < n; ++k) {
            const float tk = t.frames[k].time;
            float wk = 0;
            if (k >= i && k < e) wk = 1;
            else if (tk < tStart && tStart - tk < cs.blendSeconds) wk = 1 - (tStart - tk) / cs.blendSeconds;
            else if (tk > tEnd && tk - tEnd < cs.blendSeconds) wk = 1 - (tk - tEnd) / cs.blendSeconds;
            wk = wk * wk * (3 - 2 * wk);
            if (wk > w[k]) { w[k] = wk; target[k] = mean; }
        }
        i = e;
    }
}

// Locks one foot of one frame: pulls the ankle toward `target` by `w`, keeps the foot above the ground and re-solves
// the knee (two-bone IK); heel and toe follow the ankle. Per frame and foot independent (GPU twin kernel).
inline void lockFootFrame(CaptureFrame& f, int s, float3 target, float w, const ContactSettings& cs) {
    using namespace foot_detail;
    const FootJoints& F = kFeet[s];
    if (!has(f, F.hip, cs.minConfidence) || !has(f, F.knee, cs.minConfidence) || !has(f, F.ankle, cs.minConfidence)) return;
    const float3 ankle0 = f.position[size_t(F.ankle)];
    float3 goal = ankle0;
    if (w > 0) goal = ankle0 + (target - ankle0) * w;
    // keep the foot above ground
    if (auto low = footLow(f, s, {0, 1, 0}, cs)) {
        const float lowAfter = *low + (goal.y - ankle0.y);
        if (lowAfter < 0) goal.y -= lowAfter;
    }
    if (render::length(goal - ankle0) < 1e-7f) return;
    float3 knee = f.position[size_t(F.knee)], ankle = ankle0;
    captureTwoBoneIK(f.position[size_t(F.hip)], knee, ankle, goal);
    const float3 shift = ankle - ankle0;
    f.position[size_t(F.knee)] = knee;
    f.position[size_t(F.ankle)] = ankle;
    for (J j : {F.heel, F.toe}) if (has(f, j, cs.minConfidence)) f.position[size_t(j)] += shift;
}

// Pins planted feet (eased) and keeps every foot point above the ground. Track must be ground-aligned.
inline void lockFeet(CaptureTrack& t, const FootContacts& c, const ContactSettings& cs = {}) {
    std::vector<float3> target;
    std::vector<float> w;
    for (int s = 0; s < 2; ++s) {
        footLockTargets(t, c, s, cs, target, w);
        for (size_t k = 0; k < t.frames.size(); ++k) lockFootFrame(t.frames[k], s, target[k], w[k], cs);
    }
}

struct FootSettings {
    ContactSettings contacts{};
    bool alignGround = true;
    bool hipCentred = false;         // estimator reports joints relative to the pelvis (no global translation)
    bool lock = true;
};

// Ground → contacts → (root) → contacts again on the moving track → foot lock.
inline FootReport processFeet(CaptureTrack& t, const FootSettings& s = {}) {
    FootReport r;
    if (t.space != CaptureSpace::World || t.frames.size() < 3) return r;
    r.ground = fitGround(t, s.contacts);
    if (s.alignGround) alignToGround(t, r.ground);
    r.contacts = detectContacts(t, s.contacts);
    if (s.hipCentred) {
        // Hip-centred: speeds are relative to the pelvis; contacts from the lower foot first, then refined on the
        // moving track.
        r.contacts = detectContactsHipCentred(t, s.contacts);
        reconstructRoot(t, r.contacts);
        r.contacts = detectContacts(t, s.contacts);
    }
    r.slideBefore = footSlide(t, r.contacts);
    r.slideAfter = r.slideBefore;
    if (s.lock) {
        // Lock, but never make the track slide more than before (a hip-centred root already plants the feet; knee
        // reach limits can then pull a locked foot): keep the unlocked frames in that case.
        std::vector<CaptureFrame> unlocked = t.frames;
        lockFeet(t, r.contacts, s.contacts);
        r.slideAfter = footSlide(t, r.contacts);
        if (r.slideAfter > r.slideBefore + 1e-4f) { t.frames = std::move(unlocked); r.slideAfter = r.slideBefore; r.lockReverted = true; }
    }
    for (int side = 0; side < 2; ++side) {
        const auto& v = r.contacts.side(side);
        for (size_t i = 0; i < v.size(); ++i) if (v[i] && (i == 0 || !v[i - 1])) ++r.contactSegments;
    }
    for (const auto& f : t.frames)
        for (int side = 0; side < 2; ++side)
            if (auto low = foot_detail::footLow(f, side, {0, 1, 0}, s.contacts)) r.penetrationAfter = std::max(r.penetrationAfter, -*low);
    return r;
}

} // namespace aiverse::animation::capture
