// Stage 87: host-owned, deterministic fracture -> rooted-plant fall ledger.
// Lives outside PHYSIS core. Simulation + World own save/rollback; Box3D is
// only a reconstructed consumer. This is not NEREID water or Terra soil logic.
#pragma once
#include "engine/physis/PhysisFractureDelivery.h"
#include "engine/sim/Simulation.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <compare>
#include <limits>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace aiverse::world {

struct NatureFallPlantId {
    std::uint32_t speciesId = 0;
    std::uint64_t plantKey = 0;
    constexpr auto operator<=>(const NatureFallPlantId&) const = default;
};

// The stable TerraWeave plant a rooted-plant entity stands for: a component on that entity (ECS-only E2.4;
// formerly a sorted binding vector in NatureFallHostState). It leaves with the entity.
struct NatureFallPlant {
    NatureFallPlantId plant{};
};

struct NatureFallRecord {
    std::uint64_t entityPacked = 0;
    std::uint64_t climateTick = 0;
    std::uint64_t eventKey = 0;
    NatureFallPlantId plant{};
    // TerraWeave PlantFallEvent payload, stored as exact integers. No float.
    std::uint8_t habit = 0; // 0 tree, 1 shrub, never 2 grass
    std::int64_t xCm = 0, zCm = 0;
    std::int32_t plantedHeightCm = 0;
    std::int32_t directionXPermille = 0, directionZPermille = 0;
    std::uint32_t supportPermille = 0, exposedCm = 0;
    std::uint64_t soilRevision = 0;
    bool active = true; // false after a trusted repair/replant
};

struct NatureFallHostState {
    static constexpr std::size_t kMaxBindings = 8192;
    static constexpr std::size_t kMaxRecords = 32768;
    std::uint64_t revision = 0;
    std::vector<NatureFallRecord> records;  // sorted by (entity,tick,key)
};

inline void io(Archive& a, NatureFallPlantId& value) {
    a(value.speciesId, value.plantKey);
}
inline void io(Archive& a, NatureFallPlant& value) {
    a(value.plant);
}
inline const NatureFallPlantId* natureFallPlantOf(const World& world, Entity entity) {
    const auto* bound = world.tryGetConst<NatureFallPlant>(entity);
    return bound ? &bound->plant : nullptr;
}
// Load check: each component names a real plant and no plant is bound to two entities.
inline bool natureFallPlantsValid(const World& world, std::string& why) {
    std::set<NatureFallPlantId> seen;
    bool ok = true;
    world.eachExistingConst<NatureFallPlant>([&](Entity, const NatureFallPlant& b) {
        if (!b.plant.speciesId || !b.plant.plantKey || !seen.insert(b.plant).second) ok = false;
    });
    if (!ok) why = "nature fall: empty or duplicate rooted plant binding";
    return ok && seen.size() <= NatureFallHostState::kMaxBindings;
}
inline void io(Archive& a, NatureFallRecord& value) {
    a(value.entityPacked, value.climateTick, value.eventKey, value.plant,
      value.habit, value.xCm, value.zCm, value.plantedHeightCm,
      value.directionXPermille, value.directionZPermille,
      value.supportPermille, value.exposedCm, value.soilRevision, value.active);
}
inline bool natureFallValid(const NatureFallRecord& r) {
    return r.entityPacked != kNullEntity.packed() && r.eventKey != 0 &&
           r.plant.speciesId != 0 && r.plant.plantKey != 0 &&
           r.habit <= 1 && r.directionXPermille >= -1000 &&
           r.directionXPermille <= 1000 &&
           r.directionZPermille >= -1000 &&
           r.directionZPermille <= 1000 &&
           r.supportPermille <= 1000;
}
inline bool natureFallRecordLess(const NatureFallRecord& a,
                                 const NatureFallRecord& b) {
    if (a.entityPacked != b.entityPacked)
        return a.entityPacked < b.entityPacked;
    if (a.climateTick != b.climateTick)
        return a.climateTick < b.climateTick;
    return a.eventKey < b.eventKey;
}

