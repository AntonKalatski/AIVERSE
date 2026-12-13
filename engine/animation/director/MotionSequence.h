#pragma once
// Motion Director sequence document (*.motion.json): the constraints a motion provider turns into a skeleton clip.
// Presentation/authoring only, float, usable by any project. Tracks:
//   root      — trajectory (MotionPath), timing keys (time -> distance along the path) and facing;
//   effectors — target points for hands, feet, head/look-at, pelvis or any bone: position, optional rotation, weight,
//               contact flag, in world or root space;
//   keyPoses  — full or partial bone poses at given times;
//   prompts   — text over time ranges (input for a learned provider; the stub ignores it);
//   clips     — reference clips layered under the result (stub provider uses them as the base motion);
//   notifies  — named events copied to the baked clip.
// Parsing never throws for content errors: validate() returns every problem with its JSON path.
#include "MotionPath.h"
#include "../../data/Json.h"
#include <cmath>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace aiverse::animation::director {

using render::quat;

inline constexpr int kMotionSequenceVersion = 1;

struct TimingKey { float time = 0, distance = 0; };

enum class FacingMode : uint8_t { Path, Fixed, LookAt };
struct RootTrack {
    bool enabled = false;
    MotionPath path;
    std::vector<TimingKey> timing;   // empty: constant speed over the whole duration
    FacingMode facing = FacingMode::Path;
    float yawOffset = 0;             // radians, added to the facing yaw
    float3 lookAt{};                 // FacingMode::LookAt
    float fixedYaw = 0;              // FacingMode::Fixed
};

enum class EffectorSpace : uint8_t { World, Root };
struct EffectorKey {
    float time = 0;
    float3 position{};
    std::optional<quat> rotation;
    float weight = 1;
    bool contact = false;            // hold this position (foot plant, hand on a rail) until the next key
};
struct EffectorTrack {
    std::string id;
    std::string bone;                // hierarchy path in the target skeleton (GenericRetarget bonePath) or bone name
    std::string role;                // optional humanoid role (HumanoidProfile), resolved when the bone is empty
    EffectorSpace space = EffectorSpace::World;
    float fade = 0.2f;               // seconds the weight ramps in before the first key and out after the last
    std::vector<EffectorKey> keys;
};

struct KeyPoseBone { std::string bone; quat rotation{}; std::optional<float3> translation; };
struct KeyPose {
    std::string id;
    float time = 0;
    float hold = 0;                  // seconds the pose is held after `time`
    std::vector<KeyPoseBone> bones;  // empty bones + sourceClip: sample the clip at sourceTime
    std::string sourceClip;
    float sourceTime = 0;
};

struct PromptSegment { float start = 0, end = 0; std::string text; };
struct ClipReference { std::string clip; float start = 0, offset = 0, speed = 1, weight = 1; bool loop = true; };
struct SequenceNotify { float time = 0; std::string name; };

struct MotionSequence {
    int version = kMotionSequenceVersion;
    std::string name;
    float duration = 1;
    float fps = 30;
    std::string skeleton;            // project authoring model whose skeleton the result is baked to
    std::string profile;             // optional humanoid profile id for role-based effectors and retarget
    uint64_t seed = 0;
    std::string provider = "director.stub";
    Json providerParams = Json::object();
    RootTrack root;
    std::vector<EffectorTrack> effectors;
    std::vector<KeyPose> keyPoses;
    std::vector<PromptSegment> prompts;
    std::vector<ClipReference> clips;
    std::vector<SequenceNotify> notifies;

    size_t frameCount() const { return duration > 0 && fps > 0 ? size_t(std::lround(double(duration) * fps)) + 1 : 0; }
    float frameTime(size_t frame) const { return std::min(duration, float(double(frame) / fps)); }
};

struct SequenceDiagnostic { std::string path, message; };

// ---------------------------------------------------------------------------------------------------------------
// Evaluation

struct RootSample { float3 position{}; float yaw = 0; float distance = 0; float3 tangent{0, 0, 1}; };

