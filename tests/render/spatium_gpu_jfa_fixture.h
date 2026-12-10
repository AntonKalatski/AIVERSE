#pragma once
#include "engine/spatial/GpuJumpFlood.h"
#include <iostream>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial::test {
inline void jfaRequire(bool ok,const char* why,const gfx::Device& d) {
    if(!ok)throw std::runtime_error(std::string(why)+": "+d.lastError());
}
inline void runJumpFloodCase(gfx::Device& d,GpuJumpFlood& jfa,JumpFloodGrid g,uint32_t seedCount,uint32_t seed,JumpFloodVariant v){
    uint32_t s=seed;
    auto next=[&]{s=s*1664525u+1013904223u;return s>>8;};
    std::vector<GpuJumpFloodSeed> seeds(seedCount);
    for(auto& q:seeds)q.cell={next()%g.nx,next()%g.ny,next()%g.nz,0};
    if(seedCount>4){
        seeds[seedCount-1]=seeds[1];       // duplicate cell: smaller id wins (atomicMin)
        seeds[2].cell={0,g.ny,0,0};        // outside the grid: ignored
    }
    const auto expected=jumpFloodReference(g,seeds,v);
    jfaRequire(expected.valid,"CPU jump flood reference",d);
    auto allocate=[&](size_t size,const void* data=nullptr){
        gfx::BufferDesc bd{};bd.type=gfx::BufferType::Storage;bd.size=size;bd.data=data;
        auto h=d.createBuffer(bd);jfaRequire(h.valid(),"allocate jump flood buffer",d);return h;
    };
    const size_t cellBytes=size_t(g.cells())*4;
    d.beginFrame(8,8);
    GpuJumpFloodBuffers b{allocate(seeds.size()*sizeof(GpuJumpFloodSeed),seeds.data()),
                          allocate(cellBytes),allocate(cellBytes),allocate(cellBytes)};
    gfx::BufferHandle ids;
    auto aliased=b;aliased.idsB=b.idsA;
    jfaRequire(!jfa.run(d,aliased,g,seedCount,v,ids),"reject aliased buffers",d);
    jfaRequire(!jfa.run(d,b,g,0,v,ids),"reject zero seeds",d);
    jfaRequire(jfa.run(d,b,g,seedCount,v,ids)&&(ids==b.idsA||ids==b.idsB),"encode GPU jump flood",d);
    d.endFrame();
    jfaRequire(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"GPU completion",d);
    std::vector<uint32_t> gotIds(g.cells()),gotDist(g.cells());
    jfaRequire(d.readBuffer(ids,gotIds.data(),cellBytes)&&d.readBuffer(b.dist2,gotDist.data(),cellBytes),"read jump flood output",d);
    for(size_t i=0;i<gotIds.size();++i)if(gotIds[i]!=expected.ids[i]||gotDist[i]!=expected.dist2[i]){
        std::cerr<<"jump flood mismatch "<<g.nx<<"x"<<g.ny<<"x"<<g.nz<<" variant="<<uint32_t(v)<<" cell="<<i
                 <<" gpu="<<gotIds[i]<<"/"<<gotDist[i]<<" cpu="<<expected.ids[i]<<"/"<<expected.dist2[i]<<'\n';
        break;
    }
    jfaRequire(gotIds==expected.ids&&gotDist==expected.dist2,"GPU jump flood equals CPU reference bit for bit",d);
    for(auto h:{b.seeds,b.idsA,b.idsB,b.dist2})d.destroyBuffer(h);
}
inline void runJumpFlood(gfx::Device& d){
    GpuJumpFlood jfa;
    if(!GpuJumpFlood::supported(d)){std::cout<<"SPATIUM native GPU jump flood SKIP (unsupported)\n";return;}
    jfaRequire(jfa.initialize(d),"compile jump flood kernels",d);
    using V=JumpFloodVariant;
    runJumpFloodCase(d,jfa,{1,1,1},1,3,V::Standard);
    runJumpFloodCase(d,jfa,{256,256,1},64,3,V::Standard);
    runJumpFloodCase(d,jfa,{100,37,1},300,5,V::OnePlus);
    runJumpFloodCase(d,jfa,{512,128,1},1000,9,V::Standard);
    runJumpFloodCase(d,jfa,{512,128,1},1000,9,V::PlusOne);
    runJumpFloodCase(d,jfa,{40,40,40},50,11,V::Standard);
    runJumpFloodCase(d,jfa,{33,17,9},200,13,V::PlusTwo);
    runJumpFloodCase(d,jfa,{2048,1024,1},4096,17,V::OnePlus);
    jfa.shutdown(d);
    std::cout<<"SPATIUM native GPU jump flood parity PASS (2D/3D, all variants, bit-exact ids and dist2)\n";
}
} // namespace aiverse::spatial::test
