// SPATIUM SAH BVH + adaptive rebuild, loose octree, Verlet neighbour lists
// and deterministic parallel batches: parity against brute force.
#include "engine/spatial/AdaptiveSpatial.h"
#include "engine/spatial/NeighborList.h"
#include "engine/spatial/ParallelQueryBatch.h"
#include "engine/spatial/SpatialTree.h"
#include <limits>
#include <cstdlib>
#include <iostream>
#include <random>
#include <thread>

using namespace aiverse::lib::algorithms;
namespace sp=aiverse::spatial;
static void check(bool ok,const char* what){if(!ok){std::cerr<<"SPATIUM trees/lists failure: "<<what<<"\n";std::exit(1);}}
using Box=SpatialGrid<3,uint32_t>::Bounds;
using Row=BvhEntry<3,uint32_t>;
static bool overlap(const Box& a,const Box& b){for(size_t i=0;i<3;++i)if(a.max[i]<b.min[i]||b.max[i]<a.min[i])return false;return true;}
static Box around(std::array<int64_t,3> c,int64_t e){Box b;for(size_t i=0;i<3;++i){b.min[i]=c[i]-e;b.max[i]=c[i]+e;}return b;}
static std::vector<uint32_t> brute(const std::vector<Row>& rows,const Box& q){
    std::vector<uint32_t> out;for(const auto& r:rows)if(overlap(r.bounds,q))out.push_back(r.id);
    std::sort(out.begin(),out.end());return out;
}

static std::vector<Row> clustered(std::mt19937_64& rng,size_t n){
    std::vector<Row> rows;
    for(uint32_t i=0;i<n;++i){
        const int64_t cluster=int64_t(i%7)*100000;
        std::array<int64_t,3> c{cluster+int64_t(rng()%2000),int64_t(rng()%2000)+(i%3)*50000,int64_t(rng()%2000)};
        rows.push_back({i,around(c,int64_t(1+rng()%(i%40==0?3000:20)))});
    }
    return rows;
}

template<size_t W> static void sah(){
    std::mt19937_64 rng(3+W);
    auto rows=clustered(rng,4000);
    Bvh<3,uint32_t,W> median,sah;
    median.build(rows,4,BvhBuildPolicy::Median);
    sah.build(rows,4,BvhBuildPolicy::Sah);
    check(sah.cost()<median.cost(),"SAH tree cheaper than median on clustered data");
    std::vector<uint32_t> a,b;
    for(int q=0;q<500;++q){
        const auto& r=rows[rng()%rows.size()];
        const Box box=around({r.bounds.min[0],r.bounds.min[1],r.bounds.min[2]},int64_t(rng()%5000));
        sah.query(box,a);median.query(box,b);
        check(a==b&&a==brute(rows,box),"SAH query parity");
        std::array<int64_t,3> p{int64_t(rng()%700000),int64_t(rng()%120000),int64_t(rng()%3000)};
        sah.nearest(p,8,a);median.nearest(p,8,b);
        check(a==b,"SAH nearest parity");
    }
    std::vector<std::pair<uint32_t,uint32_t>> pa,pb;
    sah.selfPairs(pa);median.selfPairs(pb);
    check(pa==pb,"SAH self pairs parity");
    // Same input, same tree: deterministic build.
    Bvh<3,uint32_t,W> again;again.build(rows,4,BvhBuildPolicy::Sah);
    check(again.cost()==sah.cost()&&again.nodeCount()==sah.nodeCount(),"SAH deterministic");
}

static void adaptiveRebuild(){
    std::mt19937_64 rng(9);
    auto rows=clustered(rng,3000);
    AdaptiveSpatial3D<uint32_t> index;
    AdaptiveSpatial3D<uint32_t>::Config config;
    config.backend=AdaptiveSpatial3D<uint32_t>::Backend::Bvh4;
    config.bvhPolicy=BvhBuildPolicy::Sah;config.rebuildPercent=150;
    index.build(rows,config);
    bool rebuilt=false;
    std::vector<uint32_t> got;
    for(int frame=0;frame<30;++frame){
        // Scatter a growing fraction of rows far away: refits inflate nodes.
        std::vector<Row> changes;
        for(size_t i=size_t(frame)*100;i<size_t(frame)*100+100&&i<rows.size();++i){
            rows[i].bounds=around({int64_t(rng()%700000),int64_t(rng()%120000),int64_t(rng()%700000)},5);
            changes.push_back(rows[i]);
        }
        rebuilt|=index.update(changes).rebuilt;
        const Box q=around({int64_t(rng()%700000),int64_t(rng()%120000),int64_t(rng()%3000)},40000);
        index.query(q,got);
        check(got==brute(rows,q),"adaptive rebuild query parity");
    }
    check(rebuilt,"degraded BVH rebuilt");
}

