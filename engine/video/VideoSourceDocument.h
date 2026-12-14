// REEL authored data (docs/video.md): a map / Studio entity's components.VideoSource object <-> VideoSource.
//   "VideoSource": {"path": "videos/intro.mp4", "autoplay": true, "loop": true, "muted": false, "positional": true,
//                   "volume": 1.0, "rate": 1.0, "screenMaterial": 0, "glow": 1.0}
// Only "path" is required. Numbers are stored as permille ints (no floats in the persisted component).
//   "VideoFullscreen": {"skippable": true, "fit": "contain" | "cover"}   (stage V5, next to a VideoSource)
#pragma once
#include "VideoComponents.h"
#include "engine/data/Json.h"
#include <cmath>
#include <stdexcept>

namespace aiverse::video {

inline constexpr const char* kVideoSourceDocumentKey = "VideoSource";

inline VideoSource readVideoSourceDocument(const Json& doc) {
    if (!doc.isObject()) throw std::runtime_error("VideoSource must be an object");
    VideoSource s;
    if (!doc["path"].isString()) throw std::runtime_error("VideoSource: path must be a string");
    s.path = doc.getStr("path");
    if (s.path.size() > 512 || s.path.find("..") != std::string::npos || (!s.path.empty() && (s.path[0] == '/' || s.path[0] == '\\')) ||
        s.path.find(':') != std::string::npos)
        throw std::runtime_error("VideoSource: path must be relative to the game content");
    auto flag = [&](const char* key, bool def) {
        if (!doc.has(key)) return def;
        if (doc[key].type() != Json::Type::Bool) throw std::runtime_error(std::string("VideoSource: ") + key + " must be true or false");
        return doc.getBool(key);
    };
    auto permille = [&](const char* key, int32_t def, double lo, double hi) {
        if (!doc.has(key)) return def;
        const double v = doc[key].toDouble();
        if (!doc[key].isNumber() || !std::isfinite(v) || v < lo || v > hi)
            throw std::runtime_error(std::string("VideoSource: ") + key + " out of range");
        return int32_t(std::llround(v * 1000.0));
    };
    s.autoplay = flag("autoplay", true);
    s.loop = flag("loop", false);
    s.muted = flag("muted", false);
    s.positional = flag("positional", false);
    s.volumePermille = permille("volume", 1000, 0, 4);
    s.ratePermille = permille("rate", 1000, 0.0625, 16);
    s.glowPermille = permille("glow", 1000, 0, 16);
    if (doc.has("screenMaterial")) {
        const int64_t m = doc["screenMaterial"].integer(-2);
        if (!doc["screenMaterial"].isNumber() || m < -1 || m > 255) throw std::runtime_error("VideoSource: screenMaterial must be -1..255");
        s.screenMaterial = int32_t(m);
    }
    return s;
}

inline Json writeVideoSourceDocument(const VideoSource& s) {
    Json o = Json::object();
    o.set("path", Json::string(s.path));
    o.set("autoplay", Json::fromBool(s.autoplay));
    o.set("loop", Json::fromBool(s.loop));
    o.set("muted", Json::fromBool(s.muted));
    o.set("positional", Json::fromBool(s.positional));
    o.set("volume", Json::number(double(s.volumePermille) / 1000.0, 3));
    o.set("rate", Json::number(double(s.ratePermille) / 1000.0, 3));
    o.set("screenMaterial", Json::number(int64_t(s.screenMaterial)));
    o.set("glow", Json::number(double(s.glowPermille) / 1000.0, 3));
    return o;
}

inline constexpr const char* kVideoFullscreenDocumentKey = "VideoFullscreen";

inline VideoFullscreen readVideoFullscreenDocument(const Json& doc) {
    if (!doc.isObject()) throw std::runtime_error("VideoFullscreen must be an object");
    VideoFullscreen f;
    if (doc.has("skippable")) {
        if (doc["skippable"].type() != Json::Type::Bool) throw std::runtime_error("VideoFullscreen: skippable must be true or false");
        f.skippable = doc.getBool("skippable");
    }
    if (doc.has("fit")) {
        const std::string fit = doc.getStr("fit");
        if (fit == "cover") f.fit = VideoFit::Cover;
        else if (fit != "contain") throw std::runtime_error("VideoFullscreen: fit must be \"contain\" or \"cover\"");
    }
    return f;
}

inline Json writeVideoFullscreenDocument(const VideoFullscreen& f) {
    Json o = Json::object();
    o.set("skippable", Json::fromBool(f.skippable));
    o.set("fit", Json::string(f.fit == VideoFit::Cover ? "cover" : "contain"));
    return o;
}

} // namespace aiverse::video
