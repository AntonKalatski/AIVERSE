#include "engine/world/TerraWeaveExclusions.h"
#include "engine/spatial/OrderedCellMap.h"
#include <cstdlib>
#include <iostream>

using namespace aiverse::terraweave;
using Key=std::pair<int64_t,int64_t>;
static void check(bool ok){if(!ok){std::cerr<<"SPATIUM terrain selection failure\n";std::exit(1);}}
static bool roadReference(const BufferedRoadCm& road,int64_t x,int64_t z){
    const long double dx=static_cast<long double>(road.b.x)-road.a.x;
    const long double dz=static_cast<long double>(road.b.z)-road.a.z;
    const long double px=static_cast<long double>(x)-road.a.x;
    const long double pz=static_cast<long double>(z)-road.a.z;
    const long double len=dx*dx+dz*dz;
    const long double t=len>0?std::clamp((px*dx+pz*dz)/len,0.0L,1.0L):0.0L;
    const long double ax=px-t*dx,az=pz-t*dz;
    return ax*ax+az*az<=static_cast<long double>(road.halfWidthCm)*road.halfWidthCm;
}
static bool polygonReference(const ExclusionPolygonCm& poly,int64_t x,int64_t z){
    const auto& p=poly.vertices;
    bool inside=false;
    for(size_t i=0,j=p.size()-1;i<p.size();j=i++){
        const auto& a=p[j];const auto& b=p[i];
        const long double dx=static_cast<long double>(b.x)-a.x;
        const long double dz=static_cast<long double>(b.z)-a.z;
        const long double px=static_cast<long double>(x)-a.x;
        const long double pz=static_cast<long double>(z)-a.z;
        const long double cross=dx*pz-dz*px;
        if(cross==0&&px*dx+pz*dz>=0&&px*dx+pz*dz<=dx*dx+dz*dz)return true;
        if((a.z>z)!=(b.z>z)){
            const long double ix=a.x+(static_cast<long double>(z)-a.z)*
                (static_cast<long double>(b.x)-a.x)/(static_cast<long double>(b.z)-a.z);
            if(static_cast<long double>(x)<ix)inside=!inside;
        }
    }
    return inside;
}
int main(){
    uint32_t seed=1234567;
    auto random=[&](){seed^=seed<<13u;seed^=seed>>17u;seed^=seed<<5u;return seed;};
    size_t masks=0,queries=0;
    for(int n=0;n<128;++n){
        const int64_t x=int64_t(random()%1000000)-500000,z=int64_t(random()%1000000)-500000;
        const int64_t dx=int64_t(random()%16001)-8000,dz=int64_t(random()%16001)-8000;
        BufferedRoadCm road{{x,z},{x+dx,z+dz},int32_t(random()%2000)};
        if(n==0)road={{-1000000000,-1000000000},{1000000000,1000000000},0};
        if(n==1)road={{6400,-6400},{6400,-6400},1};
        FoliageExclusionMask mask;mask.addRoad(road);
        auto verify=[&](int64_t a,int64_t b){
            check(mask.excludes(a,b)==roadReference(road,a,b));++masks;
        };
        verify(road.a.x,road.a.z);verify(road.b.x,road.b.z);
        for(int q=0;q<200;++q){
            const auto a=x+int64_t(random()%24001)-12000,b=z+int64_t(random()%24001)-12000;
            verify(a,b);
        }
    }
    for(int n=0;n<128;++n){
        const int64_t x=int64_t(random()%1000000)-500000,z=int64_t(random()%1000000)-500000;
        ExclusionPolygonCm p{{{x,z},{x+7000,z+120},{x+9000,z+5000},{x+4000,z+2000},{x,z+7000}}};
        if(n==0)p.vertices={{-1000000000,-1000000000},{1000000000,1000000000},{999999999,1000000000}};
        if(n==1)p.vertices.push_back(p.vertices.front());
        if(n==2)p.vertices.insert(p.vertices.begin()+1,p.vertices.front());
        if(n==3)p.vertices={{x,z},{x+1,z+1},{x+2,z+2}};
        FoliageExclusionMask mask;
        if(n%2)mask.addWater(p);else mask.addFootprint(p);
        auto verify=[&](int64_t a,int64_t b){
            check(mask.excludes(a,b)==polygonReference(p,a,b));++masks;
        };
        for(auto v:p.vertices)verify(v.x,v.z);
        verify(-1000000000,1000000000);
        verify(1000000000,-1000000000);
        for(int q=0;q<200;++q)
            verify(x+int64_t(random()%24001)-12000,z+int64_t(random()%24001)-12000);
        auto copy=mask;check(copy.shapeCount()==1&&copy.excludes(x,z)==mask.excludes(x,z));
    }
    std::map<Key,uint32_t> cells;
    for(uint32_t i=0;i<1000;++i)
        cells[{int64_t(random()%101)-50,int64_t(random()%101)-50}]=i;
    for(int q=0;q<4000;++q){
        const int64_t x=int64_t(random()%4001)-2000,z=int64_t(random()%4001)-2000;
        const int64_t w=q%2?7:3000,h=q%2?10:3000;
        constexpr int64_t span=30;
        std::vector<Key> expected,actual;
        for(const auto& [key,id]:cells){
            (void)id;
            if(key.first*span<x+w&&(key.first+1)*span>x&&
               key.second*span<z+h&&(key.second+1)*span>z)expected.push_back(key);
        }
        aiverse::spatial::visitOrderedCellMap(cells,{x,z},{x+w,z+h},span,
            [&](Key key,uint32_t id){check(cells.at(key)==id);actual.push_back(key);});
        check(actual==expected);++queries;
    }
    std::vector<Key> full;
    aiverse::spatial::visitOrderedCellMap(cells,{INT64_MIN,INT64_MIN},{INT64_MAX,INT64_MAX},1,
        [&](Key key,uint32_t){full.push_back(key);});
    check(full.size()==cells.size());
    std::cout<<"SPATIUM terrain selection PASS masks="<<masks<<" cellQueries="<<queries<<"\n";
}
