#pragma once
#include "GpuComputeKernel.h"
#include "SdfPrimitiveBvh.h"

namespace aiverse::spatial {

// GPU twin of SdfPrimitiveBvh (SPATIUM stage 45): one thread per query point
// (distance + closest primitive) or per ray (sphere trace), same traversal,
// pruning and float formulas. Output: vec4 (distance or t, bitcast primitive).
struct alignas(16) GpuSdfQueryParams {
    std::array<uint32_t,4> info{};  // queries, nodes, mode (0 distance, 1 trace), steps
    std::array<float,4> trace{};    // eps
};

namespace gpu_sdfbvh_detail {
inline constexpr char kDecl[]=R"S(
struct BoxNode { vec4 lo,hi; uvec4 info; };
struct Prim { vec4 a,b,c; };
float nodeD2(BoxNode n,vec3 p){vec3 c=clamp(p,n.lo.xyz,n.hi.xyz);vec3 d=p-c;return d.x*d.x+d.y*d.y+d.z*d.z;}
float primDist(Prim s,vec3 p){
    uint type=uint(s.a.w);
    if(type==1u){
        float outside=0.0,inside=-3.4e38;
        for(int k=0;k<3;++k){float q=abs(p[k]-s.a[k])-s.b[k];float m=max(q,0.0);outside+=m*m;inside=max(inside,q);}
        return sqrt(outside)+min(inside,0.0)-s.c.x;
    }
    if(type==2u){
        vec3 pa=p-s.a.xyz,ba=s.b.xyz-s.a.xyz;
        float dpb=pa.x*ba.x+pa.y*ba.y+pa.z*ba.z,dbb=ba.x*ba.x+ba.y*ba.y+ba.z*ba.z;
        float h=dbb>0.0?clamp(dpb/dbb,0.0,1.0):0.0;
        vec3 e=pa-ba*h;
        return sqrt(e.x*e.x+e.y*e.y+e.z*e.z)-s.c.x;
    }
    vec3 e=p-s.a.xyz;
    return sqrt(e.x*e.x+e.y*e.y+e.z*e.z)-s.c.x;
}
// @functions
vec2 sceneDist(vec3 p,uint nodeCount BUFPARAMS){
    float best=3.4e38;uint bestId=0xffffffffu;
    uint stack[64];uint top=0u;
    if(nodeCount>0u){stack[0]=0u;top=1u;}
    while(top>0u){
        --top;BoxNode n=nodes[stack[top]];
        if(sqrt(nodeD2(n,p))>best)continue;
        if(n.info.z==0xffffffffu){
            for(uint j=n.info.x;j<n.info.x+n.info.y;++j){
                uint id=order[j];float d=primDist(prims[id],p);
                if(d<best||(d==best&&id<bestId)){best=d;bestId=id;}
            }
            continue;
        }
        if(top+2u>64u)break;
        float dl=nodeD2(nodes[n.info.z],p),dr=nodeD2(nodes[n.info.w],p);
        if(dl<=dr){stack[top]=n.info.w;stack[top+1u]=n.info.z;}else{stack[top]=n.info.z;stack[top+1u]=n.info.w;}
        top+=2u;
    }
    return vec2(best,uintBitsToFloat(bestId));
}
)S";
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    vec4 q0=queries[2u*i],q1=queries[2u*i+1u];
    if(p.info.z==0u){
        vec2 r=sceneDist(q0.xyz,p.info.y BUFARGS);
        results[i]=vec4(r.x,r.y,0.0,0.0);
        return;
    }
    float t=0.0,res=-1.0;
    for(uint s=0u;s<p.info.w&&t<=q1.w;++s){
        vec2 r=sceneDist(q0.xyz+q1.xyz*t,p.info.y BUFARGS);
        if(r.x<=p.trace.x){res=t;break;}
        t+=max(r.x,p.trace.x);
    }
    results[i]=vec4(res,0.0,0.0,0.0);
)S";
inline std::string source(bool metal){
    std::string decl=kDecl,body=kBody;
    decl=gpu_radix_detail::replaceAll(decl," BUFPARAMS",metal?",device const BoxNode* nodes,device const uint* order,device const Prim* prims":"");
    body=gpu_radix_detail::replaceAll(body," BUFARGS",metal?",nodes,order,prims":"");
    return gpuKernelSource(metal,{{"BoxNode","nodes"},{"uint","order"},{"Prim","prims"},{"vec4","queries"},{"vec4","results",false}},
                           "uvec4 info; vec4 trace;",decl,body);
}
} // namespace gpu_sdfbvh_detail

class GpuSdfPrimitiveBvh {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,5);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,{{gpu_sdfbvh_detail::source(true),gpu_sdfbvh_detail::source(false),5}},"SPATIUM GPU SDF primitive BVH");
    }
    // queries: 2 float4 per query (point | ray origin, ray dir xyz + tMax); results float4.
    bool dispatch(gfx::Device& d,gfx::BufferHandle nodes,gfx::BufferHandle order,gfx::BufferHandle prims,gfx::BufferHandle queries,
                  gfx::BufferHandle results,const GpuSdfQueryParams& p,uint32_t primitiveCount){
        if(!set_.ready(d)||!d.frameSerial()||!p.info[0]||!p.info[1]||p.info[2]>1||(p.info[2]==1&&(!p.info[3]||!(p.trace[0]>0))))return false;
        if(!gpuBuffersDistinct({nodes,order,prims,queries,results}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,nodes,size_t(p.info[1])*sizeof(GpuBoxNode))||!bufferFits(d,order,size_t(primitiveCount)*4)||
           !bufferFits(d,prims,size_t(primitiveCount)*sizeof(GpuSdfPrimitive))||!bufferFits(d,queries,size_t(p.info[0])*32)||
           !bufferFits(d,results,size_t(p.info[0])*16))return false;
        return set_.encode(d,0,{nodes,order,prims,queries,results},&p,sizeof p,p.info[0]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
