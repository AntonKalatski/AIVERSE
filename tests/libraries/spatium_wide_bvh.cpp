#include "engine/spatial/AdaptiveSpatial.h"
#include "engine/spatial/GpuWideBvhTypes.h"
#include <cstdlib>
#include <iostream>

static void check(bool ok) {
    if(!ok){std::cerr<<"SPATIUM wide BVH parity failure\n";std::exit(1);}
}
template<size_t N> static void integerTrees() {
    using Index=aiverse::lib::algorithms::AdaptiveSpatial<N>;
    using Backend=typename Index::Backend;
    using Entry=typename Index::Entry;
    using Bounds=typename Index::Bounds;
    std::vector<Entry> rows;
    for(uint64_t id=0;id<4096;++id){
        Bounds b{};
        for(size_t a=0;a<N;++a){
            b.min[a]=int64_t((id*(17+3*a))%8192)-4096;
            b.max[a]=b.min[a]+int64_t(id%31);
        }
        rows.push_back({id,b});
    }
    Bounds extreme{};
    extreme.min.fill(std::numeric_limits<int64_t>::min());
    extreme.max.fill(std::numeric_limits<int64_t>::max());
    rows.push_back({9000,extreme});
    typename Index::Config c{};
    c.backend=Backend::Flat;
    Index flat,binary,four,eight;
    flat.build(rows,c);
    c.backend=Backend::Bvh;binary.build(rows,c);
    c.backend=Backend::Bvh4;four.build(rows,c);
    c.backend=Backend::Bvh8;eight.build(rows,c);
    auto compare=[&]{
        std::vector<uint64_t> expected,actual;
        for(int64_t x=-4200;x<4200;x+=113){
            Bounds q{};q.min.fill(x);q.max.fill(x+128);
            flat.query(q,expected);
            for(const auto* index:{&binary,&four,&eight}){
                index->query(q,actual);check(actual==expected);
            }
        }
        flat.query(extreme,expected);
        for(const auto* index:{&binary,&four,&eight}){
            index->query(extreme,actual);check(actual==expected);
        }
    };
    compare();
    rows[0].bounds.min.fill(40000);rows[0].bounds.max.fill(40001);
    rows[1].bounds=extreme;
    const Entry changes[]={rows[0],rows[1]};
    for(auto* index:{&flat,&binary,&four,&eight}){
        check(index->update(changes).changedEntries==2);
        check(index->update(changes).changedEntries==0);
        auto bad=rows[0];bad.id=99999;
        const Entry invalid[]={rows[0],bad};
        bool rejected=false;
        try{index->update(invalid);}catch(const std::invalid_argument&){rejected=true;}
        check(rejected);
    }
    compare();
    typename Index::Tree t2;
    typename Index::Tree4 t4;
    typename Index::Tree8 t8;
    t2.build(rows,8);t4.build(rows,8);t8.build(rows,8);
    check(t4.nodeCount()<t2.nodeCount()&&t8.nodeCount()<t2.nodeCount());
    c.backend=Backend::Auto;c.preferredBvhWidth=8;
    eight.build(rows,c);check(eight.backend()==Backend::Bvh8);
    compare();
}

