// SPATIUM exact integer metric and incremental grid update regressions.
#include "engine/spatial/Spatial.h"
#include "engine/spatial/GpuQueryTypes.h"
#include "engine/spatial/GpuMortonBvhTypes.h"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <random>

using namespace aiverse::lib::algorithms;
namespace sp=aiverse::spatial;

static void check(bool ok,const char* what){
    if(!ok){std::cerr<<"SPATIUM exact metric failure: "<<what<<"\n";std::exit(1);}
}

static_assert(sp::kMaxGpuQueryEntries+1<=65535u*64u,
              "1-D query dispatches must fit the portable 65535-group limit");
static_assert(sp::exactMul64(~0ull,~0ull)==sp::ExactU128{~0ull-1,1});

#if defined(__SIZEOF_INT128__)
__extension__ typedef unsigned __int128 U128Ref;
#endif

static void multiply(){
#if defined(__SIZEOF_INT128__)
    std::mt19937_64 rng(7);
    for(int i=0;i<100000;++i){
        const uint64_t a=rng()>>(rng()%64),b=rng()>>(rng()%64);
        const U128Ref r=U128Ref(a)*b;
        const auto e=sp::exactMul64(a,b);
        check(e.high==uint64_t(r>>64)&&e.low==uint64_t(r),"mul64");
    }
#endif
    sp::ExactSquaredDistance d;
    for(int i=0;i<4;++i)d.addSquare(~0ull);
    // 4*(2^64-1)^2 = 2^130 - 2^67 + 4
    check(d.carry==3&&d.high==~0ull-7&&d.low==4,"192-bit accumulation");
}

// Exact boundary that a 53-bit (MSVC / Apple arm64 long double) metric
// misclassifies: d^2 = r^2 + 1 is outside the radius.
static void radiusBoundary(){
    SpatialGrid<2> grid(1<<20);
    const int64_t r=(int64_t(1)<<30)+1;
    grid.upsertPoint(7,{r,1});
    grid.upsertPoint(8,{r,0});
    std::vector<uint64_t> out;
    grid.radius({0,0},r,out);
    check(out==std::vector<uint64_t>{8},"radius r^2+1 boundary");
    constexpr auto lo=std::numeric_limits<int64_t>::min(),hi=std::numeric_limits<int64_t>::max();
    SpatialGrid<3> wide(1);
    wide.upsertPoint(1,{hi,hi,hi});
    wide.upsertPoint(2,{hi,hi,hi-1});
    wide.radius({lo,lo,lo},hi,out);
    check(out.empty(),"full-range radius rejects");
    std::vector<uint64_t> nearest;
    wide.nearest({lo,lo,lo},2,nearest);
    check(nearest==std::vector<uint64_t>{2,1},"full-range nearest order");
}

static void nearestRanking(){
#if defined(__SIZEOF_INT128__)
    std::mt19937_64 rng(11);
    SpatialHash3D<uint32_t> grid(1<<16);
    std::vector<std::pair<U128Ref,uint32_t>> reference;
    const std::array<int64_t,3> p{int64_t(rng()>>2),-int64_t(rng()>>2),int64_t(rng()>>3)};
    std::vector<SpatialHash3D<uint32_t>::Bounds> boxes;
    for(uint32_t id=0;id<2000;++id){
        SpatialHash3D<uint32_t>::Bounds b;
        for(size_t a=0;a<3;++a){
            // Clustered just around 2^40 offsets so doubles would collide.
            b.min[a]=p[a]+((id%2)?1:-1)*((int64_t(1)<<40)+int64_t(rng()%64));
            b.max[a]=b.min[a]+int64_t(rng()%4);
        }
        grid.upsert(id,b);boxes.push_back(b);
        U128Ref d=0;
        for(size_t a=0;a<3;++a){
            const int64_t delta=p[a]<b.min[a]?b.min[a]-p[a]:p[a]>b.max[a]?p[a]-b.max[a]:0;
            d+=U128Ref(delta)*U128Ref(delta);
        }
        reference.emplace_back(d,id);
    }
    std::sort(reference.begin(),reference.end());
    std::vector<uint32_t> out;
    grid.nearest(p,64,out);
    for(size_t i=0;i<64;++i)check(out[i]==reference[i].second,"nearest exact order");
#endif
}

