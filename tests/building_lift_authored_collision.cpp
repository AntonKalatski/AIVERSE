#include "engine/buildings/BuildingLiftAuthoredCollision.h"
#include <iostream>
#include <stdexcept>
using namespace aiverse;
using namespace aiverse::building;
using namespace aiverse::lib::systems;
void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
int main(int argc,char** argv){
    check(argc==2,"collision fixture path");
    const auto doc=Json::parseFile(argv[1]);
    auto layout=BuildingLiftAuthoredLayout::read(doc["motion"],17);
    check(bool(layout),"actual authored layout");
    BuildingLiftController lift;check(layout->initialize(lift),"existing controller");
    BuildingLiftAuthoredCollision::Ids ids;
    uint32_t next=100;
    for(const auto& row:doc["boxes"].items()){
        auto& v=ids[row["id"].str()];
        for(size_t i=0;i<row["boundsMm"].size();++i)v.push_back(next++);
    }
    world::SpatialWorld spatial;
    unsigned invalidations=0;
    auto dirty=[&](const world::Bounds&){++invalidations;};
    const auto external=world::Bounds{{10_fx,10_fx,10_fx},{11_fx,11_fx,11_fx}};
    check(spatial.add({1,external}),"external collider");
    const auto externalGen=spatial.colliderGeneration(1);
    BuildingLiftAuthoredCollision owner;
    check(owner.attach(spatial,doc,17,lift,ids,dirty),"attach real authored resources");
    const auto leaf=ids.at("c-opening-left").front(),floor=ids.at("c-floor").front(),other=ids.at("opening-1-left").front();
    auto initial=spatial.colliders().at(leaf).bounds;
    auto initialFloor=spatial.colliders().at(floor).bounds;
    auto otherGen=spatial.colliderGeneration(other);
    check(lift.call(1),"call");lift.advance(200);
    check(owner.synchronize(lift,dirty),"partial closing");
    check(spatial.colliders().at(leaf).bounds.min.x>initial.min.x&&spatial.colliderGeneration(other)==otherGen,"only active door moves");
    auto noChange=spatial.mutationVersion();check(owner.synchronize(lift,dirty)&&spatial.mutationVersion()==noChange,"unchanged publication");
    lift.advance(450);lift.advance(100);
    check(owner.synchronize(lift,dirty),"travel");
    check(spatial.colliders().at(floor).bounds.min.y-initialFloor.min.y==Fixed::fromRatio(140,1000),"platform displacement");
    lift.takePlatformMotion();
    for(int i=0;i<100&&!lift.readyAt(1);++i){lift.advance(100);lift.takePlatformMotion();check(owner.synchronize(lift,dirty),"travel/arrival publish");}
    check(lift.readyAt(1)&&spatial.colliders().at(floor).bounds.min.y-initialFloor.min.y==3_fx,"arrived");
    check(spatial.colliderGeneration(other)!=otherGen&&owner.published()->revision==lift.snapshot().revision,"destination opens");
    // Reused collider ID must fail closed and remain owned by the other system.
    spatial.remove(leaf);check(spatial.add({leaf,external}),"foreign reuse");
    const auto foreign=spatial.colliderGeneration(leaf),before=spatial.mutationVersion();
    check(!owner.synchronize(lift,dirty)&&owner.faulted()&&!owner.published()&&spatial.mutationVersion()==before,"ownership fault no partial mutation");
    check(!owner.detach(dirty)&&spatial.colliderGeneration(leaf)==foreign&&spatial.colliderGeneration(1)==externalGen&&spatial.colliders().size()==2,"generation-safe teardown");
    check(invalidations>0,"navigation dirty notification");
    std::cout<<"PASS authored lift collision publication, motion and generation-safe teardown\n";
}
