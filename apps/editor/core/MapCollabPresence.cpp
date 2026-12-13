#include "apps/editor/core/MapCollabPresence.h"
#include <cmath>

namespace aiverse::editor {
namespace {
int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
bool readVec3(const Json& j, float out[3]) {
    if (!j.isArray() || j.items().size() != 3) return false;
    float v[3];
    for (int i = 0; i < 3; ++i) {
        if (!j.items()[size_t(i)].isNumber()) return false;
        v[i] = float(j.items()[size_t(i)].toDouble());
        if (!std::isfinite(v[i]) || std::abs(v[i]) > 1.0e7f) return false;
    }
    for (int i = 0; i < 3; ++i) out[i] = v[i];
    return true;
}
Json vec3(const float v[3]) {
    Json a = Json::array();
    for (int i = 0; i < 3; ++i) a.push(Json::number(double(std::round(v[i] * 100.0f) / 100.0f), 2));
    return a;
}
} // namespace

bool parseCollabColor(const std::string& text, uint8_t rgb[3]) {
    if (text.size() != 7 || text[0] != '#') return false;
    uint8_t v[3];
    for (int i = 0; i < 3; ++i) {
        const int hi = hexDigit(text[size_t(1 + 2 * i)]), lo = hexDigit(text[size_t(2 + 2 * i)]);
        if (hi < 0 || lo < 0) return false;
        v[i] = uint8_t(hi * 16 + lo);
    }
    for (int i = 0; i < 3; ++i) rgb[i] = v[i];
    return true;
}

std::vector<CollabPeerMark> collabPeerMarks(const Json& status) {
    std::vector<CollabPeerMark> out;
    if (!status.isObject() || !status.getBool("active")) return out;
    const int64_t self = status.getInt("actor", 0);
    const Json& peers = status["peers"];
    if (!peers.isArray()) return out;
    for (const auto& p : peers.items()) {
        if (!p.isObject() || !p.getBool("online", true)) continue;
        const int64_t actor = p.getInt("actor", 0);
        if (actor <= 0 || actor == self || actor > int64_t(UINT32_MAX)) continue;
        CollabPeerMark m;
        m.actor = uint32_t(actor);
        m.name = p.getStr("name");
        m.kind = p.getStr("kind", "human");
        parseCollabColor(p.getStr("color"), m.rgb);
        const Json& state = p["state"];
        if (state.isObject()) {
            if (state["selection"].isArray())
                for (const auto& id : state["selection"].items())
                    if (id.isString() && !id.str().empty()) m.selection.push_back(id.str());
            const Json& camera = state["camera"];
            m.hasCamera = camera.isObject() && readVec3(camera["pos"], m.eye) && readVec3(camera["target"], m.target);
            if (state["agent"].isObject()) m.agentStatus = state["agent"].getStr("status");
        }
        out.push_back(std::move(m));
    }
    return out;
}

bool collabOrbitFromEye(const float eye[3], const float target[3], CollabOrbit& out) {
    const float d[3] = {eye[0] - target[0], eye[1] - target[1], eye[2] - target[2]};
    for (int i = 0; i < 3; ++i) if (!std::isfinite(eye[i]) || !std::isfinite(target[i])) return false;
    const float distance = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!(distance > 1.0e-4f)) return false;
    out.distance = distance;
    out.pitch = std::asin(std::fmax(-1.0f, std::fmin(1.0f, d[1] / distance)));
    out.yaw = std::atan2(d[0], d[2]);
    for (int i = 0; i < 3; ++i) out.target[i] = target[i];
    return true;
}

Json collabViewPresence(const float eye[3], const float target[3], const std::vector<std::string>& selection) {
    Json patch = Json::object();
    bool finite = true;
    for (int i = 0; i < 3; ++i) finite = finite && std::isfinite(eye[i]) && std::isfinite(target[i]);
    if (finite) {
        Json camera = Json::object();
        camera.set("pos", vec3(eye));
        camera.set("target", vec3(target));
        patch.set("camera", std::move(camera));
    }
    Json ids = Json::array();
    for (const auto& id : selection) ids.push(Json::string(id));
    patch.set("selection", std::move(ids));
    return patch;
}

} // namespace aiverse::editor
