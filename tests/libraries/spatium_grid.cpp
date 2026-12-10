#include "engine/spatial/AdaptiveSpatial.h"
#include "engine/spatial/BoundedRanking.h"
#include "engine/spatial/IntegerCellRange.h"
#include "engine/spatial/SpatialPredicates.h"
#include "engine/spatial/GpuGridTypes.h"
#include <cstdlib>
#include <iostream>
#include <limits>

static void check(bool ok) {
    if(!ok){std::cerr<<"SPATIUM grid parity failure\n";std::exit(1);}
}

template<size_t N> static void integerGrid() {
    using Index=aiverse::lib::algorithms::AdaptiveSpatial<N>;
    using Backend=typename Index::Backend;
    using Multi=typename Index::MultiGrid;
    using Bounds=typename Index::Bounds;
    using Entry=typename Index::Entry;
    std::vector<Entry> rows;
    constexpr int64_t lo=std::numeric_limits<int64_t>::min();
    constexpr int64_t hi=std::numeric_limits<int64_t>::max();
    for(uint64_t id=0;id<512;++id) {
        Bounds b{};
        const int64_t extent=int64_t(1)<<(id%15);
        for(size_t a=0;a<N;++a) {
            b.min[a]=int64_t((id*(17+3*a))%4096)-2048;
            b.max[a]=b.min[a]+extent;
        }
        rows.push_back({id,b});
    }
    Bounds extreme{};
    extreme.min.fill(lo);extreme.max.fill(hi);
    rows.push_back({999,extreme});
    typename Index::Config config{};
    config.backend=Backend::HierarchicalGrid;config.cellSize=8;config.gridLevels=12;
    Index index,reference;
    index.build(rows,config);
    config.backend=Backend::Flat;
    reference.build(rows,config);
    std::vector<uint64_t> actual,expected;
    auto compare=[&] {
        for(int64_t x=-3000;x<3000;x+=71) {
            Bounds q{};
            q.min.fill(x);q.max.fill(x+150);
            index.query(q,actual);reference.query(q,expected);
            check(actual==expected);
        }
        index.query(extreme,actual);reference.query(extreme,expected);
        check(actual==expected);
    };
    compare();
    rows[0].bounds=extreme;
    rows.back().bounds.min.fill(-2);rows.back().bounds.max.fill(2);
    const Entry changes[]={rows[0],rows.back()};
    check(index.update(changes).changedEntries==2);
    check(index.update(changes).changedEntries==0);
    reference.build(rows,config);compare();
    config.backend=Backend::Auto;config.localQueries=true;config.preferHierarchicalGrid=true;
    index.build(rows,config);
    check(index.backend()==Backend::HierarchicalGrid);
    compare();

    Multi grid(8,3);
    typename Multi::Bounds small{},large{};
    small.min.fill(-1);small.max.fill(1);
    large.min.fill(lo);large.max.fill(hi);
    grid.upsert(1,small);check(grid.levelOf(1)==0);
    grid.upsert(2,large);check(grid.overflowCount()==1);
    check(grid.updateExisting(1,large)&&grid.overflowCount()==2);
    check(grid.updateExisting(2,small)&&grid.levelOf(2)==0);
    check(grid.erase(1)&&!grid.erase(1)&&grid.overflowCount()==0);
    grid.query(small,actual);check(actual==std::vector<uint64_t>{2});
}

