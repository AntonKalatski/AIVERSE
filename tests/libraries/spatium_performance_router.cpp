#include "engine/spatial/SpatialPerformanceRouter.h"
#include <cstdlib>
#include <iostream>
#include <limits>
using namespace aiverse::spatial;

static void check(bool ok){if(!ok){std::cerr<<"SPATIUM router failure\n";std::exit(1);}}
int main(){
    using B=SpatialBackend;
    using R=SpatialRouteReason;
    SpatialWorkload w{1,2,100000,100,16,SpatialSemantics::FloatAabb,
                      SpatialResidency::Cpu,SpatialResidency::Gpu,false};
    std::array candidates{
        SpatialCandidate{B::CpuPresentationFlat,true,true,true,100,100,100},
        SpatialCandidate{B::GpuFlat,true,true,true,100,200,100},
        SpatialCandidate{B::GpuCompact,true,true,true,100,300,100},
        SpatialCandidate{B::CpuBvh8,true,true,true,100,0,100}};
    SpatialRoutePolicy p{};
    p.fallback=B::CpuPresentationFlat;p.maxCpuBytes=1000;p.maxGpuBytes=1000;p.maxWork=1000;
    p.allowGpu=true;
    SpatialCalibration c;
    auto choose=[&](B current=B::CpuPresentationFlat,uint64_t now=100,uint64_t last=1){
        return chooseSpatialRoute(w,candidates,c,p,current,now,last);
    };
    check(choose().backend==B::CpuPresentationFlat&&choose().reason==R::Uncalibrated);
    check(!c.record(w,B::GpuFlat,SpatialMeasurement::SoftwareGpu,{0,0,1},1));
    check(!c.record(w,B::GpuFlat,SpatialMeasurement::CpuWall,{0,0,1},1));
    check(!c.record(w,B::CpuBvh8,SpatialMeasurement::CpuWall,{0,0,1},1));
    check(!c.record(w,B::CpuPresentationFlat,SpatialMeasurement::CpuWall,{0,0,0},1));
    check(!c.record(w,B::CpuPresentationFlat,SpatialMeasurement::CpuWall,
        {0,0,std::numeric_limits<double>::quiet_NaN()},1));
    for(uint64_t t=10;t<=12;++t){
        check(c.record(w,B::CpuPresentationFlat,SpatialMeasurement::CpuWall,{0,10,80,5,5,0,0},t));
        check(c.record(w,B::GpuFlat,SpatialMeasurement::PhysicalGpuCompleted,{0,5,10,5,5,5,60},t));
        check(c.record(w,B::GpuCompact,SpatialMeasurement::PhysicalGpuCompleted,{0,2,5,2,1,0,6000},t));
    }
    check(!c.record(w,B::GpuFlat,SpatialMeasurement::PhysicalGpuCompleted,{0,0,1},12));
    auto d=choose();
    check(d.backend==B::GpuFlat&&d.reason==R::MeasuredSwitch&&d.estimatedUs==31);
    check(choose(B::CpuPresentationFlat,100,95).reason==R::Dwell);
    p.minImprovement=.8;check(choose().reason==R::Hysteresis);p.minImprovement=.15;
    p.allowGpu=false;check(choose().backend==B::CpuPresentationFlat);p.allowGpu=true;
    candidates[1].parityCertified=false;check(choose().backend==B::CpuPresentationFlat);
    candidates[1].parityCertified=true;
    p.maxGpuBytes=199;check(choose().backend==B::CpuPresentationFlat);p.maxGpuBytes=1000;
    p.maxWork=99;check(!choose().valid());p.maxWork=1000;
    candidates[1].transferSupported=false;check(choose().backend==B::CpuPresentationFlat);
    candidates[1].transferSupported=true;
    p.maxCpuBytes=99;check(!choose().valid());p.maxCpuBytes=1000;
    check(choose(B::GpuFlat,1000,1).backend==B::CpuPresentationFlat);
    check(choose(B::GpuFlat,1000,1).reason==R::Uncalibrated);
    auto old=w;
    ++w.platform;check(choose().reason==R::Uncalibrated);w=old;
    ++w.workloadClass;check(choose().reason==R::Uncalibrated);w=old;
    ++w.changed;check(choose().reason==R::Uncalibrated);w=old;
    w.output=SpatialResidency::Cpu;check(choose().reason==R::Uncalibrated);w=old;
    w.rebuild=true;check(choose().reason==R::Uncalibrated);w=old;
    p.authoritative=true;
    w.semantics=SpatialSemantics::IntegerAabb;w.output=SpatialResidency::Cpu;
    p.fallback=B::CpuBvh8;
    check(choose(B::GpuFlat).backend==B::CpuBvh8&&choose(B::GpuFlat).reason==R::AuthoritativePinned);
    w.output=SpatialResidency::Gpu;check(!choose().valid());
    w=old;p.authoritative=false;p.fallback=B::CpuPresentationFlat;
    candidates[0].supported=false;check(!choose(B::GpuFlat).valid());candidates[0].supported=true;
    p.fallback=B::GpuFlat;check(!choose(B::Count).valid());p.fallback=B::CpuPresentationFlat;
    p.minimumSamples=4;check(choose().reason==R::Uncalibrated);p.minimumSamples=3;
    check(!chooseSpatialRoute(w,std::array{candidates[0],candidates[0]},c,p,B::Count,100,1).valid());
    check(c.record(w,B::GpuFlat,SpatialMeasurement::PhysicalGpuCompleted,{0,0,1},1000));
    check(!c.find(w,B::GpuFlat,1000,3,600)); // one sample cannot revive stale history
    check(c.find(w,B::GpuFlat,1000,1,600)->recurringUs==1);
    // Bounded calibration storage and exact workload separation.
    c.clear();
    for(uint64_t i=1;i<=200;++i){
        w.workloadClass=i;check(c.record(w,B::CpuPresentationFlat,SpatialMeasurement::CpuWall,{0,0,1},i));
    }
    check(c.size()==128);
    w.workloadClass=1;check(!c.find(w,B::CpuPresentationFlat,200,1,1000));
    w.workloadClass=200;check(c.find(w,B::CpuPresentationFlat,200,1,1000)!=nullptr);
    std::cout<<"SPATIUM calibrated router policy PASS\n";
}
