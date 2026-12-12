#pragma once
// MIMIC (video mocap) — reading and writing face tracks (blendshape scores).
//
// GPU-TWIN: exempt — file parsing and serialisation (I/O, control).
#include "FaceCapture.h"
#include "../../data/Json.h"

namespace aiverse::animation::capture {

struct FaceImportResult { bool ok = false; std::string error; std::string detected; FaceTrack track; };

namespace face_detail {
inline float num(const Json& j, float def = 0) { return j.isNumber() ? float(j.toDouble(def)) : def; }
inline float frameTime(const Json& f, size_t i, float fps) {
    for (const char* k : {"t", "time", "timestamp"}) if (f[k].isNumber()) return num(f[k]);
    if (f["timestamp_ms"].isNumber()) return num(f["timestamp_ms"]) * 0.001f;
    return float(i) / (fps > 0 ? fps : 30.f);
}
// Category list [{"categoryName"|"category_name"|"name", "score"}] or a map {"jawOpen": 0.2}.
inline bool readScores(const Json& j, std::array<float, kFaceChannelCount>& out) {
    bool any = false;
    if (j.isArray()) {
        const Json& list = j.size() && j[size_t(0)].isArray() ? j[size_t(0)] : j;   // MediaPipe: one list per face
        for (const Json& c : list.items()) {
            std::string name = c["categoryName"].str();
            if (name.empty()) name = c["category_name"].str();
            if (name.empty()) name = c["name"].str();
            const int k = findFaceChannel(name);
            if (k >= 0) { out[size_t(k)] = std::clamp(num(c["score"]), 0.f, 1.f); any = true; }
        }
    } else if (j.isObject()) {
        for (const auto& [name, v] : j.members()) {
            const int k = findFaceChannel(name);
            if (k >= 0 && v.isNumber()) { out[size_t(k)] = std::clamp(num(v), 0.f, 1.f); any = true; }
        }
    }
    return any;
}
} // namespace face_detail

inline FaceImportResult parseFaceJson(const Json& doc, float fps = 30) {
    using namespace face_detail;
    FaceImportResult r;
    r.track.fps = fps;
    if (doc.isObject() && doc["format"].str() == "aiverse.face") {
        r.detected = "aiverse";
        r.track.fps = num(doc["fps"], fps);
        std::vector<int> slot;
        for (const Json& n : doc["channels"].items()) slot.push_back(findFaceChannel(n.str()));
        size_t i = 0;
        for (const Json& f : doc["frames"].items()) {
            FaceCaptureFrame ff; ff.time = frameTime(f, i++, r.track.fps); ff.confidence = num(f["c"], 1.f);
            const Json& v = f["v"];
            for (size_t k = 0; k < slot.size() && k < v.size(); ++k) if (slot[k] >= 0) ff.value[size_t(slot[k])] = num(v[k]);
            r.track.frames.push_back(ff);
        }
        r.track.source = "aiverse";
    } else {
        const Json* frames = doc.isArray() ? &doc : (doc.isObject() && doc["frames"].isArray() ? &doc["frames"] : nullptr);
        if (!frames) { r.error = "unrecognised face file"; return r; }
        r.detected = "blendshapes";
        r.track.source = "blendshapes";
        size_t i = 0;
        for (const Json& f : frames->items()) {
            FaceCaptureFrame ff; ff.time = frameTime(f, i++, fps);
            bool ok = false;
            for (const char* k : {"faceBlendshapes", "face_blendshapes", "blendshapes", "blendShapes"})
                if (!f[k].isNull()) { ok = readScores(f[k], ff.value); break; }
            ff.confidence = ok ? 1.f : 0.f;
            r.track.frames.push_back(ff);
        }
    }
    r.ok = !r.track.frames.empty();
    if (!r.ok) r.error = "no frames";
    return r;
}
inline FaceImportResult parseFaceJson(const std::string& text, float fps = 30) {
    try { return parseFaceJson(Json::parse(text), fps); }
    catch (const std::exception& e) { FaceImportResult r; r.error = std::string("invalid JSON: ") + e.what(); return r; }
}

inline Json toJson(const FaceTrack& t) {
    Json j = Json::object();
    j.set("format", Json::string("aiverse.face"));
    j.set("version", Json::number(int64_t(1)));
    j.set("fps", Json::number(double(t.fps), 3));
    Json names = Json::array();
    for (const char* n : kFaceChannelNames) names.push(Json::string(n));
    j.set("channels", names);
    Json frames = Json::array();
    for (const auto& f : t.frames) {
        Json fj = Json::object();
        fj.set("t", Json::number(double(f.time), 5));
        fj.set("c", Json::number(double(f.confidence), 3));
        Json v = Json::array();
        for (float x : f.value) v.push(Json::number(double(x), 4));
        fj.set("v", v);
        frames.push(fj);
    }
    j.set("frames", frames);
    return j;
}

} // namespace aiverse::animation::capture
