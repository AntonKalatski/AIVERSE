// SPATIUM stage 47: R-tree (insert, erase, update, bulk load) against brute
// force, plus the CPU side of the multi-level grid GPU packing (a CPU replay
// of the kernel's cell walk equals HierarchicalSpatial::query).
#include "engine/spatial/GpuHierarchicalGrid.h"
#include "engine/spatial/RTree.h"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <vector>

using namespace aiverse::spatial;

static int failures=0;
#define CHECK(cond) do{if(!(cond)){++failures;std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);if(failures>20)std::exit(1);}}while(0)

template<std::size_t N,std::size_t M>
static void testRTree(uint32_t seed,int64_t extent,int64_t maxSize,int ops){
    using T=RTree<N,uint32_t,M>;
    using B=typename T::Bounds;
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int64_t> pos(-extent,extent),len(0,maxSize);
    std::uniform_int_distribution<uint32_t> idd(0,uint32_t(ops/3+5));
    auto box=[&]{B b;for(std::size_t a=0;a<N;++a){b.min[a]=pos(rng);b.max[a]=std::min<int64_t>(b.min[a]+len(rng),INT32_MAX);}return b;};
    auto overlaps=[](const B& a,const B& b){for(std::size_t i=0;i<N;++i)if(a.max[i]<b.min[i]||b.max[i]<a.min[i])return false;return true;};
    T tree;std::map<uint32_t,B> ref;
    std::vector<uint32_t> got;
    auto check=[&](int queries){
        CHECK(tree.valid());CHECK(tree.size()==ref.size());
        for(int q=0;q<queries;++q){
            B qb=box();tree.query(qb,got);
            std::vector<uint32_t> want;for(auto& [id,b]:ref)if(overlaps(b,qb))want.push_back(id);
            CHECK(got==want);
        }
    };
    for(int k=0;k<ops;++k){
        const uint32_t id=idd(rng);
        if(rng()%4==0){CHECK(tree.erase(id)==(ref.erase(id)>0));}
        else{const B b=box();tree.upsert(id,b);ref[id]=b;}
        if(k%97==0)check(4);
    }
    check(200);
    // Erase everything in a scrambled order.
    std::vector<uint32_t> ids;for(auto& [id,b]:ref)ids.push_back(id);
    std::shuffle(ids.begin(),ids.end(),rng);
    for(std::size_t j=0;j<ids.size();++j){CHECK(tree.erase(ids[j]));ref.erase(ids[j]);if(j%31==0)check(2);}
    CHECK(tree.empty()&&tree.height()==0&&tree.valid());
    // Bulk load equals incremental content; then keep mutating the packed tree.
    std::vector<std::pair<uint32_t,B>> items;
    for(uint32_t id=0;id<uint32_t(ops);++id){B b=box();items.push_back({id,b});ref[id]=b;}
    std::shuffle(items.begin(),items.end(),rng);
    tree.bulkLoad(items);check(200);
    for(int k=0;k<ops/2;++k){
        const uint32_t id=uint32_t(rng()%uint32_t(ops+50));
        if(rng()%3==0){CHECK(tree.erase(id)==(ref.erase(id)>0));}
        else{const B b=box();tree.upsert(id,b);ref[id]=b;}
    }
    check(200);
    // Same operations, same shape.
    T again;again.bulkLoad(items);
    std::vector<std::vector<uint32_t>> a,b;
    T copy;copy.bulkLoad(items);
    again.visitNodes([&](uint32_t,const auto&,bool,const std::vector<uint32_t>& kids){a.push_back(kids);});
    copy.visitNodes([&](uint32_t,const auto&,bool,const std::vector<uint32_t>& kids){b.push_back(kids);});
    CHECK(a==b);
}

static void testRTreeEdges(){
    using T=RTree<3,uint32_t,8>;
    T t;std::vector<uint32_t> out;
    t.query({{0,0,0},{1,1,1}},out);CHECK(out.empty());
    for(uint32_t i=0;i<300;++i)t.upsert(i,{{5,5,5},{5,5,5}});        // identical boxes
    CHECK(t.valid());t.query({{5,5,5},{5,5,5}},out);CHECK(out.size()==300);
    t.query({{6,5,5},{9,9,9}},out);CHECK(out.empty());
    t.upsert(1000,{{INT32_MIN,INT32_MIN,INT32_MIN},{INT32_MAX,INT32_MAX,INT32_MAX}});
    CHECK(t.valid());t.query({{-7,-7,-7},{-7,-7,-7}},out);CHECK(out==std::vector<uint32_t>{1000});
    bool threw=false;try{t.upsert(1,{{0,0,0},{int64_t(INT32_MAX)+1,0,0}});}catch(const std::invalid_argument&){threw=true;}
    CHECK(threw);
    threw=false;try{t.upsert(1,{{1,0,0},{0,0,0}});}catch(const std::invalid_argument&){threw=true;}
    CHECK(threw);
    T e;e.bulkLoad({});CHECK(e.empty()&&e.valid());
    e.bulkLoad({{7,{{1,1,1},{2,2,2}}}});CHECK(e.valid()&&e.height()==1);
}

