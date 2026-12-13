// Standalone unequal-area numerical oracle; no ECS or runtime link.
#include "engine/physis/PhysisAreaSnowpack.h"
#include <array>
#include "AlwaysCheck.h"
#include <cstdio>
using namespace aiverse;
using namespace aiverse::physis;
static uint64_t random64(uint64_t& state){
    state^=state<<13;state^=state>>7;state^=state<<17;return state;
}
static void proportions(){
    const uint64_t m=std::numeric_limits<uint64_t>::max();
    AIVERSE_TEST_CHECK(snowVolumeProportion(m,m-1,m)==m-1);
    AIVERSE_TEST_CHECK(snowVolumeProportion(m,1,2)==m/2);
    AIVERSE_TEST_CHECK(snowVolumeProportion(m-2,m-4,m-3)==m-4);
    AIVERSE_TEST_CHECK(snowVolumeProportion(m,m,m)==m);
    AIVERSE_TEST_CHECK(snowVolumeProportion(m,0,m)==0);
#if defined(__SIZEOF_INT128__)
    __extension__ typedef unsigned __int128 U128;
    uint64_t rng=0x75ee99251ull;
    for(int i=0;i<100000;++i){
        const uint64_t a=random64(rng),d=random64(rng)|uint64_t(1);
        const auto b=random64(rng)%d;
        AIVERSE_TEST_CHECK(snowVolumeProportion(a,b,d)==uint64_t(U128(a)*b/d));
    }
#endif
}
static AreaSnowColumn hour(uint32_t hz){
    SnowpackConfig c;c.tickRate=hz;c.compactMmPerHour=c.driftMmPerHour=0;
    AreaSnowColumn a;AIVERSE_TEST_CHECK(makeAreaSnowColumn(1234567,{},c,a));
    for(uint32_t i=0;i<3600u*hz;++i){
        const auto before=a.water;
        (void)advanceAreaSnowColumn(a,{1_fx,Real::fromInt(-5),{}},c);
        AIVERSE_TEST_CHECK(a.water==before+a.accepted-a.melted&&validAreaSnowColumn(a,c));
    }
    AIVERSE_TEST_CHECK(a.water==a.areaCm2*uint64_t(8*kQ16One/1000));
    return a;
}
int main(){
    proportions();
    auto a=hour(20),b=hour(60);AIVERSE_TEST_CHECK(a.water==b.water&&a.bulk==b.bulk);
    SnowpackConfig c;c.tickRate=1;c.snowfallMmPerHour=0;c.meltMmPerHourPerC=100000;
    c.compactMmPerHour=100000;c.driftMmPerHour=0;
    AreaSnowColumn donor,receiver;
    const auto swe=Real::fromRatio(1,10);
    AIVERSE_TEST_CHECK(makeAreaSnowColumn(19,{swe,snowDepthFor(swe,c.freshDensityPermille)},c,donor));
    AIVERSE_TEST_CHECK(makeAreaSnowColumn(101,{},c,receiver));
    const auto before=donor.water;
    auto transfer=planAreaSnowTransfer(donor,receiver,1);
    AIVERSE_TEST_CHECK(transfer.water==1);applyAreaSnowTransfer(donor,receiver,transfer);
    normalizeAreaSnowBulk(donor,c);normalizeAreaSnowBulk(receiver,c);
    AIVERSE_TEST_CHECK(donor.water+receiver.water==before&&receiver.water==1);
    AIVERSE_TEST_CHECK(q16(areaSnowDepth(receiver.water,receiver.areaCm2))==1);
    (void)advanceAreaSnowColumn(receiver,{{},80_fx,{}},c);
    AIVERSE_TEST_CHECK(!receiver.water&&!receiver.bulk&&receiver.melted==1);
    const auto old=donor;
    (void)advanceAreaSnowColumn(donor,{{},Real::fromInt(-5),{}},c);
    AIVERSE_TEST_CHECK(donor.water==old.water&&donor.bulk<old.bulk);
    c.snowfallMmPerHour=c.driftMmPerHour=100000;c.compactMmPerHour=2500;c.meltMmPerHourPerC=8000;
    std::array<AreaSnowColumn,32> cols{};
    uint64_t rng=0x123456789abull;
    for(size_t i=0;i<cols.size();++i){
        const uint64_t area=i==0?snowMaxAreaCm2:1+random64(rng)%10000000000ull;
        const Real initial=i==0?snowpackMaxSWE:Real{};
        AIVERSE_TEST_CHECK(makeAreaSnowColumn(area,{initial,snowDepthFor(initial,c.freshDensityPermille)},c,cols[i]));
    }
    uint64_t moved=0,rejected=0;bool fractional=false;
    for(int t=0;t<5000;++t){
        uint64_t beforeTick=0,accepted=0,melted=0,after=0;
        std::array<uint64_t,32> requests{};
        for(size_t i=0;i<cols.size();++i){
            auto& col=cols[i];beforeTick+=col.water;
            const auto temp=Real::fromInt(int(random64(rng)%25)-15);
            requests[i]=advanceAreaSnowColumn(col,{Real::fromRatio(random64(rng)%1001,1000),temp,Real::fromInt(random64(rng)%30)},c);
            accepted+=col.accepted;melted+=col.melted;rejected+=col.rejected;
            AIVERSE_TEST_CHECK(validAreaSnowColumn(col,c));
        }
        auto frozen=cols;
        for(size_t i=0;i<cols.size();++i){
            const auto j=(i+1)%cols.size();
            const auto f=planAreaSnowTransfer(frozen[i],cols[j],requests[i]);
            AIVERSE_TEST_CHECK(f.water<=frozen[i].water&&f.bulk<=frozen[i].bulk);
            fractional|=f.water%cols[j].areaCm2!=0;
            moved+=f.water;applyAreaSnowTransfer(cols[i],cols[j],f);
        }
        for(auto& col:cols){normalizeAreaSnowBulk(col,c);after+=col.water;AIVERSE_TEST_CHECK(validAreaSnowColumn(col,c));}
        AIVERSE_TEST_CHECK(after==beforeTick+accepted-melted);
    }
    AIVERSE_TEST_CHECK(moved&&rejected&&fractional);
    std::printf("Unequal snow volume PASS: 20/60 Hz hour parity, water=%llu bulk=%llu; 160000 randomized columns, exact volume conservation; sub-quantum melt; portable proportion\n",(unsigned long long)a.water,(unsigned long long)a.bulk);
}
