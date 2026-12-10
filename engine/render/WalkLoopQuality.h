#pragma once

// MotionWeave: objective quality of a looping, root-motion walk clip (any rig, any source).
//
// Measures what a viewer sees when a host plays the clip in a loop and carries the root travel itself
// (constant pace along a straight line, stride per loop):
//  * Seam: the pose gap (C0) and the velocity jump (C1) of every animated node at the loop point, the
//    velocity jump compared with the same node's step-to-step variation inside the loop (a jump within
//    that natural variation is invisible; a jump several times larger reads as a hitch every loop).
//  * Stance slip per leg: horizontal ankle speed while the leg's stance weight says "planted", the drift
//    of the ankle within one plant, and ground skating of the foot's contact points (heel and toe, or the
//    ball joint when the rig has one): any contact point within `contactHeight` of the floor that moves.
// Pure function of the clip: no state, no allocation outside the call. Units are model units (and
// model units per second); the caller converts.
#include "Animation.h"
#include "BvhWalkCycle.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace aiverse::render {

struct WalkLoopQualityOptions {
    float contactHeight = -1;        // model units above a contact's ground level that count as touching (<0: 0.5 % of the leg)
    float floorY = 1e30f;            // bind height of the virtual heel / toe points (1e30: the model's lowest bound
                                     // when it lies below the ankles, else the lowest bind ankle)
    float plantedWeight = 0.5f;      // stance weight at or above which the leg counts as planted
    // Toe contact per leg (point `toeLocal` in node `toeNode`'s space, e.g. BvhWalkCycle::toeNode/toeLocal);
    // -1: the leg's ball joint, else a virtual toe a quarter leg length ahead of the ankle on the floor.
    std::array<int, 2> toeNode{-1, -1};
    std::array<float3, 2> toeLocal{};
};

struct WalkLegQuality {
    int plants = 0;                  // planted intervals per loop
    float plantedFraction = 0;       // share of keys planted
    float plantedSpeedMean = 0, plantedSpeedMax = 0;   // horizontal ankle speed while planted (units / s)
    float plantedDrift = 0;          // largest horizontal ankle distance from its plant-onset position (units)
    float skateDistance = 0;         // horizontal travel of contact points while on the ground, per loop (units)
    float skateHeel = 0, skateToe = 0;   // the same split by contact point
    float penetration = 0;           // deepest contact point below its ground level (units): a foot sinking into the floor
    float penetrationHeel = 0, penetrationToe = 0;
    float swingClearance = 0;        // lowest contact point height above ground while the leg is not planted (units)
    float skateSpeedMax = 0;         // fastest grounded contact point (units / s)
};

struct WalkLoopQuality {
    int keys = 0;                    // keys per loop (N); key spacing = keyTime
    float keyTime = 0;
    float3 stride{};                 // root travel per loop (model space)
    float seamGap = 0;               // max |P(duration) - P(0) - stride| over nodes (units)
    float seamJump = 0;              // largest velocity jump at the seam (units / s)
    int seamJumpNode = -1;
    float seamRatio = 0;             // largest (seam jump / p99 of the node's interior jumps)
    int seamRatioNode = -1;
    float seamAngularJump = 0;       // largest local angular-velocity jump of a rotation channel at the seam (rad / s)
    float seamAngularRatio = 0;      // and the largest ratio to the channel's interior p99
    int seamAngularNode = -1;
    std::array<WalkLegQuality, 2> legs;
};

namespace walkquality_detail {
inline float percentile(std::vector<float> v, float p) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    const float at = std::clamp(p, 0.f, 1.f) * float(v.size() - 1);
    const size_t i = size_t(at);
    const float f = at - float(i);
    return i + 1 < v.size() ? v[i] + (v[i + 1] - v[i]) * f : v[i];
}
inline float3 horizontal(float3 v) { v.y = 0; return v; }
// Rotation vector of q (axis * angle), shortest arc.
inline float3 rotationVector(quat q) {
    if (q.w < 0) q = {-q.x, -q.y, -q.z, -q.w};
    const float s = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
    if (s < 1e-8f) return {q.x * 2.f, q.y * 2.f, q.z * 2.f};
    const float angle = 2.f * std::atan2(s, q.w);
    return float3{q.x, q.y, q.z} * (angle / s);
}
} // namespace walkquality_detail

