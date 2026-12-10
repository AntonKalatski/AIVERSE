#include "DeviceLinkOps.h"

#include "aiverselib/devices/DeviceLink.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
namespace dl = aiverse::lib::devices;

namespace aiverse::editor {
namespace {
// Profiles from the request ("profiles": [...]) plus, optionally, the engine's shipped folder.
dl::ProfileSet profiles(const Workspace& ws, const Json& params) {
    dl::ProfileSet set;
    if (params.getBool("shipped", true) && !ws.engineDir.empty()) {
        const auto dir = fs::path(ws.engineDir) / "libraries/devices/profiles";
        std::error_code ec;
        for (auto& e : fs::directory_iterator(dir, ec)) {
            if (e.path().extension() != ".json") continue;
            std::ifstream in(e.path());
            std::stringstream ss;
            ss << in.rdbuf();
            set.load(Json::parse(ss.str()));
        }
    }
    for (auto& p : params["profiles"].items()) set.load(p);
    return set;
}
Json readingJson(const dl::Reading& r) {
    Json values = Json::array();
    for (auto& v : r.values) {
        Json x = Json::object();
        x.set("kind", Json::string(dl::kindName(v.kind)));
        x.set("value", Json::number(int64_t(v.value)));
        values.push(std::move(x));
    }
    Json o = Json::object();
    o.set("device", Json::string(r.device));
    o.set("address", Json::string(r.address));
    o.set("receiver", Json::string(r.receiver));
    o.set("format", Json::string(r.format));
    o.set("profile", Json::string(r.profile));
    o.set("rssi", Json::number(int64_t(r.rssi)));
    o.set("timeMs", Json::number(r.timeMs));
    o.set("values", std::move(values));
    return o;
}
} // namespace

void registerDeviceLinkOps(Workspace& ws) {
    const Json schema = Json::parse(R"J({"type":"object","properties":{
        "profiles":{"type":"array","description":"DeviceLink frame or envelope profiles to load"},
        "shipped":{"type":"boolean","description":"Also load libraries/devices/profiles (default true)"},
        "envelope":{"type":"string","description":"Envelope profile ID for devicelink_decode"},
        "body":{"description":"Captured gateway or app upload (JSON)"},
        "receiver":{"type":"string"},"timeMs":{"type":"integer"}}})J");
    ws.registerOp({"devicelink_profile_check",
        "Validate DeviceLink profiles (frame and envelope JSON) and list the loaded profile IDs. Unknown keys and bad ranges are errors.",
        schema, [&ws](const Json& params) {
            try {
                auto set = profiles(ws, params);
                Json frames = Json::array(), envelopes = Json::array();
                for (auto& f : set.frames()) frames.push(Json::string(f.id));
                for (auto& e : set.envelopes()) envelopes.push(Json::string(e.id));
                Json out = Json::object();
                out.set("ok", Json::fromBool(true));
                out.set("frames", std::move(frames));
                out.set("envelopes", std::move(envelopes));
                return out;
            } catch (const dl::ProfileError& e) {
                throw std::invalid_argument(e.what());
            }
        }});
    ws.registerOp({"devicelink_decode",
        "Decode one captured gateway or app upload with a DeviceLink envelope profile and return normalized readings (device, receiver, rssi, values).",
        schema, [&ws](const Json& params) {
            try {
                auto set = profiles(ws, params);
                int rejected = 0;
                const auto readings = set.ingest(params.getStr("envelope"), params["body"], params.getStr("receiver", "capture"),
                                                 params.getInt("timeMs", 0), &rejected);
                Json list = Json::array();
                for (auto& r : readings) list.push(readingJson(r));
                Json out = Json::object();
                out.set("readings", std::move(list));
                out.set("rejected", Json::number(int64_t(rejected)));
                return out;
            } catch (const dl::ProfileError& e) {
                throw std::invalid_argument(e.what());
            }
        }});
}
} // namespace aiverse::editor
