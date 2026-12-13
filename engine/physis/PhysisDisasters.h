// PHYSIS Stage 4: optional deterministic wildfire / shallow flood / quake layer.
// Generic spatial ECS state. No game, renderer, or platform dependencies.
#pragma once
#include "PhysisEnvironment.h"
#include <array>
#include <algorithm>

namespace aiverse::physis {

struct HazardCell {
    Real fuel = Real::fromInt(1); // remaining flammable fuel, normalized
    Real fire{};                   // local fire intensity, normalized
    Real waterDepth{};             // metres above terrain (shallow approximation)
    Real quake{};                  // instantaneous normalized ground-shaking intensity
};

// Select exactly one water authority per world. When NEREID (or any external
// water service) is authoritative, PHYSIS retains fire/quake but does not
// advance its standalone shallow-water approximation.
enum class FloodMode : std::uint8_t { LocalShallow = 0, ExternalAuthority = 1 };

struct DisasterConfig {
    Real fireSpreadRate = Real::fromRatio(1, 16);
    Real fireGrowthRate = Real::fromRatio(1, 64);
    Real fuelConsumptionRate = Real::fromRatio(1, 128);
    Real rainSuppressionRate = Real::fromRatio(1, 8);
    Real wetnessSuppressionRate = Real::fromRatio(1, 64);
    Real rainInflowRate = Real::fromRatio(1, 64); // metres per normalized rain tick
    Real waterFlowFraction = Real::fromRatio(1, 4);
    Real evaporationRate{}; // metres / tick; explicit zero by default
};

// Disasters own their fixed-tick guard in a world resource for rollback.
struct DisasterState {
    DisasterConfig config{};
    std::uint64_t lastProcessedTick = 0;
};

// A generic timed, spatial event. Consumers decide whether to shake a camera,
// stress a building or produce audiovisual FX; PHYSIS doesn't access them.
struct QuakeEvent {
    std::int32_t centerX = 0;
    std::int32_t centerZ = 0;
    Real radiusCells = Real::fromInt(8);
    Real magnitude = Real::fromInt(1);
    std::uint64_t startTick = 1;
    std::uint32_t durationTicks = 30;
};

inline void initializeDisasters(World& world, DisasterConfig config = {}) {
    const auto* state = world.resourceConst<State>();
    if (!state) throw std::logic_error("PHYSIS required before disasters");
    if (world.resourceConst<DisasterState>())
        throw std::logic_error("PHYSIS disasters already initialized");
    if (config.fireSpreadRate < Real{} || config.fireGrowthRate < Real{} ||
        config.fuelConsumptionRate < Real{} || config.rainSuppressionRate < Real{} ||
        config.wetnessSuppressionRate < Real{} || config.rainInflowRate < Real{} ||
        config.waterFlowFraction < Real{} ||
        config.waterFlowFraction > Real::fromInt(1) ||
        config.evaporationRate < Real{})
        throw std::invalid_argument("negative/invalid PHYSIS disaster coefficients");
    for (Entity entity : state->cells)
        if (world.alive(entity) && !world.has<HazardCell>(entity))
            world.add<HazardCell>(entity, HazardCell{});
    world.setResource<DisasterState>(DisasterState{config, state->tick});
}

inline bool ignite(World& world, std::int32_t x, std::int32_t z,
                   Real strength = Real::fromInt(1)) {
    if (!world.resourceConst<DisasterState>()) return false;
    auto* hazard = world.tryGet<HazardCell>(cellAt(world, x, z));
    if (!hazard || hazard->fuel <= Real{}) return false;
    hazard->fire = fxClamp(fxMax(hazard->fire, strength), Real{}, Real::fromInt(1));
    return true;
}

inline bool hazardAt(const World& world, std::int32_t x, std::int32_t z,
                     HazardCell& output) {
    const auto* hazard = world.tryGetConst<HazardCell>(cellAt(world, x, z));
    if (!hazard) return false;
    output = *hazard;
    return true;
}

inline void advanceDisasters(World& world,
                             FloodMode floodMode = FloodMode::LocalShallow) {
    if (floodMode != FloodMode::LocalShallow && floodMode != FloodMode::ExternalAuthority)
        throw std::invalid_argument("invalid PHYSIS flood authority");
    const auto* climate = world.resourceConst<State>();
    auto* disaster = world.resource<DisasterState>();
    if (!climate || !disaster) throw std::logic_error("PHYSIS disasters not initialized");
    // The atmosphere / surface update must have committed exactly one tick.
    if (climate->tick != disaster->lastProcessedTick + 1)
        throw std::logic_error("PHYSIS disaster step must follow one climate tick");
    const auto config = disaster->config;
    const std::int32_t width = climate->settings.width;
    const std::int32_t height = climate->settings.height;
    const std::size_t count = climate->cells.size();
    std::vector<HazardCell> old(count);
    std::vector<HazardCell> next(count);
    // Flood transfer is recorded per SOURCE cell and direction, then gathered
    // per RECEIVING cell, so parallel lanes never write a neighbour's slot.
    // Integer raw sums are order independent: bit-identical to the old
    // scatter loop (tests/physis_parallel_test.cpp).
    std::vector<std::array<std::int64_t, 4>> outflow(count, std::array<std::int64_t, 4>{});
    std::vector<Cell> positions(count);
    std::vector<Atmosphere> air(count);
    std::vector<Surface> surfaces(count);

    // Read phase: snapshot each component once; subsequent work cannot observe
    // writes from this same disaster step.
    const World& view = world;
    forEachCellRange(count, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            const Entity entity = climate->cells[i];
            if (const auto* value = view.tryGetConst<HazardCell>(entity)) old[i] = *value;
            if (const auto* value = view.tryGetConst<Cell>(entity)) positions[i] = *value;
            if (const auto* value = view.tryGetConst<Atmosphere>(entity)) air[i] = *value;
            if (const auto* value = view.tryGetConst<Surface>(entity)) surfaces[i] = *value;
            next[i] = old[i];
        }
    });
    const std::array<std::int32_t, 4> dx{1, -1, 0, 0};
    const std::array<std::int32_t, 4> dz{0, 0, 1, -1};
    const auto cellCount = std::size_t(width) * std::size_t(height);
    // Streaming (PhysisStreaming.h): dormant cells keep their hazard state and
    // are walls for flood transfer; active cells still read their frozen fire.
    const auto* mask = view.resourceConst<ActiveChunks>();
    forEachCellRange(std::min(count, cellCount), [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            if (!cellSimulated(mask, width, i)) continue;
            const auto x = std::int32_t(i % std::size_t(width));
            const auto z = std::int32_t(i / std::size_t(width));
            const auto& prior = old[i];
            auto& result = next[i];
            Real neighborFire{};
            const auto head = positions[i].elevation + prior.waterDepth;
            std::array<std::size_t, 4> drainDirections{};
            std::array<std::int64_t, 4> gradients{};
            std::size_t drainCount = 0;
            std::int64_t totalGradient = 0;
            for (std::size_t direction = 0; direction < 4; ++direction) {
                const auto nx = x + dx[direction], nz = z + dz[direction];
                if (nx < 0 || nz < 0 || nx >= width || nz >= height) continue;
                const auto j = std::size_t(nz) * std::size_t(width) + std::size_t(nx);
                // Embers travel from the burning neighbour j into this cell i,
                // i.e. along (-dx,-dz). The SOURCE cell's wind carries them:
                // a tailwind (wind blowing from j towards i) speeds spread up
                // to 2x at 20 m/s; a headwind suppresses it down to 1/4.
                // (Before 2026-11-21 the sign was inverted and the target
                // cell's wind was used, so fire crept upwind.)
                const auto& sourceWind = air[j].wind;
                const auto along = direction < 2
                    ? (dx[direction] > 0 ? -sourceWind.x : sourceWind.x)
                    : (dz[direction] > 0 ? -sourceWind.y : sourceWind.y);
                const auto windGain = fxClamp(along / 20, -Real::fromRatio(3, 4),
                                              Real::fromInt(1));
                neighborFire += old[j].fire * (Real::fromInt(1) + windGain);
                if (floodMode == FloodMode::LocalShallow && cellSimulated(mask, width, j)) {
                    const auto neighborHead = positions[j].elevation + old[j].waterDepth;
                    const auto gradient = q16((head - neighborHead));
                    if (gradient > 0) {
                        drainDirections[drainCount] = direction;
                        gradients[drainCount] = gradient;
                        totalGradient += gradient;
                        ++drainCount;
                    }
                }
            }
            const auto rainSuppression = air[i].rain * config.rainSuppressionRate;
            const auto wetSuppression = surfaces[i].wetness * config.wetnessSuppressionRate;
            const auto seededVariation = Real::fromRatio(
                std::int64_t(mix64(cellKey(climate->settings.seed,
                    positions[i].x, positions[i].z) ^ climate->tick) & 255ull), 1024);
            result.fire = fxClamp(prior.fire +
                neighborFire * config.fireSpreadRate *
                (Real::fromInt(1) + seededVariation) +
                prior.fire * config.fireGrowthRate -
                rainSuppression - wetSuppression, Real{}, Real::fromInt(1));
            result.fuel = fxClamp(prior.fuel - prior.fire * config.fuelConsumptionRate,
                                  Real{}, Real::fromInt(1));
            if (result.fuel <= Real{}) result.fire = Real{};

            // Each source has a bounded per-tick outflow. Opposite signed
            // integer-raw shares leave the source and reach the destination
            // for exact conservation in the absence of rain, evaporation and
            // depth clamping.
            if (floodMode == FloodMode::LocalShallow &&
                drainCount > 0 && prior.waterDepth > Real{} && totalGradient > 0) {
                std::int64_t outgoing = q16((prior.waterDepth *
                    config.waterFlowFraction));
                outgoing = std::min(outgoing, q16(prior.waterDepth));
                std::int64_t remainder = outgoing;
                for (std::size_t k = 0; k < drainCount; ++k) {
                    const std::int64_t share = (k + 1 == drainCount)
                        ? remainder : outgoing * gradients[k] / totalGradient;
                    outflow[i][drainDirections[k]] = share;
                    remainder -= share;
                }
            }
            result.quake = Real{};
            view.eachExistingConst<QuakeEvent>([&](Entity, const QuakeEvent& event) {
                if (event.radiusCells <= Real{} ||
                    climate->tick < event.startTick ||
                    climate->tick - event.startTick >= event.durationTicks)
                    return;
                const auto distance =
                    fxAbs(Real::fromInt(positions[i].x) - Real::fromInt(event.centerX)) +
                    fxAbs(Real::fromInt(positions[i].z) - Real::fromInt(event.centerZ));
                const auto falloff = fxClamp(Real::fromInt(1) -
                    distance / event.radiusCells, Real{}, Real::fromInt(1));
                result.quake = fxMax(result.quake,
                    fxClamp(event.magnitude * falloff, Real{}, Real::fromInt(1)));
            });
        }
    });
    // Commit phase. Read-only clients never see any partially propagated fire or
    // water depth during the computation of the next disaster state.
    if (cellPassIsParallel(count)) world.prepareExistingWrite<HazardCell>();
    forEachCellRange(count, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            if (i < cellCount && !cellSimulated(mask, width, i)) continue;   // dormant
            auto* hazard = world.tryGet<HazardCell>(climate->cells[i]);
            if (!hazard) continue;
            std::int64_t waterDelta = 0;
            if (floodMode == FloodMode::LocalShallow && i < cellCount) {
                const auto x = std::int32_t(i % std::size_t(width));
                const auto z = std::int32_t(i / std::size_t(width));
                for (std::size_t direction = 0; direction < 4; ++direction) {
                    waterDelta -= outflow[i][direction];
                    const auto nx = x + dx[direction], nz = z + dz[direction];
                    if (nx < 0 || nz < 0 || nx >= width || nz >= height) continue;
                    const auto j = std::size_t(nz) * std::size_t(width) + std::size_t(nx);
                    // Neighbour j sends to i along the opposite direction.
                    waterDelta += outflow[j][direction ^ 1u];
                }
            }
            // ExternalAuthority explicitly clears the legacy local flood cache.
            // NEREID owns water level/depth via its own ECS; never mirror it here.
            next[i].waterDepth = floodMode == FloodMode::LocalShallow ? fxClamp(
                old[i].waterDepth + fromQ16(waterDelta) +
                air[i].rain * config.rainInflowRate - config.evaporationRate,
                Real{}, Real::fromInt(100)) : Real{};
            *hazard = next[i];
        }
    });
    disaster->lastProcessedTick = climate->tick;
}

// Canonical opt-in scheduler for environments with disasters. Exactly one
// climate step and one disaster step; native projects may keep either separate.
inline void advanceEnvironmentWithDisasters(
    World& world, FloodMode floodMode = FloodMode::LocalShallow) {
    // Reject invalid host configuration before advancing authoritative climate.
    if (floodMode != FloodMode::LocalShallow && floodMode != FloodMode::ExternalAuthority)
        throw std::invalid_argument("invalid PHYSIS flood authority");
    advanceEnvironment(world);
    advanceDisasters(world, floodMode);
}

} // namespace aiverse::physis
