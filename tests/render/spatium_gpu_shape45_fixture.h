#pragma once
#include "spatium_gpu45_common.h"
#include "engine/spatial/GpuShapeCast.h"
#include <algorithm>
#include <cmath>

namespace aiverse::spatial::test45 {
inline std::vector<GpuBounds> randomBoxes(Rng& r,uint32_t n,float world,float size){
    std::vector<GpuBounds> boxes(n);
    for(auto& b:boxes)for(int a=0;a<3;++a){
        const float c=(r.unit()*2-1)*world,e=0.05f*size+r.unit()*size;
        b.lo[a]=c-e;b.hi[a]=c+e;
    }
    return boxes;
}
inline void shapeCase(gfx::Device& d,GpuShapeCast& cast,uint32_t n,uint32_t casts,uint32_t seed){
    Rng r(seed);
    const auto boxes=randomBoxes(r,n,100,4);
    const auto pk=buildGpuWideBvh(boxes);
    std::vector<GpuShape> shapes(casts);
    for(uint32_t i=0;i<casts;++i){
        auto& s=shapes[i];
        for(int a=0;a<3;++a){s.origin[a]=(r.unit()*2-1)*120;s.dir[a]=r.unit()*2-1;}
        if(i%7==0)s.dir[1]=0;
        const uint32_t kind=i%3;   // sphere, box, rounded box
        s.extent={kind==0?0:r.unit()*3,kind==0?0:r.unit()*3,kind==0?0:r.unit()*3,kind==1?0:0.2f+r.unit()*3};
        s.origin[3]=0;s.dir[3]=i%5==0?50.f:400.f;
    }
    const auto want=shapeCastReference(boxes,shapes);
    for(uint32_t i=0;i<casts;++i){
        const auto h=shapeCastPacket(pk,shapes[i]);
        require(h.index==want[i].index&&(h.index==~0u||h.t==want[i].t),"CPU packet shape cast equals brute force, cast "+std::to_string(i),d);
    }
    Buffers b(d);
    const auto nodes=b.upload(pk.nodes),entries=b.upload(pk.entries);
    // Mobile GPUs reset a queue whose submission runs for seconds: 8000 rounded-box
    // casts over 20000 boxes take ~3 s on a Galaxy A05s (Adreno), so submit in batches.
    constexpr uint32_t kBatch=1000;
    std::vector<GpuShapeHit> got;got.reserve(casts);
    for(uint32_t first=0;first<casts;first+=kBatch){
        const uint32_t count=std::min(kBatch,casts-first);
        const std::vector<GpuShape> part(shapes.begin()+first,shapes.begin()+first+count);
        const auto sh=b.upload(part),hits=b.make(size_t(count)*8);
        GpuShapeCastParams p{};p.info={count,uint32_t(pk.entries.size()),uint32_t(pk.nodes.size()),pk.roots};
        submit(d,[&]{return !cast.dispatch(d,nodes,entries,sh,sh,p)&&cast.dispatch(d,nodes,entries,sh,hits,p);});
        const auto chunk=b.read<GpuShapeHit>(hits,count);
        got.insert(got.end(),chunk.begin(),chunk.end());
    }
    uint32_t exact=0,nearTie=0;
    for(uint32_t i=0;i<casts;++i){
        const auto& g=got[i];const auto& w=want[i];
        if(g.index==w.index&&(g.index==~0u||std::fabs(g.t-w.t)<=1e-4f*(1+std::fabs(w.t)))){++exact;continue;}
        // Accept only a float near-tie: the GPU box must also be hit at (almost) the same time on the CPU.
        float t;
        const bool tie=g.index!=~0u&&w.index!=~0u&&g.index<boxes.size()&&
                       shapeCastBox(shapes[i],boxes[g.index],shapes[i].dir[3],t)&&std::fabs(t-w.t)<=1e-3f*(1+std::fabs(w.t));
        require(tie,"GPU shape cast "+std::to_string(i)+" gpu="+std::to_string(g.index)+"/"+std::to_string(g.t)+
                    " cpu="+std::to_string(w.index)+"/"+std::to_string(w.t),d);
        ++nearTie;
    }
    std::cout<<"  shape cast n="<<n<<" casts="<<casts<<": "<<exact<<" exact, "<<nearTie<<" float near-ties\n";
}
inline void runShapeCast(gfx::Device& d){
    if(!GpuShapeCast::supported(d)){std::cout<<"SPATIUM GPU shape cast SKIP (unsupported)\n";return;}
    GpuShapeCast cast;require(cast.initialize(d),"compile shape cast kernel",d);
    shapeCase(d,cast,1,64,1);
    shapeCase(d,cast,500,3000,2);
    shapeCase(d,cast,20000,8000,3);
    cast.shutdown(d);
    std::cout<<"SPATIUM GPU shape cast parity PASS (sphere/box/rounded box, CPU packet == brute force)\n";
}
} // namespace aiverse::spatial::test45
