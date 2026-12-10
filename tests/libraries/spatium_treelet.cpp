// SPATIUM treelet repair: Bvh::rebuildDegradedSubtrees keeps queries exact,
// reduces cost after local motion, and touches only degraded subtrees.
#include "engine/spatial/Bvh.h"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <random>

using namespace aiverse::lib::algorithms;
static void check(bool ok,const char* what){if(!ok){std::cerr<<"SPATIUM treelet failure: "<<what<<"\n";std::exit(1);}}
using Box=SpatialGrid<3,uint32_t>::Bounds;
using Row=BvhEntry<3,uint32_t>;
static bool overlap(const Box& a,const Box& b){for(int i=0;i<3;++i)if(a.max[i]<b.min[i]||b.max[i]<a.min[i])return false;return true;}
template<class Tree>
static void run(BvhBuildPolicy policy,bool timing){
    std::mt19937_64 rng(5);
    std::vector<Row> rows;
    for(uint32_t i=0;i<60000;++i){
        Box b;for(int a=0;a<3;++a){b.min[a]=int64_t(rng()%400000);b.max[a]=b.min[a]+int64_t(1+rng()%60);}
        rows.push_back({i,b});
    }
    Tree tree;tree.build(rows,8,policy);
    const auto built=tree.cost();
    // Local motion: one region of objects teleports across the world.
    std::vector<Row> moved;
    for(auto& r:rows)if(r.bounds.min[0]<20000){for(int a=0;a<2;++a){r.bounds.min[a]+=300000;r.bounds.max[a]+=300000;}moved.push_back(r);}
    tree.refitChanged(moved);
    const auto degraded=tree.cost();
    check(built<degraded,"motion degrades the tree");
    const auto t0=std::chrono::steady_clock::now();
    const size_t rebuilt=tree.rebuildDegradedSubtrees(150);
    const auto t1=std::chrono::steady_clock::now();
    check(rebuilt>0,"some subtrees rebuilt");
    check(tree.cost()<degraded,"cost improves");
    Tree full;full.build(rows,8,policy);
    const auto t2=std::chrono::steady_clock::now();
    for(int q=0;q<300;++q){
        Box b;for(int a=0;a<3;++a){b.min[a]=int64_t(rng()%400000);b.max[a]=b.min[a]+int64_t(rng()%20000);}
        std::vector<uint32_t> got,want;
        tree.query(b,got);
        for(const auto& r:rows)if(overlap(r.bounds,b))want.push_back(r.id);
        check(got==want,"queries exact after treelet repair");
    }
    for(const auto& r:rows){const auto* b=tree.boundsOf(r.id);check(b&&b->min==r.bounds.min&&b->max==r.bounds.max,"boundsOf after repair");}
    // Refit still works on the renumbered topology.
    for(auto& r:moved){r.bounds.min[2]+=7;r.bounds.max[2]+=7;}
    tree.refitChanged(moved);
    std::vector<uint32_t> all;Box everything;for(int a=0;a<3;++a){everything.min[a]=-1;everything.max[a]=1<<30;}
    tree.query(everything,all);check(all.size()==rows.size(),"all ids present");
    if(timing)std::cout<<"treelet repair: "<<rebuilt<<" subtrees in "<<std::chrono::duration<double,std::milli>(t1-t0).count()
                      <<" ms vs full rebuild "<<std::chrono::duration<double,std::milli>(t2-t1).count()<<" ms\n";
}
template<std::size_t W>
static void ploc(bool print){
    std::mt19937_64 rng(77);
    std::vector<Row> rows;
    for(uint32_t i=0;i<40000;++i){
        const int64_t cx=int64_t(i%9)*90000,cy=int64_t(i%4)*70000;
        Box b;b.min={cx+int64_t(rng()%5000),cy+int64_t(rng()%5000),int64_t(rng()%3000)};
        for(int a=0;a<3;++a)b.max[a]=b.min[a]+int64_t(1+rng()%(i%31==0?4000:40));
        rows.push_back({i,b});
    }
    Bvh<3,uint32_t,W> med,sah,pl;
    const auto t0=std::chrono::steady_clock::now();
    med.build(rows,8,BvhBuildPolicy::Median);
    const auto t1=std::chrono::steady_clock::now();
    sah.build(rows,8,BvhBuildPolicy::Sah);
    const auto t2=std::chrono::steady_clock::now();
    pl.build(rows,8,BvhBuildPolicy::Ploc);
    const auto t3=std::chrono::steady_clock::now();
    check(pl.size()==rows.size(),"PLOC keeps every entry");
    for(int q=0;q<400;++q){
        Box b;for(int a=0;a<3;++a){b.min[a]=int64_t(rng()%800000)-1000;b.max[a]=b.min[a]+int64_t(rng()%30000);}
        std::vector<uint32_t> got,want;pl.query(b,got);
        for(const auto& r:rows)if(overlap(r.bounds,b))want.push_back(r.id);
        check(got==want,"PLOC queries exact");
    }
    std::vector<uint32_t> k1,k2;
    pl.nearest({400000,100000,1000},16,k1);med.nearest({400000,100000,1000},16,k2);
    check(k1==k2,"PLOC kNN equals median tree kNN");
    check(pl.cost()<med.cost(),"PLOC beats median split cost");
    // Refit + treelet repair work on PLOC topology.
    std::vector<Row> moved;for(size_t i=0;i<rows.size();i+=13){rows[i].bounds.min[2]+=50;rows[i].bounds.max[2]+=50;moved.push_back(rows[i]);}
    pl.refitChanged(moved);pl.rebuildDegradedSubtrees(110);
    Box all;for(int a=0;a<3;++a){all.min[a]=-1;all.max[a]=int64_t(1)<<40;}
    std::vector<uint32_t> every;pl.query(all,every);check(every.size()==rows.size(),"PLOC refit/repair keeps ids");
    auto ms=[](auto a,auto b){return std::chrono::duration<double,std::milli>(b-a).count();};
    if(print){
        auto show=[](const char* name,aiverse::spatial::ExactU128 c,double t){std::cout<<"  "<<name<<" cost "<<c.low<<" build "<<t<<" ms\n";};
        std::cout<<"Bvh"<<W<<" 40k clustered boxes:\n";
        show("median",med.cost(),ms(t0,t1));show("sah",sah.cost(),ms(t1,t2));show("ploc",pl.cost(),ms(t2,t3));
    }
}
int main(){
    ploc<2>(true);ploc<4>(true);ploc<8>(false);
    run<Bvh<3,uint32_t,2>>(BvhBuildPolicy::Median,true);
    run<Bvh<3,uint32_t,4>>(BvhBuildPolicy::Sah,true);
    run<Bvh<3,uint32_t,8>>(BvhBuildPolicy::Median,false);
    std::cout<<"SPATIUM treelet repair PASS\n";
}
