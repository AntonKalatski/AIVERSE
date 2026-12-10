#pragma once
#include "engine/spatial/GpuPlocBuild.h"
#include "engine/spatial/GpuRayQuery.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

// SPATIUM stage 44: GPU PLOC build/refit parity against the CPU reference
// (buildPlocCpu / refitPlocCpu / flattenPlocCpu), then the GPU-built forest
// is consumed in the same frame sequence by GpuRayQuery and GpuWideBvhQuery.
namespace aiverse::spatial::test {
inline void plocRequire(bool ok,const char* why,const gfx::Device& d) {
    if(!ok)throw std::runtime_error(std::string(why)+": "+d.lastError());
}
inline std::vector<GpuBounds> plocScene(uint32_t count,uint32_t seed) {
    uint32_t s=seed;
    auto next=[&]{s=s*1664525u+1013904223u;return s>>8;};
    std::vector<GpuBounds> rows;
    for(uint32_t i=0;i<count;++i){
        float x,y,z;
        if(i%3==0){const float cx=float(next()%8)*250.f,cy=float(next()%8)*250.f;
                   x=cx+float(next()%40);y=cy+float(next()%40);z=float(next()%30);}
        else{x=float(next()%2000);y=float(next()%2000);z=float(next()%200);}
        const float e=float(1+next()%(i%97==0?300:12));
        rows.push_back({{x,y,z,0},{x+e,y+e*0.5f,z+e,0}});
    }
    rows[1]={{5,5,5,0},{1,1,1,0}};
    rows[2].lo[0]=std::numeric_limits<float>::quiet_NaN();
    rows[3]={{-1e20f,100,50,0},{1e20f,104,54,0}};
    for(uint32_t i=10;i<40;++i)rows[i]=rows[9];                 // run of duplicates
    rows[6]={{1e-40f,0,0,0},{2e-40f,1e-41f,1e-39f,0}};          // subnormal coordinates
    return rows;
}
inline bool plocSameXyz(const GpuBounds& a,const GpuBounds& b) {
    for(size_t k=0;k<3;++k)if(!(a.lo[k]==b.lo[k]&&a.hi[k]==b.hi[k]))return false;
    return true;
}
// GPU division may differ from the CPU by a few ulp: accept exact results,
// equal-distance ties or grazing hits within tolerance (as the ray fixture).
inline bool plocRayClose(const GpuRayHit& a,const GpuRayHit& e,const GpuRay& r,size_t& exact) {
    if(a.index==e.index&&(e.index==0xffffffffu||a.t==e.t)){++exact;return true;}
    const float tol=1e-4f*(1.f+std::fabs(e.t));
    return (a.index!=0xffffffffu&&e.index!=0xffffffffu&&std::fabs(a.t-e.t)<=tol)||
           (a.index==0xffffffffu&&e.index!=0xffffffffu&&std::fabs(e.t-r.dir[3])<=tol)||
           (e.index==0xffffffffu&&a.index!=0xffffffffu&&std::fabs(a.t-r.dir[3])<=tol);
}
inline void runPlocVariant(gfx::Device& d,uint32_t count,uint32_t iterations,bool queries) {
    GpuPlocBuilder builder;
    plocRequire(builder.initialize(d),"compile GPU PLOC kernels",d);
    const auto rows=plocScene(count,17+count);
    auto moved=rows;
    for(uint32_t i=0;i<count;i+=3){moved[i].lo[0]+=float(i%50)-25.f;moved[i].hi[0]+=float(i%50)-25.f;}
    moved[1]={{1,1,1,0},{5,5,5,0}};moved[0]={{2,2,2,0},{1,1,1,0}};
    const GpuBounds domain{{0,0,0,0},{2300,2300,500,0}};
    const auto plan=planGpuPloc(count,iterations);
    plocRequire(plan.valid,"PLOC plan",d);
    auto reference=buildPlocCpu(rows,domain,iterations);
    auto allocate=[&](size_t size,const void* data=nullptr){
        gfx::BufferDesc bd{};bd.type=gfx::BufferType::Storage;bd.size=size;bd.data=data;
        auto h=d.createBuffer(bd);plocRequire(h.valid(),"allocate PLOC buffer",d);return h;
    };
    GpuPlocBuffers b{allocate(plan.sourceBytes,rows.data()),allocate(plan.keyBytes),allocate(plan.keyBytes),
                     allocate(plan.nodeBytes),allocate(plan.workBytes),allocate(plan.wideBytes),allocate(plan.entryBytes)};
    const auto movedSource=allocate(plan.sourceBytes,moved.data());
    GpuPlocTopology topo;
    d.beginFrame(8,8);
    auto aliased=b;aliased.keysB=b.keysA;
    plocRequire(!builder.build(d,aliased,count,domain,iterations,1,plan.buildWork,topo)&&!topo.valid(),"reject alias",d);
    plocRequire(!builder.build(d,b,count,domain,iterations,1,plan.buildWork-1,topo)&&!topo.valid(),"reject work budget",d);
    plocRequire(builder.build(d,b,count,domain,iterations,1,plan.buildWork,topo)&&topo.valid(),"encode GPU PLOC build",d);
    d.endFrame();
    plocRequire(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"GPU PLOC completion",d);
    auto verify=[&](const GpuPlocTree& cpu,const char* stage){
        const auto wide=flattenPlocCpu(cpu);
        std::vector<GpuPlocNode> nodes(plan.nodes);
        plocRequire(d.readBuffer(b.nodes,nodes.data(),plan.nodeBytes),"diagnostic PLOC node readback",d);
        for(size_t i=0;i<nodes.size();++i){
            const auto& a=nodes[i];const auto& e=cpu.nodes[i];
            if(!(a.link==e.link&&a.cost==e.cost&&a.size==e.size)){
                std::cerr<<stage<<" node "<<i<<" link "<<a.link[0]<<','<<a.link[1]<<','<<a.link[2]<<','<<a.link[3]
                         <<" expected "<<e.link[0]<<','<<e.link[1]<<','<<e.link[2]<<','<<e.link[3]<<'\n';
                plocRequire(false,"PLOC topology/cost/size parity",d);
            }
            const bool rawInvalidLeaf=i<count&&(e.link[3]&kPlocFlagInvalid);
            if(!rawInvalidLeaf)plocRequire(plocSameXyz(a.bounds,e.bounds),"PLOC node bounds parity",d);
        }
        std::vector<uint32_t> work(plan.workWords);
        plocRequire(d.readBuffer(b.work,work.data(),plan.workBytes),"diagnostic PLOC work readback",d);
        const uint32_t* st=work.data()+plan.stateOffset;
        const GpuPlocCounts counts{st[0],st[1],st[2],st[3]};
        for(size_t k=0;k<cpu.ranges.size();++k)
            plocRequire(work[plan.stateOffset+4+4*k]==cpu.ranges[k][0]&&work[plan.stateOffset+5+4*k]==cpu.ranges[k][1],
                        "per-iteration node id range parity",d);
        plocRequire(counts.clusters==1&&counts.allocated==plan.nodes&&
                    counts.wideNodes==wide.nodes.size()&&counts.roots==wide.roots,"PLOC counts parity",d);
        std::vector<GpuWideNode> forest(wide.nodes.size());
        plocRequire(d.readBuffer(b.wide,forest.data(),forest.size()*sizeof(GpuWideNode)),"diagnostic forest readback",d);
        for(size_t i=0;i<forest.size();++i){
            plocRequire(forest[i].info==wide.nodes[i].info,"forest topology parity",d);
            const bool raw=forest[i].info[3]&&forest[i].info[1]==1;
            if(!raw)plocRequire(plocSameXyz(forest[i].bounds,wide.nodes[i].bounds),"forest bounds parity",d);
        }
        std::vector<GpuGridEntry> entries(count);
        plocRequire(d.readBuffer(b.entries,entries.data(),plan.entryBytes),"diagnostic entries readback",d);
        for(size_t i=0;i<count;++i){
            plocRequire(entries[i].info==wide.entries[i].info,"entry permutation parity",d);
            if(validGpuBounds(wide.entries[i].bounds))
                plocRequire(plocSameXyz(entries[i].bounds,wide.entries[i].bounds),"entry bounds parity",d);
        }
        return wide;
    };
    auto wide=verify(reference,"build");
    // The GPU-built forest drives the existing ray and wide AABB kernels.
    auto consume=[&](const std::vector<GpuBounds>& source,const GpuPlocWide& w){
        if(!queries||!GpuRayQuery::supported(d)||!GpuWideBvhQuery::supported(d))return;
        GpuRayQuery rays;GpuWideBvhQuery wq;
        plocRequire(rays.initialize(d)&&wq.initialize(d),"compile consumer kernels",d);
        uint32_t s=91;auto next=[&]{s=s*1664525u+1013904223u;return s>>8;};
        std::vector<GpuRay> list;
        for(int i=0;i<2000;++i){
            GpuRay r;
            r.origin={float(next()%2000),float(next()%2000),float(next()%200),0};
            r.dir={float(int(next()%200)-100)/64.f,float(int(next()%200)-100)/64.f,float(int(next()%20)-10)/64.f,1e9f};
            if(i%7==0)r.dir[2]=0;
            if(i%11==0)r.dir={1,0,0,40};
            list.push_back(r);
        }
        const auto expected=gpuRayReference(source,list);
        const uint32_t used=uint32_t(w.nodes.size());
        plocRequire(used<=2*count,"forest fits the wide query node bound",d);
        const auto rayBuf=allocate(list.size()*sizeof(GpuRay),list.data());
        const auto hits=allocate(list.size()*sizeof(GpuRayHit));
        const auto indices=allocate(size_t(count)*sizeof(uint32_t));
        const auto counters=allocate(sizeof(GpuQueryCounters));
        GpuWideParams wp{};
        wp.query.info={count,uint32_t(QueryMode::Aabb),0,0};
        wp.query.box={{100,100,-10,0},{700,900,300,0}};
        wp.tree={used,w.roots,8,0};
        GpuRayParams rp{};rp.info={uint32_t(list.size()),count,used,w.roots};
        d.beginFrame(8,8);
        plocRequire(rays.dispatch(d,b.wide,b.entries,rayBuf,hits,rp),"encode rays on GPU PLOC forest",d);
        plocRequire(wq.dispatch(d,{b.wide,b.entries,indices,counters},wp),"encode AABB on GPU PLOC forest",d);
        d.endFrame();
        plocRequire(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"consumer completion",d);
        std::vector<GpuRayHit> actual(list.size());
        plocRequire(d.readBuffer(hits,actual.data(),actual.size()*sizeof(GpuRayHit)),"read hits",d);
        size_t exact=0,hitCount=0;
        for(size_t i=0;i<list.size();++i){
            hitCount+=expected[i].index!=0xffffffffu;
            if(!plocRayClose(actual[i],expected[i],list[i],exact))
                std::cerr<<"ray "<<i<<" gpu="<<actual[i].index<<"@"<<actual[i].t<<" cpu="<<expected[i].index<<"@"<<expected[i].t<<'\n';
            plocRequire(plocRayClose(actual[i],expected[i],list[i],exact),"GPU PLOC forest rays equal brute force",d);
        }
        GpuQueryCounters stats{};
        plocRequire(d.readBuffer(counters,&stats,sizeof stats),"read AABB counters",d);
        std::vector<uint32_t> expect,got(count);
        for(uint32_t i=0;i<count;++i)if(gpuQueryVisible(source[i],wp.query))expect.push_back(i);
        plocRequire(stats.reserved0==0&&stats.produced==expect.size(),"AABB counters (no structural error)",d);
        if(stats.produced){
            plocRequire(d.readBuffer(indices,got.data(),got.size()*sizeof(uint32_t)),"read AABB indices",d);
            got.resize(stats.produced);
        }else got.clear();
        std::sort(got.begin(),got.end());
        plocRequire(got==expect,"GPU PLOC forest AABB equals brute force",d);
        for(auto h:{rayBuf,hits,indices,counters})d.destroyBuffer(h);
        rays.shutdown(d);wq.shutdown(d);
        std::cout<<"  PLOC forest consumers: "<<exact<<"/"<<list.size()<<" rays bit-exact, "<<hitCount<<" hits, "
                 <<expect.size()<<" AABB results\n";
    };
    consume(rows,wide);
    // Refit with moved rows (and flipped validity) on the same topology.
    d.beginFrame(8,8);
    auto refitBuffers=b;refitBuffers.source=movedSource;
    plocRequire(!builder.refit(d,refitBuffers,count,topo,2,plan.refitWork),"reject topology revision mismatch",d);
    plocRequire(builder.refit(d,refitBuffers,count,topo,1,plan.refitWork),"encode GPU PLOC refit",d);
    d.endFrame();
    plocRequire(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"GPU PLOC refit completion",d);
    refitPlocCpu(reference,moved);
    wide=verify(reference,"refit");
    consume(moved,wide);
    builder.shutdown(d);
    for(auto h:{b.source,b.keysA,b.keysB,b.nodes,b.work,b.wide,b.entries,movedSource})d.destroyBuffer(h);
    std::cout<<"SPATIUM native GPU PLOC build/refit parity PASS (n="<<count<<", iterations="<<plan.iterations
             <<", merging="<<reference.iterations<<", finish clusters="<<reference.finishClusters
             <<", roots="<<wide.roots<<")\n";
}
inline void ploc(gfx::Device& d) {
    if(!GpuPlocBuilder::supported(d)){std::cout<<"OPTIONAL SKIP SPATIUM GPU PLOC capability\n";return;}
    runPlocVariant(d,3001,0,true);   // default iterations, consumers
    runPlocVariant(d,700,2,false);   // two iterations: the sequential finish builds the top
    runPlocVariant(d,70001,0,true);  // three scan levels, multi-root forest
}
} // namespace aiverse::spatial::test
