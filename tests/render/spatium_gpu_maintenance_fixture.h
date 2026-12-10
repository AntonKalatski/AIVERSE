#pragma once
#include "engine/spatial/GpuMortonMaintenance.h"
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial::test {
inline void maintenanceRequire(bool ok,const char* why,const gfx::Device& d) {
    if(!ok)throw std::runtime_error(std::string(why)+": "+d.lastError());
}
inline void runMaintenance(gfx::Device& d) {
    if(!GpuMortonMaintenance::supported(d)){
        std::cout<<"OPTIONAL SKIP SPATIUM maintenance capability\n";return;
    }
    GpuMortonBvhBuilder builder;
    GpuMortonMaintenance maintenance;
    GpuWideBvhQuery wideQuery;
    GpuQuantizedBvhQuery compactQuery;
    maintenanceRequire(builder.initialize(d)&&maintenance.initialize(d)&&
        wideQuery.initialize(d)&&compactQuery.initialize(d),"compile maintenance kernels",d);
    constexpr uint32_t count=1025;
    const auto plan=planMortonBvh(count);
    const auto cost=planMortonMaintenance(plan,2);
    const GpuBounds domain{{-1024,-1024,-1024,0},{1024,1024,1024,0}};
    std::array<std::vector<GpuBounds>,4> scenes;
    scenes[0].resize(count);
    for(uint32_t i=0;i<count;++i){
        float x=float(int(i%17)-8)*128.f,y=float((i/17)%11)*32.f;
        scenes[0][i]={{x,y,-1,0},{x+2,y+2,1,0}};
    }
    scenes[1]=scenes[0];scenes[1][0]={{900,900,900,0},{901,901,901,0}};
    scenes[2]=scenes[1];scenes[2].back().lo[0]=std::numeric_limits<float>::quiet_NaN();
    scenes[3]=scenes[2];scenes[3].back()={{-1e15f,-1e15f,-1e15f,0},{1e15f,1e15f,1e15f,0}};
    d.beginFrame(8,8);
    auto allocate=[&](size_t size,const void* data=nullptr){
        gfx::BufferDesc bd{};
        bd.type=gfx::BufferType::Storage;bd.size=size;bd.data=data;
        auto h=d.createBuffer(bd);
        maintenanceRequire(h.valid(),"allocate maintenance buffer",d);
        return h;
    };
    std::array<gfx::BufferHandle,4> sources{};
    for(size_t i=0;i<sources.size();++i)
        sources[i]=allocate(count*sizeof(GpuBounds),scenes[i].data());
    const uint32_t one[]={0},duplicate[]={count-1,count-1},invalid[]={UINT32_MAX};
    const std::array<gfx::BufferHandle,4> dirty{
        gfx::BufferHandle{},allocate(sizeof one,one),allocate(sizeof duplicate,duplicate),allocate(sizeof invalid,invalid)};
    const std::array<uint32_t,4> dirtyCounts{0,1,2,1};
    GpuMortonBuffers b{sources[0],allocate(count*sizeof(MortonKey)),
        allocate(count*sizeof(MortonKey)),allocate(size_t(plan.leaves)*sizeof(GpuWideNode)),
        allocate(count*sizeof(GpuGridEntry)),allocate(size_t(plan.nodes)*sizeof(GpuWideNode))};
    const auto inverse=allocate(size_t(cost.inverseBytes)),flags=allocate(size_t(cost.flagBytes));
    const auto packed=allocate(size_t(cost.compressionBytes));
    const auto wideIndices=allocate(count*4),wideCounters=allocate(sizeof(GpuQueryCounters));
    const auto compactIndices=allocate(count*4),compactCounters=allocate(sizeof(GpuQueryCounters));
    GpuMortonPermutation perm;
    GpuMortonDirtyBinding binding;
    std::vector<MortonKey> keys(count);
    GpuWideParams p{};
    p.query.info[0]=count;p.tree={plan.nodes,plan.roots,8,0};
    p.query.box={{-1,-50,-50,0},{90,300,50,0}};
    for(size_t pass=0;pass<scenes.size();++pass){
        if(pass)d.beginFrame(8,8);
        if(!pass){
            maintenanceRequire(builder.build(d,b,count,domain,1,plan.buildWork,perm),"build source",d);
            maintenanceRequire(!maintenance.prepare(d,b,perm,b.nodes,binding),"reject inverse alias",d);
            maintenanceRequire(maintenance.prepare(d,b,perm,inverse,binding),"prepare inverse",d);
        }else{
            GpuMortonDirtyBuffers changes{sources[pass],dirty[pass],flags};
            maintenanceRequire(!maintenance.refit(d,binding,changes,dirtyCounts[pass],2,cost.work),
                               "reject revision mismatch",d);
            maintenanceRequire(!maintenance.refit(d,binding,changes,dirtyCounts[pass],1,0),
                               "reject budget",d);
            maintenanceRequire(maintenance.refit(d,binding,changes,dirtyCounts[pass],1,cost.work),
                               "encode selective refit",d);
        }
        maintenanceRequire(!maintenance.compress(d,binding,b.nodes,1,plan.nodes),"reject compression alias",d);
        maintenanceRequire(maintenance.compress(d,binding,packed,1,plan.nodes),"encode GPU compression",d);
        p.query.info[1]=uint32_t(pass%2?QueryMode::Frustum:QueryMode::Aabb);
        p.query.info[2]=pass%2?6u:0u;
        p.query.planes={{{1,0,0,1},{-1,0,0,90},{0,1,0,50},
                         {0,-1,0,300},{0,0,1,50},{0,0,-1,50}}};
        maintenanceRequire(wideQuery.dispatch(d,{b.nodes,b.entries,wideIndices,wideCounters},p)&&
            compactQuery.dispatch(d,{packed,b.entries,compactIndices,compactCounters},p),
            "same-frame wide and compact query",d);
        d.endFrame();
        maintenanceRequire(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"GPU completion",d);
        if(!pass){
            maintenanceRequire(d.readBuffer(perm.keys,keys.data(),keys.size()*sizeof(MortonKey)),
                               "diagnostic sorted keys",d);
            std::vector<uint32_t> actual(count);
            maintenanceRequire(d.readBuffer(inverse,actual.data(),actual.size()*4)&&
                actual==mortonInverseCpu(keys),"inverse parity",d);
        }else{
            std::vector<uint32_t> mask(plan.leaves+1);
            maintenanceRequire(d.readBuffer(flags,mask.data(),mask.size()*4),"dirty mask readback",d);
            maintenanceRequire(bool(mask[0])==(pass==3),"invalid ID forces full refresh",d);
            if(pass<3)
                maintenanceRequire(std::count(mask.begin()+1,mask.end(),1u)==1,"one dirty leaf",d);
        }
        const auto expectedTree=buildMortonBvhCpu(scenes[pass],keys);
        std::vector<GpuWideNode> actualNodes(plan.nodes);
        maintenanceRequire(d.readBuffer(b.nodes,actualNodes.data(),actualNodes.size()*sizeof(GpuWideNode)),
                           "wide node readback",d);
        for(size_t i=0;i<actualNodes.size();++i){
            const auto& a=actualNodes[i];const auto& e=expectedTree.nodes[i];
            maintenanceRequire(a.info==e.info,"refit topology parity",d);
            if(!e.info[3])for(size_t axis=0;axis<3;++axis)
                maintenanceRequire(a.bounds.lo[axis]==e.bounds.lo[axis]&&
                    a.bounds.hi[axis]==e.bounds.hi[axis],"refit bounds parity",d);
        }
        std::vector<uint32_t> expected;
        uint32_t invalidBounds=0;
        for(uint32_t i=0;i<count;++i){
            if(!validGpuBounds(scenes[pass][i]))++invalidBounds;
            if(gpuQueryVisible(scenes[pass][i],p.query))expected.push_back(i);
        }
        for(const auto& handles:{std::array{wideIndices,wideCounters},std::array{compactIndices,compactCounters}}){
            GpuQueryCounters stats{};
            maintenanceRequire(d.readBuffer(handles[1],&stats,sizeof stats),"query counters",d);
            maintenanceRequire(stats.produced==expected.size()&&stats.invalidBounds==invalidBounds&&
                               stats.reserved0==0,"query counters parity",d);
            std::vector<uint32_t> actual(count);
            if(stats.produced)
                maintenanceRequire(d.readBuffer(handles[0],actual.data(),actual.size()*4),"result indices",d);
            actual.resize(stats.produced);std::sort(actual.begin(),actual.end());
            maintenanceRequire(actual==expected,"wide/compact GPU query parity",d);
        }
        GpuQuantizedPacket compact{};
        compact.roots=plan.roots;compact.width=8;compact.entries=expectedTree.entries;
        compact.nodes.resize(plan.nodes);
        maintenanceRequire(d.readBuffer(packed,compact.nodes.data(),compact.nodes.size()*sizeof(GpuQuantizedNode)),
                           "packed node readback",d);
        std::vector<uint32_t> cpu;
        queryQuantizedBvhCpu(compact,p.query,cpu);
        maintenanceRequire(cpu==expected,"GPU compressed packet CPU parity",d);
    }
    compactQuery.shutdown(d);wideQuery.shutdown(d);maintenance.shutdown(d);builder.shutdown(d);
    for(auto h:sources)d.destroyBuffer(h);
    for(auto h:dirty)if(h.valid())d.destroyBuffer(h);
    for(auto h:{b.keysA,b.keysB,b.leaves,b.entries,b.nodes,inverse,flags,packed,
                wideIndices,wideCounters,compactIndices,compactCounters})d.destroyBuffer(h);
    std::cout<<"SPATIUM native GPU dirty refit and compression parity PASS\n";
}
} // namespace aiverse::spatial::test