// Dedicated bounded v1 resource. Defaults OFF: an opt-in game must explicitly
// register this before the persistent ECS registry is sealed in setup().
inline void io(Archive& a, NatureFallHostState& value) {
    a(value.revision);
    std::uint32_t count = a.count(value.records.size(), 76);
    if (count > NatureFallHostState::kMaxRecords) { a.fail(); return; }
    if (!a.writing()) value.records.resize(count);
    for (auto& item : value.records) {
        if (!a.ok()) return;
        a(item);
    }
    if (!a.writing() && a.ok()) {
        std::set<NatureFallPlantId> activePlants;
        for (std::size_t i = 0; i < value.records.size(); ++i) {
            const auto& item = value.records[i];
            if (!natureFallValid(item) ||
                (i && !natureFallRecordLess(
                    value.records[i-1], item)) ||
                (item.active && !activePlants.insert(item.plant).second)) {
                a.fail(); return;
            }
        }
    }
}

inline void installNatureFallHost(Simulation& sim) {
    // v2: the plant bindings moved out of the resource into NatureFallPlant components (ECS-only E2.4).
    sim.registerPersistentResource<NatureFallHostState>(
        "world.physis_nature_fall", 2);
    sim.registerPersistentComponent<NatureFallPlant>(
        "world.physis_nature_fall_plant", 1);
    // Corrupt imported state must never alias one rooted plant to several entities (duplicate physical bodies).
    sim.addPersistentLoadValidator("world.physis_nature_fall_plant", natureFallPlantsValid);
    if (!sim.world().resourceConst<NatureFallHostState>())
        sim.world().setResource<NatureFallHostState>(NatureFallHostState{});
}

// A binding is a generation-safe ECS Entity -> TerraWeave stable plant key.
// One active entity may not claim a plant already bound to another entity.
inline bool bindNatureFallPlant(World& world, Entity entity,
                               NatureFallPlantId plant) {
    if (!world.alive(entity) || !plant.speciesId || !plant.plantKey)
        return false;
    const auto* original = world.resourceConst<NatureFallHostState>();
    if (!original) throw std::logic_error("nature fall host not installed");
    if (const auto* bound = natureFallPlantOf(world, entity))
        return *bound == plant;
    bool taken = false;
    world.eachExistingConst<NatureFallPlant>([&](Entity, const NatureFallPlant& b) { taken = taken || b.plant == plant; });
    if (taken || world.countExisting<NatureFallPlant>() >= NatureFallHostState::kMaxBindings)
        return false;
    if (original->revision == UINT64_MAX)
        throw std::overflow_error("nature fall host revision overflow");
    world.add<NatureFallPlant>(entity, NatureFallPlant{plant});
    ++world.resource<NatureFallHostState>()->revision;
    return true;
}

// Release a generation-safe association after a game object is removed or
// a plant is replaced. Never detach an object with an active fall record:
// the host must durably repair/transfer that record first.
inline bool unbindNatureFallPlant(World& world, Entity entity) {
    const auto* original = world.resourceConst<NatureFallHostState>();
    if (!original) throw std::logic_error("nature fall host not installed");
    if (!natureFallPlantOf(world, entity))
        return false;
    const auto packed = entity.packed();
    for (const auto& event : original->records)
        if (event.entityPacked == packed && event.active)
            return false;
    if (original->revision == UINT64_MAX)
        throw std::overflow_error("nature fall host revision overflow");
    world.remove<NatureFallPlant>(entity);
    ++world.resource<NatureFallHostState>()->revision;
    return true;
}

