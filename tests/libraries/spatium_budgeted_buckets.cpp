#include "engine/spatial/BudgetedPointBuckets.h"
#include "engine/spatial/Spatial.h"
#include <cstdlib>
#include <iostream>

using namespace aiverse::spatial;
using Bins=BudgetedPointBuckets<2>;
using Point=Bins::Point;
static void check(bool ok){if(!ok){std::cerr<<"SPATIUM budgeted bucket parity failure\n";std::exit(1);}}

// Independent copy of the old PHYSIS indexing policy, including its
// per-type reference budget and cell-level (not exact AABB) candidates.
struct Legacy {
    Bins::Config cfg;
    std::map<Point,std::vector<size_t>> buckets;
    std::vector<size_t> global;
    size_t size=0,refs=0;
    explicit Legacy(Bins::Config c):cfg(c){}
    int64_t floor(int64_t v)const{return v/cfg.span-(v%cfg.span<0?1:0);}
    size_t add(Point center,int64_t radius,bool always){
        const auto id=size++;
        const auto low=std::numeric_limits<int64_t>::min();
        const auto high=std::numeric_limits<int64_t>::max();
        auto overflow=[&](int64_t x){
            return (x>0&&radius>high-x)||(x<0&&radius>x-low);
        };
        if(always||overflow(center[0])||overflow(center[1])){
            global.push_back(id);return id;
        }
        const auto x0=floor(center[0]-radius),x1=floor(center[0]+radius);
        const auto y0=floor(center[1]-radius),y1=floor(center[1]+radius);
        // Old PHYSIS span >= 65536, so these signed differences fit.
        const auto nx=uint64_t(x1-x0)+1,ny=uint64_t(y1-y0)+1;
        if(nx>cfg.perVolume||ny>cfg.perVolume||
           nx*ny>cfg.perVolume||nx*ny>cfg.total-refs){
            global.push_back(id);return id;
        }
        for(auto y=y0;y<=y1;++y)for(auto x=x0;x<=x1;++x)
            buckets[{x,y}].push_back(id);
        refs+=size_t(nx*ny);return id;
    }
    std::vector<size_t> candidates(Point p)const{
        auto result=global;
        auto found=buckets.find({floor(p[0]),floor(p[1])});
        if(found!=buckets.end())
            result.insert(result.end(),found->second.begin(),found->second.end());
        std::sort(result.begin(),result.end());return result;
    }
};
int main(){
    constexpr int64_t unit=65536;
    constexpr auto low=std::numeric_limits<int64_t>::min();
    constexpr auto high=std::numeric_limits<int64_t>::max();
    uint32_t seed=1234567;
    auto random=[&](){seed^=seed<<13u;seed^=seed>>17u;seed^=seed<<5u;return seed;};
    size_t cases=0,queries=0,appends=0;
    for(int64_t span:{unit,25*unit,256*unit})
        for(size_t per:{1u,16u,1024u,4096u})
            for(size_t total:{1u,8u,65536u}){
                const Bins::Config cfg{span,per,total};
                Bins bins(cfg);Legacy legacy(cfg);
                for(size_t i=0;i<200;++i){
                    Point center{(int64_t(random()%1000u)-500)*unit,
                                 (int64_t(random()%1000u)-500)*unit};
                    int64_t radius=int64_t(random()%80u+1)*unit;
                    if(i==10){center={low,0};radius=1;}
                    if(i==11){center={high,0};radius=1;}
                    if(i==12){center={0,0};radius=high;}
                    const bool global=i%17==0;
                    const auto id=global?bins.appendGlobal():bins.appendCentered(center,radius);
                    check(id==legacy.add(center,radius,global));
                    check(bins.size()==legacy.size&&bins.bucketReferences()==legacy.refs&&
                          bins.globalReferences()==legacy.global.size()&&bins.bucketReferences()<=total);
                    ++appends;
                }
                for(int q=0;q<250;++q){
                    Point p{(int64_t(random()%1200u)-600)*unit,
                            (int64_t(random()%1200u)-600)*unit};
                    if(q==0)p={low,high};
                    if(q==1)p={-span,-1};
                    std::vector<size_t> out;
                    bins.forEachCandidate(p,[&](size_t id){out.push_back(id);});
                    check(out==legacy.candidates(p)&&out.size()==bins.candidateCount(p));
                    ++queries;
                }
                ++cases;
            }
    // Shared range and visitor never overflow at the signed endpoints.
    Point lo{},hi{};
    check(boundedCellRange(Point{low,0},Point{high,0},1,4096,lo,hi)==0);
    check(boundedCellRange(Point{high-1,high},Point{high,high},1,2,lo,hi)==2);
    size_t visited=0;
    visitCellRange(lo,hi,[&](Point p){check(p[1]==high);++visited;});
    check(visited==2);
    check(integerCellFloor(-1,unit)==-1&&integerCellFloor(-unit,unit)==-1);
    Bins extreme({1,1,1});
    check(extreme.append({high,high},{high,high})==0);
    check(extreme.append({low,low},{low,low})==1);
    check(extreme.candidateCount({high,high})==2&&extreme.candidateCount({low,low})==1);
    bool rejected=false;
    try{extreme.append({0,1},{0,0});}catch(const std::invalid_argument&){rejected=true;}
    check(rejected&&extreme.size()==2);
    BudgetedPointBuckets<3> three({1,8,8});
    check(three.append({-1,-1,-1},{0,0,0})==0&&three.bucketReferences()==8);
    check(three.appendCentered({1,1,1},0)==1&&three.globalReferences()==1);
    std::vector<size_t> out;
    three.forEachCandidate({0,0,0},[&](size_t id){out.push_back(id);});
    check(out==std::vector<size_t>({0,1}));
    // Both existing exact grid policies still use the shared range.
    aiverse::lib::algorithms::SpatialGrid2D<> grid(1);
    aiverse::lib::algorithms::OrderedSpatialGrid<2> ordered(1);
    grid.upsert(1,{{low,low},{high,high}});
    ordered.upsert(1,{{low,low},{high,high}});
    std::vector<uint64_t> a,b;
    grid.query({{high,high},{high,high}},a);
    ordered.query({{high,high},{high,high}},b);
    check(a==b&&a==std::vector<uint64_t>{1});
    std::cout<<"SPATIUM budgeted bucket parity PASS cases="<<cases
             <<" appends="<<appends<<" queries="<<queries<<"\n";
}
