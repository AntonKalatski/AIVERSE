// SPATIUM stage 48: points on a sphere (SphereIndex cap and k-nearest queries) against brute force, and the
// cube-sphere cell neighbourhood moved from Surface. Standalone (engine/spatial + engine/core).
#include "engine/spatial/SphereIndex.h"
#include <cmath>
#include <numbers>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

using namespace aiverse::spatial;
using aiverse::Real;

static int failures=0;
#define CHECK(cond) do{if(!(cond)){++failures;std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);if(failures>20)std::exit(1);}}while(0)

static std::array<int32_t,3> randomDir(std::mt19937& r){
    std::normal_distribution<double> g;
    while(true){
        const double x=g(r),y=g(r),z=g(r),l=std::sqrt(x*x+y*y+z*z);
        if(l<1e-6)continue;
        return {int32_t(std::lround(x/l*65536)),int32_t(std::lround(y/l*65536)),int32_t(std::lround(z/l*65536))};
    }
}

static void testIndex(int faceSize,uint32_t n,uint32_t seed){
    std::mt19937 r(seed);
    std::vector<SpherePoint> pts(n);
    for(uint32_t i=0;i<n;++i)pts[i]={i*5+3,randomDir(r)};
    // clusters and exact duplicates of directions
    for(uint32_t i=0;i+1<n&&i<n/10;++i)pts[i+1].dir=pts[i].dir;
    // cube corners and seam directions
    if(n>8){pts[n-1].dir={37837,37837,37837};pts[n-2].dir={65536,0,0};pts[n-3].dir={46341,-46341,0};}
    SphereIndex index(faceSize);index.build(pts);
    CHECK(index.size()==n);
    std::vector<uint32_t> got,want;
    std::vector<std::pair<int64_t,uint32_t>> kn,kw;
    std::uniform_int_distribution<int> turnsDist(0,32768);
    for(int q=0;q<300;++q){
        auto qd=randomDir(r);
        if(q%7==0)qd=pts[size_t(r()%n)].dir;
        if(q==1)qd={37837,37837,37837};
        const int64_t chord=q%5==0?int64_t(r()%2000):sphereChordForTurns(aiverse::fromQ16(turnsDist(r)));
        index.cap(qd,chord,got);
        want.clear();for(auto& p:pts)if(sphereChordSquared(p.dir,qd)<=chord*chord)want.push_back(p.id);
        std::sort(want.begin(),want.end());
        CHECK(got==want);
        const std::size_t k=size_t(1+q%40);
        index.nearest(qd,k,kn);
        kw.clear();for(auto& p:pts)kw.push_back({sphereChordSquared(p.dir,qd),p.id});
        std::sort(kw.begin(),kw.end());if(kw.size()>k)kw.resize(k);
        CHECK(kn==kw);
    }
    index.cap({0,0,0},1000,got);CHECK(got.empty());
}

static void testChord(){
    // chord bound never below the true chord for the angle
    for(int t=0;t<=32768;t+=97){
        const double angle=t/65536.0*2*std::numbers::pi,exact=2*std::sin(angle/2)*65536;
        CHECK(double(sphereChordForTurns(aiverse::fromQ16(t)))>=exact);
        CHECK(double(sphereChordForTurns(aiverse::fromQ16(t)))<=exact+24);
    }
}

static void testCellsAround(){
    CubeSphere cs(6);
    std::vector<int32_t> out;
    cubeSphereCellsAround(cs,0,6,10,out);CHECK(out.size()==size_t(cs.cellCount())&&out.front()==10);
    for(int c=0;c<cs.cellCount();++c){
        cubeSphereCellsAround(cs,c,1,0,out);
        CHECK(std::is_sorted(out.begin(),out.end()));
        CHECK(std::adjacent_find(out.begin(),out.end())==out.end());
        CHECK(std::find(out.begin(),out.end(),c)!=out.end());
        int nb[8];const int n=cs.neighbors8(c,nb);
        for(int k=0;k<n;++k)CHECK(std::find(out.begin(),out.end(),nb[k])!=out.end());
    }
}

int main(){
    testChord();
    testCellsAround();
    testIndex(1,50,1);
    testIndex(4,2000,2);
    testIndex(16,20000,3);
    testIndex(8,300,4);
    if(failures){std::fprintf(stderr,"spatium_structures48: %d failures\n",failures);return 1;}
    std::printf("spatium_structures48: sphere caps and k-nearest equal brute force\n");
    return 0;
}
