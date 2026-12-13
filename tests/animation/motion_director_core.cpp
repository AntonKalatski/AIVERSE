// Motion Director stage G1: shared curve kernels (bit-identical fixed-point results), float root path with arc-length
// parameterisation, sequence track sampling, validation and JSON round trip.
#include "engine/animation/director/MotionSequence.h"
#include "engine/core/FixedCurves.h"
#include <cmath>
#include <numbers>
#include <cstdio>
#include <cstdlib>

// Host tests do not link the platform runtime, matching animation_generic_retarget.
namespace aiverse::platform { bool readContentFile(const std::string&, std::string&) { return false; } }

using namespace aiverse;
using namespace aiverse::animation::director;
using render::float3;
using render::quat;

static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "motion_director_core: FAIL %s\n", what); ++failures; }
}
static bool near(float a, float b, float eps = 1e-3f) { return std::abs(a - b) <= eps; }
static bool near3(float3 a, float3 b, float eps = 1e-3f) { return near(a.x, b.x, eps) && near(a.y, b.y, eps) && near(a.z, b.z, eps); }

// FixedCurves.h now delegates to CurveKernels.h. The hash below was recorded from the previous inline formulas
// (main adf1c970) and must not change: the deterministic mode compares results bit for bit.
static void fixedCurvesUnchanged() {
    Vec3 a{Real::fromRatio(1, 3), 2_fx, Real::fromRatio(-7, 5)}, b{4_fx, Real::fromRatio(5, 4), 0_fx},
        c{Real::fromRatio(9, 2), -1_fx, 3_fx}, d{7_fx, 0_fx, Real::fromRatio(11, 3)};
    Real ts[] = {0_fx, Real::fromRatio(1, 7), Real::fromRatio(1, 2), Real::fromRatio(5, 6), 1_fx};
    unsigned long long h = 1469598103934665603ull;
    auto mixS = [&](Real s) { h ^= s.bits(); h *= 1099511628211ull; };
    auto mix = [&](Vec3 v) { mixS(v.x); mixS(v.y); mixS(v.z); };
    for (auto t : ts) {
        mix(*fxHermite(a, b, c, d, t)); mix(*fxHermiteDerivative(a, b, c, d, t));
        mix(*fxCatmullRom(a, b, c, d, t)); mix(*fxUniformBSpline(a, b, c, d, t));
    }
    auto tab = fxSampleArcLength([&](Real t) { return fxCatmullRom(a, b, c, d, t); }, 64);
    for (auto x : tab->cumulative) mixS(x);
    for (auto dist : {0_fx, Real::fromRatio(1, 3), 2_fx, 100_fx}) mixS(*fxArcParameter(*tab, dist));
    check(!kDeterministicSimulation || h == 12727895517464492741ull, "FixedCurves results are bit-identical to the pre-refactor formulas");

    // Float and fixed instantiations of the same kernel agree within fixed-point resolution.
    auto f = [](Real x) { return float(x.toDouble()); };
    for (auto t : ts) {
        Vec3 fx = *fxCatmullRom(a, b, c, d, t);
        float3 fl = curveCatmullRom(float3{f(a.x), f(a.y), f(a.z)}, float3{f(b.x), f(b.y), f(b.z)},
                                    float3{f(c.x), f(c.y), f(c.z)}, float3{f(d.x), f(d.y), f(d.z)}, f(t), 0.5f);
        check(near3(fl, {f(fx.x), f(fx.y), f(fx.z)}, 1e-3f), "float and fixed Catmull-Rom agree");
    }
}

