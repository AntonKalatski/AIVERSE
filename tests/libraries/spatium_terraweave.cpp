#include "engine/world/TerraWeaveExclusions.h"
#include "engine/world/TerraWeaveStreaming.h"
#include <cstdlib>
#include <iostream>
#include <tuple>
using namespace aiverse::terraweave;
using aiverse::world::Cell;
static void check(bool ok){if(!ok){std::cerr<<"SPATIUM terrain parity failure\n";std::exit(1);}}
static bool sameRect(RectCm a,RectCm b){
    return std::tie(a.minX,a.minZ,a.maxX,a.maxZ)==std::tie(b.minX,b.minZ,b.maxX,b.maxZ);
}
static auto fields(const FoliageInstance& f){
    return std::tie(f.key,f.speciesId,f.xCm,f.zCm,f.heightCm,f.yawMilliDegrees,
        f.scalePermille,f.ageTicks,f.matureTicks,f.lifespanTicks,
        f.lightPermille,f.waterPermille,f.nutrientsPermille,f.habit);
}
static int64_t floorLegacy(int64_t a,int64_t b){return a/b-(a%b<0?1:0);}
int main(){
    uint32_t seed=1234567;
    auto random=[&](){seed^=seed<<13u;seed^=seed>>17u;seed^=seed<<5u;return seed;};
    FoliageExclusionMask mask;
    std::vector<RectCm> rectangles;
    for(int i=0;i<800;++i){
        const int64_t x=int64_t(random()%1000000)-500000,z=int64_t(random()%1000000)-500000;
        RectCm r{x,z,x+int64_t(random()%15000+1),z+int64_t(random()%15000+1)};
        rectangles.push_back(r);mask.addBuilding(r);
    }
    const RectCm large{-1000000,-1000000,-750000,-750000};
    rectangles.push_back(large);mask.addBuilding(large);
    size_t maskQueries=0;
    auto verify=[&](int64_t x,int64_t z){
        const bool expected=std::any_of(rectangles.begin(),rectangles.end(),
            [&](RectCm r){return r.contains(x,z);});
        check(mask.excludes(x,z)==expected);++maskQueries;
    };
    for(const auto r:rectangles){
        verify(r.minX,r.minZ);verify(r.maxX-1,r.maxZ-1);
        verify(r.maxX,r.maxZ);verify(r.minX-1,r.minZ-1);
    }
    for(int q=0;q<10000;++q)verify(int64_t(random()%2400000)-1200000,int64_t(random()%2400000)-1200000);
    auto copied=mask;
    check(copied.shapeCount()==mask.shapeCount());
    copied.addBuilding({800000,800000,800001,800001});
    check(copied.excludes(800000,800000)&&!mask.excludes(800000,800000));
    FoliageExclusionMask geometry;
    geometry.addRoad({{-100,0},{100,0},10});
    geometry.addWater({{{1000,1000},{1100,1000},{1100,1100},{1000,1100}}});
    geometry.addFootprint({{{-1100,-1100},{-1000,-1100},{-1000,-1000},{-1100,-1000}}});
    check(geometry.excludes(0,10)&&!geometry.excludes(0,11));
    check(geometry.excludes(1100,1100)&&!geometry.excludes(1101,1101));
    check(geometry.excludes(-1050,-1050));
    // Preserve legacy duplicate-edge semantics; do not AABB-cull these polygons.
    FoliageExclusionMask degenerate;
    degenerate.addWater({{{1,1},{2,2},{1,1}}});
    check(degenerate.excludes(100000,100000));

    TerrainSettings t;t.baseHeightCm=0;t.reliefCm=0;
    BiomeSettings b;
    ScatterSettings s;s.spacingCm=450;s.densityPermille=900;
    FoliageSpecies f;f.id=7;f.biomeMask=UINT32_MAX;f.maxSlopePermille=100000;
    f.minAgeTicks=4;f.maxAgeTicks=100;
    const std::vector<FoliageSpecies> species{f};
    const RectCm area{-12000,-10000,12000,10000};
    const std::vector<RectCm> exclusion{{-1200,-1300,1400,1500}};
    const auto all=scatter(t,b,s,area,species,exclusion);
    std::vector<FoliageInstance> tiled;
    for(int64_t z=floorLegacy(area.minZ,s.spacingCm);z<=floorLegacy(area.maxZ-1,s.spacingCm);++z)
        for(int64_t x=floorLegacy(area.minX,s.spacingCm);x<=floorLegacy(area.maxX-1,s.spacingCm);++x){
            RectCm part{std::max(area.minX,x*s.spacingCm),std::max(area.minZ,z*s.spacingCm),
                std::min(area.maxX,(x+1)*s.spacingCm),std::min(area.maxZ,(z+1)*s.spacingCm)};
            auto items=scatter(t,b,s,part,species,exclusion);
            tiled.insert(tiled.end(),items.begin(),items.end());
        }
    check(!all.empty()&&all.size()==tiled.size());
    for(size_t i=0;i<all.size();++i)check(fields(all[i])==fields(tiled[i]));

    TerraStreamingSettings config;config.tileSizeCm=1600;config.collisionRadiusCm=3000;
    config.hysteresisCm=2000;config.maxPinnedTiles=20;
    TerraWeaveStreamingPlanner planner(config),reverse(config);
    std::vector<Cell> previous;
    size_t plans=0;
    for(int frame=0;frame<100;++frame){
        std::vector<TerraStreamObserver> obs{{frame*201-8000,-1200,0,0},{3000,frame*139-9000,4200,1}};
        if(frame%11==0)obs.clear();
        struct Score{bool wanted=false;uint32_t priority=UINT32_MAX;uint64_t distance=UINT64_MAX;};
        std::map<Cell,Score> candidates;
        for(const auto& o:obs){
            const int64_t radius=o.radiusCm?o.radiusCm:config.collisionRadiusCm,outer=radius+config.hysteresisCm;
            const auto span=config.tileSizeCm;
            for(int64_t z=floorLegacy(o.zCm-outer,span);z<=floorLegacy(o.zCm+outer,span);++z)
                for(int64_t x=floorLegacy(o.xCm-outer,span);x<=floorLegacy(o.xCm+outer,span);++x){
                    const Cell c{int32_t(x),0,int32_t(z)};
                    const auto dx=o.xCm-std::clamp(o.xCm,x*span,(x+1)*span-1);
                    const auto dz=o.zCm-std::clamp(o.zCm,z*span,(z+1)*span-1);
                    const auto d=uint64_t(dx*dx+dz*dz);
                    const bool wanted=d<=uint64_t(radius*radius);
                    if(!wanted&&!(d<=uint64_t(outer*outer)&&std::binary_search(previous.begin(),previous.end(),c)))continue;
                    auto& q=candidates[c];q.wanted|=wanted;
                    if(std::tie(o.priority,d)<std::tie(q.priority,q.distance)){q.priority=o.priority;q.distance=d;}
                }
        }
        std::vector<Cell> expected;
        for(const auto& [cell,score]:candidates){(void)score;expected.push_back(cell);}
        std::sort(expected.begin(),expected.end(),[&](Cell a,Cell c){
            const auto x=candidates.at(a),y=candidates.at(c);
            return std::tuple{!x.wanted,x.priority,x.distance,a}<std::tuple{!y.wanted,y.priority,y.distance,c};
        });
        size_t overflow=0;
        if(expected.size()>config.maxPinnedTiles){
            for(size_t i=config.maxPinnedTiles;i<expected.size();++i)overflow+=candidates.at(expected[i]).wanted;
            expected.resize(config.maxPinnedTiles);
        }
        const auto actual=planner.update(obs);
        std::reverse(obs.begin(),obs.end());
        const auto reversed=reverse.update(obs);
        check(actual.pinnedCells==expected&&actual.overflowTiles==overflow);
        check(actual.pinnedCells==reversed.pinnedCells&&sameRect(actual.grassArea,reversed.grassArea));
        check(actual.grassMoved==reversed.grassMoved&&actual.grassValid==reversed.grassValid);
        auto sorted=expected;std::sort(sorted.begin(),sorted.end());
        size_t entered=0,left=0;
        for(auto c:sorted)entered+=!std::binary_search(previous.begin(),previous.end(),c);
        for(auto c:previous)left+=!std::binary_search(sorted.begin(),sorted.end(),c);
        check(actual.entered==entered&&actual.left==left&&actual.pinnedChanged==bool(entered||left));
        previous=std::move(sorted);++plans;
    }
    const auto saved=planner.pinned();
    bool rejected=false;
    const TerraStreamObserver huge{0,0,100000000,0};
    try{planner.update(std::span(&huge,1));}catch(const std::invalid_argument&){rejected=true;}
    check(rejected&&planner.pinned()==saved);
    aiverse::spatial::BudgetedPointBuckets<2> buckets({1,1,1});
    buckets.append({0,0},{0,0});buckets.append({0,0},{0,0});
    size_t visited=0;
    check(buckets.anyCandidate({0,0},[&](size_t i){++visited;return i==1;})&&visited==1);
    check(!buckets.anyCandidate({1,1},[](size_t i){return i==0;}));
    std::cout<<"SPATIUM terrain parity PASS maskQueries="<<maskQueries<<" placements="<<all.size()<<" plans="<<plans<<"\n";
}
