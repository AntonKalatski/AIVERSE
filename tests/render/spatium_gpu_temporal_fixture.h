#pragma once
#include "engine/spatial/GpuTemporalVisibility.h"
#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial::test {
inline void temporalRequire(bool ok,const char* why,const gfx::Device& d){
    if(!ok)throw std::runtime_error(std::string(why)+": "+d.lastError());
}
inline void runTemporal(gfx::Device& d){
    if(!GpuTemporalVisibility::supported(d)){
        std::cout<<"OPTIONAL SKIP SPATIUM temporal capability\n";return;
    }
    GpuTemporalVisibility cache;
    temporalRequire(cache.initialize(d),"compile temporal kernels",d);
    constexpr uint32_t n=1025;
    std::vector<GpuBounds> rows(n);
    std::vector<uint32_t> versions(n,1);
    for(uint32_t i=0;i<n;++i){
        const float x=float(int(i%101)-50);
        rows[i]={{x,-1,-1,0},{x+1,1,1,0}};
    }
    d.beginFrame(8,8);
    auto allocate=[&](size_t size,const void* data=nullptr){
        gfx::BufferDesc bd{};
        bd.type=gfx::BufferType::Storage;bd.size=size;bd.data=data;
        auto h=d.createBuffer(bd);
        temporalRequire(h.valid(),"allocate temporal storage",d);
        return h;
    };
    GpuTemporalVisibilityBuffers b{
        allocate(n*sizeof(GpuBounds),rows.data()),allocate(n*4,versions.data()),
        allocate(n*sizeof(TemporalVisibilityEntry)),allocate(n*4),
        allocate(sizeof(GpuQueryCounters))};
    TemporalVisibilityStamp stamp{{1,2,3,4,5,6,7},1,0};
    GpuQueryParams p{};
    p.info[0]=n;p.box={{-5,-2,-2,0},{5,2,2,0}};
    uint64_t storageEpoch=1;
    auto verify=[&](TemporalVisibilityRoute expectedRoute,uint32_t expectedTested){
        TemporalVisibilityRoute route{};
        temporalRequire(cache.submit(d,b,stamp,p,storageEpoch,route)&&route==expectedRoute,
                        "temporal route",d);
        // Same immutable snapshot in the same frame must not encode again.
        temporalRequire(cache.submit(d,b,stamp,p,storageEpoch,route)&&
                        route==TemporalVisibilityRoute::Reuse,"temporal reuse",d);
        d.endFrame();
        temporalRequire(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"temporal completion",d);
        GpuQueryCounters counters{};
        temporalRequire(d.readBuffer(b.counters,&counters,sizeof counters),"temporal counters",d);
        std::vector<uint32_t> expected;
        uint32_t invalid=0;
        for(uint32_t i=0;i<n;++i){
            if(!validGpuBounds(rows[i]))++invalid;
            if(gpuQueryVisible(rows[i],p))expected.push_back(i);
        }
        temporalRequire(counters.produced==expected.size()&&counters.invalidBounds==invalid&&
            counters.reserved0==0&&counters.reserved1==expectedTested,"temporal counter parity",d);
        std::vector<uint32_t> actual(n);
        if(counters.produced)
            temporalRequire(d.readBuffer(b.indices,actual.data(),actual.size()*4),"temporal indices",d);
        actual.resize(counters.produced);std::sort(actual.begin(),actual.end());
        temporalRequire(actual==expected,"temporal visibility parity",d);
    };
    TemporalVisibilityRoute route{};
    auto alias=b;alias.indices=b.state;
    temporalRequire(!cache.submit(d,alias,stamp,p,storageEpoch,route),"reject alias",d);
    verify(TemporalVisibilityRoute::Full,n);
    d.beginFrame(8,8);
    verify(TemporalVisibilityRoute::Reuse,n); // retained diagnostic counters
    d.beginFrame(8,8);
    stamp.previousRevision=stamp.revision++;
    rows[0]={{0,0,0,0},{1,1,1,0}};
    rows[1].lo[0]=std::numeric_limits<float>::quiet_NaN();
    ++versions[0];++versions[1];
    temporalRequire(d.updateStorageBufferChecked(b.bounds,rows.data(),2*sizeof(GpuBounds))&&
        d.updateStorageBufferChecked(b.versions,versions.data(),2*sizeof(uint32_t)),
        "versioned source upload",d);
    verify(TemporalVisibilityRoute::Refresh,2);
    d.beginFrame(8,8);
    stamp.previousRevision=stamp.revision++;
    verify(TemporalVisibilityRoute::Refresh,0);
    d.beginFrame(8,8);
    p.info[1]=uint32_t(QueryMode::Frustum);p.info[2]=6;
    p.planes={{{1,0,0,2},{-1,0,0,5},{0,1,0,2},
               {0,-1,0,2},{0,0,1,2},{0,0,-1,2}}};
    verify(TemporalVisibilityRoute::Full,n);
    d.beginFrame(8,8);
    ++stamp.key.view;
    verify(TemporalVisibilityRoute::Full,n);
    d.beginFrame(8,8);
    ++storageEpoch;
    verify(TemporalVisibilityRoute::Full,n);
    d.beginFrame(8,8);
    stamp.revision+=3;stamp.previousRevision=stamp.revision-1;
    verify(TemporalVisibilityRoute::Full,n);
    d.beginFrame(8,8);
    stamp.revision=1;stamp.previousRevision=0;
    verify(TemporalVisibilityRoute::Full,n);
    d.beginFrame(8,8);
    p.info[0]=0;
    const GpuTemporalVisibilityBuffers empty{{},{},{},{},b.counters};
    temporalRequire(cache.submit(d,empty,stamp,p,storageEpoch,route)&&
                    route==TemporalVisibilityRoute::Full,"empty reset",d);
    d.endFrame();
    temporalRequire(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"empty completion",d);
    GpuQueryCounters zero{};
    temporalRequire(d.readBuffer(b.counters,&zero,sizeof zero)&&
        !zero.produced&&!zero.invalidBounds&&!zero.reserved0&&!zero.reserved1,"empty counters",d);
    cache.shutdown(d);
    for(auto h:{b.bounds,b.versions,b.state,b.indices,b.counters})d.destroyBuffer(h);
    std::cout<<"SPATIUM native temporal visibility parity PASS\n";
}
} // namespace aiverse::spatial::test
