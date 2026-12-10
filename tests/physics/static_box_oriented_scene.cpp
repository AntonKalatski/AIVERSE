#include "engine/physics/StaticBoxEcs.h"
#include "engine/physics/StaticBoxScene.h"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace aiverse::physics;
void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
int main(){
    aiverse::World world;
    Scene scene({.maxBodies=32});
    const double c=std::sqrt(.5);
    const std::vector<StaticBoxInput> boxes={{{0,1,0},{2,.1,.25},{{{c,c,0},{-c,c,0},{0,0,1}}}}};
    auto e=world.create();
    world.add<StaticBoxAssetRef>(e,StaticBoxAssetRef{7,1,{}});
    StaticBoxEcsBindings bindings{world,StaticBoxSceneBackend{scene}};
    auto token=[](aiverse::Entity){return 42u;};
    auto resolve=[&](const StaticBoxAssetRef& a)->const std::vector<StaticBoxInput>*{return a.assetId==7&&a.revision==1?&boxes:nullptr;};
    auto r=bindings.sync(token,resolve);
    check(r.attached==1&&!r.failed&&scene.bodyCount()==1,"oriented ECS registration");
    const auto hit=scene.raycast({0,4,0},{0,-5,0});
    check(hit.body&&bindings.owner(hit.body)==e&&scene.userData(hit.body)==42,"oriented ray owner");
    check(std::abs(hit.point.y-(1+.1/c))<.03,"ray intersects inclined upper face");
    check(hit.normal.y>.65f&&hit.normal.y<.77f&&hit.normal.x<-.65f,"inclined face normal");
    check(!scene.raycast({1.2f,.0f,2},{0,0,-4}).body,"no AABB false solid");
    BodyDesc d;d.shape=ShapeKind::Sphere;d.radius=.15f;d.position={0,3,0};
    const auto sphere=scene.create(d);check(sphere!=kNoBody,"dynamic contact probe");
    bool contact=false;
    for(int i=0;i<100;++i){
        scene.step();
        for(const auto& x:scene.contactBegins())
            if((x.a==sphere&&x.b==hit.body)||(x.b==sphere&&x.a==hit.body))contact=true;
    }
    check(contact,"native contact against inclined box");
    scene.destroy(sphere);
    world.destroyLater(e);world.flush();r=bindings.sync(token,resolve);
    check(r.removed==1&&scene.bodyCount()==0&&!scene.valid(hit.body),"ECS detach");
    std::cout<<"PASS native oriented static box ray, contact and ECS lifetime\n";
}
