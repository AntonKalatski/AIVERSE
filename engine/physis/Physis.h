// PHYSIS: game-independent, authoritative environmental simulation (stage 1).
// Uses only the common AIVERSE ECS and deterministic Q47.16 Fixed arithmetic.
// A game or server drives advance() exactly once per committed fixed simulation tick.
#pragma once
#include "../core/ECS.h"
#include "engine/core/HashPrimitives.h"
#include "../core/Fixed.h"
#include "PhysisParallel.h"
#include "PhysisChunkMask.h"
#include "PhysisSnowpack.h"
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace aiverse::physis {

// Grid cell coordinates are independent of any game, map renderer or camera.
struct Cell {
    std::int32_t x = 0;
    std::int32_t z = 0;
    Real elevation{};
};

struct Atmosphere {
    Real temperature = Real::fromInt(15);  // degrees Celsius
    Real humidity = Real::fromRatio(1, 2); // relative 0..1
    Real pressure = Real::fromInt(1013);   // hPa (reserved for later simulation)
    Vec2 wind{};                            // x/z metres per second
    Real rain{};                          // rate normalized 0..1
    Real snow{};                          // rate normalized 0..1
};

struct Surface {
    Real wetness{};   // normalized 0..1, authoritative; renderers consume it
    Real snowpack{};  // metres of snow water-equivalent (simplified accumulation)
    Real ice{};       // normalized 0..1; freezing surface coverage
};

struct Settings {
    std::int32_t originX = 0;   // grid coordinates of the first cell
    std::int32_t originZ = 0;
    std::int32_t width = 16;
    std::int32_t height = 16;
    std::int32_t cellSizeMeters = 128;
    std::uint64_t seed = 1;
    Real baseTemperature = Real::fromInt(15);
    Real baseHumidity = Real::fromRatio(1, 2);
};

// Both state and cell components live in aiverse::World and participate in
// World copying/COW snapshots. No hidden clocks, globals, random engines or
// persistent raw pointers. Persistent Simulation save is NOT wired up yet.
struct State {
    Settings settings{};
    std::uint64_t tick = 0;
    std::vector<Entity> cells; // row-major, z * width + x
};

struct Sample {
    Cell cell{};
    Atmosphere atmosphere{};
    Surface surface{};
};

// Stateless, portable 64-bit avalanche; never use std::hash for simulation.
inline std::uint64_t mix64(std::uint64_t value) { return splitMix64(value); }

inline std::uint64_t cellKey(std::uint64_t seed, std::int32_t x, std::int32_t z) {
    return mix64(seed ^ (std::uint64_t(std::uint32_t(x)) << 32)
                      ^ std::uint64_t(std::uint32_t(z)));
}

inline std::int64_t floorDiv(std::int64_t numerator, std::int64_t denominator) {
    // denominator is positive (validated when initializing the world).
    const auto quotient = numerator / denominator;
    return numerator % denominator < 0 ? quotient - 1 : quotient;
}

inline void initialize(World& world, const Settings& config = {}) {
    if (world.resourceConst<State>()) {
        throw std::logic_error("PHYSIS already initialized in this World");
    }
    const std::int64_t count = std::int64_t(config.width) * config.height;
    if (config.width <= 0 || config.height <= 0 || count > 1048576 ||
        config.cellSizeMeters <= 0 ||
        std::int64_t(config.originX) + config.width > std::numeric_limits<std::int32_t>::max() ||
        std::int64_t(config.originZ) + config.height > std::numeric_limits<std::int32_t>::max() ||
        config.baseHumidity < Real{} || config.baseHumidity > Real::fromInt(1)) {
        throw std::invalid_argument("invalid PHYSIS grid or climate settings");
    }

    // Reserve before creating entities. Initialized cells are authoritative ECS data.
    State state;
    state.settings = config;
    state.cells.reserve(static_cast<std::size_t>(count));
    for (std::int32_t row = 0; row < config.height; ++row) {
        for (std::int32_t col = 0; col < config.width; ++col) {
            const auto x = config.originX + col;
            const auto z = config.originZ + row;
            Entity entity = world.create();
            world.add<Cell>(entity, Cell{x, z, {}});
            const std::uint64_t key = cellKey(config.seed, x, z);
            const auto temperatureNoise = std::int64_t(key & 1023ull) - 512;
            const auto humidityNoise = std::int64_t((key >> 10) & 1023ull) - 512;
            Atmosphere atmosphere;
            atmosphere.temperature = fxClamp(config.baseTemperature +
                fromQ16(temperatureNoise * 64), Real::fromInt(-80), Real::fromInt(80));
            atmosphere.humidity = fxClamp(config.baseHumidity +
                fromQ16(humidityNoise * 16), Real{}, Real::fromInt(1));
            world.add<Atmosphere>(entity, atmosphere);
            world.add<Surface>(entity, Surface{});
            state.cells.push_back(entity);
        }
    }
    world.setResource<State>(state);
}

inline Entity cellAt(const World& world, std::int32_t x, std::int32_t z) {
    const auto* state = world.resourceConst<State>();
    if (!state) return kNullEntity;
    const auto localX = std::int64_t(x) - state->settings.originX;
    const auto localZ = std::int64_t(z) - state->settings.originZ;
    if (localX < 0 || localZ < 0 ||
        localX >= state->settings.width || localZ >= state->settings.height)
        return kNullEntity;
    const auto index = static_cast<std::size_t>(localZ * state->settings.width + localX);
    const Entity entity = state->cells[index];
    return world.alive(entity) ? entity : kNullEntity;
}

inline Entity cellAtPosition(const World& world, Vec3 worldPosition) {
    const auto* state = world.resourceConst<State>();
    if (!state) return kNullEntity;
    const auto x = floorDiv(worldPosition.x.floorInt(), state->settings.cellSizeMeters);
    const auto z = floorDiv(worldPosition.z.floorInt(), state->settings.cellSizeMeters);
    if (x < std::numeric_limits<std::int32_t>::min() ||
        x > std::numeric_limits<std::int32_t>::max() ||
        z < std::numeric_limits<std::int32_t>::min() ||
        z > std::numeric_limits<std::int32_t>::max()) return kNullEntity;
    return cellAt(world, static_cast<std::int32_t>(x), static_cast<std::int32_t>(z));
}

inline bool read(const World& world, Entity entity, Sample& output) {
    const auto* position = world.tryGetConst<Cell>(entity);
    const auto* atmosphere = world.tryGetConst<Atmosphere>(entity);
    const auto* surface = world.tryGetConst<Surface>(entity);
    if (!position || !atmosphere || !surface) return false;
    output = Sample{*position, *atmosphere, *surface};
    return true;
}

inline bool sample(const World& world, std::int32_t x, std::int32_t z, Sample& output) {
    return read(world, cellAt(world, x, z), output);
}

// Stage-1 baseline evolution: localized seeded forcing, temperature / humidity
// relaxation, precipitation split and simple wetness/snow accumulation. This is
// NOT a physical weather-front solver, regional climate or fluid simulation.
// Optional deterministic forcing from independent climate / environmental modules.
struct Forcing {
    Real temperatureOffset{};
    Real humidityOffset{};
    Real pressureOffset{};
    Vec2 wind{};
    Real precipitationBoost{};
};

// Opt-in material response coefficients. Default values preserve the Stage-1
// rain/snow accumulation rates. All coefficients are per fixed simulation tick.
struct SurfaceParameters {
    Real wettingRate = Real::fromRatio(1, 16);
    Real dryingRate = Real::fromRatio(1, 256);
    Real snowAccumulationRate = Real::fromRatio(1, 128);
    Real meltRate = Real::fromRatio(1, 128);
    Real freezingRate = Real::fromRatio(1, 32);
    Real thawingRate = Real::fromRatio(1, 32);
    Real freezingPoint{};
};

// Opt in before simulation starts. Existing Surface.snowpack remains the
// SINGLE authoritative SWE owner. A nonzero legacy pack is initialized at
// the authored fresh density; no silent cross-save schema migration.
inline void initializeSnowpack(World& world,const SnowpackConfig& config={}) {
    const auto* state=world.resourceConst<State>();
    if(!state||world.resourceConst<SnowpackState>()||state->tick!=0||
       !validSnowpackConfig(config)||state->cells.size()>snowpackMaxCells)
        throw std::invalid_argument("PHYSIS snowpack requires a valid fresh grid and config");
    const World& read=world;
    for(const Entity e:state->cells){
        const auto* surface=read.tryGetConst<Surface>(e);
        if(!surface||surface->snowpack<Real{}||surface->snowpack>snowpackMaxSWE||
           read.tryGetConst<SnowpackLayer>(e))
            throw std::logic_error("PHYSIS invalid initial snowpack cell");
    }
    for(const Entity e:state->cells){
        SnowpackLayer layer;
        layer.depth=snowDepthFor(read.tryGetConst<Surface>(e)->snowpack,config.freshDensityPermille);
        world.add<SnowpackLayer>(e,layer);
    }
    world.setResource<SnowpackState>(SnowpackState{config,0});
}

// Renderer-neutral, read-only snapshot. An inactive chunk retains its
// last snow geometry; the melt amount is zero if not produced this tick.
// No implicit fallback from snowpack SWE to physical snow thickness.
struct SnowSurfaceSample {
    Real waterEquivalent{},depth{},density{},meltedSWE{};
    uint64_t climateTick=0,layerTick=0;
};
inline bool snowSurfaceAt(const World& world,Entity e,SnowSurfaceSample& output) {
    const auto* climate=world.resourceConst<State>();
    const auto* snow=world.resourceConst<SnowpackState>();
    const auto* surface=world.tryGetConst<Surface>(e);
    const auto* layer=world.tryGetConst<SnowpackLayer>(e);
    if(!climate||!snow||!surface||!layer||!validSnowpackConfig(snow->config)||
       !validSnowLayer(surface->snowpack,*layer,snow->config)||
       layer->lastTick>climate->tick||snow->lastTick!=climate->tick)
        return false;
    output={surface->snowpack,layer->depth,snowDensity({surface->snowpack,layer->depth}),
        layer->lastTick==climate->tick?layer->meltedSWE:Real{},climate->tick,layer->lastTick};
    return true;
}
inline bool snowSurfaceAt(const World& world,Vec3 position,SnowSurfaceSample& output) {
    const auto* climate=world.resourceConst<State>();
    if(!climate||climate->settings.cellSizeMeters<=0||
       climate->settings.width<=0||climate->settings.height<=0||
       uint64_t(climate->settings.width)*uint64_t(climate->settings.height)!=climate->cells.size())
        return false;
    return snowSurfaceAt(world,cellAtPosition(world,position),output);
}

namespace detail_snowpack {
struct Work {
    SnowColumn original{},next{};
    SnowpackLayer layer{};
    Real request{};
    std::size_t target=0;
    bool active=false;
};
}

// Native equal-area PHYSIS grid adapter. The pure column/transfer policy
// has no global coordinate assumptions. This adapter is explicitly planar;
// planetary hosts need body/face-aware links and unequal-area accounting.
// Closed inactive/missing/boundary edges: no mass is lost through them.
// Read all candidate columns before publishing anything. One outgoing
// cardinal edge per donor, deterministic row-major capacity contention;
// incoming snow cannot cascade onward in the same tick.
template<class SurfaceProvider>
inline void advanceSnowpack(World& world,SurfaceProvider&& getParameters) {
    const World& read=world;
    const auto* climate=read.resourceConst<State>();
    const auto* snow=read.resourceConst<SnowpackState>();
    if(!snow)return;
    if(!climate||!validSnowpackConfig(snow->config)||
       climate->tick==std::numeric_limits<uint64_t>::max()||
       climate->cells.size()>snowpackMaxCells||climate->settings.width<=0||
       climate->settings.height<=0||climate->settings.cellSizeMeters<=0||
       int64_t(climate->settings.originX)+climate->settings.width>std::numeric_limits<int32_t>::max()||
       int64_t(climate->settings.originZ)+climate->settings.height>std::numeric_limits<int32_t>::max()||
       uint64_t(climate->settings.width)*uint64_t(climate->settings.height)!=climate->cells.size())
        throw std::logic_error("PHYSIS invalid snowpack state");
    const uint64_t nextTick=climate->tick+1;
    if(snow->lastTick==nextTick)return; // same-tick explicit repeat is idempotent
    if(snow->lastTick!=climate->tick)throw std::logic_error("PHYSIS snowpack tick mismatch");
    const auto config=snow->config;
    const auto width=std::size_t(climate->settings.width),height=std::size_t(climate->settings.height);
    const auto* mask=read.resourceConst<ActiveChunks>();
    const auto& cells=climate->cells;
    std::vector<detail_snowpack::Work> work(cells.size());
    const auto maxTemp=Real::fromInt(80),maxWind=Real::fromInt(100);
    for(std::size_t i=0;i<cells.size();++i){
        auto& w=work[i];w.target=i;
        if(!cellSimulated(mask,climate->settings.width,i)||!read.alive(cells[i]))continue;
        const auto* coord=read.tryGetConst<Cell>(cells[i]);
        const auto* air=read.tryGetConst<Atmosphere>(cells[i]);
        const auto* surface=read.tryGetConst<Surface>(cells[i]);
        const auto* layer=read.tryGetConst<SnowpackLayer>(cells[i]);
        if(!coord||!air||!surface||!layer||
           coord->x!=climate->settings.originX+int32_t(i%width)||
           coord->z!=climate->settings.originZ+int32_t(i/width)||
           !validSnowLayer(surface->snowpack,*layer,config)||layer->lastTick>climate->tick)
            throw std::logic_error("PHYSIS invalid active snowpack cell");
        w.active=true;w.original={surface->snowpack,layer->depth};w.layer=*layer;
        const auto params=getParameters(*coord);
        const auto wx=fxClamp(air->wind.x,-maxWind,maxWind);
        const auto wz=fxClamp(air->wind.y,-maxWind,maxWind);
        const bool alongX=fxAbs(wx)>=fxAbs(wz); // deterministic tie policy
        const Real speed=alongX?wx:wz;
        const Real warm=fxClamp(air->temperature,-maxTemp,maxTemp)-
                         fxClamp(params.freezingPoint,-maxTemp,maxTemp);
        w.request=advanceSnowColumn(w.original,w.layer,{air->snow,warm,fxAbs(speed)},config);
        w.next=w.original;w.layer.lastTick=nextTick;
        if(w.request>Real{}){
            if(alongX&&speed>Real{}&&i%width+1<width)w.target=i+1;
            else if(alongX&&speed<Real{}&&i%width>0)w.target=i-1;
            else if(!alongX&&speed>Real{}&&i/width+1<height)w.target=i+width;
            else if(!alongX&&speed<Real{}&&i/width>0)w.target=i-width;
        }
    }
    for(std::size_t i=0;i<work.size();++i){
        auto& w=work[i];
        if(!w.active||w.target==i||!work[w.target].active)continue;
        auto& dst=work[w.target];
        const auto transfer=planSnowTransfer(w.original,dst.next,w.request);
        applySnowTransfer(w.next,dst.next,transfer);
    }
    // Detach writable pools before obtaining any pointers. This is a serial
    // authoritative barrier even when the ordinary atmosphere pass is parallel.
    (void)world.pool<Surface>();
    (void)world.pool<SnowpackLayer>();
    for(std::size_t i=0;i<work.size();++i){
        auto& w=work[i];if(!w.active)continue;
        normalizeSnowDepth(w.next,config);
        w.layer.depth=w.next.depth;
        world.tryGet<Surface>(cells[i])->snowpack=w.next.swe;
        *world.tryGet<SnowpackLayer>(cells[i])=w.layer;
    }
    world.resource<SnowpackState>()->lastTick=nextTick;
}

// External snow/ice authority (2026-12-14). A game whose seasons are scripted by its own calendar (snow cover
// and river ice follow the game's clock, not the weather) owns Surface.snowpack and Surface.ice; the climate
// pass keeps temperature, precipitation and wetness. One writer per field: with this resource set PHYSIS never
// writes snowpack or ice, and only writeSnowIce() below does. Map: "physis.snowIce": "external" (install()).
// Not persistent by itself: install() sets it from the map on every load; the Surface values are saved as usual.
struct SurfaceAuthority { bool externalSnowIce = false; };

inline bool externalSnowIce(const World& world) {
    const auto* authority = world.resourceConst<SurfaceAuthority>();
    return authority && authority->externalSnowIce;
}

// Writes snowpack (metres of snow water-equivalent, 0..10) and ice (0..1) of one grid cell (grid coordinates).
// Only for the external authority; returns false outside the grid.
inline bool writeSnowIce(World& world, std::int32_t x, std::int32_t z, Real snowpack, Real ice) {
    if (!externalSnowIce(world)) throw std::logic_error("PHYSIS snow/ice are simulated here: set physis.snowIce external");
    const Entity entity = cellAt(world, x, z);
    auto* surface = entity == kNullEntity ? nullptr : world.tryGet<Surface>(entity);
    if (!surface) return false;
    surface->snowpack = fxClamp(snowpack, Real{}, Real::fromInt(10));
    surface->ice = fxClamp(ice, Real{}, Real::fromInt(1));
    return true;
}

// Same values on every cell of the grid (a season that covers the whole map evenly).
inline void writeSnowIce(World& world, Real snowpack, Real ice) {
    if (!externalSnowIce(world)) throw std::logic_error("PHYSIS snow/ice are simulated here: set physis.snowIce external");
    const auto* state = world.resourceConst<State>();
    if (!state) throw std::logic_error("PHYSIS not initialized");
    const Real s = fxClamp(snowpack, Real{}, Real::fromInt(10)), i = fxClamp(ice, Real{}, Real::fromInt(1));
    for (const Entity entity : state->cells)
        if (auto* surface = world.alive(entity) ? world.tryGet<Surface>(entity) : nullptr) {
            if (surface->snowpack != s) surface->snowpack = s;
            if (surface->ice != i) surface->ice = i;
        }
}

// Standalone system pass: call only after atmosphere and before tick increment.
// Hosts that bypass advanceWith() may call this once with their own scheduling.
template<class SurfaceProvider>
inline void advanceSurface(World& world, SurfaceProvider&& getParameters) {
    const auto* state = world.resourceConst<State>();
    if (!state) throw std::logic_error("PHYSIS not initialized");
    const auto& cells = state->cells;
    const bool advancedSnow=world.resourceConst<SnowpackState>()!=nullptr;
    const bool external=externalSnowIce(world);   // the game writes snowpack and ice (writeSnowIce)
    if(advancedSnow&&external)throw std::logic_error("PHYSIS snowpack model and external snow/ice authority both set");
    if(advancedSnow)advanceSnowpack(world,getParameters);
    // Parallel lanes write disjoint Surface components: resolve COW first.
    if (cellPassIsParallel(cells.size())) world.prepareExistingWrite<Surface>();
    const auto* mask = world.resourceConst<ActiveChunks>();   // PhysisStreaming.h
    const auto width = state->settings.width;
    forEachCellRange(cells.size(), [&](std::size_t begin, std::size_t end) {
    for (std::size_t index = begin; index < end; ++index) {
        if (!cellSimulated(mask, width, index)) continue;   // dormant chunk
        const Entity entity = cells[index];
        if (!world.alive(entity)) continue;
        const auto* coord = world.tryGetConst<Cell>(entity);
        const auto* atmosphere = world.tryGetConst<Atmosphere>(entity);
        if (!coord || !atmosphere) continue;
        auto* surface = world.tryGet<Surface>(entity);
        if (!surface) continue;
        const SurfaceParameters parameters = getParameters(*coord);
        surface->wetness = fxClamp(
            surface->wetness + atmosphere->rain * parameters.wettingRate -
            parameters.dryingRate, Real{}, Real::fromInt(1));
        const bool frozen = atmosphere->temperature <= parameters.freezingPoint;
        if(external)continue;
        if(!advancedSnow)surface->snowpack = fxClamp(
            surface->snowpack + atmosphere->snow * parameters.snowAccumulationRate -
            (frozen ? Real{} : parameters.meltRate),
            Real{}, Real::fromInt(10));
        surface->ice = fxClamp(
            surface->ice + (frozen ? surface->wetness * parameters.freezingRate :
                            -parameters.thawingRate),
            Real{}, Real::fromInt(1));
    }
    });
}

// A single deterministic scheduler entry point, independently extendable by
// any data-only forcing provider. Each grid cell is written exactly once per pass.
template<class ForcingProvider, class SurfaceProvider>
inline void advanceWith(World& world, ForcingProvider&& getForcing,
                        SurfaceProvider&& getSurfaceParameters) {
    auto* state = world.resource<State>();
    if (!state) throw std::logic_error("PHYSIS not initialized");
    if (state->tick == std::numeric_limits<std::uint64_t>::max())
        throw std::overflow_error("PHYSIS tick overflow");
    const auto seed = state->settings.seed;
    const auto tick = state->tick;
    const auto baselineTemperature = state->settings.baseTemperature;
    const auto baselineHumidity = state->settings.baseHumidity;
    const auto& cells = state->cells;
    // Each cell reads only its own Atmosphere and read-only forcing data, so
    // lanes (PhysisParallel.h) give bit-identical results to serial order.
    if (cellPassIsParallel(cells.size())) world.prepareExistingWrite<Atmosphere>();
    const auto* mask = world.resourceConst<ActiveChunks>();   // PhysisStreaming.h
    const auto width = state->settings.width;
    forEachCellRange(cells.size(), [&](std::size_t begin, std::size_t end) {
    for (std::size_t index = begin; index < end; ++index) {
        if (!cellSimulated(mask, width, index)) continue;   // dormant chunk
        const Entity entity = cells[index];
        if (!world.alive(entity)) continue;
        const auto* coord = world.tryGetConst<Cell>(entity);
        if (!coord) continue;
        auto* atmosphere = world.tryGet<Atmosphere>(entity);
        if (!atmosphere) continue;
        const Forcing forcing = getForcing(*coord, tick);
        const auto key = mix64(cellKey(seed, coord->x, coord->z) ^
                               mix64(tick + 0x6a09e667f3bcc909ull));
        const auto a = std::int64_t(key & 1023ull) - 512;
        const auto b = std::int64_t((key >> 10) & 1023ull) - 512;
        const auto c = std::int64_t((key >> 20) & 1023ull) - 512;
        atmosphere->temperature = fxClamp(
            atmosphere->temperature + (baselineTemperature + forcing.temperatureOffset -
                 atmosphere->temperature) / 64 +
                fromQ16(a * 8), Real::fromInt(-80), Real::fromInt(80));
        atmosphere->humidity = fxClamp(
            atmosphere->humidity + (fxClamp(baselineHumidity + forcing.humidityOffset,
                 Real{}, Real::fromInt(1)) - atmosphere->humidity) / 32 +
                fromQ16(b * 4), Real{}, Real::fromInt(1));
        atmosphere->wind.x = fxClamp(
            atmosphere->wind.x + (forcing.wind.x - atmosphere->wind.x) / 32 +
                fromQ16(b * 32),
            Real::fromInt(-30), Real::fromInt(30));
        atmosphere->wind.y = fxClamp(
            atmosphere->wind.y + (forcing.wind.y - atmosphere->wind.y) / 32 +
                fromQ16(c * 32),
            Real::fromInt(-30), Real::fromInt(30));
        atmosphere->pressure = fxClamp(
            atmosphere->pressure + (Real::fromInt(1013) + forcing.pressureOffset -
                atmosphere->pressure) / 64,
            Real::fromInt(800), Real::fromInt(1200));
        const auto precipitation = fxClamp(
            (atmosphere->humidity - Real::fromRatio(3, 4)) * 4 + forcing.precipitationBoost,
            Real{}, Real::fromInt(1));
        atmosphere->rain = atmosphere->temperature > Real{} ? precipitation : Real{};
        atmosphere->snow = atmosphere->temperature <= Real{} ? precipitation : Real{};
    }
    });
    advanceSurface(world, getSurfaceParameters);
    ++state->tick;
}

// Source-compatible default surface materials.
template<class ForcingProvider>
inline void advanceWith(World& world, ForcingProvider&& getForcing) {
    advanceWith(world, getForcing, [](const Cell&) { return SurfaceParameters{}; });
}

// Simple seeded environment: no forcing source or game-specific behavior.
inline void advance(World& world) {
    advanceWith(world, [](const Cell&, std::uint64_t) { return Forcing{}; });
}

} // namespace aiverse::physis
