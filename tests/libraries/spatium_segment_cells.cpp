// SPATIUM exact DDA cell walk and CSR sorted cell grid parity.
#include "engine/spatial/GridSegment.h"
#include "engine/spatial/SortedCellGrid.h"
#include <cstdlib>
#include <iostream>
#include <random>
#include <set>

using namespace aiverse::lib::algorithms;
namespace sp=aiverse::spatial;
static void check(bool ok,const char* what){if(!ok){std::cerr<<"SPATIUM segment/cell failure: "<<what<<"\n";std::exit(1);}}

// Closed-interval slab test of the segment against a closed cell region.
template<size_t N> static bool touches(const std::array<int64_t,N>& f,const std::array<int64_t,N>& t,
                                        const std::array<int64_t,N>& c,int64_t s,sp::ExactRatio* entry=nullptr){
    sp::ExactRatio lo{false,0,1},hi{false,1,1};
    for(size_t a=0;a<N;++a){
        const int64_t mn=c[a]*s,mx=c[a]*s+s;
        if(f[a]==t[a]){if(f[a]<mn||f[a]>mx)return false;continue;}
        const bool neg=t[a]<f[a];const uint64_t d=sp::exactAbsDiff(t[a],f[a]);
        auto x=sp::ExactRatio::of(mn,f[a],neg,d),y=sp::ExactRatio::of(mx,f[a],neg,d);
        if(y<x)std::swap(x,y);
        if(lo<x)lo=x;
        if(y<hi)hi=y;
        if(hi<lo)return false;
    }
    if(entry)*entry=lo;
    return true;
}
// Cells containing a segment point under half-open ownership (sampled at
// every crossing midpoint is overkill: use exact closed set as an upper
// bound and the point cells of both endpoints as a lower bound).
static void segment2d(std::mt19937_64& rng,int64_t span,int64_t range){
    std::array<int64_t,2> f{int64_t(rng()%uint64_t(range))-range/2,int64_t(rng()%uint64_t(range))-range/2};
    std::array<int64_t,2> t{int64_t(rng()%uint64_t(range))-range/2,int64_t(rng()%uint64_t(range))-range/2};
    if(rng()%4==0)t[0]=f[0];
    if(rng()%8==0)t[1]=f[1]+(int64_t(rng()%5)-2)*span;   // exact lattice lines
    std::vector<std::array<int64_t,2>> cells;
    check(sp::visitSegmentCells(f,t,span,100000,[&](const auto& c){cells.push_back(c);}),"budget");
    std::set<std::array<int64_t,2>> unique(cells.begin(),cells.end());
    check(unique.size()==cells.size(),"no repeated cells");
    // Every visited cell touches the closed segment; entry order is monotone.
    sp::ExactRatio previous{false,0,1};
    for(const auto& c:cells){
        sp::ExactRatio entry;
        check(touches(f,t,c,span,&entry),"visited cell touches segment");
        check(!(entry<previous),"monotone entry parameter");
        previous=entry;
    }
    // Every cell that the segment crosses through its interior (both closed
    // and an open neighbourhood) must be visited: check all cells whose
    // closed region contains an endpoint or which the segment touches with
    // positive length (entry < exit).
    std::array<int64_t,2> lo{},hi{};
    for(size_t a=0;a<2;++a){lo[a]=sp::integerCellFloor(std::min(f[a],t[a]),span)-1;hi[a]=sp::integerCellFloor(std::max(f[a],t[a]),span)+1;}
    for(int64_t y=lo[1];y<=hi[1];++y)for(int64_t x=lo[0];x<=hi[0];++x){
        const std::array<int64_t,2> c{x,y};
        bool ownsPoint=false;
        for(auto p:{f,t}){bool in=true;for(size_t a=0;a<2;++a)if(sp::integerCellFloor(p[a],span)!=c[a])in=false;ownsPoint|=in;}
        // Interior crossing: segment meets the open cell (strict inequalities).
        bool interior=false;
        {
            sp::ExactRatio l{false,0,1},h{false,1,1};bool ok=true;
            for(size_t a=0;a<2&&ok;++a){
                const int64_t mn=c[a]*span,mx=c[a]*span+span;
                if(f[a]==t[a]){if(!(f[a]>mn&&f[a]<mx))ok=false;continue;}
                const bool neg=t[a]<f[a];const uint64_t d=sp::exactAbsDiff(t[a],f[a]);
                auto u=sp::ExactRatio::of(mn,f[a],neg,d),v=sp::ExactRatio::of(mx,f[a],neg,d);
                if(v<u)std::swap(u,v);
                if(l<u)l=u;
                if(v<h)h=v;
            }
            interior=ok&&l<h;
        }
        if(ownsPoint||interior)check(unique.contains(c),"required cell visited");
    }
}

