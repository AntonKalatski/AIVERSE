#include "engine/spatial/MortonBatchWorkload.h"
#include <cstdlib>
#include <limits>
using namespace aiverse::spatial;
static void check(bool ok){if(!ok)std::abort();}
int main(){
    const float vp[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    GpuQueryParams q{};q.info={2,uint32_t(QueryMode::Frustum),6,0};
    q.planes={{{1,0,0,1},{-1,0,0,1},{0,1,0,1},{0,-1,0,1},{0,0,1,1},{0,0,-1,1}}};
    std::array<GpuBounds,2> bounds{{
        {{-.1f,-.1f,.2f,0},{.1f,.1f,.3f,0}},
        {{11.9f,-.1f,.2f,0},{12.1f,.1f,.3f,0}}}};
    MortonBatchWorkload a,b,c;
    check(classifyMortonBatchWorkload(bounds,q,vp,640,480,a));
    check(a.valid()&&a.count==2&&a.candidates==1&&a.footprint[1]==2);
    bounds[0].lo[0]+=.25f;bounds[0].hi[0]+=.25f;
    check(classifyMortonBatchWorkload(bounds,q,vp,640,480,b)&&a==b);
    bounds[1]=bounds[0];
    check(classifyMortonBatchWorkload(bounds,q,vp,640,480,c)&&c.candidates==2&&!(a==c));
    bounds[1].lo[2]=0;
    check(classifyMortonBatchWorkload(bounds,q,vp,640,480,b)&&b.footprint[4]==1);
    auto invalid=bounds;invalid[0].lo[0]=std::numeric_limits<float>::quiet_NaN();
    const auto untouched=b;
    check(!classifyMortonBatchWorkload(invalid,q,vp,640,480,b)&&b==untouched);
    check(!classifyMortonBatchWorkload(bounds,q,vp,0,480,b));
    MortonBatchCostBank bank;
    constexpr auto physical=SpatialMeasurement::PhysicalGpuCompleted;
    for(uint64_t f=1;f<=3;++f){
        auto* e=bank.prepare(a,f,true);check(e!=nullptr);
        check(e->policy.record(bank.timingKey(a),MortonCostRoute::Legacy,f,1,2,physical));
        check(e->policy.record(bank.timingKey(a),MortonCostRoute::Reuse,f,.8,1.3,physical));
    }
    auto* e=bank.prepare(a,4,false);check(e&&e->policy.prefer(MortonCostRoute::Reuse,true,true));
    e->nextSpatial=true;
    check(!bank.prepare(c,4,false));
    auto* other=bank.prepare(c,4,true);
    check(other&&!other->nextSpatial&&!other->policy.prefer(MortonCostRoute::Reuse,true,true));
    e=bank.prepare(a,5,false);check(e&&e->nextSpatial&&e->policy.prefer(MortonCostRoute::Reuse,true,true));
    e=bank.prepare(a,132,false);check(e&&!e->policy.prefer(MortonCostRoute::Reuse,true,true));
    for(uint32_t n=3;n<=9;++n){
        MortonBatchWorkload key{};key.count=n;key.candidates=n;key.footprint[0]=n;
        check(bank.prepare(key,133+n,true)!=nullptr);
    }
    check(!bank.find(c)&&bank.find(a));
    bank.reset();check(!bank.find(a));
    return 0;
}