// `stance`/`keyTime`: per-key planted weights as produced by retargetBvhWalkCycle (BvhWalkCycle::stance);
// empty stance arrays skip the planted metrics (skating is still measured).
inline WalkLoopQuality measureWalkLoop(const Model& model, const AnimClip& clip, const std::array<BvhWalkLeg, 2>& legs,
                                       const std::array<std::vector<float>, 2>& stance, float keyTime,
                                       const WalkLoopQualityOptions& options = {}) {
    using namespace walkquality_detail;
    WalkLoopQuality q;
    const size_t nodeCount = model.nodes.size();
    const auto valid = [&](int n) { return n >= 0 && size_t(n) < nodeCount; };
    if (!(clip.duration > 0) || !(keyTime > 0)) return q;
    const int N = std::max(2, int(std::lround(clip.duration / keyTime)));
    const float dt = clip.duration / float(N);
    q.keys = N; q.keyTime = dt;

    Pose bind; bindPose(model, bind);
    // Per key (0..N) node positions and local rotations.
    std::vector<std::vector<float3>> P(size_t(N + 1), std::vector<float3>(nodeCount));
    std::vector<std::vector<quat>> R(size_t(N + 1), std::vector<quat>(nodeCount));
    std::vector<std::vector<mat4>> W(size_t(N + 1));
    for (int k = 0; k <= N; ++k) {
        const float t = k == N ? clip.duration : float(k) * dt;
        Pose p = bind; sampleClip(clip, t, p);
        worldMatrices(model, p, W[size_t(k)]);
        for (size_t n = 0; n < nodeCount; ++n) { P[size_t(k)][n] = W[size_t(k)][n].transformPoint({}); R[size_t(k)][n] = p[n].r; }
    }
    // Root travel per loop: the displacement of the whole pose between the end and the start (the root
    // channel's travel; nodes without travel give zero).
    {
        float3 best{}; float bestLen = -1;
        for (const auto& c : clip.channels)
            if (c.path == AnimChannel::Translation && valid(c.node)) {
                const float3 d = P[size_t(N)][size_t(c.node)] - P[0][size_t(c.node)];
                const int parent = model.nodes[size_t(c.node)].parent;
                if (parent >= 0 && model.nodes[size_t(parent)].parent >= 0) continue;   // top-level travel only
                if (length(horizontal(d)) > bestLen) { bestLen = length(horizontal(d)); best = horizontal(d); }
            }
        q.stride = best;
    }
    std::vector<char> animated(nodeCount, 0), rotated(nodeCount, 0);
    for (const auto& c : clip.channels) if (valid(c.node)) { animated[size_t(c.node)] = 1; if (c.path == AnimChannel::Rotation) rotated[size_t(c.node)] = 1; }
    // Everything below an animated node moves with it.
    for (size_t n = 0; n < nodeCount; ++n)
        for (int p = model.nodes[n].parent; p >= 0 && !animated[n]; p = model.nodes[size_t(p)].parent)
            if (animated[size_t(p)]) animated[n] = 1;

    // Seam. Positions unwrap by one stride per loop: key N+1 is key 1 of the next loop.
    float legLength = 0;
    for (const auto& leg : legs)
        if (valid(leg.hip) && valid(leg.knee) && valid(leg.ankle))
            legLength = std::max(legLength, length(P[0][size_t(leg.hip)] - P[0][size_t(leg.knee)]) +
                                             length(P[0][size_t(leg.knee)] - P[0][size_t(leg.ankle)]));
    const float speedFloor = 1e-3f * std::max(legLength, 1e-3f) / dt;   // ignore ratios of nodes that barely move
    for (size_t n = 0; n < nodeCount; ++n) {
        if (!animated[n]) continue;
        q.seamGap = std::max(q.seamGap, length(P[size_t(N)][n] - (P[0][n] + q.stride)));
        const auto vel = [&](int k) {   // velocity from key k to k+1, k in 0..N (k = N wraps to the next loop)
            if (k < N) return (P[size_t(k + 1)][n] - P[size_t(k)][n]) * (1.f / dt);
            return (P[1][n] + q.stride - P[size_t(N)][n]) * (1.f / dt);
        };
        std::vector<float> interior;
        for (int k = 1; k < N; ++k) interior.push_back(length(vel(k) - vel(k - 1)));
        const float jump = length(vel(N) - vel(N - 1));
        const float p99 = std::max(percentile(interior, 0.99f), speedFloor);
        if (jump > q.seamJump) { q.seamJump = jump; q.seamJumpNode = int(n); }
        if (jump / p99 > q.seamRatio) { q.seamRatio = jump / p99; q.seamRatioNode = int(n); }
        if (rotated[n]) {
            const auto omega = [&](int k) {   // local angular velocity from key k to k+1 (k = N wraps)
                const quat a = R[size_t(k)][n], b = k < N ? R[size_t(k + 1)][n] : R[1][n];
                return rotationVector(qnormalize(quat{-a.x, -a.y, -a.z, a.w} * b)) * (1.f / dt);
            };
            std::vector<float> ai;
            for (int k = 1; k < N; ++k) ai.push_back(length(omega(k) - omega(k - 1)));
            const float aj = length(omega(N) - omega(N - 1));
            const float ap99 = std::max(percentile(ai, 0.99f), 1e-3f / dt);
            q.seamAngularJump = std::max(q.seamAngularJump, aj);
            if (aj / ap99 > q.seamAngularRatio) { q.seamAngularRatio = aj / ap99; q.seamAngularNode = int(n); }
        }
    }

    // Stance slip and ground skating.
    std::vector<mat4> bindWorld; worldMatrices(model, bind, bindWorld);
    float3 forward = length(q.stride) > 1e-6f ? normalize(q.stride) : float3{0, 0, 1};
    float floorY = options.floorY;
    if (floorY > 1e29f) {
        floorY = 1e30f;
        for (const auto& leg : legs) if (valid(leg.ankle)) floorY = std::min(floorY, bindWorld[size_t(leg.ankle)].transformPoint({}).y);
        if (floorY > 1e29f) floorY = 0;
        // The sole is below the ankle: a virtual heel at ankle height would dip under its foot-flat level at
        // every heel strike (the foot is toe-up) and read as penetration / skating.
        if (model.boundsMax.y > model.boundsMin.y && model.boundsMin.y < floorY) floorY = model.boundsMin.y;
    }
    const float contactHeight = options.contactHeight >= 0 ? options.contactHeight : 0.005f * std::max(legLength, 1e-3f);
    for (int side = 0; side < 2; ++side) {
        const BvhWalkLeg& leg = legs[size_t(side)];
        WalkLegQuality& lq = q.legs[size_t(side)];
        if (!valid(leg.ankle)) continue;
        const mat4 ankleBindInv = bindWorld[size_t(leg.ankle)].inverse();
        const float3 ankleBind = bindWorld[size_t(leg.ankle)].transformPoint({});
        // Contact points rigid with the foot: a virtual heel behind the ankle and the toe (given point, ball
        // joint, or a virtual toe). The ground level of each is its median height while the foot is flat
        // (ankle stance weight >= 0.99: heel and toe both on the floor), else its lowest height in the loop;
        // a point counts as touching within `contactHeight` above it. Below it the foot sinks into the floor.
        const auto& wStance = stance[size_t(side)];
        struct Contact { int node; float3 local; float bindY; };
        std::vector<Contact> contacts;
        const auto add = [&](int node, float3 local) {
            std::vector<float> flat; float low = 1e30f;
            for (int k = 0; k < N; ++k) {
                const float y = W[size_t(k)][size_t(node)].transformPoint(local).y;
                low = std::min(low, y);
                if (wStance.size() > size_t(k) && wStance[size_t(k)] >= 0.99f) flat.push_back(y);
            }
            contacts.push_back({node, local, flat.size() >= 3 ? percentile(flat, 0.5f) : low});
        };
        const float footReach = 0.25f * std::max(legLength, 1e-3f);
        {
            float3 heel = ankleBind - forward * (0.05f * std::max(legLength, 1e-3f)); heel.y = floorY;
            add(leg.ankle, ankleBindInv.transformPoint(heel));
            if (valid(options.toeNode[size_t(side)])) add(options.toeNode[size_t(side)], options.toeLocal[size_t(side)]);
            else if (valid(leg.ball)) add(leg.ball, float3{});
            else { float3 toe = ankleBind + forward * footReach; toe.y = floorY; add(leg.ankle, ankleBindInv.transformPoint(toe)); }
        }
        const auto& w = wStance;
        lq.swingClearance = 1e30f;
        const bool haveStance = w.size() >= size_t(N + 1);
        int planted = 0; float sum = 0; int count = 0;
        float3 onset{}; bool in = false;
        const auto ankleAt = [&](int k) { return P[size_t(k)][size_t(leg.ankle)]; };
        // Walk 2 loops so a plant that crosses the seam is measured whole; count only keys of one loop.
        for (int u = 0; u < 2 * N; ++u) {
            const int k = u % N;
            const float3 shift = q.stride * float(u / N);
            const float3 a0 = ankleAt(k) + shift, a1 = ankleAt(k + 1) + shift;   // key k+1 <= N, same loop
            const bool measure = u >= N / 2 && u < N / 2 + N;   // one full loop, starting mid-loop
            if (haveStance) {
                const bool on = w[size_t(k)] >= options.plantedWeight;
                if (on && !in) { onset = a0; in = true; if (measure) ++lq.plants; }
                if (!on) in = false;
                if (on && measure) {
                    const float speed = length(horizontal(a1 - a0)) / dt;
                    ++planted; sum += speed; ++count;
                    lq.plantedSpeedMax = std::max(lq.plantedSpeedMax, speed);
                    lq.plantedDrift = std::max(lq.plantedDrift, length(horizontal(a0 - onset)));
                }
            }
            if (measure)
                for (size_t ci = 0; ci < contacts.size(); ++ci) {
                    const Contact& c = contacts[ci];
                    const float3 c0 = W[size_t(k)][size_t(c.node)].transformPoint(c.local) + shift;
                    const float3 c1 = W[size_t(k + 1)][size_t(c.node)].transformPoint(c.local) + shift;
                    lq.penetration = std::max(lq.penetration, c.bindY - c0.y);
                    float& pen = ci == 0 ? lq.penetrationHeel : lq.penetrationToe;
                    pen = std::max(pen, c.bindY - c0.y);
                    if (haveStance && w[size_t(k)] < options.plantedWeight) lq.swingClearance = std::min(lq.swingClearance, c0.y - c.bindY);
                    if (std::max(c0.y, c1.y) - c.bindY > contactHeight) continue;
                    const float d = length(horizontal(c1 - c0));
                    lq.skateDistance += d;
                    (ci == 0 ? lq.skateHeel : lq.skateToe) += d;
                    lq.skateSpeedMax = std::max(lq.skateSpeedMax, d / dt);
                }
        }
        if (lq.swingClearance > 1e29f) lq.swingClearance = 0;
        lq.plantedFraction = float(planted) / float(N);
        lq.plantedSpeedMean = count ? sum / float(count) : 0.f;
    }
    return q;
}

} // namespace aiverse::render
