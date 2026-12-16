// SHATTER D7: adapters from the older destruction paths onto the SHATTER owner.
//
//   - PHYSIS fracture outbox (engine/physis/PhysisFractureOutbox.h): environmental fractures of SHATTER chunks or
//     destructibles become break damage in the SHATTER inbox; the PHYSIS event is acknowledged in the same call, after
//     the request is queued (both live in the same ECS state, so a save never holds one without the other).
//   - StructureDestruction / BuildingDestruction (engine/mechanics/StructureDestruction.h, the building adapter builds
//     on it): importStructure turns a StructureState into a SHATTER destructible. Face-touching pieces get bonds,
//     anchored pieces stay anchors, fracture grids become dormant children that activate when the piece breaks.
//     StructureDamage maps to area damage. Differences: SHATTER falloff is (R^2 - d^2) / R^2 to the box (the legacy
//     one is linear), and a piece with a grid splits when it BREAKS rather than on its first heavy hit.
//   - Breakables (libraries/, lib::mechanics) adapt in libraries/include/aiverselib/mechanics/BreakablesShatter.h
//     (engine code must not include libraries/).
// The legacy step functions stay unchanged for existing callers; new code uses SHATTER.
//
// GPU-TWIN: exempt — I/O and control glue: event delivery and one-time import, O(events) / O(pieces^2) once per
// structure; the damage, load and debris maths run in the twinned SHATTER kernels.
#pragma once
#include "engine/destruction/Destruction.h"
#include "engine/mechanics/StructureDestruction.h"
#include "engine/physis/PhysisFractureOutbox.h"
#include <map>

