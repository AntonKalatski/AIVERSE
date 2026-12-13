#pragma once
#include "spatium_gpu45_common.h"
#include "engine/nav/GpuGridPathQueries.h"

// NAV GPU twins of the grid searches: every result must equal the
// CPU reference bit for bit (costs, expansions, paths, planner labels).
namespace aiverse::nav::test {
using spatial::test45::Buffers;
using spatial::test45::Rng;
using spatial::test45::require;
using spatial::test45::submit;

inline NavGrid makeGrid(uint32_t w,uint32_t h,uint32_t seed,uint32_t wallPct,bool weighted){
    Rng r(seed);NavGrid g(w,h,1);
    for(auto& c:g.cost)c=r.next()%100<wallPct?0:uint8_t(weighted?1+r.next()%4:1);
    for(uint32_t k=0;k<w*h/200;++k){
        const uint32_t x=r.next()%w,y=r.next()%h,len=3+r.next()%12;const bool hor=r.next()%2;
        for(uint32_t i=0;i<len;++i){const uint32_t cx=hor?x+i:x,cy=hor?y:y+i;if(cx<w&&cy<h)g.cost[size_t(cy)*w+cx]=0;}
    }
    return g;
}
inline uint32_t openCell(Rng& r,const NavGrid& g){for(;;){const uint32_t c=r.next()%g.cells();if(g.cost[c])return c;}}
inline std::vector<uint32_t> gridWords(const NavGrid& g){return std::vector<uint32_t>(g.cost.begin(),g.cost.end());}
inline GpuGridPathParams params(const NavGrid& g,uint32_t queries,uint32_t stride,uint32_t heap,uint32_t pathCap,uint32_t aux=0){
    GpuGridPathParams p;p.info={g.width,g.height,queries,g.cells()};p.caps={stride,heap,pathCap,aux};return p;
}

inline void runPathQueries(gfx::Device& d,GpuGridPathQueries& gq){
    size_t thetaN=0,jpsN=0,biN=0,pullN=0,found=0;
    uint64_t exp=0;
    for(uint32_t sc=0;sc<4;++sc){
        const uint32_t w=24+sc*20,h=20+sc*14;
        const bool weighted=sc%2==1;
        const NavGrid g=makeGrid(w,h,4600+sc,sc==2?8:20,weighted);
        const NavGrid u=makeGrid(w,h,4650+sc,sc==2?8:20,false);   // uniform grid for JPS
        Rng r(4610+sc);
        const uint32_t Q=24;
        std::vector<std::array<uint32_t,4>> qs(Q),qu(Q);
        for(uint32_t q=0;q<Q;++q){
            const uint32_t budget=q%7==3?40u:0u;
            qs[q]={openCell(r,g),q%9==0?0u:openCell(r,g),budget,0};if(q%9==0)qs[q][1]=qs[q][0];
            qu[q]={openCell(r,u),openCell(r,u),budget,0};
        }
        const uint32_t N=g.cells(),pathCap=N+1,heapCap=gpuPathHeapCapacity(N);
        auto runKernel=[&](GpuGridPathQueries::Kernel k,const NavGrid& grid,const std::vector<std::array<uint32_t,4>>& qv,bool bi,
                           std::vector<std::array<uint32_t,4>>& res,std::vector<uint32_t>& path){
            Buffers b(d);GpuGridPathBuffers gb;
            gb.cost=b.upload(gridWords(grid));gb.queries=b.upload(qv);
            const uint32_t stride=gpuPathScratchStride(N,bi);
            gb.scratch=b.make(size_t(stride)*Q*4);gb.heap=b.make(size_t(heapCap)*(bi?2:1)*Q*16);
            gb.results=b.make(size_t(Q)*16);gb.path=b.make(size_t(pathCap)*Q*4);
            const auto p=params(grid,Q,stride,heapCap,pathCap,k==GpuGridPathQueries::JumpPoint?gridUniformCost(grid):0);
            submit(d,[&]{return gq.encodeQueries(d,k,gb,p);});
            res=b.read<std::array<uint32_t,4>>(gb.results,Q);path=b.read<uint32_t>(gb.path,size_t(pathCap)*Q);
        };
        std::vector<std::array<uint32_t,4>> res;std::vector<uint32_t> path;
        auto slice=[&](uint32_t q,uint32_t len){return std::vector<uint32_t>(path.begin()+size_t(q)*pathCap,path.begin()+size_t(q)*pathCap+len);};
        // Theta* (passability of g)
        runKernel(GpuGridPathQueries::ThetaStar,g,qs,false,res,path);
        for(uint32_t q=0;q<Q;++q){
            const auto c=gridThetaStar(g,qs[q][0],qs[q][1],qs[q][2]);
            require(!(res[q][3]&6u),"Theta* GPU overflow",d);
            require(res[q][0]==c.cost&&res[q][1]==c.expanded,"Theta* GPU cost/expansions vs CPU",d);
            require(c.found()==bool(res[q][3]&1u)&&(!c.found()||slice(q,res[q][2])==c.vertices),"Theta* GPU vertices vs CPU",d);
            ++thetaN;found+=c.found();exp+=c.expanded;
        }
        // JPS on the uniform grid, and the weighted grid must report not uniform
        runKernel(GpuGridPathQueries::JumpPoint,u,qu,false,res,path);
        for(uint32_t q=0;q<Q;++q){
            const auto c=gridJumpPointSearch(u,qu[q][0],qu[q][1],qu[q][2]);
            require(!(res[q][3]&6u),"JPS GPU overflow",d);
            require(res[q][0]==c.cost&&res[q][1]==c.expanded,"JPS GPU cost/expansions vs CPU",d);
            require(c.found()==bool(res[q][3]&1u)&&(!c.found()||slice(q,res[q][2])==c.jumpPoints),"JPS GPU jump points vs CPU",d);
            ++jpsN;found+=c.found();exp+=c.expanded;
        }
        if(weighted){
            runKernel(GpuGridPathQueries::JumpPoint,g,qs,false,res,path);
            for(uint32_t q=0;q<Q;++q)require(res[q][3]==kGpuPathNotUniform&&!gridJumpPointSearch(g,qs[q][0],qs[q][1]).uniform,"JPS GPU weighted grid flag",d);
        }
        // bidirectional A*
        runKernel(GpuGridPathQueries::Bidirect,g,qs,true,res,path);
        for(uint32_t q=0;q<Q;++q){
            const auto c=gridBidirectionalAStar(g,qs[q][0],qs[q][1],qs[q][2]);
            require(!(res[q][3]&6u),"bidirectional GPU overflow",d);
            require(res[q][0]==c.cost&&res[q][1]==c.expanded,"bidirectional GPU cost/expansions vs CPU",d);
            require(c.found()==bool(res[q][3]&1u)&&(!c.found()||slice(q,res[q][2])==c.nodes),"bidirectional GPU nodes vs CPU",d);
            ++biN;found+=c.found();exp+=c.expanded;
        }
        // string pulling of A* cell paths with three windows
        {
            std::vector<uint32_t> cells;std::vector<std::array<uint32_t,4>> pq;std::vector<std::vector<uint32_t>> want;
            for(uint32_t q=0;q<Q;++q){
                const auto a=gridAStar(g,qs[q][0],qs[q][1]);
                if(!a.found())continue;
                const uint32_t window=q%3==0?3u:q%3==1?48u:0xffffffffu;
                pq.push_back({uint32_t(cells.size()),uint32_t(a.cells.size()),window,0});
                cells.insert(cells.end(),a.cells.begin(),a.cells.end());
                want.push_back(gridStringPull(g,a.cells,window));
            }
            if(!pq.empty()){
                Buffers b(d);GpuGridPathBuffers gb;
                const uint32_t P=uint32_t(pq.size()),cap=N+1;
                gb.cost=b.upload(gridWords(g));gb.queries=b.upload(pq);gb.cells=b.upload(cells);
                gb.results=b.make(size_t(P)*16);gb.path=b.make(size_t(cap)*P*4);
                submit(d,[&]{return gq.encodePull(d,gb,params(g,P,0,0,cap));});
                const auto rr=b.read<std::array<uint32_t,4>>(gb.results,P);const auto pp=b.read<uint32_t>(gb.path,size_t(cap)*P);
                for(uint32_t q=0;q<P;++q){
                    require(rr[q][3]==1u,"string pull GPU status",d);
                    require(std::vector<uint32_t>(pp.begin()+size_t(q)*cap,pp.begin()+size_t(q)*cap+rr[q][2])==want[q],"string pull GPU vs CPU",d);
                    ++pullN;
                }
            }
        }
    }
    std::cout<<"NAV GPU grid path queries parity PASS (Theta* "<<thetaN<<", JPS "<<jpsN<<", bidirectional "<<biN
             <<", string pulls "<<pullN<<"; "<<found<<" paths, "<<exp<<" expansions bit-identical)\n";
}

// LPA* and D* Lite planners: the GPU keeps one planner per thread across rounds
// of cell changes, computes and robot moves; labels must equal the CPU's.
inline void runPlanners(gfx::Device& d,GpuGridPathQueries& gq){
    size_t rounds=0,planners=0;uint64_t pops=0;
    for(uint32_t sc=0;sc<2;++sc){
        const uint32_t w=28+sc*16,h=22+sc*10;
        const NavGrid base=makeGrid(w,h,4700+sc,15,sc==1);
        Rng r(4710+sc);
        const uint32_t Pn=16,N=base.cells(),stride=gpuPlannerStride(N),heapCap=64*N+64,pathCap=N+1;
        std::vector<std::array<uint32_t,4>> pl(Pn);
        std::vector<NavGrid> grids(Pn,base);
        std::vector<GridIncrementalPlanner> cpu(Pn);
        for(uint32_t k=0;k<Pn;++k){
            pl[k]={openCell(r,base),openCell(r,base),k%2,0};
            cpu[k].reset(grids[k],pl[k][0],pl[k][1],k%2==1);
        }
        Buffers b(d);GpuGridPathBuffers gb;
        gb.base=b.upload(gridWords(base));gb.queries=b.upload(pl);
        gb.cost=b.make(size_t(N)*Pn*4);gb.scratch=b.make(size_t(stride)*Pn*4);gb.heap=b.make(size_t(heapCap)*Pn*16);
        gb.results=b.make(size_t(Pn)*16);gb.path=b.make(size_t(pathCap)*Pn*4);
        auto p=params(base,Pn,stride,heapCap,pathCap,0);
        submit(d,[&]{return gq.encodePlannerInit(d,gb,p);});
        for(uint32_t round=0;round<8;++round){
            // compute
            p.extra={0,0,0,0};
            submit(d,[&]{return gq.encodePlannerCompute(d,gb,p);});
            auto res=b.read<std::array<uint32_t,4>>(gb.results,Pn);
            for(uint32_t k=0;k<Pn;++k){
                const uint32_t before=cpu[k].stats().expanded,c=cpu[k].compute();
                require(!(res[k][3]&2u),"planner GPU heap overflow",d);
                require(res[k][0]==c&&res[k][1]==cpu[k].stats().expanded-before,"planner GPU compute vs CPU",d);
                pops+=res[k][1];
            }
            const auto st=b.read<uint32_t>(gb.scratch,size_t(stride)*Pn);
            for(uint32_t k=0;k<Pn;++k){
                const uint32_t* s=st.data()+size_t(k)*stride;
                require(s[0]==cpu[k].root()&&s[1]==cpu[k].target()&&s[2]==cpu[k].km()&&s[5]==cpu[k].stats().expanded&&s[6]==cpu[k].stats().updated,
                        "planner GPU header vs CPU",d);
                require(std::equal(cpu[k].gValues().begin(),cpu[k].gValues().end(),s+8)&&
                        std::equal(cpu[k].rhsValues().begin(),cpu[k].rhsValues().end(),s+8+N),"planner GPU g/rhs vs CPU",d);
            }
            // path (+ D* Lite robot move)
            p.extra={0,round+1,0,0};
            submit(d,[&]{return gq.encodePlannerPath(d,gb,p);});
            res=b.read<std::array<uint32_t,4>>(gb.results,Pn);
            const auto path=b.read<uint32_t>(gb.path,size_t(pathCap)*Pn);
            for(uint32_t k=0;k<Pn;++k){
                const auto cp=cpu[k].path();
                require(res[k][2]==cp.size()&&std::equal(cp.begin(),cp.end(),path.begin()+size_t(k)*pathCap),"planner GPU path vs CPU",d);
                if(k%2==0&&cp.size()>2)cpu[k].moveStart(cp[std::min<size_t>(cp.size()-1,1+(round+k)%4)]);
            }
            // a burst of cell changes, applied in order by every planner
            std::vector<std::array<uint32_t,2>> ch;
            for(int c=0;c<8;++c){
                const uint32_t cell=r.next()%N;
                bool endpoint=false;
                for(uint32_t k=0;k<Pn;++k)endpoint|=cell==cpu[k].root()||cell==cpu[k].target();
                if(endpoint)continue;
                ch.push_back({cell,r.next()%3==0?0u:1u+r.next()%(sc==1?4u:1u)});
            }
            if(!ch.empty()){
                for(uint32_t k=0;k<Pn;++k)for(auto c:ch)cpu[k].setCell(c[0],uint8_t(c[1]));
                Buffers cb(d);gb.changes=cb.upload(ch);
                p.extra={uint32_t(ch.size()),0,0,0};
                submit(d,[&]{return gq.encodePlannerChanges(d,gb,p);});
            }
            ++rounds;
        }
        planners+=Pn;
    }
    std::cout<<"NAV GPU LPA*/D* Lite planner parity PASS ("<<planners<<" planners, "<<rounds<<" rounds, "<<pops
             <<" pops; g/rhs/keys bit-identical)\n";
}

inline void runPathQueryTwins(gfx::Device& d){
    if(!GpuGridPathQueries::supported(d)){std::cout<<"NAV GPU grid path queries SKIP\n";return;}
    GpuGridPathQueries gq;require(gq.initialize(d),"compile grid path query kernels",d);
    runPathQueries(d,gq);
    runPlanners(d,gq);
    gq.shutdown(d);
}
} // namespace aiverse::nav::test
