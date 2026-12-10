#pragma once
#include "CpuOcclusionRaster.h"
#include "GpuComputeKernel.h"

namespace aiverse::spatial {

// GPU twin of CpuOcclusionRaster (SPATIUM stage 45): the same conservative
// corner-coverage occluder raster on Metal/Vulkan/GLES compute, producing the
// float depth buffer that GpuHzbOcclusion / buildHzbPyramid consume.
//   setup:  one thread per triangle projects it (GL clip convention, same
//           near-plane and w rules) and stores pixel-space edges and far depth;
//   corner: one thread per (occluder, pixel corner) takes the farthest depth
//           of that occluder's triangles covering the corner;
//   resolve: one thread per pixel writes min over occluders of the farthest
//           depth of its four corners, if all four are covered.
// Float instead of double: a corner counts as covered only if it is at least
// kGpuOcclusionEdgeTolerance pixels inside every edge, and depths are pushed
// slightly farther, so the GPU buffer is never nearer than the CPU buffer
// (it can only hide less) and is equal except at silhouettes within the
// tolerance. Occluders per dispatch <= kGpuOcclusionMaxOccluders.
inline constexpr float kGpuOcclusionEdgeTolerance=1e-3f;
inline constexpr uint32_t kGpuOcclusionMaxOccluders=256;
struct alignas(16) GpuOccluder {
    std::array<float,16> clipFromObject{}; // column-major, as CpuOcclusionRaster
    std::array<uint32_t,4> info{};         // first triangle, triangle count (into the triangle list)
};
struct alignas(16) GpuOcclusionTriangle {
    std::array<uint32_t,4> info{};         // vertex indices (into the position buffer), occluder
};
struct alignas(16) GpuOcclusionParams {
    std::array<uint32_t,4> info{};   // width, height, occluders, triangles
    std::array<uint32_t,4> extra{};  // positions
};
static_assert(sizeof(GpuOccluder)==80&&sizeof(GpuOcclusionTriangle)==16);
struct GpuOcclusionBuffers {
    gfx::BufferHandle positions;  // float4 xyz
    gfx::BufferHandle triangles;  // GpuOcclusionTriangle
    gfx::BufferHandle occluders;  // GpuOccluder
    gfx::BufferHandle setup;      // 3 float4 per triangle (scratch)
    gfx::BufferHandle corners;    // occluders * (w+1)*(h+1) floats (scratch)
    gfx::BufferHandle depth;      // w*h floats (output)
};

namespace gpu_occlusion_detail {
inline constexpr char kDecl[]=R"S(
struct Occluder { vec4 m0,m1,m2,m3; uvec4 info; };
struct Tri { uvec4 info; };
)S";
// setup[3t]: px0,px1,px2,zf  setup[3t+1]: py0,py1,py2,valid(1)/sign  setup[3t+2]: bbox x0,y0,x1,y1
inline constexpr char kSetup[]=R"S(
    if(i>=p.info.w)return;
    Tri t=tris[i];
    Occluder o=occluders[t.info.w];
    float W=float(p.info.x),H=float(p.info.y);
    vec3 px=vec3(0.0),py=vec3(0.0);float zf=0.0;bool ok=t.info.w<p.info.z;
    for(int k=0;k<3&&ok;++k){
        uint vi=t.info[k];
        if(vi>=p.extra.x){ok=false;break;}
        vec3 q=pos[vi].xyz;
        vec4 c=o.m0*q.x+o.m1*q.y+o.m2*q.z+o.m3;
        if(!(c.w>1e-5)||c.z<=-c.w){ok=false;break;}
        px[k]=(c.x/c.w*0.5+0.5)*W;py[k]=(c.y/c.w*0.5+0.5)*H;zf=max(zf,c.z/c.w*0.5+0.5);
    }
    float area=(px.y-px.x)*(py.z-py.x)-(px.z-px.x)*(py.y-py.x);
    if(!ok||zf>=1.0||!(abs(area)>1e-12)){setup[3u*i+1u]=vec4(0.0);return;}
    setup[3u*i]=vec4(px,min(1.0,zf*1.000002+2e-6));
    setup[3u*i+1u]=vec4(py,area>0.0?1.0:-1.0);
    setup[3u*i+2u]=vec4(floor(min(px.x,min(px.y,px.z)))-1.0,floor(min(py.x,min(py.y,py.z)))-1.0,
                        ceil(max(px.x,max(px.y,px.z)))+1.0,ceil(max(py.x,max(py.y,py.z)))+1.0);
)S";
inline constexpr char kCorner[]=R"S(
    uint cw=p.info.x+1u,ch=p.info.y+1u,per=cw*ch;
    if(i>=per*p.info.z)return;
    uint oi=i/per,c=i%per;
    float cx=float(c%cw),cy=float(c/cw);
    Occluder o=occluders[oi];
    float best=-1.0;
    for(uint t=o.info.x;t<o.info.x+o.info.y&&t<p.info.w;++t){
        vec4 sy=setup[3u*t+1u];
        if(sy.w==0.0)continue;
        vec4 bb=setup[3u*t+2u];
        if(cx<bb.x||cx>bb.z||cy<bb.y||cy>bb.w)continue;
        vec4 sx=setup[3u*t];
        bool inside=true;
        for(int e=0;e<3&&inside;++e){
            int a=e,b=(e+1)%3;
            float ex=sx[b]-sx[a],ey=sy[b]-sy[a];
            float v=sy.w*(ex*(cy-sy[a])-ey*(cx-sx[a]));
            if(v<TOL*sqrt(ex*ex+ey*ey))inside=false;
        }
        if(inside)best=max(best,sx.w);
    }
    corners[i]=best;
)S";
inline constexpr char kResolve[]=R"S(
    uint w=p.info.x,h=p.info.y;
    if(i>=w*h)return;
    uint x=i%w,y=i/w,cw=w+1u,per=cw*(h+1u);
    float d=1.0;
    for(uint o=0u;o<p.info.z;++o){
        uint base=o*per;
        float c0=corners[base+y*cw+x],c1=corners[base+y*cw+x+1u],c2=corners[base+(y+1u)*cw+x],c3=corners[base+(y+1u)*cw+x+1u];
        if(c0<0.0||c1<0.0||c2<0.0||c3<0.0)continue;
        d=min(d,max(max(c0,c1),max(c2,c3)));
    }
    depth[i]=d;
)S";
inline std::vector<GpuKernelSet::Source> sources(){
    const std::string params="uvec4 info; uvec4 extra;";
    const std::string tol="#define TOL "+std::to_string(kGpuOcclusionEdgeTolerance)+"\n";
    auto both=[&](std::initializer_list<GpuKernelBinding> b,const char* body,uint32_t n){
        return GpuKernelSet::Source{gpuKernelSource(true,b,params,std::string(kDecl)+tol,body),gpuKernelSource(false,b,params,std::string(kDecl)+tol,body),n};
    };
    return {both({{"vec4","pos"},{"Tri","tris"},{"Occluder","occluders"},{"vec4","setup",false}},kSetup,4),
            both({{"vec4","setup"},{"Occluder","occluders"},{"float","corners",false}},kCorner,3),
            both({{"float","corners"},{"float","depth",false}},kResolve,2)};
}
} // namespace gpu_occlusion_detail