static void floatTrees() {
    using namespace aiverse::spatial;
    std::vector<GpuBounds> rows;
    for(uint32_t i=0;i<2049;++i){
        float x=float(int(i%65)-32)*128.f;
        float y=float(i/65)*128.f;
        float e=float(1u<<(i%7));
        rows.push_back({{x,y,-e,0},{x+e,y+e,e,0}});
    }
    for(uint32_t i=0;i<130;++i)rows.push_back({{0,0,0,0},{1,1,1,0}});
    rows.push_back({{2,0,0,0},{1,0,0,0}});
    rows.push_back({{std::numeric_limits<float>::quiet_NaN(),0,0,0},{1,1,1,0}});
    rows.push_back({{-1e15f,-1e15f,-1e15f,0},{1e15f,1e15f,1e15f,0}});
    for(uint32_t width:{4u,8u}){
        auto packet=buildGpuWideBvh(rows,width,{8,12});
        check(packet.roots>1&&packet.entries.size()==rows.size());
        std::vector<uint32_t> seen(rows.size());
        uint32_t previous=packet.roots;
        auto inspect=[&](auto&& self,uint32_t at,uint32_t end)->uint32_t{
            const auto& n=packet.nodes.at(at);
            check(n.info[2]>at&&n.info[2]<=end);
            if(n.info[1]){
                check(n.info[1]<=64&&n.info[2]==at+1);
                for(uint32_t j=0;j<n.info[1];++j){
                    const auto& e=packet.entries.at(n.info[0]+j);
                    check(e.info[0]<rows.size());++seen[e.info[0]];
                    if(!n.info[3])for(size_t a=0;a<3;++a)
                        check(n.bounds.lo[a]<=e.bounds.lo[a]&&n.bounds.hi[a]>=e.bounds.hi[a]);
                }
            }else{
                uint32_t child=at+1,count=0;
                while(child<n.info[2]){
                    const auto& b=packet.nodes.at(child);
                    if(!n.info[3]){
                        check(!b.info[3]);
                        for(size_t a=0;a<3;++a)
                            check(n.bounds.lo[a]<=b.bounds.lo[a]&&n.bounds.hi[a]>=b.bounds.hi[a]);
                    }
                    child=self(self,child,n.info[2]);++count;
                }
                check(count>=2&&count<=width&&child==n.info[2]);
            }
            return n.info[2];
        };
        for(uint32_t r=0;r<packet.roots;++r){
            const auto dir=packet.nodes[r].info;
            check(dir[0]==previous&&dir[2]-dir[0]<=kWideRootNodeBudget);
            check(inspect(inspect,dir[0],dir[2])==dir[2]);
            previous=dir[2];
        }
        check(previous==packet.nodes.size());
        for(uint32_t n:seen)check(n==1);
        bool reduced=false;
        for(int q=-32;q<=32;q+=2){
            GpuQueryParams p{};
            p.info[0]=uint32_t(rows.size());
            const float x=float(q)*128.f;
            p.box={{x,-1,-1,0},{x+60,250,50,0}};
            for(auto mode:{QueryMode::Aabb,QueryMode::Frustum}){
                p.info[1]=uint32_t(mode);p.info[2]=mode==QueryMode::Frustum?6u:0u;
                p.planes={{{1,0,0,-x},{-1,0,0,x+60},{0,1,0,1},
                           {0,-1,0,250},{0,0,1,1},{0,0,-1,50}}};
                check(validGpuQuery(p));
                std::vector<uint32_t> expected,actual;
                for(uint32_t i=0;i<rows.size();++i)
                    if(gpuQueryVisible(rows[i],p))expected.push_back(i);
                size_t tested=0;
                for(uint32_t r=0;r<packet.roots;++r){
                    auto at=packet.nodes[r].info[0],end=packet.nodes[r].info[2];
                    while(at<end){
                        const auto& n=packet.nodes[at];
                        if(!wideNodeVisible(n,p)){at=n.info[2];continue;}
                        if(!n.info[1]){++at;continue;}
                        tested+=n.info[1];
                        for(uint32_t j=0;j<n.info[1];++j){
                            const auto& e=packet.entries[n.info[0]+j];
                            if(gpuQueryVisible(e.bounds,p))actual.push_back(e.info[0]);
                        }
                        at=n.info[2];
                    }
                }
                std::sort(actual.begin(),actual.end());check(actual==expected);
                reduced|=tested<rows.size();
            }
        }
        check(reduced);
    }
    const auto empty=buildGpuWideBvh(std::span<const GpuBounds>{});
    check(empty.roots==0&&empty.nodes.empty()&&empty.entries.empty());
}
int main(){
    integerTrees<2>();integerTrees<3>();floatTrees();
    std::cout<<"SPATIUM BVH2/4/8 CPU and wide GPU packet parity PASS\n";
}
