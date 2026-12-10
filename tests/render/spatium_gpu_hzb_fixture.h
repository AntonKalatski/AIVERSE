#pragma once
#include "engine/spatial/GpuHzbOcclusion.h"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial::test {
inline void hzbRequire(bool ok,const char* why,const gfx::Device& d) {
    if(!ok)throw std::runtime_error(std::string(why)+": "+d.lastError());
}
// World x,y in [0,64] map to the full clip square; z maps to depth z/64.
// All values are dyadic, so CPU and GPU arithmetic is exact.
inline std::array<float,16> hzbTestMatrix(HzbConvention c){
    std::array<float,16> m{};
    m[0]=1.f/32;m[12]=-1;m[5]=1.f/32;m[13]=-1;m[15]=1;
    if(c.zeroToOneClip){m[10]=1.f/64;}
    else{m[10]=1.f/32;m[14]=-1;}
    return m;
}
inline std::vector<float> hzbTestDepth(uint32_t w,uint32_t h){
    std::vector<float> depth(size_t(w)*h,1.f);
    for(uint32_t y=0;y<h;++y)for(uint32_t x=0;x<w;++x){
        if(x>=10&&x<44&&y>=6&&y<34)depth[size_t(y)*w+x]=0.25f;
        else if(x>=48&&y>=20)depth[size_t(y)*w+x]=0.5f;
    }
    depth[size_t(20)*w+30]=std::numeric_limits<float>::quiet_NaN();
    depth[size_t(8)*w+12]=-1.f;
    return depth;
}
inline std::vector<GpuBounds> hzbTestBoxes(){
    std::vector<GpuBounds> boxes;
    uint32_t s=99;
    auto next=[&]{s=s*1664525u+1013904223u;return s>>8;};
    for(int i=0;i<4000;++i){
        const float x=float(next()%60),y=float(next()%60),z=float(1+next()%62);
        const float ex=float(next()%(i%9==0?40:6)),ey=float(next()%6),ez=float(next()%3);
        boxes.push_back({{x,y,z,0},{x+ex,y+ey,std::min(z+ez,63.f),0}});
    }
    boxes.push_back({{0,0,0,0},{-1,0,0,0}});                         // inverted
    boxes.push_back({{20,10,-8,0},{22,12,40,0}});                     // crosses near plane
    boxes.push_back({{20,10,std::numeric_limits<float>::infinity(),0},{22,12,40,0}});
    return boxes;
}
inline void runHzbConvention(gfx::Device& d,HzbConvention c,const char* label){
    GpuHzbOcclusion hzb;
    hzbRequire(hzb.initialize(d,c),"compile HZB kernels",d);
    constexpr uint32_t w=67,h=45;
    const auto depth=hzbTestDepth(w,h);
    const auto boxes=hzbTestBoxes();
    const auto m=hzbTestMatrix(c);
    const auto layout=planGpuHzb(w,h,c,6);
    const auto cpu=buildHzbPyramid(depth,w,h,c,6);
    hzbRequire(layout.valid()&&cpu.levelCount()==layout.levels,"HZB layout",d);
    auto allocate=[&](size_t size,const void* data=nullptr){
        gfx::BufferDesc bd{};
        bd.type=gfx::BufferType::Storage;bd.size=size;bd.data=data;
        auto hnd=d.createBuffer(bd);
        hzbRequire(hnd.valid(),"allocate HZB buffer",d);
        return hnd;
    };
    d.beginFrame(8,8);
    const auto depthBuf=allocate(depth.size()*4,depth.data());
    const auto pyramid=allocate(size_t(layout.words)*4);
    const auto boxBuf=allocate(boxes.size()*sizeof(GpuBounds),boxes.data());
    const auto hidden=allocate(boxes.size()*4);
    hzbRequire(!hzb.build(d,depthBuf,depthBuf,w,h,layout),"reject aliased pyramid",d);
    hzbRequire(hzb.build(d,depthBuf,pyramid,w,h,layout),"encode HZB build",d);
    hzbRequire(hzb.query(d,boxBuf,pyramid,hidden,uint32_t(boxes.size()),m,w,h,layout),"encode HZB query",d);
    d.endFrame();
    hzbRequire(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"GPU completion",d);
    std::vector<float> levels(layout.words);
    hzbRequire(d.readBuffer(pyramid,levels.data(),levels.size()*4),"read pyramid",d);
    for(uint32_t l=0;l<layout.levels;++l)
        for(size_t k=0;k<cpu.levels[l].size();++k)
            hzbRequire(levels[layout.offset[l]+k]==cpu.levels[l][k],"GPU pyramid equals CPU reference",d);
    std::vector<uint32_t> flags(boxes.size());
    hzbRequire(d.readBuffer(hidden,flags.data(),flags.size()*4),"read hidden flags",d);
    size_t hiddenCount=0;
    for(size_t i=0;i<boxes.size();++i){
        const auto& b=boxes[i];
        const bool expected=hzbBoxHidden(cpu,m,{b.lo[0],b.lo[1],b.lo[2]},{b.hi[0],b.hi[1],b.hi[2]});
        if(flags[i]!=uint32_t(expected))
            std::cerr<<label<<" HZB mismatch box "<<i<<" gpu="<<flags[i]<<" cpu="<<expected<<'\n';
        hzbRequire(flags[i]==uint32_t(expected),"GPU HZB classification equals CPU reference",d);
        hiddenCount+=expected;
    }
    hzbRequire(hiddenCount>100&&hiddenCount<boxes.size()-100,"non-trivial HZB scene",d);
    hzbRequire(!flags[boxes.size()-1]&&!flags[boxes.size()-2]&&!flags[boxes.size()-3],"invalid and clip-crossing boxes stay visible",d);
    for(auto hnd:{depthBuf,pyramid,boxBuf,hidden})d.destroyBuffer(hnd);
    hzb.shutdown(d);
    std::cout<<"SPATIUM native GPU HZB parity ("<<label<<") PASS, "<<hiddenCount<<"/"<<boxes.size()<<" hidden\n";
}
inline void runHzb(gfx::Device& d){
    runHzbConvention(d,HzbConvention::halving(),"halving");
    runHzbConvention(d,HzbConvention::metalTiled(),"tiled");
}
} // namespace aiverse::spatial::test
