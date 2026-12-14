#include "engine/physis/PhysisSnowContactKernel.h"
#include "engine/world/TerraWeaveSnowTrackLattice.h"
#include "AlwaysCheck.h"
#include <cstdio>
#include <limits>
using namespace aiverse;
using namespace aiverse::physis;
using namespace aiverse::terraweave;
struct Rect {int64_t minX,minZ,maxX,maxZ;};
static uint64_t random64(uint64_t& r){r^=r<<13;r^=r>>7;r^=r<<17;return r;}
static bool covered(const std::vector<Rect>& rects,int64_t x,int64_t z){
    return std::any_of(rects.begin(),rects.end(),[&](const Rect& r){return x>=r.minX&&x<=r.maxX&&z>=r.minZ&&z<=r.maxZ;});
}
static SnowContactIndent second(uint32_t hz){
    SnowContactConfig c;c.tickRate=hz;
    SnowContactBulk bulk{2560000,2560000ull*65536,2560000ull*10000};
    const auto original=bulk.bulk,area=snowContactBinArea(bulk.area,c.subdivisions,0,0);
    SnowContactIndent t;
    uint64_t lost=0;
    for(uint32_t i=0;i<hz;++i)lost+=compactSnowContact(bulk,t,area,uint64_t(c.fullPa)*area/10,area,c);
    AIVERSE_TEST_CHECK(t.depthRaw==uint32_t(150*kQ16One/1000));
    AIVERSE_TEST_CHECK(original-bulk.bulk==lost&&lost==uint64_t(t.depthRaw)*area);
    const auto before=bulk.bulk;auto recovered=t;
    recoverSnowContactIndent(recovered,bulk,500,c);AIVERSE_TEST_CHECK(recovered.depthRaw==t.depthRaw-500&&bulk.bulk==before);
    recoverSnowContactIndent(recovered,bulk,100000,c);AIVERSE_TEST_CHECK(!recovered.depthRaw&&bulk.bulk==before);
    return t;
}
int main(){
    const auto a=second(20),b=second(60);AIVERSE_TEST_CHECK(a.depthRaw==b.depthRaw);
    SnowContactConfig c;c.tickRate=1;c.indentationMmPerSecond=10000;
    SnowContactBulk test{10000,10000ull*10000,10000ull*5000};
    SnowContactIndent weak,strong;auto copy=test;
    AIVERSE_TEST_CHECK(compactSnowContact(test,weak,100,100,100,c)==0&&!weak.depthRaw);
    AIVERSE_TEST_CHECK(compactSnowContact(test,strong,100,uint64_t(c.fullPa)*100/10,100,c)>0);
    AIVERSE_TEST_CHECK(test.bulk>=test.minimum&&test.bulk<copy.bulk&&strong.depthRaw<=snowContactMaxIndent(c));
    const uint64_t before=test.bulk;
    AIVERSE_TEST_CHECK(compactSnowContact(test,strong,0,1,1,c)==0&&test.bulk==before);
    uint64_t rng=0x9fe9471b2ull;
    for(int k=0;k<200;++k){
        const uint32_t n=2+uint32_t(random64(rng)%127);
        const uint64_t parent=uint64_t(n)*n+random64(rng)%1000000000ull;
        uint64_t sum=0;
        for(uint32_t y=0;y<n;++y)for(uint32_t x=0;x<n;++x){
            const auto v=snowContactBinArea(parent,n,x,y);
            AIVERSE_TEST_CHECK(v==parent/(uint64_t(n)*n)||v==parent/(uint64_t(n)*n)+1);sum+=v;
        }
        AIVERSE_TEST_CHECK(sum==parent);
    }
    SnowpackConfig snow;
    uint64_t compacted=0;
    for(int i=0;i<100000;++i){
        c.tickRate=1+uint32_t(random64(rng)%1000);
        c.subdivisions=2+uint32_t(random64(rng)%127);
        c.indentationMmPerSecond=1+uint32_t(random64(rng)%10000);
        c.maxIndentationMm=1+uint32_t(random64(rng)%2000);
        const uint64_t n2=uint64_t(c.subdivisions)*c.subdivisions;
        const uint64_t area=n2+random64(rng)%(snowMaxAreaCm2-n2);
        const auto swe=fromQ16(int64_t(1+random64(rng)%q16(snowpackMaxSWE)));
        AreaSnowColumn owner;AIVERSE_TEST_CHECK(makeAreaSnowColumn(area,{swe,snowDepthFor(swe,snow.freshDensityPermille)},snow,owner));
        const auto water=owner.water;
        SnowContactBulk bulk{area,owner.bulk,snowBulkAtDensity(water,snow.packedDensityPermille)};
        const auto u=uint32_t(random64(rng)%c.subdivisions);
        const auto v=uint32_t(random64(rng)%c.subdivisions);
        const auto bin=snowContactBinArea(area,c.subdivisions,u,v);
        const auto patch=1+random64(rng)%bin,force=random64(rng)%(snowContactMaxForceMilliN+1);
        SnowContactIndent track;track.depthRaw=uint32_t(random64(rng)%(snowContactMaxIndent(c)+1));
        recoverSnowContactIndent(track,bulk,uint32_t(random64(rng)%10000),c);
        const auto old=bulk.bulk;const auto depth=track.depthRaw;
        const auto loss=compactSnowContact(bulk,track,bin,force,patch,c);
        AIVERSE_TEST_CHECK(old-bulk.bulk==loss&&bulk.bulk>=bulk.minimum);
        AIVERSE_TEST_CHECK(loss==uint64_t(track.depthRaw-depth)*bin&&validSnowContactIndent(track,c));
        owner.bulk=bulk.bulk;AIVERSE_TEST_CHECK(owner.water==water&&validAreaSnowColumn(owner,snow));
        compacted+=loss!=0;
    }
    AIVERSE_TEST_CHECK(compacted>0);
    SnowTrackLattice lattice;lattice.subdivisions=32;
    lattice.depressions[{-1,0}]=20;lattice.depressions[{0,0}]=10;
    AIVERSE_TEST_CHECK(lattice.offsetCm(50,-25,25,16)==30);
    AIVERSE_TEST_CHECK(lattice.offsetCm(50,25,25,16)==40);
    AIVERSE_TEST_CHECK(lattice.offsetCm(50,0,25,16)==35);
    AIVERSE_TEST_CHECK(lattice.offsetCm(0,-25,25,16)==0);
    uint64_t changed=0;
    for(int k=0;k<200;++k){
        SnowTrackLattice old;old.subdivisions=2+uint32_t(random64(rng)%126);
        const int32_t metres=1+int32_t(random64(rng)%64);
        for(int i=0;i<60;++i)old.depressions[{int64_t(random64(rng)%31)-15,int64_t(random64(rng)%31)-15}]=uint16_t(random64(rng)%201);
        old.meanCorrections[{-1,0}]=7;auto next=old;
        for(int i=0;i<15;++i){const SnowTrackLattice::Key key{int64_t(random64(rng)%31)-15,int64_t(random64(rng)%31)-15};
            if(i%2)next.depressions.erase(key);else next.depressions[key]=uint16_t(random64(rng)%201);}
        next.meanCorrections[{-1,0}]=uint16_t(random64(rng)%10);
        std::vector<Rect> dirty;AIVERSE_TEST_CHECK(appendSnowTrackDirty(old,next,metres,dirty));
        const int64_t extent=int64_t(metres)*100*18/old.subdivisions+100;
        for(int i=0;i<2000;++i){
            const int64_t x=int64_t(random64(rng)%uint64_t(2*extent))-extent;
            const int64_t z=int64_t(random64(rng)%uint64_t(2*extent))-extent;
            const auto v=old.offsetCm(150,x,z,metres),w=next.offsetCm(150,x,z,metres);
            AIVERSE_TEST_CHECK(v>=0&&w>=0);
            if(v!=w){AIVERSE_TEST_CHECK(covered(dirty,x,z));++changed;}
        }
    }
    AIVERSE_TEST_CHECK(changed>0);
    SnowTrackLattice extreme;extreme.subdivisions=1024;
    extreme.depressions[{std::numeric_limits<int64_t>::min(),std::numeric_limits<int64_t>::max()}]=20;
    auto empty=extreme;empty.depressions.clear();std::vector<Rect> dirty;
    AIVERSE_TEST_CHECK(appendSnowTrackDirty(extreme,empty,std::numeric_limits<int32_t>::max(),dirty));
    AIVERSE_TEST_CHECK(extreme.offsetCm(10,std::numeric_limits<int64_t>::min(),0,1)==10);
    std::printf("Snow contacts PASS: 20/60 Hz indentation=%u raw; 100000 bounded bulk updates (%llu compacted), unchanged SWE; 400000 relief samples (%llu changed covered)\n",a.depthRaw,(unsigned long long)compacted,(unsigned long long)changed);
}
