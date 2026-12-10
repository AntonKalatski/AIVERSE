#pragma once
#include "CascadedShadowCulling.h"
#include "GpuComputeKernel.h"

namespace aiverse::spatial {

// GPU twin of CascadedShadowCull::casterMask (SPATIUM stage 45): one thread
// per caster box tests every cascade with the same far-extent test and 2D
// separating-axis test as DirectionalShadowCull, in float. Box axes are the
// perpendiculars of the projected world axes (the edges of a projected box
// are parallel to them), frustum axes the edge normals of the CPU hull.
// The GPU tolerance is kGpuCascadeSlack times the CPU one, so a GPU mask is
// always a superset of the CPU mask (never drops a needed caster) and equal
// except for boxes within that tolerance of a cascade boundary.
inline constexpr float kGpuCascadeSlack=8.0f;
struct alignas(16) GpuCascade {
    std::array<float,4> light{};  // xyz, w = far extent along the light
    std::array<float,4> u{};      // xyz, w = tolerance
    std::array<float,4> v{};      // xyz, w = hull point count (<= 8)
    std::array<float,16> hull{};  // up to 8 CCW (u,v) points
};
static_assert(sizeof(GpuCascade)==112);
struct alignas(16) GpuCascadeParams {
    std::array<uint32_t,4> info{}; // casters, cascades
};
inline std::vector<GpuCascade> packGpuCascades(const CascadedShadowCull& csm){
    std::vector<GpuCascade> out;
    for(const auto& c:csm.cascades()){
        GpuCascade g;
        const auto& cull=c.cull;
        if(cull.frustumHull().size()>8)throw std::invalid_argument("cascade hull exceeds 8 points");
        for(int a=0;a<3;++a){g.light[size_t(a)]=cull.light()[size_t(a)];g.u[size_t(a)]=cull.u()[size_t(a)];g.v[size_t(a)]=cull.v()[size_t(a)];}
        g.light[3]=float(cull.frustumFar());g.u[3]=float(cull.tolerance())*kGpuCascadeSlack;
        g.v[3]=float(cull.frustumHull().size());
        for(size_t k=0;k<cull.frustumHull().size();++k){g.hull[2*k]=float(cull.frustumHull()[k][0]);g.hull[2*k+1]=float(cull.frustumHull()[k][1]);}
        out.push_back(g);
    }
    return out;
}

namespace gpu_csm_detail {
inline constexpr char kDecl[]=R"S(
struct Box { vec4 lo,hi; };
struct Cascade { vec4 light,u,v; vec4 hull[4]; };
vec2 hullPoint(Cascade c,uint k){vec4 h=c.hull[k>>1u];return (k&1u)!=0u?h.zw:h.xy;}
)S";
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    Box b=casters[i];
    uint mask=0u;
    for(uint c=0u;c<p.info.y;++c){
        Cascade cs=cascades[c];
        float eps=cs.u.w;
        vec2 pts[8];float nearest=3.4e38;
        for(uint k=0u;k<8u;++k){
            vec3 q=vec3((k&1u)!=0u?b.hi.x:b.lo.x,(k&2u)!=0u?b.hi.y:b.lo.y,(k&4u)!=0u?b.hi.z:b.lo.z);
            pts[k]=vec2(dot(q,cs.u.xyz),dot(q,cs.v.xyz));
            nearest=min(nearest,dot(q,cs.light.xyz));
        }
        if(nearest>cs.light.w+eps)continue;
        uint hn=uint(cs.v.w);
        bool separated=false;
        for(uint e=0u;e<hn&&!separated;++e){
            vec2 pa=hullPoint(cs,e),pb=hullPoint(cs,(e+1u)%hn);
            vec2 axis=vec2(pb.y-pa.y,pa.x-pb.x);
            float aMax=-3.4e38,bMin=3.4e38;
            for(uint k=0u;k<hn;++k)aMax=max(aMax,dot(axis,hullPoint(cs,k)));
            for(uint k=0u;k<8u;++k)bMin=min(bMin,dot(axis,pts[k]));
            if(bMin>aMax+eps*length(axis))separated=true;
        }
        for(uint a=0u;a<3u&&!separated;++a){
            vec2 dir=vec2(cs.u[a],cs.v[a]);
            vec2 axis=vec2(dir.y,-dir.x);
            float len=length(axis);
            if(len<1e-6)continue;
            float aMin=3.4e38,aMax=-3.4e38,bMin=3.4e38,bMax=-3.4e38;
            for(uint k=0u;k<hn;++k){float s=dot(axis,hullPoint(cs,k));aMin=min(aMin,s);aMax=max(aMax,s);}
            for(uint k=0u;k<8u;++k){float s=dot(axis,pts[k]);bMin=min(bMin,s);bMax=max(bMax,s);}
            if(bMin>aMax+eps*len||aMin>bMax+eps*len)separated=true;
        }
        if(!separated)mask|=1u<<c;
    }
    masks[i]=mask;
)S";
inline std::string source(bool metal){
    return gpuKernelSource(metal,{{"Box","casters"},{"Cascade","cascades"},{"uint","masks",false}},"uvec4 info;",kDecl,kBody);
}
} // namespace gpu_csm_detail

class GpuCascadedShadowCull {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,3);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,{{gpu_csm_detail::source(true),gpu_csm_detail::source(false),3}},"SPATIUM GPU cascaded shadow cull");
    }
    // casters: GpuBounds per caster; cascades: packGpuCascades; masks: uint per caster.
    bool dispatch(gfx::Device& d,gfx::BufferHandle casters,gfx::BufferHandle cascades,gfx::BufferHandle masks,const GpuCascadeParams& p){
        if(!set_.ready(d)||!d.frameSerial()||!p.info[0]||!p.info[1]||p.info[1]>8||!gpuBuffersDistinct({casters,cascades,masks}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,casters,size_t(p.info[0])*sizeof(GpuBounds))||!bufferFits(d,cascades,size_t(p.info[1])*sizeof(GpuCascade))||
           !bufferFits(d,masks,size_t(p.info[0])*4))return false;
        return set_.encode(d,0,{casters,cascades,masks},&p,sizeof p,p.info[0]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
