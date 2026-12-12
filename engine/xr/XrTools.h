// AIVERSE XR · tool helpers for MCP ops and Studio (roadmap xr-ar, stage X10b): summaries and hit tests of recorded
// AR sessions, and the reference XR bindings as JSON. Pure functions over text and data, no device, no files: the
// editor op layer (apps/editor/core/XrOps.cpp) resolves paths inside the game folder and calls these.
//
// GPU-TWIN: exempt — tool-time inspection of small recordings; I/O code.
#pragma once

#include "engine/platform/EnhancedInputConfig.h"
#include "engine/platform/EnhancedInputPresets.h"
#include "engine/xr/ArSession.h"

#include <stdexcept>
#include <string>

namespace aiverse::xr {

inline const char* arPlaneKindName(ArPlaneKind k) {
    switch (k) {
    case ArPlaneKind::HorizontalUp: return "floor";
    case ArPlaneKind::HorizontalDown: return "ceiling";
    case ArPlaneKind::Vertical: return "wall";
    }
    return "floor";
}

// Summary of a recording: frame count, length, tracking over time, planes seen (largest extent per id), light.
// Throws std::runtime_error for text that is not an AIVERSE AR recording.
inline Json arRecordingInfo(const std::string& text) {
    ArRecordedBackend playback(text);
    if (playback.frameCount() == 0) throw std::runtime_error("not an AIVERSE AR recording (format aiverse-ar-recording v1) or no frames");
    const Json root = Json::parse(text);
    std::map<std::uint64_t, std::pair<ArPlaneKind, float>> planes;
    double trackedSeconds = 0, prevT = 0;
    bool prevTracked = false, light = false;
    for (const auto& fj : root["frames"].items()) {
        const ArFrame f = arFrameFromJson(fj);
        if (prevTracked) trackedSeconds += f.time - prevT;
        prevTracked = f.tracking == ArTracking::Tracking;
        prevT = f.time;
        light = light || f.light.valid;
        for (const auto& p : f.planes) {
            auto& e = planes[p.id];
            e.first = p.kind;
            e.second = std::max(e.second, p.extentX * p.extentZ);
        }
    }
    Json r = Json::object();
    r.set("frames", Json::number(int64_t(playback.frameCount())));
    r.set("seconds", Json::number(playback.length(), 3));
    r.set("trackedSeconds", Json::number(trackedSeconds, 3));
    r.set("light", Json::fromBool(light));
    Json list = Json::array();
    int counts[3] = {0, 0, 0};
    for (const auto& [id, e] : planes) {
        Json p = Json::object();
        p.set("id", Json::number(int64_t(id)));
        p.set("kind", Json::string(arPlaneKindName(e.first)));
        p.set("maxArea", Json::number(double(e.second), 3));
        list.push(std::move(p));
        counts[int(e.first)]++;
    }
    r.set("planes", std::move(list));
    r.set("summary", Json::string(std::to_string(playback.frameCount()) + " frames, " + std::to_string(planes.size()) + " planes (" +
                                  std::to_string(counts[0]) + " floor, " + std::to_string(counts[2]) + " wall, " +
                                  std::to_string(counts[1]) + " ceiling)"));
    return r;
}

// Hit test a ray against the planes the recording has at `time` (as a game placing an object would).
inline Json arRecordingHit(const std::string& text, double time, XrVec3 origin, XrVec3 direction) {
    ArSession session(std::make_unique<ArRecordedBackend>(text));
    if (!session.start()) throw std::runtime_error("not an AIVERSE AR recording (format aiverse-ar-recording v1) or no frames");
    session.update(time);
    const float n = std::sqrt(direction.x * direction.x + direction.y * direction.y + direction.z * direction.z);
    if (!(n > 1e-6f)) throw std::runtime_error("direction must be a non-zero vector");
    direction = {direction.x / n, direction.y / n, direction.z / n};
    const auto hits = session.hitTest(origin, direction);
    Json r = Json::object();
    r.set("time", Json::number(session.time(), 3));
    r.set("planes", Json::number(int64_t(session.planes().size())));
    Json list = Json::array();
    for (const auto& h : hits) {
        Json j = Json::object();
        j.set("plane", Json::number(int64_t(h.plane)));
        j.set("kind", Json::string(arPlaneKindName(h.kind)));
        j.set("distance", Json::number(double(h.distance), 4));
        Json pt = Json::array();
        for (float v : {h.pose.position.x, h.pose.position.y, h.pose.position.z}) pt.push(Json::number(double(v), 4));
        j.set("point", std::move(pt));
        list.push(std::move(j));
    }
    r.set("hits", std::move(list));
    r.set("summary", Json::string(hits.empty() ? "no plane hit" : std::string("hit ") + arPlaneKindName(hits[0].kind) + " " +
                                  std::to_string(hits[0].plane)));
    return r;
}

// The reference XR bindings (contexts XR.Locomotion / XR.Interaction / XR.UI) in InputFlow JSON form.
inline Json xrReferenceBindings() {
    return platform::enhanced_config::writeAsset(platform::enhanced_presets::xrReference());
}

} // namespace aiverse::xr
