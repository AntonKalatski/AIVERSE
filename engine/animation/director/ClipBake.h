#pragma once
// Motion Director: turn sampled poses into a clip and a clip into the authoring-document clip format
// (tools/modeling: {"id", "channels":[{"node","path","interpolation","times","values":[[...]]}]}).
// Shared by providers, the retarget operation and the editor bake path.
#include "../../data/Json.h"
#include "../../render/Animation.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace aiverse::animation::director {

inline float bakeFrameTime(size_t frame, float duration, float fps) { return std::min(duration, float(double(frame) / fps)); }

// One Linear channel per node and path that moves away from `bind` in any frame. Rotation signs are kept continuous
// so linear interpolation takes the short arc.
inline render::AnimClip posesToClip(const std::string& name, float duration, float fps, const render::Model& m,
                                    const render::Pose& bind, const std::vector<render::Pose>& frames) {
    render::AnimClip clip;
    clip.name = name.empty() ? "motion" : name;
    clip.duration = duration;
    clip.sourceFps = fps;
    constexpr float eps = 1e-6f;
    for (size_t n = 0; n < m.nodes.size() && n < bind.size(); ++n) {
        bool movesT = false, movesR = false, movesS = false;
        for (const auto& p : frames) {
            const auto &a = p[n], &b = bind[n];
            movesT |= render::length(a.t - b.t) > eps;
            movesR |= std::abs(std::abs(render::dot(a.r, b.r)) - 1.f) > eps;
            movesS |= render::length(a.s - b.s) > eps;
        }
        auto channel = [&](render::AnimChannel::Path path, uint8_t comps) {
            render::AnimChannel c;
            c.node = int(n); c.path = path; c.interp = render::AnimChannel::Linear; c.comps = comps;
            c.times.reserve(frames.size()); c.values.reserve(frames.size() * comps);
            render::quat prev = bind[n].r;
            for (size_t f = 0; f < frames.size(); ++f) {
                c.times.push_back(bakeFrameTime(f, duration, fps));
                const auto& p = frames[f][n];
                if (path == render::AnimChannel::Rotation) {
                    render::quat q = p.r;
                    if (render::dot(q, prev) < 0) q = {-q.x, -q.y, -q.z, -q.w};
                    prev = q;
                    c.values.insert(c.values.end(), {q.x, q.y, q.z, q.w});
                } else {
                    const render::float3 v = path == render::AnimChannel::Translation ? p.t : p.s;
                    c.values.insert(c.values.end(), {v.x, v.y, v.z});
                }
            }
            clip.channels.push_back(std::move(c));
        };
        if (movesT) channel(render::AnimChannel::Translation, 3);
        if (movesR) channel(render::AnimChannel::Rotation, 4);
        if (movesS) channel(render::AnimChannel::Scale, 3);
    }
    return clip;
}

inline size_t clipKeyCount(const render::AnimClip& clip) {
    size_t n = 0;
    for (const auto& c : clip.channels) n += c.times.size();
    return n;
}

// Authoring-document clip (Linear and Step channels; cubic clips are not produced by Motion Director).
inline Json clipToAuthoringJson(const render::AnimClip& clip, const render::Model& m, const std::string& id) {
    Json out = Json::object(), channels = Json::array();
    out.set("id", Json::string(id));
    for (const auto& c : clip.channels) {
        if (c.node < 0 || size_t(c.node) >= m.nodes.size() || c.path == render::AnimChannel::Weights) continue;
        Json ch = Json::object(), times = Json::array(), values = Json::array();
        ch.set("node", Json::string(m.nodes[size_t(c.node)].name));
        ch.set("path", Json::string(c.path == render::AnimChannel::Translation ? "translation"
                                    : c.path == render::AnimChannel::Scale     ? "scale" : "rotation"));
        ch.set("interpolation", Json::string(c.interp == render::AnimChannel::Step ? "step" : "linear"));
        const size_t comps = c.path == render::AnimChannel::Rotation ? 4 : 3;
        for (size_t k = 0; k < c.times.size(); ++k) {
            times.push(Json::number(double(c.times[k]), 6));
            Json v = Json::array();
            for (size_t i = 0; i < comps && k * comps + i < c.values.size(); ++i) v.push(Json::number(double(c.values[k * comps + i]), 6));
            values.push(v);
        }
        ch.set("times", times);
        ch.set("values", values);
        channels.push(ch);
    }
    out.set("channels", channels);
    return out;
}

// Inverse of clipToAuthoringJson for clips that come from outside (external providers): channels name nodes by
// name, "linear" or "step" interpolation, times strictly increasing within [0, duration]. Rejects unknown nodes and
// malformed values instead of skipping them.
inline bool clipFromAuthoringJson(const Json& j, const render::Model& m, float duration, render::AnimClip& out, std::string& error) {
    out = {};
    out.name = j.getStr("id", "motion");
    out.duration = duration;
    if (!j["channels"].isArray()) { error = "clip has no channels array"; return false; }
    constexpr size_t kMaxKeys = 1u << 22;
    size_t total = 0;
    for (const auto& ch : j["channels"].items()) {
        const std::string node = ch.getStr("node"), path = ch.getStr("path"), interp = ch.getStr("interpolation", "linear");
        render::AnimChannel c;
        c.node = -1;
        for (size_t n = 0; n < m.nodes.size(); ++n) if (m.nodes[n].name == node) { c.node = int(n); break; }
        if (c.node < 0) { error = "clip channel names unknown node '" + node + "'"; return false; }
        if (path == "translation") c.path = render::AnimChannel::Translation;
        else if (path == "rotation") c.path = render::AnimChannel::Rotation;
        else if (path == "scale") c.path = render::AnimChannel::Scale;
        else { error = "clip channel path must be translation, rotation or scale"; return false; }
        if (interp == "step") c.interp = render::AnimChannel::Step;
        else if (interp == "linear") c.interp = render::AnimChannel::Linear;
        else { error = "clip channel interpolation must be linear or step"; return false; }
        const size_t comps = c.path == render::AnimChannel::Rotation ? 4 : 3;
        c.comps = uint8_t(comps);
        const Json &times = ch["times"], &values = ch["values"];
        if (!times.isArray() || !values.isArray() || times.size() == 0 || times.size() != values.size()) {
            error = "clip channel '" + node + "' needs equal non-empty times and values"; return false;
        }
        total += times.size();
        if (total > kMaxKeys) { error = "clip has too many keys"; return false; }
        for (size_t k = 0; k < times.size(); ++k) {
            const float t = float(times[k].toDouble(-1));
            if (!(t >= 0 && t <= duration + 1e-4f) || (!c.times.empty() && t <= c.times.back())) {
                error = "clip channel '" + node + "' times must increase within the duration"; return false;
            }
            c.times.push_back(t);
            const Json& v = values[k];
            if (!v.isArray() || v.size() != comps) { error = "clip channel '" + node + "' value has the wrong size"; return false; }
            for (size_t i = 0; i < comps; ++i) {
                const double x = v[i].toDouble(NAN);
                if (!std::isfinite(x)) { error = "clip channel '" + node + "' has a non-finite value"; return false; }
                c.values.push_back(float(x));
            }
        }
        out.channels.push_back(std::move(c));
    }
    return true;
}

} // namespace aiverse::animation::director
