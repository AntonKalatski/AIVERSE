#pragma once
// LivePatch terrain edits on a paused frame (Kind Logic, target "terrain"): MARKUP's agent (or a person in MARKUP)
// sculpts the ground and paints its materials while the game is paused, without a rebuild, on every platform.
//
// Payload: UTF-8 JSON
//   {"strokes": [
//      {"tool": "sculpt", "op": "raise|lower|smooth|flatten|noise|set|erode|stamp", "points": [[x, z], ...],
//       "radius": R, "strength": S, "hardness": 0..1, "seed": N, "stamp": "crater|mesa|dunes|rocks", "angle": radians},
//      {"tool": "paint", "layer": 0..3, "points": [[x, z], ...], "radius": R, "strength": 0..1, "hardness": 0..1}
//   ]}
// x, z, radius in world units (map cells); strength as in the Studio brush (sculpt: world units; set: target height;
// smooth / flatten / erode and paint: 0..1). Each point is one dab of the shared kernel engine/world/TerrainBrush.h,
// the same code the Studio Scene brush and terrain_sculpt run, so the paused edit equals the authored one.
//
// The host owns the terrain: `current` copies the live detail heights and splat weights (prepare never changes live
// data), `install` swaps a state in (the visual terrain; on heightfield maps the host also moves the simulation
// corners and reports the new checksum). Rollback installs the exact copy taken at prepare.
#include "LivePatchSession.h"
#include "engine/data/Json.h"
#include "engine/world/TerrainBrush.h"
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace aiverse::livepatch {

inline constexpr std::size_t MaxTerrainPayload = 256u * 1024u;
inline constexpr std::size_t MaxTerrainStrokes = 64;
inline constexpr std::size_t MaxTerrainPoints = 512;     // per stroke
inline constexpr float MaxTerrainRadius = 256.0f;

struct TerrainStroke {
    bool paint = false;                 // false: sculpt
    world::terrain_brush::Op op = world::terrain_brush::Op::Raise;
    int layer = 0;
    std::vector<std::pair<float, float>> points;
    float radius = 2, strength = 1, hardness = 0, angle = 0;
    uint32_t seed = 1;
    std::string stamp = "rocks";
};
struct TerrainCandidate { std::vector<TerrainStroke> strokes; };

// Detail heights (int16, 1/16 units) and RGBA8 splat of a w x h cell map with k samples per cell.
struct TerrainState {
    int w = 0, h = 0, k = 0;
    std::vector<int16_t> heights;
    std::vector<uint8_t> splat;         // empty = no painted weights yet
    int sw() const { return w * k + 1; }
    int sh() const { return h * k + 1; }
    bool valid() const { return w > 0 && h > 0 && k > 0 && heights.size() == size_t(sw()) * size_t(sh()) &&
                                (splat.empty() || splat.size() == heights.size() * 4); }
};

inline std::optional<TerrainCandidate> parseTerrainCandidate(std::span<const uint8_t> bytes, std::string* why = nullptr) {
    auto fail = [&](const std::string& r) -> std::optional<TerrainCandidate> { if (why) *why = r; return std::nullopt; };
    if (bytes.empty() || bytes.size() > MaxTerrainPayload) return fail("payload size");
    Json j;
    try { j = Json::parse(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size())); }
    catch (...) { return fail("payload is not JSON"); }
    if (!j.isObject() || !j["strokes"].isArray()) return fail("expected {\"strokes\":[...]}");
    for (const auto& [key, v] : j.members()) { (void)v; if (key != "strokes") return fail("unknown key '" + key + "'"); }
    const auto& list = j["strokes"];
    if (!list.size() || list.size() > MaxTerrainStrokes) return fail("1..64 strokes");
    auto finite = [](const Json& v, double lo, double hi) { return v.isNumber() && std::isfinite(v.toDouble()) && v.toDouble() >= lo && v.toDouble() <= hi; };
    TerrainCandidate out;
    size_t n = 0;
    for (const auto& s : list.items()) {
        const std::string at = "stroke " + std::to_string(n++) + ": ";
        if (!s.isObject()) return fail(at + "expected an object");
        TerrainStroke t;
        const std::string tool = s.getStr("tool");
        if (tool == "paint") t.paint = true;
        else if (tool != "sculpt") return fail(at + "tool is sculpt or paint");
        for (const auto& [key, v] : s.members()) {
            (void)v;
            static const char* known[] = {"tool", "op", "layer", "points", "radius", "strength", "hardness", "seed", "stamp", "angle"};
            bool ok = false;
            for (const char* k : known) ok = ok || key == k;
            if (!ok) return fail(at + "unknown key '" + key + "'");
        }
        if (!t.paint) {
            if (!world::terrain_brush::parseOp(s.getStr("op", "raise"), t.op)) return fail(at + "unknown op");
            if (s.has("stamp")) {
                t.stamp = s.getStr("stamp");
                if (!world::terrain_brush::builtinStampName(t.stamp)) return fail(at + "stamp is crater, mesa, dunes or rocks");
            }
        } else {
            if (!finite(s["layer"], 0, 3) || s["layer"].toDouble() != std::floor(s["layer"].toDouble())) return fail(at + "layer 0..3");
            t.layer = int(s["layer"].toDouble());
        }
        if (!finite(s["radius"], 0.1, MaxTerrainRadius)) return fail(at + "radius 0.1..256");
        t.radius = float(s["radius"].toDouble());
        if (s.has("strength")) { if (!finite(s["strength"], -10000, 10000)) return fail(at + "strength"); t.strength = float(s["strength"].toDouble()); }
        if (s.has("hardness")) { if (!finite(s["hardness"], 0, 1)) return fail(at + "hardness 0..1"); t.hardness = float(s["hardness"].toDouble()); }
        if (s.has("angle")) { if (!finite(s["angle"], -1000, 1000)) return fail(at + "angle"); t.angle = float(s["angle"].toDouble()); }
        if (s.has("seed")) { if (!finite(s["seed"], 0, 4294967295.0)) return fail(at + "seed"); t.seed = uint32_t(s["seed"].toDouble()); }
        const auto& pts = s["points"];
        if (!pts.isArray() || !pts.size() || pts.size() > MaxTerrainPoints) return fail(at + "points: 1..512 [x, z] pairs");
        for (const auto& p : pts.items()) {
            if (!p.isArray() || p.size() != 2 || !finite(p[0], -1e6, 1e6) || !finite(p[1], -1e6, 1e6)) return fail(at + "points: [x, z]");
            t.points.emplace_back(float(p[0].toDouble()), float(p[1].toDouble()));
        }
        out.strokes.push_back(std::move(t));
    }
    return out;
}