// Returns true only when the record is already stored in the authoritative
// World resource. Invoke within the PHYSIS dispatcher sink. The enclosing
// committed World save/snapshot is the durable record, NOT a Box3D body.
// Physical reconciliation must run in a separate post-tick owner barrier.
inline physis::NatureFractureDisposition stageNatureFall(
        World& world, const physis::NatureFractureEvent& source,
        const NatureFallRecord& record) {
    using physis::NatureFractureDisposition;
    if (!world.alive(source.entity) || !natureFallValid(record) ||
        record.entityPacked != source.entity.packed() ||
        record.eventKey != source.eventKey ||
        record.climateTick != source.climateTick || !record.active)
        return NatureFractureDisposition::Retry;
    const auto* box = static_cast<const World&>(world)
        .tryGetConst<physis::NatureFractureOutboxComponent>(source.entity);
    const auto* state = world.resourceConst<NatureFallHostState>();
    if (!state) throw std::logic_error("nature fall host not installed");
    if (!box || box->delivery != physis::NatureFractureDelivery::Pending ||
        box->eventKey != source.eventKey ||
        box->climateTick != source.climateTick)
        return NatureFractureDisposition::Retry;
    const auto* binding = natureFallPlantOf(world, source.entity);
    if (!binding || *binding != record.plant)
        return NatureFractureDisposition::Retry;

    const auto it = std::lower_bound(state->records.begin(),
        state->records.end(), record, natureFallRecordLess);
    if (it != state->records.end() &&
        !natureFallRecordLess(record, *it) &&
        !natureFallRecordLess(*it, record)) {
        // A replay must match the original payload byte-for-byte.
        // Collision or changed terrain is not a new authoritative event.
        const auto& old = *it;
        if (old.plant != record.plant || old.habit != record.habit ||
            old.xCm != record.xCm || old.zCm != record.zCm ||
            old.plantedHeightCm != record.plantedHeightCm ||
            old.directionXPermille != record.directionXPermille ||
            old.directionZPermille != record.directionZPermille ||
            old.supportPermille != record.supportPermille ||
            old.exposedCm != record.exposedCm ||
            old.soilRevision != record.soilRevision || !old.active)
            return NatureFractureDisposition::Retry;
        return NatureFractureDisposition::DurablyCommitted;
    }
    if (state->records.size() >= NatureFallHostState::kMaxRecords)
        return NatureFractureDisposition::Retry;
    for (const auto& prior : state->records)
        if (prior.plant == record.plant && prior.active)
            return NatureFractureDisposition::Retry;
    auto updated = *state;
    auto pos = std::lower_bound(updated.records.begin(),
        updated.records.end(), record, natureFallRecordLess);
    updated.records.insert(pos, record);
    if (updated.revision == UINT64_MAX)
        throw std::overflow_error("nature fall host revision overflow");
    ++updated.revision;
    world.setResource<NatureFallHostState>(std::move(updated));
    return NatureFractureDisposition::DurablyCommitted;
}

// Call after PHYSIS rearm succeeded and the game has committed the repaired
// rooted-plant state. Tombstones remain for replay/deduplication; Box3D's
// derived body is removed by reconcile, not by authoritative simulation.
inline bool retireNatureFall(World& world, Entity entity,
                             std::uint64_t key, std::uint64_t tick) {
    const auto* original = world.resourceConst<NatureFallHostState>();
    if (!original) throw std::logic_error("nature fall host not installed");
    const NatureFallRecord lookup{entity.packed(), tick, key};
    const auto it = std::lower_bound(original->records.begin(),
        original->records.end(), lookup, natureFallRecordLess);
    if (it == original->records.end() ||
        natureFallRecordLess(lookup, *it) || natureFallRecordLess(*it, lookup) ||
        !it->active) return false;
    const auto* box = static_cast<const World&>(world)
        .tryGetConst<physis::NatureFractureOutboxComponent>(entity);
    if (!world.alive(entity) || !box ||
        box->delivery != physis::NatureFractureDelivery::Empty ||
        box->eventKey != key || box->climateTick != tick)
        return false;
    auto updated = *original;
    updated.records[std::size_t(it - original->records.begin())].active = false;
    if (updated.revision == UINT64_MAX)
        throw std::overflow_error("nature fall host revision overflow");
    ++updated.revision;
    world.setResource<NatureFallHostState>(std::move(updated));
    return true;
}

// The host may trim retired tombstones only AFTER its maximum rollback,
// replay, replication and checkpoint horizon has passed. Never prune active
// falls. Bounded work also protects large-world save sizes.
inline std::size_t pruneNatureFallHistory(
        World& world, std::uint64_t beforeTick,
        std::size_t maxRemove = 256) {
    if (maxRemove == 0 || maxRemove > 4096)
        throw std::invalid_argument("nature fall prune budget 1..4096");
    const auto* source = world.resourceConst<NatureFallHostState>();
    if (!source) throw std::logic_error("nature fall host not installed");
    auto staged = *source;
    std::size_t removed = 0;
    auto it = staged.records.begin();
    while (it != staged.records.end() && removed < maxRemove) {
        if (!it->active && it->climateTick < beforeTick) {
            it = staged.records.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    if (removed) {
        if (staged.revision == UINT64_MAX)
            throw std::overflow_error("nature fall host revision overflow");
        ++staged.revision;
        world.setResource<NatureFallHostState>(std::move(staged));
    }
    return removed;
}

} // namespace aiverse::world
