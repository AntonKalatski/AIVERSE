// Static, fixed-point map queries shared by movement and prediction. This
// immutable ECS snapshot contains authored contacts only, never actor state.
#pragma once
#include "engine/core/ECS.h"
#include "engine/data/Json.h"
#include "LocomotionModes.h"
#include "engine/mechanics/world/SpatialWorld.h"
#include <memory>
#include <set>

namespace aiverse::world {
class LocomotionMap {
    World water_;
    std::set<uint32_t> ledges_;
public:
    static std::shared_ptr<const LocomotionMap> read(const Json& map, const SpatialWorld& collision);

    void sample(lib::mechanics::LocomotionEnvironment& env, const SpatialWorld& collision,
                const lib::mechanics::LocomotionModeConfig& config, Vec3 feet, Real radius) const;
};
} // namespace aiverse::world
