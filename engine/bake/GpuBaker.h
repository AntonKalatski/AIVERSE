// GPU path of the lightmap baker (Baker.cpp), Vulkan / GLES 3.1 / Metal from one kernel body.
// GPU-TWIN: exempt — baked output, not sim state; tolerance-verified. The baker is a float Monte Carlo path tracer;
// a fixed-point rewrite was declined (user decision 2026-12-12), so the GPU path is checked against the CPU baker
// within a stated tolerance instead of bit for bit.
//
// What runs where: bakeLightingWith (Baker.cpp) does the scene build, regions, rasterization, denoise, dilation,
// RGBM encoding and probes exactly as the CPU bake; only the per-texel integration of each page (hemisphere paths,
// bounces, sun / light shadow rays, sun visibility mask, AO, directional moments) runs here. It is the same
// algorithm line by line with the same random streams (PCG32 on (lo, hi) pairs, keyed by the texel like the CPU)
// and the same R2 sample pattern. Differences come from float rounding and from the GPU BVH (an object-median
// FloatBoxHierarchy over the same triangles instead of the CPU's binned SAH tree): a ray that grazes an edge can
// hit a different triangle, after which that texel's path diverges. The check is therefore statistical: decoded
// lightmap PSNR and mean absolute difference over every page (tests bake_gpu_vulkan / bake_gpu_gles / bake_gpu_metal).
//
// The integrator submits its own frames (beginFrame / endFrame / wait) on the device it is given: use a device the
// baking thread owns (offline / headless), not one a renderer is drawing with.
#pragma once
#include "BakerInternal.h"
#include "engine/core/GpuInt64.h"
#include "engine/spatial/FloatBoxHierarchy.h"
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuFixedPoint.h"
#include <cstring>
#include <memory>

