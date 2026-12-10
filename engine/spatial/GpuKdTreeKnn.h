#pragma once
#include "GpuComputeKernel.h"
#include "KdTree.h"

namespace aiverse::spatial {

// GPU k-nearest neighbours over a KdTree<3> (SPATIUM stage 45): one thread per
// query walks the uploaded tree with the same branch-and-bound order as
// KdTree::nearestK and keeps the k smallest (distance^2, id) pairs.
// Exactness: points and queries must be integer valued with |coordinate| <=
// kGpuKnnCoordLimit, so every squared distance is an exact uint32 and equals
// the double distance KdTree computes; the (distance^2, id) order is total, so
// the GPU rows are bit-identical to KdTree::nearestK.
inline constexpr int32_t kGpuKnnCoordLimit=1<<14;
inline constexpr uint32_t kGpuKnnMaxK=32;
struct alignas(16) GpuKdNode {
    std::array<float,4> lo{},hi{};
    std::array<uint32_t,4> info{}; // first, count, left, right (~0 = leaf)
};
static_assert(sizeof(GpuKdNode)==48);
struct alignas(16) GpuKnnParams {
    std::array<uint32_t,4> info{}; // queries, k, nodes, points
};
// Output row q: k uvec2 (id, distance^2); missing slots (k > points) are (~0, ~0).
struct GpuKnnBuffers {
    gfx::BufferHandle nodes;   // GpuKdNode per tree node
    gfx::BufferHandle order;   // uint per point (KdTree::order)
    gfx::BufferHandle points;  // int4 per point id (xyz)
    gfx::BufferHandle queries; // int4 per query (xyz)
    gfx::BufferHandle out;     // queries * k * uvec2
};
struct GpuKnnPacket {
    std::vector<GpuKdNode> nodes;
    std::vector<std::array<int32_t,4>> points;
    std::vector<uint32_t> order;
};
// Packs a built tree. Returns false if a coordinate is not an integer within
// the exact range (the CPU tree is still usable; the GPU twin is not).
inline bool packGpuKnn(const KdTree<3>& tree,GpuKnnPacket& out){
    out={};
    for(uint32_t i=0;i<tree.size();++i){
        std::array<int32_t,4> q{};
        for(int a=0;a<3;++a){
            const float x=tree.point(i)[a];
            if(!(std::fabs(x)<=float(kGpuKnnCoordLimit))||std::floor(x)!=x)return false;
            q[a]=int32_t(x);
        }
        out.points.push_back(q);
    }
    for(const auto& n:tree.nodes()){
        GpuKdNode g;
        for(int a=0;a<3;++a){g.lo[a]=n.lo[a];g.hi[a]=n.hi[a];}
        g.info={n.first,n.count,n.left,n.right};
        out.nodes.push_back(g);
    }
    out.order=tree.order();
    return true;
}
// CPU reference rows in the GPU layout (KdTree::nearestK).
inline std::vector<std::array<uint32_t,2>> gpuKnnReference(const KdTree<3>& tree,
                                                         std::span<const std::array<int32_t,4>> queries,uint32_t k){
    std::vector<std::array<uint32_t,2>> rows(queries.size()*k,{~0u,~0u});
    std::vector<KdTree<3>::Neighbor> nb;
    for(size_t q=0;q<queries.size();++q){
        tree.nearestK({float(queries[q][0]),float(queries[q][1]),float(queries[q][2])},k,nb);
        for(size_t j=0;j<nb.size();++j)rows[q*k+j]={nb[j].id,uint32_t(nb[j].distanceSquared)};
    }
    return rows;
}

namespace gpu_knn_detail {
inline constexpr char kDecl[]=R"S(
struct KdNode { vec4 lo,hi; uvec4 info; };
uint boxDist(KdNode n,ivec4 q){
    uint s=0u;
    for(int a=0;a<3;++a){
        int c=clamp(q[a],int(n.lo[a]),int(n.hi[a]));
        uint d=uint(abs(q[a]-c));s+=d*d;
    }
    return s;
}
)S";
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    uint k=p.info.y;
    ivec4 q=queries[i];
    uint ids[32];uint ds[32];
    uint cnt=0u;
    uint stackN[64];uint stackD[64];
    uint top=0u;
    if(p.info.z>0u){stackN[0]=0u;stackD[0]=boxDist(nodes[0],q);top=1u;}
    while(top>0u){
        --top;
        uint at=stackN[top],dn=stackD[top];
        if(cnt==k&&dn>ds[k-1u])continue;
        KdNode n=nodes[at];
        if(n.info.z==0xffffffffu){
            for(uint j=n.info.x;j<n.info.x+n.info.y;++j){
                uint id=order[j];
                ivec4 pt=points[id];
                uint d=0u;
                for(int a=0;a<3;++a){uint e=uint(abs(pt[a]-q[a]));d+=e*e;}
                if(cnt==k&&!(d<ds[k-1u]||(d==ds[k-1u]&&id<ids[k-1u])))continue;
                uint pos=cnt<k?cnt:k-1u;
                if(cnt<k)++cnt;
                while(pos>0u&&(d<ds[pos-1u]||(d==ds[pos-1u]&&id<ids[pos-1u]))){ids[pos]=ids[pos-1u];ds[pos]=ds[pos-1u];--pos;}
                ids[pos]=id;ds[pos]=d;
            }
            continue;
        }
        uint l=n.info.z,r=n.info.w;
        uint dl=boxDist(nodes[l],q),dr=boxDist(nodes[r],q);
        if(top+2u>64u)break;
        if(dl<=dr){stackN[top]=r;stackD[top]=dr;stackN[top+1u]=l;stackD[top+1u]=dl;}
        else{stackN[top]=l;stackD[top]=dl;stackN[top+1u]=r;stackD[top+1u]=dr;}
        top+=2u;
    }
    for(uint j=0u;j<k;++j)rows[i*k+j]=j<cnt?uvec2(ids[j],ds[j]):uvec2(0xffffffffu,0xffffffffu);
)S";
inline std::string source(bool metal){
    return gpuKernelSource(metal,{{"KdNode","nodes"},{"uint","order"},{"ivec4","points"},{"ivec4","queries"},{"uvec2","rows",false}},
                           "uvec4 info;",kDecl,kBody);
}
} // namespace gpu_knn_detail

class GpuKdTreeKnn {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,5);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,{{gpu_knn_detail::source(true),gpu_knn_detail::source(false),5}},"SPATIUM GPU kd-tree kNN");
    }
    bool dispatch(gfx::Device& d,const GpuKnnBuffers& b,const GpuKnnParams& p){
        const uint32_t q=p.info[0],k=p.info[1],nodes=p.info[2],pts=p.info[3];
        if(!set_.ready(d)||!d.frameSerial()||!q||!k||k>kGpuKnnMaxK||!nodes||!pts)return false;
        if(!gpuBuffersDistinct({b.nodes,b.order,b.points,b.queries,b.out}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,b.nodes,size_t(nodes)*sizeof(GpuKdNode))||!bufferFits(d,b.order,size_t(pts)*4)||
           !bufferFits(d,b.points,size_t(pts)*16)||!bufferFits(d,b.queries,size_t(q)*16)||
           !bufferFits(d,b.out,size_t(q)*k*8))return false;
        return set_.encode(d,0,{b.nodes,b.order,b.points,b.queries,b.out},&p,sizeof p,q);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
