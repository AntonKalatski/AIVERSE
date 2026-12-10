#pragma once
#include "spatium_gpu45_common.h"
#include "engine/spatial/GpuKdTreeKnn.h"

namespace aiverse::spatial::test45 {
inline void knnCase(gfx::Device& d,GpuKdTreeKnn& knn,uint32_t n,uint32_t queries,uint32_t k,int32_t extent,uint32_t seed){
    Rng r(seed);
    std::vector<KdTree<3>::Point> pts(n);
    for(auto& p:pts)for(auto& x:p)x=float(r.range(-extent,extent));
    if(n>8)pts[n-1]=pts[3];                       // duplicate point: id breaks the tie
    KdTree<3> tree;require(tree.build(pts,4),"kd build",d);
    GpuKnnPacket pk;require(packGpuKnn(tree,pk),"pack kd tree",d);
    std::vector<std::array<int32_t,4>> qs(queries);
    for(auto& q:qs)for(int a=0;a<3;++a)q[a]=r.range(-extent-50,extent+50);
    const auto want=gpuKnnReference(tree,qs,k);
    Buffers b(d);
    GpuKnnBuffers gb{b.upload(pk.nodes),b.upload(pk.order),b.upload(pk.points),b.upload(qs),b.make(size_t(queries)*k*8)};
    GpuKnnParams p{};p.info={queries,k,uint32_t(pk.nodes.size()),n};
    GpuKnnParams bad=p;bad.info[1]=kGpuKnnMaxK+1;
    submit(d,[&]{return !knn.dispatch(d,gb,bad)&&knn.dispatch(d,gb,p);});
    const auto got=b.read<std::array<uint32_t,2>>(gb.out,size_t(queries)*k);
    require(got==want,"GPU kNN equals KdTree::nearestK n="+std::to_string(n)+" k="+std::to_string(k),d);
}
inline void runKnn(gfx::Device& d){
    if(!GpuKdTreeKnn::supported(d)){std::cout<<"SPATIUM GPU kNN SKIP (unsupported)\n";return;}
    GpuKdTreeKnn knn;require(knn.initialize(d),"compile kNN kernel",d);
    knnCase(d,knn,1,7,1,10,1);
    knnCase(d,knn,5,40,8,3,2);                    // k > points: padded rows
    knnCase(d,knn,3000,2000,16,1000,3);
    knnCase(d,knn,20000,4096,32,16000,4);
    knnCase(d,knn,4000,1000,4,20,5);              // many equal distances
    knn.shutdown(d);
    std::cout<<"SPATIUM GPU kNN parity PASS (bit-identical to KdTree::nearestK)\n";
}
} // namespace aiverse::spatial::test45