namespace aiverse::bake {

namespace gpu_bake_detail {
struct alignas(16) GTri {   // BVH order
    std::array<float, 4> v0{}, e1{}, e2{}, n0{}, n1{}, n2{}, fn{}, uv01{}, uv2{};
    std::array<uint32_t, 4> col{};   // colors[3], material
};
struct alignas(16) GMat {
    std::array<float, 4> albedo{};     // rgb, alphaCutoff
    std::array<float, 4> emissive{};
    std::array<uint32_t, 4> tex{};     // texel offset, width, height, flags (1 vertex colors, 2 double sided, 4 texture, 8 masked)
};
struct alignas(16) GLight { std::array<float, 4> posR{}, color{}, dir{}, extra{}; };   // color.w bakedOnly, dir.w cosOuter, extra.x cosInner
struct alignas(16) GTexel { std::array<float, 4> pos{}, nrm{}, fn{}; std::array<uint32_t, 4> key{}; };
struct alignas(16) GOut { std::array<float, 4> ind{}, dir{}, mom{}; };   // ind.w valid, dir.w mask
static_assert(sizeof(GTri) == 160 && sizeof(GMat) == 48 && sizeof(GLight) == 64 && sizeof(GTexel) == 64 && sizeof(GOut) == 48);
struct alignas(16) Params {
    std::array<uint32_t, 4> info{};     // texels this dispatch, first texel, lights, flags (1 sun, 2 directional, 4 subtractive)
    std::array<uint32_t, 4> counts{};   // samples, bounces, maskSamples, nodes
    std::array<float, 4> sunDir{};      // xyz, sunCos
    std::array<float, 4> sunColor{};    // rgb, eps
    std::array<float, 4> skyTop{};      // rgb, intensity
    std::array<float, 4> skyGround{};   // rgb, texelWorld
    std::array<float, 4> misc{};        // indirectIntensity, aoDistance, aoStrength
};

inline constexpr char kTypes[] = R"S(
struct GNode { vec4 lo; vec4 hi; uvec4 info; };
struct GTri { vec4 v0; vec4 e1; vec4 e2; vec4 n0; vec4 n1; vec4 n2; vec4 fn; vec4 uv01; vec4 uv2; uvec4 col; };
struct GMat { vec4 albedo; vec4 emissive; uvec4 tex; };
struct GLight { vec4 posR; vec4 color; vec4 dir; vec4 extra; };
struct GTexel { vec4 pos; vec4 nrm; vec4 fn; uvec4 key; };
struct GOut { vec4 ind; vec4 dir; vec4 mom; };
struct Hit { float t; float u; float v; uint tri; };
#ifdef __METAL_VERSION__
#define BUFS ,device const GNode* nodes,device const GTri* tris,device const GMat* mats,device const GLight* lights,device const uint* tex
#define BUFA ,nodes,tris,mats,lights,tex
#else
#define BUFS
#define BUFA
#endif
)S";
// Integer RNG and sampling helpers (no buffer access).
inline constexpr char kPure[] = R"S(
uint bakeRngNext(INOUT(uvec2) st){
    uvec2 old=st;
    st=xAdd(lMul(old,uvec2(0x4c957f2du,0x5851f42du)),uvec2(0xf767814fu,0x14057b7eu));
    uint xs=lShr(lXor(lShr(old,18u),old),27u).x,rot=old.y>>27u;
    return (xs>>rot)|(xs<<((32u-rot)&31u));
}
float bakeUniform(INOUT(uvec2) st){return float(bakeRngNext(st)>>8u)*(1.0/16777216.0);}
uvec2 bakeRngInit(uvec2 key){
    uvec2 st=xAdd(lMul(key,uvec2(0x4c957f2du,0x5851f42du)),uvec2(0xf767814fu,0x14057b7eu));
    bakeRngNext(st);bakeRngNext(st);
    return st;
}
vec3 bakeNormalize(vec3 a){float l=sqrt(dot(a,a));return l>1e-8?a*(1.0/l):vec3(0.0,1.0,0.0);}
float bakeLuma(vec3 c){return 0.2126*c.x+0.7152*c.y+0.0722*c.z;}
void bakeBasis(vec3 n,OUT(vec3) t,OUT(vec3) b){
    float s=n.z>=0.0?1.0:-1.0,a=-1.0/(s+n.z),bb=n.x*n.y*a;
    t=vec3(1.0+s*n.x*n.x*a,s*bb,-s*n.x);
    b=vec3(bb,s+n.y*n.y*a,-n.y);
}
vec3 bakeCosineDir(vec3 n,float u1,float u2){
    float r=sqrt(u1),phi=6.2831853*u2;
    vec3 t,b;bakeBasis(n,t,b);
    float z=sqrt(max(0.0,1.0-u1));
    return bakeNormalize(t*(r*cos(phi))+b*(r*sin(phi))+n*z);
}
vec3 bakeConeDir(vec3 axis,float cosMax,float u1,float u2){
    float c=1.0-u1*(1.0-cosMax),s=sqrt(max(0.0,1.0-c*c)),phi=6.2831853*u2;
    vec3 t,b;bakeBasis(axis,t,b);
    return bakeNormalize(t*(s*cos(phi))+b*(s*sin(phi))+axis*c);
}
float bakeLin(uint c){float s=float(c)/255.0;return s*(s*(s*0.305306011+0.682171111)+0.012522878);}
)S";
// Functions that read the scene buffers.
inline constexpr char kScene[] = R"S(// @functions
uint bakeTexel(GMat m,float tu,float tv BUFS){
    tu-=floor(tu);tv-=floor(tv);
    int w=int(m.tex.y),h=int(m.tex.z);
    int x=min(w-1,int(tu*float(w))),y=min(h-1,int(tv*float(h)));
    return tex[m.tex.x+uint(y)*uint(w)+uint(x)];
}
bool bakeAlphaPresent(uint id,float u,float v BUFS){
    GTri t=tris[id];GMat m=mats[t.col.w];
    if((m.tex.w&8u)==0u)return true;
    float w=1.0-u-v;
    float tu=t.uv01.x*w+t.uv01.z*u+t.uv2.x*v,tv=t.uv01.y*w+t.uv01.w*u+t.uv2.y*v;
    uint px=bakeTexel(m,tu,tv BUFA);
    return float(px>>24u)/255.0>=m.albedo.w;
}
// TriangleBvh::trace over the GPU hierarchy (closest hit, or any hit).
bool bakeTrace(vec3 org,vec3 dir,float tmin,float tmax,bool any,OUT(Hit) hit,uint nodeCount BUFS){
    hit.t=0.0;hit.u=0.0;hit.v=0.0;hit.tri=0xffffffffu;
    if(nodeCount==0u)return false;
    vec3 inv;
    inv.x=1.0/(abs(dir.x)>1e-12?dir.x:1e-12);
    inv.y=1.0/(abs(dir.y)>1e-12?dir.y:1e-12);
    inv.z=1.0/(abs(dir.z)>1e-12?dir.z:1e-12);
    uint stack[64];int sp=0;stack[0]=0u;sp=1;
    bool found=false;float best=tmax;
    while(sp>0){
        sp--;GNode n=nodes[stack[sp]];
        float lo=0.0,hi=best;
        for(int a=0;a<3;++a){
            float ta=(n.lo[a]-org[a])*inv[a],tb=(n.hi[a]-org[a])*inv[a];
            if(ta>tb){float tt=ta;ta=tb;tb=tt;}
            lo=max(lo,ta);hi=min(hi,tb*1.0000004);
        }
        if(!(lo<=hi))continue;
        if(n.info.z==0xffffffffu){
            for(uint j=n.info.x;j<n.info.x+n.info.y;++j){
                GTri t=tris[j];
                vec3 e1=t.e1.xyz,e2=t.e2.xyz;
                vec3 pv=cross(dir,e2);
                float det=dot(e1,pv);
                if(abs(det)<1e-12)continue;
                float id=1.0/det;
                vec3 s=org-t.v0.xyz;
                float u=dot(s,pv)*id;
                if(u<0.0||u>1.0)continue;
                vec3 q=cross(s,e1);
                float v=dot(dir,q)*id;
                if(v<0.0||u+v>1.0)continue;
                float tt=dot(e2,q)*id;
                if(tt<=tmin||tt>=best)continue;
                if(!bakeAlphaPresent(j,u,v BUFA))continue;
                if(any)return true;
                best=tt;found=true;hit.t=tt;hit.u=u;hit.v=v;hit.tri=j;
            }
            continue;
        }
        if(sp>62)continue;
        stack[sp]=n.info.w;stack[sp+1]=n.info.z;sp+=2;   // left on top
    }
    return found;
}
vec3 bakeAlbedo(GTri t,float u,float v BUFS){
    GMat m=mats[t.col.w];
    vec3 a=m.albedo.xyz;
    if((m.tex.w&1u)!=0u&&((t.col.x&t.col.y&t.col.z&0xffffffu)!=0xffffffu)){
        vec3 c0=vec3(float(t.col.x&255u),float((t.col.x>>8u)&255u),float((t.col.x>>16u)&255u))*(1.0/255.0);
        vec3 c1=vec3(float(t.col.y&255u),float((t.col.y>>8u)&255u),float((t.col.y>>16u)&255u))*(1.0/255.0);
        vec3 c2=vec3(float(t.col.z&255u),float((t.col.z>>8u)&255u),float((t.col.z>>16u)&255u))*(1.0/255.0);
        a=a*(c0*(1.0-u-v)+c1*u+c2*v);
    }
    if((m.tex.w&4u)!=0u){
        float w=1.0-u-v;
        uint px=bakeTexel(m,t.uv01.x*w+t.uv01.z*u+t.uv2.x*v,t.uv01.y*w+t.uv01.w*u+t.uv2.y*v BUFA);
        a=a*vec3(bakeLin(px&255u),bakeLin((px>>8u)&255u),bakeLin((px>>16u)&255u));
    }
    return vec3(min(a.x,0.98),min(a.y,0.98),min(a.z,0.98));
}
)S";
// SceneRT::direct and SceneRT::radiance; P carries the uniforms (Metal: functions cannot see p).
inline constexpr char kShade[] = R"S(
struct BakeP { vec3 sunDir; float sunCos; vec3 sunColor; float eps; vec3 skyTop; float skyIntensity; vec3 skyGround; uint lightCount; bool sunOn; uint nodeCount; };
vec3 bakeSky(BakeP P,vec3 d){
    float t=0.5+0.75*d.y;
    vec3 c=P.skyGround+(P.skyTop-P.skyGround)*t;
    return vec3(max(c.x,0.0),max(c.y,0.0),max(c.z,0.0))*P.skyIntensity;
}
vec3 bakeDirect(BakeP P,vec3 pos,vec3 n,INOUT(uvec2) rng,bool withSun,int lightsFilter,bool useMoment,INOUT(vec3) moment BUFS){
    vec3 sum=vec3(0.0);
    Hit h;
    if(withSun&&P.sunOn){
        float u1=bakeUniform(rng),u2=bakeUniform(rng);
        vec3 d=bakeConeDir(P.sunDir,P.sunCos,u1,u2);
        float ndl=dot(n,d);
        if(ndl>0.0&&!bakeTrace(pos+n*P.eps,d,0.0,1e30,true,h,P.nodeCount BUFA))sum+=P.sunColor*ndl;
    }
    if(lightsFilter>0)
        for(uint li=0u;li<P.lightCount;++li){
            GLight l=lights[li];
            if(lightsFilter==1&&l.color.w==0.0)continue;
            vec3 d=l.posR.xyz-pos;
            float d2=dot(d,d),r=l.posR.w;
            if(d2>=r*r||d2<1e-8)continue;
            float a=1.0-d2/(r*r);
            a*=a;
            float dist=sqrt(d2);
            d=d*(1.0/dist);
            if(l.dir.w>-1.5){
                float c=dot(-d,bakeNormalize(l.dir.xyz));
                float sp=clamp((c-l.dir.w)/max(l.extra.x-l.dir.w,1e-4),0.0,1.0);
                float s3=sp*sp*(3.0-2.0*sp);
                a*=s3*s3;
            }
            float ndl=dot(n,d);
            if(ndl<=0.0||a<=0.0)continue;
            if(!bakeTrace(pos+n*P.eps,d,0.0,dist-P.eps*2.0,true,h,P.nodeCount BUFA)){
                vec3 energy=l.color.xyz*(a*ndl);
                sum+=energy;
                if(useMoment)moment+=d*bakeLuma(energy);
            }
        }
    return sum;
}
vec3 bakeRadiance(BakeP P,vec3 org,vec3 dir,INOUT(uvec2) rng,int bounces,OUT(bool) backFirst,OUT(float) firstT BUFS){
    vec3 result=vec3(0.0),through=vec3(1.0);
    backFirst=false;firstT=0.0;
    vec3 unused=vec3(0.0);
    for(int b=0;;++b){
        Hit h;
        if(!bakeTrace(org,dir,0.0,1e30,false,h,P.nodeCount BUFA)){
            result+=through*bakeSky(P,dir);
            if(b==0)firstT=1e30;
            break;
        }
        GTri t=tris[h.tri];
        float w=1.0-h.u-h.v;
        vec3 spos=org+dir*h.t;
        vec3 sn=bakeNormalize(t.n0.xyz*w+t.n1.xyz*h.u+t.n2.xyz*h.v);
        GMat m=mats[t.col.w];
        bool back=dot(t.fn.xyz,dir)>0.0;
        if(back&&(m.tex.w&2u)!=0u){back=false;sn=-sn;}
        else if(dot(sn,t.fn.xyz)<0.0)sn=t.fn.xyz;
        vec3 albedo=bakeAlbedo(t,h.u,h.v BUFA);
        if(b==0){backFirst=back;firstT=h.t;}
        if(back)break;
        result+=through*m.emissive.xyz;
        if(b>=bounces)break;
        result+=(through*albedo)*bakeDirect(P,spos,sn,rng,true,2,false,unused BUFA);
        if(b+1>=bounces)break;
        through=through*albedo;
        if(max(through.x,max(through.y,through.z))<0.01)break;
        float u1=bakeUniform(rng),u2=bakeUniform(rng);
        dir=bakeCosineDir(sn,u1,u2);
        org=spos+sn*P.eps;
    }
    return result;
}
)S";
// One texel of the Baker.cpp integration loop.
inline constexpr char kBody[] = R"S(
    if(i>=p.info.x)return;
    BakeP P;
    P.sunDir=p.sunDir.xyz;P.sunCos=p.sunDir.w;P.sunColor=p.sunColor.xyz;P.eps=p.sunColor.w;
    P.skyTop=p.skyTop.xyz;P.skyIntensity=p.skyTop.w;P.skyGround=p.skyGround.xyz;
    P.lightCount=p.info.z;P.sunOn=(p.info.w&1u)!=0u;P.nodeCount=p.counts.w;
    bool directional=(p.info.w&2u)!=0u,subtractive=(p.info.w&4u)!=0u;
    int samples=int(p.counts.x),bounces=int(p.counts.y),maskSamples=int(p.counts.z);
    float texelWorld=p.skyGround.w,indirectIntensity=p.misc.x,aoDistance=p.misc.y,aoStrength=p.misc.z;
    uint ti=p.info.y+i;
    GTexel tx=texels[ti];
    GOut o;o.ind=vec4(0.0);o.dir=vec4(0.0);o.mom=vec4(0.0);
    uvec2 rng=bakeRngInit(uvec2(tx.key.x,tx.key.y));
    vec3 nrm=tx.nrm.xyz,fn=tx.fn.xyz;
    vec3 org=tx.pos.xyz+fn*P.eps;
    float r1=bakeUniform(rng),r2=bakeUniform(rng);
    vec3 sum=vec3(0.0),moment=vec3(0.0);
    int back=0,aoHits=0;
    for(int s=0;s<samples;++s){
        float u1=r1+0.7548776662*float(s+1),u2=r2+0.5698402910*float(s+1);
        u1-=floor(u1);u2-=floor(u2);
        vec3 d=bakeCosineDir(nrm,u1,u2);
        if(dot(d,fn)<=0.0)continue;
        bool bf=false;float t=0.0;
        vec3 incoming=bakeRadiance(P,org,d,rng,bounces,bf,t BUFA);
        sum+=incoming;
        if(directional)moment+=d*bakeLuma(incoming);
        if(bf&&t<texelWorld*2.0)back++;
        if(aoDistance>0.0&&t<aoDistance)aoHits++;
    }
    if(back*10>samples){outv[i]=o;return;}
    vec3 ind=sum*(indirectIntensity/float(samples));
    if(aoDistance>0.0){
        float base=max(0.0,1.0-float(aoHits)/float(samples));
        ind=ind*(aoStrength==0.0?1.0:(base==0.0?0.0:pow(base,aoStrength)));
    }
    float vis=0.0;
    Hit h;
    if(P.sunOn){
        for(int s=0;s<maskSamples;++s){
            float u1=bakeUniform(rng),u2=bakeUniform(rng);
            vec3 d=bakeConeDir(P.sunDir,P.sunCos,u1,u2);
            if(!bakeTrace(org,d,0.0,1e30,true,h,P.nodeCount BUFA))vis+=1.0;
        }
        vis/=float(maskSamples);
    }
    if(directional){
        moment=moment*(1.0/max(bakeLuma(sum),1e-6));
        float len=sqrt(dot(moment,moment));
        moment=moment*(clamp(3.0*len-2.0,0.0,1.0)*bakeLuma(ind)/max(len,1e-6));
    }
    vec3 dir=bakeDirect(P,org,nrm,rng,false,1,directional,moment BUFA);
    if(subtractive&&P.sunOn){
        vec3 sun=P.sunColor*(max(0.0,dot(nrm,P.sunDir))*vis);
        dir+=sun;
        moment+=P.sunDir*bakeLuma(sun);
    }
    if(directional)moment=moment*(1.0/max(bakeLuma(ind+dir),1e-6));
    o.ind=vec4(ind,1.0);o.dir=vec4(dir,vis);o.mom=vec4(moment,0.0);
    outv[i]=o;
)S";
inline constexpr char kParams[] = "uvec4 info; uvec4 counts; vec4 sunDir; vec4 sunColor; vec4 skyTop; vec4 skyGround; vec4 misc;";
inline std::string source(bool metal) {
    const std::string decl = std::string(kTypes) + spatial::kGpuFixedFunctions + kGpuInt64Functions + kPure + kScene + kShade;
    return spatial::gpuKernelSource(metal,
        {{"GNode", "nodes"}, {"GTri", "tris"}, {"GMat", "mats"}, {"GLight", "lights"}, {"uint", "tex"},
         {"GTexel", "texels"}, {"GOut", "outv", false}},
        kParams, decl, kBody);
}
inline std::array<float, 4> f4(render::float3 v, float w = 0) { return {v.x, v.y, v.z, w}; }
} // namespace gpu_bake_detail

