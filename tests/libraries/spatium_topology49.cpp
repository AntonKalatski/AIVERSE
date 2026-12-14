// SPATIUM stage 49: spherical cell topology (CubeSphereTopology and GeodesicSphere) against brute force.
// Standalone (engine/spatial + engine/core).
#include "engine/spatial/SphereTopology.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <cstdio>
#include <cstdlib>
#include <random>

using namespace aiverse::spatial;
using aiverse::Real;
using aiverse::Vec3;

static int failures=0;
#define CHECK(cond) do{if(!(cond)){++failures;std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);if(failures>20)std::exit(1);}}while(0)

static Vec3 randomVec(std::mt19937& r,int q,const SphereCellTopology& t){
    std::normal_distribution<double> nd;
    if(q%3==0){
        const auto c=t.cellCentre(int(r()%uint32_t(t.cellCount())));
        auto j=[&](int32_t v){return aiverse::fromQ16(int64_t(v)+int64_t(r()%200)-100);};
        return {j(c[0]),j(c[1]),j(c[2])};
    }
    const double s=q%3==1?1e6:3e12;   // also directions far above 2^24 (exercise the exact reduction)
    return {aiverse::fromQ16(std::llround(nd(r)*s)),aiverse::fromQ16(std::llround(nd(r)*s)),aiverse::fromQ16(std::llround(nd(r)*s))};
}

// The baked table (centres cached once) equals the topology's own neighbours and stepChord for every step.
static void checkSteps(const SphereCellTopology& t){
    const SphereSteps steps=bakeSphereSteps(t);
    CHECK(steps.first.size()==size_t(t.cellCount())+1&&steps.to.size()==steps.first.back()&&steps.cost.size()==steps.to.size());
    for(int c=0;c<t.cellCount();++c){
        int nb[8];const int k=t.neighbors(c,nb);
        CHECK(int(steps.first[size_t(c)+1]-steps.first[size_t(c)])==k);
        for(int i=0;i<k;++i){
            const uint32_t j=steps.first[size_t(c)]+uint32_t(i);
            CHECK(steps.to[j]==uint32_t(nb[i]));CHECK(int64_t(steps.cost[j])==t.stepChord(c,nb[i]));
        }
    }
}
// The isqrt fast path (double estimate + exact correction) equals the bit-by-bit reference.
static uint64_t isqrtReference(ExactU128 v){
    uint64_t r=0;
    for(int bit=63;bit>=0;--bit){const uint64_t c=r|(uint64_t(1)<<bit);if(exactMul64(c,c)<=v)r=c;}
    return r;
}
static void testIsqrt(){
    std::mt19937_64 r{49};
    for(int q=0;q<200000;++q){
        const uint64_t v=q%4==0?r()>>12:q%4==1?r()>>(r()%64):q%4==2?[&]{const uint64_t a=(r()>>38);return a*a+uint64_t(int(r()%3)-1);}():(uint64_t(1)<<52)-1-(r()%1000);
        CHECK(sphereIsqrtU128({0,v})==isqrtReference({0,v}));
    }
    for(uint64_t v:{uint64_t(0),uint64_t(1),uint64_t(2),uint64_t(3),uint64_t(4),(uint64_t(1)<<52)-1,uint64_t(1)<<52,~uint64_t(0)})
        CHECK(sphereIsqrtU128({0,v})==isqrtReference({0,v}));
}

static void testGeodesic(int n,int queries){
    GeodesicSphere g(n);
    CHECK(g.cellCount()==10*n*n+2);
    int five=0;
    for(int c=0;c<g.cellCount();++c){
        int nb[8];const int k=g.neighbors(c,nb);
        CHECK(k==5||k==6);five+=k==5;
        for(int i=0;i<k;++i){
            CHECK(nb[i]!=c);if(i)CHECK(nb[i-1]<nb[i]);
            int back[8];const int kb=g.neighbors(nb[i],back);
            CHECK(std::find(back,back+kb,c)!=back+kb);
            CHECK(g.stepChord(c,nb[i])>0);
        }
        CHECK(g.cellArea(c)>0);
        CHECK(g.cellFromDir({aiverse::fromQ16(g.cellCentre(c)[0]),aiverse::fromQ16(g.cellCentre(c)[1]),aiverse::fromQ16(g.cellCentre(c)[2])})==c);
    }
    CHECK(five==12);
    long double area=0;for(int c=0;c<g.cellCount();++c)area+=g.cellArea(c);
    const double frac=double(area/4294967296.0L/(4*std::numbers::pi));
    CHECK(frac<=1.0001);if(n>=8)CHECK(frac>0.99);
    std::mt19937 r{uint32_t(n*7919)};
    for(int q=0;q<queries;++q){
        const Vec3 d=randomVec(r,q,g);
        const auto rd=GeodesicSphere::reduceDir(d);
        int best=0;int64_t bd=INT64_MIN;
        for(int c=0;c<g.cellCount();++c){const auto p=g.cellCentre(c);const int64_t s=p[0]*rd[0]+p[1]*rd[1]+p[2]*rd[2];if(s>bd){bd=s;best=c;}}
        CHECK(g.cellFromDir(d)==best);
    }
    checkSteps(g);
}

static void testCube(int faceSize){
    CubeSphereTopology t(faceSize);CubeSphere cs(faceSize);
    CHECK(t.cellCount()==6*faceSize*faceSize);
    long double area=0;
    for(int c=0;c<t.cellCount();++c){
        int nb[8];const int k=t.neighbors(c,nb);
        int want[8];const int kw=cs.neighbors8(c,want);
        CHECK(k==kw);
        area+=t.cellArea(c);
        CHECK(t.cellFromDir(cs.cellCenterDir(c))==c);
    }
    const double frac=double(area/4294967296.0L/(4*std::numbers::pi));
    CHECK(frac<=1.0001);if(faceSize>=8)CHECK(frac>0.99);
    if(faceSize<=16)checkSteps(t);
    std::mt19937 r{uint32_t(faceSize)};
    for(int q=0;q<2000;++q){const Vec3 d=randomVec(r,q,t);if(q16(d.x)|q16(d.y)|q16(d.z))CHECK(t.cellFromDir(d)==cs.cellFromDir(d));}
}

int main(){
    testIsqrt();
    for(int n:{1,2,3,4,5,8,13,16,40})testGeodesic(n,n>=40?3000:8000);
    for(int f:{1,2,4,16})testCube(f);
    if(failures){std::fprintf(stderr,"%d failures\n",failures);return 1;}
    std::puts("spatium_topology49: geodesic and cube-sphere topologies match brute force");
    return 0;
}
