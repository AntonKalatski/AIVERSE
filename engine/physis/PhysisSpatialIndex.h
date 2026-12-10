// PHYSIS Stage 16 — read-only spatial acceleration for wind, gravity and storms.
// Index owns a copy-on-write ECS snapshot. Never serialized; rebuild at tick
// boundaries or after world edits/rollback. No Box3D, Terra, Water or genres.
#pragma once
#include "PhysisPresentation.h"
#include "engine/spatial/BudgetedPointBuckets.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace aiverse::physis {

struct FieldIndexSettings {
    std::int32_t tileSizeMeters = 256;
    std::uint32_t maxTilesPerVolume = 1024; // larger volumes use a global list
    // Per field type: prevents unbounded total bucket memory when MANY small
    // overlapping volumes are present (per-volume limits alone are insufficient).
    std::uint32_t maxTotalBucketReferences = 65536;
};

struct FieldIndexStats {
    std::size_t windZones = 0;
    std::size_t shelters = 0;
    std::size_t gravityFields = 0;
    std::size_t storms = 0;
    std::size_t bucketReferences = 0;
    std::size_t globalReferences = 0;
};

// Preserve the PHYSIS floor helper as a shared integer operation.
inline std::int64_t indexFloorDiv(std::int64_t value,std::int64_t divisor) {
    return spatial::integerCellFloor(value,divisor);
}

// Typed payloads retain ECS iteration order. SPATIUM owns candidate bins,
// reference budgets and allocation-free ordered local/global traversal.
// Precise Y/radius/time checks remain in the existing PHYSIS samplers.
template<class T>
class FieldBuckets {
    struct Entry {
        Entity entity{};
        T data{};
    };
    std::vector<Entry> entries_;
    spatial::BudgetedPointBuckets<2> index_;
public:
    explicit FieldBuckets(const FieldIndexSettings& settings)
        : index_({std::int64_t(settings.tileSizeMeters)*Fixed::kOne,
                  settings.maxTilesPerVolume,settings.maxTotalBucketReferences}) {}
    std::size_t size() const { return entries_.size(); }
    std::size_t bucketReferences() const { return index_.bucketReferences(); }
    std::size_t globalReferences() const { return index_.globalReferences(); }

    void add(Entity entity,const T& data,Vec3 center,Fixed radius,bool global) {
        if(!global && radius<=Fixed{})return;
        entries_.push_back({entity,data});
        if(global)index_.appendGlobal();
        else index_.appendCentered({center.x.raw,center.z.raw},radius.raw);
    }
    template<class Visitor>
    void at(Vec3 position,Visitor&& callback) const {
        index_.forEachCandidate({position.x.raw,position.z.raw},[&](std::size_t ordinal){
            const auto& value=entries_[ordinal];
            callback(value.entity,value.data);
        });
    }
    std::size_t candidates(Vec3 position) const {
        return index_.candidateCount({position.x.raw,position.z.raw});
    }
};

class FieldSpatialIndex {
    World snapshot_;
    FieldIndexSettings settings_{};
    FieldBuckets<WindZone> wind_;
    FieldBuckets<WindShelter> shelter_;
    FieldBuckets<GravityField> gravity_;
    FieldBuckets<StormEvent> storm_;
    static FieldIndexSettings validatedSettings(FieldIndexSettings config) {
        if (config.tileSizeMeters <= 0 || config.tileSizeMeters > 1000000 ||
            config.maxTilesPerVolume == 0 || config.maxTilesPerVolume > 4096 ||
            config.maxTotalBucketReferences == 0 ||
            config.maxTotalBucketReferences > 1048576)
            throw std::invalid_argument("PHYSIS spatial index settings");
        return config;
    }
public:
    explicit FieldSpatialIndex(const World& world, FieldIndexSettings config = {})
        : snapshot_(world), settings_(validatedSettings(config)),
          wind_(settings_), shelter_(settings_), gravity_(settings_), storm_(settings_) {
        snapshot_.eachExistingConst<WindZone>([&](Entity e, const WindZone& v) {
            wind_.add(e, v, v.center, v.radiusMeters, false);
        });
        snapshot_.eachExistingConst<WindShelter>([&](Entity e, const WindShelter& v) {
            shelter_.add(e, v, v.center, v.radiusMeters, false);
        });
        snapshot_.eachExistingConst<GravityField>([&](Entity e, const GravityField& v) {
            if (!v.enabled) return;
            const bool global = v.mode == GravityMode::Uniform && v.radiusMeters == Fixed{};
            gravity_.add(e, v, v.center, v.radiusMeters, global);
        });
        snapshot_.eachExistingConst<StormEvent>([&](Entity e, const StormEvent& v) {
            if (!v.enabled || v.outerRadiusMeters <= v.eyeRadiusMeters ||
                v.eyeRadiusMeters <= Fixed{} || v.heightMeters <= Fixed{}) return;
            storm_.add(e, v, v.center, v.outerRadiusMeters, false);
        });
    }

