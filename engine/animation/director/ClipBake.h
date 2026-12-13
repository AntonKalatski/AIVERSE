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

} // namespace aiverse::animation::director