// Runs the candidate on `state` (a copy owned by the caller). Returns the touched sample rect.
inline world::terrain_brush::Rect applyTerrainCandidate(const TerrainCandidate& c, TerrainState& state) {
    namespace tb = world::terrain_brush;
    tb::Rect touched;
    if (!state.valid()) return touched;
    for (const auto& s : c.strokes) {
        if (s.paint) {
            if (state.splat.empty()) {   // first paint: everything on layer 0
                state.splat.assign(state.heights.size() * 4, 0);
                for (size_t i = 0; i < state.splat.size(); i += 4) state.splat[i] = 255;
            }
            for (const auto& [x, z] : s.points)
                tb::grow(touched, tb::paintSplat({state.splat.data(), state.sw(), state.sh(), state.k}, x, z, s.radius, s.layer, s.strength, s.hardness));
            continue;
        }
        const auto stamp = s.op == tb::Op::Stamp ? tb::builtinStamp(s.stamp, s.seed) : std::vector<float>{};
        const tb::Stamp image{stamp.data(), stamp.empty() ? 0 : tb::kBuiltinStampSize, stamp.empty() ? 0 : tb::kBuiltinStampSize};
        for (const auto& [x, z] : s.points) {
            tb::Dab d;
            d.op = s.op; d.x = x; d.z = z; d.radius = s.radius; d.strength = s.strength; d.hardness = s.hardness;
            d.angle = s.angle; d.seed = s.seed;
            tb::grow(touched, tb::applyDab({state.heights.data(), state.sw(), state.sh(), state.k}, d, &image));
        }
    }
    return touched;
}

struct TerrainPatchHost {
    std::function<bool()> editable;                                   // local, paused at the owner barrier
    std::function<bool(TerrainState&, std::string*)> current;         // copy of the live terrain (read only)
    std::function<bool(const TerrainState&)> install;                 // swap a state in; false = unchanged
};

class PreparedTerrainPatch final : public PreparedPatch {
public:
    PreparedTerrainPatch(TerrainPatchHost host, TerrainState before, TerrainState after)
        : host_(std::move(host)), before_(std::move(before)), after_(std::move(after)) {}
    Mutation publish() noexcept override {
        try {
            if (published_ || !host_.editable || !host_.editable()) return Mutation::Unchanged;
            if (!host_.install(after_)) return Mutation::Unchanged;
            published_ = true;
            return Mutation::Done;
        } catch (...) { return Mutation::Indeterminate; }
    }
    Mutation rollback() noexcept override {
        try {
            if (!published_ || !host_.editable || !host_.editable()) return Mutation::Unchanged;
            if (!host_.install(before_)) return Mutation::Indeterminate;
            published_ = false;
            return Mutation::Done;
        } catch (...) { return Mutation::Indeterminate; }
    }
private:
    TerrainPatchHost host_;
    TerrainState before_, after_;
    bool published_ = false;
};

class TerrainPatchAdapter final : public Adapter {
public:
    explicit TerrainPatchAdapter(TerrainPatchHost host) : host_(std::move(host)) {}
    bool supports(Kind k, std::string_view target) const noexcept override {
        return k == Kind::Logic && target == "terrain" && bool(host_.current) && bool(host_.install);
    }
    std::unique_ptr<PreparedPatch> prepare(const Envelope& e, std::span<const uint8_t> payload) override {
        if (!supports(e.kind, e.target)) return {};
        std::string why;
        const auto c = parseTerrainCandidate(payload, &why);
        if (!c) { lastError_ = why; return {}; }
        if (!host_.editable || !host_.editable()) { lastError_ = "not at the paused barrier"; return {}; }
        TerrainState before;
        if (!host_.current(before, &why) || !before.valid()) { lastError_ = why.empty() ? "this map has no editable terrain" : why; return {}; }
        TerrainState after = before;
        if (applyTerrainCandidate(*c, after).empty()) { lastError_ = "every stroke is outside the map"; return {}; }
        return std::make_unique<PreparedTerrainPatch>(host_, std::move(before), std::move(after));
    }
    const std::string& lastError() const noexcept { return lastError_; }
private:
    TerrainPatchHost host_;
    std::string lastError_;
};

} // namespace aiverse::livepatch
