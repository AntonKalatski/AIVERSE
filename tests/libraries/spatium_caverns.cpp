#include "engine/world/TerraWeaveCavernsRaycast.h"
#include <cstdlib>
#include <iostream>
#include <limits>

using namespace aiverse::terraweave::caverns;
static void check(bool ok){if(!ok){std::cerr<<"SPATIUM Caverns parity failure\n";std::exit(1);}}
using Hybrid=aiverse::spatial::BudgetedPointBvh<3,uint32_t>;
static void hybridParity(){
    std::vector<Hybrid::Entry> rows{
        {8,{{-1,-1,-1},{0,0,0}}},
        {4,{{-1000,-1000,-1000},{1000,1000,1000}}},
        {2,{{1,1,1},{2,2,2}}},
        {9,{{5,5,5},{6,6,6}}}};
    Hybrid index;
    index.build(rows,{10,8,9,8});
    const auto stats=index.stats();
    check(stats.cells==8&&stats.postings==9&&stats.overflow==2);
    std::vector<uint32_t> result;
    index.visitPoint({3,3,3},[&](uint32_t id){result.push_back(id);});
    check(result==std::vector<uint32_t>({8,2,4}));
    result.clear();
    index.visitPoint({5,5,5},[&](uint32_t id){result.push_back(id);});
    std::sort(result.begin(),result.end());
    check(result==std::vector<uint32_t>({2,4,8,9}));
    auto bad=rows;bad.push_back(rows[0]);
    bool rejected=false;
    try{index.build(bad,{10,8,9,8});}catch(const std::invalid_argument&){rejected=true;}
    check(rejected&&index.stats().postings==9);
}
static bool sameHit(const std::optional<CaveRayHit>& a,const std::optional<CaveRayHit>& b){
    return bool(a)==bool(b)&&(!a||(a->point==b->point&&a->distanceCm==b->distanceCm&&
                                   a->enteringVoid==b->enteringVoid));
}
int main(){
    hybridParity();
    auto source=std::make_shared<CaveVolumeSnapshot>();
    source->settings.minYcm=-20000;source->settings.maxYcm=0;
    source->settings.chamberChance=180;source->settings.tunnelChance=550;
    source->stamps={{1,{0,-3000,0},900,CaveStampMode::Carve},
                    {2,{0,-3000,0},250,CaveStampMode::Fill},
                    {3,{-700,-3000,-500},700,CaveStampMode::Carve}};
    source->entrances={{1,1500,1000,0,-3500,350},{2,-2000,-1000,100,-5000,450}};
    for(uint32_t i=0;i<96;++i){
        const int64_t x=int64_t(i%12)*900-5400,z=int64_t(i/12)*1100-4400;
        source->stamps.push_back({100+i,{x,-3000,z},int32_t(100+i%7*300),
            i%3==0?CaveStampMode::Fill:CaveStampMode::Carve});
    }
    source->stamps.push_back({1000,{500000,-3000,500000},200000,CaveStampMode::Carve});
    canonicalizeCaveSnapshot(*source);
    size_t fields=0,rays=0,meshes=0;
    for(const CaveSdfIndexConfig cfg:std::array<CaveSdfIndexConfig,4>{
        CaveSdfIndexConfig{100,1,1},CaveSdfIndexConfig{4096,256,262144},
        CaveSdfIndexConfig{1000000,65536,4000000},CaveSdfIndexConfig{500,8,64}}){
        const CaveSnapshotSpatialIndex index(source,cfg);
        check(index.revision()==source->sourceRevision&&index.frozenSnapshot()==source);
        check(index.stats().stampPostings<=cfg.maxCellPostings&&
              index.stats().entrancePostings<=cfg.maxCellPostings);
        auto verify=[&](PointCm p){
            check(index.field(p)==caveSnapshotFieldCm(*source,p));
            ++fields;
        };
        for(int x=-8000;x<=8000;x+=400)
            for(int z=-8000;z<=8000;z+=400)verify({x,-3000,z});
        for(int y=-6000;y<=1000;y+=100)verify({1500,y,1000});
        for(PointCm p:std::array<PointCm,8>{
            PointCm{0,-3000,0},PointCm{250,-3000,0},PointCm{900,-3000,0},
            PointCm{901,-3000,0},PointCm{20000,-3000,1000},
            PointCm{100000,-3000,1000},PointCm{500000,-3000,500000},
            PointCm{-kLimitCm,-3000,kLimitCm}})verify(p);
        for(int z=-3000;z<=3000;z+=250){
            const CaveRayCm ray{{-5000,-3000,z},1<<20,0,0};
            check(sameHit(raycastCaveSurface(*source,ray,10000,50),
                          raycastCaveSurface(index,ray,10000,50)));
            ++rays;
        }
        for(const ChunkKey3 key:std::array<ChunkKey3,2>{ChunkKey3{-1,-2,-1},ChunkKey3{0,-2,0}}){
            const auto a=generateCaveSnapshotMesh(*source,key,8,200);
            const auto b=generateCaveIndexedSnapshotMesh(index,key,8,200);
            check(a.indices==b.indices&&a.vertices.size()==b.vertices.size());
            for(size_t i=0;i<a.vertices.size();++i){
                const auto& u=a.vertices[i];const auto& v=b.vertices[i];
                check(u.x==v.x&&u.y==v.y&&u.z==v.z&&u.nx==v.nx&&u.ny==v.ny&&u.nz==v.nz);
            }
            ++meshes;
        }
    }
    const auto chunks=dirtyCaveChunks({-11,-10,-1,11,1,10},1,10);
    std::vector<ChunkKey3> expected;
    for(int z=-1;z<=0;++z)for(int y=-1;y<=0;++y)for(int x=-2;x<=1;++x)
        expected.push_back({x,y,z});
    check(chunks==expected);
    const auto lo=std::numeric_limits<int64_t>::min(),hi=std::numeric_limits<int64_t>::max();
    bool rejected=false;
    try{(void)dirtyCaveChunks({lo,0,0,hi,1,1},1,1,4096);}
    catch(const std::length_error&){rejected=true;}
    check(rejected);
    check(dirtyCaveChunks({hi-1,0,0,hi,1,1},1,1)==std::vector<ChunkKey3>{{hi-1,0,0}});
    std::cout<<"SPATIUM Caverns parity PASS fields="<<fields<<" rays="<<rays<<" meshes="<<meshes<<"\n";
}
