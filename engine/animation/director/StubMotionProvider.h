#pragma once
// Motion Director built-in provider "director.stub": produces a clip that satisfies a sequence without a learned model.
//
// Per frame:
//   1. base pose — bind pose, then active reference clips (speed-matched to the root path when a reference speed is
//      known: AnimClip::rootSpeed or providerParams.referenceSpeed[clip]);
//   2. key poses — the two neighbouring key poses (bones or a sampled clip) are applied over the base and blended with
//      an eased weight; holds keep a pose;
//   3. root — the root bone follows the path (horizontal clip root motion is replaced by the path), yaw from facing;
//   4. effectors — pelvis/root targets translate the bone, limb targets use the engine two-bone IK
//      (render::solveTwoBoneIK, keeping the current bend plane), optional end rotation; contact keys hold position.
// Every key time is measured afterwards and reported in MotionResult::constraints.
//
// Prompts are ignored (capabilities.prompts = false). Deterministic for a given request.
// GPU-TWIN: pending — the batched per-frame evaluation gets its GPU twin in Motion Director stage G6 (tolerance check,
// presentation data). Until then this is the CPU reference.
#include "ClipBake.h"
#include "MotionProvider.h"
#include <cmath>
#include <optional>
#include <set>

namespace aiverse::animation::director {

namespace stub_detail {

inline render::quat conjugate(render::quat q) { return {-q.x, -q.y, -q.z, q.w}; }
inline render::float3 positionOf(const render::mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }
inline float angleBetween(render::quat a, render::quat b) {
    return 2.f * std::acos(std::clamp(std::abs(render::dot(render::qnormalize(a), render::qnormalize(b))), 0.f, 1.f));
}

// Resolves a bone by hierarchy path ("root/hips/spine"), plain node name, or humanoid role through `roles`.
class BoneResolver {
public:
    BoneResolver(const render::Model& m, std::map<std::string, std::string> roles,
                 const std::function<std::map<std::string, std::string>(const render::Model&)>& suggest = {})
        : model_(m), roles_(std::move(roles)) {
        if (roles_.empty() && suggest) {
            try { roles_ = suggest(m); } catch (const std::exception&) {}   // unnamed or cyclic hierarchies: no suggestions
        }
    }
    int find(const std::string& bone, const std::string& role = {}) const {
        if (!bone.empty()) {
            if (bone.find('/') != std::string::npos) {
                for (size_t i = 0; i < model_.nodes.size(); ++i) if (pathOf(int(i)) == bone) return int(i);
                return -1;
            }
            int hit = -1;
            for (size_t i = 0; i < model_.nodes.size(); ++i)
                if (model_.nodes[i].name == bone) { if (hit >= 0) return -2; hit = int(i); }   // -2: ambiguous
            if (hit == -1) if (auto it = roles_.find(bone); it != roles_.end() && it->second != bone) return find(it->second);
            return hit;
        }
        if (!role.empty()) {
            auto it = roles_.find(role);
            return it == roles_.end() ? -1 : find(it->second);
        }
        return -1;
    }
    std::string roleOf(int node) const {
        for (const auto& [role, path] : roles_) if (find(path) == node) return role;
        return {};
    }
private:
    // "root/hips/spine" for a node; empty for unnamed or cyclic hierarchies (same spelling as GenericRetarget bonePath).
    std::string pathOf(int node) const {
        std::string path;
        for (size_t visited = 0; node >= 0; ++visited) {
            if (size_t(node) >= model_.nodes.size() || visited > model_.nodes.size()) return {};
            const auto& n = model_.nodes[size_t(node)];
            if (n.name.empty()) return {};
            path = path.empty() ? n.name : n.name + "/" + path;
            node = n.parent;
        }
        return path;
    }
    const render::Model& model_;
    std::map<std::string, std::string> roles_;
};

struct ResolvedKeyPose { std::vector<std::pair<int, const KeyPoseBone*>> bones; const render::AnimClip* clip = nullptr; };
enum class EffectorMode : uint8_t { Translate, TwoBone, RotateOnly };
struct ResolvedEffector { const EffectorTrack* track = nullptr; int bone = -1, mid = -1, top = -1; EffectorMode mode = EffectorMode::RotateOnly; };

} // namespace stub_detail

class StubMotionProvider final : public MotionProvider {
public:
    static constexpr float kEffectorTolerance = 0.01f;   // metres
    static constexpr float kKeyPoseTolerance = 0.02f;    // radians

