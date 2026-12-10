// SpatialWorld long-cast DDA candidates must give exactly the brute-force
// swept-box hit (boxes and large triangles, random long rays and extents).
#include "engine/world/SpatialWorld.h"
#include <cstdlib>
#include <iostream>
#include <chrono>
#include <random>

using namespace aiverse;
using namespace aiverse::world;
static void check(bool ok,const char* what){if(!ok){std::cerr<<"SPATIUM world cast failure: "<<what<<"\n";std::exit(1);}}
static Fixed fx(std::mt19937_64& rng,int range){return Fixed::fromRaw(int64_t(rng()%uint64_t(range)*Fixed::kOne/16)-int64_t(range)*Fixed::kOne/32);}
static Hit scanCast(const SpatialWorld& world,Vec3 p,Vec3 d,Vec3 half){
    Hit best;const auto end=p+d;
    const Bounds swept{{fxMin(p.x,end.x)-half.x,fxMin(p.y,end.y)-half.y,fxMin(p.z,end.z)-half.z},
                       {fxMax(p.x,end.x)+half.x,fxMax(p.y,end.y)+half.y,fxMax(p.z,end.z)+half.z}};
    for(const auto& [id,c]:world.colliders()){
        if(!overlaps(c.bounds,swept))continue;
        const auto candidate=world.castCollider(id,p,d,half);
        if(candidate.hit&&(!best.hit||candidate.fraction<best.fraction))best=candidate;
    }
    return best;
}
int main(){
    std::mt19937_64 rng(42);
    for(auto [cellSize,boxes,queries]:{std::array<int,3>{4,1500,1000},std::array<int,3>{32,1500,1000},std::array<int,3>{8,80000,300}}){
        SpatialWorld world(cellSize);
        uint32_t id=1;
        for(int i=0;i<boxes;++i){
            Vec3 c{fx(rng,8000*16),fx(rng,400*16),fx(rng,8000*16)};
            const Vec3 e{Fixed::fromInt(1+int(rng()%6)),Fixed::fromInt(1+int(rng()%6)),Fixed::fromInt(1+int(rng()%6))};
            check(world.add({id++,{c-e,c+e}}),"add box");
        }
        for(int i=0;i<300;++i){
            Vec3 a{fx(rng,8000*16),fx(rng,400*16),fx(rng,8000*16)};
            const Vec3 b=a+Vec3{Fixed::fromInt(int(rng()%4000)-2000),Fixed::fromInt(int(rng()%40)-20),Fixed::fromInt(int(rng()%40)-20)};
            const Vec3 c=a+Vec3{Fixed::fromInt(int(rng()%40)-20),Fixed::fromInt(int(rng()%40)-20),Fixed::fromInt(int(rng()%4000)-2000)};
            if(SpatialWorld::validTriangle({a,b,c}))world.addTriangle(id++,{a,b,c});
        }
        int hits=0;double fast=0,slow=0;
        for(int q=0;q<queries;++q){
            const Vec3 p{fx(rng,8000*16),fx(rng,400*16),fx(rng,8000*16)};
            Vec3 d{fx(rng,8000*16),fx(rng,100*16),fx(rng,8000*16)};
            if(q%5==0)d.y={};
            const Vec3 half=q%3?Vec3{Fixed::fromRaw(int64_t(rng()%(4*Fixed::kOne))),Fixed::fromRaw(int64_t(rng()%(4*Fixed::kOne))),Fixed::fromRaw(int64_t(rng()%(4*Fixed::kOne)))}:Vec3{};
            const auto t0=std::chrono::steady_clock::now();
            const auto got=world.cast(p,d,half);
            const auto t1=std::chrono::steady_clock::now();
            const auto want=scanCast(world,p,d,half);
            const auto t2=std::chrono::steady_clock::now();
            fast+=std::chrono::duration<double,std::milli>(t1-t0).count();
            slow+=std::chrono::duration<double,std::milli>(t2-t1).count();
            check(got.hit==want.hit&&got.id==want.id&&got.fraction==want.fraction&&got.normal==want.normal,"long cast parity");
            hits+=got.hit;
        }
        check(hits>10,"parity exercised real hits");
        std::cout<<"cell "<<cellSize<<" colliders "<<world.colliders().size()<<": hits "<<hits<<", cast "<<fast<<" ms, swept-box scan "<<slow<<" ms (diagnostic)\n";
    }
    std::cout<<"SPATIUM world cast OK\n";
}
