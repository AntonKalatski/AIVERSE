#pragma once
#include "spatium_gpu45_common.h"
#include "engine/nav/GpuGraphSearch.h"

namespace aiverse::nav::test {
using spatial::test45::Buffers;
using spatial::test45::Rng;
using spatial::test45::require;
using spatial::test45::submit;
// Directed test graph: a grid with weighted (8- or 4-) neighbour edges plus random one-way shortcuts.
struct GpuTestGraph {
    std::vector<std::vector<GraphEdge>> out;
    std::vector<uint8_t> pass;
    size_t size()const{return out.size();}
    bool passable(uint32_t n)const{return n<pass.size()&&pass[n];}
    void neighbors(uint32_t n,std::vector<GraphEdge>& e)const{if(passable(n))e=out[n];else e.clear();}   // walls have no edges
};
inline GpuTestGraph makeGpuTestGraph(uint32_t w,uint32_t h,uint32_t seed,bool diag){
    Rng r(seed);GpuTestGraph g;g.out.resize(size_t(w)*h);g.pass.resize(g.out.size());
    std::vector<uint32_t> cost(g.out.size());
    for(size_t i=0;i<cost.size();++i){cost[i]=r.next()%6==0?0u:1u+r.next()%(seed%2?1u:5u);g.pass[i]=cost[i]!=0;}
    static const int dx[8]={1,-1,0,0,1,1,-1,-1},dy[8]={0,0,1,-1,1,-1,1,-1};
    for(uint32_t y=0;y<h;++y)for(uint32_t x=0;x<w;++x){
        const uint32_t v=y*w+x;
        for(int k=0;k<(diag?8:4);++k){
            const int nx=int(x)+dx[k],ny=int(y)+dy[k];
            if(nx<0||ny<0||nx>=int(w)||ny>=int(h))continue;
            const uint32_t u=uint32_t(ny)*w+uint32_t(nx);
            if(cost[u])g.out[v].push_back({u,cost[u]*(k>=4?14u:10u)});
        }
        if(r.next()%9==0){const uint32_t to=r.next()%uint32_t(g.out.size());if(cost[to])g.out[v].push_back({to,5u+r.next()%400u});}   // one-way shortcut
    }
    return g;
}
inline void runGraphSearch(gfx::Device& d){
    if(!GpuGraphSearch::supported(d)){std::cout<<"NAV GPU graph search SKIP\n";return;}
    GpuGraphSearch gs;require(gs.initialize(d),"compile graph search kernels",d);
    size_t nodes=0,reached=0,routes=0;uint32_t maxBatches=0;
    for(uint32_t sc=0;sc<4;++sc){
        const uint32_t w=sc==3?256:64+sc*40,h=sc==3?192:48+sc*16;
        const auto g=makeGpuTestGraph(w,h,4700+sc,sc%2==0);
        Rng r(4800+sc);
        std::vector<uint32_t> goals;
        for(uint32_t k=0;k<1+sc;++k)goals.push_back(r.next()%uint32_t(g.size()));
        const auto cpu=buildGraphFlow(g,goals,uint32_t(g.size())+1);
        const auto pk=packGpuGraph(g,goals);
        if(pk.goals.empty())continue;
        Buffers b(d);
        GpuGraphBuffers gb{b.upload(pk.first),b.upload(pk.edges),b.upload(pk.goals),b.make(g.size()*4),b.make(g.size()*4),b.make(16)};
        GpuGraphParams p{};p.info={uint32_t(g.size()),uint32_t(pk.edges.size()),uint32_t(pk.goals.size()),0};
        submit(d,[&]{return gs.encodeInit(d,gb,p);});
        uint32_t batches=0;
        for(;batches<4096;++batches){
            submit(d,[&]{return gs.encodeSweeps(d,gb,p,32);});
            if(b.read<uint32_t>(gb.counter,1)[0]==0)break;
        }
        require(batches<4096,"GPU graph search converged",d);
        submit(d,[&]{return gs.encodeNext(d,gb,p);});
        const auto values=b.read<uint32_t>(gb.values,g.size()),next=b.read<uint32_t>(gb.next,g.size());
        for(size_t i=0;i<g.size();++i){
            require(values[i]==cpu.values[i],"GPU graph distance node "+std::to_string(i),d);
            require(next[i]==cpu.next[i],"GPU graph next node "+std::to_string(i),d);
            reached+=values[i]!=GraphFlow::kUnreachable;
        }
        // Single-goal fields equal the A*/Dijkstra route costs.
        if(pk.goals.size()==1)for(int q=0;q<200;++q){
            const uint32_t s=r.next()%uint32_t(g.size());
            const auto route=findGraphDijkstra(g,s,pk.goals[0],uint32_t(g.size())+1);
            require(route.reached==(values[s]!=GraphFlow::kUnreachable&&g.passable(s)),"GPU graph field vs Dijkstra reachability",d);
            if(route.reached){require(route.cost==values[s],"GPU graph field vs Dijkstra cost",d);++routes;}
        }
        nodes+=g.size();maxBatches=std::max(maxBatches,batches+1);
    }
    gs.shutdown(d);
    std::cout<<"NAV GPU graph search parity PASS ("<<nodes<<" nodes, "<<reached<<" reached, distances and next bit-identical to buildGraphFlow, "
             <<routes<<" Dijkstra routes equal, <= "<<maxBatches<<" batches of 32 sweeps)\n";
}
} // namespace aiverse::nav::test