static void floatGrid() {
    using namespace aiverse::spatial;
    std::vector<GpuBounds> rows;
    for(uint32_t i=0;i<513;++i) {
        float x=float(int(i%33)-16)*100.f;
        float y=float(i/33)*100.f;
        float e=float(1u<<(i%12));
        rows.push_back({{x,y,-e,0},{x+e,y+e,e,0}});
    }
    for(uint32_t i=0;i<130;++i)rows.push_back({{0,0,0,0},{1,1,1,0}});
    rows.push_back({{2,0,0,0},{1,0,0,0}});
    rows.push_back({{std::numeric_limits<float>::quiet_NaN(),0,0,0},{1,1,1,0}});
    rows.push_back({{-1e15f,-1e15f,-1e15f,0},{1e15f,1e15f,1e15f,0}});
    auto grid=buildGpuGrid(rows,{8,12});
    check(grid.entries.size()==rows.size());
    std::vector<uint32_t> seen(rows.size());
    size_t cursor=0;
    for(const auto& block:grid.blocks) {
        check(block.info[0]==cursor&&block.info[1]>0&&block.info[1]<=kGridBlockSize);
        for(uint32_t j=0;j<block.info[1];++j) {
            const auto& e=grid.entries[cursor+j];
            check(e.info[0]<rows.size());
            ++seen[e.info[0]];
            if(!block.info[2])for(size_t a=0;a<3;++a)
                check(block.bounds.lo[a]<=e.bounds.lo[a]&&block.bounds.hi[a]>=e.bounds.hi[a]);
            else check(!validGpuBounds(e.bounds));
        }
        cursor+=block.info[1];
    }
    check(cursor==rows.size());
    for(auto count:seen)check(count==1);
    bool reduced=false;
    for(int q=-16;q<=16;++q) {
        GpuQueryParams p{};
        p.info[0]=uint32_t(rows.size());
        const float x=float(q)*100.f;
        p.box={{x,-1,-1,0},{x+50,150,50,0}};
        for(auto mode:{QueryMode::Aabb,QueryMode::Frustum}) {
            p.info[1]=uint32_t(mode);
            p.info[2]=mode==QueryMode::Frustum?6u:0u;
            p.planes={{{1,0,0,-x},{-1,0,0,x+50},{0,1,0,1},
                       {0,-1,0,150},{0,0,1,1},{0,0,-1,50}}};
            check(validGpuQuery(p));
            std::vector<uint32_t> expected,actual;
            for(uint32_t i=0;i<rows.size();++i)
                if(gpuQueryVisible(rows[i],p))expected.push_back(i);
            size_t tested=0;
            for(const auto& block:grid.blocks) {
                if(!gridBlockVisible(block,p))continue;
                tested+=block.info[1];
                for(uint32_t j=0;j<block.info[1];++j) {
                    const auto& e=grid.entries[block.info[0]+j];
                    if(gpuQueryVisible(e.bounds,p))actual.push_back(e.info[0]);
                }
            }
            std::sort(actual.begin(),actual.end());
            check(actual==expected);
            reduced|=tested<rows.size();
        }
    }
    check(reduced);
    auto empty=buildGpuGrid(std::span<const GpuBounds>{});
    check(empty.entries.empty()&&empty.blocks.empty());
}
static void orderedRangeAndRanking(){
    using namespace aiverse::spatial;
    using Cell=std::array<int64_t,3>;
    for(int r=0;r<=4;++r){
        std::vector<Cell> expected,actual;
        for(int x=-r;x<=r;++x)for(int y=-r;y<=r;++y)for(int z=-r;z<=r;++z)
            expected.push_back({x,y,z});
        visitCellRangeLastAxisFirst(Cell{-r,-r,-r},Cell{r,r,r},[&](const Cell& p){actual.push_back(p);});
        check(actual==expected);
    }
    std::vector<Cell> edge;
    visitCellRangeLastAxisFirst(Cell{INT64_MAX-1,INT64_MIN,INT64_MAX},Cell{INT64_MAX,INT64_MIN+1,INT64_MAX},
        [&](const Cell& p){edge.push_back(p);});
    check(edge.size()==4&&edge.front()==Cell{INT64_MAX-1,INT64_MIN,INT64_MAX}&&edge.back()==Cell{INT64_MAX,INT64_MIN+1,INT64_MAX});
    using Ranked=std::pair<int,int>;
    for(size_t limit=0;limit<=20;++limit){
        BoundedRanking<Ranked,16> rank(limit);
        std::vector<Ranked> expected;
        for(int i=0;i<257;++i){
            const Ranked value{(i*17)%11,i};
            rank.consider(value,[](const Ranked& a,const Ranked& b){return a.first<b.first;},
                [](const Ranked&,const Ranked&){return false;});
            expected.push_back(value);
        }
        std::stable_sort(expected.begin(),expected.end(),[](const auto& a,const auto& b){return a.first<b.first;});
        expected.resize(std::min<size_t>(16,limit));
        check(std::vector<Ranked>(rank.begin(),rank.end())==expected);
    }
    BoundedRanking<Ranked,2> unique(2);
    auto same=[](const Ranked& a,const Ranked& b){return a.second==b.second;};
    auto before=[](const Ranked& a,const Ranked& b){return a<b;};
    unique.consider({5,1},before,same);unique.consider({0,1},before,same);
    unique.consider({3,2},before,same);unique.consider({1,3},before,same);
    unique.consider({0,1},before,same);
    check(std::vector<Ranked>(unique.begin(),unique.end())==std::vector<Ranked>{{0,1},{1,3}});
}
static void pickingAndRegionParity(){
    using namespace aiverse::spatial;
    using P=std::array<float,3>;
    const float inf=std::numeric_limits<float>::infinity();
    const P lo{-1,-2,-3},hi{1,2,3};
    auto legacy=[&](P o,P d,float start,float limit,bool inverse,float& n,float& f){
        n=start;f=limit;
        for(std::size_t k=0;k<3;++k){
            if(std::abs(d[k])<1e-8f){if(o[k]<lo[k]||o[k]>hi[k])return false;continue;}
            const float a=inverse?(lo[k]-o[k])*(1.f/d[k]):(lo[k]-o[k])/d[k];
            const float b=inverse?(hi[k]-o[k])*(1.f/d[k]):(hi[k]-o[k])/d[k];
            n=std::max(n,std::min(a,b));f=std::min(f,std::max(a,b));if(n>f)return false;
        }
        return true;
    };
    for(float x:{-4.f,-1.f,0.f,1.f,4.f})for(float y:{-3.f,0.f,2.f})
    for(float z:{-5.f,0.f,3.f,5.f})for(float d:{-2.f,-1e-9f,0.f,1e-9f,2.f}){
        const P o{x,y,z},v{d,1.f,-d};
        for(bool inv:{false,true}){
            const float start=inv?0.f:-inf,limit=inv?8.f:inf;
            float expectedN=0,expectedF=0,n=37,f=42;
            const bool expected=legacy(o,v,start,limit,inv,expectedN,expectedF);
            const bool actual=inv?rayAabbPickInterval<RaySlabArithmetic::MultiplyInverse>(lo,hi,o,v,start,limit,1e-8f,n,f):
                rayAabbPickInterval<RaySlabArithmetic::Divide>(lo,hi,o,v,start,limit,1e-8f,n,f);
            check(actual==expected);
            check(actual?(n==expectedN&&f==expectedF):(n==37&&f==42));
        }
    }
    float n=37,f=42;
    check(!rayAabbPickInterval<RaySlabArithmetic::Divide>(hi,lo,P{},P{0,1,0},-inf,inf,1e-8f,n,f)&&n==37&&f==42);
    check(!rayAabbPickInterval<RaySlabArithmetic::Divide>(lo,hi,P{inf,0,0},P{0,1,0},-inf,inf,1e-8f,n,f));
    struct Point{float x,y;};
    const std::vector<std::vector<Point>> polygons={
        {{0,0},{1,0},{1,1},{0,1}},
        {{0,0},{1,0},{.5f,.5f},{1,1},{0,1}},
        {{0,0},{1,1},{0,1},{1,0}}};
    for(const auto& points:polygons)for(int yi=-1;yi<=17;++yi)for(int xi=-1;xi<=17;++xi){
        const double x=double(xi)/16,y=double(yi)/16;bool expected=false;
        for(std::size_t i=0,j=points.size()-1;i<points.size();j=i++){
            const auto a=points[i],p=points[j];
            if((a.y>y)!=(p.y>y)&&x<(p.x-a.x)*(y-a.y)/(p.y-a.y)+a.x)expected=!expected;
        }
        check(evenOddContains(points,x,y)==expected);
    }
    std::vector<std::array<int64_t,2>> actual,expected;
    for(int y=3;y<9;++y)for(int x=2;x<8;++x)expected.push_back({x,y});
    visitCellRange(std::array<int64_t,2>{2,3},std::array<int64_t,2>{7,8},[&](const auto& p){actual.push_back(p);});
    check(actual==expected);
}
int main() {
    pickingAndRegionParity();
    orderedRangeAndRanking();
    integerGrid<2>();integerGrid<3>();floatGrid();
    std::cout<<"SPATIUM hierarchical grid CPU/packet parity PASS\n";
}
