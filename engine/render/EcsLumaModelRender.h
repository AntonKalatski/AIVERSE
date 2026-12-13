// Universal ECS presentation integration. The same hierarchy-derived
// ModelDraw is registered and captured; no ECS state or asset is duplicated.
#pragma once
#include "engine/render/EcsStaticModelRender.h"
#include "engine/render/LumaModelDrawCasterSource.h"
#include "engine/render/LumaMixedSceneOwners.h"

namespace aiverse::render {
struct EcsLumaModelDrawResult {
    size_t submitted=0;
    bool casterComplete=false;
};
// Call after SceneHierarchy update, before checked terrain publication.
// Explicitly retained rigid assets only. Caller still certifies other
// caster owners and the coordinate origin used by every presentation path.
// False casterComplete does not cancel the submitted ECS draws.
template<class AssetResolver,class StableKey>
EcsLumaModelDrawResult drawEcsStaticModelsWithLumaCasters(const aiverse::World& world,
        Renderer3D& renderer,AssetResolver&& resolve,StableKey&& stableKey,
        std::vector<GeometryClipmapLumaSceneCaster>& casters,size_t limit,
        aiverse::Vec3 renderOrigin={}) {
    EcsLumaModelDrawResult result;
    result.casterComplete=captureLumaRigidModelDraws(renderer,[&]{
        result.submitted=drawEcsStaticModels(world,renderer,
            std::forward<AssetResolver>(resolve),std::forward<StableKey>(stableKey),renderOrigin);
    },casters,limit);
    return result;
}
// Build a named owner for the mixed scene transaction. Borrow the existing
// resolver/key callbacks and committed World; the supplied proof certifies
// the same ECS presentation epoch. The transaction origin is in whole
// metres (derived from the bounded integral WorldScene cell size).
template<class AssetResolver,class StableKey>
LumaMixedSceneOwner makeEcsStaticModelLumaOwner(const void* identity,
        const aiverse::World& world,AssetResolver& resolve,StableKey& stableKey,
        std::function<bool()> current){
    LumaMixedSceneOwner owner;
    owner.identity=identity;
    owner.current=std::move(current);
    owner.submit=[&world,&resolve,&stableKey](Renderer3D& renderer,
            GeometryClipmapRenderOriginCm origin){
        const aiverse::Vec3 rebase{Real::fromInt(origin.x/100),
            Real::fromInt(origin.y/100),Real::fromInt(origin.z/100)};
        drawEcsStaticModels(world,renderer,resolve,stableKey,rebase);
    };
    return owner;
}
} // namespace aiverse::render