    const World& world() const { return snapshot_; }
    FieldIndexStats stats() const {
        return {wind_.size(), shelter_.size(), gravity_.size(), storm_.size(),
                wind_.bucketReferences() + shelter_.bucketReferences() +
                gravity_.bucketReferences() + storm_.bucketReferences(),
                wind_.globalReferences() + shelter_.globalReferences() +
                gravity_.globalReferences() + storm_.globalReferences()};
    }
    std::size_t candidateCount(Vec3 position) const {
        return wind_.candidates(position) +
               shelter_.candidates(position) +
               gravity_.candidates(position) +
               storm_.candidates(position);
    }

    Vec3 windAt(Vec3 position) const {
        return windAtWith(snapshot_, position,
            [&](auto&& callback) { wind_.at(position, callback); },
            [&](auto&& callback) { shelter_.at(position, callback); });
    }

    Vec3 gravityAt(Vec3 position) const {
        return gravityAtWith(snapshot_, position,
            [&](auto&& callback) { gravity_.at(position, callback); });
    }

    StormInfluence stormsAt(Vec3 position) const {
        const auto* state = snapshot_.resourceConst<State>();
        const auto tick = state ? state->tick : std::uint64_t(0);
        return stormsAtWith(snapshot_, position, tick,
            [&](auto&& callback) { storm_.at(position, callback); });
    }

    Vec3 windWithStormsAt(Vec3 position) const {
        const Vec3 base = windAt(position);
        if (!snapshot_.resourceConst<State>()) return base;
        const Vec3 swirl = stormsAt(position).wind;
        const Fixed cap = Fixed::fromInt(200);
        return {fxClamp(base.x + swirl.x, -cap, cap),
                fxClamp(base.y + swirl.y, -cap, cap),
                fxClamp(base.z + swirl.z, -cap, cap)};
    }

    // Same copied, read-only 3D payload as sampleNatureField(World,...).
    // Returned values stay pinned to this snapshot even when the source World
    // changes or rolls back. Rebuild the index to observe new ECS state.
    bool sample(Vec3 position, NatureFieldSample& output) const {
        const auto* state = snapshot_.resourceConst<State>();
        if (!state) return false;
        NatureFieldSample result;
        result.position = position;
        result.tick = state->tick;
        result.windVelocity = windWithStormsAt(position);
        result.gravityAcceleration = gravityAt(position);
        result.storms = stormsAt(position);
        const Entity cellEntity = cellAtPosition(snapshot_, position);
        if (const auto* coord = snapshot_.tryGetConst<Cell>(cellEntity)) {
            result.hasAtmosphere = environmentAt(snapshot_, coord->x, coord->z,
                                                  result.environment);
            if (const auto* atmosphere = snapshot_.tryGetConst<Atmosphere>(cellEntity))
                result.pressureHpa = atmosphere->pressure;
            if (const auto* hazard = snapshot_.tryGetConst<HazardCell>(cellEntity)) {
                result.hazards = *hazard;
                result.hasHazards = true;
            }
        }
        output = result;
        return true;
    }
};

} // namespace aiverse::physis
