#pragma once
#include "BvhRotations.h"
#include "GpuComputeKernel.h"

namespace aiverse::spatial {

// GPU twin of optimizeBvhRotations (SPATIUM stage 45). Per pass: a depth
// kernel (each node walks its parent links to the root), then for every
// depth from deep to shallow one dispatch where each inner node of that depth
// picks and applies its best rotation with the same snapped integer areas
// (and keeps the parent links current). The result is the CPU node array bit
// for bit. Nodes: GpuBoxNode; parents: uint per node (root ~0).
struct alignas(16) GpuBvhRotationParams {
    std::array<uint32_t,4> info{};   // nodes, depth (rotate pass), 0, 0
    std::array<float,4> lo{},scale{};// BvhQuantizer
};
inline std::vector<uint32_t> bvhParents(const std::vector<GpuBoxNode>& nodes){
    std::vector<uint32_t> parent(nodes.size(),~0u);
    for(uint32_t n=0;n<nodes.size();++n)if(nodes[n].info[2]!=FloatBoxHierarchy::kLeaf){parent[nodes[n].info[2]]=n;parent[nodes[n].info[3]]=n;}
    return parent;
}

namespace gpu_bvhrot_detail {
inline constexpr char kDecl[]=R"S(
struct BoxNode { vec4 lo,hi; uvec4 info; };
uint snapArea(vec4 lo,vec4 hi,vec4 qlo,vec4 qs){
    uint e[3];
    for(int a=0;a<3;++a){
        float l=floor((lo[a]-qlo[a])*qs[a]),h=ceil((hi[a]-qlo[a])*qs[a]);
        e[a]=uint(clamp(h,0.0,1024.0))-uint(clamp(l,0.0,1024.0));
    }
    return e[0]*e[1]+e[1]*e[2]+e[2]*e[0];
}
)S";
inline constexpr char kDepth[]=R"S(
    if(i>=p.info.x)return;
    uint d=0u,at=i;
    for(uint s=0u;s<4096u&&parents[at]!=0xffffffffu;++s){at=parents[at];++d;}
    depths[i]=at==0u?d:0xffffffffu;
    if(at==0u)ATOMIC_MAX(counter,1u,d);
)S";
inline constexpr char kRotate[]=R"S(
    if(i>=p.info.x||depths[i]!=p.info.y)return;
    BoxNode N=nodes[i];
    if(N.info.z==0xffffffffu)return;
    uint L=N.info.z,R=N.info.w;
    BoxNode nl=nodes[L],nr=nodes[R];
    uint best=0u,bestArea=0u;
    for(uint opt=1u;opt<=4u;++opt){
        bool rightSide=opt<=2u;
        BoxNode inner=rightSide?nr:nl;
        if(inner.info.z==0xffffffffu)continue;
        uint moved=rightSide?L:R;
        uint keep=(opt==1u||opt==3u)?inner.info.w:inner.info.z;
        vec4 ulo=min(nodes[moved].lo,nodes[keep].lo),uhi=max(nodes[moved].hi,nodes[keep].hi);
        uint now=snapArea(inner.lo,inner.hi,p.lo,p.scale),next=snapArea(ulo,uhi,p.lo,p.scale);
        if(next<now&&(best==0u||next<bestArea)){best=opt;bestArea=next;}
    }
    if(best==0u)return;
    uint innerIdx=best<=2u?R:L;
    uint other=best<=2u?L:R;
    BoxNode I=nodes[innerIdx];
    uint x;
    if(best==1u||best==3u){x=I.info.z;I.info.z=other;}else{x=I.info.w;I.info.w=other;}
    if(best<=2u)N.info.z=x;else N.info.w=x;
    I.lo=vec4(min(nodes[I.info.z].lo.xyz,nodes[I.info.w].lo.xyz),I.lo.w);
    I.hi=vec4(max(nodes[I.info.z].hi.xyz,nodes[I.info.w].hi.xyz),I.hi.w);
    nodes[innerIdx]=I;nodes[i]=N;
    parents[x]=i;parents[other]=innerIdx;
    ATOMIC_ADD(counter,0u,1u);
)S";
inline std::vector<GpuKernelSet::Source> sources(){
    const std::string params="uvec4 info; vec4 lo; vec4 scale;";
    auto both=[&](std::initializer_list<GpuKernelBinding> b,const char* body,uint32_t n){
        return GpuKernelSet::Source{gpuKernelSource(true,b,params,kDecl,body),gpuKernelSource(false,b,params,kDecl,body),n};
    };
    return {both({{"uint","parents"},{"uint","depths",false},{"uint","counter",false,true}},kDepth,3),
            both({{"BoxNode","nodes",false},{"uint","parents",false},{"uint","depths"},{"uint","counter",false,true}},kRotate,4)};
}
} // namespace gpu_bvhrot_detail

class GpuBvhRotations {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,4);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,gpu_bvhrot_detail::sources(),"SPATIUM GPU BVH rotations");
    }
    static GpuBvhRotationParams params(const BvhQuantizer& q,uint32_t nodeCount){
        GpuBvhRotationParams p{};p.info={nodeCount,0,0,0};
        for(int a=0;a<3;++a){p.lo[size_t(a)]=q.lo[size_t(a)];p.scale[size_t(a)]=q.scale[size_t(a)];}
        return p;
    }
    // Pass step 1: depths of all nodes; counter[1] = max depth (atomic max,
    // reset counter to zero beforehand).
    bool encodeDepths(gfx::Device& d,gfx::BufferHandle parents,gfx::BufferHandle depths,gfx::BufferHandle counter,const BvhQuantizer& q,uint32_t nodeCount){
        if(!set_.ready(d)||!d.frameSerial()||!nodeCount||!gpuBuffersDistinct({parents,depths,counter}))return false;
        const auto p=params(q,nodeCount);
        return set_.encode(d,0,{parents,depths,counter},&p,sizeof p,nodeCount);
    }
    // Pass step 2: one rotate dispatch per depth from maxDepth (counter[1]) to 0;
    // counter[0] accumulates the rotations applied.
    bool encodeRotations(gfx::Device& d,gfx::BufferHandle nodes,gfx::BufferHandle parents,gfx::BufferHandle depths,gfx::BufferHandle counter,
                         const BvhQuantizer& q,uint32_t nodeCount,uint32_t maxDepth){
        if(!set_.ready(d)||!d.frameSerial()||!nodeCount||!gpuBuffersDistinct({nodes,parents,depths,counter}))return false;
        auto p=params(q,nodeCount);
        for(uint32_t dep=maxDepth+1;dep-->0;){
            p.info[1]=dep;
            if(!set_.encode(d,1,{nodes,parents,depths,counter},&p,sizeof p,nodeCount))return false;
        }
        return true;
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
