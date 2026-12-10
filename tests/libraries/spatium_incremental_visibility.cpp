// SPATIUM moving-camera incremental visibility: Bvh::visitVisibilityDelta and
// IncrementalVisibility must equal a fresh brute-force evaluation every frame.
#include "engine/spatial/IncrementalVisibility.h"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <random>

using namespace aiverse::lib::algorithms;
static void check(bool ok,const char* what){if(!ok){std::cerr<<"SPATIUM incremental visibility failure: "<<what<<"\n";std::exit(1);}}
using Box=SpatialGrid<3,uint32_t>::Bounds;
using Row=BvhEntry<3,uint32_t>;

// Exact L1 ball ("diamond") classifier: separable per-axis distances.
struct Diamond {
    std::array<int64_t,3> c{};int64_t r=0;
    RegionClass operator()(const Box& b)const{
        int64_t near=0,far=0;
        for(size_t i=0;i<3;++i){
            near+=c[i]<b.min[i]?b.min[i]-c[i]:c[i]>b.max[i]?c[i]-b.max[i]:0;
            far+=std::max(c[i]-b.min[i],b.max[i]-c[i]);
        }
        return near>r?RegionClass::Outside:far<=r?RegionClass::Inside:RegionClass::Partial;
    }
};
template<class Tree>
static void run(const char* label,size_t count,int frames,bool timing){
    std::mt19937_64 rng(42+count);
    std::vector<Row> rows;
    for(uint32_t i=0;i<count;++i){
        std::array<int64_t,3> c{int64_t(rng()%200000),int64_t(rng()%200000),int64_t(rng()%4000)};
        const int64_t e=int64_t(1+rng()%(i%50==0?5000:40));
        Box b;for(size_t a=0;a<3;++a){b.min[a]=c[a]-e;b.max[a]=c[a]+e;}
        rows.push_back({i,b});
    }
    Tree tree;tree.build(rows,8);
    IncrementalVisibility<3,uint32_t,Tree::fanout()> vis;
    Diamond cam{{20000,20000,2000},30000};
    std::vector<uint32_t> previous;
    uint64_t revision=1;
    double incrementalMs=0,fullMs=0;
    for(int f=0;f<frames;++f){
        cam.c[0]+=900;cam.c[1]+=500;
        if(f==frames/2){ // move some objects: caller bumps the revision
            std::vector<Row> moved;
            for(uint32_t i=0;i<count;i+=97){rows[i].bounds.min[0]+=5000;rows[i].bounds.max[0]+=5000;moved.push_back(rows[i]);}
            tree.refitChanged(moved);++revision;
        }
        const auto t0=std::chrono::steady_clock::now();
        const auto st=vis.update(tree,revision,cam);
        const auto t1=std::chrono::steady_clock::now();
        std::vector<uint32_t> full;
        tree.visitVisible(cam,[&](uint32_t id){full.push_back(id);});
        std::sort(full.begin(),full.end());
        const auto t2=std::chrono::steady_clock::now();
        if(st.incremental){incrementalMs+=std::chrono::duration<double,std::milli>(t1-t0).count();fullMs+=std::chrono::duration<double,std::milli>(t2-t1).count();}
        std::vector<uint32_t> brute;
        for(const auto& r:rows)if(cam(r.bounds)!=RegionClass::Outside)brute.push_back(r.id);
        check(full==brute,"visitVisible equals brute force");
        check(vis.visible()==brute,"incremental visible set equals brute force");
        check(st.incremental==(f!=0&&f!=frames/2),"route: full on cold start and new revision");
        std::vector<uint32_t> in,out;
        std::set_difference(brute.begin(),brute.end(),previous.begin(),previous.end(),std::back_inserter(in));
        std::set_difference(previous.begin(),previous.end(),brute.begin(),brute.end(),std::back_inserter(out));
        check(vis.entered()==in&&vis.exited()==out,"entered/exited deltas");
        previous=brute;
    }
    if(timing)std::cout<<label<<": "<<count<<" boxes, incremental "<<incrementalMs<<" ms vs full "<<fullMs<<" ms over "<<frames-2<<" frames\n";
}
int main(){
    run<Bvh<3,uint32_t,2>>("binary",1,4,false);
    run<Bvh<3,uint32_t,2>>("binary",3000,40,false);
    run<Bvh<3,uint32_t,4>>("bvh4",3000,40,false);
    run<Bvh<3,uint32_t,8>>("bvh8",3000,40,false);
    run<Bvh<3,uint32_t,4>>("bvh4",200000,30,true);
    std::cout<<"SPATIUM incremental visibility PASS\n";
}
