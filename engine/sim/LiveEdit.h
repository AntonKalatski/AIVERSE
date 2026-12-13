// LivePatch object edits (docs/livepatch.md, Stage 31): one reserved player-0 system command that writes a
// registered component field, spawns or removes an entity. The simulation knows no component: the owners of
// components (GameModule setup, native modules) register typed field writers; the simulation only routes,
// records and replays the command. A live edit is applied at a paused, quiescent tick boundary with
// Simulation::applyLiveEdit and recorded at the current tick, so replays and save states stay valid; replay
// executes the same command at the start of the same tick. Edits never emit events (both paths drop them).
// Local authority only: refused when a network command sink is installed.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "../core/ECS.h"
#include "../core/Fixed.h"
#include "Command.h"

namespace aiverse {

class Simulation;

// kLiveEditCommand (0x7ffe, Command.h) is reserved like kSetSeatController: system owned, player 0 only.
inline constexpr int64_t kLiveEditVersion = 1;
inline constexpr std::size_t kLiveEditMaxName = 64;

// 4 is the live data reload (LiveData.h). 5..7 (Stage 41) edit one registered persistent ECS component
// (Simulation::registerPersistentComponent) of one entity: component = its stable schema id, bytes = the
// value in that component's own io(Archive&) form (empty = default value for Add, ignored for Remove).
enum class LiveEditOp : uint8_t { SetField = 1, Spawn = 2, Remove = 3, AddComponent = 5, RemoveComponent = 6,
                                  SetComponent = 7 };
inline constexpr std::size_t kLiveEditMaxComponentBytes = 4096;
inline constexpr bool liveEditComponentOp(LiveEditOp op) noexcept {
    return op == LiveEditOp::AddComponent || op == LiveEditOp::RemoveComponent || op == LiveEditOp::SetComponent;
}
// Integer: one int64. Fixed: one Fixed raw. Vec3: three Fixed raw (x, y, z).
enum class LiveEditValue : uint8_t { Integer, Fixed, Vec3 };
inline std::size_t liveEditArity(LiveEditValue v) noexcept { return v == LiveEditValue::Vec3 ? 3 : 1; }

struct LiveEdit {
    LiveEditOp op = LiveEditOp::SetField;
    Entity entity = kNullEntity;     // SetField, Remove
    std::string component, field;    // SetField; Spawn: component = logical type id, field empty
    std::vector<int64_t> value;      // SetField: integers or Fixed raw; Spawn: {owner}
    Vec3 point{};                    // Spawn
    std::string bytes;               // AddComponent, SetComponent
    bool operator==(const LiveEdit&) const = default;
};

// Writers validate first and return false with the World unchanged; true means the field was written.
// They run on the simulation owner thread, deterministically, and must not emit commands or touch RNG.
struct LiveEditField {
    std::string component, field, title;
    LiveEditValue kind = LiveEditValue::Fixed;
    std::function<bool(Simulation&, Entity, std::span<const int64_t>)> write;
    // Optional reader (inspectors, MARKUP): fills liveEditArity(kind) values in the write form (integers or Fixed
    // raw) and returns true; false when the entity has no such field. Never mutates (use World::tryGetConst).
    std::function<bool(const Simulation&, Entity, std::vector<int64_t>&)> read{};
};
// Spawn by logical type id (the owner's own catalogue); kNullEntity refuses with the World unchanged.
using LiveEditSpawn = std::function<Entity(Simulation&, const std::string& type, uint8_t owner, Vec3 point)>;
// Remove through the owner's normal removal path; false refuses with the World unchanged.
using LiveEditRemove = std::function<bool(Simulation&, Entity)>;

enum class LiveEditResult : uint8_t { Ok, NotReady, Hosted, Busy, Malformed, UnknownField, StaleEntity, Refused };
inline const char* liveEditResultName(LiveEditResult r) noexcept {
    switch (r) {
    case LiveEditResult::Ok: return "ok";
    case LiveEditResult::NotReady: return "not-ready";
    case LiveEditResult::Hosted: return "hosted";
    case LiveEditResult::Busy: return "busy";
    case LiveEditResult::Malformed: return "malformed";
    case LiveEditResult::UnknownField: return "unknown-field";
    case LiveEditResult::StaleEntity: return "stale-entity";
    default: return "refused";
    }
}

namespace detail {
inline void liveEditPack(std::vector<int64_t>& args, std::string_view bytes) {
    for (std::size_t i = 0; i < bytes.size(); i += 8) {
        uint64_t word = 0;
        for (std::size_t k = 0; k < 8 && i + k < bytes.size(); ++k) word |= uint64_t(uint8_t(bytes[i + k])) << (8 * k);
        args.push_back(int64_t(word));
    }
}
// Canonical unpack (zero padding) of n bytes from args[from...]; false when short or padded with non-zero.
inline bool liveEditUnpack(const std::vector<int64_t>& args, std::size_t from, std::size_t n, std::string& out) {
    const std::size_t words = (n + 7) / 8;
    if (args.size() < from || args.size() - from < words) return false;
    out.assign(n, '\0');
    for (std::size_t i = 0; i < n; ++i) out[i] = char(uint64_t(args[from + i / 8]) >> (8 * (i % 8)) & 0xff);
    for (std::size_t i = n; i < words * 8; ++i)
        if ((uint64_t(args[from + i / 8]) >> (8 * (i % 8)) & 0xff) != 0) return false;
    return true;
}
} // namespace detail

inline bool liveEditName(std::string_view s) noexcept {
    if (s.empty() || s.size() > kLiveEditMaxName) return false;
    for (char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' ||
              c == '.' || c == ':'))
            return false;
    return true;
}