class GpuOcclusionRaster {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,4);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,gpu_occlusion_detail::sources(),"SPATIUM GPU occluder raster");
    }
    static size_t cornerBytes(uint32_t w,uint32_t h,uint32_t occluders){return size_t(w+1)*(h+1)*occluders*4;}
    bool dispatch(gfx::Device& d,const GpuOcclusionBuffers& b,const GpuOcclusionParams& p){
        const uint32_t w=p.info[0],h=p.info[1],occ=p.info[2],tris=p.info[3];
        if(!set_.ready(d)||!d.frameSerial()||!w||!h||!occ||occ>kGpuOcclusionMaxOccluders||!tris||!p.extra[0])return false;
        if(uint64_t(w+1)*(h+1)*occ>kMaxGpuQueryEntries)return false;
        if(!gpuBuffersDistinct({b.positions,b.triangles,b.occluders,b.setup,b.corners,b.depth}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,b.positions,size_t(p.extra[0])*16)||!bufferFits(d,b.triangles,size_t(tris)*16)||
           !bufferFits(d,b.occluders,size_t(occ)*sizeof(GpuOccluder))||!bufferFits(d,b.setup,size_t(tris)*48)||
           !bufferFits(d,b.corners,cornerBytes(w,h,occ))||!bufferFits(d,b.depth,size_t(w)*h*4))return false;
        return set_.encode(d,0,{b.positions,b.triangles,b.occluders,b.setup},&p,sizeof p,tris)&&
               set_.encode(d,1,{b.setup,b.occluders,b.corners},&p,sizeof p,(w+1)*(h+1)*occ)&&
               set_.encode(d,2,{b.corners,b.depth},&p,sizeof p,w*h);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