namespace aiverse::destruction {

// A key above every key the inbox has seen or holds (adapters have no ordered key source of their own).
inline std::uint64_t allocateDamageKey(const World& world) {
    const Entity r = root(world);
    if (!r.valid()) return 1;
    const auto* inbox = world.tryGetConst<DamageInbox>(r);
    std::uint64_t k = inbox->lastKey;
    for (const auto& q : inbox->requests) k = std::max(k, q.key);
    for (const auto& q : inbox->areas) k = std::max(k, q.key);
    return k + 1;
}

// ---- PHYSIS ----
struct PhysisDeliveryStats {
    std::size_t pending = 0, delivered = 0, skipped = 0, failed = 0;
};
// The active chunks a PHYSIS event on `e` breaks: e itself if it is a chunk, else the active top chunks of the
// destructible e (level 0, not dormant, not broken), in packed order.
inline std::vector<Entity> physisTargets(const World& world, Entity e) {
    std::vector<Entity> out;
    if (!world.alive(e)) return out;
    if (world.has<Chunk>(e)) {
        out.push_back(e);
        return out;
    }
    if (!world.has<Destructible>(e)) return out;
    world.eachExistingConst<Chunk>([&](Entity c, const Chunk& chunk) {
        const auto* m = world.alive(c) ? world.tryGetConst<fracture::Member>(c) : nullptr;
        if (m && chunk.owner == e && !chunk.parent.valid() && !chunk.dormant && !m->broken) out.push_back(c);
    });
    std::sort(out.begin(), out.end(), [](Entity a, Entity b) { return a.packed() < b.packed(); });
    return out;
}
// Deliver up to `maxEvents` pending PHYSIS fractures of SHATTER entities. Events on other entities stay pending for
// their own host. Run at the host barrier between ticks (like physis::dispatchNatureFractures).
inline PhysisDeliveryStats deliverPhysisFractures(World& world, std::size_t maxEvents = 64) {
    PhysisDeliveryStats s;
    ensureRoot(world);
    for (const auto& event : physis::pendingNatureFractures(world)) {
        ++s.pending;
        const auto targets = physisTargets(world, event.entity);
        if (targets.empty()) {
            ++s.skipped;
            continue;
        }
        if (s.delivered >= maxEvents) continue;
        bool ok = true;
        for (const Entity t : targets) {
            const auto* c = static_cast<const World&>(world).tryGetConst<Chunk>(t);
            const std::int64_t amount = std::min<std::int64_t>(kMaxHealth, c->health + c->armor);
            ok = applyDamage(world, {allocateDamageKey(world), t, std::max<std::int64_t>(1, amount)}) && ok;
        }
        if (ok && physis::acknowledgeNatureFracture(world, event.entity, event.eventKey, event.climateTick)) ++s.delivered;
        else ++s.failed;  // stays pending: retried on the next call (queued hits are idempotent on a broken chunk)
    }
    return s;
}

// ---- StructureDestruction ----
struct StructureImport {
    Entity destructible = kNullEntity;
    std::map<std::int64_t, Entity> pieces;  // structure piece id -> chunk
    std::size_t bonds = 0, children = 0;
};
// Bond strength between imported pieces: the legacy model has support only (no load limits), so the default is the
// strongest bond; pass a lower value with Settings::loadPaths to let weight break joints.
inline std::optional<StructureImport> importStructure(World& world, const lib::mechanics::StructureState& state,
                                                      const lib::mechanics::StructureConfig& config, Destructible d = {},
                                                      std::int64_t bondStrength = fracture::kMaxBondStrength) {
    if (!lib::mechanics::valid(state) || !lib::mechanics::valid(config) || bondStrength < 1 ||
        bondStrength > fracture::kMaxBondStrength)
        return std::nullopt;
    StructureImport out;
    out.destructible = createDestructible(world, d);
    if (!out.destructible.valid()) return std::nullopt;
    for (const auto& [id, p] : state.pieces) {
        const Entity c = addChunk(world, out.destructible, {kNullEntity, p.health, p.armor, p.anchored, p.box, 1});
        if (!c.valid()) return std::nullopt;
        out.pieces.emplace(id, c);
    }
    const Real tol = config.contactTolerance;
    for (auto a = state.pieces.begin(); a != state.pieces.end(); ++a)
        for (auto b = std::next(a); b != state.pieces.end(); ++b)
            if (lib::mechanics::touching(a->second.box, b->second.box, tol)) {
                if (!addBond(world, out.pieces.at(a->first), out.pieces.at(b->first), bondStrength).valid()) return std::nullopt;
                ++out.bonds;
            }
    // Fracture grids: dormant children, bonded to each other face to face and to the parent's touching neighbours.
    for (const auto& [id, p] : state.pieces) {
        const int nx = p.fractureX, ny = p.fractureY, nz = p.fractureZ;
        if (nx * ny * nz <= 1) continue;
        const Entity parent = out.pieces.at(id);
        const auto size = p.box.max - p.box.min;
        std::vector<Entity> grid(std::size_t(nx * ny * nz));
        const std::int64_t share = std::max<std::int64_t>(1, p.health);
        for (int z = 0; z < nz; ++z)
            for (int y = 0; y < ny; ++y)
                for (int x = 0; x < nx; ++x) {
                    world::Bounds b;
                    b.min = p.box.min + Vec3{size.x * Real::fromRatio(x, nx), size.y * Real::fromRatio(y, ny), size.z * Real::fromRatio(z, nz)};
                    b.max = p.box.min + Vec3{size.x * Real::fromRatio(x + 1, nx), size.y * Real::fromRatio(y + 1, ny), size.z * Real::fromRatio(z + 1, nz)};
                    const Entity c = addChunk(world, out.destructible, {parent, share, p.armor, p.anchored && y == 0, b, 1});
                    if (!c.valid()) return std::nullopt;
                    grid[std::size_t((z * ny + y) * nx + x)] = c;
                    ++out.children;
                }
        auto at = [&](int x, int y, int z) { return grid[std::size_t((z * ny + y) * nx + x)]; };
        for (int z = 0; z < nz; ++z)
            for (int y = 0; y < ny; ++y)
                for (int x = 0; x < nx; ++x) {
                    if (x + 1 < nx && addBond(world, at(x, y, z), at(x + 1, y, z), bondStrength).valid()) ++out.bonds;
                    if (y + 1 < ny && addBond(world, at(x, y, z), at(x, y + 1, z), bondStrength).valid()) ++out.bonds;
                    if (z + 1 < nz && addBond(world, at(x, y, z), at(x, y, z + 1), bondStrength).valid()) ++out.bonds;
                }
        for (const auto& [oid, o] : state.pieces) {
            if (oid == id || !lib::mechanics::touching(p.box, o.box, tol)) continue;
            for (const Entity c : grid)
                if (lib::mechanics::touching(static_cast<const World&>(world).tryGetConst<Chunk>(c)->box, o.box, tol) &&
                    addBond(world, c, out.pieces.at(oid), bondStrength).valid())
                    ++out.bonds;
        }
    }
    return out;
}
// A legacy damage sphere as SHATTER area damage (key allocated). Radius is capped at 128 m, amount at 2^30.
inline bool applyStructureDamage(World& world, const lib::mechanics::StructureDamage& d) {
    AreaDamageRequest q;
    q.key = allocateDamageKey(world);
    q.centre = d.center;
    q.radius = fxMin(d.radius, Real::fromInt(128));
    q.amount = std::clamp<std::int64_t>(d.amount, 1, kMaxAreaAmount);
    return applyAreaDamage(world, q);
}

}  // namespace aiverse::destruction