// CPU replay of the GPU multi-level grid kernel over the packet.
static std::vector<uint32_t> replayGrid(const GpuHGridPacket& pk,const std::array<int32_t,4>& lo,const std::array<int32_t,4>& hi){
    std::vector<uint32_t> out;
    auto ov=[&](const GpuHGridEntry& e){for(int a=0;a<3;++a)if(e.hi[a]<lo[a]||hi[a]<e.lo[a])return false;return true;};
    auto fl=[](int64_t v,int64_t s){return gpuHGridFloor(v,s);};
    for(const auto& L:pk.levels){
        const int64_t s=L.info[0];
        std::array<int64_t,3> a{},b{};bool empty=false;
        for(int k=0;k<3;++k){a[k]=std::max<int64_t>(fl(lo[k],s),L.cmin[k]);b[k]=std::min<int64_t>(fl(hi[k],s),L.cmax[k]);if(a[k]>b[k])empty=true;}
        if(empty)continue;
        for(uint32_t c=L.info[1];c<L.info[1]+L.info[2];++c){
            const auto& cell=pk.cells[c];
            bool in=true;for(int k=0;k<3;++k)if(cell.key[k]<a[k]||cell.key[k]>b[k])in=false;
            if(!in)continue;
            for(uint32_t j=cell.info[0];j<cell.info[0]+cell.info[1];++j){
                const auto& e=pk.entries[pk.cellEntries[j]];
                if(!ov(e))continue;
                bool rep=true;
                for(int k=0;k<3;++k)if(fl(std::max(lo[k],e.lo[k]),s)!=cell.key[k])rep=false;
                if(rep)out.push_back(e.info[0]);
            }
        }
    }
    for(uint32_t j:pk.scan)if(ov(pk.entries[j]))out.push_back(pk.entries[j].info[0]);
    std::sort(out.begin(),out.end());
    return out;
}

static void testGridPacking(){
    std::mt19937 rng(4747);
    for(int64_t base:{int64_t(4),int64_t(32)}){
        aiverse::lib::algorithms::HierarchicalSpatial<3,uint32_t> g(base,12);
        std::uniform_int_distribution<int64_t> pos(-5000,5000);
        std::uniform_int_distribution<int> lvl(0,14);
        for(uint32_t id=0;id<3000;++id){
            const int64_t size=(int64_t(1)<<lvl(rng))-1;
            std::array<int64_t,3> lo{pos(rng),pos(rng),pos(rng)},hi{};
            for(int a=0;a<3;++a)hi[a]=lo[a]+int64_t(rng()%uint32_t(size+1));
            g.upsert(id,{lo,hi});
        }
        g.upsert(9000,{{INT32_MIN,INT32_MIN,INT32_MIN},{INT32_MAX,INT32_MAX,INT32_MAX}});
        std::size_t visited=0;
        g.visitEntries([&](std::size_t,int64_t,const uint32_t& id,const auto& b){++visited;CHECK(g.contains(id));(void)b;});
        CHECK(visited==g.size());
        GpuHGridPacket pk;CHECK(packGpuHierarchicalGrid(g,pk));
        CHECK(!pk.scan.empty());
        std::vector<uint32_t> want;
        for(int q=0;q<400;++q){
            const int64_t r=(int64_t(1)<<(q%16));
            std::array<int64_t,3> lo{pos(rng),pos(rng),pos(rng)},hi{};
            for(int a=0;a<3;++a)hi[a]=lo[a]+int64_t(rng()%uint32_t(r));
            g.query({lo,hi},want);
            const auto got=replayGrid(pk,{int32_t(lo[0]),int32_t(lo[1]),int32_t(lo[2]),0},{int32_t(hi[0]),int32_t(hi[1]),int32_t(hi[2]),0});
            CHECK(got==want);
        }
    }
}

int main(){
    testRTree<2,4>(1,1000,60,3000);
    testRTree<2,8>(2,100000,5000,4000);
    testRTree<3,8>(3,2000,100,5000);
    testRTree<3,16>(4,50,10,3000);          // dense overlaps
    testRTree<1,4>(5,500,20,1500);
    testRTreeEdges();
    testGridPacking();
    if(failures){std::fprintf(stderr,"spatium_structures47: %d failures\n",failures);return 1;}
    std::printf("spatium_structures47: R-tree and multi-level grid packing equal brute force\n");
    return 0;
}
