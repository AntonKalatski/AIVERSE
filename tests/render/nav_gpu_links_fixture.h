#pragma once
#include "nav_gpu_grid_fixture.h"
#include "nav_gpu_paths_fixture.h"
#include "nav_gpu_graph_fixture.h"

// NAV stage 2 GPU twins with off-mesh links: grid A* (also without links, the
// scheduler's backend), Theta*, JPS, bidirectional A*, LPA* / D* Lite
// planners (with cell changes and link switches), integration fields, flow
// directions and HPA* tables must equal the CPU searches with the same
// GridLinks bit for bit: costs, expansions, paths and the via-link flags.
namespace aiverse::nav::test {

inline GridLinks gpuRandomLinks(Rng& r,const NavGrid& g,uint32_t count){
    std::vector<GridLink> links;
    for(uint32_t i=0;i<count;++i){
        GridLink l;l.from=openCell(r,g);
        do l.to=openCell(r,g);while(l.to==l.from);
        l.cost=5+r.next()%70;
        l.bidirectional=r.next()%2==0;
        l.enabled=r.next()%5!=0;
        links.push_back(l);
    }
    return GridLinks(g.cells(),links);
}
// Cost words: the grid, then the link section.
inline std::vector<uint32_t> linkedWords(const NavGrid& g,const GridLinks& L,size_t gridWords){
    std::vector<uint32_t> w(gridWords,0);
    for(size_t c=0;c<g.cells()&&c<gridWords;++c)w[c]=g.cost[c];
    const auto sec=L.gpuSection();
    w.insert(w.end(),sec.begin(),sec.end());
    return w;
}
inline std::vector<uint32_t> flagged(const std::vector<uint32_t>& cells,const std::vector<uint32_t>& via){
    std::vector<uint32_t> out(cells);
    for(size_t i=0;i<out.size()&&i<via.size();++i)if(via[i])out[i]|=kGpuPathViaLink;
    return out;
}

inline void runLinkedQueries(gfx::Device& d,GpuGridPathQueries& gq){
    size_t aN=0,thetaN=0,jpsN=0,biN=0,links=0;uint64_t exp=0;
    for(uint32_t sc=0;sc<6;++sc){
        const uint32_t w=20+sc*9,h=16+sc*7;
        const bool weighted=sc%2==1;
        const NavGrid g=makeGrid(w,h,5100+sc,sc==4?8:18,weighted);
        const NavGrid u=makeGrid(w,h,5150+sc,sc==4?8:18,false);
        Rng r(5110+sc);
        const GridLinks L=gpuRandomLinks(r,g,sc==0?0:1+r.next()%14),LU=gpuRandomLinks(r,u,1+r.next()%14);
        const uint32_t Q=24,N=g.cells(),pathCap=N+1,heapCap=gpuPathHeapCapacity(N)+64*uint32_t(L.edgeCount()+LU.edgeCount());
        std::vector<std::array<uint32_t,4>> qs(Q),qu(Q);
        for(uint32_t q=0;q<Q;++q){qs[q]={openCell(r,g),openCell(r,g),0,0};qu[q]={openCell(r,u),openCell(r,u),0,0};}
        auto run=[&](GpuGridPathQueries::Kernel k,const NavGrid& grid,const GridLinks& links,const std::vector<std::array<uint32_t,4>>& qv,bool bi,
                     std::vector<std::array<uint32_t,4>>& res,std::vector<uint32_t>& path){
            Buffers b(d);GpuGridPathBuffers gb;
            gb.cost=b.upload(linkedWords(grid,links,N));gb.queries=b.upload(qv);
            const uint32_t stride=gpuPathScratchStride(N,bi,uint32_t(links.edgeCount()));
            gb.scratch=b.make(size_t(stride)*Q*4);gb.heap=b.make(size_t(heapCap)*(bi?2:1)*Q*16);
            gb.results=b.make(size_t(Q)*16);gb.path=b.make(size_t(pathCap)*Q*4);
            auto p=params(grid,Q,stride,heapCap,pathCap,k==GpuGridPathQueries::JumpPoint?gridUniformCost(grid):0);
            p.extra={0,0,N,uint32_t(links.linkCount())};
            submit(d,[&]{return gq.encodeQueries(d,k,gb,p);});
            res=b.read<std::array<uint32_t,4>>(gb.results,Q);path=b.read<uint32_t>(gb.path,size_t(pathCap)*Q);
        };
        std::vector<std::array<uint32_t,4>> res;std::vector<uint32_t> path;
        auto slice=[&](uint32_t q,uint32_t len){return std::vector<uint32_t>(path.begin()+size_t(q)*pathCap,path.begin()+size_t(q)*pathCap+len);};
        // A*: the sliced CPU query (whole) with and without links
        for(int withLinks=0;withLinks<2;++withLinks){
            const GridLinks none;
            const GridLinks& LL=withLinks?L:none;
            run(GpuGridPathQueries::AStar,g,LL,qs,false,res,path);
            for(uint32_t q=0;q<Q;++q){
                GridAStarQuery c;c.begin(g,qs[q][0],qs[q][1],withLinks?&L:nullptr);
                const GridPath cp=c.run();
                require(!(res[q][3]&6u),"A* GPU overflow",d);
                require(res[q][0]==cp.cost&&res[q][1]==c.expanded(),"A* GPU cost/expansions vs CPU",d);
                require(cp.found()==bool(res[q][3]&1u)&&(!cp.found()||slice(q,res[q][2])==flagged(cp.cells,cp.viaLink)),"A* GPU path + link flags vs CPU",d);
                if(!withLinks){const GridPath ref=gridAStar(g,qs[q][0],qs[q][1]);require(ref.cells==cp.cells&&ref.cost==cp.cost,"A* query vs gridAStar",d);}
                ++aN;exp+=c.expanded();for(uint32_t v:cp.viaLink)links+=v!=0;
            }
        }
        // Theta*
        run(GpuGridPathQueries::ThetaStar,g,L,qs,false,res,path);
        for(uint32_t q=0;q<Q;++q){
            const auto c=gridThetaStar(g,qs[q][0],qs[q][1],0,&L);
            require(!(res[q][3]&6u),"Theta* links GPU overflow",d);
            require(res[q][0]==c.cost&&res[q][1]==c.expanded,"Theta* links GPU cost/expansions vs CPU",d);
            require(c.found()==bool(res[q][3]&1u)&&(!c.found()||slice(q,res[q][2])==flagged(c.vertices,c.viaLink)),"Theta* links GPU vertices vs CPU",d);
            ++thetaN;exp+=c.expanded;
        }
        // JPS on the uniform grid: jump points with link flags
        run(GpuGridPathQueries::JumpPoint,u,LU,qu,false,res,path);
        for(uint32_t q=0;q<Q;++q){
            const auto c=gridJumpPointSearch(u,qu[q][0],qu[q][1],0,&LU);
            require(!(res[q][3]&6u),"JPS links GPU overflow",d);
            require(res[q][0]==c.cost&&res[q][1]==c.expanded,"JPS links GPU cost/expansions vs CPU",d);
            if(c.found()){
                std::vector<uint32_t> want;size_t ci=0;
                for(uint32_t jp:c.jumpPoints){while(c.cells[ci]!=jp)++ci;want.push_back(jp|(c.viaLink[ci]?kGpuPathViaLink:0u));}
                require(slice(q,res[q][2])==want,"JPS links GPU jump points vs CPU",d);
            }else require(!(res[q][3]&1u),"JPS links GPU found flag",d);
            ++jpsN;exp+=c.expanded;
        }
        // bidirectional A*
        run(GpuGridPathQueries::Bidirect,g,L,qs,true,res,path);
        for(uint32_t q=0;q<Q;++q){
            const auto c=gridBidirectionalAStar(g,qs[q][0],qs[q][1],0,&L);
            require(!(res[q][3]&6u),"bidirectional links GPU overflow",d);
            require(res[q][0]==c.cost&&res[q][1]==c.expanded,"bidirectional links GPU cost/expansions vs CPU",d);
            const auto want=L.empty()?c.nodes:flagged(c.nodes,c.viaLink);
            require(c.found()==bool(res[q][3]&1u)&&(!c.found()||slice(q,res[q][2])==want),"bidirectional links GPU nodes vs CPU",d);
            ++biN;exp+=c.expanded;
        }
    }
    std::cout<<"NAV GPU off-mesh link queries parity PASS (A* "<<aN<<", Theta* "<<thetaN<<", JPS "<<jpsN<<", bidirectional "<<biN
             <<"; "<<exp<<" expansions, "<<links<<" link steps bit-identical)\n";
}

inline void runLinkedPlanners(gfx::Device& d,GpuGridPathQueries& gq){
    size_t rounds=0,planners=0,toggles=0;uint64_t pops=0;
    for(uint32_t sc=0;sc<2;++sc){
        const uint32_t w=22+sc*14,h=18+sc*8;
        const NavGrid base=makeGrid(w,h,5200+sc,15,sc==1);
        Rng r(5210+sc);
        const GridLinks L=gpuRandomLinks(r,base,6+r.next()%6);
        const uint32_t Pn=12,N=base.cells(),stride=gpuPlannerStride(N,uint32_t(L.linkCount()),uint32_t(L.edgeCount()));
        const uint32_t heapCap=64*N+64,pathCap=N+1;
        std::vector<std::array<uint32_t,4>> pl(Pn);
        std::vector<NavGrid> grids(Pn,base);
        std::vector<GridIncrementalPlanner> cpu(Pn);
        for(uint32_t k=0;k<Pn;++k){
            pl[k]={openCell(r,base),openCell(r,base),k%2,0};
            cpu[k].reset(grids[k],pl[k][0],pl[k][1],k%2==1,&L);
        }
        Buffers b(d);GpuGridPathBuffers gb;
        gb.base=b.upload(gridWords(base));gb.queries=b.upload(pl);
        std::vector<uint32_t> costWords(size_t(N)*Pn,0);
        {const auto sec=L.gpuSection();costWords.insert(costWords.end(),sec.begin(),sec.end());}
        gb.cost=b.upload(costWords);gb.scratch=b.make(size_t(stride)*Pn*4);gb.heap=b.make(size_t(heapCap)*Pn*16);
        gb.results=b.make(size_t(Pn)*16);gb.path=b.make(size_t(pathCap)*Pn*4);
        auto p=params(base,Pn,stride,heapCap,pathCap,0);
        const uint32_t lb=N*Pn,nl=uint32_t(L.linkCount());
        p.extra={0,0,lb,nl};
        submit(d,[&]{return gq.encodePlannerInit(d,gb,p);});
        for(uint32_t round=0;round<8;++round){
            p.extra={0,0,lb,nl};
            submit(d,[&]{return gq.encodePlannerCompute(d,gb,p);});
            auto res=b.read<std::array<uint32_t,4>>(gb.results,Pn);
            for(uint32_t k=0;k<Pn;++k){
                const uint32_t before=cpu[k].stats().expanded,c=cpu[k].compute();
                require(!(res[k][3]&2u),"linked planner GPU heap overflow",d);
                require(res[k][0]==c&&res[k][1]==cpu[k].stats().expanded-before,"linked planner GPU compute vs CPU",d);
                pops+=res[k][1];
            }
            const auto st=b.read<uint32_t>(gb.scratch,size_t(stride)*Pn);
            for(uint32_t k=0;k<Pn;++k){
                const uint32_t* s=st.data()+size_t(k)*stride;
                require(s[0]==cpu[k].root()&&s[1]==cpu[k].target()&&s[2]==cpu[k].km()&&s[5]==cpu[k].stats().expanded&&s[6]==cpu[k].stats().updated,
                        "linked planner GPU header vs CPU",d);
                require(std::equal(cpu[k].gValues().begin(),cpu[k].gValues().end(),s+8)&&
                        std::equal(cpu[k].rhsValues().begin(),cpu[k].rhsValues().end(),s+8+N),"linked planner GPU g/rhs vs CPU",d);
            }
            p.extra={0,round+1,lb,nl};
            submit(d,[&]{return gq.encodePlannerPath(d,gb,p);});
            res=b.read<std::array<uint32_t,4>>(gb.results,Pn);
            const auto path=b.read<uint32_t>(gb.path,size_t(pathCap)*Pn);
            for(uint32_t k=0;k<Pn;++k){
                const auto cp=cpu[k].path();
                const auto want=flagged(cp,cpu[k].pathViaLink());
                require(res[k][2]==cp.size()&&std::equal(want.begin(),want.end(),path.begin()+size_t(k)*pathCap),"linked planner GPU path vs CPU",d);
                if(k%2==0&&cp.size()>2)cpu[k].moveStart(cp[std::min<size_t>(cp.size()-1,1+(round+k)%4)]);
            }
            // cell changes and link switches, in one ordered list
            std::vector<std::array<uint32_t,2>> ch;
            for(int c=0;c<8;++c){
                if(c%3==2){const uint32_t li=r.next()%nl;ch.push_back({kGpuPlannerLinkChange|li,r.next()%2});continue;}
                const uint32_t cell=r.next()%N;
                bool endpoint=false;
                for(uint32_t k=0;k<Pn;++k)endpoint|=cell==cpu[k].root()||cell==cpu[k].target();
                if(endpoint)continue;
                ch.push_back({cell,r.next()%3==0?0u:1u+r.next()%(sc==1?4u:1u)});
            }
            for(uint32_t k=0;k<Pn;++k)for(auto c:ch){
                if(c[0]&kGpuPlannerLinkChange){cpu[k].setLinkEnabled(c[0]&~kGpuPlannerLinkChange,c[1]!=0);if(k==0)++toggles;}
                else cpu[k].setCell(c[0],uint8_t(c[1]));
            }
            Buffers cb(d);gb.changes=cb.upload(ch);
            p.extra={uint32_t(ch.size()),0,lb,nl};
            submit(d,[&]{return gq.encodePlannerChanges(d,gb,p);});
            ++rounds;
        }
        planners+=Pn;
    }
    std::cout<<"NAV GPU off-mesh link LPA*/D* Lite parity PASS ("<<planners<<" planners, "<<rounds<<" rounds, "<<toggles
             <<" link switches, "<<pops<<" pops; g/rhs/keys/paths bit-identical)\n";
}

inline void runLinkedFields(gfx::Device& d){
    if(!GpuGridNavigation::supported(d)){std::cout<<"NAV GPU linked fields SKIP\n";return;}
    GpuGridNavigation nav;require(nav.initialize(d),"compile navigation kernels",d);
    size_t cells=0,tables=0;
    for(uint32_t sc=0;sc<3;++sc){
        Rng r(5300+sc);
        const uint32_t W=sc==0?9:sc==1?60:140,H=sc==0?7:sc==1?40:90;
        const auto g=randomNavGrid(r,W,H,18);
        const GridLinks L=gpuRandomLinks(r,g,3+r.next()%20);
        std::vector<uint32_t> goals{openCell(r,g)};
        const auto want=gridIntegrationField(g,goals,&L);
        const auto wantDir=gridFlowDirectionsLinked(g,want,L);
        Buffers b(d);
        GpuNavBuffers nb{b.upload(linkedWords(g,L,g.cells())),b.upload(goals),b.make(size_t(g.cells())*4),b.make(16),b.make(size_t(g.cells())*4)};
        GpuNavParams p{};p.info={W,H,g.cells(),uint32_t(goals.size())};p.extra={0,g.cells(),1,0};
        submit(d,[&]{return nav.encodeFieldInit(d,nb,p);});
        converge(d,b,nb.counter,[&](uint32_t n){return nav.encodeFieldSweeps(d,nb,p,n);});
        submit(d,[&]{return nav.encodeDirections(d,nb,p);});
        require(b.read<uint32_t>(nb.values,g.cells())==want,"GPU linked integration field vs CPU",d);
        require(b.read<uint32_t>(nb.dirs,g.cells())==wantDir,"GPU linked flow directions vs CPU",d);
        cells+=g.cells();
        // HPA* with link nodes: tables equal the CPU's
        GridHpa hpa;hpa.build(g,12,true,&L);
        const auto srcs=gpuHpaSources(hpa,g);
        if(!srcs.empty()){
            Buffers hb(d);const uint32_t K=12;
            std::vector<uint32_t> cost(g.cost.begin(),g.cost.end());
            GpuNavBuffers hbuf{hb.upload(cost),hb.upload(srcs),hb.make(srcs.size()*K*K*4),hb.make(16),{}};
            GpuNavParams hp{};hp.info={W,H,g.cells(),uint32_t(srcs.size())};hp.extra={K,0,0,0};
            submit(d,[&]{return nav.encodeHpaInit(d,hbuf,hp);});
            converge(d,hb,hbuf.counter,[&](uint32_t n){return nav.encodeHpaSweeps(d,hbuf,hp,n);});
            const auto got=gpuHpaTables(hpa,g,hb.read<uint32_t>(hbuf.values,srcs.size()*K*K));
            for(uint32_t c=0;c<got.size();++c){require(got[c]==hpa.intraTable(c),"GPU HPA* table with link nodes vs CPU",d);++tables;}
        }
    }
    nav.shutdown(d);
    std::cout<<"NAV GPU off-mesh link fields parity PASS ("<<cells<<" cells of integration field + flow directions, "<<tables<<" HPA* cluster tables with link nodes)\n";
}

// Graph searches take links through GraphWithLinks: the GPU graph twin over the packed adapter equals buildGraphFlow.
inline void runLinkedGraphs(gfx::Device& d){
    if(!GpuGraphSearch::supported(d)){std::cout<<"NAV GPU linked graph SKIP\n";return;}
    GpuGraphSearch gs;require(gs.initialize(d),"compile graph search kernels",d);
    size_t nodes=0;
    for(uint32_t sc=0;sc<3;++sc){
        const auto g=makeGpuTestGraph(40+sc*30,30+sc*20,5400+sc,sc%2==0);
        Rng r(5410+sc);
        std::vector<GridLink> ls;
        for(int k=0;k<12;++k){GridLink l;l.from=r.next()%uint32_t(g.size());l.to=r.next()%uint32_t(g.size());if(l.to==l.from)continue;l.cost=1+r.next()%90;l.bidirectional=r.next()%2;l.enabled=r.next()%4!=0;ls.push_back(l);}
        const GridLinks L(uint32_t(g.size()),ls);
        const auto lg=withLinks(g,L);
        std::vector<uint32_t> goals{r.next()%uint32_t(g.size())};
        const auto cpu=buildGraphFlow(lg,goals,uint32_t(g.size())+1);
        const auto pk=packGpuGraph(lg,goals);
        if(pk.goals.empty())continue;
        Buffers b(d);
        GpuGraphBuffers gb{b.upload(pk.first),b.upload(pk.edges),b.upload(pk.goals),b.make(g.size()*4),b.make(g.size()*4),b.make(16)};
        GpuGraphParams p{};p.info={uint32_t(g.size()),uint32_t(pk.edges.size()),uint32_t(pk.goals.size()),0};
        submit(d,[&]{return gs.encodeInit(d,gb,p);});
        for(int batch=0;batch<4096;++batch){submit(d,[&]{return gs.encodeSweeps(d,gb,p,32);});if(b.read<uint32_t>(gb.counter,1)[0]==0)break;}
        submit(d,[&]{return gs.encodeNext(d,gb,p);});
        require(b.read<uint32_t>(gb.values,g.size())==cpu.values&&b.read<uint32_t>(gb.next,g.size())==cpu.next,"GPU graph with links vs buildGraphFlow",d);
        nodes+=g.size();
    }
    gs.shutdown(d);
    std::cout<<"NAV GPU off-mesh link graph parity PASS ("<<nodes<<" nodes, distances and next bit-identical)\n";
}

inline void runLinks(gfx::Device& d){
    runLinkedGraphs(d);
    if(GpuGridPathQueries::supported(d)){
        GpuGridPathQueries gq;require(gq.initialize(d),"compile grid path query kernels",d);
        runLinkedQueries(d,gq);
        runLinkedPlanners(d,gq);
        gq.shutdown(d);
    }else std::cout<<"NAV GPU off-mesh link queries SKIP\n";
    runLinkedFields(d);
}
} // namespace aiverse::nav::test
