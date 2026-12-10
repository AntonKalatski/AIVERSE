// SPATIUM pairs (sweep-and-prune, dual BVH), dynamic AABB tree and exact
// k-nearest parity against brute force.
#include "engine/spatial/Bvh.h"
#include "engine/spatial/DynamicAabbTree.h"
#include "engine/spatial/SweepAndPrune.h"
#include <cstdlib>
#include <iostream>
#include <cmath>
#include <map>
#include <random>

using namespace aiverse::lib::algorithms;
static void check(bool ok,const char* what){if(!ok){std::cerr<<"SPATIUM pairs/knn failure: "<<what<<"\n";std::exit(1);}}

template<size_t N> using B=typename SpatialGrid<N,uint32_t>::Bounds;
template<size_t N> static bool overlap(const B<N>& a,const B<N>& b){
    for(size_t i=0;i<N;++i)if(a.max[i]<b.min[i]||b.max[i]<a.min[i])return false;
    return true;
}
template<size_t N> static B<N> randomBox(std::mt19937_64& rng,int64_t range,int64_t extent){
    B<N> b;
    for(size_t a=0;a<N;++a){b.min[a]=int64_t(rng()%uint64_t(range))-range/2;b.max[a]=b.min[a]+int64_t(rng()%uint64_t(extent+1));}
    return b;
}
template<size_t N> static std::vector<std::pair<uint32_t,uint32_t>> brutePairs(const std::vector<BvhEntry<N,uint32_t>>& e){
    std::vector<std::pair<uint32_t,uint32_t>> out;
    for(size_t i=0;i<e.size();++i)for(size_t j=i+1;j<e.size();++j)
        if(overlap<N>(e[i].bounds,e[j].bounds))out.emplace_back(std::min(e[i].id,e[j].id),std::max(e[i].id,e[j].id));
    std::sort(out.begin(),out.end());
    return out;
}

template<size_t N> static void pairs(){
    std::mt19937_64 rng(10+N);
    std::vector<BvhEntry<N,uint32_t>> rows;
    for(uint32_t i=0;i<900;++i)rows.push_back({i*13%10007,randomBox<N>(rng,600,i%97==0?400:30)});
    SweepAndPrune<N,uint32_t> sap;
    std::vector<std::pair<uint32_t,uint32_t>> got;
    for(int frame=0;frame<20;++frame){
        sap.update(rows);sap.pairs(got);
        check(got==brutePairs<N>(rows),"sweep-and-prune pairs");
        for(auto& r:rows){const int64_t dx=int64_t(rng()%5)-2;r.bounds.min[0]+=dx;r.bounds.max[0]+=dx;}
        if(frame==10)rows.pop_back();
    }
    check(sap.stats().rebuilds==2,"incremental order reused while ids are stable");
    for(size_t w:{2u,4u,8u}){
        auto run=[&](auto tag){
            using Tree=decltype(tag);
            Tree tree;tree.build(rows,4);
            std::vector<std::pair<uint32_t,uint32_t>> self;
            tree.selfPairs(self);
            check(self==brutePairs<N>(rows),"bvh self pairs");
            std::vector<BvhEntry<N,uint32_t>> other;
            for(uint32_t i=0;i<300;++i)other.push_back({100000+i,randomBox<N>(rng,600,50)});
            Tree tree2;tree2.build(other,3);
            std::vector<std::pair<uint32_t,uint32_t>> cross,expect;
            tree.overlappingPairs(tree2,cross);
            for(const auto& a:rows)for(const auto& b:other)if(overlap<N>(a.bounds,b.bounds))expect.emplace_back(a.id,b.id);
            std::sort(expect.begin(),expect.end());
            check(cross==expect,"bvh cross pairs");
        };
        if(w==2)run(Bvh<N,uint32_t,2>{});else if(w==4)run(Bvh<N,uint32_t,4>{});else run(Bvh<N,uint32_t,8>{});
    }
}

template<size_t N> static void dynamicTree(){
    std::mt19937_64 rng(20+N);
    DynamicAabbTree<N,uint32_t> tree(4);
    std::map<uint32_t,B<N>> live;
    std::vector<uint32_t> got,expect;
    size_t reinserts=0,moves=0;
    for(int step=0;step<20000;++step){
        const uint32_t id=uint32_t(rng()%600);
        const auto op=rng()%10;
        if(!live.contains(id)){auto b=randomBox<N>(rng,4000,40);tree.insert(id,b);live[id]=b;}
        else if(op==0){check(tree.remove(id),"remove");live.erase(id);}
        else{
            auto b=live[id];
            const int64_t d=op<8?int64_t(rng()%5)-2:int64_t(rng()%400)-200;
            for(size_t a=0;a<N;++a){b.min[a]+=d;b.max[a]+=d;}
            reinserts+=tree.move(id,b);++moves;live[id]=b;
        }
        if(step%200)continue;
        check(tree.validateStructure(),"dynamic tree structure");
        const auto q=randomBox<N>(rng,4000,300);
        tree.query(q,got);
        // Broad phase over fat bounds: every exact hit is reported and every
        // report overlaps the query within the margin.
        expect.clear();
        for(const auto& [k,b]:live)if(overlap<N>(b,q))expect.push_back(k);
        check(std::includes(got.begin(),got.end(),expect.begin(),expect.end()),"dynamic tree complete");
        for(auto k:got)check(overlap<N>(tree.fatBounds(k),q),"dynamic tree reports overlap fat bounds");
    }
    check(reinserts<moves,"fat margin absorbs small moves");
    check(tree.height()<=4*int(std::log2(double(tree.size())+1))+2,"dynamic tree stays shallow");
}

template<size_t N> static void knn(int64_t range){
    std::mt19937_64 rng(30+N);
    SpatialGrid<N,uint32_t> grid(32);
    std::vector<BvhEntry<N,uint32_t>> rows;
    for(uint32_t i=0;i<2000;++i){
        auto b=randomBox<N>(rng,range,i%101==0?5000:8);
        if(i%7==0)b=rows.empty()?b:rows[i/2].bounds;   // exact distance ties
        grid.upsert(i,b);rows.push_back({i,b});
    }
    Bvh<N,uint32_t,4> tree;tree.build(rows,4);
    std::vector<uint32_t> a,b,c;
    for(int q=0;q<400;++q){
        typename SpatialGrid<N,uint32_t>::Point p{};
        for(size_t k=0;k<N;++k)p[k]=int64_t(rng()%uint64_t(range*2))-range;
        const size_t k=1+rng()%40;
        grid.nearest(p,k,a);grid.nearestExhaustive(p,k,b);tree.nearest(p,k,c);
        check(a==b,"grid shell kNN equals exhaustive");
        check(c==b,"bvh kNN equals exhaustive");
    }
    // Far point: shell walk falls back without changing the answer.
    typename SpatialGrid<N,uint32_t>::Point far{};far.fill(int64_t(1)<<62);
    grid.nearest(far,3,a);grid.nearestExhaustive(far,3,b);tree.nearest(far,3,c);
    check(a==b&&c==b,"far kNN");
}

int main(){
    pairs<2>();pairs<3>();
    dynamicTree<2>();dynamicTree<3>();
    knn<2>(3000);knn<3>(3000);knn<2>(300);knn<3>(300);
    std::cout<<"SPATIUM pairs/kNN/dynamic tree OK\n";
}