// Owns the kernel and the uploaded scene of the bake in progress.
class GpuLightBaker {
    spatial::GpuKernelSet set_;
    gfx::Device* device_ = nullptr;
    const detail::SceneRT* scene_ = nullptr;
    gfx::BufferHandle nodes_, tris_, mats_, lights_, tex_;
    uint32_t nodeCount_ = 0, lightCount_ = 0;
    void releaseScene() {
        if (!device_) return;
        for (auto* h : {&nodes_, &tris_, &mats_, &lights_, &tex_}) if (h->valid()) { device_->destroyBuffer(*h); *h = {}; }
        scene_ = nullptr;
    }
    gfx::BufferHandle make(size_t bytes, const void* data) {
        gfx::BufferDesc bd{}; bd.type = gfx::BufferType::Storage; bd.size = std::max<size_t>(bytes, 64);
        std::vector<uint8_t> pad;
        if (data && bytes < bd.size) { pad.assign(bd.size, 0); std::memcpy(pad.data(), data, bytes); data = pad.data(); }
        bd.data = data;
        return device_->createBuffer(bd);
    }
    bool upload(const detail::SceneRT& rt, bool fresh, std::string& error) {
        using namespace gpu_bake_detail;
        if (scene_ == &rt && !fresh) return true;
        releaseScene();
        const BakeScene& sc = *rt.scene;
        std::vector<std::array<float, 6>> boxes(rt.geometry.size());
        for (size_t i = 0; i < boxes.size(); ++i) {
            const auto& g = rt.geometry[i];
            const render::float3 a = g.v0, b = g.v0 + g.e1, c = g.v0 + g.e2;
            boxes[i] = {std::min({a.x, b.x, c.x}), std::min({a.y, b.y, c.y}), std::min({a.z, b.z, c.z}),
                        std::max({a.x, b.x, c.x}), std::max({a.y, b.y, c.y}), std::max({a.z, b.z, c.z})};
        }
        spatial::FloatBoxHierarchy h; h.build(boxes, 4);
        std::vector<GTri> tris(rt.geometry.size());
        for (size_t j = 0; j < h.order.size(); ++j) {
            const auto& g = rt.geometry[h.order[j]];
            const detail::Tri& t = rt.tris[g.id];
            GTri& o = tris[j];
            o.v0 = f4(g.v0); o.e1 = f4(g.e1); o.e2 = f4(g.e2);
            o.n0 = f4(t.n0); o.n1 = f4(t.n1); o.n2 = f4(t.n2); o.fn = f4(t.fn);
            o.uv01 = {t.t0.x, t.t0.y, t.t1.x, t.t1.y}; o.uv2 = {t.t2.x, t.t2.y, 0, 0};
            o.col = {t.colors[0], t.colors[1], t.colors[2], t.material};
        }
        std::vector<GMat> mats(sc.materials.size());
        std::vector<uint32_t> texels;
        for (size_t m = 0; m < mats.size(); ++m) {
            const BakeMaterial& bm = sc.materials[m];
            GMat& o = mats[m];
            o.albedo = f4(bm.albedo, bm.alphaCutoff); o.emissive = f4(bm.emissive);
            uint32_t flags = (bm.vertexColors ? 1u : 0u) | (bm.doubleSided ? 2u : 0u);
            const auto& img = bm.texture;
            if (img && img->width > 0 && img->rgba.size() >= size_t(img->width) * size_t(img->height) * 4) {
                o.tex = {uint32_t(texels.size()), uint32_t(img->width), uint32_t(img->height), 0};
                for (size_t k = 0; k < size_t(img->width) * size_t(img->height); ++k)
                    texels.push_back(uint32_t(img->rgba[k * 4]) | uint32_t(img->rgba[k * 4 + 1]) << 8 |
                                     uint32_t(img->rgba[k * 4 + 2]) << 16 | uint32_t(img->rgba[k * 4 + 3]) << 24);
                flags |= 4u;
                if (bm.alphaCutoff >= 0) flags |= 8u;
            }   // a short image: the CPU alpha test reads it as present and albedo ignores it, so neither flag
            o.tex[3] = flags;
        }
        std::vector<GLight> lights;
        for (const auto& l : sc.lights) {
            GLight o;
            o.posR = f4(l.pos, l.radius); o.color = f4(l.color, l.bakedOnly ? 1.f : 0.f);
            o.dir = f4(l.dir, l.cosOuter); o.extra = {l.cosInner, 0, 0, 0};
            lights.push_back(o);
        }
        nodeCount_ = uint32_t(h.nodes.size()); lightCount_ = uint32_t(lights.size());
        nodes_ = make(h.nodes.size() * sizeof(spatial::GpuBoxNode), h.nodes.data());
        tris_ = make(tris.size() * sizeof(GTri), tris.data());
        mats_ = make(mats.size() * sizeof(GMat), mats.data());
        lights_ = make(lights.size() * sizeof(GLight), lights.data());
        tex_ = make(texels.size() * 4, texels.data());
        if (!nodes_.valid() || !tris_.valid() || !mats_.valid() || !lights_.valid() || !tex_.valid()) {
            error = "GPU bake: scene upload failed: " + device_->lastError(); releaseScene(); return false;
        }
        scene_ = &rt;
        return true;
    }
public:
    // Paths per dispatch (texels x samples x (bounces + 1)): keeps each submit short.
    uint64_t workPerSubmit = 1u << 21;
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 7); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        if (device_ && device_ != &d) return false;
        device_ = &d;
        return set_.initialize(d, {{gpu_bake_detail::source(true), gpu_bake_detail::source(false), 7}}, "GPU light baker");
    }
    void shutdown(gfx::Device& d) { releaseScene(); set_.shutdown(d); device_ = nullptr; }
    void releaseUploads() { releaseScene(); }

    // One page of bakeLightingWith.
    bool integrate(const detail::SceneRT& rt, const BakeSettings& st, size_t page, int W, int H,
                   const std::vector<detail::BakeTexel>& g, detail::BakePageResult& R, std::string& error) {
        using namespace gpu_bake_detail;
        if (!device_ || !set_.ready(*device_)) { error = "GPU bake: kernel not ready"; return false; }
        gfx::Device& d = *device_;
        if (!upload(rt, page == 0, error)) return false;   // page 0 starts a bake: never reuse a previous scene
        std::vector<GTexel> tx;
        std::vector<uint32_t> where;
        for (size_t at = 0; at < size_t(W) * size_t(H); ++at) {
            const auto& t = g[at];
            if (t.region < 0) continue;
            const uint64_t key = detail::mixKey(detail::mixKey(st.seed, page), at);
            GTexel o;
            o.pos = f4(t.pos); o.nrm = f4(t.nrm); o.fn = f4(t.fn);
            o.key = {uint32_t(key), uint32_t(key >> 32), 1, 0};
            tx.push_back(o); where.push_back(uint32_t(at));
        }
        if (tx.empty()) return true;
        Params p;
        p.info = {0, 0, lightCount_, (rt.scene->sun.on ? 1u : 0u) | (st.directional ? 2u : 0u) | (st.mode == BakedMode::Subtractive ? 4u : 0u)};
        p.counts = {uint32_t(st.samples), uint32_t(st.bounces), uint32_t(st.maskSamples), nodeCount_};
        p.sunDir = f4(rt.sunDir, rt.sunCos); p.sunColor = f4(rt.sunColor, rt.eps);
        p.skyTop = f4(rt.scene->sky.sky, rt.scene->sky.intensity);
        p.skyGround = f4(rt.scene->sky.ground, 1.0f / std::max(st.texelsPerUnit, 0.01f));
        p.misc = {st.indirectIntensity, st.aoDistance, st.aoStrength, 0};
        const gfx::BufferHandle tb = make(tx.size() * sizeof(GTexel), tx.data()), ob = make(tx.size() * sizeof(GOut), nullptr);
        if (!tb.valid() || !ob.valid()) {
            if (tb.valid()) d.destroyBuffer(tb);
            if (ob.valid()) d.destroyBuffer(ob);
            error = "GPU bake: texel buffers: " + d.lastError(); return false;
        }
        const uint64_t perTexel = uint64_t(st.samples) * uint64_t(st.bounces + 1) + uint64_t(st.maskSamples);
        const uint32_t step = uint32_t(std::clamp<uint64_t>(workPerSubmit / std::max<uint64_t>(perTexel, 1), 64, spatial::kMaxGpuQueryEntries));
        bool ok = true;
        std::vector<GOut> outv(tx.size());
        for (uint32_t first = 0; first < tx.size() && ok; first += step) {
            p.info[0] = std::min<uint32_t>(step, uint32_t(tx.size()) - first);
            p.info[1] = first;
            d.beginFrame(8, 8);
            ok = set_.encode(d, 0, {nodes_, tris_, mats_, lights_, tex_, tb, ob}, &p, sizeof p, p.info[0]) ||
                 (error = "GPU bake: encode: " + d.lastError(), false);
            // outputs are indexed by thread: copy this chunk after each submit
            d.endFrame();
            if (ok && !(d.waitForSubmittedGpuWork() && d.gpuHealthy())) { error = "GPU bake: GPU failure: " + d.lastError(); ok = false; }
            if (ok) {
                std::vector<GOut> part(p.info[0]);
                if (!d.readBuffer(ob, part.data(), part.size() * sizeof(GOut))) { error = "GPU bake: read back"; ok = false; }
                else std::copy(part.begin(), part.end(), outv.begin() + first);
            }
        }
        d.destroyBuffer(tb); d.destroyBuffer(ob);
        if (!ok) return false;
        for (size_t k = 0; k < tx.size(); ++k) {
            const GOut& o = outv[k];
            if (o.ind[3] == 0.0f) continue;   // buried texel: dilation fills it (CPU: continue)
            const size_t at = where[k];
            R.indirect[at * 3] = o.ind[0]; R.indirect[at * 3 + 1] = o.ind[1]; R.indirect[at * 3 + 2] = o.ind[2];
            R.direct[at * 3] = o.dir[0]; R.direct[at * 3 + 1] = o.dir[1]; R.direct[at * 3 + 2] = o.dir[2];
            R.mask[at] = o.dir[3];
            if (st.directional) R.moments[at] = {o.mom[0], o.mom[1], o.mom[2]};
            R.valid[at] = 1;
        }
        return true;
    }
    BakeIntegrator integrator() {
        return [this](const detail::SceneRT& rt, const BakeSettings& st, size_t page, int W, int H,
                      const std::vector<detail::BakeTexel>& g, detail::BakePageResult& R, std::string& error) {
            return integrate(rt, st, page, W, H, g, R, error);
        };
    }
};

// bakeLighting with the texel integration on the GPU (see the header comment for what stays on the CPU).
inline bool bakeLightingGpu(const BakeScene& scene, const BakeSettings& settings, LightmapData& out, std::string& error,
                            gfx::Device& device, GpuLightBaker& baker, const ProgressFn& progress = {}, BakeStats* stats = nullptr) {
    if (!baker.initialize(device)) { error = "GPU light baker unavailable on this device: " + device.lastError(); return false; }
    const bool ok = bakeLightingWith(scene, settings, out, error, progress, stats, baker.integrator());
    baker.releaseUploads();
    return ok;
}

} // namespace aiverse::bake
