#pragma once
#include "engine/spatial/GpuNeighborGrid.h"
#include <iostream>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial::test {
inline void neighborRequire(bool ok,const char* why,const gfx::Device& d) {
    if(!ok)throw std::runtime_error(std::string(why)+": "+d.lastError());
}
inline void runNeighborCase(gfx::Device& d,GpuNeighborGrid& grid,uint32_t count,uint32_t maxNeighbors,uint32_t seed,bool hashed=false,bool nearest=false) {
    std::vector<std::array<int32_t,4>> points(count);
    uint32_t s=seed;
    auto next=[&]{s=s*1664525u+1013904223u;return s>>8;};
    for(auto& q:points){
        q={int32_t(next()%4000)-2000,int32_t(next()%4000)-2000,int32_t(next()%600)-300,0};
    }
    // Duplicates, points on the radius boundary and far outside the grid.
    if(count>8){
        points[1]=points[0];
        points[2]={points[0][0]+64,points[0][1],points[0][2],0};
        points[3]={points[0][0]+38,points[0][1]+51,points[0][2],0};
        points[4]={1<<29,-(1<<29),0,0};
        points[5]={(1<<29)+10,-(1<<29),0,0};
        points[6]={-(1<<30),1<<30,-(1<<30),0};
    }
    if(hashed){
        // Unbounded: clusters scattered across +-2^29, including negative cells.
        for(uint32_t i=0;i<count;++i){
            const int32_t cluster=int32_t(i%13)-6;
            points[i][0]+=cluster*(1<<26);points[i][1]-=cluster*(1<<25);points[i][2]+=cluster*977;
        }
    }
    GpuNeighborParams p{};
    p.origin={-2048,-2048,-320,0};
    p.dims={64,64,10,64u*64u*10u};
    if(hashed){p.origin={0,0,0,1};p.dims={1024,1,1,1024};}
    p.info={count,64,64,maxNeighbors};
    const auto expected=gpuNeighborReference(points,p,nearest);
    neighborRequire(!expected.empty(),"CPU neighbour reference",d);
    auto allocate=[&](size_t size,const void* data=nullptr){
        gfx::BufferDesc bd{};
        bd.type=gfx::BufferType::Storage;bd.size=size;bd.data=data;
        auto h=d.createBuffer(bd);
        neighborRequire(h.valid(),"allocate neighbour buffer",d);
        return h;
    };
    d.beginFrame(8,8);
    GpuNeighborBuffers b{allocate(points.size()*16,points.data()),allocate(size_t(count)*8),allocate(size_t(count)*8),
                         allocate(gpuRadixScratchBytes(count)),allocate(size_t(p.dims[3])*8),
                         allocate(expected.size()*4)};
    auto aliased=b;aliased.pairsB=b.pairsA;
    neighborRequire(!grid.build(d,aliased,p),"reject aliased buffers",d);
    auto bad=p;bad.info[1]=10;
    neighborRequire(!grid.build(d,b,bad),"reject cell smaller than radius",d);
    neighborRequire(grid.build(d,b,p,nearest),"encode GPU neighbour grid",d);
    d.endFrame();
    neighborRequire(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"GPU completion",d);
    std::vector<uint32_t> actual(expected.size());
    neighborRequire(d.readBuffer(b.neighbors,actual.data(),actual.size()*4),"read neighbour rows",d);
    for(size_t k=0;k<actual.size()&&actual!=expected;++k)if(actual[k]!=expected[k]){
        std::cerr<<"neighbour mismatch count="<<count<<" word="<<k<<" row="<<k/(maxNeighbors+1)<<" gpu="<<actual[k]<<" cpu="<<expected[k]<<'\n';break;}
    neighborRequire(actual==expected,"GPU neighbour rows match CPU reference",d);
    for(auto h:{b.points,b.pairsA,b.pairsB,b.radixScratch,b.ranges,b.neighbors})d.destroyBuffer(h);
}
inline void runNeighbor(gfx::Device& d) {
    GpuNeighborGrid grid;
    if(!GpuNeighborGrid::supported(d)){std::cout<<"SPATIUM native GPU neighbour grid SKIP (unsupported)\n";return;}
    neighborRequire(grid.initialize(d),"compile neighbour grid kernels",d);
    runNeighborCase(d,grid,1,4,7);
    runNeighborCase(d,grid,300,2,11);
    runNeighborCase(d,grid,20000,16,13);
    runNeighborCase(d,grid,300,2,17,true);
    runNeighborCase(d,grid,20000,16,19,true);
    runNeighborCase(d,grid,20000,8,23,false,true);
    runNeighborCase(d,grid,20000,16,29,true,true);
    runNeighborCase(d,grid,300,1,31,false,true);
    grid.shutdown(d);
    std::cout<<"SPATIUM native GPU neighbour grid parity PASS (clamped, hashed, k-nearest)\n";
}
} // namespace aiverse::spatial::test