static void looseTree(){
    std::mt19937_64 rng(11);
    const Box root{{0,0,0},{(1<<20)-1,(1<<20)-1,(1<<20)-1}};
    Octree<uint32_t> tight(root,12);LooseOctree<uint32_t> loose(root,12);
    std::vector<Row> rows;
    for(uint32_t i=0;i<5000;++i){
        // Many boxes straddle the top-level split planes.
        std::array<int64_t,3> c{(1<<19)+int64_t(rng()%4096)-2048,int64_t(rng()%(1<<20)),int64_t(rng()%(1<<20))};
        Box b=around(c,int64_t(1+rng()%64));
        for(size_t a=0;a<3;++a){b.min[a]=std::max<int64_t>(b.min[a],0);b.max[a]=std::min<int64_t>(b.max[a],(1<<20)-1);}
        tight.upsert(i,b);loose.upsert(i,b);rows.push_back({i,b});
    }
    check(loose.rootCount()*10<tight.rootCount(),"loose octree keeps straddlers out of the root");
    std::vector<uint32_t> a,b;
    for(int q=0;q<300;++q){
        const Box box=around({int64_t(rng()%(1<<20)),int64_t(rng()%(1<<20)),int64_t(rng()%(1<<20))},int64_t(rng()%40000));
        loose.query(box,a);tight.query(box,b);
        check(a==b&&a==brute(rows,box),"loose octree parity");
    }
    for(uint32_t i=0;i<5000;i+=2)loose.erase(i);
    for(uint32_t i=0;i<5000;i+=2)rows[i].bounds=Box{{-1,-1,-1},{-1,-1,-1}};
    const Box all{{0,0,0},{(1<<20)-1,(1<<20)-1,(1<<20)-1}};
    loose.query(all,a);
    check(a==brute(rows,all)&&loose.size()==2500,"loose octree erase");

    // Whole int64 range: node regions are padded towards both limits (signed overflow before the fix, UBSan).
    constexpr auto lo=std::numeric_limits<int64_t>::min(),hi=std::numeric_limits<int64_t>::max();
    LooseOctree<uint32_t> wide(Box{{lo,lo,lo},{hi,hi,hi}},12);
    std::vector<Row> edge;
    const std::array<int64_t,5> at{lo,lo/2,0,hi/2,hi-64};
    uint32_t id=0;
    for(auto x:at)for(auto y:at){const Box e{{x,y,-8},{x+63,y+63,8}};wide.upsert(id,e);edge.push_back({id++,e});}
    for(auto x:at){
        const Box q{{x,lo,lo},{x+63,hi,hi}};
        wide.query(q,a);
        check(a==brute(edge,q),"loose octree parity at the int64 limits");
    }
}

static void verlet(){
    std::mt19937_64 rng(13);
    using List=VerletNeighborList<2,uint32_t>;
    List list(50,20);
    std::vector<List::Item> pts;
    for(uint32_t i=0;i<800;++i)pts.push_back({i*3+1,{int64_t(rng()%2000),int64_t(rng()%2000)}});
    std::vector<uint32_t> got,want;
    for(int step=0;step<60;++step){
        list.update(pts);
        const auto& items=list.items();
        for(size_t i=0;i<items.size();i+=7){
            list.neighbors(i,got);want.clear();
            for(const auto& o:items){
                if(o.id==items[i].id)continue;
                const int64_t dx=o.position[0]-items[i].position[0],dy=o.position[1]-items[i].position[1];
                if(dx*dx+dy*dy<=50*50)want.push_back(o.id);
            }
            check(got==want,"verlet neighbours equal brute force");
        }
        for(auto& p:pts){p.position[0]+=int64_t(rng()%5)-2;p.position[1]+=int64_t(rng()%5)-2;}
        if(step==40)pts[3].position[0]+=500;   // forces a rebuild
    }
    check(list.stats().reuses>list.stats().builds,"lists reused across steps");
}

static void parallelBatch(){
    std::mt19937_64 rng(17);
    auto rows=clustered(rng,3000);
    SortedCellGrid<3,uint32_t> grid;grid.build(rows,256);
    std::vector<Box> queries;
    for(int i=0;i<997;++i)queries.push_back(around({int64_t(rng()%700000),int64_t(rng()%120000),int64_t(rng()%3000)},int64_t(rng()%20000)));
    auto makeQuery=[&]{
        return [&grid,scratch=SortedCellGrid<3,uint32_t>::Scratch{}](const Box& b,std::vector<uint32_t>& out)mutable{grid.query(b,out,scratch);};
    };
    std::vector<size_t> serialOffsets,offsets;std::vector<uint32_t> serialIds,ids;
    sp::parallelQueryBatch<Box,uint32_t>(queries,1000,serialOffsets,serialIds,[](size_t n,auto&& fn){for(size_t i=0;i<n;++i)fn(i);},makeQuery);
    for(size_t grain:{1u,7u,64u}){
        sp::parallelQueryBatch<Box,uint32_t>(queries,grain,offsets,ids,[](size_t n,auto&& fn){
            std::vector<std::thread> threads;const size_t t=4;
            for(size_t w=0;w<t;++w)threads.emplace_back([&,w]{for(size_t i=w;i<n;i+=t)fn(i);});
            for(auto& th:threads)th.join();
        },makeQuery);
        check(offsets==serialOffsets&&ids==serialIds,"parallel batch equals serial");
    }
    for(size_t i=0;i<queries.size();++i){
        const std::vector<uint32_t> one(serialIds.begin()+std::ptrdiff_t(serialOffsets[i]),serialIds.begin()+std::ptrdiff_t(serialOffsets[i+1]));
        check(one==brute(rows,queries[i]),"batch rows exact");
    }
}

int main(){
    sah<2>();sah<4>();sah<8>();
    adaptiveRebuild();
    looseTree();
    verlet();
    parallelBatch();
    std::cout<<"SPATIUM trees/lists OK\n";
}
