#include "engine/world/SpatialWorld.h"
#include <cstdlib>
#include <iostream>
#include <limits>

using namespace aiverse;
using namespace aiverse::world;
static void check(bool ok){if(!ok){std::cerr<<"SPATIUM collision parity failure\n";std::exit(1);}}
static Vec3 point(int x,int y,int z){return {Fixed::fromInt(x),Fixed::fromInt(y),Fixed::fromInt(z)};}
static Bounds box(int x,int y,int z,int extent){return {point(x,y,z),point(x+extent,y+extent,z+extent)};}
static std::vector<uint32_t> scan(const SpatialWorld& world,Bounds b){
    std::vector<uint32_t> out;
    for(const auto& [id,c]:world.colliders())if(overlaps(c.bounds,b))out.push_back(id);
    return out;
}
static Hit scanCast(const SpatialWorld& world,Vec3 p,Vec3 d,Vec3 half){
    Hit best;
    const auto end=p+d;
    const Bounds swept{{fxMin(p.x,end.x)-half.x,fxMin(p.y,end.y)-half.y,fxMin(p.z,end.z)-half.z},
                       {fxMax(p.x,end.x)+half.x,fxMax(p.y,end.y)+half.y,fxMax(p.z,end.z)+half.z}};
    for(uint32_t id:scan(world,swept)){
        const auto candidate=world.castCollider(id,p,d,half);
        if(candidate.hit&&(!best.hit||candidate.fraction<best.fraction))best=candidate;
    }
    return best;
}
static void sameHit(Hit a,Hit b){
    check(a.hit==b.hit&&a.id==b.id&&a.fraction==b.fraction&&a.normal==b.normal);
}
int main(){
    using namespace aiverse::lib::algorithms;
    // Both bucket accumulation policies share the same exact grid algorithm.
    using Plain=SpatialGrid3D<uint32_t>;
    using Ordered=OrderedSpatialGrid<3,uint32_t>;
    Plain plain(8);Ordered ordered(8);
    for(uint32_t i=1;i<=200;++i){
        const int64_t x=int64_t(i%37)-18;
        plain.upsert(i,{{x,-8,-8},{x+15,8,8}});
        ordered.upsert(i,{{x,-8,-8},{x+15,8,8}});
    }
    plain.upsert(999,{{-100000,-100000,-100000},{100000,100000,100000}});
    ordered.upsert(999,{{-100000,-100000,-100000},{100000,100000,100000}});
    for(uint32_t i=1;i<=50;++i)check(plain.erase(i)==ordered.erase(i));
    check(plain.updateExisting(51,{{-100,-100,-100},{100,100,100}}));
    check(ordered.updateExisting(51,{{-100,-100,-100},{100,100,100}}));
    for(int64_t x=-128;x<=128;++x){
        std::vector<uint32_t> a,b;
        plain.query({{x,-8,-8},{x+8,8,8}},a);
        ordered.query({{x,-8,-8},{x+8,8,8}},b);check(a==b);
    }
    check(ordered.cellOf({-9,-8,-1})==Ordered::Point({-2,-1,-1}));

    uint32_t seed=1234567;
    auto random=[&](){seed^=seed<<13u;seed^=seed>>17u;seed^=seed<<5u;return seed;};
    auto coord=[&](){return int(random()%161u)-80;};
    auto randomBox=[&](int extent){
        const int x=coord(),y=coord(),z=coord();
        return box(x,y,z,extent);
    };
    auto randomPoint=[&](){const int x=coord(),y=coord(),z=coord();return point(x,y,z);};
    size_t queries=0,casts=0,hits=0,misses=0,blockedCount=0;
    for(int cellSize:{1,7,32}){
        SpatialWorld world(cellSize);
        for(uint32_t i=1;i<=320;++i){
            const auto b=randomBox(int(random()%12u)+1);
            check(world.add({i,b}));
        }
        // Large colliders and large queries cross the 4096-cell cap.
        check(world.add({700,{point(-2000,-10,-2000),point(2000,-9,2000)}}));
        check(world.addTriangle(701,{point(-20,0,-20),point(20,0,-20),point(0,0,20)}));
        const auto generation=world.colliderGeneration(100);
        check(generation!=0&&world.add({100,box(-1,-1,-1,2)}));
        check(world.colliderGeneration(100)!=generation&&!world.removeIfGeneration(100,generation));
        for(uint32_t i=10;i<80;i+=2)world.remove(i);
        // Compare sorted IDs and exact narrow-phase output after every edit.
        for(int i=0;i<600;++i){
            if(i%11==0){
                const uint32_t id=1+random()%320u;
                check(world.add({id,randomBox(3)}));
            }
            if(i%13==0)world.remove(1+random()%320u);
            Bounds b=randomBox(i%17==0?1000:int(random()%32u));
            if(i%29==0)std::swap(b.min.x,b.max.x);
            check(world.query(b)==scan(world,b));++queries;
            const Vec3 p=randomPoint();
            const Vec3 d=randomPoint();
            const Vec3 half=i%2?Vec3{}:point(1,1,1);
            const auto actual=world.cast(p,d,half);
            sameHit(actual,scanCast(world,p,d,half));++casts;
            if(actual.hit)++hits;else ++misses;
            bool blocked=false;
            const auto center=(b.min+b.max)*Fixed::fromRatio(1,2);
            const auto extent=(b.max-b.min)*Fixed::fromRatio(1,2);
            for(auto id:scan(world,b)){
                if(id!=701||world.castCollider(id,center,{},extent).hit){blocked=true;break;}
            }
            check(world.blocked(b)==blocked);blockedCount+=blocked;
        }
        const Fixed low=Fixed::fromRaw(std::numeric_limits<int64_t>::min());
        const Fixed high=Fixed::fromRaw(std::numeric_limits<int64_t>::max());
        check(world.query({{low,low,low},{high,high,high}})==scan(world,{{low,low,low},{high,high,high}}));
        check(!world.add({999,{{low,0_fx,0_fx},{1_fx,1_fx,1_fx}}}));
        const auto before=world.mutationVersion();
        auto copy=world;
        check(copy.add({900,box(100,100,100,1)}));
        check(world.colliderGeneration(900)==0);
        check(world.publishCopyIfCurrent(std::move(copy),before));
        check(world.query(box(100,100,100,1))==scan(world,box(100,100,100,1)));
        auto stale=world;const auto staleVersion=world.mutationVersion();
        world.remove(900);
        check(!world.publishCopyIfCurrent(std::move(stale),staleVersion));
        check(world.colliderGeneration(900)==0);
        world.clear();check(world.query(box(-10,-10,-10,20)).empty());
        check(world.colliders().empty());
    }
    check(hits>0&&misses>0&&blockedCount>0&&blockedCount<queries);
    // Equal fractions are resolved by ascending collider ID, independent of
    // insertion order. Box and triangle narrow phase are unchanged.
    SpatialWorld tie(4);
    check(tie.add({9,box(0,0,0,2)}));check(tie.add({2,box(0,0,0,2)}));
    auto hit=tie.cast(point(-2,1,1),point(4,0,0));
    check(hit.hit&&hit.id==2&&hit.fraction==Fixed::fromRatio(1,2)&&hit.normal==point(-1,0,0));
    const auto swept=tie.cast(point(-2,1,1),point(4,0,0),point(1,1,1));
    check(swept.hit&&swept.id==2&&swept.fraction==Fixed::fromRatio(1,4));
    check(tie.removeIfGeneration(2,tie.colliderGeneration(2)));
    check(tie.cast(point(-2,1,1),point(4,0,0)).id==9);
    tie.clear();
    check(tie.addTriangle(4,{point(-4,0,-4),point(4,0,-4),point(0,0,4)}));
    hit=tie.cast(point(0,3,0),point(0,-6,0));
    check(hit.hit&&hit.id==4&&hit.fraction==Fixed::fromRatio(1,2));
    sameHit(hit,scanCast(tie,point(0,3,0),point(0,-6,0),{}));
    check(tie.add({4,box(20,20,20,2)}));
    check(!tie.cast(point(0,3,0),point(0,-6,0)).hit);
    check(tie.cell({Fixed::fromRaw(-1),-4_fx,-5_fx})==Cell({-1,-1,-2}));
    tie.clear();
    const auto eps=Fixed::fromRaw(1);
    check(tie.add({1,{point(-4,-1,-1),point(0,1,1)}}));
    check(tie.add({2,{point(0,-1,-1),point(4,1,1)}}));
    check(tie.query({{}, {}})==std::vector<uint32_t>({1,2}));
    check(tie.query({{-eps,0_fx,0_fx},{-eps,0_fx,0_fx}})==std::vector<uint32_t>{1});
    check(tie.query({{eps,0_fx,0_fx},{eps,0_fx,0_fx}})==std::vector<uint32_t>{2});
    const Fixed far=Fixed::fromInt(int64_t(1)<<35);
    const Bounds huge{{-far,0_fx,0_fx},{far,0_fx,0_fx}};
    check(tie.query(huge)==std::vector<uint32_t>({1,2}));
    std::cout<<"SPATIUM collision parity PASS queries="<<queries<<" casts="<<casts
             <<" hits="<<hits<<" misses="<<misses<<" blocked="<<blockedCount<<"\n";
}
