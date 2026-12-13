#pragma once
#include "spatium_gpu45_common.h"
#include "engine/nav/GpuGridNavigation.h"

namespace aiverse::nav::test {
using spatial::test45::Buffers;
using spatial::test45::Rng;
using spatial::test45::require;
using spatial::test45::submit;
inline NavGrid randomNavGrid(Rng& r,uint32_t w,uint32_t h,uint32_t wallPercent){
    NavGrid g(w,h);
    for(auto& c:g.cost){const uint32_t x=r.next()%100;c=x<wallPercent?0:uint8_t(1+(x%7==0?r.next()%5:0));}
    // long walls with gaps make paths wind across clusters
    for(uint32_t x=8;x<w;x+=13)for(uint32_t y=0;y<h;++y)if(r.next()%9)g.cost[size_t(y)*w+x]=0;
    return g;
}
// Encodes batches of sweeps until a batch improves nothing; returns sweeps run.
template<class Encode> uint32_t converge(gfx::Device& d,Buffers& b,gfx::BufferHandle counter,Encode&& encode){
    uint32_t total=0;
    for(int batch=0;batch<4000;++batch){
        const uint32_t n=32;
        submit(d,[&]{return encode(n);});
        total+=n;
        if(b.read<uint32_t>(counter,1)[0]==0)return total;
    }
    throw std::runtime_error("GPU relaxation did not converge");
}
inline void runNavigation(gfx::Device& d){
    if(!GpuGridNavigation::supported(d)){std::cout<<"NAV GPU navigation SKIP\n";return;}
    GpuGridNavigation nav;require(nav.initialize(d),"compile navigation kernels",d);
    for(uint32_t sc=0;sc<3;++sc){
        Rng r(200+sc);
        const uint32_t W=sc==0?7:sc==1?96:300,H=sc==0?5:sc==1?64:200;
        const auto g=randomNavGrid(r,W,H,sc==0?10:22);
        std::vector<uint32_t> goals;for(int k=0;k<(sc==2?3:1);++k)goals.push_back(r.next()%g.cells());
        const auto want=gridIntegrationField(g,goals);
        const auto wantDir=gridFlowDirections(g,want);
        std::vector<uint32_t> cost(g.cost.begin(),g.cost.end());
        Buffers b(d);
        GpuNavBuffers nb{b.upload(cost),b.upload(goals),b.make(size_t(g.cells())*4),b.make(16),b.make(size_t(g.cells())*4)};
        GpuNavParams p{};p.info={W,H,g.cells(),uint32_t(goals.size())};
        submit(d,[&]{return nav.encodeFieldInit(d,nb,p);});
        const uint32_t sweeps=converge(d,b,nb.counter,[&](uint32_t n){return nav.encodeFieldSweeps(d,nb,p,n);});
        submit(d,[&]{return nav.encodeDirections(d,nb,p);});
        const auto got=b.read<uint32_t>(nb.values,g.cells());
        const auto dirs=b.read<uint32_t>(nb.dirs,g.cells());
        require(got==want,"GPU integration field equals CPU Dijkstra "+std::to_string(W)+"x"+std::to_string(H),d);
        for(uint32_t c=0;c<g.cells();++c)require(dirs[c]==(wantDir[c]<0?0xffu:uint32_t(wantDir[c])),"GPU flow direction cell "+std::to_string(c),d);
        // HPA* intra-cluster tables
        GridHpa hpa;hpa.build(g,16);
        const auto srcs=gpuHpaSources(hpa,g);
        if(!srcs.empty()){
            Buffers hb(d);
            const uint32_t K=16;
            GpuNavBuffers hbuf{hb.upload(cost),hb.upload(srcs),hb.make(srcs.size()*K*K*4),hb.make(16),{}};
            GpuNavParams hp{};hp.info={W,H,g.cells(),uint32_t(srcs.size())};hp.extra={K,0,0,0};
            submit(d,[&]{return nav.encodeHpaInit(d,hbuf,hp);});
            converge(d,hb,hbuf.counter,[&](uint32_t n){return nav.encodeHpaSweeps(d,hbuf,hp,n);});
            const auto fields=hb.read<uint32_t>(hbuf.values,srcs.size()*K*K);
            const auto tables=gpuHpaTables(hpa,g,fields);
            for(uint32_t c=0;c<tables.size();++c)require(tables[c]==hpa.intraTable(c),"GPU HPA table cluster "+std::to_string(c),d);
        }
        std::cout<<"  nav "<<W<<"x"<<H<<": field + directions bit-exact after "<<sweeps<<" sweeps, HPA tables for "<<srcs.size()<<" entrances bit-exact\n";
    }
    nav.shutdown(d);
    std::cout<<"NAV GPU flow field / HPA* tables parity PASS (bit-identical)\n";
}
} // namespace aiverse::nav::test