    ProviderInfo info() const override {
        ProviderInfo i;
        i.id = "director.stub"; i.name = "Interpolation + IK (built-in)"; i.version = "1";
        i.capabilities.rootPath = i.capabilities.keyPoses = i.capabilities.effectors = true;
        i.capabilities.referenceClips = i.capabilities.deterministic = true;
        return i;
    }

    MotionResult generate(const MotionRequest& request, MotionProgress* progress = nullptr) const override {
        using namespace stub_detail;
        MotionResult r;
        if (!request.sequence || !request.skeleton) { r.error = "request needs a sequence and a skeleton"; return r; }
        const MotionSequence& s = *request.sequence;
        const render::Model& m = *request.skeleton;
        if (m.nodes.empty() || m.order.size() != m.nodes.size()) { r.error = "skeleton has no nodes or no evaluation order"; return r; }
        const size_t frames = s.frameCount();
        if (frames < 2) { r.error = "sequence needs a positive duration and fps"; return r; }
        auto clipNamed = [&](const std::string& name) -> const render::AnimClip* {
            if (request.clip) return request.clip(name);
            for (const auto& c : m.clips) if (c.name == name) return &c;
            return nullptr;
        };
        BoneResolver bones(m, request.roles, request.suggestRoles);

        // Resolve everything up front; unresolved names are errors, never silent skips.
        auto fail = [&](std::string path, std::string message) {
            r.diagnostics.push_back({path, message});
            if (r.error.empty()) r.error = path + ": " + message;
        };
        std::vector<const render::AnimClip*> refClips;
        for (size_t i = 0; i < s.clips.size(); ++i) {
            refClips.push_back(clipNamed(s.clips[i].clip));
            if (!refClips.back()) fail("clips[" + std::to_string(i) + "].clip", "clip '" + s.clips[i].clip + "' not found");
        }
        std::vector<ResolvedKeyPose> keyPoses(s.keyPoses.size());
        for (size_t k = 0; k < s.keyPoses.size(); ++k) {
            const KeyPose& kp = s.keyPoses[k];
            if (!kp.sourceClip.empty()) {
                keyPoses[k].clip = clipNamed(kp.sourceClip);
                if (!keyPoses[k].clip) fail("keyPoses[" + std::to_string(k) + "].sourceClip", "clip '" + kp.sourceClip + "' not found");
            }
            for (size_t b = 0; b < kp.bones.size(); ++b) {
                const int node = bones.find(kp.bones[b].bone);
                if (node < 0) fail("keyPoses[" + std::to_string(k) + "].bones[" + std::to_string(b) + "].bone",
                                   node == -2 ? "bone name is ambiguous, use the hierarchy path" : "bone '" + kp.bones[b].bone + "' not found");
                else keyPoses[k].bones.push_back({node, &kp.bones[b]});
            }
        }
        int rootBone = -1;
        if (const std::string name = s.providerParams.getStr("rootBone"); !name.empty()) {
            rootBone = bones.find(name);
            if (rootBone < 0) fail("providerParams.rootBone", "bone '" + name + "' not found");
        } else {
            rootBone = bones.find({}, "Root");
            if (rootBone < 0) for (size_t i = 0; i < m.nodes.size(); ++i) if (m.nodes[i].parent < 0) { rootBone = int(i); break; }
        }
        std::vector<ResolvedEffector> effectors;
        for (size_t e = 0; e < s.effectors.size(); ++e) {
            const EffectorTrack& tr = s.effectors[e];
            ResolvedEffector re; re.track = &tr;
            re.bone = bones.find(tr.bone, tr.role);
            if (re.bone < 0) { fail("effectors[" + std::to_string(e) + "]", re.bone == -2 ? "bone name is ambiguous" : "bone or role not found"); continue; }
            const std::string role = tr.role.empty() ? bones.roleOf(re.bone) : tr.role;
            re.mid = m.nodes[size_t(re.bone)].parent;
            re.top = re.mid >= 0 ? m.nodes[size_t(re.mid)].parent : -1;
            if (re.bone == rootBone || role == "Hips" || role == "Root") re.mode = EffectorMode::Translate;
            else if (re.top >= 0) re.mode = EffectorMode::TwoBone;
            effectors.push_back(re);
        }
        if (!r.error.empty()) return r;
        // Pelvis first so limbs reach from where the pelvis ends up.
        std::stable_sort(effectors.begin(), effectors.end(), [](const ResolvedEffector& a, const ResolvedEffector& b) {
            return a.mode == EffectorMode::Translate && b.mode != EffectorMode::Translate;
        });

        render::Pose bind, pose, poseA, poseB;
        render::bindPose(m, bind);
        std::vector<render::mat4> world;
        std::vector<render::Pose> out(frames);
        std::vector<float> phase(s.clips.size(), 0.f);
        const float dt = 1.f / s.fps;
        float prevDistance = s.root.enabled ? rootDistanceAt(s.root, s.duration, 0.f) : 0.f;

        auto applyKeyPose = [&](size_t k, render::Pose& p) {
            if (keyPoses[k].clip) render::sampleClip(*keyPoses[k].clip, s.keyPoses[k].sourceTime, p, 1.f);
            for (const auto& [node, kb] : keyPoses[k].bones) {
                p[size_t(node)].r = render::qnormalize(kb->rotation);
                if (kb->translation) p[size_t(node)].t = *kb->translation;
            }
        };
        auto rootSpace = [&](const RootSample& root, render::float3 local) {
            return root.position + render::quat::axisAngle({0, 1, 0}, root.yaw).rotate(local);
        };

        for (size_t f = 0; f < frames; ++f) {
            if (progress && progress->cancelled()) { r.cancelled = true; r.error = "cancelled"; return r; }
            const float t = s.frameTime(f);
            pose = bind;
            // 1. reference clips
            const float distance = s.root.enabled ? rootDistanceAt(s.root, s.duration, t) : 0.f;
            const float pathSpeed = f > 0 ? (distance - prevDistance) / dt : 0.f;
            prevDistance = distance;
            for (size_t c = 0; c < s.clips.size(); ++c) {
                const ClipReference& ref = s.clips[c];
                const render::AnimClip& clip = *refClips[c];
                if (t + 1e-6f < ref.start) continue;
                float rate = ref.speed;
                const float refSpeed = clip.rootSpeed > 0 ? clip.rootSpeed
                                                          : float(s.providerParams["referenceSpeed"][ref.clip].toDouble(0));
                if (s.root.enabled && refSpeed > 0) rate *= pathSpeed / refSpeed;
                if (f > 0 && t - dt + 1e-6f >= ref.start) phase[c] += dt * rate;
                float ct = ref.offset + phase[c];
                if (clip.duration > 0) ct = ref.loop ? std::fmod(std::fmod(ct, clip.duration) + clip.duration, clip.duration)
                                                     : std::clamp(ct, 0.f, clip.duration);
                render::sampleClip(clip, ct, pose, ref.weight);
            }
            // 2. key poses
            const KeyPoseBlend kb = keyPoseBlendAt(s, t);
            if (kb.a) {
                const size_t ia = size_t(kb.a - s.keyPoses.data()), ib = size_t(kb.b - s.keyPoses.data());
                poseA = pose; applyKeyPose(ia, poseA);
                if (ia == ib || kb.alpha <= 0) pose = poseA;
                else {
                    poseB = pose; applyKeyPose(ib, poseB);
                    for (size_t n = 0; n < pose.size(); ++n) {
                        pose[n].t = render::lerp(poseA[n].t, poseB[n].t, kb.alpha);
                        pose[n].r = render::slerp(poseA[n].r, poseB[n].r, kb.alpha);
                        pose[n].s = render::lerp(poseA[n].s, poseB[n].s, kb.alpha);
                    }
                }
            }
            // 3. root
            const RootSample root = sampleRoot(s, t);
            if (s.root.enabled && rootBone >= 0) {
                auto& rp = pose[size_t(rootBone)];
                const auto& rb = bind[size_t(rootBone)];
                rp.t = {rb.t.x + root.position.x, rp.t.y + root.position.y, rb.t.z + root.position.z};
                rp.r = render::qnormalize(render::quat::axisAngle({0, 1, 0}, root.yaw) * rp.r);
            }
            // 4. effectors
            render::worldMatrices(m, pose, world);
            for (const auto& e : effectors) {
                const EffectorSample es = sampleEffector(*e.track, t);
                if (!es.active || es.weight <= 0) continue;
                const render::float3 target = e.track->space == EffectorSpace::Root ? rootSpace(root, es.position) : es.position;
                const size_t b = size_t(e.bone);
                if (e.mode == EffectorMode::Translate) {
                    const render::float3 delta = (target - positionOf(world[b])) * es.weight;
                    const int parent = m.nodes[b].parent;
                    const render::quat parentRot = parent >= 0 ? render::rotationOf(world[size_t(parent)]) : render::quat{};
                    pose[b].t += conjugate(parentRot).rotate(delta);
                    render::worldMatrices(m, pose, world);
                } else if (e.mode == EffectorMode::TwoBone) {
                    const render::float3 pa = positionOf(world[size_t(e.top)]), pb = positionOf(world[size_t(e.mid)]),
                                         pc = positionOf(world[b]);
                    const render::float3 pole = pb + (pb - (pa + pc) * 0.5f);   // keep the current bend plane
                    render::solveTwoBoneIK(m, pose, world, e.top, e.mid, e.bone, target, pole, es.weight);
                }
                if (es.rotation) {
                    const int parent = m.nodes[b].parent;
                    const render::quat parentRot = parent >= 0 ? render::rotationOf(world[size_t(parent)]) : render::quat{};
                    const render::quat want = e.track->space == EffectorSpace::Root
                                                  ? render::quat::axisAngle({0, 1, 0}, root.yaw) * *es.rotation : *es.rotation;
                    pose[b].r = render::slerp(pose[b].r, render::qnormalize(conjugate(parentRot) * want), es.weight);
                    render::worldMatrices(m, pose, world);
                }
            }
            // measurements at key times
            measure(s, m, effectors, keyPoses, rootBone, root, world, pose, f, t, rootSpace, r);
            out[f] = pose;
            if (progress) progress->set(float(f + 1) / float(frames));
        }
        r.clip = posesToClip(s.name, s.duration, s.fps, m, bind, out);
        r.notifies = s.notifies;
        r.ok = true;
        return r;
    }

private:
    template<class RootSpace>
    static void measure(const MotionSequence& s, const render::Model& m, const std::vector<stub_detail::ResolvedEffector>& effectors,
                        const std::vector<stub_detail::ResolvedKeyPose>& keyPoses, int rootBone, const RootSample& root,
                        const std::vector<render::mat4>& world, const render::Pose& pose, size_t frame, float t,
                        RootSpace rootSpace, MotionResult& r) {
        using namespace stub_detail;
        const float half = 0.5f / s.fps;
        auto atKey = [&](float keyTime) { return std::abs(keyTime - t) <= half && size_t(std::lround(double(keyTime) * s.fps)) == frame; };
        for (const auto& e : effectors) {
            for (const auto& k : e.track->keys) {
                if (!atKey(k.time) || k.weight < 0.999f) continue;
                const render::float3 target = e.track->space == EffectorSpace::Root ? rootSpace(root, k.position) : k.position;
                const float err = render::length(positionOf(world[size_t(e.bone)]) - target);
                r.constraints.push_back({"effector", e.track->id, k.time, err, err <= kEffectorTolerance});
                r.maxEffectorError = std::max(r.maxEffectorError, err);
            }
        }
        for (size_t k = 0; k < s.keyPoses.size(); ++k) {
            if (!atKey(s.keyPoses[k].time) || keyPoses[k].bones.empty()) continue;
            float err = 0;
            for (const auto& [node, kb] : keyPoses[k].bones)
                if (node != rootBone) err = std::max(err, angleBetween(pose[size_t(node)].r, kb->rotation));
            r.constraints.push_back({"keyPose", s.keyPoses[k].id, s.keyPoses[k].time, err, err <= kKeyPoseTolerance});
            r.maxKeyPoseError = std::max(r.maxKeyPoseError, err);
        }
        if (s.root.enabled && rootBone >= 0 && m.nodes[size_t(rootBone)].parent < 0) {
            const render::float3 p = positionOf(world[size_t(rootBone)]);
            const render::float3 bindT = m.nodes[size_t(rootBone)].t;
            const float err = std::hypot(p.x - (bindT.x + root.position.x), p.z - (bindT.z + root.position.z));
            r.maxRootError = std::max(r.maxRootError, err);
        }
    }
};

inline void registerBuiltinMotionProviders(MotionProviderRegistry& registry = MotionProviderRegistry::global()) {
    registry.add(std::make_shared<StubMotionProvider>());
}

} // namespace aiverse::animation::director
