#include "engine/physics/StaticBoxEcs.h"
#include "engine/physics/StaticBoxScene.h"
#include <iostream>
#include <stdexcept>

using namespace aiverse::physics;
void check(bool value,const char* why) {if(!value)throw std::runtime_error(why);}
int main() {
    aiverse::World world;
    Scene scene({.maxBodies=32});
    const std::vector<StaticBoxInput> boxes={{{.5,.5,0},{.5,.5,.5}},{{1.5,.5,0},{.5,.5,.5}}};
    auto resolve=[&](const StaticBoxAssetRef& ref)->const std::vector<StaticBoxInput>* {
        return ref.assetId==7&&ref.revision==1?&boxes:nullptr;
    };
    auto token=[](aiverse::Entity e)->std::uint32_t {return e.index+1;}; // fixture only, not a persistent entity ID
    auto a=world.create();
    world.add<StaticBoxAssetRef>(a,StaticBoxAssetRef{7,1,{}});
    const aiverse::World saved=world;
    BodyHandle old=0;
    {
        StaticBoxEcsBindings bindings{world,StaticBoxSceneBackend{scene}};
        auto r=bindings.sync(token,resolve);
        check(r.attached==1&&r.failed==0&&scene.bodyCount()==2,"initial bind");
        old=scene.raycast({.5f,3,0},{0,-4,0}).body;
        check(old&&bindings.owner(old)==a&&scene.userData(old)==token(a),"ray and owner");
        world.destroyLater(a);world.flush();
        check(!bindings.owner(old).valid(),"dead ECS generation unresolved before sync");
        const auto b=world.create();
        check(a.index==b.index&&a.gen!=b.gen,"generation reuse");
        world.add<StaticBoxAssetRef>(b,StaticBoxAssetRef{7,1,{10,0,0}});
        r=bindings.sync(token,resolve);
        check(r.removed==1&&r.attached==1&&!scene.valid(old)&&scene.bodyCount()==2,"replace old body generation");
        const auto h=scene.raycast({10.5f,3,0},{0,-4,0}).body;
        check(h&&bindings.owner(h)==b,"new position and owner");
        world.remove<StaticBoxAssetRef>(b);
        r=bindings.sync(token,resolve);
        check(r.removed==1&&scene.bodyCount()==0,"component removal");
        bindings.beforeWorldReset();
        world=saved;
        r=bindings.sync(token,resolve);
        check(r.attached==1&&scene.bodyCount()==2,"restore from immutable source reference");
        bindings.beforeWorldReset();world.clear();
        check(scene.bodyCount()==0&&bindings.size()==0,"explicit unload before world reset");
        auto c=world.create();
        world.add<StaticBoxAssetRef>(c,StaticBoxAssetRef{7,1,{}});
        r=bindings.sync(token,resolve);
        check(r.attached==1&&scene.bodyCount()==2,"fresh world binding");
    }
    check(scene.bodyCount()==0,"scope teardown");
    std::cout<<"PASS native ECS static box registration and lifecycle\n";
}
