#pragma once

// MotionWeave: a looping, root-motion walk cycle retargeted from a captured BVH walk.
//
// Generic (any humanoid target, any BVH with a rest/T-pose frame): the caller names the bones.
//  * Rest alignment: every mapped target bone is first turned so that its bind direction (towards its
//    "aim" bone, plus an optional left/right side vector) matches the source rest pose (BVH frame 0,
//    the T-pose of MotionBuilder-style conversions such as the CMU set). An A-pose target therefore
//    receives T-pose-relative arm motion correctly instead of raised arms.
//  * Motion: target world rotation = sourceWorld(f) * sourceRest^-1 * alignment * targetBind, turned
//    about the vertical so that the clip travels along the target's forward axis.
//  * Cycle: the most similar pair of frames `cycles` gait cycles apart (legs, arms, hip height) delimits
//    the loop; the remaining joint mismatch is distributed over the loop so the last key equals the first.
//    Several captured cycles per loop keep the natural step-to-step variation (one cycle repeated reads
//    as mechanical).
//  * Root motion: the root node travels in a straight line at the cycle's mean speed (strideLength per
//    cycle), the residual (sway, surge, bob) stays on the pelvis, so a host that moves the character
//    at strideLength / duration keeps the captured stance feet where they were planted.
//  * Ground: per frame the lowest contact joint (ankles / balls) is put back at its bind height.
//  * Stance lock: while a source foot is planted (slow and low), the target ankle is held at one
//    position with two-bone IK (smoothly blended in and out), removing the remaining slide caused by
//    proportion differences between the performer and the target. The per-key stance weights are kept
//    in the result (BvhWalkCycle::stance) so a host that turns or slows the root at run time can hold
//    the planted feet in world space with the same two-bone IK.
//  * Toe pivot: a foot is on the ground longer than its ankle is still. After heel-off the foot rolls
//    over the ball (the source toe joint stays planted while the ankle rises and moves on); the ankle
//    lock alone lets go there and the target toe skates by the proportion difference. The source toe
//    joint gets its own stance weights; while it is planted the target toe point (the rig's ball joint,
//    or the source toe offset carried rigidly by the target ankle) is held where it was when the ankle
//    was locked, and the ankle IK target follows the foot's rotation about it (heel-off, push-off).
#include "Animation.h"
#include "BvhWalkRetarget.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