// Distance along the root path at time t. Timing keys are piecewise linear; outside them the distance holds.
inline float rootDistanceAt(const RootTrack& root, float duration, float t) {
    const float len = root.path.length();
    if (root.timing.empty()) return duration > 0 ? len * std::clamp(t / duration, 0.f, 1.f) : 0.f;
    const auto& k = root.timing;
    if (t <= k.front().time) return std::clamp(k.front().distance, 0.f, len);
    if (t >= k.back().time) return std::clamp(k.back().distance, 0.f, len);
    size_t i = 1;
    while (i < k.size() && k[i].time < t) ++i;
    const float span = k[i].time - k[i - 1].time;
    const float a = span > 0 ? (t - k[i - 1].time) / span : 1.f;
    return std::clamp(k[i - 1].distance + (k[i].distance - k[i - 1].distance) * a, 0.f, len);
}

// Yaw convention: 0 faces +Z, positive turns toward +X (atan2(x, z)), matching the engine's character forward.
inline float yawOf(float3 d) { return std::atan2(d.x, d.z); }

inline RootSample sampleRoot(const MotionSequence& s, float t) {
    RootSample r;
    if (!s.root.enabled || !s.root.path.built()) return r;
    r.distance = rootDistanceAt(s.root, s.duration, t);
    r.position = s.root.path.positionAtDistance(r.distance);
    r.tangent = s.root.path.tangentAtDistance(r.distance);
    switch (s.root.facing) {
    case FacingMode::Path: r.yaw = yawOf(r.tangent); break;
    case FacingMode::Fixed: r.yaw = s.root.fixedYaw; break;
    case FacingMode::LookAt: {
        const float3 d = s.root.lookAt - r.position;
        r.yaw = (d.x * d.x + d.z * d.z) > 1e-10f ? yawOf(d) : yawOf(r.tangent);
        break;
    }
    }
    r.yaw += s.root.yawOffset;
    return r;
}

struct EffectorSample { bool active = false; float3 position{}; std::optional<quat> rotation; float weight = 0; bool contact = false; };

inline EffectorSample sampleEffector(const EffectorTrack& e, float t) {
    EffectorSample out;
    if (e.keys.empty()) return out;
    const auto& k = e.keys;
    auto take = [&](const EffectorKey& key, float w) {
        out.active = w > 0; out.position = key.position; out.rotation = key.rotation;
        out.weight = key.weight * w; out.contact = key.contact;
    };
    if (t <= k.front().time) {
        const float w = e.fade > 0 ? std::clamp(1.f - (k.front().time - t) / e.fade, 0.f, 1.f) : (t == k.front().time ? 1.f : 0.f);
        take(k.front(), w); return out;
    }
    if (t >= k.back().time) {
        const float w = e.fade > 0 ? std::clamp(1.f - (t - k.back().time) / e.fade, 0.f, 1.f) : (t == k.back().time ? 1.f : 0.f);
        take(k.back(), w); return out;
    }
    size_t i = 1;
    while (i < k.size() && k[i].time < t) ++i;
    const EffectorKey &a = k[i - 1], &b = k[i];
    if (a.contact) { take(a, 1.f); out.weight = a.weight; return out; }   // planted: hold until the next key
    const float span = b.time - a.time;
    const float u = span > 0 ? (t - a.time) / span : 1.f;
    out.active = true;
    out.position = render::lerp(a.position, b.position, u);
    out.weight = a.weight + (b.weight - a.weight) * u;
    if (a.rotation && b.rotation) out.rotation = render::slerp(*a.rotation, *b.rotation, u);
    else out.rotation = u < 0.5f ? a.rotation : b.rotation;
    out.contact = false;
    return out;
}

// Neighbouring key poses at t and the eased blend between them. a == b when t is before the first, after the last
// key or inside a hold.
struct KeyPoseBlend { const KeyPose* a = nullptr; const KeyPose* b = nullptr; float alpha = 0; };

inline float smoothstep01(float x) { x = std::clamp(x, 0.f, 1.f); return x * x * (3.f - 2.f * x); }

