#pragma once
#include "engine/core/ECS.h"
#include "engine/physics/StaticBoxBindings.h"
#include <utility>

namespace aiverse::physics {
// Opt-in host adapter: reads a single existing ECS World. The host schedules
// sync after flush and before physics queries/step. No automatic tick owner.
// World, backend and Scene must outlive this adapter. Before clearing, copying
// over or restoring World, call beforeWorldReset() at the same owner barrier.
template<class Backend>
class StaticBoxEcsBindings {
public:
    StaticBoxEcsBindings(const aiverse::World& world,Backend backend):world_(world),bindings_(backend) {}

    // resolveToken(Entity) supplies the host's nonzero, unique physics owner
    // token. resolveAsset(StaticBoxAssetRef) supplies reviewed immutable boxes.
    template<class ResolveToken,class ResolveAsset>
    StaticBoxSyncResult sync(ResolveToken&& resolveToken,ResolveAsset&& resolveAsset) {
        std::vector<StaticBoxDesired> desired;
        world_.eachExistingConst<StaticBoxAssetRef>([&](aiverse::Entity e,const StaticBoxAssetRef& a){
            if(world_.alive(e))desired.push_back({e.packed(),a,resolveToken(e)});
        });
        return bindings_.sync(std::move(desired),std::forward<ResolveAsset>(resolveAsset));
    }
    void beforeWorldReset() {bindings_.clear();}
    std::size_t size() const {return bindings_.size();}
    // A dead generation or changed component is never returned, even before
    // the next barrier. Physical bodies still require scheduled sync to detach.
    aiverse::Entity owner(std::uint32_t handle) const {
        const auto d=bindings_.owner(handle);
        if(!d)return aiverse::kNullEntity;
        const auto e=aiverse::Entity::fromPacked(d->entityKey);
        const auto* a=world_.tryGetConst<StaticBoxAssetRef>(e);
        return a&&*a==d->asset?e:aiverse::kNullEntity;
    }
private:
    const aiverse::World& world_;
    StaticBoxBindings<Backend> bindings_;
};
} // namespace aiverse::physics