namespace aiverse::render {

struct BvhRetargetBone {
    std::string source;              // BVH joint name
    int target = -1;                 // target node
    std::string sourceAim;           // BVH joint the bone points at (empty: inherit parent's alignment)
    int targetAim = -1;
    std::string sourceSideL, sourceSideR;   // optional lateral pair (pelvis, chest): twist alignment
    int targetSideL = -1, targetSideR = -1;
};

struct BvhWalkLeg { int hip = -1, knee = -1, ankle = -1, ball = -1; std::string sourceAnkle, sourceBall; };

struct BvhWalkCycleOptions {
    float minCycleSeconds = 0.8f, maxCycleSeconds = 1.6f;   // one gait cycle (two steps)
    int cycles = 1;                  // gait cycles per loop (1..4); throws if the capture is too short
    bool lockStanceFeet = true;
    bool lockToes = true;            // toe pivot after heel-off (needs BvhWalkLeg::sourceBall); false = ankle only
    // Heel on the floor: a heel point on the sole (model bounds minimum) just behind each ankle joins the ground
    // pass, so a toe-up foot at heel strike does not sink into the floor (rigs have no heel joint).
    bool groundHeels = true;
    // Seam: the loop end cross-fades over this time into the capture frames before the loop start, so
    // velocities match at the loop point (needs that much capture before the start; 0 = linear closure only).
    float loopBlendSeconds = 0.25f;
    // Posture levelling (optional, -1 = off). A capture's rest/T-pose frame rarely matches the
    // performer's neutral head and trunk carriage: deltas from it can leave the target leaning or
    // looking up. The cycle-mean forward lean of `trunkTop` (measured on its up axis, relative to the
    // target bind) is set to `trunkLeanDegrees` by a constant world-space tilt at `trunkBase`; then the
    // cycle-mean pitch of `head` (its bind forward) is set to `gazePitchDegrees` at `neckBase`.
    // Per-frame motion (bob, nod, sway) is kept.
    int trunkBase = -1, trunkTop = -1, neckBase = -1, head = -1;
    // Bones whose cycle-mean rotation (relative to the target bind) is removed, keeping only their
    // motion: shoulders (clavicles) of a T-pose capture are raised in the rest frame and would sit
    // depressed on an A-pose target. Mapped children keep their world rotation (arms hang as captured).
    std::vector<int> meanRelative;
    float trunkLeanDegrees = 3.f, gazePitchDegrees = 0.f;
    float stanceSpeed = 0.35f;       // source ankle speed below this (target leg lengths / s) = planted
    float stanceWindowSeconds = 0.025f;   // velocity / smoothing window of the stance detection
    // Baked lock strength = min(1, stance weight / lockFullAt): a key that counts as planted (weight >= 0.5)
    // is held fully; only the ramps below it blend (1 = lock strength equals the weight, the old behaviour).
    float lockFullAt = 0.5f;
    std::string name = "mocap_walk";
};

struct BvhWalkCycle {
    AnimClip clip;                   // looping, root travel along the target forward axis
    float strideLength = 0;          // root travel per cycle, model units
    float speed = 0;                 // strideLength / clip.duration
    int firstFrame = 0, lastFrame = 0;
    float loopMismatch = 0;          // pose distance closed by the loop correction (radians, summed)
    float maxStanceSlide = 0;        // largest planted-ankle drift left after locking, model units
    float trunkLeanCorrection = 0, gazeCorrection = 0;   // degrees applied by posture levelling
    float gazePitchMin = 0, gazePitchMax = 0;            // head pitch over the cycle after levelling, degrees
    int mappedBones = 0;
    int cycles = 1;                  // gait cycles in the loop
    int seamBlendKeys = 0;           // keys cross-faded into the pre-loop capture at the seam (0: none)
    float keyTime = 0;               // key spacing (seconds): key k is at k * keyTime
    // Planted weight per key (0..1) of legs[0] / legs[1], keys 0..N (the last equals the first).
    std::array<std::vector<float>, 2> stance;
    // Toe contact per leg: planted weight per key (empty without a source toe joint) and the toe point,
    // `toeLocal` in the space of node `toeNode` (the rig's ball joint, or the ankle carrying the source
    // toe offset). The same point the toe pivot holds; hosts and measurements use it as the toe contact.
    std::array<std::vector<float>, 2> toeStance;
    std::array<int, 2> toeNode{-1, -1};
    std::array<float3, 2> toeLocal{};
};

// Stance weight of one leg at clip time t (cyclic, linear between keys k * keyTime); 0 without data.
inline float bvhWalkStanceAt(const std::array<std::vector<float>, 2>& stance, float keyTime, float duration, int leg, float t) {
    const auto& w = stance[size_t(leg & 1)];
    if (w.size() < 2 || !(keyTime > 0) || !(duration > 0) || !std::isfinite(t)) return 0;
    t = std::fmod(t, duration); if (t < 0) t += duration;
    const float f = t / keyTime;
    const size_t k = std::min(size_t(f), w.size() - 2);
    const float a = std::clamp(f - float(k), 0.f, 1.f);
    return w[k] + (w[k + 1] - w[k]) * a;
}
inline float bvhWalkStanceAt(const BvhWalkCycle& cycle, int leg, float t) {
    return bvhWalkStanceAt(cycle.stance, cycle.keyTime, cycle.clip.duration, leg, t);
}

namespace bvhcycle_detail {
inline quat inv(quat q) { return {-q.x, -q.y, -q.z, q.w}; }
inline quat arc(float3 from, float3 to) {
    from = normalize(from); to = normalize(to);
    const float d = std::clamp(dot(from, to), -1.f, 1.f);
    if (d > 0.999999f) return {};
    float3 axis = cross(from, to);
    if (length(axis) < 1e-6f) axis = std::fabs(from.x) < 0.9f ? cross(from, {1, 0, 0}) : cross(from, {0, 1, 0});
    return quat::axisAngle(axis, std::acos(d));
}
// Rotation taking frame (p, s) onto frame (p2, s2): primary exactly, secondary projected.
inline quat frameAlign(float3 p, float3 s, float3 p2, float3 s2) {
    const quat a = arc(p, p2);
    float3 sa = a.rotate(s);
    p2 = normalize(p2);
    sa = sa - p2 * dot(sa, p2); s2 = s2 - p2 * dot(s2, p2);
    if (length(sa) < 1e-6f || length(s2) < 1e-6f) return a;
    sa = normalize(sa); s2 = normalize(s2);
    const float angle = std::atan2(dot(cross(sa, s2), p2), dot(sa, s2));
    return qnormalize(quat::axisAngle(p2, angle) * a);
}
inline quat yawBetween(float3 from, float3 to) {
    from.y = 0; to.y = 0;
    if (length(from) < 1e-6f || length(to) < 1e-6f) return {};
    from = normalize(from); to = normalize(to);
    return quat::axisAngle({0, 1, 0}, std::atan2(from.z * to.x - from.x * to.z, dot(from, to)));
}
inline float angleBetween(quat a, quat b) { return 2.f * std::acos(std::clamp(std::fabs(dot(a, b)), 0.f, 1.f)); }
inline quat channelRotation(const std::string& name, float degrees) {
    const float a = degrees * 0.01745329251994329577f;
    if (name == "Xrotation") return quat::axisAngle({1, 0, 0}, a);
    if (name == "Yrotation") return quat::axisAngle({0, 1, 0}, a);
    if (name == "Zrotation") return quat::axisAngle({0, 0, 1}, a);
    return {};
}
struct SourceFrame { std::vector<quat> world; std::vector<float3> pos; };
inline SourceFrame sourceFK(const BvhMotion& m, const std::vector<float>& frame) {
    SourceFrame out;
    out.world.resize(m.joints.size()); out.pos.resize(m.joints.size());
    for (size_t j = 0; j < m.joints.size(); ++j) {
        const auto& joint = m.joints[j];
        quat local; float3 t = joint.offset;
        for (size_t c = 0; c < joint.channels.size(); ++c) {
            const std::string& name = joint.channels[c];
            const float v = frame[joint.firstChannel + c];
            if (name == "Xposition") t.x = v; else if (name == "Yposition") t.y = v; else if (name == "Zposition") t.z = v;
            else local = local * channelRotation(name, v);
        }
        local = qnormalize(local);
        if (joint.parent < 0) { out.world[j] = local; out.pos[j] = t; }
        else {
            const size_t p = size_t(joint.parent);
            out.world[j] = qnormalize(out.world[p] * local);
            out.pos[j] = out.pos[p] + out.world[p].rotate(joint.offset);
        }
    }
    return out;
}
} // namespace bvhcycle_detail

// `root`: the target node carrying root travel; `pelvis`: the bone that receives the hip translation
// (must be mapped, as the source root). legs[0] = left, legs[1] = right.
inline BvhWalkCycle retargetBvhWalkCycle(const BvhMotion& motion, const Model& model, int root, int pelvis,
                                         const std::vector<BvhRetargetBone>& bones,
                                         const std::array<BvhWalkLeg, 2>& legs,
                                         const BvhWalkCycleOptions& options = {}) {
    using namespace bvhcycle_detail;
    const size_t nodeCount = model.nodes.size();
    const auto validNode = [&](int n) { return n >= 0 && size_t(n) < nodeCount; };
    if (motion.frames.size() < 8 || !(motion.frameTime > 0)) throw std::invalid_argument("BVH walk: too few frames");
    if (!validNode(root) || !validNode(pelvis)) throw std::invalid_argument("BVH walk: missing root or pelvis");
    if (options.cycles < 1 || options.cycles > 4) throw std::invalid_argument("BVH walk: cycles must be 1..4");
    for (const auto& leg : legs)
        if (!validNode(leg.hip) || !validNode(leg.knee) || !validNode(leg.ankle) || motion.find(leg.sourceAnkle) < 0)
            throw std::invalid_argument("BVH walk: incomplete leg");
    // Mapped bones, validated; parents before children (by target hierarchy depth).
    struct Map { int source, target, sourceAim = -1, targetAim = -1, sl = -1, sr = -1, tl = -1, tr = -1; quat align; bool aligned = false; };
    std::vector<Map> maps;
    std::vector<int> mapOfNode(nodeCount, -1);
    for (const auto& b : bones) {
        const int s = motion.find(b.source);
        if (s < 0 || !validNode(b.target) || mapOfNode[size_t(b.target)] >= 0) continue;
        Map m; m.source = s; m.target = b.target;
        if (!b.sourceAim.empty() && validNode(b.targetAim)) { m.sourceAim = motion.find(b.sourceAim); m.targetAim = b.targetAim; }
        if (!b.sourceSideL.empty() && validNode(b.targetSideL) && validNode(b.targetSideR)) {
            m.sl = motion.find(b.sourceSideL); m.sr = motion.find(b.sourceSideR); m.tl = b.targetSideL; m.tr = b.targetSideR;
            if (m.sl < 0 || m.sr < 0) m.sl = m.sr = -1;
        }
        mapOfNode[size_t(b.target)] = int(maps.size());
        maps.push_back(m);
    }
    if (mapOfNode[size_t(pelvis)] < 0) throw std::invalid_argument("BVH walk: pelvis is not mapped");
    const int sourceHip = maps[size_t(mapOfNode[size_t(pelvis)])].source;

    // Target bind (rotation-only world quaternions and positions).
    Pose bind; bindPose(model, bind);
    std::vector<mat4> bindWorld; worldMatrices(model, bind, bindWorld);
    std::vector<quat> bindQ(nodeCount);
    std::vector<float3> bindP(nodeCount);
    for (size_t n = 0; n < nodeCount; ++n) { bindQ[n] = rotationOf(bindWorld[n]); bindP[n] = bindWorld[n].transformPoint({}); }
    std::vector<int> order(nodeCount);
    {
        std::vector<int> depth(nodeCount, 0);
        for (size_t n = 0; n < nodeCount; ++n) for (int p = model.nodes[n].parent; p >= 0; p = model.nodes[size_t(p)].parent) ++depth[n];
        for (size_t n = 0; n < nodeCount; ++n) order[n] = int(n);
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return depth[size_t(a)] < depth[size_t(b)]; });
    }

    // Source rest = frame 0 (T-pose); facing from the legs.
    const SourceFrame rest = sourceFK(motion, motion.frames.front());
    const float3 up{0, 1, 0};
    const auto lateralForward = [&](float3 left, float3 right) { float3 f = cross(left - right, up); f.y = 0; return length(f) > 1e-6f ? normalize(f) : float3{0, 0, 1}; };
    const auto sourceThighOf = [&](const BvhWalkLeg& leg) {
        const int knee = motion.joints[size_t(motion.find(leg.sourceAnkle))].parent;
        return knee >= 0 ? motion.joints[size_t(knee)].parent : -1;
    };
    const int sLeftHip = sourceThighOf(legs[0]), sRightHip = sourceThighOf(legs[1]);
    if (sLeftHip < 0 || sRightHip < 0) throw std::invalid_argument("BVH walk: source leg chain");
    const float3 sourceForward = lateralForward(rest.pos[size_t(sLeftHip)], rest.pos[size_t(sRightHip)]);
    const float3 targetForward = lateralForward(bindP[size_t(legs[0].hip)], bindP[size_t(legs[1].hip)]);
    const quat restYaw = yawBetween(sourceForward, targetForward);

    // Scale from the leg length (hip -> knee -> ankle).
    const auto targetLeg = length(bindP[size_t(legs[0].hip)] - bindP[size_t(legs[0].knee)]) +
                           length(bindP[size_t(legs[0].knee)] - bindP[size_t(legs[0].ankle)]);
    const int sKnee = motion.joints[size_t(motion.find(legs[0].sourceAnkle))].parent;
    const int sThigh = sKnee >= 0 ? motion.joints[size_t(sKnee)].parent : -1;
    if (sThigh < 0) throw std::invalid_argument("BVH walk: source leg chain");
    const float sourceLeg = length(rest.pos[size_t(sThigh)] - rest.pos[size_t(sKnee)]) +
                            length(rest.pos[size_t(sKnee)] - rest.pos[size_t(motion.find(legs[0].sourceAnkle))]);
    if (!(sourceLeg > 1e-5f) || !(targetLeg > 1e-5f)) throw std::invalid_argument("BVH walk: zero leg length");
    const float scale = targetLeg / sourceLeg;

    // Rest alignment per bone (world space, target bind -> source rest turned to the target's facing).
    for (size_t n : order) {
        const int mi = mapOfNode[n];
        if (mi < 0) continue;
        Map& m = maps[size_t(mi)];
        if (m.sourceAim >= 0) {
            const float3 sp = restYaw.rotate(rest.pos[size_t(m.sourceAim)] - rest.pos[size_t(m.source)]);
            const float3 tp = bindP[size_t(m.targetAim)] - bindP[n];
            if (length(sp) > 1e-6f && length(tp) > 1e-6f) {
                if (m.sl >= 0) {
                    const float3 ss = restYaw.rotate(rest.pos[size_t(m.sl)] - rest.pos[size_t(m.sr)]);
                    const float3 ts = bindP[size_t(m.tl)] - bindP[size_t(m.tr)];
                    m.align = frameAlign(tp, ts, sp, ss);
                } else m.align = arc(tp, sp);
                m.aligned = true;
            }
        }
        if (!m.aligned) {   // inherit the nearest mapped ancestor's alignment
            for (int p = model.nodes[n].parent; p >= 0; p = model.nodes[size_t(p)].parent)
                if (mapOfNode[size_t(p)] >= 0) { m.align = maps[size_t(mapOfNode[size_t(p)])].align; break; }
            m.aligned = true;
        }
    }

    // Whole-motion source FK.
    const size_t frameCount = motion.frames.size();
    std::vector<SourceFrame> src(frameCount);
    for (size_t f = 0; f < frameCount; ++f) src[f] = sourceFK(motion, motion.frames[f]);
    const auto localOf = [&](size_t f, int j) {
        const int p = motion.joints[size_t(j)].parent;
        return p < 0 ? src[f].world[size_t(j)] : qnormalize(inv(src[f].world[size_t(p)]) * src[f].world[size_t(j)]);
    };

    // Cycle search: frame 0 is the rest pose, so the walk starts at frame 1.
    std::vector<int> compare;
    for (const auto& m : maps) if (m.source != sourceHip) compare.push_back(m.source);
    const float hipHeightWeight = 4.f / sourceLeg;
    // Best pair (a, b) with b - a in [minLen, maxLen]; returns false when none walks far enough.
    // With a seam blend the loop starts late enough to leave the blend's lead-in frames before it.
    const int blendKeys = options.loopBlendSeconds > 0 ? int(std::lround(options.loopBlendSeconds / motion.frameTime)) : 0;
    const int firstStart = 1 + blendKeys;
    const auto search = [&](int minLen, int maxLen, float minTravel, float& best, int& bestA, int& bestB) {
        best = 1e30f; bestA = bestB = -1;
        for (int a = firstStart; a + minLen < int(frameCount); ++a)
            for (int b = a + minLen; b <= std::min(int(frameCount) - 1, a + maxLen); ++b) {
                float d = 0;
                for (int j : compare) d += angleBetween(localOf(size_t(a), j), localOf(size_t(b), j));
                d += std::fabs(src[size_t(a)].pos[size_t(sourceHip)].y - src[size_t(b)].pos[size_t(sourceHip)].y) * hipHeightWeight;
                const float va = src[size_t(a + 1)].pos[size_t(sourceHip)].y - src[size_t(a - 1)].pos[size_t(sourceHip)].y;
                const float vb = src[size_t(std::min<int>(b + 1, int(frameCount) - 1))].pos[size_t(sourceHip)].y -
                                 src[size_t(b - 1)].pos[size_t(sourceHip)].y;
                d += std::fabs(va - vb) * hipHeightWeight * 4.f;
                float3 travel = src[size_t(b)].pos[size_t(sourceHip)] - src[size_t(a)].pos[size_t(sourceHip)]; travel.y = 0;
                if (length(travel) < minTravel) continue;   // not walking
                if (d < best) { best = d; bestA = a; bestB = b; }
            }
        return bestA >= 0;
    };
    // One gait cycle first: its period P; a multi-cycle loop then spans `cycles` x P (+-10 %), so it
    // can only close on whole cycles, never on a half step that happens to fall in a wide window.
    float best = 1e30f; int bestA = -1, bestB = -1;
    {
        const int minLen = std::max(4, int(std::lround(options.minCycleSeconds / motion.frameTime)));
        const int maxLen = int(std::lround(options.maxCycleSeconds / motion.frameTime));
        search(minLen, maxLen, sourceLeg * 0.5f, best, bestA, bestB);
    }
    if (bestA >= 0 && options.cycles > 1) {
        const float period = float(bestB - bestA) * float(options.cycles);
        const int minLen = int(std::floor(period * 0.9f)), maxLen = int(std::ceil(period * 1.1f));
        if (!search(minLen, maxLen, sourceLeg * 0.5f * float(options.cycles), best, bestA, bestB))
            throw std::invalid_argument("BVH walk: capture too short for the requested cycles");
    }
    if (bestA < 0) throw std::invalid_argument("BVH walk: no gait cycle found");
    const int A = bestA, B = bestB, N = B - A;
    float3 travelSource = src[size_t(B)].pos[size_t(sourceHip)] - src[size_t(A)].pos[size_t(sourceHip)]; travelSource.y = 0;
    // Heading: the cycle's travel direction becomes the target forward; rest facing follows the same turn.
    const quat walkYaw = yawBetween(travelSource, targetForward);
    const float stride = length(travelSource) * scale;

    BvhWalkCycle out;
    out.firstFrame = A; out.lastFrame = B; out.strideLength = stride;
    out.loopMismatch = best;
    out.mappedBones = int(maps.size());
    out.cycles = options.cycles;
    out.keyTime = motion.frameTime;
    AnimClip& clip = out.clip;
    clip.name = options.name;
    clip.duration = float(N) * motion.frameTime;
    out.speed = stride / clip.duration;

    // Parent spaces of root and pelvis (bind), to express world translations as local ones.
    const int rootParent = model.nodes[size_t(root)].parent;
    const mat4 rootParentInv = rootParent < 0 ? mat4{} : bindWorld[size_t(rootParent)].inverse();
    const float3 restHip = rest.pos[size_t(sourceHip)];

    // Target locals and pelvis world position of source frame f.
    const auto retargetFrame = [&](size_t f, std::vector<quat>& localOut) {
        std::vector<quat> worldQ(nodeCount);
        localOut.resize(nodeCount);
        for (size_t n : order) {
            const int parent = model.nodes[n].parent;
            const quat parentQ = parent < 0 ? quat{} : worldQ[size_t(parent)];
            const int mi = mapOfNode[n];
            if (mi < 0) { localOut[n] = bind[n].r; worldQ[n] = qnormalize(parentQ * bind[n].r); continue; }
            const Map& m = maps[size_t(mi)];
            const quat delta = src[f].world[size_t(m.source)] * inv(rest.world[size_t(m.source)]);
            const quat w = qnormalize(walkYaw * delta * inv(restYaw) * m.align * bindQ[n]);
            // Rest pose relation: when the source is in its rest pose and walks along its facing, the
            // target is its bind pose turned by `align` (the source rest pose).
            worldQ[n] = w;
            localOut[n] = qnormalize(inv(parentQ) * w);
        }
        float3 hip = walkYaw.rotate(src[f].pos[size_t(sourceHip)] - src[size_t(A)].pos[size_t(sourceHip)]) * scale;
        hip.y = (src[f].pos[size_t(sourceHip)].y - restHip.y) * scale;
        return bindP[size_t(pelvis)] + hip;
    };
    std::vector<std::vector<quat>> local(size_t(N + 1), std::vector<quat>(nodeCount));
    std::vector<float3> rootT(size_t(N + 1)), pelvisWorld(size_t(N + 1));
    for (int k = 0; k <= N; ++k) {
        pelvisWorld[size_t(k)] = retargetFrame(size_t(A + k), local[size_t(k)]);
        // Root travel at the mean speed along the target forward; pelvis keeps the residual.
        const float phase = float(k) / float(N);
        const float3 travel = targetForward * (stride * phase);
        rootT[size_t(k)] = model.nodes[size_t(root)].t + rootParentInv.transformDir(travel);
    }
    // Seam blend: the last `blend` keys cross-fade into the frames that lead into frame A in the capture
    // (shifted by one stride), so the loop end arrives at the first key with the capture's own velocity.
    // The linear closure below then only removes what is left (nothing for the blended joints).
    out.seamBlendKeys = 0;
    if (options.loopBlendSeconds > 0) {
        const int blend = std::min({blendKeys, A - 1, N / 4});
        if (blend >= 2) {
            out.seamBlendKeys = blend;
            std::vector<quat> pre;
            for (int k = N - blend; k <= N; ++k) {
                const float x = float(k - (N - blend)) / float(blend);
                const float s = x * x * (3.f - 2.f * x);
                const float3 prePelvis = retargetFrame(size_t(A + k - N), pre) + targetForward * stride;
                for (size_t n = 0; n < nodeCount; ++n)
                    if (mapOfNode[n] >= 0) local[size_t(k)][n] = qnormalize(slerp(local[size_t(k)][n], pre[n], s));
                pelvisWorld[size_t(k)] = pelvisWorld[size_t(k)] + (prePelvis - pelvisWorld[size_t(k)]) * s;
            }
        }
    }
    // Loop closure: rotate each mapped joint's keys so the last equals the first.
    for (size_t n = 0; n < nodeCount; ++n) {
        if (mapOfNode[n] < 0) continue;
        const quat fix = qnormalize(local[0][n] * inv(local[size_t(N)][n]));
        for (int k = 0; k <= N; ++k) local[size_t(k)][n] = qnormalize(slerp(quat{}, fix, float(k) / float(N)) * local[size_t(k)][n]);
    }
    {
        const float3 hipFix = (pelvisWorld[0] + targetForward * stride) - pelvisWorld[size_t(N)];
        for (int k = 0; k <= N; ++k) pelvisWorld[size_t(k)] = pelvisWorld[size_t(k)] + hipFix * (float(k) / float(N));
    }

    // Mean-relative bones (see BvhWalkCycleOptions::meanRelative).
    for (int b : options.meanRelative) {
        if (!validNode(b) || mapOfNode[size_t(b)] < 0) continue;
        std::vector<std::vector<quat>> worlds(size_t(N + 1));
        for (int k = 0; k <= N; ++k) {
            auto& w = worlds[size_t(k)];
            w.resize(nodeCount);
            for (size_t n : order) {
                const int parent = model.nodes[n].parent;
                w[n] = qnormalize((parent < 0 ? quat{} : w[size_t(parent)]) * local[size_t(k)][n]);
            }
        }
        const quat bindLocal = bind[size_t(b)].r;
        quat sum{0, 0, 0, 0};
        const quat first = qnormalize(inv(bindLocal) * local[0][size_t(b)]);
        for (int k = 0; k < N; ++k) {
            quat d = qnormalize(inv(bindLocal) * local[size_t(k)][size_t(b)]);
            if (dot(d, first) < 0) d = {-d.x, -d.y, -d.z, -d.w};
            sum = {sum.x + d.x, sum.y + d.y, sum.z + d.z, sum.w + d.w};
        }
        const quat mean = qnormalize(sum);
        const int parent = model.nodes[size_t(b)].parent;
        for (int k = 0; k <= N; ++k) {
            const quat delta = qnormalize(inv(bindLocal) * local[size_t(k)][size_t(b)]);
            local[size_t(k)][size_t(b)] = qnormalize(bindLocal * inv(mean) * delta);
            const quat bw = qnormalize((parent < 0 ? quat{} : worlds[size_t(k)][size_t(parent)]) * local[size_t(k)][size_t(b)]);
            for (size_t c = 0; c < nodeCount; ++c)
                if (model.nodes[c].parent == b && mapOfNode[c] >= 0)
                    local[size_t(k)][c] = qnormalize(inv(bw) * worlds[size_t(k)][c]);
        }
    }

    // Posture levelling: constant world tilts about the lateral axis (see BvhWalkCycleOptions).
    {
        const float3 lateral = normalize(cross(up, targetForward));
        const auto worldRotations = [&](int k) {
            std::vector<quat> w(nodeCount);
            for (size_t n : order) {
                const int parent = model.nodes[n].parent;
                w[n] = qnormalize((parent < 0 ? quat{} : w[size_t(parent)]) * local[size_t(k)][n]);
            }
            return w;
        };
        const auto pitchOf = [&](const std::vector<quat>& w, int node, float3 axis) {   // lean of `axis`, + = forward
            const float3 d = (w[size_t(node)] * inv(bindQ[size_t(node)])).rotate(axis);
            return std::atan2(dot(d, targetForward), d.y) * 57.2957795f;
        };
        const auto tilt = [&](int base, float degrees) {
            // world_base' = C * world_base, C about the lateral axis; children follow.
            const quat c = quat::axisAngle(lateral, degrees * 0.0174532925f);
            for (int k = 0; k <= N; ++k) {
                const auto w = worldRotations(k);
                const int parent = model.nodes[size_t(base)].parent;
                const quat pw = parent < 0 ? quat{} : w[size_t(parent)];
                local[size_t(k)][size_t(base)] = qnormalize(inv(pw) * c * w[size_t(base)]);
            }
        };
        const auto mapped = [&](int n) { return validNode(n) && mapOfNode[size_t(n)] >= 0; };
        if (mapped(options.trunkBase) && validNode(options.trunkTop)) {
            float mean = 0;
            for (int k = 0; k < N; ++k) mean += pitchOf(worldRotations(k), options.trunkTop, up);   // + = forward lean
            mean /= float(N);
            // Rotating about `lateral` by +a leans forward (up -> forward): remove the difference.
            out.trunkLeanCorrection = options.trunkLeanDegrees - mean;
            tilt(options.trunkBase, out.trunkLeanCorrection);
        }
        if (mapped(options.neckBase) && validNode(options.head)) {
            const auto gaze = [&](const std::vector<quat>& w) {   // + = looking up
                const float3 f = (w[size_t(options.head)] * inv(bindQ[size_t(options.head)])).rotate(targetForward);
                return std::atan2(f.y, std::sqrt(f.x * f.x + f.z * f.z)) * 57.2957795f;
            };
            float mean = 0;
            for (int k = 0; k < N; ++k) mean += gaze(worldRotations(k));
            mean /= float(N);
            // +a about `lateral` turns forward down: looking up by `mean` needs +(mean - target).
            out.gazeCorrection = mean - options.gazePitchDegrees;
            // Spread over the neck chain (neckBase .. head) so neither the neck nor the head bends alone.
            std::vector<int> chain;
            for (int n = options.head; n >= 0; n = model.nodes[size_t(n)].parent) {
                if (mapOfNode[size_t(n)] >= 0) chain.push_back(n);
                if (n == options.neckBase) break;
            }
            for (int n : chain) tilt(n, out.gazeCorrection / float(chain.size()));
            out.gazePitchMin = 1e9f; out.gazePitchMax = -1e9f;
            for (int k = 0; k <= N; ++k) {
                const float g = gaze(worldRotations(k));
                out.gazePitchMin = std::min(out.gazePitchMin, g); out.gazePitchMax = std::max(out.gazePitchMax, g);
            }
        }
    }

    // Pose per key; pelvis translation from its world target; ground contact; stance locking.
    const auto poseAt = [&](int k, const float3& pelvisW, Pose& pose, std::vector<mat4>& world) {
        pose = bind;
        for (size_t n = 0; n < nodeCount; ++n) if (mapOfNode[n] >= 0) pose[n].r = local[size_t(k)][n];
        pose[size_t(root)].t = rootT[size_t(k)];
        worldMatrices(model, pose, world);
        const int pp = model.nodes[size_t(pelvis)].parent;
        const mat4 parentWorld = pp < 0 ? mat4{} : world[size_t(pp)];
        pose[size_t(pelvis)].t = parentWorld.inverse().transformPoint(pelvisW);
        worldMatrices(model, pose, world);
    };
    // Toe points (see BvhWalkCycle::toeNode / toeLocal): the rig's ball joint, else the source rest toe
    // offset (ankle -> toe joint) brought into the target ankle's bind frame by the same rest alignment
    // as the foot, scaled by the leg ratio, so it moves rigidly with the target foot.
    std::array<int, 2> sourceToe{-1, -1};
    for (int side = 0; side < 2; ++side) {
        const BvhWalkLeg& leg = legs[size_t(side)];
        sourceToe[size_t(side)] = leg.sourceBall.empty() ? -1 : motion.find(leg.sourceBall);
        if (validNode(leg.ball)) { out.toeNode[size_t(side)] = leg.ball; out.toeLocal[size_t(side)] = {}; continue; }
        const int st = sourceToe[size_t(side)], sa = motion.find(leg.sourceAnkle);
        if (st < 0) continue;
        const int mi = mapOfNode[size_t(leg.ankle)];
        const quat align = mi >= 0 ? maps[size_t(mi)].align : quat{};
        // Source rest offset in target world (rest facing turned to the target), then into the bind pose:
        // at source rest the target foot's world rotation is align * bind, so bind = inv(align) * rest.
        const float3 restOffset = restYaw.rotate(rest.pos[size_t(st)] - rest.pos[size_t(sa)]) * scale;
        const float3 bindOffset = inv(align).rotate(restOffset);
        out.toeNode[size_t(side)] = leg.ankle;
        out.toeLocal[size_t(side)] = bindWorld[size_t(leg.ankle)].inverse().transformPoint(bindP[size_t(leg.ankle)] + bindOffset);
    }
    struct Contact { int node; float3 local; float bindY; };
    std::vector<Contact> contacts;
    for (int side = 0; side < 2; ++side) {
        const BvhWalkLeg& leg = legs[size_t(side)];
        contacts.push_back({leg.ankle, {}, bindP[size_t(leg.ankle)].y});
        if (options.groundHeels && model.boundsMax.y > model.boundsMin.y && model.boundsMin.y < bindP[size_t(leg.ankle)].y) {
            float3 heel = bindP[size_t(leg.ankle)] - targetForward * (0.05f * targetLeg);
            heel.y = model.boundsMin.y;
            contacts.push_back({leg.ankle, bindWorld[size_t(leg.ankle)].inverse().transformPoint(heel), heel.y});
        }
        if (validNode(leg.ball)) contacts.push_back({leg.ball, {}, bindP[size_t(leg.ball)].y});
        else if (out.toeNode[size_t(side)] >= 0 && options.lockToes) {
            // Ground level of the toe from the walk itself: the captured toe joint's lowest height relative
            // to the ankle's lowest height over the loop (a rest/T-pose frame often stands on tiptoe or
            // heels, and differently per foot), scaled; the ankle's ground level is its bind height.
            const int st = sourceToe[size_t(side)], sa = motion.find(leg.sourceAnkle);
            float toeLow = 1e30f, ankleLow = 1e30f;
            for (int k = 0; k <= N; ++k) {
                toeLow = std::min(toeLow, src[size_t(A + k)].pos[size_t(st)].y);
                ankleLow = std::min(ankleLow, src[size_t(A + k)].pos[size_t(sa)].y);
            }
            contacts.push_back({leg.ankle, out.toeLocal[size_t(side)], bindP[size_t(leg.ankle)].y + (toeLow - ankleLow) * scale});
        }
    }
    std::vector<float> lift(size_t(N + 1));
    {
        Pose pose; std::vector<mat4> world;
        for (int k = 0; k <= N; ++k) {
            poseAt(k, pelvisWorld[size_t(k)], pose, world);
            float low = 1e30f;
            for (const Contact& c : contacts) low = std::min(low, world[size_t(c.node)].transformPoint(c.local).y - c.bindY);
            lift[size_t(k)] = low;
        }
        // Light smoothing (cyclic, +-2 keys) keeps heel-toe hand-offs free of steps.
        std::vector<float> smooth(lift.size());
        for (int k = 0; k <= N; ++k) {
            float s = 0;
            for (int o = -2; o <= 2; ++o) s += lift[size_t(((k + o) % N + N) % N)];
            smooth[size_t(k)] = s / 5.f;
        }
        lift = smooth;
    }

    // Stance detection on the source ankles (speed in leg lengths per second, height near its minimum).
    // Marker noise at capture rates (120 Hz) makes a one-frame velocity flicker: the speed is taken over
    // +-stanceWindow seconds, the weight is smoothed over the same window (cyclic) and planted runs
    // separated by a gap shorter than 2 windows are joined, so one stance is one plant (no re-anchoring
    // mid-stance, no ticking foot).
    // The same detection runs on the source toe joints (toe pivot).
    const int win = std::max(1, int(std::lround(options.stanceWindowSeconds / motion.frameTime)));
    const auto detectStance = [&](int sa) {
        std::vector<float> w(size_t(N + 1), 0.f);
        float low = 1e30f;
        for (int k = 0; k <= N; ++k) low = std::min(low, src[size_t(A + k)].pos[size_t(sa)].y);
        std::vector<float> raw(size_t(N), 0.f);
        for (int k = 0; k < N; ++k) {
            const size_t f = size_t(A + k);
            const size_t f0 = f > size_t(win) ? f - size_t(win) : 1, f1 = std::min(f + size_t(win), frameCount - 1);
            float3 v = (src[f1].pos[size_t(sa)] - src[f0].pos[size_t(sa)]) * (1.f / (float(f1 - f0) * motion.frameTime));
            v.y = 0;
            const float speed = length(v) / sourceLeg;
            const float height = (src[f].pos[size_t(sa)].y - low) / sourceLeg;
            const float s = std::clamp((options.stanceSpeed - speed) / (options.stanceSpeed * 0.5f), 0.f, 1.f);
            const float h = std::clamp((0.12f - height) / 0.06f, 0.f, 1.f);
            raw[size_t(k)] = s * h;
        }
        // Join planted runs split by short gaps (cyclic).
        std::vector<char> on(static_cast<size_t>(N), 0);
        for (int k = 0; k < N; ++k) on[size_t(k)] = raw[size_t(k)] >= 0.5f;
        const auto firstOn = std::find(on.begin(), on.end(), char(1));
        if (firstOn != on.end() && std::find(on.begin(), on.end(), char(0)) != on.end()) {
            const int s0 = int(firstOn - on.begin());
            for (int i = 0; i < N;) {
                if (on[size_t((s0 + i) % N)]) { ++i; continue; }
                int len = 0;
                while (len < N && !on[size_t((s0 + i + len) % N)]) ++len;
                if (len <= 2 * win)
                    for (int o = 0; o < len; ++o) { const size_t k = size_t((s0 + i + o) % N); raw[k] = std::max(raw[k], 0.5f); }
                i += len;
            }
        }
        for (int k = 0; k < N; ++k) {   // cyclic box smoothing over +-win keys
            float sum = 0;
            for (int o = -win; o <= win; ++o) sum += raw[size_t(((k + o) % N + N) % N)];
            w[size_t(k)] = sum / float(2 * win + 1);
        }
        w[size_t(N)] = w[0];
        return w;
    };
    std::array<std::vector<float>, 2> stanceWeight, toeWeight;
    for (int side = 0; side < 2; ++side) {
        stanceWeight[size_t(side)] = detectStance(motion.find(legs[size_t(side)].sourceAnkle));
        if (sourceToe[size_t(side)] >= 0 && out.toeNode[size_t(side)] >= 0) {
            toeWeight[size_t(side)] = detectStance(sourceToe[size_t(side)]);
            out.toeStance[size_t(side)] = toeWeight[size_t(side)];
        }
    }

    for (int side = 0; side < 2; ++side) {
        out.stance[size_t(side)] = stanceWeight[size_t(side)];
        out.stance[size_t(side)][size_t(N)] = out.stance[size_t(side)][0];   // cyclic
    }

    // Keys.
    std::vector<size_t> rotChannel(nodeCount, SIZE_MAX);
    for (size_t n = 0; n < nodeCount; ++n) {
        if (mapOfNode[n] < 0) continue;
        rotChannel[n] = clip.channels.size();
        AnimChannel c; c.node = int(n); c.path = AnimChannel::Rotation; c.comps = 4;
        clip.channels.push_back(std::move(c));
    }
    for (int side = 0; side < 2; ++side)
        for (int n : {legs[size_t(side)].hip, legs[size_t(side)].knee, legs[size_t(side)].ankle})
            if (rotChannel[size_t(n)] == SIZE_MAX) {
                rotChannel[size_t(n)] = clip.channels.size();
                AnimChannel c; c.node = n; c.path = AnimChannel::Rotation; c.comps = 4;
                clip.channels.push_back(std::move(c));
            }
    const size_t rootChannel = clip.channels.size();
    { AnimChannel c; c.node = root; c.path = AnimChannel::Translation; c.comps = 3; clip.channels.push_back(std::move(c)); }
    const size_t pelvisChannel = clip.channels.size();
    { AnimChannel c; c.node = pelvis; c.path = AnimChannel::Translation; c.comps = 3; clip.channels.push_back(std::move(c)); }

    // Planted positions: per stance interval, the stance-weighted mean ankle position (model space
    // including root travel). Cyclic: an interval crossing the loop end is shifted by one stride.
    Pose pose; std::vector<mat4> world;
    std::array<std::vector<float3>, 2> freeAnkle, freeToe;
    std::vector<Pose> poses(size_t(N + 1));
    for (int k = 0; k <= N; ++k) {
        float3 pw = pelvisWorld[size_t(k)]; pw.y -= lift[size_t(k)];
        poseAt(k, pw, pose, world);
        poses[size_t(k)] = pose;
        for (int side = 0; side < 2; ++side) {
            freeAnkle[size_t(side)].push_back(world[size_t(legs[size_t(side)].ankle)].transformPoint({}));
            const int tn = out.toeNode[size_t(side)];
            freeToe[size_t(side)].push_back(tn >= 0 ? world[size_t(tn)].transformPoint(out.toeLocal[size_t(side)]) : float3{});
        }
    }
    // Calls `interval(firstUnwrappedKey, length)` for every run of w > 0, cyclically from a swing key.
    const auto forIntervals = [&](const std::vector<float>& w, auto&& interval) {
        int start = 0;
        while (start < N && w[size_t(start)] > 0) ++start;
        if (start >= N) return false;   // always planted: no locking
        for (int i = 0; i < N;) {
            if (w[size_t((start + i) % N)] <= 0) { ++i; continue; }
            int len = 0;
            while (i + len < N && w[size_t((start + i + len) % N)] > 0) ++len;
            interval(start + i, len);
            i += len;
        }
        return true;
    };
    const auto unwrapShift = [&](int u) { return targetForward * (stride * float(u / N)); };
    std::array<std::vector<float3>, 2> plant, toePlant;
    std::array<bool, 2> toeLock{};
    for (int side = 0; side < 2; ++side) {
        const auto& w = stanceWeight[size_t(side)];
        auto& pl = plant[size_t(side)];
        pl.assign(size_t(N + 1), {});
        forIntervals(w, [&](int u0, int len) {
            float3 acc{}; float sum = 0;
            for (int o = 0; o < len; ++o) {
                const int u = u0 + o, k = u % N;
                acc = acc + (freeAnkle[size_t(side)][size_t(k)] + unwrapShift(u)) * w[size_t(k)]; sum += w[size_t(k)];
            }
            if (sum <= 0) return;
            const float3 target = acc * (1.f / sum);
            for (int o = 0; o < len; ++o) { const int u = u0 + o; pl[size_t(u % N)] = target - unwrapShift(u); }
        });
        pl[size_t(N)] = pl[0] + targetForward * stride;
        // Toe plants: where the toe is while the ankle is held (so the hand-off from the ankle lock to
        // the toe pivot does not move the foot), else the weighted mean free toe position.
        const auto& tw = toeWeight[size_t(side)];
        if (!options.lockToes || tw.empty()) continue;
        auto& tp = toePlant[size_t(side)];
        tp.assign(size_t(N + 1), {});
        toeLock[size_t(side)] = forIntervals(tw, [&](int u0, int len) {
            float3 held{}, freeAcc{}; float heldSum = 0, freeSum = 0;
            for (int o = 0; o < len; ++o) {
                const int u = u0 + o, k = u % N;
                const float3 offset = freeToe[size_t(side)][size_t(k)] - freeAnkle[size_t(side)][size_t(k)];
                const float wh = tw[size_t(k)] * w[size_t(k)];
                if (wh > 0) { float3 a = pl[size_t(k)] + unwrapShift(u) + offset; a.y = 0; held = held + a * wh; heldSum += wh; }
                float3 f = freeToe[size_t(side)][size_t(k)] + unwrapShift(u); f.y = 0;
                freeAcc = freeAcc + f * tw[size_t(k)]; freeSum += tw[size_t(k)];
            }
            const float3 target = heldSum > 1e-3f ? held * (1.f / heldSum) : freeAcc * (1.f / std::max(freeSum, 1e-6f));
            for (int o = 0; o < len; ++o) { const int u = u0 + o; tp[size_t(u % N)] = target - unwrapShift(u); }
        });
        tp[size_t(N)] = tp[0] + targetForward * stride;
    }
    for (int k = 0; k <= N; ++k) {
        Pose& p = poses[size_t(k)];
        worldMatrices(model, p, world);
        if (options.lockStanceFeet)
            for (int side = 0; side < 2; ++side) {
                const auto& leg = legs[size_t(side)];
                const float gain = 1.f / std::clamp(options.lockFullAt, 1e-3f, 1.f);
                const float wa = std::min(1.f, stanceWeight[size_t(side)][size_t(k % N)] * gain);
                const float wt = toeLock[size_t(side)] ? std::min(1.f, toeWeight[size_t(side)][size_t(k % N)] * gain) : 0.f;
                if (wa <= 0 && wt <= 0) continue;
                const float3 free = world[size_t(leg.ankle)].transformPoint({});
                // Ankle target: the ankle plant, and/or the toe plant minus the current ankle -> toe offset
                // (the foot keeps its world orientation, so the offset survives the IK).
                // The ankle plant has priority (foot flat); the toe pivot takes over as the ankle lets go.
                float3 target{}; float sum = 0;
                if (wa > 0) { target = target + plant[size_t(side)][size_t(k)] * wa; sum += wa; }
                const float toeShare = wt * (1.f - wa);
                if (toeShare > 0) {
                    const int tn = out.toeNode[size_t(side)];
                    const float3 offset = world[size_t(tn)].transformPoint(out.toeLocal[size_t(side)]) - free;
                    target = target + (toePlant[size_t(side)][size_t(k)] - offset) * toeShare; sum += toeShare;
                }
                if (!(sum > 0)) continue;
                target = target * (1.f / sum);
                const float weight = std::max(wa, wt);
                target.y = free.y;   // vertical stays with the ground pass
                const quat ankleWorld = rotationOf(world[size_t(leg.ankle)]);
                const float3 knee = world[size_t(leg.knee)].transformPoint({});
                const float3 pole = knee + targetForward * targetLeg;
                solveTwoBoneIK(model, p, world, leg.hip, leg.knee, leg.ankle, target, pole, weight);
                // Keep the foot's world orientation (IK turned its parent).
                const int ap = model.nodes[size_t(leg.ankle)].parent;
                p[size_t(leg.ankle)].r = qnormalize(inv(rotationOf(world[size_t(ap)])) * ankleWorld);
                worldMatrices(model, p, world);
            }
        const float t = float(k) * motion.frameTime;
        for (size_t n = 0; n < nodeCount; ++n) {
            if (rotChannel[n] == SIZE_MAX) continue;
            auto& c = clip.channels[rotChannel[n]];
            c.times.push_back(t);
            const quat q = p[n].r;
            c.values.insert(c.values.end(), {q.x, q.y, q.z, q.w});
        }
        auto& rc = clip.channels[rootChannel];
        rc.times.push_back(t); rc.values.insert(rc.values.end(), {p[size_t(root)].t.x, p[size_t(root)].t.y, p[size_t(root)].t.z});
        auto& pc = clip.channels[pelvisChannel];
        pc.times.push_back(t); pc.values.insert(pc.values.end(), {p[size_t(pelvis)].t.x, p[size_t(pelvis)].t.y, p[size_t(pelvis)].t.z});
    }
    // Measured residual slide of fully planted ankles (model space with root travel).
    for (int side = 0; side < 2; ++side) {
        float3 anchor{}; bool have = false;
        for (int k = 0; k <= N; ++k) {
            const float w = stanceWeight[size_t(side)][size_t(k % N)];
            Pose p = bind; sampleClip(clip, std::min(float(k) * motion.frameTime, clip.duration), p);
            worldMatrices(model, p, world);
            float3 a = world[size_t(legs[size_t(side)].ankle)].transformPoint({}); a.y = 0;
            if (w > 0.99f) {
                if (!have) { anchor = a; have = true; }
                out.maxStanceSlide = std::max(out.maxStanceSlide, length(a - anchor));
            } else have = false;
        }
    }
    return out;
}