static void pathArcLength() {
    MotionPath line;
    line.interpolation = PathInterpolation::Linear;
    line.points = {{0, 0, 0}, {3, 0, 0}, {3, 0, 4}};
    check(line.build(), "linear path builds");
    check(near(line.length(), 7.f), "linear path length 3 + 4");
    check(near3(line.positionAtDistance(1.5f), {1.5f, 0, 0}), "distance on first segment");
    check(near3(line.positionAtDistance(5.f), {3, 0, 2}), "distance on second segment");
    check(near3(line.positionAtDistance(99.f), {3, 0, 4}), "distance clamps at the end");
    check(near3(line.tangentAtDistance(5.f), {0, 0, 1}), "tangent of second segment");

    // Catmull-Rom through collinear evenly spaced points is the straight line, parameterised uniformly.
    MotionPath straight;
    straight.points = {{0, 0, 0}, {0, 0, 1}, {0, 0, 2}, {0, 0, 3}};
    check(straight.build(), "spline builds");
    check(near(straight.length(), 3.f, 1e-3f), "collinear spline length");
    for (float dd : {0.25f, 1.f, 2.4f}) check(near3(straight.positionAtDistance(dd), {0, 0, dd}, 2e-3f), "arc-length sampling on a line");

    // A closed square-ish loop passes through every control point and returns to the start.
    MotionPath loop;
    loop.closed = true;
    loop.points = {{0, 0, 0}, {2, 0, 0}, {2, 0, 2}, {0, 0, 2}};
    check(loop.build(), "closed spline builds");
    check(near3(loop.positionAtParameter(2.f), {2, 0, 2}), "closed spline interpolates control points");
    check(near3(loop.positionAtDistance(loop.length()), {0, 0, 0}, 1e-3f), "closed spline ends where it starts");
    check(loop.length() > 8.f && loop.length() < 9.5f, "closed spline length is plausible");

    MotionPath bad;
    std::string why;
    bad.points = {{0, 0, 0}};
    check(!bad.build(&why) && !why.empty(), "single point path rejected");
    bad.points = {{1, 1, 1}, {1, 1, 1}};
    check(!bad.build(&why), "zero length path rejected");
}

static MotionSequence sampleSequence() {
    MotionSequence s;
    s.name = "walk-and-reach";
    s.duration = 4; s.fps = 30; s.skeleton = "hero"; s.profile = "humanoid";
    s.root.enabled = true;
    s.root.path.interpolation = PathInterpolation::Linear;
    s.root.path.points = {{0, 0, 0}, {0, 0, 4}, {2, 0, 4}};
    s.root.path.build();
    s.root.timing = {{0, 0}, {1, 0}, {3, 6}};              // stand for a second, then walk 6 m in 2 s
    EffectorTrack hand;
    hand.id = "rightHand"; hand.role = "RightHand"; hand.fade = 0.5f;
    hand.keys = {{2, {1, 1, 4.5f}, quat::axisAngle({0, 1, 0}, 0.5f), 1, false}, {3, {2, 1.2f, 4.5f}, quat{}, 0.5f, false}};
    EffectorTrack foot;
    foot.id = "leftFoot"; foot.bone = "root/hips/leftUpLeg/leftLeg/leftFoot"; foot.fade = 0;
    foot.keys = {{1, {0.1f, 0, 0.5f}, {}, 1, true}, {1.5f, {0.1f, 0, 1.5f}, {}, 1, false}};
    s.effectors = {hand, foot};
    KeyPose crouch; crouch.id = "crouch"; crouch.time = 0.5f; crouch.hold = 0.5f;
    crouch.bones = {{"root/hips", quat::axisAngle({1, 0, 0}, 0.3f), float3{0, -0.2f, 0}}};
    KeyPose stand; stand.id = "stand"; stand.time = 2; stand.sourceClip = "idle"; stand.sourceTime = 0.25f;
    s.keyPoses = {crouch, stand};
    s.prompts = {{0, 1, "crouch and look around"}, {1, 4, "walk to the table and pick up the cup"}};
    s.clips = {{"walk", 1, 0, 1, 1, true}};
    s.notifies = {{3, "grab"}};
    s.providerParams.set("smoothing", Json::number(0.5, 6));
    return s;
}

