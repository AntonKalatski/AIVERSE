// SHATTER D8b: network helpers.
//
// Lockstep (deterministic mode): destruction state is simulation state, so peers only exchange the inputs that cause
// damage. damageCommand / areaDamageCommand pack a hit into an engine Command (module-chosen type id); the module's
// applyCommand calls applyDamageCommand, which queues it with allocateDamageKey. Every peer runs the commands of a tick
// in the same order, so the keys and the result agree; the state checksum covers every SHATTER component.
//
// Authoritative server (float mode): clients do not simulate destruction. The server sends a DestructionView (chunk
// states and current boxes, debris poses) when the dirty region or debris changed; clients apply it to presentation.
// The view is plain data with Archive io, so it rides any existing reliable channel.
//
// GPU-TWIN: exempt — I/O: packing and copying state, O(chunks) per sent view.
#pragma once
#include "engine/destruction/Adapters.h"
#include "engine/sim/Command.h"
#include "engine/sim/Simulation.h"

namespace aiverse::destruction {

// args layout: [0] kind (1 direct, 2 area), [1] amount; area also [2] radius in Q8 (1/256 m); centre in Command::point.
inline Command damageCommand(std::uint16_t type, std::uint32_t tick, Entity target, std::int64_t amount) {
    Command c;
    c.tick = tick;
    c.type = type;
    c.target = target;
    c.args = {1, amount};
    return c;
}
inline Command areaDamageCommand(std::uint16_t type, std::uint32_t tick, Vec3 centre, Real radius, std::int64_t amount) {
    Command c;
    c.tick = tick;
    c.type = type;
    c.point = centre;
    c.args = {2, amount, (radius * Real::fromInt(256)).floorInt()};
    return c;
}
// Queue the hit of a command made by damageCommand / areaDamageCommand. False for other commands or rejected hits.
inline bool applyDamageCommand(World& world, const Command& c) {
    if (c.args.size() < 2) return false;
    if (c.args[0] == 1 && c.args.size() == 2) return applyDamage(world, {allocateDamageKey(world), c.target, c.args[1]});
    if (c.args[0] == 2 && c.args.size() == 3) {
        const Real radius = Real::fromRatio(c.args[2], 256);
        return applyAreaDamage(world, {allocateDamageKey(world), c.point, radius, c.args[1]});
    }
    return false;
}

// Register the damage command handler (call in GameModule::setup; the type id must be reserved by the project's
// command catalog). The module's own applyCommand then never sees these commands.
inline bool registerDamageCommands(Simulation& sim, std::uint16_t type) {
    return sim.registerSharedCommandHandler(type, [](Simulation& s, const Command& c) { applyDamageCommand(s.world(), c); });
}

// ---- server -> client view ----
enum class ChunkView : std::uint8_t { Standing = 0, Broken = 1, Fallen = 2, Dormant = 3, Gone = 4 };
struct ChunkState {
    Entity chunk = kNullEntity;
    ChunkView state = ChunkView::Standing;
    std::int64_t health = 0;
    world::Bounds box{};  // current box (moved with its debris body)
};
struct DebrisPose {
    Entity body = kNullEntity;
    std::array<std::int32_t, 3> pos{};       // Q8 centre
    std::array<std::int32_t, 4> rotation{};  // Q14 quaternion
    bool resting = false;
};
struct DestructionView {
    std::uint32_t tick = 0;
    std::vector<ChunkState> chunks;  // packed entity order
    std::vector<DebrisPose> debris;  // packed entity order
};
inline void io(Archive& a, ChunkState& v) {
    a(v.chunk, v.state, v.health, v.box.min, v.box.max);
    if (!a.writing() && static_cast<std::uint8_t>(v.state) > 4) a.fail();
}
inline void io(Archive& a, DebrisPose& v) {
    a(v.body, v.resting);
    for (auto& x : v.pos) a(x);
    for (auto& x : v.rotation) a(x);
}
inline void io(Archive& a, DestructionView& v) {
    a(v.tick, v.chunks, v.debris);
    if (!a.writing() && (v.chunks.size() > fracture::kMaxMembers || v.debris.size() > kMaxDebrisBodies)) a.fail();
}

inline DestructionView makeView(const World& world, std::uint32_t tick) {
    DestructionView v;
    v.tick = tick;
    world.eachExistingConst<Chunk>([&](Entity e, const Chunk& c) {
        if (!world.alive(e)) return;
        const auto* m = world.tryGetConst<fracture::Member>(e);
        const auto* piece = world.tryGetConst<DebrisPiece>(e);
        ChunkView s = c.dormant ? ChunkView::Dormant
                      : piece && piece->gone ? ChunkView::Gone
                      : m && m->broken ? ChunkView::Broken
                      : m && m->detached ? ChunkView::Fallen
                                         : ChunkView::Standing;
        v.chunks.push_back({e, s, c.health, chunkBox(world, e)});
    });
    std::sort(v.chunks.begin(), v.chunks.end(), [](const ChunkState& a, const ChunkState& b) { return a.chunk.packed() < b.chunk.packed(); });
    world.eachExistingConst<DebrisBody>([&](Entity e, const DebrisBody& b) {
        if (world.alive(e))
            v.debris.push_back({e, {b.state.pos[0], b.state.pos[1], b.state.pos[2]}, b.rotation, (b.state.pos[3] & kDebrisResting) != 0});
    });
    std::sort(v.debris.begin(), v.debris.end(), [](const DebrisPose& a, const DebrisPose& b) { return a.body.packed() < b.body.packed(); });
    return v;
}
// Entries of `now` that differ from `before` (by entity); chunks/bodies missing from `now` are not listed.
inline DestructionView diffView(const DestructionView& before, const DestructionView& now) {
    DestructionView d;
    d.tick = now.tick;
    std::map<std::uint64_t, const ChunkState*> old;
    for (const auto& c : before.chunks) old[c.chunk.packed()] = &c;
    for (const auto& c : now.chunks) {
        auto it = old.find(c.chunk.packed());
        if (it == old.end() || it->second->state != c.state || it->second->health != c.health ||
            !(it->second->box.min == c.box.min) || !(it->second->box.max == c.box.max))
            d.chunks.push_back(c);
    }
    std::map<std::uint64_t, const DebrisPose*> oldBodies;
    for (const auto& b : before.debris) oldBodies[b.body.packed()] = &b;
    for (const auto& b : now.debris) {
        auto it = oldBodies.find(b.body.packed());
        if (it == oldBodies.end() || it->second->pos != b.pos || it->second->rotation != b.rotation || it->second->resting != b.resting)
            d.debris.push_back(b);
    }
    return d;
}

}  // namespace aiverse::destruction