inline KeyPoseBlend keyPoseBlendAt(const MotionSequence& s, float t) {
    KeyPoseBlend r;
    const auto& k = s.keyPoses;
    if (k.empty()) return r;
    if (t <= k.front().time) { r.a = r.b = &k.front(); return r; }
    size_t i = 0;
    while (i + 1 < k.size() && k[i + 1].time <= t) ++i;
    r.a = &k[i];
    if (i + 1 == k.size() || t <= k[i].time + k[i].hold) { r.b = r.a; return r; }
    r.b = &k[i + 1];
    const float start = k[i].time + k[i].hold, span = k[i + 1].time - start;
    r.alpha = span > 0 ? smoothstep01((t - start) / span) : 1.f;
    return r;
}

inline std::vector<const PromptSegment*> promptsAt(const MotionSequence& s, float t) {
    std::vector<const PromptSegment*> out;
    for (const auto& p : s.prompts) if (t >= p.start && t < p.end) out.push_back(&p);
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// Validation

inline std::vector<SequenceDiagnostic> validate(const MotionSequence& s) {
    std::vector<SequenceDiagnostic> d;
    auto bad = [&](std::string path, std::string m) { d.push_back({std::move(path), std::move(m)}); };
    auto finite = [](float v) { return std::isfinite(v); };
    auto inRange = [&](float t) { return finite(t) && t >= 0 && t <= s.duration + 1e-4f; };
    if (s.version != kMotionSequenceVersion) bad("version", "unsupported version");
    if (!finite(s.duration) || s.duration <= 0 || s.duration > 3600) bad("duration", "must be in (0, 3600] seconds");
    if (!finite(s.fps) || s.fps <= 0 || s.fps > 240) bad("fps", "must be in (0, 240]");
    if (s.provider.empty()) bad("provider", "is empty");
    if (s.root.enabled) {
        MotionPath probe = s.root.path;
        std::string why;
        if (!probe.build(&why)) bad("root.path", why);
        float lastT = -1, lastD = -1;
        for (size_t i = 0; i < s.root.timing.size(); ++i) {
            const auto& k = s.root.timing[i];
            const std::string p = "root.timing[" + std::to_string(i) + "]";
            if (!inRange(k.time)) bad(p + ".time", "outside the sequence");
            if (k.time <= lastT) bad(p + ".time", "times must increase");
            if (!finite(k.distance) || k.distance < 0) bad(p + ".distance", "must be >= 0");
            else if (probe.built() && k.distance > probe.length() + 1e-3f) bad(p + ".distance", "beyond the path length");
            if (k.distance < lastD) bad(p + ".distance", "the character cannot move backwards along the path");
            lastT = k.time; lastD = k.distance;
        }
    }
    std::set<std::string> ids;
    for (size_t e = 0; e < s.effectors.size(); ++e) {
        const auto& tr = s.effectors[e];
        const std::string p = "effectors[" + std::to_string(e) + "]";
        if (tr.id.empty()) bad(p + ".id", "is empty");
        else if (!ids.insert("effector:" + tr.id).second) bad(p + ".id", "duplicate id");
        if (tr.bone.empty() && tr.role.empty()) bad(p, "needs a bone or a role");
        if (!finite(tr.fade) || tr.fade < 0) bad(p + ".fade", "must be >= 0");
        if (tr.keys.empty()) bad(p + ".keys", "track has no keys");
        float last = -1;
        for (size_t i = 0; i < tr.keys.size(); ++i) {
            const auto& k = tr.keys[i];
            const std::string kp = p + ".keys[" + std::to_string(i) + "]";
            if (!inRange(k.time)) bad(kp + ".time", "outside the sequence");
            if (k.time <= last) bad(kp + ".time", "times must increase");
            if (!finite(k.position.x) || !finite(k.position.y) || !finite(k.position.z)) bad(kp + ".position", "not finite");
            if (!finite(k.weight) || k.weight < 0 || k.weight > 1) bad(kp + ".weight", "must be in [0, 1]");
            if (k.rotation && std::abs(std::sqrt(dot(*k.rotation, *k.rotation)) - 1.f) > 1e-3f) bad(kp + ".rotation", "not a unit quaternion");
            last = k.time;
        }
    }
    float last = -1;
    for (size_t i = 0; i < s.keyPoses.size(); ++i) {
        const auto& k = s.keyPoses[i];
        const std::string p = "keyPoses[" + std::to_string(i) + "]";
        if (k.id.empty()) bad(p + ".id", "is empty");
        else if (!ids.insert("pose:" + k.id).second) bad(p + ".id", "duplicate id");
        if (!inRange(k.time)) bad(p + ".time", "outside the sequence");
        if (k.time <= last) bad(p + ".time", "times must increase");
        if (!finite(k.hold) || k.hold < 0) bad(p + ".hold", "must be >= 0");
        if (k.bones.empty() && k.sourceClip.empty()) bad(p, "needs bones or a source clip");
        for (size_t b = 0; b < k.bones.size(); ++b) {
            const auto& bone = k.bones[b];
            if (bone.bone.empty()) bad(p + ".bones[" + std::to_string(b) + "].bone", "is empty");
            if (std::abs(std::sqrt(dot(bone.rotation, bone.rotation)) - 1.f) > 1e-3f) bad(p + ".bones[" + std::to_string(b) + "].rotation", "not a unit quaternion");
        }
        last = std::max(last, k.time + k.hold);
    }
    for (size_t i = 0; i < s.prompts.size(); ++i) {
        const auto& pr = s.prompts[i];
        const std::string p = "prompts[" + std::to_string(i) + "]";
        if (!inRange(pr.start) || !inRange(pr.end) || pr.end <= pr.start) bad(p, "needs 0 <= start < end <= duration");
        if (pr.text.empty()) bad(p + ".text", "is empty");
    }
    for (size_t i = 0; i < s.clips.size(); ++i) {
        const auto& c = s.clips[i];
        const std::string p = "clips[" + std::to_string(i) + "]";
        if (c.clip.empty()) bad(p + ".clip", "is empty");
        if (!inRange(c.start)) bad(p + ".start", "outside the sequence");
        if (!finite(c.speed) || c.speed <= 0) bad(p + ".speed", "must be > 0");
        if (!finite(c.weight) || c.weight < 0 || c.weight > 1) bad(p + ".weight", "must be in [0, 1]");
    }
    for (size_t i = 0; i < s.notifies.size(); ++i) {
        if (!inRange(s.notifies[i].time)) bad("notifies[" + std::to_string(i) + "].time", "outside the sequence");
        if (s.notifies[i].name.empty()) bad("notifies[" + std::to_string(i) + "].name", "is empty");
    }
    return d;
}

// ---------------------------------------------------------------------------------------------------------------
// JSON (authoring document; floats are written with 6 decimals)

namespace detail {
inline float num(const Json& j, const std::string& key, float def) {
    const Json& v = j[key];
    return v.isNumber() ? float(v.toDouble(def)) : def;
}
inline float3 vec3(const Json& j, float3 def = {}) {
    if (!j.isArray() || j.items().size() != 3) return def;
    return {float(j.items()[0].toDouble()), float(j.items()[1].toDouble()), float(j.items()[2].toDouble())};
}
inline std::optional<quat> quatOf(const Json& j) {
    if (!j.isArray() || j.items().size() != 4) return {};
    return quat{float(j.items()[0].toDouble()), float(j.items()[1].toDouble()), float(j.items()[2].toDouble()), float(j.items()[3].toDouble())};
}
inline Json n(float v) { return Json::number(double(v), 6); }
inline Json arr(float3 v) { Json a = Json::array(); a.push(n(v.x)); a.push(n(v.y)); a.push(n(v.z)); return a; }
inline Json arr(quat q) { Json a = Json::array(); a.push(n(q.x)); a.push(n(q.y)); a.push(n(q.z)); a.push(n(q.w)); return a; }
inline const char* facingName(FacingMode f) { return f == FacingMode::Fixed ? "fixed" : f == FacingMode::LookAt ? "lookAt" : "path"; }
} // namespace detail

// Structural errors (wrong JSON types) are reported in `errors`; value errors come from validate().
inline MotionSequence parseSequence(const Json& j, std::vector<SequenceDiagnostic>* errors = nullptr) {
    using namespace detail;
    auto err = [&](std::string p, std::string m) { if (errors) errors->push_back({std::move(p), std::move(m)}); };
    MotionSequence s;
    if (!j.isObject()) { err("", "sequence must be a JSON object"); return s; }
    s.version = int(j["version"].integer(kMotionSequenceVersion));
    s.name = j.getStr("name");
    s.duration = num(j, "duration", 1);
    s.fps = num(j, "fps", 30);
    s.skeleton = j.getStr("skeleton");
    s.profile = j.getStr("profile");
    s.seed = uint64_t(std::max<int64_t>(0, j["seed"].integer(0)));
    s.provider = j.getStr("provider", "director.stub");
    if (j.has("providerParams")) s.providerParams = j["providerParams"];
    if (const Json& r = j["root"]; r.isObject()) {
        s.root.enabled = true;
        for (const auto& p : r["path"].items()) s.root.path.points.push_back(vec3(p));
        s.root.path.interpolation = r.getStr("interpolation", "catmullRom") == "linear" ? PathInterpolation::Linear : PathInterpolation::CatmullRom;
        s.root.path.closed = r.getBool("closed");
        for (const auto& k : r["timing"].items()) s.root.timing.push_back({num(k, "t", 0), num(k, "d", 0)});
        const std::string f = r.getStr("facing", "path");
        s.root.facing = f == "fixed" ? FacingMode::Fixed : f == "lookAt" ? FacingMode::LookAt : FacingMode::Path;
        if (f != "path" && f != "fixed" && f != "lookAt") err("root.facing", "unknown facing mode '" + f + "'");
        s.root.yawOffset = num(r, "yawOffset", 0);
        s.root.fixedYaw = num(r, "yaw", 0);
        s.root.lookAt = vec3(r["lookAt"]);
        s.root.path.build();
    }
    for (const auto& e : j["effectors"].items()) {
        EffectorTrack t;
        t.id = e.getStr("id"); t.bone = e.getStr("bone"); t.role = e.getStr("role");
        const std::string sp = e.getStr("space", "world");
        t.space = sp == "root" ? EffectorSpace::Root : EffectorSpace::World;
        t.fade = num(e, "fade", 0.2f);
        for (const auto& k : e["keys"].items()) {
            EffectorKey key;
            key.time = num(k, "t", 0); key.position = vec3(k["position"]); key.rotation = quatOf(k["rotation"]);
            key.weight = num(k, "weight", 1); key.contact = k.getBool("contact");
            t.keys.push_back(key);
        }
        s.effectors.push_back(std::move(t));
    }
    for (const auto& p : j["keyPoses"].items()) {
        KeyPose k;
        k.id = p.getStr("id"); k.time = num(p, "t", 0); k.hold = num(p, "hold", 0);
        k.sourceClip = p.getStr("sourceClip"); k.sourceTime = num(p, "sourceTime", 0);
        for (const auto& b : p["bones"].items()) {
            KeyPoseBone bone;
            bone.bone = b.getStr("bone");
            bone.rotation = quatOf(b["rotation"]).value_or(quat{});
            if (b.has("translation")) bone.translation = vec3(b["translation"]);
            k.bones.push_back(std::move(bone));
        }
        s.keyPoses.push_back(std::move(k));
    }
    for (const auto& p : j["prompts"].items()) s.prompts.push_back({num(p, "start", 0), num(p, "end", 0), p.getStr("text")});
    for (const auto& c : j["clips"].items())
        s.clips.push_back({c.getStr("clip"), num(c, "start", 0), num(c, "offset", 0), num(c, "speed", 1), num(c, "weight", 1), c.getBool("loop", true)});
    for (const auto& nfy : j["notifies"].items()) s.notifies.push_back({num(nfy, "t", 0), nfy.getStr("name")});
    return s;
}

inline Json toJson(const MotionSequence& s) {
    using namespace detail;
    Json j = Json::object();
    j.set("version", Json::number(int64_t(s.version)));
    j.set("name", Json::string(s.name));
    j.set("duration", n(s.duration));
    j.set("fps", n(s.fps));
    if (!s.skeleton.empty()) j.set("skeleton", Json::string(s.skeleton));
    if (!s.profile.empty()) j.set("profile", Json::string(s.profile));
    if (s.seed) j.set("seed", Json::number(int64_t(s.seed)));
    j.set("provider", Json::string(s.provider));
    if (s.providerParams.isObject() && !s.providerParams.members().empty()) j.set("providerParams", s.providerParams);
    if (s.root.enabled) {
        Json r = Json::object(), pts = Json::array();
        for (auto p : s.root.path.points) pts.push(arr(p));
        r.set("path", pts);
        r.set("interpolation", Json::string(s.root.path.interpolation == PathInterpolation::Linear ? "linear" : "catmullRom"));
        if (s.root.path.closed) r.set("closed", Json::fromBool(true));
        if (!s.root.timing.empty()) {
            Json t = Json::array();
            for (auto k : s.root.timing) { Json o = Json::object(); o.set("t", n(k.time)); o.set("d", n(k.distance)); t.push(o); }
            r.set("timing", t);
        }
        r.set("facing", Json::string(facingName(s.root.facing)));
        if (s.root.yawOffset != 0) r.set("yawOffset", n(s.root.yawOffset));
        if (s.root.facing == FacingMode::Fixed) r.set("yaw", n(s.root.fixedYaw));
        if (s.root.facing == FacingMode::LookAt) r.set("lookAt", arr(s.root.lookAt));
        j.set("root", r);
    }
    if (!s.effectors.empty()) {
        Json a = Json::array();
        for (const auto& e : s.effectors) {
            Json o = Json::object(), keys = Json::array();
            o.set("id", Json::string(e.id));
            if (!e.bone.empty()) o.set("bone", Json::string(e.bone));
            if (!e.role.empty()) o.set("role", Json::string(e.role));
            o.set("space", Json::string(e.space == EffectorSpace::Root ? "root" : "world"));
            o.set("fade", n(e.fade));
            for (const auto& k : e.keys) {
                Json kj = Json::object();
                kj.set("t", n(k.time)); kj.set("position", arr(k.position));
                if (k.rotation) kj.set("rotation", arr(*k.rotation));
                if (k.weight != 1) kj.set("weight", n(k.weight));
                if (k.contact) kj.set("contact", Json::fromBool(true));
                keys.push(kj);
            }
            o.set("keys", keys);
            a.push(o);
        }
        j.set("effectors", a);
    }
    if (!s.keyPoses.empty()) {
        Json a = Json::array();
        for (const auto& k : s.keyPoses) {
            Json o = Json::object();
            o.set("id", Json::string(k.id)); o.set("t", n(k.time));
            if (k.hold > 0) o.set("hold", n(k.hold));
            if (!k.sourceClip.empty()) { o.set("sourceClip", Json::string(k.sourceClip)); o.set("sourceTime", n(k.sourceTime)); }
            if (!k.bones.empty()) {
                Json bones = Json::array();
                for (const auto& b : k.bones) {
                    Json bj = Json::object();
                    bj.set("bone", Json::string(b.bone)); bj.set("rotation", arr(b.rotation));
                    if (b.translation) bj.set("translation", arr(*b.translation));
                    bones.push(bj);
                }
                o.set("bones", bones);
            }
            a.push(o);
        }
        j.set("keyPoses", a);
    }
    if (!s.prompts.empty()) {
        Json a = Json::array();
        for (const auto& p : s.prompts) { Json o = Json::object(); o.set("start", n(p.start)); o.set("end", n(p.end)); o.set("text", Json::string(p.text)); a.push(o); }
        j.set("prompts", a);
    }
    if (!s.clips.empty()) {
        Json a = Json::array();
        for (const auto& c : s.clips) {
            Json o = Json::object();
            o.set("clip", Json::string(c.clip)); o.set("start", n(c.start)); o.set("offset", n(c.offset));
            o.set("speed", n(c.speed)); o.set("weight", n(c.weight)); o.set("loop", Json::fromBool(c.loop));
            a.push(o);
        }
        j.set("clips", a);
    }
    if (!s.notifies.empty()) {
        Json a = Json::array();
        for (const auto& nfy : s.notifies) { Json o = Json::object(); o.set("t", n(nfy.time)); o.set("name", Json::string(nfy.name)); a.push(o); }
        j.set("notifies", a);
    }
    return j;
}

} // namespace aiverse::animation::director
