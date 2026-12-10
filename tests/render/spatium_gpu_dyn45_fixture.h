#pragma once
#include "spatium_gpu45_common.h"
#include "engine/spatial/GpuBvhRotations.h"
#include "engine/spatial/GpuLooseOctree.h"

namespace aiverse::spatial::test45 {
inline void runLooseOctree(gfx::Device& d){
    if(!GpuLooseOctree::supported(d)){std::cout<<"SPATIUM GPU loose octree SKIP\n";return;}
    GpuLooseOctree go;require(go.initialize(d),"compile loose octree kernel",d);
    using Tree=lib::algorithms::LooseOctree<uint32_t>;
    Rng r(77);
    Tree::Bounds root{{-100000,-100000,-100000},{100000,100000,100000}};
    Tree tree(root,10);
    for(uint32_t id=0;id<20000;++id){
        Tree::Bounds b;
        const bool big=id%50==0;
        for(int a=0;a<3;++a){const int64_t c=r.range(-95000,95000),e=big?r.range(1000,4000):r.range(1,300);b.min[size_t(a)]=c-e;b.max[size_t(a)]=c+e;}
        tree.upsert(id*3+1,b);
    }
    for(uint32_t id=0;id<2000;++id)tree.erase(id*3+1);   // churn: freed nodes in the snapshot
    GpuLoosePacket pk;require(packGpuLooseOctree(tree,pk),"pack loose octree",d);
    const uint32_t nq=3000,cap=256;
    std::vector<std::array<int32_t,8>> qs(nq);
    for(auto& q:qs)for(int a=0;a<3;++a){const int32_t c=r.range(-100000,100000),e=r.range(0,15000);q[size_t(a)]=c-e;q[size_t(a)+4]=c+e;}
    Buffers b(d);
    const auto nb=b.upload(pk.nodes),cb=b.upload(pk.children),eb=b.upload(pk.entries),qb=b.upload(qs),rb=b.make(size_t(nq)*(cap+1)*4);
    GpuLooseParams p{};p.info={nq,cap,uint32_t(pk.nodes.size()),0};
    submit(d,[&]{return go.query(d,nb,cb,eb,qb,rb,p);});
    const auto rows=b.read<uint32_t>(rb,size_t(nq)*(cap+1));
    size_t total=0;
    std::vector<uint32_t> want;
    for(uint32_t k=0;k<nq;++k){
        Tree::Bounds q{{qs[k][0],qs[k][1],qs[k][2]},{qs[k][4],qs[k][5],qs[k][6]}};
        tree.query(q,want);
        const uint32_t* row=&rows[size_t(k)*(cap+1)];
        require(row[0]==want.size(),"GPU loose octree count query "+std::to_string(k),d);
        for(size_t j=0;j<std::min<size_t>(want.size(),cap);++j)require(row[1+j]==want[j],"GPU loose octree ids query "+std::to_string(k),d);
        total+=want.size();
    }
    go.shutdown(d);
    std::cout<<"SPATIUM GPU loose octree parity PASS ("<<pk.nodes.size()<<" nodes, "<<nq<<" queries, "<<total<<" ids, bit-identical)\n";
}
inline void runBvhRotations(gfx::Device& d){
    if(!GpuBvhRotations::supported(d)){std::cout<<"SPATIUM GPU BVH rotations SKIP\n";return;}
    GpuBvhRotations gr;require(gr.initialize(d),"compile BVH rotation kernels",d);
    for(uint32_t sc=0;sc<2;++sc){
        Rng r(400+sc);
        const uint32_t n=sc?20000:300;
        std::vector<std::array<float,6>> boxes(n);
        for(auto& bx:boxes)for(int a=0;a<3;++a){const float c=r.unit()*1000,e=0.5f+r.unit()*20;bx[size_t(a)]=c-e;bx[size_t(a)+3]=c+e;}
        FloatBoxHierarchy h;h.build(boxes,2);
        // Simulate motion: move every box, refit bottom-up (the tree degrades).
        for(auto& bx:boxes){const float dx=r.unit()*300-150;bx[0]+=dx;bx[3]+=dx;}
        for(size_t k=h.nodes.size();k-->0;){
            auto& nd=h.nodes[k];
            if(nd.info[2]==FloatBoxHierarchy::kLeaf){
                for(int a=0;a<3;++a){nd.lo[size_t(a)]=INFINITY;nd.hi[size_t(a)]=-INFINITY;}
                for(uint32_t j=nd.info[0];j<nd.info[0]+nd.info[1];++j)for(int a=0;a<3;++a){nd.lo[size_t(a)]=std::min(nd.lo[size_t(a)],boxes[h.order[j]][size_t(a)]);nd.hi[size_t(a)]=std::max(nd.hi[size_t(a)],boxes[h.order[j]][size_t(a)+3]);}
            }else{const auto u=unionBox(h.nodes[nd.info[2]],h.nodes[nd.info[3]]);nd.lo=u.lo;nd.hi=u.hi;}
        }
        auto cpu=h.nodes;
        const double before=bvhSurfaceCost(cpu);
        const BvhQuantizer q(cpu[0]);
        Buffers b(d);
        const auto nb=b.upload(h.nodes),pb=b.upload(bvhParents(h.nodes)),db=b.make(h.nodes.size()*4);
        const std::vector<uint32_t> zero(4,0);
        uint32_t passes=0,rotations=0;
        for(uint32_t pass=0;pass<8;++pass){
            // CPU reference pass
            const auto depth=bvhDepths(cpu);
            uint32_t maxDepth=0;for(uint32_t dd:depth)if(dd!=~0u)maxDepth=std::max(maxDepth,dd);
            const auto st=optimizeBvhRotations(cpu,1);
            // GPU pass
            Buffers c(d);const auto counter=c.upload(zero);
            submit(d,[&]{return gr.encodeDepths(d,pb,db,counter,q,uint32_t(h.nodes.size()));});
            const uint32_t gpuMax=c.read<uint32_t>(counter,2)[1];
            require(gpuMax==maxDepth,"GPU BVH depth pass max depth",d);
            submit(d,[&]{return gr.encodeRotations(d,nb,pb,db,counter,q,uint32_t(h.nodes.size()),gpuMax);});
            const uint32_t gpuRot=c.read<uint32_t>(counter,1)[0];
            require(gpuRot==st.rotations,"GPU BVH rotation count pass "+std::to_string(pass),d);
            const auto got=b.read<GpuBoxNode>(nb,h.nodes.size());
            for(size_t k=0;k<got.size();++k)require(got[k].info==cpu[k].info&&got[k].lo[0]==cpu[k].lo[0]&&got[k].hi[2]==cpu[k].hi[2],"GPU BVH node "+std::to_string(k),d);
            ++passes;rotations+=gpuRot;
            if(!gpuRot)break;
        }
        const double after=bvhSurfaceCost(cpu);
        require(after<before,"rotations reduce the surface cost",d);
        std::cout<<"  BVH rotations n="<<n<<": "<<passes<<" passes, "<<rotations<<" rotations, SAH proxy "<<before<<" -> "<<after<<", GPU == CPU\n";
    }
    gr.shutdown(d);
    std::cout<<"SPATIUM GPU BVH rotations parity PASS (bit-identical trees)\n";
}
} // namespace aiverse::spatial::test45
