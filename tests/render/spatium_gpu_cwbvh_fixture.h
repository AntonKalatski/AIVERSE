#pragma once
#include "engine/spatial/CompressedWideBvh.h"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

// SPATIUM stage 44: GPU closest-hit traversal of the compressed 8-wide BVH
// against the CPU traversal (which equals gpuRayReference exactly).
namespace aiverse::spatial::test {
inline void cwbvhRequire(bool ok,const char* why,const gfx::Device& d) {
    if(!ok)throw std::runtime_error(std::string(why)+": "+d.lastError());
}
inline void cwbvh(gfx::Device& d) {
    if(!GpuCwbvhRayQuery::supported(d)){std::cout<<"OPTIONAL SKIP SPATIUM GPU CWBVH ray capability\n";return;}
    GpuCwbvhRayQuery query;
    cwbvhRequire(query.initialize(d),"compile CWBVH ray kernel",d);
    uint32_t s=5;
    auto next=[&]{s=s*1664525u+1013904223u;return s>>8;};
    std::vector<GpuBounds> boxes;
    for(int i=0;i<6000;++i){
        const float x=float(next()%2000),y=float(next()%2000),z=float(next()%200);
        const float e=float(1+next()%(i%97==0?300:12));
        boxes.push_back({{x,y,z,0},{x+e,y+e*0.5f,z+e,0}});
    }
    boxes.push_back({{5,5,5,0},{1,1,1,0}});              // invalid, never hit
    boxes.push_back({{-1e20f,100,50,0},{1e20f,104,54,0}}); // beyond 1e15: bypass child, hittable
    for(int i=0;i<20;++i)boxes.push_back(boxes[100]);    // duplicates: index tie-break
    const GpuBounds domain{{0,0,0,0},{2300,2300,500,0}};
    const auto packet=buildCompressedWideBvh(boxes,domain);
    cwbvhRequire(packet.gpuTraversable(),"CWBVH depth fits the GPU stack",d);
    std::vector<GpuRay> rays;
    for(int i=0;i<3000;++i){
        GpuRay r;
        r.origin={float(next()%2000),float(next()%2000),float(next()%200),0};
        r.dir={float(int(next()%200)-100)/64.f,float(int(next()%200)-100)/64.f,float(int(next()%20)-10)/64.f,1e9f};
        if(i%7==0)r.dir[2]=0;          // axis-parallel
        if(i%11==0)r.dir={1,0,0,40};   // short segment
        if(i%13==0)r.origin[3]=2;      // tMin > 0
        rays.push_back(r);
    }
    const auto expected=gpuRayReference(boxes,rays);
    for(size_t i=0;i<rays.size();++i){
        const auto h=cwbvhRayCpu(packet,rays[i]);
        cwbvhRequire(h.index==expected[i].index&&(h.index==0xffffffffu||h.t==expected[i].t),"CPU CWBVH equals brute force",d);
    }
    auto allocate=[&](size_t size,const void* data=nullptr){
        gfx::BufferDesc bd{};bd.type=gfx::BufferType::Storage;bd.size=size;bd.data=data;
        auto h=d.createBuffer(bd);cwbvhRequire(h.valid(),"allocate CWBVH buffer",d);return h;
    };
    d.beginFrame(8,8);
    const auto nodes=allocate(packet.nodeBytes(),packet.nodes.data());
    const auto entries=allocate(packet.entries.size()*sizeof(GpuGridEntry),packet.entries.data());
    const auto rayBuf=allocate(rays.size()*sizeof(GpuRay),rays.data());
    const auto hits=allocate(rays.size()*sizeof(GpuRayHit));
    GpuCwbvhParams p{};
    p.info={uint32_t(rays.size()),uint32_t(packet.entries.size()),uint32_t(packet.nodes.size()),packet.depth};
    cwbvhRequire(!query.dispatch(d,nodes,nodes,rayBuf,hits,p),"reject aliasing",d);
    auto deep=p;deep.info[3]=kCwbvhStackDepth+1;
    cwbvhRequire(!query.dispatch(d,nodes,entries,rayBuf,hits,deep),"reject depth beyond the stack",d);
    cwbvhRequire(query.dispatch(d,nodes,entries,rayBuf,hits,p),"encode CWBVH rays",d);
    d.endFrame();
    cwbvhRequire(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"GPU completion",d);
    std::vector<GpuRayHit> actual(rays.size());
    cwbvhRequire(d.readBuffer(hits,actual.data(),actual.size()*sizeof(GpuRayHit)),"read hits",d);
    size_t hitCount=0,exact=0;
    for(size_t i=0;i<rays.size();++i){
        const auto& a=actual[i];const auto& e=expected[i];
        cwbvhRequire(a.index!=0xfffffffeu,"no traversal error",d);
        hitCount+=e.index!=0xffffffffu;
        if(a.index==e.index&&(e.index==0xffffffffu||a.t==e.t)){++exact;continue;}
        // GPU division may differ by a few ulp: accept only equal-distance
        // ties or grazing hits within tolerance (as the GpuRayQuery fixture).
        const float tol=1e-4f*(1.f+std::fabs(e.t));
        const bool ok=(a.index!=0xffffffffu&&e.index!=0xffffffffu&&std::fabs(a.t-e.t)<=tol)||
                      (a.index==0xffffffffu&&e.index!=0xffffffffu&&std::fabs(e.t-rays[i].dir[3])<=tol)||
                      (e.index==0xffffffffu&&a.index!=0xffffffffu&&std::fabs(a.t-rays[i].dir[3])<=tol);
        if(!ok)std::cerr<<"ray "<<i<<" gpu="<<a.index<<"@"<<a.t<<" cpu="<<e.index<<"@"<<e.t<<'\n';
        cwbvhRequire(ok,"GPU CWBVH ray hits equal CPU reference",d);
    }
    cwbvhRequire(hitCount>500&&hitCount<rays.size(),"non-trivial ray scene",d);
    for(auto h:{nodes,entries,rayBuf,hits})d.destroyBuffer(h);
    query.shutdown(d);
    std::cout<<"SPATIUM native GPU CWBVH ray parity PASS ("<<exact<<"/"<<rays.size()<<" bit-exact, "<<hitCount
             <<" hits, "<<packet.nodes.size()<<" nodes x "<<sizeof(GpuCwbvhNode)<<" B, depth "<<packet.depth<<")\n";
}
} // namespace aiverse::spatial::test
