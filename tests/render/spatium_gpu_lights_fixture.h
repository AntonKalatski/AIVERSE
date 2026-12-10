#pragma once
#include "engine/spatial/GpuClusteredLights.h"
#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial::test {
inline void lightsRequire(bool ok,const char* why,const gfx::Device& d) {
    if(!ok)throw std::runtime_error(std::string(why)+": "+d.lastError());
}
inline std::vector<GpuClusterLight> clusterTestLights(const ClusterGridConfig& c,uint32_t count,uint32_t seed){
    uint32_t s=seed;
    auto unit=[&]{s=s*1664525u+1013904223u;return double(s>>8)/double(1u<<24);};
    auto range=[&](double a,double b){return a+(b-a)*unit();};
    std::vector<GpuClusterLight> lights;
    for(uint32_t i=0;i<count;++i){
        const double d=i%37==0?range(-5,0.3):std::exp(range(std::log(0.05),std::log(double(c.farZ)*1.3)));
        const double u=range(-1.4,1.4),v=range(-1.4,1.4);
        const std::array<float,3> p{float(u*c.tanHalfFovX*std::max(d,0.1)),float(v*c.tanHalfFovY*std::max(d,0.1)),float(-d)};
        const float r=float(i%53==0?range(50,200):std::exp(range(std::log(0.02),std::log(25.0))));
        if(i%3==0){lights.push_back(makeClusterSphereLight(p,r));continue;}
        std::array<float,3> a{float(range(-1,1)),float(range(-1,1)),float(range(-1,1))};
        if(i%5==0)a[0]=a[1]=0;
        lights.push_back(makeClusterSpotLight(p,a,r,float(range(0.03,1.45))));
    }
    return lights;
}
// Returns the number of clusters whose GPU list equals the reference exactly.
inline uint32_t runClusterCase(gfx::Device& d,GpuClusteredLights& gpu,const ClusterGridConfig& c,uint32_t lightCount,uint32_t seed){
    const auto lights=clusterTestLights(c,lightCount,seed);
    const auto bounds=buildClusterBounds(c);
    const auto ref=clusterLightsReference(c,lights),exact=clusterLightsReference(c,lights,0.f),
               loose=clusterLightsReference(c,lights,2.f);
    lightsRequire(ref.valid&&exact.valid&&loose.valid,"CPU cluster reference",d);
    const uint32_t clusters=c.clusters();
    auto allocate=[&](size_t size,const void* data=nullptr){
        gfx::BufferDesc bd{};bd.type=gfx::BufferType::Storage;bd.size=size;bd.data=data;
        auto h=d.createBuffer(bd);lightsRequire(h.valid(),"allocate cluster buffer",d);return h;
    };
    d.beginFrame(8,8);
    const size_t outBytes=gpuClusterOutputBytes(clusters,c.capacity);
    GpuClusterLightBuffers b{allocate(bounds.size()*sizeof(GpuBounds),bounds.data()),
                             allocate(lights.size()*sizeof(GpuClusterLight),lights.data()),
                             allocate(gpuClusterScanBytes(clusters)),allocate(outBytes)};
    auto aliased=b;aliased.scan=b.output;
    lightsRequire(!gpu.assign(d,aliased,c,lightCount),"reject aliased buffers",d);
    auto tooMany=c;tooMany.capacity=c.capacity+1024;
    lightsRequire(!gpu.assign(d,b,tooMany,lightCount),"reject undersized output",d);
    lightsRequire(gpu.assign(d,b,c,lightCount),"encode GPU clustered lights",d);
    d.endFrame();
    lightsRequire(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"GPU completion",d);
    std::vector<uint32_t> words(outBytes/4);
    lightsRequire(d.readBuffer(b.output,words.data(),outBytes),"read cluster output",d);
    const auto got=parseGpuClusterOutput(words,clusters,c.capacity);
    lightsRequire(got.valid,"GPU cluster header",d);
    // Full (untruncated) per-cluster lists are only available without overflow;
    // with overflow compare counts and the stored prefix.
    uint32_t equal=0;uint64_t prefix=0;
    for(uint32_t cell=0;cell<clusters;++cell){
        lightsRequire(got.ranges[cell][0]==uint32_t(prefix),"GPU CSR offsets are the prefix of counts",d);
        prefix+=got.ranges[cell][1];
        const auto list=got.cluster(cell);
        for(size_t k=1;k<list.size();++k)lightsRequire(list[k-1]<list[k],"GPU lists ascending and unique",d);
        if(!got.truncated(cell)){
            lightsRequire(list.size()==got.ranges[cell][1],"GPU count matches stored list",d);
            const std::set<uint32_t> in(list.begin(),list.end());
            for(uint32_t i:exact.cluster(cell))lightsRequire(in.count(i)!=0,"GPU list contains every exactly touching light",d);
            const auto lo=loose.cluster(cell);const std::set<uint32_t> outer(lo.begin(),lo.end());
            for(uint32_t i:list)lightsRequire(outer.count(i)!=0,"GPU list within the documented margin",d);
        }
        const auto r=ref.cluster(cell);
        if(got.ranges[cell][1]==ref.ranges[cell][1]&&std::equal(list.begin(),list.end(),r.begin(),r.end()))++equal;
    }
    lightsRequire(got.total==uint32_t(prefix)&&got.overflow==(got.total>c.capacity),"GPU total and overflow flag",d);
    lightsRequire(got.overflow==ref.overflow||got.total!=ref.total,"overflow agrees with the reference",d);
    if(equal!=clusters)
        std::cout<<"  clustered lights: "<<clusters-equal<<" of "<<clusters<<" clusters differ from the reference within the margin\n";
    for(auto h:{b.bounds,b.lights,b.scan,b.output})d.destroyBuffer(h);
    return equal;
}
inline void runClusteredLights(gfx::Device& d){
    GpuClusteredLights gpu;
    if(!GpuClusteredLights::supported(d)){std::cout<<"SPATIUM native GPU clustered lights SKIP (unsupported)\n";return;}
    lightsRequire(gpu.initialize(d),"compile clustered light kernels",d);
    ClusterGridConfig c;
    c.tilesX=16;c.tilesY=9;c.slices=24;c.nearZ=0.1f;c.farZ=500.f;c.tanHalfFovX=1.2f;c.tanHalfFovY=0.675f;c.capacity=1u<<20;
    uint32_t equal=runClusterCase(d,gpu,c,420,7),total=c.clusters();
    auto overflow=c;overflow.capacity=20000;               // forces truncation
    equal+=runClusterCase(d,gpu,overflow,420,7);total+=overflow.clusters();
    ClusterGridConfig big;big.tilesX=64;big.tilesY=32;big.slices=32;big.capacity=1u<<21; // 65536 clusters, 2 scan levels
    equal+=runClusterCase(d,gpu,big,300,11);total+=big.clusters();
    ClusterGridConfig one;one.tilesX=1;one.tilesY=1;one.slices=1;one.capacity=64;
    equal+=runClusterCase(d,gpu,one,40,13);total+=1;
    gpu.shutdown(d);
    std::cout<<"SPATIUM native GPU clustered lights parity PASS ("<<equal<<"/"<<total<<" clusters bit-exact, rest within margin)\n";
}
} // namespace aiverse::spatial::test
