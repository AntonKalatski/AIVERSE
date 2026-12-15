#include "engine/mechanics/world/SpatialWorld.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace aiverse;
using namespace aiverse::world;
void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
Bounds at(int x,int y=0){return {{Real::fromInt(x),Real::fromInt(y),0_fx},{Real::fromInt(x+1),Real::fromInt(y+1),1_fx}};}
bool has(const SpatialWorld& w,uint32_t id,Bounds b){auto v=w.query(b);return std::find(v.begin(),v.end(),id)!=v.end();}
int main(){
    SpatialWorld w(2);
    for(uint32_t i=1;i<=10000;++i)check(w.add({i,at(int(i)*3,20)}),"unrelated");
    auto gen=w.colliderGeneration(10000);
    check(w.applyBoxBatch({{10001,0,at(0)},{10002,0,at(4)}}),"attach batch");
    auto g=w.colliderGeneration(10001),g2=w.colliderGeneration(10002),v=w.mutationVersion();
    check(!w.applyBoxBatch({{10001,g,at(8)},{10002,g2+1,at(12)}})&&w.mutationVersion()==v&&has(w,10001,at(0)),"stale all-or-nothing");
    check(!w.applyBoxBatch({{10001,g,at(8)},{10001,g,at(12)}})&&w.mutationVersion()==v,"duplicate");
    check(!w.applyBoxBatch({{10001,g,at(8)},{10002,g2,Bounds{}}})&&w.mutationVersion()==v,"invalid bounds");
    check(w.applyBoxBatch({{10001,g,at(8)},{10002,g2,at(8)}}),"shared cell move");
    check(!has(w,10001,at(0))&&has(w,10001,at(8))&&has(w,10002,at(8))&&w.colliderGeneration(10000)==gen,"query and unrelated");
    g=w.colliderGeneration(10001);g2=w.colliderGeneration(10002);
    Bounds large{{-1000_fx,-1000_fx,-1000_fx},{1000_fx,1000_fx,1000_fx}};
    check(w.applyBoxBatch({{10001,g,large},{10002,g2,at(-8)}}),"oversized transition");
    check(has(w,10001,at(999))&&has(w,10002,at(-8)),"oversized query");
    check(w.applyBoxBatch({{10001,w.colliderGeneration(10001),at(0)}})&&!has(w,10001,at(999)),"oversized removal");
    check(w.addTriangle(10003,{{0_fx,0_fx,0_fx},{1_fx,0_fx,0_fx},{0_fx,0_fx,1_fx}}),"triangle");
    v=w.mutationVersion();check(!w.applyBoxBatch({{10003,w.colliderGeneration(10003),at(2)}})&&w.mutationVersion()==v,"triangle preserved");
    check(w.applyBoxBatch({})&&w.mutationVersion()==v,"empty no-op");
    std::cout<<"PASS sparse box batch, 10000 unrelated colliders, rejection and index queries\n";
}
