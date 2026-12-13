// Standalone deterministic numerical oracle; no ECS/runtime link required.
#include "engine/physis/PhysisSnowpack.h"
#include "AlwaysCheck.h"
#include <cstdio>
#include <array>
using namespace aiverse;
using namespace aiverse::physis;
static SnowColumn hour(unsigned hz) {
    SnowpackConfig c; c.tickRate=hz; c.compactMmPerHour=c.driftMmPerHour=0;
    SnowColumn a; SnowpackLayer l;
    AIVERSE_TEST_CHECK(validSnowpackConfig(c));
    for(unsigned t=0;t<3600u*hz;++t){
        auto old=a.swe;
        (void)advanceSnowColumn(a,l,{1_fx,Real::fromInt(-5),{}},c);
        AIVERSE_TEST_CHECK(a.swe==old+l.snowfallAccepted-l.meltedSWE);
        AIVERSE_TEST_CHECK(validSnowLayer(a.swe,l,c));
    }
    AIVERSE_TEST_CHECK(q16(a.swe)==8*kQ16One/1000);
    AIVERSE_TEST_CHECK(l.snowfallCarry==int64_t(8*kQ16One%1000)*3600*hz);
    return a;
}
int main(){
    auto a=hour(20), b=hour(60); AIVERSE_TEST_CHECK(a==b);
    SnowpackConfig c; c.tickRate=1;c.snowfallMmPerHour=0;c.compactMmPerHour=100000;c.meltMmPerHourPerC=100000;c.driftMmPerHour=0;
    SnowColumn p{Real::fromRatio(1,10),{}}; p.depth=snowDepthFor(p.swe,c.freshDensityPermille);
    SnowpackLayer l;l.depth=p.depth;auto prior=p;
    for(int t=0;t<10;++t)(void)advanceSnowColumn(p,l,{{},Real::fromInt(-5),{}},c);
    AIVERSE_TEST_CHECK(p.swe==prior.swe && p.depth<prior.depth);
    auto mass=p.swe;(void)advanceSnowColumn(p,l,{{},80_fx,{}},c);
    AIVERSE_TEST_CHECK(p.swe==Real{}&&p.depth==Real{}&&l.meltedSWE==mass);
    c.snowfallMmPerHour=c.driftMmPerHour=100000;c.compactMmPerHour=2500;c.meltMmPerHourPerC=8000;
    std::array<SnowColumn,32> cols{};std::array<SnowpackLayer,32> ls{};
    cols[0]={snowpackMaxSWE,snowDepthFor(snowpackMaxSWE,c.freshDensityPermille)};ls[0].depth=cols[0].depth;
    uint32_t rng=42;auto random=[&](){rng=rng*1664525u+1013904223u;return rng;};
    uint64_t rejected=0,moved=0;
    for(int t=0;t<5000;++t){
        Real before{},accepted{},melted{},after{};
        std::array<Real,32> request{};
        for(size_t i=0;i<cols.size();++i){
            before+=cols[i].swe;
            const Real temp=Real::fromInt(int(random()%25)-15);
            request[i]=advanceSnowColumn(cols[i],ls[i],{Real::fromRatio(random()%1001,1000),temp,Real::fromInt(random()%30)},c);
            accepted+=ls[i].snowfallAccepted;melted+=ls[i].meltedSWE;rejected+=uint64_t(q16(ls[i].snowfallRejected));
            AIVERSE_TEST_CHECK(validSnowLayer(cols[i].swe,ls[i],c));
        }
        auto frozen=cols;
        for(size_t i=0;i<cols.size();++i){
            auto j=(i+1)%cols.size();auto f=planSnowTransfer(frozen[i],cols[j],request[i]);
            AIVERSE_TEST_CHECK(f.swe>=Real{}&&f.swe<=frozen[i].swe&&f.depth>=Real{}&&f.depth<=frozen[i].depth);
            moved+=uint64_t(q16(f.swe));applySnowTransfer(cols[i],cols[j],f);
        }
        for(size_t i=0;i<cols.size();++i){normalizeSnowDepth(cols[i],c);ls[i].depth=cols[i].depth;after+=cols[i].swe;AIVERSE_TEST_CHECK(validSnowLayer(cols[i].swe,ls[i],c));}
        AIVERSE_TEST_CHECK(after==before+accepted-melted);
    }
    AIVERSE_TEST_CHECK(moved>0&&rejected>0);
    std::printf("Snow column PASS: 20/60 Hz hour equality, SWE raw=%lld depth raw=%lld; 160000 randomized columns, exact conservation; drift=%llu rejected=%llu\n",(long long)q16(a.swe),(long long)q16(a.depth),(unsigned long long)moved,(unsigned long long)rejected);
}
