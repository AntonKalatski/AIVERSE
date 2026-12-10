#pragma once
#include "engine/spatial/GpuWideBvhQuery.h"
#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial::test {
inline void wideRequire(bool ok,const char* why,const gfx::Device& d) {
    if(!ok)throw std::runtime_error(std::string(why)+": "+d.lastError());
}
template<bool Quantized>
inline void runWideVariant(gfx::Device& d) {
    using Query=BasicGpuWideBvhQuery<Quantized>;
    if(!Query::supported(d)){
        std::cout<<"OPTIONAL SKIP SPATIUM wide BVH capability\n";return;
    }
    Query query;
    wideRequire(query.initialize(d),"compile wide BVH kernels",d);
    std::vector<GpuBounds> rows;
    for(uint32_t i=0;i<2049;++i){
        float x=float(int(i%65)-32)*128.f;
        float y=float(i/65)*128.f;
        float e=float(1u<<(i%7));
        rows.push_back({{x,y,-e,0},{x+e,y+e,e,0}});
    }
    for(uint32_t i=0;i<130;++i)rows.push_back({{0,0,0,0},{1,1,1,0}});
    rows.push_back({{2,0,0,0},{1,0,0,0}});
    rows.push_back({{std::numeric_limits<float>::quiet_NaN(),0,0,0},{1,1,1,0}});
    rows.push_back({{-1e15f,-1e15f,-1e15f,0},{1e15f,1e15f,1e15f,0}});
    for(uint32_t width:{4u,8u}){
        const auto packet=[&]{
            if constexpr(Quantized)return buildGpuQuantizedBvh(rows,width,{8,12});
            else return buildGpuWideBvh(rows,width,{8,12});
        }();
        auto malformed=packet.nodes;
        if constexpr(Quantized)malformed[0].b[2]=0;
        else malformed[0].info[0]=0;
        d.beginFrame(8,8);
        auto allocate=[&](size_t size,const void* data=nullptr){
            gfx::BufferDesc bd{};
            bd.type=gfx::BufferType::Storage;bd.size=size;bd.data=data;
            auto h=d.createBuffer(bd);
            wideRequire(h.valid(),"allocate wide BVH buffer",d);
            return h;
        };
        GpuWideBuffers buffers{
            allocate(packet.nodes.size()*sizeof(packet.nodes[0]),packet.nodes.data()),
            allocate(packet.entries.size()*sizeof(GpuGridEntry),packet.entries.data()),
            allocate(rows.size()*sizeof(uint32_t)),
            allocate(sizeof(GpuQueryCounters))};
        const auto bad=allocate(malformed.size()*sizeof(packet.nodes[0]),malformed.data());
        GpuWideParams p{};
        p.query.info[0]=uint32_t(rows.size());
        p.tree={uint32_t(packet.nodes.size()),packet.roots,width,0};
        p.query.box={{-1,-1,-1,0},{60,250,50,0}};
        for(int pass=0;pass<4;++pass){
            if(pass)d.beginFrame(8,8);
            if(pass==1){
                p.query.info[1]=uint32_t(QueryMode::Frustum);p.query.info[2]=6;
                p.query.planes={{{1,0,0,1},{-1,0,0,60},{0,1,0,1},
                                 {0,-1,0,250},{0,0,1,1},{0,0,-1,50}}};
            }
            auto used=buffers;
            if(pass==2)used.nodes=bad;
            if(pass==3){
                p.query.info[0]=0;p.tree={0,0,width,0};
                used={{},{},{},buffers.counters};
            }
            wideRequire(query.dispatch(d,used,p),"encode wide BVH query",d);
            d.endFrame();
            wideRequire(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"wide BVH GPU completion",d);
            GpuQueryCounters counters{};
            wideRequire(d.readBuffer(buffers.counters,&counters,sizeof counters),"wide BVH counters",d);
            if(pass==2){wideRequire(counters.reserved0!=0,"malformed root flagged",d);continue;}
            std::vector<uint32_t> expected;
            uint32_t invalid=0;
            for(uint32_t i=0;i<p.query.info[0];++i){
                if(!validGpuBounds(rows[i]))++invalid;
                if(gpuQueryVisible(rows[i],p.query))expected.push_back(i);
            }
            wideRequire(counters.produced==expected.size()&&counters.invalidBounds==invalid&&
                        counters.reserved0==0,"wide BVH counter parity",d);
            if(pass<2)wideRequire(counters.reserved1<rows.size()&&counters.reserved1>=counters.produced,
                                  "wide BVH coarse rejection",d);
            else wideRequire(counters.reserved1==0,"wide BVH empty reset",d);
            if(counters.produced){
                std::vector<uint32_t> actual(rows.size());
                wideRequire(d.readBuffer(buffers.indices,actual.data(),actual.size()*sizeof(uint32_t)),
                            "wide BVH read diagnostic indices",d);
                actual.resize(counters.produced);
                std::sort(actual.begin(),actual.end());
                wideRequire(actual==expected,"wide BVH GPU set parity",d);
            }
        }
        for(auto h:{buffers.nodes,buffers.entries,buffers.indices,buffers.counters,bad})d.destroyBuffer(h);
        std::cout<<"SPATIUM native GPU "<<(Quantized?"quantized ":"")<<"BVH"<<width<<" parity PASS\n";
    }
    query.shutdown(d);
}
inline void runWide(gfx::Device& d) {
    runWideVariant<false>(d);
    runWideVariant<true>(d);
}
} // namespace aiverse::spatial::test