// Run-time stance lock for a walk cycle played along a path that turns (or a root that moves differently
// from the captured straight line): while a leg's stance weight is up, its ankle keeps the world position
// it had when the foot was planted, held with the same two-bone IK the cycle uses (solveTwoBoneIK), so
// planted feet stop skating sideways on curves. The correction is capped (maxOffset, world units): past it
// the anchor follows the foot, so a large turn reads as a small pivot instead of a stretched leg.
// Presentation only: no simulation state; call reset() after a teleport or when the clip changes.
struct BvhWalkStanceLock {
    float maxOffset = 0.06f;         // world units
    float plantAt = 0.5f, releaseAt = 0.05f;
    std::array<bool, 2> planted{};
    std::array<float3, 2> anchor{};
    void reset() { planted = {}; anchor = {}; }
    // `pose`: model-space pose of `model` (already sampled); `modelToWorld`: its placement this frame;
    // `weight[leg]`: stance weight (bvhWalkStanceAt x walk blend weight). Returns the largest horizontal
    // correction applied this frame (world units).
    float apply(const Model& model, Pose& pose, const mat4& modelToWorld, const std::array<BvhWalkLeg, 2>& legs,
                const std::array<float, 2>& weight) {
        using namespace bvhcycle_detail;
        const auto valid = [&](int n) { return n >= 0 && size_t(n) < model.nodes.size() && size_t(n) < pose.size(); };
        std::vector<mat4> world; worldMatrices(model, pose, world);
        const mat4 toModel = modelToWorld.inverse();
        float largest = 0;
        for (int side = 0; side < 2; ++side) {
            const BvhWalkLeg& leg = legs[size_t(side)];
            if (!valid(leg.hip) || !valid(leg.knee) || !valid(leg.ankle)) continue;
            const float w = std::clamp(std::isfinite(weight[size_t(side)]) ? weight[size_t(side)] : 0.f, 0.f, 1.f);
            const float3 ankleWorld = modelToWorld.transformPoint(world[size_t(leg.ankle)].transformPoint({}));
            if (w <= releaseAt) { planted[size_t(side)] = false; continue; }
            if (!planted[size_t(side)]) {
                if (w < plantAt) continue;
                planted[size_t(side)] = true; anchor[size_t(side)] = ankleWorld;
            }
            float3 d = anchor[size_t(side)] - ankleWorld; d.y = 0;
            const float len = length(d);
            if (len > maxOffset) {   // drag the anchor along: bounded correction
                d = d * (maxOffset / len);
                anchor[size_t(side)] = ankleWorld + d;
            }
            largest = std::max(largest, length(d) * w);
            if (length(d) < 1e-6f) continue;
            const float3 target = toModel.transformPoint(ankleWorld + d);
            const float3 hip = world[size_t(leg.hip)].transformPoint({}), knee = world[size_t(leg.knee)].transformPoint({});
            const float3 ankle = world[size_t(leg.ankle)].transformPoint({});
            float3 bend = knee - (hip + ankle) * 0.5f;
            const float legLength = length(knee - hip) + length(ankle - knee);
            if (length(bend) < 1e-5f * (1.f + legLength)) bend = toModel.transformDir({0, 0, 1});
            const float3 pole = knee + normalize(bend) * legLength;
            const quat ankleQ = rotationOf(world[size_t(leg.ankle)]);
            solveTwoBoneIK(model, pose, world, leg.hip, leg.knee, leg.ankle, target, pole, w);
            const int parent = model.nodes[size_t(leg.ankle)].parent;
            worldMatrices(model, pose, world);
            if (valid(parent)) pose[size_t(leg.ankle)].r = qnormalize(inv(rotationOf(world[size_t(parent)])) * ankleQ);   // foot keeps its world orientation
            worldMatrices(model, pose, world);
        }
        return largest;
    }
};

} // namespace aiverse::render
