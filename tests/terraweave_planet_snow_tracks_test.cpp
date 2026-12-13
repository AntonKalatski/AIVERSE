#include "engine/world/TerraWeavePlanetSnowTrackLattice.h"
#include "AlwaysCheck.h"
#include <cstdio>
#include <random>
#include <set>
using namespace aiverse::terraweave;
// Same basis as spatial::kSphereFaces. Native contact fixture exercises the
// actual engine basis; this standalone oracle does not require the engine.
static constexpr PlanetTrackBasis basis{{
    {{1,0,0},{0,0,-1},{0,-1,0}},{{-1,0,0},{0,0,1},{0,-1,0}},
    {{0,1,0},{1,0,0},{0,0,1}},{{0,-1,0},{1,0,0},{0,0,-1}},
    {{0,0,1},{1,0,0},{0,-1,0}},{{0,0,-1},{-1,0,0},{0,-1,0}}
}};
static int64_t dot(const std::array<int64_t,3>& p,const PlanetTrackAxis& a){
    return p[0]*a[0]+p[1]*a[1]+p[2]*a[2];
}
int main(){
    PlanetTrackChart chart(basis);AIVERSE_TEST_CHECK(chart.valid());
    auto bad=basis;bad[1]=bad[0];AIVERSE_TEST_CHECK(!PlanetTrackChart(bad).valid());
    std::mt19937 rng(45672);uint64_t seam=0,nodes=0,centres=0,plans=0;
    for(int n:{1,2,3,7,16})for(uint32_t s:{2u,4u,8u,16u}){
        const int side=n*int(s);const int64_t extent=int64_t(n)*planetTrackOne;
        PlanetTrackValues values;
        for(int k=0;k<300;++k){const PlanetTrackKey key{int(rng()%6),int(rng()%side),int(rng()%side)};values[key]=1+rng()%16000;}
        for(const auto& [key,value]:values){
            AIVERSE_TEST_CHECK(chart.sample(values,n,s,key.face,(2*int64_t(key.x)+1)*planetTrackOne/(2*s),(2*int64_t(key.y)+1)*planetTrackOne/(2*s))==value);++centres;
        }
        for(int f=0;f<6;++f)for(int edge=0;edge<4;++edge)for(int k=0;k<150;++k){
            const int64_t t=k==0?0:k==1?extent:int64_t(rng()%(extent+1));
            const int64_t a=edge==0?0:edge==1?extent:t,b=edge==2?0:edge==3?extent:t;
            std::array<int64_t,3> p{};for(size_t d=0;d<3;++d)p[d]=basis[f].n[d]*extent+basis[f].u[d]*(2*a-extent)+basis[f].v[d]*(2*b-extent);
            const auto expected=chart.sample(values,n,s,f,a,b);int aliases=0;
            for(int g=0;g<6;++g)if(dot(p,basis[g].n)==extent){
                AIVERSE_TEST_CHECK(chart.sample(values,n,s,g,(dot(p,basis[g].u)+extent)/2,(dot(p,basis[g].v)+extent)/2)==expected);++aliases;++seam;
            }
            AIVERSE_TEST_CHECK(aliases==(k<2?3:2)||((t==0||t==extent)&&aliases==3));
        }
        for(int f=0;f<6;++f)for(int j=0;j<=2*side;++j)for(int i=0;i<=2*side;++i){
            if((i>0&&i<2*side)&&(j>0&&j<2*side))continue;
            std::set<PlanetTrackKey> keys;AIVERSE_TEST_CHECK(chart.incident(side,f,i,j,[&](PlanetTrackKey key){AIVERSE_TEST_CHECK(keys.insert(key).second);}));
            const bool corner=(i==0||i==2*side)&&(j==0||j==2*side);
            AIVERSE_TEST_CHECK(keys.size()==size_t(corner?3:((i+j)%2?2:4)));++nodes;
        }
        const auto marked=chart.plan(n,s,values,{});AIVERSE_TEST_CHECK(marked);++plans;
        for(const auto& [key,value]:values){(void)value;AIVERSE_TEST_CHECK(marked->contains({key.face,key.x/int(s),key.y/int(s)}));}
        for(const auto& [key,flags]:*marked){
            const int i[4]={2*key.x,2*key.x+2,2*key.x+1,2*key.x+1},j[4]={2*key.y+1,2*key.y+1,2*key.y,2*key.y+2};
            for(int e=0;e<4;++e)chart.incident(n,key.face,i[e],j[e],[&](PlanetTrackKey other){
                if(other==key)return;
                const auto it=marked->find(other);AIVERSE_TEST_CHECK(flags[e]==(it!=marked->end()));
                if(it!=marked->end()){
                    bool back=false;const int x=2*other.x,y=2*other.y;
                    const int u[4]={x,x+2,x+1,x+1},v[4]={y+1,y+1,y,y+2};
                    for(int d=0;d<4;++d)chart.incident(n,other.face,u[d],v[d],[&](PlanetTrackKey k){if(k==key){AIVERSE_TEST_CHECK(it->second[d]);back=true;}});
                    AIVERSE_TEST_CHECK(back);
                }
            });
        }
    }
    PlanetTrackValues corner{{{0,0,0},12000}};
    AIVERSE_TEST_CHECK(chart.node(corner,8,0,0,0)==4000); // three physical bins
    AIVERSE_TEST_CHECK(chart.node(corner,8,0,0,1)==6000); // two physical bins
    AIVERSE_TEST_CHECK(chart.plan(4,2,corner,{})->size()==3);
    AIVERSE_TEST_CHECK(!chart.plan(4,2,corner,{},2));
    AIVERSE_TEST_CHECK(chart.plan(4,2,{},{{{0,1,1},10}})->size()==9); // broad mean halo
    AIVERSE_TEST_CHECK(!chart.plan(4,2,{{{6,0,0},1}},{}));
    AIVERSE_TEST_CHECK(!chart.plan(4,2,{{{0,0,0},0}},{}));
    AIVERSE_TEST_CHECK(!chart.plan(planetTrackMaxSide,1024,corner,{}));
    AIVERSE_TEST_CHECK(chart.plan(4,2,{},{})->empty());
    AIVERSE_TEST_CHECK(chart.sample(corner,4,2,0,-1,0)==0);
    AIVERSE_TEST_CHECK(chart.sample(corner,4,2,0,0,4*planetTrackOne+1)==0);
    std::printf("Planet snow tracks PASS: %llu seam aliases, %llu boundary nodes, %llu exact centres, %llu refinement plans\n",(unsigned long long)seam,(unsigned long long)nodes,(unsigned long long)centres,(unsigned long long)plans);
}
