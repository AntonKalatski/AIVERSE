// Presentation-only interval index; no simulation/ECS or renderer dependency.
// Adapter over the SPATIUM keyed interval index (engine/spatial/KeyedIntervalIndex.h).
#pragma once
#include "engine/spatial/KeyedIntervalIndex.h"
#include <cstddef>
#include <cstdint>

namespace aiverse::world {
struct NereidRippleIndexEntry {
    uint64_t body=0;
    double minX=0,maxX=0,minZ=0,maxZ=0;
    size_t index=0;
    double prefixMaxX=0;
};
struct NereidRippleBodyKey {
    uint64_t operator()(const NereidRippleIndexEntry& e)const noexcept{return e.body;}
};
// False from query() means the caller must use the original exhaustive path.
// Inclusive AABBs are only a broad phase; exact annulus filtering follows.
using NereidRippleIndex=spatial::KeyedIntervalIndex<NereidRippleIndexEntry,NereidRippleBodyKey>;
}
