#pragma once
// SPATIUM stage 47 GPU twins: R-tree queries, multi-level hash grid queries and
// continuous collision (swept contacts), each against its CPU reference.
#include "spatium_gpu45_common.h"
#include <algorithm>
#include "engine/spatial/GpuHierarchicalGrid.h"
#include "engine/spatial/GpuRTree.h"
#include "engine/spatial/GpuSweptContacts.h"

namespace aiverse::spatial::test47 {
using test45::Buffers;using test45::Rng;using test45::require;using test45::submit;
using Box=std::array<std::array<int32_t,4>,2>;

inline std::vector<uint32_t> rowsFromCpu(const std::vector<std::vector<uint32_t>>& lists,uint32_t cap){
    std::vector<uint32_t> rows(lists.size()*(cap+1),0);
    for(std::size_t q=0;q<lists.size();++q){
        rows[q*(cap+1)]=uint32_t(lists[q].size());
        for(std::size_t k=0;k<lists[q].size()&&k<cap;++k)rows[q*(cap+1)+1+k]=lists[q][k];
    }
    return rows;
}
inline std::vector<Box> randomQueries(Rng& r,uint32_t count,int32_t extent,int32_t maxSize){
    std::vector<Box> qs(count);
    for(auto& q:qs)for(int a=0;a<3;++a){q[0][a]=r.range(-extent,extent);q[1][a]=q[0][a]+r.range(0,maxSize);}
    return qs;
}

inline void rtreeCase(gfx::Device& d,GpuRTreeQuery& gq,uint32_t n,uint32_t queries,int32_t extent,int32_t size,bool bulk,uint32_t seed){
    Rng r(seed);
    RTree<3,uint32_t> tree;
    std::vector<std::pair<uint32_t,RTree<3,uint32_t>::Bounds>> items;
    for(uint32_t id=0;id<n;++id){
        RTree<3,uint32_t>::Bounds b;
        for(int a=0;a<3;++a){b.min[a]=r.range(-extent,extent);b.max[a]=b.min[a]+r.range(0,size);}
        items.push_back({id*3+1,b});
    }
    if(bulk)tree.bulkLoad(items);
    else{for(auto& [id,b]:items)tree.upsert(id,b);for(uint32_t k=0;k<n/4;++k)tree.erase(items[r.next()%n].first);}
    GpuLoosePacket pk;require(packGpuRTree(tree,pk),"pack R-tree",d);
    const auto qs=randomQueries(r,queries,extent,size*4);
    const uint32_t cap=256;
    std::vector<std::vector<uint32_t>> want(queries);
    for(uint32_t q=0;q<queries;++q){
        RTree<3,uint32_t>::Bounds b;for(int a=0;a<3;++a){b.min[a]=qs[q][0][a];b.max[a]=qs[q][1][a];}
        tree.query(b,want[q]);
    }
    Buffers bf(d);
    auto nodes=bf.upload(pk.nodes),children=bf.upload(pk.children),entries=bf.upload(pk.entries),qb=bf.upload(qs);
    auto rows=bf.upload(std::vector<uint32_t>(size_t(queries)*(cap+1),0));   // unused slots stay 0
    GpuLooseParams p{};p.info={queries,cap,uint32_t(pk.nodes.size()),0};
    submit(d,[&]{return gq.query(d,nodes,children,entries,qb,rows,p);});
    const auto got=bf.read<uint32_t>(rows,size_t(queries)*(cap+1)),expect=rowsFromCpu(want,cap);
    std::string where;
    for(std::size_t k=0;k<got.size()&&where.empty();++k)if(got[k]!=expect[k])
        where=" first difference: query "+std::to_string(k/(cap+1))+" slot "+std::to_string(k%(cap+1))+" gpu "+std::to_string(got[k])+
              " cpu "+std::to_string(expect[k])+" (cpu count "+std::to_string(expect[k/(cap+1)*(cap+1)])+")";
    require(where.empty(),"GPU R-tree query equals RTree::query n="+std::to_string(n)+where,d);
}
inline void runRTree(gfx::Device& d){
    if(!GpuRTreeQuery::supported(d)){std::cout<<"SPATIUM GPU R-tree SKIP (unsupported)\n";return;}
    GpuRTreeQuery q;require(q.initialize(d),"compile R-tree kernel",d);
    rtreeCase(d,q,1,16,10,3,true,1);
    rtreeCase(d,q,500,512,1000,40,false,2);
    rtreeCase(d,q,20000,2048,100000,800,true,3);
    rtreeCase(d,q,8000,1024,60,6,false,4);            // dense overlaps, many results
    q.shutdown(d);
    std::cout<<"SPATIUM GPU R-tree parity PASS (bit-identical to RTree::query)\n";
}

inline void gridCase(gfx::Device& d,GpuHierarchicalGrid& gq,uint32_t n,uint32_t queries,int32_t extent,int64_t base,uint32_t seed){
    Rng r(seed);
    lib::algorithms::HierarchicalSpatial<3,uint32_t> g(base,10);
    for(uint32_t id=0;id<n;++id){
        const int32_t size=(1<<int(r.next()%14))-1;
        std::array<int64_t,3> lo{},hi{};
        for(int a=0;a<3;++a){lo[a]=r.range(-extent,extent);hi[a]=lo[a]+r.range(0,size);}
        g.upsert(id*7+2,{lo,hi});
    }
    for(uint32_t k=0;k<n/5;++k)g.erase((r.next()%n)*7+2);
    g.upsert(1,{{INT32_MIN,0,0},{INT32_MAX,0,0}});
    GpuHGridPacket pk;require(packGpuHierarchicalGrid(g,pk),"pack multi-level grid",d);
    const uint32_t cap=512;
    std::vector<Box> qs(queries);
    for(uint32_t q=0;q<queries;++q){
        const int32_t size=(1<<int(q%15))-1;
        for(int a=0;a<3;++a){qs[q][0][a]=r.range(-extent,extent);qs[q][1][a]=qs[q][0][a]+r.range(0,size);}
    }
    std::vector<std::vector<uint32_t>> want(queries);
    for(uint32_t q=0;q<queries;++q)
        g.query({{qs[q][0][0],qs[q][0][1],qs[q][0][2]},{qs[q][1][0],qs[q][1][1],qs[q][1][2]}},want[q]);
    Buffers bf(d);
    GpuHGridBuffers b{bf.upload(pk.levels),bf.upload(pk.cells),bf.upload(pk.cellEntries),bf.upload(pk.entries),
                      bf.upload(pk.scan),{},{}};
    // Batches keep each submission short: Adreno (Galaxy A05s) resets the GPU
    // queue when one submission runs ~2 s, and the 2048-query case took that long.
    const uint32_t kBatch=256;
    std::vector<uint32_t> rows;rows.reserve(size_t(queries)*(cap+1));
    for(uint32_t s=0;s<queries;s+=kBatch){
        const uint32_t m=std::min(kBatch,queries-s);
        b.queries=bf.upload(std::vector<Box>(qs.begin()+s,qs.begin()+s+m));
        b.rows=bf.upload(std::vector<uint32_t>(size_t(m)*(cap+1),0));
        GpuHGridParams p{};p.info={m,cap,uint32_t(pk.levels.size()),uint32_t(pk.scan.size())};
        submit(d,[&]{return gq.query(d,b,p);});
        const auto part=bf.read<uint32_t>(b.rows,size_t(m)*(cap+1));
        rows.insert(rows.end(),part.begin(),part.end());
    }
    require(rows==rowsFromCpu(want,cap),
            "GPU multi-level grid equals HierarchicalSpatial::query n="+std::to_string(n),d);
}
inline void runHierarchicalGrid(gfx::Device& d){
    if(!GpuHierarchicalGrid::supported(d)){std::cout<<"SPATIUM GPU multi-level grid SKIP (unsupported)\n";return;}
    GpuHierarchicalGrid q;require(q.initialize(d),"compile multi-level grid kernel",d);
    gridCase(d,q,10,32,100,4,1);
    gridCase(d,q,3000,1024,20000,16,2);
    gridCase(d,q,12000,2048,4000,8,3);
    q.shutdown(d);
    std::cout<<"SPATIUM GPU multi-level grid parity PASS (bit-identical to HierarchicalSpatial::query)\n";
}

inline void sweptCase(gfx::Device& d,GpuSweptContacts& gs,uint32_t movers,uint32_t statics,int32_t extent,int32_t speed,uint32_t seed,std::size_t& contacts){
    Rng r(seed);
    using Body=lib::algorithms::SweptBody<3,uint32_t>;
    std::vector<Body> bodies(movers);
    for(uint32_t m=0;m<movers;++m){
        auto& b=bodies[m];b.id=m;
        for(int a=0;a<3;++a){
            b.start.min[a]=r.range(-extent,extent);b.start.max[a]=b.start.min[a]+r.range(0,40);
            b.delta[a]=(r.next()%5==0)?0:r.range(-speed,speed);
        }
    }
    std::vector<std::array<int64_t,6>> boxes(statics);
    std::vector<lib::algorithms::BvhEntry<3,uint32_t>> entries;
    for(uint32_t k=0;k<statics;++k){
        for(int a=0;a<3;++a){boxes[k][a]=r.range(-extent,extent);boxes[k][3+a]=boxes[k][a]+r.range(0,200);}
        entries.push_back({k,{{boxes[k][0],boxes[k][1],boxes[k][2]},{boxes[k][3],boxes[k][4],boxes[k][5]}}});
    }
    lib::algorithms::Bvh<3,uint32_t> bvh;bvh.build(entries,4);
    const auto want=lib::algorithms::sweptContacts(bodies,statics?&bvh:nullptr);
    GpuSweptPacket pk;require(packGpuSwept(bodies,boxes,pk),"pack swept scene",d);
    const uint32_t cap=1024;
    Buffers bf(d);
    GpuSweptBuffers b{bf.upload(pk.tree.nodes),bf.upload(pk.tree.children),bf.upload(pk.tree.entries),bf.upload(pk.movers),
                      bf.make(size_t(movers)*(1+size_t(cap)*4)*4)};
    GpuSweptParams p{};p.info={movers,cap,pk.moverRoot,pk.staticRoot};
    submit(d,[&]{return gs.dispatch(d,b,p);});
    std::vector<lib::algorithms::SweptContact<uint32_t>> got;
    require(gpuSweptGather(bf.read<uint32_t>(b.rows,size_t(movers)*(1+size_t(cap)*4)),movers,cap,got),"swept rows fit",d);
    bool same=got.size()==want.size();
    for(std::size_t k=0;same&&k<got.size();++k){
        const auto& x=got[k];const auto& y=want[k];
        same=x.a==y.a&&x.b==y.b&&x.againstStatic==y.againstStatic&&x.time.negative==y.time.negative&&
             x.time.numerator==y.time.numerator&&x.time.denominator==y.time.denominator;
    }
    require(same,"GPU swept contacts equal sweptContacts movers="+std::to_string(movers)+" ("+std::to_string(got.size())+
            " vs "+std::to_string(want.size())+")",d);
    contacts+=got.size();
}
inline void runSweptContacts(gfx::Device& d){
    if(!GpuSweptContacts::supported(d)){std::cout<<"SPATIUM GPU swept contacts SKIP (unsupported)\n";return;}
    GpuSweptContacts gs;require(gs.initialize(d),"compile swept contacts kernel",d);
    std::size_t contacts=0;
    sweptCase(d,gs,1,0,10,5,1,contacts);
    sweptCase(d,gs,64,16,300,200,2,contacts);
    sweptCase(d,gs,2000,500,20000,3000,3,contacts);
    sweptCase(d,gs,3000,0,2000,400,4,contacts);       // crowded movers, no statics
    sweptCase(d,gs,500,2000,8000,6000,5,contacts);    // fast movers through a static field
    sweptCase(d,gs,1500,300,400,150,6,contacts);      // dense: many pairs and static hits
    gs.shutdown(d);
    std::cout<<"SPATIUM GPU CCD parity PASS ("<<contacts<<" contacts, exact times bit-identical to sweptContacts)\n";
}

inline void runStage47(gfx::Device& d){
    runRTree(d);
    runHierarchicalGrid(d);
    runSweptContacts(d);
}
} // namespace aiverse::spatial::test47
