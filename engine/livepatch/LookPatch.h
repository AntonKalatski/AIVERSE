#pragma once
#include <map>
// LivePatch Stage 40 — type appearance authoring (Kind Material, target look:<type id>). The payload edits the
// rules type's existing "view" authoring block (docs/view.md): named materials from materials.json per slot or for
// all slots ("materials": {"*": "steel", "Body": {...}}), node assignments ("assign"), the model variant, team
// colour slots and placement keys. The owner is the view's appearance hot-reload (GameView::reloadAppearanceTypes),
// the same transaction that serves edited project files: a choice that fails to stage keeps the last good look.
// Rollback puts the previous view block back and reloads again. Presentation only: no simulation state changes.
//
// Payload: UTF-8 JSON object, at most 64 KiB: {"set": {KEY: VALUE, ...}, "remove": [KEY, ...]} (at least one).
#include "LivePatchSession.h"
#include "engine/data/Json.h"
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace aiverse::livepatch {
inline constexpr std::size_t kLookPatchMaxBytes = 64u * 1024u;

inline std::optional<std::string> parseLookAddress(std::string_view s) {
    if (!s.starts_with("look:")) return {};
    s.remove_prefix(5);
    if (s.empty() || s.size() > 64) return {};
    for (char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'))
            return {};
    return std::string(s);
}

// Authoring keys a live look edit may change. Model files keep their own owner (Kind Model).
inline bool lookKeyEditable(const std::string& k) {
    static const char* const keys[] = {"materials", "assign", "variant", "team", "shape", "scale", "color", "offset", "yaw", "height",
                                       "forward", "fit", "center", nullptr};
    for (const char* const* p = keys; *p; ++p) if (k == *p) return true;
    return false;
}

// Applies the edit to a copy of `view`; nullopt when the payload is malformed or touches a key it may not.
inline std::optional<Json> applyLookEdit(const Json& view, std::span<const std::uint8_t> bytes) {
    if (bytes.empty() || bytes.size() > kLookPatchMaxBytes) return {};
    try {
        const auto j = Json::parse(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        if (!j.isObject()) return {};
        for (const auto& [k, v] : j.members()) { (void)v; if (k != "set" && k != "remove") return {}; }
        const Json& set = j["set"];
        const Json& remove = j["remove"];
        if ((!set.isNull() && !set.isObject()) || (!remove.isNull() && !remove.isArray())) return {};
        if ((set.isNull() || set.size() == 0) && (remove.isNull() || remove.size() == 0)) return {};
        Json next = view.isObject() ? view : Json::object();
        if (set.isObject())
            for (const auto& [k, v] : set.members()) {
                if (!lookKeyEditable(k)) return {};
                next.set(k, v);
            }
        if (remove.isArray())
            for (const auto& k : remove.items()) {
                if (!k.isString() || !lookKeyEditable(k.str())) return {};
                next.erase(k.str());
            }
        return next;
    } catch (...) { return {}; }
}

struct LookPatchHost {
    std::function<bool()> barrier;
    std::function<std::optional<Json>(const std::string& type)> read;          // the type's current view block
    std::function<bool(const std::string& type, const Json& view)> write;       // publish + reload; false = refused
    // Optional: stage `view` without publishing (GPU pipelines warm up). Unset = always ready.
    std::function<Preparation(const std::string& type, const Json& view)> ready{};
};

class LookPatchAdapter final : public Adapter {
public:
    explicit LookPatchAdapter(LookPatchHost h) : host_(std::move(h)) {}
    bool supports(Kind k, std::string_view target) const noexcept override {
        try { return k == Kind::Material && parseLookAddress(target).has_value(); } catch (...) { return false; }
    }
    std::unique_ptr<PreparedPatch> prepare(const Envelope& e, std::span<const std::uint8_t> bytes) override {
        if (e.kind != Kind::Material || !host_.barrier || !host_.read || !host_.write) return {};
        auto type = parseLookAddress(e.target);
        if (!type || !host_.barrier()) return {};
        auto old = host_.read(*type);
        if (!old) return {};
        auto next = applyLookEdit(*old, bytes);
        if (!next) return {};
        return std::make_unique<Change>(host_, std::move(*type), std::move(*old), std::move(*next));
    }

private:
    class Change final : public PreparedPatch {
    public:
        Change(LookPatchHost h, std::string type, Json old, Json next)
            : h_(std::move(h)), type_(std::move(type)), old_(std::move(old)), next_(std::move(next)) {}
        Preparation poll() noexcept override {
            if (!h_.ready || ready_) return Preparation::Ready;
            try {
                const auto r = h_.ready(type_, next_);
                ready_ = r == Preparation::Ready;
                return r;
            } catch (...) { return Preparation::Failed; }
        }
        Mutation publish() noexcept override {
            if (applied_) return Mutation::Unchanged;
            try {
                if (!h_.barrier()) return Mutation::Unchanged;
                if (!h_.write(type_, next_)) return Mutation::Unchanged;   // the owner kept the last good look
                applied_ = true;
                return Mutation::Done;
            } catch (...) { return Mutation::Indeterminate; }
        }
        Mutation rollback() noexcept override {
            if (!applied_) return Mutation::Unchanged;
            try {
                if (!h_.write(type_, old_)) return Mutation::Indeterminate;
                applied_ = false;
                return Mutation::Done;
            } catch (...) { return Mutation::Indeterminate; }
        }
    private:
        LookPatchHost h_;
        std::string type_;
        Json old_, next_;
        bool applied_ = false, ready_ = false;
    };
    LookPatchHost host_;
};
} // namespace aiverse::livepatch

// ---------------------------------------------------------------- one object's look (presentation only)
// Target entity-look:INDEX:GENERATION. Payload {"type": TYPE_ID|null, "variant": N|null, "scale": [x,y,z]|null}:
// show the object with another rules type's model, pick one of the shown type's model choices, scale it. A key that
// is absent keeps its value, null clears it. The owner is the view's per-entity look table: the simulation (stats,
// footprint, collision) is untouched, so this is the object's appearance only. Rollback restores the previous entry.
namespace aiverse::livepatch {
struct EntityLookValue {
    int type = -1, variant = -1;
    float scale[3] = {1, 1, 1};
    // Stage 43: this object's own materials: material slot name (or "*" = every slot) -> materials.json name.
    std::map<std::string, std::string> materials;
    bool empty() const {
        return type < 0 && variant < 0 && scale[0] == 1 && scale[1] == 1 && scale[2] == 1 && materials.empty();
    }
};
inline std::optional<std::pair<std::uint32_t, std::uint32_t>> parseEntityLookAddress(std::string_view s) {
    if (!s.starts_with("entity-look:")) return {};
    s.remove_prefix(12);
    const auto colon = s.find(':');
    if (colon == std::string_view::npos) return {};
    auto num = [](std::string_view p, std::uint32_t& out) {
        if (p.empty() || p.size() > 10 || (p.size() > 1 && p.front() == '0')) return false;
        std::uint64_t v = 0;
        for (char c : p) { if (c < '0' || c > '9') return false; v = v * 10 + std::uint64_t(c - '0'); }
        if (v > 0xFFFFFFFFull) return false;
        out = std::uint32_t(v);
        return true;
    };
    std::uint32_t index = 0, generation = 0;
    if (!num(s.substr(0, colon), index) || !num(s.substr(colon + 1), generation)) return {};
    return std::pair{index, generation};
}
struct EntityLookHost {
    using Address = std::pair<std::uint32_t, std::uint32_t>;
    std::function<bool()> barrier;
    std::function<bool(Address)> alive;                                     // the entity exists with this generation
    std::function<int(const std::string& type)> findType;                   // rules index, -1 unknown
    std::function<std::optional<EntityLookValue>(Address)> read;            // current entry (nullopt = none)
    std::function<bool(Address, const std::optional<EntityLookValue>&)> write;   // validates (variant range, loaded)
};
inline std::optional<EntityLookValue> applyEntityLookEdit(const std::optional<EntityLookValue>& current,
        std::span<const std::uint8_t> bytes, const std::function<int(const std::string&)>& findType) {
    if (bytes.empty() || bytes.size() > 4096) return {};
    try {
        const auto j = Json::parse(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        if (!j.isObject() || j.size() == 0) return {};
        EntityLookValue v = current.value_or(EntityLookValue{});
        for (const auto& [k, value] : j.members()) {
            if (k == "type") {
                if (value.isNull()) v.type = -1;
                else if (!value.isString() || (v.type = findType(value.str())) < 0) return {};
            } else if (k == "variant") {
                if (value.isNull()) v.variant = -1;
                else {
                    if (!value.isNumber()) return {};
                    const double n = value.toDouble(-1);
                    if (n < 0 || n > 255 || n != double(int(n))) return {};
                    v.variant = int(n);
                }
            } else if (k == "scale") {
                if (value.isNull()) { v.scale[0] = v.scale[1] = v.scale[2] = 1; continue; }
                if (!value.isArray() || value.size() != 3) return {};
                for (std::size_t i = 0; i < 3; ++i) {
                    if (!value[i].isNumber()) return {};
                    const double n = value[i].toDouble(-1);
                    if (!(n >= 0.05 && n <= 20)) return {};
                    v.scale[i] = float(n);
                }
            } else if (k == "materials") {
                // {SLOT|"*": NAME|null}; null on the whole key clears every per-object material.
                if (value.isNull()) { v.materials.clear(); continue; }
                if (!value.isObject() || value.size() == 0 || value.size() > 32) return {};
                for (const auto& [slot, name] : value.members()) {
                    if (slot.empty() || slot.size() > 128) return {};
                    if (name.isNull()) { v.materials.erase(slot); continue; }
                    if (!name.isString() || name.str().empty() || name.str().size() > 128) return {};
                    v.materials[slot] = name.str();
                }
            } else return {};
        }
        return v;
    } catch (...) { return {}; }
}
class EntityLookAdapter final : public Adapter {
public:
    explicit EntityLookAdapter(EntityLookHost h) : host_(std::move(h)) {}
    bool supports(Kind k, std::string_view target) const noexcept override {
        try { return k == Kind::Material && parseEntityLookAddress(target).has_value(); } catch (...) { return false; }
    }
    std::unique_ptr<PreparedPatch> prepare(const Envelope& e, std::span<const std::uint8_t> bytes) override {
        if (e.kind != Kind::Material || !host_.barrier || !host_.alive || !host_.findType || !host_.read || !host_.write)
            return {};
        const auto a = parseEntityLookAddress(e.target);
        if (!a || !host_.barrier() || !host_.alive(*a)) return {};
        auto old = host_.read(*a);
        auto next = applyEntityLookEdit(old, bytes, host_.findType);
        if (!next) return {};
        std::optional<EntityLookValue> stored;
        if (!next->empty()) stored = *next;
        return std::make_unique<Change>(host_, *a, std::move(old), std::move(stored));
    }
private:
    class Change final : public PreparedPatch {
    public:
        Change(EntityLookHost h, EntityLookHost::Address a, std::optional<EntityLookValue> old,
               std::optional<EntityLookValue> next) : h_(std::move(h)), a_(a), old_(old), next_(next) {}
        Mutation publish() noexcept override {
            if (applied_) return Mutation::Unchanged;
            try {
                if (!h_.barrier() || !h_.alive(a_) || !h_.write(a_, next_)) return Mutation::Unchanged;
                applied_ = true;
                return Mutation::Done;
            } catch (...) { return Mutation::Indeterminate; }
        }
        Mutation rollback() noexcept override {
            if (!applied_) return Mutation::Unchanged;
            try {
                if (!h_.write(a_, old_)) return Mutation::Indeterminate;
                applied_ = false;
                return Mutation::Done;
            } catch (...) { return Mutation::Indeterminate; }
        }
    private:
        EntityLookHost h_;
        EntityLookHost::Address a_;
        std::optional<EntityLookValue> old_, next_;
        bool applied_ = false;
    };
    EntityLookHost host_;
};
} // namespace aiverse::livepatch