// Wire form (replay, save): args = {version, op, componentBytes, fieldBytes, packed name words..., value...};
// target = entity; point = spawn point. Names are packed 8 bytes per int64, little-endian.
inline Command encodeLiveEdit(const LiveEdit& e) {
    Command c;
    if (liveEditComponentOp(e.op)) {
        // args = {version, op, componentBytes, 0, packed component words..., valueBytes, packed value words...}
        const bool carries = e.op != LiveEditOp::RemoveComponent;
        if (!liveEditName(e.component) || !e.field.empty() || !e.value.empty() || !e.entity.valid() ||
            !(e.point == Vec3{}) || e.bytes.size() > kLiveEditMaxComponentBytes || (!carries && !e.bytes.empty()))
            return c;
        c.type = kLiveEditCommand;
        c.player = 0;
        c.target = e.entity;
        c.param = int64_t(e.op);
        c.args = {kLiveEditVersion, int64_t(e.op), int64_t(e.component.size()), 0};
        detail::liveEditPack(c.args, e.component);
        if (carries) {
            c.args.push_back(int64_t(e.bytes.size()));
            detail::liveEditPack(c.args, e.bytes);
        }
        return c;
    }
    if (!e.bytes.empty()) return c;
    const bool needsField = e.op == LiveEditOp::SetField;
    const bool remove = e.op == LiveEditOp::Remove;   // Remove carries no names
    if ((remove ? !e.component.empty() : !liveEditName(e.component)) ||
        (needsField ? !liveEditName(e.field) : !e.field.empty()) ||
        (e.op != LiveEditOp::SetField && e.op != LiveEditOp::Spawn && e.op != LiveEditOp::Remove) ||
        e.value.size() > 3)
        return c;   // type 0: malformed
    c.type = kLiveEditCommand;
    c.player = 0;
    c.target = e.op == LiveEditOp::Spawn ? kNullEntity : e.entity;
    c.point = e.op == LiveEditOp::Spawn ? e.point : Vec3{};
    c.param = int64_t(e.op);
    c.args = {kLiveEditVersion, int64_t(e.op), int64_t(e.component.size()), int64_t(e.field.size())};
    const std::string names = e.component + e.field;
    for (std::size_t i = 0; i < names.size(); i += 8) {
        uint64_t word = 0;
        for (std::size_t k = 0; k < 8 && i + k < names.size(); ++k) word |= uint64_t(uint8_t(names[i + k])) << (8 * k);
        c.args.push_back(int64_t(word));
    }
    c.args.insert(c.args.end(), e.value.begin(), e.value.end());
    return c;
}