static void segmentOrder(){
    SpatialGrid<2> grid(4);
    grid.upsert(3,{{3,-1},{3,1}});
    grid.upsert(1,{{1,-1},{1,1}});
    grid.upsert(2,{{1,-1},{1,1}});   // same entry parameter -> ID order
    grid.upsert(9,{{2,5},{2,6}});    // off the segment
    std::vector<uint64_t> out;
    grid.segment({0,0},{4,0},out);
    check((out==std::vector<uint64_t>{1,2,3}),"segment entry order");
    grid.segment({4,0},{0,0},out);
    check((out==std::vector<uint64_t>{3,1,2}),"reverse segment entry order");
    // Entry parameters differ by 1e-18: a 53-bit metric rounds both to the
    // same value and would fall back to ID order {0,1}.
    constexpr int64_t big=1000000000000000000;
    SpatialGrid<1> line(int64_t(1)<<40);
    line.upsert(0,{{333333333333333334},{333333333333333334}});
    line.upsert(1,{{333333333333333333},{333333333333333333}});
    line.segment({0},{big},out);
    check((out==std::vector<uint64_t>{1,0}),"segment exact rational order");
    constexpr auto lo=std::numeric_limits<int64_t>::min(),hi=std::numeric_limits<int64_t>::max();
    SpatialGrid<2> extreme(1);
    extreme.upsert(5,{{0,0},{0,0}});
    extreme.upsert(4,{{hi,hi},{hi,hi}});
    extreme.segment({lo,lo},{hi,hi},out);
    check((out==std::vector<uint64_t>{5,4}),"full-range segment");
}

template<class Grid> static void incrementalUpdate(){
    using Bounds=typename Grid::Bounds;
    std::mt19937_64 rng(3);
    Grid grid(16);
    std::vector<Bounds> live(300);
    auto random=[&](int64_t extent){
        Bounds b;
        for(size_t a=0;a<3;++a){b.min[a]=int64_t(rng()%2048)-1024;b.max[a]=b.min[a]+int64_t(rng()%extent);}
        return b;
    };
    for(uint32_t id=0;id<live.size();++id){live[id]=random(40);grid.upsert(id,live[id]);}
    for(int step=0;step<4000;++step){
        const uint32_t id=uint32_t(rng()%live.size());
        Bounds b=live[id];
        switch(rng()%4){
        case 0: for(size_t a=0;a<3;++a){b.min[a]+=1;b.max[a]+=1;} break;    // mostly same cells
        case 1: b=random(40); break;                                     // other cells
        case 2: b=random(4096); break;                                   // oversized fallback
        default: break;                                                  // identical
        }
        if(step%2)grid.upsert(id,b);else grid.updateExisting(id,b);
        live[id]=b;
        if(step%50)continue;
        const Bounds q=random(300);
        std::vector<uint32_t> got,expected;
        grid.query(q,got);
        for(uint32_t i=0;i<live.size();++i){
            bool hit=true;
            for(size_t a=0;a<3;++a)if(live[i].max[a]<q.min[a]||q.max[a]<live[i].min[a])hit=false;
            if(hit)expected.push_back(i);
        }
        check(got==expected,"incremental update query parity");
    }
    for(uint32_t id=0;id<live.size();++id)check(grid.erase(id),"erase after update");
    std::vector<uint32_t> out;
    constexpr int64_t reach=int64_t(1)<<20;
    grid.query({{-reach,-reach,-reach},{reach,reach,reach}},out);
    check(out.empty()&&grid.size()==0,"no stale memberships");
}

int main(){
    multiply();
    radiusBoundary();
    nearestRanking();
    segmentOrder();
    incrementalUpdate<SpatialGrid3D<uint32_t>>();
    incrementalUpdate<SpatialHash3D<uint32_t>>();
    incrementalUpdate<OrderedSpatialGrid<3,uint32_t>>();
    std::cout<<"SPATIUM exact metric OK\n";
}
