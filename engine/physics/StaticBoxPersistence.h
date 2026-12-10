#pragma once
#include "engine/physics/StaticBoxReference.h"
#include "engine/sim/PersistentEcs.h"

namespace aiverse::physics {
inline constexpr char kStaticBoxAssetSchema[]="aiverse.physics.static-box-asset-ref";
inline void io(aiverse::Archive& archive,StaticBoxAssetRef& ref) {
    transferStaticBoxRef(archive,ref);
}
inline void registerStaticBoxAssetRefs(aiverse::PersistentEcsRegistry& registry,aiverse::World& world) {
    registry.registerComponent<StaticBoxAssetRef>(world,kStaticBoxAssetSchema,1);
}
} // namespace aiverse::physics
