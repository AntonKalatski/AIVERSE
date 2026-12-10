#pragma once
#include "engine/spatial/GpuGridQuery.h"
#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial::test {
inline void gridRequire(bool ok,const char* why,const gfx::Device& d) {
    if(!ok)throw std::runtime_error(std::string(why)+": "+d.lastError());
}
inline void runGrid(gfx::Device& d) {
    if(!GpuGridQuery::supported(d)){
        std::cout<<"OPTIONAL SKIP SPATIUM grid compute capability\n";
        return;
    }
    GpuGridQuery query;
    gridRequire(query.initialize(d),"compile grid kernels",d);
    std::vector<GpuBounds> rows;
    for(uint32_t i=0;i<513;++i) {
        float x=float(int(i%33)-16)*100.f;
        float y=float(i/33)*100.f;
        float e=float(1u<<(i%12));
        rows.push_back({{x,y,-e,0},{x+e,y+e,e,0}});
    }
    for(uint32_t i=0;i<130;++i)rows.push_back({{0,0,0,0},{1,1,1,0}});
    rows.push_back({{2,0,0,0},{1,0,0,0}});
    rows.push_back({{std::numeric_limits<float>::quiet_NaN(),0,0,0},{1,1,1,0}});
    rows.push_back({{-1e15f,-1e15f,-1e15f,0},{1e15f,1e15f,1e15f,0}});
    const auto packet=buildGpuGrid(rows,{8,12});
    auto badBlocks=packet.blocks;
    badBlocks[0].info[1]=65;
    d.beginFrame(8,8);
    auto allocate=[&](size_t size,const void* data=nullptr){
        gfx::BufferDesc bd{};
        bd.type=gfx::BufferType::Storage;bd.size=size;bd.data=data;
        auto h=d.createBuffer(bd);
        gridRequire(h.valid(),"allocate grid buffer",d);
        return h;
    };
    GpuGridBuffers buffers{
        allocate(packet.blocks.size()*sizeof(GpuGridBlock),packet.blocks.data()),
        allocate(packet.entries.size()*sizeof(GpuGridEntry),packet.entries.data()),
        allocate(rows.size()*sizeof(uint32_t)),
        allocate(sizeof(GpuQueryCounters))};
    const auto corrupt=allocate(badBlocks.size()*sizeof(GpuGridBlock),badBlocks.data());
    GpuGridParams p{};
    p.query.info[0]=uint32_t(rows.size());p.grid[0]=uint32_t(packet.blocks.size());
    p.query.box={{-1,-1,-1,0},{50,150,50,0}};
    for(int pass=0;pass<4;++pass) {
        if(pass)d.beginFrame(8,8);
        if(pass==1) {
            p.query.info[1]=uint32_t(QueryMode::Frustum);p.query.info[2]=6;
            p.query.planes={{{1,0,0,1},{-1,0,0,50},{0,1,0,1},
                             {0,-1,0,150},{0,0,1,1},{0,0,-1,50}}};
        }
        auto used=buffers;
        if(pass==2)used.blocks=corrupt;
        if(pass==3) {
            p.query.info[0]=0;p.grid[0]=0;
            used={{},{},{},buffers.counters};
        }
        if(pass==0){
            auto bad=buffers;bad.indices=bad.entries;
            gridRequire(!query.dispatch(d,bad,p),"grid alias rejected",d);
        }
        gridRequire(query.dispatch(d,used,p),"encode grid query",d);
        d.endFrame();
        gridRequire(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"grid GPU completion",d);
        GpuQueryCounters counters{};
        gridRequire(d.readBuffer(buffers.counters,&counters,sizeof counters),"grid counters",d);
        if(pass==2) {
            gridRequire(counters.reserved0!=0,"malformed block flagged",d);
            continue;
        }
        std::vector<uint32_t> expected;
        uint32_t invalid=0;
        for(uint32_t i=0;i<p.query.info[0];++i) {
            if(!validGpuBounds(rows[i]))++invalid;
            if(gpuQueryVisible(rows[i],p.query))expected.push_back(i);
        }
        gridRequire(counters.produced==expected.size()&&counters.invalidBounds==invalid&&
                    counters.reserved0==0,"grid counter parity",d);
        if(pass<2)
            gridRequire(counters.reserved1<rows.size()&&counters.reserved1>=counters.produced,
                        "coarse culling reduces tested entries",d);
        else gridRequire(counters.reserved1==0,"empty grid counter reset",d);
        if(counters.produced) {
            std::vector<uint32_t> actual(rows.size());
            gridRequire(d.readBuffer(buffers.indices,actual.data(),actual.size()*sizeof(uint32_t)),
                        "grid read diagnostic indices",d);
            actual.resize(counters.produced);
            std::sort(actual.begin(),actual.end());
            gridRequire(actual==expected,"grid GPU compacted set parity",d);
        }
    }
    query.shutdown(d);
    for(auto h:{buffers.blocks,buffers.entries,buffers.indices,buffers.counters,corrupt})d.destroyBuffer(h);
    std::cout<<"SPATIUM native GPU grid parity PASS\n";
}
} // namespace aiverse::spatial::test
