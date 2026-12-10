#include "engine/spatial/MortonMeasuredRoute.h"
#include <cstdlib>
#include <limits>
using namespace aiverse::spatial;
static void check(bool v){if(!v)std::abort();}
int main(){
    MortonMeasuredRoute policy;
    constexpr auto physical=SpatialMeasurement::PhysicalGpuCompleted;
    const MortonTimingKey key{1,1,128};
    check(policy.prepare(key,1));
    check(!policy.record(key,MortonCostRoute::Reuse,1,1,1,SpatialMeasurement::SoftwareGpu));
    check(!policy.record(key,MortonCostRoute::Reuse,1,1,1,SpatialMeasurement::CpuWall));
    check(policy.estimate(MortonCostRoute::Reuse).samples==0);
    check(!policy.prefer(MortonCostRoute::Reuse,true,true));
    for(uint64_t f=1;f<=3;++f){
        check(policy.prepare(key,f));
        check(policy.record(key,MortonCostRoute::Legacy,f,1,2,physical));
        check(policy.record(key,MortonCostRoute::Reuse,f,0.8,1.3,physical));
        check(policy.record(key,MortonCostRoute::Rebuild,f,2,3,physical));
    }
    check(policy.prefer(MortonCostRoute::Reuse,true,true));
    check(!policy.prefer(MortonCostRoute::Reuse,false,true));
    check(!policy.prefer(MortonCostRoute::Reuse,true,false));
    check(!policy.prefer(MortonCostRoute::Rebuild,true,true));
    check(!policy.prefer(MortonCostRoute::DirtyRefit,true,true));
    check(!policy.record(key,MortonCostRoute::Reuse,3,0.1,0.1,physical));
    check(!policy.record(key,MortonCostRoute::Reuse,4,0.1,0.1,physical));
    check(!policy.record(key,MortonCostRoute::Reuse,2,0.1,0.1,physical));
    check(policy.prepare(key,4));
    check(!policy.record(key,MortonCostRoute::Reuse,4,0.1,std::numeric_limits<double>::quiet_NaN(),physical));
    check(!policy.record(key,MortonCostRoute::Reuse,4,0.1,0,physical));
    check(policy.prepare(key,132));
    check(!policy.prefer(MortonCostRoute::Reuse,true,true));
    check(policy.prepare({1,2,128},133));
    check(policy.estimate(MortonCostRoute::Legacy).samples==0);
    check(!policy.record(key,MortonCostRoute::Legacy,133,1,2,physical));
    return 0;
}
