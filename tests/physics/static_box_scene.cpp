#include "engine/physics/StaticBoxScene.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace aiverse::physics;
void check(bool value,const char* why) { if (!value) throw std::runtime_error(why); }
int main() {
    Scene scene({.maxBodies=32});
    const std::vector<StaticBoxInput> slab={
        {{-1.5,-.25,0},{.5,.25,2}},{{1.5,-.25,0},{.5,.25,2}},
        {{0,-.25,-1.5},{1,.25,.5}},{{0,-.25,1.5},{1,.25,.5}}};
    std::vector<BodyHandle> old;
    {
        StaticBoxSceneBatch batch{StaticBoxSceneBackend{scene}};
        check(batch.attach({},slab,42),"register slab");
        check(scene.bodyCount()==4,"body count");
        old=batch.handles();
        for (auto h:old) check(scene.valid(h)&&scene.motion(h)==Motion::Static&&scene.userData(h)==42,"owner and static body");
        check(scene.raycast({-1.5f,2,0},{0,-4,0}).body!=kNoBody,"solid ray");
        check(scene.raycast({0,2,0},{0,-4,0}).body==kNoBody,"open hole ray");
        BodyDesc d; d.shape=ShapeKind::Sphere; d.radius=.2f;
        d.position={-1.5f,2,0}; auto solid=scene.create(d);
        d.position={0,2,0}; auto hole=scene.create(d);
        d.position={-1,2,-1.5f}; auto seam=scene.create(d);
        check(solid&&hole&&seam,"dynamic spheres");
        bool contacted=false;
        for (int i=0;i<120;++i) {
            scene.step();
            for (const auto& event:scene.contactBegins())
                if ((event.a==seam&&std::find(old.begin(),old.end(),event.b)!=old.end()) ||
                    (event.b==seam&&std::find(old.begin(),old.end(),event.a)!=old.end())) contacted=true;
        }
        check(std::abs(scene.position(solid).y-.2f)<.1f,"supported on slab");
        check(scene.position(hole).y<-1,"falls through hole");
        check(contacted&&std::abs(scene.position(seam).y-.2f)<.1f,"contact at shared seam");
        scene.destroy(solid); scene.destroy(hole); scene.destroy(seam);
    }
    check(scene.bodyCount()==0,"scope removes all static bodies");
    for (auto h:old) check(!scene.valid(h),"old handles invalid");
    check(scene.raycast({-1.5f,2,0},{0,-4,0}).body==kNoBody,"removed slab no longer queried");
    Scene small({.maxBodies=3}); StaticBoxSceneBatch refused{StaticBoxSceneBackend{small}};
    check(!refused.attach({},slab,42)&&small.bodyCount()==0,"capacity preflight");
    std::cout << "PASS native static box scene lifetime, contacts and open hole\n";
}
