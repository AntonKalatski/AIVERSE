// Authored splat scene (docs/splats.md, stage G5): a map / Studio entity's components.SplatScene object <-> SplatScene.
//   "SplatScene": {"path": "scans/room.aspl", "offset": [0, 0, 0], "rotation": [0, 0, 0], "scale": 1.0,
//                  "lodBias": 1.0, "visible": true}
// Only "path" is required. offset in metres, rotation in degrees (yaw, pitch, roll). Stored as integers.
#pragma once
#include "SplatComponents.h"
#include "engine/data/Json.h"
#include <cmath>
#include <stdexcept>

namespace aiverse::render::splat {

inline constexpr const char* kSplatSceneDocumentKey = "SplatScene";

inline SplatScene readSplatSceneDocument(const Json& doc) {
    if (!doc.isObject()) throw std::runtime_error("SplatScene must be an object");
    SplatScene s;
    if (!doc["path"].isString()) throw std::runtime_error("SplatScene: path must be a string");
    s.path = doc.getStr("path");
    if (s.path.empty() || s.path.size() > 512 || s.path.find("..") != std::string::npos || s.path[0] == '/' ||
        s.path[0] == '\\' || s.path.find(':') != std::string::npos)
        throw std::runtime_error("SplatScene: path must be relative to the game content");
    auto number = [&](const Json& v, const char* what, double lo, double hi) {
        const double x = v.toDouble();
        if (!v.isNumber() || !std::isfinite(x) || x < lo || x > hi)
            throw std::runtime_error(std::string("SplatScene: ") + what + " out of range");
        return x;
    };
    auto triple = [&](const char* key, double lo, double hi, double unit, int32_t* out) {
        if (!doc.has(key)) return;
        const Json& a = doc[key];
        if (!a.isArray() || a.size() != 3) throw std::runtime_error(std::string("SplatScene: ") + key + " must be [x, y, z]");
        for (int k = 0; k < 3; ++k) out[k] = int32_t(std::llround(number(a[size_t(k)], key, lo, hi) * unit));
    };
    triple("offset", -1.0e6, 1.0e6, 1000.0, s.offsetMm);
    triple("rotation", -3600.0, 3600.0, 1000.0, s.rotationMilliDeg);
    if (doc.has("scale")) s.scalePermille = int32_t(std::llround(number(doc["scale"], "scale", 0.001, 1000.0) * 1000.0));
    if (doc.has("lodBias")) s.lodBiasPermille = int32_t(std::llround(number(doc["lodBias"], "lodBias", 0.0, 1000.0) * 1000.0));
    if (doc.has("visible")) {
        if (doc["visible"].type() != Json::Type::Bool) throw std::runtime_error("SplatScene: visible must be true or false");
        s.visible = doc.getBool("visible");
    }
    return s;
}

inline Json writeSplatSceneDocument(const SplatScene& s) {
    Json o = Json::object();
    o.set("path", Json::string(s.path));
    auto triple = [](const int32_t* v) {
        Json a = Json::array();
        for (int k = 0; k < 3; ++k) a.push(Json::number(double(v[k]) / 1000.0, 3));
        return a;
    };
    o.set("offset", triple(s.offsetMm));
    o.set("rotation", triple(s.rotationMilliDeg));
    o.set("scale", Json::number(double(s.scalePermille) / 1000.0, 3));
    o.set("lodBias", Json::number(double(s.lodBiasPermille) / 1000.0, 3));
    o.set("visible", Json::fromBool(s.visible));
    return o;
}

} // namespace aiverse::render::splat
