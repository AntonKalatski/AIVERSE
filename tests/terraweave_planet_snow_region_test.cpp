#include "engine/world/PlanetSnowRegionMesh.h"
#include "AlwaysCheck.h"
#include <cstdio>
#include <random>
#include <set>
using namespace aiverse::terraweave;
constexpr uint32_t one=planetSnowMeshOne;
using Key=std::pair<int,int>;
using Tri=std::array<PlanetSnowPoint,3>;
static PlanetSnowRegionSample point(uint32_t a,uint32_t b){
    // Synthetic chart with the same inward u-cross-v convention as spatial::CubeSphere.
    return {{20ll*one,-int64_t(b),-int64_t(a)},one};
}
static std::optional<PlanetSnowRegionSample> coarse(int,int x,int y){return point(uint32_t(x)*one,uint32_t(y)*one);}
static PlanetSnowCellMesh makeCell(int x,int y,uint32_t factor,uint8_t edges){
    auto out=buildPlanetSnowCellMesh(factor,edges,[&](uint32_t u,uint32_t v)->std::optional<PlanetSnowMeshVertex>{
        const auto p=point(uint32_t(x)*one+u,uint32_t(y)*one+v);
        return PlanetSnowMeshVertex{p.position,p.depthRaw,u,v};
    });AIVERSE_TEST_CHECK(out);return std::move(*out);
}
static std::vector<Tri> source(int n,const std::map<Key,PlanetSnowCellMesh>& cells){
    std::vector<Tri> out;
    for(int y=0;y<n;++y)for(int x=0;x<n;++x){
        const auto it=cells.find({x,y});
        if(it==cells.end()){
            const auto a=coarse(0,x,y)->position,b=coarse(0,x+1,y)->position,
                       c=coarse(0,x,y+1)->position,d=coarse(0,x+1,y+1)->position;
            out.push_back({a,c,d});out.push_back({a,d,b});
        }else{
            const auto& m=it->second;
            for(size_t i=0;i<m.indices.size();i+=3)out.push_back({m.vertices[m.indices[i]].position,
                m.vertices[m.indices[i+1]].position,m.vertices[m.indices[i+2]].position});
        }
    }
    return out;
}
int main(){
    std::mt19937 rng(17023);uint64_t regions=0,triangles=0,vertices=0;
    constexpr int n=4;
    for(uint32_t factor:{2u,4u,8u,16u,32u})for(int run=0;run<120;++run){
        std::set<Key> marks;
        for(int y=0;y<n;++y)for(int x=0;x<n;++x)if(rng()%3==0)marks.emplace(x,y);
        std::map<Key,PlanetSnowCellMesh> cells;
        for(auto [x,y]:marks){
            uint8_t mask=0;
            if(marks.contains({x-1,y}))mask|=snowEdgeWest;
            if(marks.contains({x+1,y}))mask|=snowEdgeEast;
            if(marks.contains({x,y-1}))mask|=snowEdgeSouth;
            if(marks.contains({x,y+1}))mask|=snowEdgeNorth;
            cells.emplace(Key{x,y},makeCell(x,y,factor,mask));
        }
        const auto fine=[&](int,int x,int y)->const PlanetSnowCellMesh*{
            const auto it=cells.find({x,y});return it==cells.end()?nullptr:&it->second;
        };
        const auto mesh=buildPlanetSnowRegionMesh(n,{0,0,0,n,n},coarse,fine);AIVERSE_TEST_CHECK(mesh);
        const auto expected=source(n,cells);AIVERSE_TEST_CHECK(mesh->indices.size()==expected.size()*3);
        for(size_t i=0;i<expected.size();++i)for(size_t k=0;k<3;++k){
            const auto& v=mesh->vertices[mesh->indices[3*i+k]];
            AIVERSE_TEST_CHECK(v.sample.position==expected[i][k]&&v.sample==point(v.aRaw,v.bRaw));
        }
        std::map<std::pair<uint32_t,uint32_t>,unsigned> edges;
        for(size_t i=0;i<mesh->indices.size();i+=3)for(size_t k=0;k<3;++k){
            const auto a=mesh->indices[i+k],b=mesh->indices[i+(k+1)%3];++edges[std::minmax(a,b)];
        }
        size_t boundary=0;for(auto [e,count]:edges){(void)e;AIVERSE_TEST_CHECK(count==1||count==2);boundary+=count==1;}
        AIVERSE_TEST_CHECK(boundary==4*n);
        ++regions;triangles+=expected.size();vertices+=mesh->vertices.size();
    }
    std::vector<PlanetSnowRegionRect> cover;
    for(int f=0;f<6;++f)for(int y=0;y<32;y+=16)for(int x=0;x<32;x+=16)cover.push_back({f,x,y,16,16});
    AIVERSE_TEST_CHECK(validPlanetSnowRegionCover(32,cover));auto bad=cover;bad.pop_back();AIVERSE_TEST_CHECK(!validPlanetSnowRegionCover(32,bad));
    bad=cover;bad.back()=bad.front();AIVERSE_TEST_CHECK(!validPlanetSnowRegionCover(32,bad));
    AIVERSE_TEST_CHECK(!validPlanetSnowRegionCover(33,cover));
    auto altered=makeCell(0,0,8,0);
    for(auto& v:altered.vertices)if(v.uRaw==one&&v.vRaw==0)++v.depthRaw;
    auto lookup=[&](int,int x,int y)->const PlanetSnowCellMesh*{return x==0&&y==0?&altered:nullptr;};
    AIVERSE_TEST_CHECK(!buildPlanetSnowRegionMesh(2,{0,0,0,2,2},coarse,lookup));
    altered=makeCell(0,0,8,0);altered.indices[0]=uint32_t(altered.vertices.size());
    AIVERSE_TEST_CHECK(!buildPlanetSnowRegionMesh(2,{0,0,0,2,2},coarse,lookup));
    std::map<Key,PlanetSnowCellMesh> dense;
    for(int x=0;x<5;++x)dense.emplace(Key{x,0},makeCell(x,0,128,0));
    auto many=[&](int,int x,int y)->const PlanetSnowCellMesh*{const auto it=dense.find({x,y});return it==dense.end()?nullptr:&it->second;};
    AIVERSE_TEST_CHECK(!buildPlanetSnowRegionMesh(16,{0,0,0,16,16},coarse,many));
    std::printf("Planet snow region PASS: %llu regions, %llu exact source triangles, %llu welded vertices\n",
        (unsigned long long)regions,(unsigned long long)triangles,(unsigned long long)vertices);
}