static void trackSampling() {
    MotionSequence s = sampleSequence();
    check(validate(s).empty(), "sample sequence is valid");
    check(s.frameCount() == 121, "4 s at 30 fps is 121 frames");
    check(near(s.frameTime(120), 4.f), "last frame time");

    check(near(rootDistanceAt(s.root, s.duration, 0.5f), 0), "root holds before walking");
    check(near(rootDistanceAt(s.root, s.duration, 2), 3), "root half way");
    check(near(rootDistanceAt(s.root, s.duration, 3.9f), 6), "root holds after the last key");
    RootSample r = sampleRoot(s, 2.5f);                    // distance 4.5: 0.5 m along the second segment
    check(near3(r.position, {0.5f, 0, 4}), "root position at 2.5 s");
    check(near(r.yaw, std::numbers::pi_v<float> / 2), "root faces along +X on the second segment");
    s.root.facing = FacingMode::LookAt; s.root.lookAt = {0.5f, 0, 10};
    check(near(sampleRoot(s, 2.5f).yaw, 0), "look-at facing");
    s.root.facing = FacingMode::Fixed; s.root.fixedYaw = 1; s.root.yawOffset = 0.25f;
    check(near(sampleRoot(s, 2.5f).yaw, 1.25f), "fixed facing plus offset");

    const EffectorTrack& hand = s.effectors[0];
    check(!sampleEffector(hand, 1.4f).active, "hand inactive before fade-in");
    check(near(sampleEffector(hand, 1.75f).weight, 0.5f), "hand fades in");
    EffectorSample mid = sampleEffector(hand, 2.5f);
    check(mid.active && near3(mid.position, {1.5f, 1.1f, 4.5f}) && near(mid.weight, 0.75f), "hand interpolates position and weight");
    check(mid.rotation && near(std::abs(dot(*mid.rotation, render::slerp(quat::axisAngle({0, 1, 0}, 0.5f), quat{}, 0.5f))), 1), "hand rotation slerps");
    check(near(sampleEffector(hand, 3.25f).weight, 0.25f), "hand fades out after last key");

    const EffectorTrack& foot = s.effectors[1];
    EffectorSample planted = sampleEffector(foot, 1.3f);
    check(planted.contact && near3(planted.position, {0.1f, 0, 0.5f}), "contact key holds the foot until the next key");
    check(!sampleEffector(foot, 0.9f).active, "zero fade: no weight before the first key");

    KeyPoseBlend b0 = keyPoseBlendAt(s, 0.2f);
    check(b0.a == &s.keyPoses[0] && b0.b == b0.a, "before first key pose");
    KeyPoseBlend hold = keyPoseBlendAt(s, 0.9f);
    check(hold.a == hold.b && hold.a == &s.keyPoses[0], "inside the hold");
    KeyPoseBlend mid2 = keyPoseBlendAt(s, 1.5f);
    check(mid2.a == &s.keyPoses[0] && mid2.b == &s.keyPoses[1] && near(mid2.alpha, 0.5f), "eased half way between key poses");
    check(keyPoseBlendAt(s, 3).a == &s.keyPoses[1], "after last key pose");

    check(promptsAt(s, 0.5f).size() == 1 && promptsAt(s, 2).front()->text.find("cup") != std::string::npos, "prompt lookup");
}

static void validation() {
    MotionSequence s = sampleSequence();
    s.duration = 0;
    check(!validate(s).empty(), "zero duration rejected");
    s = sampleSequence();
    s.effectors[0].keys[1].time = 1;                      // goes backwards
    s.effectors[1].id = "rightHand";                      // duplicate
    s.root.timing[2].distance = 100;                      // beyond the path
    s.keyPoses[0].bones[0].rotation = {0, 0, 0, 2};
    s.prompts[0].end = 0;
    auto d = validate(s);
    auto has = [&](const char* path) { for (auto& x : d) if (x.path == path) return true; return false; };
    check(has("effectors[0].keys[1].time"), "decreasing effector key time reported");
    check(has("effectors[1].id"), "duplicate effector id reported");
    check(has("root.timing[2].distance"), "timing beyond path reported");
    check(has("keyPoses[0].bones[0].rotation"), "non-unit quaternion reported");
    check(has("prompts[0]"), "empty prompt range reported");
}

static void jsonRoundTrip() {
    MotionSequence s = sampleSequence();
    const std::string text = toJson(s).dump();
    std::vector<SequenceDiagnostic> errors;
    MotionSequence back = parseSequence(Json::parse(text), &errors);
    check(errors.empty(), "round trip parses without structural errors");
    check(validate(back).empty(), "round trip stays valid");
    check(toJson(back).dump() == text, "JSON round trip is stable");
    check(back.root.path.built() && near(back.root.path.length(), 6), "parsed root path is built");
    check(back.effectors[1].keys[0].contact && !back.effectors[0].keys[0].contact, "contact flags survive");
    check(back.keyPoses[0].bones[0].translation.has_value() && !back.keyPoses[1].bones.size(), "key pose bones survive");
    check(back.keyPoses[1].sourceClip == "idle" && near(back.keyPoses[1].sourceTime, 0.25f), "source clip key pose survives");
    check(near(float(back.providerParams["smoothing"].toDouble()), 0.5f), "provider params survive");

    errors.clear();
    parseSequence(Json::parse(R"({"version":1,"duration":2,"root":{"path":[[0,0,0],[1,0,0]],"facing":"sideways"}})"), &errors);
    check(errors.size() == 1 && errors[0].path == "root.facing", "unknown facing mode reported");
    MotionSequence future = parseSequence(Json::parse(R"({"version":7,"duration":2})"));
    check(!validate(future).empty(), "future version rejected");
}

int main() {
    fixedCurvesUnchanged();
    pathArcLength();
    trackSampling();
    validation();
    jsonRoundTrip();
    if (failures) { std::fprintf(stderr, "motion_director_core: %d failure(s)\n", failures); return 1; }
    std::printf("motion_director_core: OK\n");
    return 0;
}