inline bool decodeLiveEdit(const Command& c, LiveEdit& out) {
    if (c.type != kLiveEditCommand || c.player != 0 || c.args.size() < 4 || c.args[0] != kLiveEditVersion ||
        c.args[1] != c.param)
        return false;
    const int64_t op = c.args[1], cn = c.args[2], fn = c.args[3];
    if (op >= int64_t(LiveEditOp::AddComponent) && op <= int64_t(LiveEditOp::SetComponent)) {
        if (cn < 1 || cn > int64_t(kLiveEditMaxName) || fn != 0 || !c.target.valid() || !(c.point == Vec3{}) ||
            !c.units.empty() || c.flags)
            return false;
        LiveEdit e;
        e.op = LiveEditOp(op);
        e.entity = c.target;
        const std::size_t nameWords = (std::size_t(cn) + 7) / 8, head = 4 + nameWords;
        if (!detail::liveEditUnpack(c.args, 4, std::size_t(cn), e.component) || !liveEditName(e.component))
            return false;
        if (e.op == LiveEditOp::RemoveComponent) {
            if (c.args.size() != head) return false;
        } else {
            if (c.args.size() <= head) return false;
            const int64_t n = c.args[head];
            if (n < 0 || n > int64_t(kLiveEditMaxComponentBytes) ||
                c.args.size() != head + 1 + (std::size_t(n) + 7) / 8 ||
                !detail::liveEditUnpack(c.args, head + 1, std::size_t(n), e.bytes))
                return false;
        }
        out = std::move(e);
        return true;
    }
    const bool remove = op == int64_t(LiveEditOp::Remove);
    if (op < 1 || op > 3 || cn < (remove ? 0 : 1) || cn > (remove ? 0 : int64_t(kLiveEditMaxName)) || fn < 0 ||
        fn > int64_t(kLiveEditMaxName))
        return false;
    const std::size_t total = std::size_t(cn + fn), words = (total + 7) / 8;
    if (c.args.size() < 4 + words || c.args.size() - 4 - words > 3) return false;
    std::string names(total, '\0');
    for (std::size_t i = 0; i < total; ++i) names[i] = char(uint64_t(c.args[4 + i / 8]) >> (8 * (i % 8)) & 0xff);
    for (std::size_t i = total; i < words * 8; ++i)
        if ((uint64_t(c.args[4 + i / 8]) >> (8 * (i % 8)) & 0xff) != 0) return false;   // canonical padding
    LiveEdit e;
    e.op = LiveEditOp(op);
    e.component = names.substr(0, std::size_t(cn));
    e.field = names.substr(std::size_t(cn));
    e.value.assign(c.args.begin() + std::ptrdiff_t(4 + words), c.args.end());
    if ((remove ? !e.component.empty() : !liveEditName(e.component)) ||
        (e.op == LiveEditOp::SetField ? !liveEditName(e.field) : !e.field.empty()))
        return false;
    if (e.op == LiveEditOp::Spawn) {
        if (c.target != kNullEntity || e.value.size() != 1) return false;
        e.point = c.point;
    } else {
        if (!c.target.valid() || !(c.point == Vec3{})) return false;
        if (e.op == LiveEditOp::Remove && !e.value.empty()) return false;
        if (e.op == LiveEditOp::SetField && e.value.empty()) return false;
        e.entity = c.target;
    }
    if (!c.units.empty() || c.flags) return false;
    out = std::move(e);
    return true;
}

} // namespace aiverse