static void extremes(){
    constexpr auto lo=std::numeric_limits<int64_t>::min(),hi=std::numeric_limits<int64_t>::max();
    size_t n=0;
    check(sp::visitSegmentCells<2>({lo,lo},{hi,hi},int64_t(1)<<62,64,[&](const auto&){++n;}),"extreme walk");
    check(n>=4&&n<=7,"extreme cell count");
    n=0;
    check(!sp::visitSegmentCells<1>({0},{1000},1,10,[&](const auto&){++n;}),"budget refusal");
    check(n==10,"budget visits exactly maxCells");
    n=0;
    check(sp::visitSegmentCells<3>({5,5,5},{5,5,5},4,1,[&](const auto& c){++n;check(c==std::array<int64_t,3>{1,1,1},"point cell");}),"point");
    check(n==1,"single point visit");
}

template<size_t N> static void sortedGrid(){
    using Grid=SortedCellGrid<N,uint32_t>;
    using Ref=SpatialGrid<N,uint32_t>;
    std::mt19937_64 rng(5+N);
    std::vector<typename Grid::Entry> rows;
    for(uint32_t i=0;i<3000;++i){
        typename Grid::Entry e{uint32_t(i*7919%100003),{}};
        const int64_t extent=(i%50==0)?int64_t(1)<<20:int64_t(rng()%40);
        for(size_t a=0;a<N;++a){e.bounds.min[a]=int64_t(rng()%4000)-2000;e.bounds.max[a]=e.bounds.min[a]+extent;}
        rows.push_back(e);
    }
    Grid grid;grid.build(rows,16,64);
    Ref ref(16);for(const auto& e:rows)ref.upsert(e.id,e.bounds);
    check(grid.stats().large>0,"large entries routed");
    typename Grid::Scratch scratch;
    std::vector<uint32_t> got,expected;
    for(int q=0;q<2000;++q){
        typename Grid::Bounds b;
        const int64_t extent=q%10==0?int64_t(1)<<40:int64_t(rng()%300);
        for(size_t a=0;a<N;++a){b.min[a]=int64_t(rng()%5000)-2500;b.max[a]=b.min[a]+extent;}
        grid.query(b,got,scratch);ref.query(b,expected);
        check(got==expected,"sorted cell grid parity");
    }
    std::vector<size_t> offsets;std::vector<uint32_t> ids;
    std::vector<typename Grid::Bounds> qs(3);
    for(auto& b:qs)for(size_t a=0;a<N;++a){b.min[a]=-100;b.max[a]=100;}
    grid.queryBatch(qs,offsets,ids,scratch);
    check(offsets.size()==4&&offsets[3]==ids.size(),"batch CSR");
    bool threw=false;
    try{auto dup=rows;dup.push_back(dup.front());grid.build(dup,16);}catch(const std::invalid_argument&){threw=true;}
    check(threw&&grid.size()==rows.size(),"transactional duplicate rejection");
}

int main(){
    std::mt19937_64 rng(1);
    for(int i=0;i<3000;++i)segment2d(rng,int64_t(1+rng()%9),400);
    for(int i=0;i<300;++i)segment2d(rng,int64_t(1)<<20,int64_t(1)<<26);
    extremes();
    sortedGrid<2>();sortedGrid<3>();
    std::cout<<"SPATIUM segment cells OK\n";
}
