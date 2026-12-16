// XR and phone AR tool ops (engine/xr/XrTools.h): xr_bindings returns the reference XR bindings in InputFlow JSON;
// xr_ar_recording_info and xr_ar_recording_hit inspect recorded AR sessions (format aiverse-ar-recording v1) inside
// the open game, so agents can check a recording and place content on its planes without a phone. All read-only.
#include "XrOps.h"

#include "engine/xr/XrTools.h"
#include "WorldInspect.h"

#include <cmath>
#include <filesystem>
#include <limits>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace aiverse::editor {
namespace {
namespace fs = std::filesystem;

std::string readRecording(const Workspace& w, const std::string& relative) {
    if (w.project.dir.empty()) throw std::runtime_error("no game is open: call open_game first");
    const fs::path rel(relative);
    if (relative.empty() || rel.is_absolute() || *rel.begin() == "..") throw std::runtime_error("path must stay inside the game folder: " + relative);
    const fs::path root = fs::weakly_canonical(w.project.dir), p = fs::weakly_canonical(root / rel);
    const fs::path inside = p.lexically_relative(root);
    if (inside.empty() || *inside.begin() == "..") throw std::runtime_error("path must stay inside the game folder: " + relative);
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + relative);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

xr::XrVec3 vec3(const Json& a, const char* name) {
    if (!a.isArray() || a.size() != 3) throw std::runtime_error(std::string(name) + " must be [x, y, z]");
    for (const auto& coordinate : a.items()) {
        if (!coordinate.isNumber() || !std::isfinite(coordinate.toDouble()) ||
            std::abs(coordinate.toDouble()) > std::numeric_limits<float>::max())
            throw std::runtime_error(std::string(name) + " must contain three finite numbers");
    }
    return {float(a[0].toDouble()), float(a[1].toDouble()), float(a[2].toDouble())};
}
} // namespace

namespace {
// Entity inspector rows for the XR components (X10c): fields from xr::xrInspectorFields, values from xr::xrInspect.
template <class T>
void registerXrInspector(const char* id, const char* title) {
    WorldInspectorExtension ext;
    ext.id = id;
    ext.title = title;
    for (const auto& f : xr::xrInspectorFields(id)) {
        const std::string kind = f.kind;
        const WorldFieldKind k = kind == "number" ? WorldFieldKind::Number : kind == "integer" ? WorldFieldKind::Integer
                               : kind == "boolean" ? WorldFieldKind::Boolean : kind == "vec3" ? WorldFieldKind::Vec3
                               : WorldFieldKind::Text;
        ext.fields.push_back({f.id, f.title, k});
    }
    ext.has = [](const World& w, Entity e) { return w.tryGetConst<T>(e) != nullptr; };
    ext.read = [](World& w, Entity e) { return xr::xrInspect(w.get<T>(e)); };
    registerWorldInspectorExtension(std::move(ext));   // false when already registered (second workspace)
}
} // namespace

void registerXrOps(Workspace& ws) {
    registerXrInspector<xr::XrRig>("XrRig", "XR rig");
    registerXrInspector<xr::XrGrabbable>("XrGrabbable", "XR grabbable");
    registerXrInspector<xr::XrHeld>("XrHeld", "XR held");
    registerXrInspector<xr::XrTeleporter>("XrTeleporter", "XR teleporter");
    registerXrInspector<xr::XrWorldPanel>("XrWorldPanel", "XR panel");
    registerXrInspector<xr::ArAttached>("ArAttached", "AR attachment");
    Workspace* w = &ws;
    auto add = [&ws](const char* name, const char* desc, const char* schema, Workspace::OpFn fn) {
        ws.registerOp({name, desc, Json::parse(schema), std::move(fn), false});
    };
    add("xr_bindings",
        "Reference XR bindings for headsets (InputFlow JSON: actions Move, Turn, TeleportAim, GrabLeft/Right, UseLeft/Right, "
        "UiSelectLeft/Right, Menu...; contexts XR.Locomotion, XR.Interaction, XR.UI) as used by the XR rig, grab, teleport and "
        "world UI drivers. Copy into the game's input asset and edit; xrButton/xrAxis controls work with controllers and tracked hands.",
        R"({"properties":{},"additionalProperties":false})", [](const Json&) {
            Json r = Json::object();
            r.set("asset", xr::xrReferenceBindings());
            r.set("summary", Json::string("reference XR bindings (3 contexts)"));
            return r;
        });
    add("xr_ar_recording_info",
        "Summary of a recorded AR session file in the open game (format aiverse-ar-recording v1, written by ArRecorder on a "
        "phone or by tests): frames, length, seconds with full tracking, planes seen (floor / wall / ceiling, largest area), "
        "light estimate. Read-only.",
        R"({"properties":{"path":{"type":"string","description":"game-relative path of the recording JSON"}},"required":["path"],"additionalProperties":false})",
        [w](const Json& p) { return xr::arRecordingInfo(readRecording(*w, p.getStr("path"))); });
    add("xr_ar_recording_hit",
        "Hit test a ray against the planes of a recorded AR session at a time, as a game placing an object on a tap would "
        "(ArSession::hitTest). Returns hits nearest first with plane id, kind and point (metres, AR world: +Y up). Read-only.",
        R"({"properties":{"path":{"type":"string"},"time":{"type":"number","minimum":0},
            "origin":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3},
            "direction":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3}},
            "required":["path","origin","direction"],"additionalProperties":false})",
        [w](const Json& p) {
            const double time = p.has("time") ? p["time"].toDouble() : 1e9;
            if (p.has("time") && (!p["time"].isNumber() || !std::isfinite(time) || time < 0))
                throw std::runtime_error("time must be a non-negative number of seconds");
            const auto origin = vec3(p["origin"], "origin");
            const auto direction = vec3(p["direction"], "direction");
            return xr::arRecordingHit(readRecording(*w, p.getStr("path")), time, origin, direction);
        });
}

} // namespace aiverse::editor
