#pragma once
// LivePatch Stage 46 — new object types from scratch on a paused frame (Kind Logic, target "types").
//
// Payload: UTF-8 JSON {"add": {"<new type id>": {<rules type block, with its "view" block>}, ...},
//                      "spawn": [{"type": "<id>", "owner": N, "x": X, "z": Z}, ...]}   ("spawn" optional)
// The new types are appended after the game's existing types, so every existing type index, entity and saved
// value keeps its meaning. The host reopens the running match at the same tick with the extended rules (the
// save-state path of the Stage 36 relaunch, in process: no rebuild, no code), checks that the restored state hash
// equals the paused one, then spawns the listed objects as recorded live edits. Rollback reopens the paused state
// with the previous rules. Existing types are never changed here (rules tuning, look:, model: and entity edits
// own that); ids already in the rules are refused.
#include "LivePatchSession.h"
#include "engine/data/Json.h"
#include <functional>
#include <optional>
#include <regex>
#include <string>
#include <vector>

namespace aiverse::livepatch {

inline constexpr std::size_t MaxTypesPayload = 256u * 1024u;
inline constexpr std::size_t MaxNewTypes = 16;
inline constexpr std::size_t MaxTypeSpawns = 64;

struct TypeSpawn { std::string type; int owner = 0; double x = 0, z = 0; };
struct TypesCandidate {
    std::vector<std::pair<std::string, Json>> add;   // payload order = append order
    std::vector<TypeSpawn> spawn;
};

inline bool validNewTypeId(const std::string& id) {
    static const std::regex re("[A-Za-z_][A-Za-z0-9_]{0,63}");
    return std::regex_match(id, re);
}

inline std::optional<TypesCandidate> parseTypesCandidate(std::span<const uint8_t> bytes, std::string* why = nullptr) {
    auto fail = [&](const char* r) -> std::optional<TypesCandidate> { if (why) *why = r; return std::nullopt; };
    if (bytes.empty() || bytes.size() > MaxTypesPayload) return fail("payload size");
    Json j;
    try { j = Json::parse(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size())); }
    catch (...) { return fail("payload is not JSON"); }
    if (!j.isObject() || !j["add"].isObject()) return fail("expected {\"add\":{...},\"spawn\":[...]}");
    for (const auto& [key, v] : j.members()) { (void)v; if (key != "add" && key != "spawn") return fail("unknown key"); }
    const auto& add = j["add"];
    if (!add.size() || add.size() > MaxNewTypes) return fail("1..16 new types");
    TypesCandidate out;
    for (const auto& [id, type] : add.members()) {
        if (!validNewTypeId(id)) return fail("type id: letters, digits and _ only, at most 64");
        if (!type.isObject()) return fail("a type is a rules type object");
        if (type.has("id") && type.getStr("id") != id) return fail("type id differs from its key");
        out.add.emplace_back(id, type);
    }
    if (j.has("spawn")) {
        const auto& sp = j["spawn"];
        if (!sp.isArray() || sp.size() > MaxTypeSpawns) return fail("spawn: at most 64 objects");
        for (const auto& s : sp.items()) {
            if (!s.isObject() || !s["type"].isString() || !s["x"].isNumber() || !s["z"].isNumber() ||
                (s.has("owner") && !s["owner"].isNumber())) return fail("spawn: {type, owner, x, z}");
            const auto owner = s.getInt("owner", 0);
            if (owner < 0 || owner > 255) return fail("spawn: owner 0..255");
            out.spawn.push_back({s.getStr("type"), int(owner), s["x"].toDouble(), s["z"].toDouble()});
        }
    }
    return out;
}

// Appends the candidate's types after the existing ones of the composed rules JSON. Refuses an id the rules
// already have; a spawn may name any type of the result.
inline bool appendTypes(const Json& rules, const TypesCandidate& c, Json& out, std::string* why = nullptr) {
    auto fail = [&](std::string r) { if (why) *why = std::move(r); return false; };
    if (!rules.isObject() || (rules.has("types") && !rules["types"].isObject())) return fail("rules have no types object");
    Json types = rules.has("types") ? rules["types"] : Json::object();
    for (const auto& [id, type] : c.add) {
        if (types.has(id)) return fail("type '" + id + "' already exists: edit it with look:/model:/rules instead");
        types.set(id, type);
    }
    for (const auto& s : c.spawn)
        if (!types.has(s.type)) return fail("spawn: unknown type '" + s.type + "'");
    out = rules;
    out.set("types", std::move(types));
    return true;
}

// Host-owned: everything that touches the running match. Prepare validates without changing anything.
struct TypesPatchHost {
    std::function<std::unique_ptr<PreparedPatch>(const TypesCandidate&, std::string*)> begin;
};

class TypesPatchAdapter final : public Adapter {
public:
    explicit TypesPatchAdapter(TypesPatchHost host) : host_(std::move(host)) {}
    bool supports(Kind k, std::string_view target) const noexcept override {
        return k == Kind::Logic && target == "types" && bool(host_.begin);
    }
    std::unique_ptr<PreparedPatch> prepare(const Envelope& e, std::span<const uint8_t> payload) override {
        if (!supports(e.kind, e.target)) return {};
        std::string why;
        const auto c = parseTypesCandidate(payload, &why);
        if (!c) { lastError_ = why; return {}; }
        auto p = host_.begin(*c, &why);
        if (!p) lastError_ = why;
        return p;
    }
    const std::string& lastError() const noexcept { return lastError_; }
private:
    TypesPatchHost host_;
    std::string lastError_;
};

} // namespace aiverse::livepatch
