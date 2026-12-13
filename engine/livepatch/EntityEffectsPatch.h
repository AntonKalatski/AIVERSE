#pragma once
// LivePatch Stage 49 — add, replace or remove data-declared SpectraFX entity effects on a paused frame
// (Kind Effect, target "fx-entities").
//
// Payload: UTF-8 JSON {"version": "<current layer version>", "spectraFx": {"entities": {...}} | null}.
// The block uses the documented "spectraFx" schema (docs/spectrafx-entity-effects.md) and becomes the host's live
// layer, read after the rules and the map, so it overrides them selector by selector: a selector's "attach" list
// replaces the inherited list ("attach": [] removes every attachment of that selector), "on" cue bindings replace
// or switch off (null) the inherited cue. null clears the live layer. Presentation only: no simulation state,
// no code, no rebuild; the host restarts the attachments of every presented entity with the new table, and the
// particles move once ticks run again (after Resume). The version is a stale-edit guard: it must equal the
// layer version the task text listed. Effect names must already resolve to fx/gpu/<name>.gpu.json or
// fx/<name>.json; upload a new effect file first (Kind Asset) to use a new name.
#include "LivePatchSession.h"
#include "engine/data/Json.h"
#include "engine/fx/SpectraFxEntityEffects.h"
#include <charconv>
#include <functional>
#include <optional>
#include <string>

namespace aiverse::livepatch {

inline constexpr std::string_view kEntityEffectsTarget = "fx-entities";
inline constexpr std::size_t MaxEntityEffectsPayload = 64u * 1024u;

struct EntityEffectsCandidate {
    uint64_t version = 0;   // layer version the edit was written against
    Json block;             // the "spectraFx" object, or null to clear the layer
};

inline std::optional<EntityEffectsCandidate> parseEntityEffectsCandidate(std::span<const uint8_t> bytes,
                                                                         std::string* why = nullptr) {
    auto fail = [&](const char* r) -> std::optional<EntityEffectsCandidate> { if (why) *why = r; return std::nullopt; };
    if (bytes.empty() || bytes.size() > MaxEntityEffectsPayload) return fail("payload size");
    Json j;
    try { j = Json::parse(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size())); }
    catch (...) { return fail("payload is not JSON"); }
    if (!j.isObject() || j.size() != 2 || !j.has("version") || !j.has("spectraFx"))
        return fail("payload must be exactly {version, spectraFx}");
    const auto& v = j["version"];
    if (!v.isString()) return fail("version must be a decimal string");
    const std::string s = v.str();
    uint64_t version = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), version);
    if (s.empty() || s.size() > 20 || (s.size() > 1 && s.front() == '0') || r.ec != std::errc{} ||
        r.ptr != s.data() + s.size() || version == UINT64_MAX)
        return fail("version must be a decimal string");
    const Json& block = j["spectraFx"];
    if (!block.isNull()) {
        if (!block.isObject()) return fail("spectraFx must be an object or null");
        fx::SpectraFxEntityTable probe;   // strict schema: unknown fields and bad references are refused
        std::string error;
        if (!probe.read(block, &error)) { if (why) *why = error; return std::nullopt; }
    }
    return EntityEffectsCandidate{version, block};
}

// Host: prepare() returns the transaction (preview/accept/rollback) or null when the edit is refused.
class EntityEffectsAdapter final : public Adapter {
public:
    using Begin = std::function<std::unique_ptr<PreparedPatch>(const EntityEffectsCandidate&)>;
    explicit EntityEffectsAdapter(Begin begin) : begin_(std::move(begin)) {}
    bool supports(Kind kind, std::string_view target) const noexcept override {
        return kind == Kind::Effect && target == kEntityEffectsTarget && bool(begin_);
    }
    std::unique_ptr<PreparedPatch> prepare(const Envelope& e, std::span<const uint8_t> bytes) override {
        if (!supports(e.kind, e.target)) return {};
        std::string why;
        const auto candidate = parseEntityEffectsCandidate(bytes, &why);
        if (!candidate) { lastError_ = why; return {}; }
        return begin_(*candidate);
    }
    const std::string& lastError() const { return lastError_; }
private:
    Begin begin_;
    std::string lastError_;
};

} // namespace aiverse::livepatch
