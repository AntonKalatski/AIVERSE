// Modeling library: GPU twins of the texture bake kernels in TextureBake.h (Vulkan / GLES 3.1 / Metal, one body each).
//  - trace: bakeTraceTexel — cage ray through the target surface over the uploaded FloatBoxHierarchy (same
//    stack order, slab test and Möller–Trumbore as the CPU), tangent-space normal, curvature, hemisphere occlusion
//    from the same direction / rotation tables and the same integer hash;
//  - wear: bakeWearTexel — edge wear, dirt, chips through GpuNoise's latticeSample (the displace modifier's lattice).
// Formulas are the CPU's line by line; the GPU differs by float contraction (fused multiply-add) and the precision of
// sqrt / division, so a ray that grazes an edge can hit the neighbouring triangle or flip an occlusion sample.
// Check: Tolerance (baked texture data, not simulation state), fixture tests/render/compute_gpu_modeling_bake_fixture.h:
//   normals: >= 99.5% of texels within 2e-3 per component, mean error <= 1e-3;
//   occlusion: mean |delta| <= 0.01, >= 99% of texels within 2 samples (2 / aoSamples);
//   curvature: >= 99.5% of texels within 1e-3 + 1e-3 |k|;
//   wear: >= 99% of texels within 2 / 255 per channel (mask thresholds may flip on boundary texels).
#pragma once
#include "TextureBake.h"
#include "../algorithms/GpuNoise.h"

namespace aiverse::modeling {

struct alignas(16) GpuBakeTraceParams {
    std::array<uint32_t, 4> info{};   // texels this dispatch, first texel, direction count, nodes
    std::array<float, 4> values{};    // distance, aoDistance, eps
};
struct alignas(16) GpuBakeWearParams {
    std::array<uint32_t, 4> info{};   // texels this dispatch, first texel, seed (as uint)
    std::array<float, 4> base{}, baseM{}, edge{}, edgeM{}, dirt{}, dirtM{}, chip{}, chipM{};
};

namespace gpu_texture_bake_detail {
inline constexpr char kTypes[] = R"S(
struct BoxNode { vec4 lo; vec4 hi; uvec4 info; };
struct BakeTri { vec4 v0; vec4 e1; vec4 e2; vec4 n0; vec4 n1; vec4 n2; vec4 fn; vec4 curv; };
struct BakeTexel { vec4 pos; vec4 nrm; vec4 tan; uvec4 key; };
struct BakeSample { vec4 normal; vec4 surface; vec4 position; };
struct WearTexel { vec4 color; vec4 extra; };
struct BHit { float t; float u; float v; uint tri; };
#ifdef __METAL_VERSION__
#define TBUFS ,device const BoxNode* nodes,device const BakeTri* tris
#define TBUFA ,nodes,tris
#else
#define TBUFS
#define TBUFA
#endif
vec3 tbNormalize(vec3 a){float l=sqrt(a.x*a.x+a.y*a.y+a.z*a.z);return l>1e-8?a*(1.0/l):vec3(0.0,0.0,1.0);}
float tbDot(vec3 a,vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
vec3 tbCross(vec3 a,vec3 b){return vec3(a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x);}
uint tbHash(uint x){x^=x>>16u;x*=0x7feb352du;x^=x>>15u;x*=0x846ca68bu;x^=x>>16u;return x;}
void tbBasis(vec3 n,OUT(vec3) t,OUT(vec3) b){
    float s=n.z>=0.0?1.0:-1.0;float a=-1.0/(s+n.z);float bb=n.x*n.y*a;
    t=vec3(1.0+s*n.x*n.x*a,s*bb,-s*n.x);
    b=vec3(bb,s+n.y*n.y*a,-n.y);
}
)S";
inline constexpr char kTraceFn[] = R"S(// @functions
bool tbTrace(vec3 org,vec3 dir,float tmin,float tmax,bool anyHit,bool front,OUT(BHit) hit,uint nodeCount TBUFS){
    hit.t=0.0;hit.u=0.0;hit.v=0.0;hit.tri=0xffffffffu;
    if(nodeCount==0u)return false;
    vec3 inv;
    inv.x=1.0/(abs(dir.x)>1e-12?dir.x:1e-12);
    inv.y=1.0/(abs(dir.y)>1e-12?dir.y:1e-12);
    inv.z=1.0/(abs(dir.z)>1e-12?dir.z:1e-12);
    uint stack[64];int sp=1;stack[0]=0u;
    bool found=false;float best=tmax;
    while(sp>0){
        sp--;BoxNode n=nodes[stack[sp]];
        float lo=0.0,hi=best;
        for(int a=0;a<3;++a){
            float ta=(n.lo[a]-org[a])*inv[a],tb=(n.hi[a]-org[a])*inv[a];
            if(ta>tb){float tt=ta;ta=tb;tb=tt;}
            lo=max(lo,ta);hi=min(hi,tb*1.0000004);
        }
        if(!(lo<=hi))continue;
        if(n.info.z==0xffffffffu){
            for(uint j=n.info.x;j<n.info.x+n.info.y;++j){
                BakeTri t=tris[j];
                if(front&&tbDot(t.n0.xyz+t.n1.xyz+t.n2.xyz,dir)>=0.0)continue;
                vec3 e1=t.e1.xyz,e2=t.e2.xyz;
                vec3 pv=tbCross(dir,e2);
                float det=tbDot(e1,pv);
                if(abs(det)<1e-12)continue;
                float id=1.0/det;
                vec3 s=org-t.v0.xyz;
                float u=tbDot(s,pv)*id;
                if(u<0.0||u>1.0)continue;
                vec3 q=tbCross(s,e1);
                float v=tbDot(dir,q)*id;
                if(v<0.0||u+v>1.0)continue;
                float tt=tbDot(e2,q)*id;
                if(tt<=tmin||tt>=best)continue;
                if(anyHit)return true;
                best=tt;found=true;hit.t=tt;hit.u=u;hit.v=v;hit.tri=j;
            }
            continue;
        }
        if(sp>62)continue;
        stack[sp]=n.info.w;stack[sp+1]=n.info.z;sp+=2;
    }
    return found;
}
)S";
inline constexpr char kTrace[] = R"S(
    if(i>=p.info.x)return;
    uint at=p.info.y+i;
    BakeTexel tx=texels[at];
    uint nodeCount=p.info.w;
    vec3 P=tx.pos.xyz;vec3 N=tx.nrm.xyz;
    vec3 C=P+N*p.values.x;vec3 dir=N*-1.0;
    BHit h;
    bool f=tbTrace(C,dir,0.0,p.values.x*2.0,false,true,h,nodeCount TBUFA);
    vec3 H=P;vec3 nh=N;vec3 ng=N;
    float curv=0.0;float sd=0.0;
    if(f){
        BakeTri t=tris[h.tri];
        float w=1.0-h.u-h.v;
        H=C+dir*h.t;
        nh=tbNormalize(t.n0.xyz*w+t.n1.xyz*h.u+t.n2.xyz*h.v);
        curv=t.curv.x*w+t.curv.y*h.u+t.curv.z*h.v;
        sd=p.values.x-h.t;
        ng=t.fn.xyz*(tbDot(t.fn.xyz,nh)<0.0?-1.0:1.0);
    }
    vec3 T=tbNormalize(tx.tan.xyz-N*tbDot(N,tx.tan.xyz));
    vec3 B=tbCross(N,T)*(tx.tan.w<0.0?-1.0:1.0);
    vec3 ts=tbNormalize(vec3(tbDot(nh,T),tbDot(nh,B),tbDot(nh,N)));
    float ao=1.0;
    uint count=p.info.z;
    if(count>0u&&f){
        vec3 O=H+ng*p.values.z;
        vec3 bt;vec3 bb;
        tbBasis(nh,bt,bb);
        vec4 rot=rots[tbHash(tx.key.x)%64u];
        uint valid=0u;uint occluded=0u;
        for(uint k=0u;k<count;++k){
            vec4 l=dirs[k];
            float x=l.x*rot.x-l.y*rot.y;float y=l.x*rot.y+l.y*rot.x;
            vec3 d=bt*x+bb*y+nh*l.z;
            if(tbDot(d,ng)<=0.0)continue;
            valid++;
            BHit oc;
            if(tbTrace(O,d,0.0,p.values.y,true,false,oc,nodeCount TBUFA))occluded++;
        }
        if(valid>0u)ao=1.0-float(occluded)/float(valid);
    }
    BakeSample r;
    r.normal=vec4(ts.x,ts.y,ts.z,f?1.0:0.0);
    r.surface=vec4(ao,curv,sd,0.0);
    r.position=vec4(H.x,H.y,H.z,0.0);
    outSamples[at]=r;
)S";
inline constexpr char kWearFns[] = R"S(
int tbRound(float a){return a<0.0?-int(floor(-a+0.5)):int(floor(a+0.5));}
float tbSmooth(float e0,float e1,float x){float t=(x-e0)/(e1-e0);t=t<0.0?0.0:(t>1.0?1.0:t);return t*t*(3.0-2.0*t);}
float tbClamp01(float x){return x<0.0?0.0:(x>1.0?1.0:x);}
float tbMix(float a,float b,float t){return a+(b-a)*t;}
float tbNoise(vec3 c,float frequency,int seed){
    float sum=0.0;float weight=1.0;float freq=frequency;bool ok=true;
    for(uint k=0u;k<2u;++k){
        vec3 q=vec3(c.x*freq,c.y*freq,c.z*freq);
        if(!(abs(q.x)<32768.0&&abs(q.y)<32768.0&&abs(q.z)<32768.0))ok=false;
        P np;
        np.c[0]=L(ok?tbRound(q.x*65536.0):0);
        np.c[1]=L(ok?tbRound(q.y*65536.0):0);
        np.c[2]=L(ok?tbRound(q.z*65536.0):0);
        S ns=latticeSample(np,xAdd(L(seed),LU(k)),ivec4(0,0,0,0),0u);
        if(!ns.ok)ok=false;
        sum=sum+weight*(float(int(ns.v.x))/65536.0);
        weight=weight*0.5;freq=freq*2.0;
    }
    if(!ok)return 0.5;
    float d=1.0*sum;
    float v=d<-1.0?-1.0:(d>1.0?1.0:d);
    return 0.5+0.5*v;
}
)S";
inline constexpr char kWear[] = R"S(
    if(i>=p.info.x)return;
    uint at=p.info.y+i;
    BakeSample s=samples[at];
    vec3 H=s.position.xyz;
    float ao=s.surface.x;
    float c=s.surface.y*p.baseM.y;
    c=c<-1.0?-1.0:(c>1.0?1.0:c);
    int seed=int(p.info.z);
    float n1=tbNoise(H,p.baseM.z,seed);
    float n2=tbNoise(H,p.baseM.z*1.7,seed+11);
    float n3=tbNoise(H,p.baseM.w,seed+23);
    float edge=tbClamp01(p.edge.w*tbSmooth(1.0-p.edgeM.z,1.0,c)*(0.5+0.5*n1));
    float cavity=c<0.0?-c:0.0;
    float dirt=tbClamp01(p.dirt.w*((1.0-ao)+cavity)*(0.6+0.4*n2));
    float chip=(p.chip.w>0.0&&c>0.1&&n3>1.0-p.chip.w*tbSmooth(0.1,1.0,c))?1.0:0.0;
    float r=p.base.x;float g=p.base.y;float b=p.base.z;float rough=p.base.w;float metal=p.baseM.x;
    r=tbMix(r,p.edge.x,edge);g=tbMix(g,p.edge.y,edge);b=tbMix(b,p.edge.z,edge);
    rough=tbMix(rough,p.edgeM.x,edge);metal=tbMix(metal,p.edgeM.y,edge);
    r=tbMix(r,p.chip.x,chip);g=tbMix(g,p.chip.y,chip);b=tbMix(b,p.chip.z,chip);
    rough=tbMix(rough,p.chipM.x,chip);metal=tbMix(metal,p.chipM.y,chip);
    r=tbMix(r,p.dirt.x,dirt);g=tbMix(g,p.dirt.y,dirt);b=tbMix(b,p.dirt.z,dirt);
    rough=tbMix(rough,p.dirtM.x,dirt);metal=metal*(1.0-dirt);
    WearTexel w;
    w.color=vec4(r,g,b,rough);
    w.extra=vec4(metal,edge,dirt,chip);
    outWear[at]=w;
)S";
inline constexpr char kTraceParams[] = "uvec4 info; vec4 values;";
inline constexpr char kWearParams[] = "uvec4 info; vec4 base; vec4 baseM; vec4 edge; vec4 edgeM; vec4 dirt; vec4 dirtM; vec4 chip; vec4 chipM;";
inline std::string trace(bool metal) {
    return spatial::gpuKernelSource(metal,
                                    {{"BoxNode", "nodes"}, {"BakeTri", "tris"}, {"vec4", "dirs"}, {"vec4", "rots"}, {"BakeTexel", "texels"},
                                     {"BakeSample", "outSamples", false}},
                                    kTraceParams, std::string(kTypes) + kTraceFn, kTrace);
}
inline std::string wear(bool metal) {
    const std::string decl = std::string("#define NDIM 3\n") + kTypes + spatial::kGpuFixedFunctions + kGpuInt64Functions +
                             lib::algorithms::gpu_noise_detail::kInt64 + lib::algorithms::gpu_noise_detail::kNoise + kWearFns;
    return spatial::gpuKernelSource(metal, {{"BakeSample", "samples"}, {"WearTexel", "outWear", false}}, kWearParams, decl, kWear);
}
} // namespace gpu_texture_bake_detail

inline GpuBakeWearParams gpuBakeWearParams(const WearSettings& o, uint32_t first, uint32_t count) {
    GpuBakeWearParams p;
    p.info = {count, first, uint32_t(o.seed), 0};
    p.base = {o.baseColor.x, o.baseColor.y, o.baseColor.z, o.roughness};
    p.baseM = {o.metallic, o.curvatureRadius, o.noiseFrequency, o.chipFrequency};
    p.edge = {o.edge.color.x, o.edge.color.y, o.edge.color.z, o.edge.amount};
    p.edgeM = {o.edge.roughness, o.edge.metallic, o.edge.width, 0};
    p.dirt = {o.dirt.color.x, o.dirt.color.y, o.dirt.color.z, o.dirt.amount};
    p.dirtM = {o.dirt.roughness, 0, 0, 0};
    p.chip = {o.chips.color.x, o.chips.color.y, o.chips.color.z, o.chips.amount};
    p.chipM = {o.chips.roughness, o.chips.metallic, 0, 0};
    return p;
}

class GpuTextureBake {
    spatial::GpuKernelSet set_;
    enum K { Trace, Wear };
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 6); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        using namespace gpu_texture_bake_detail;
        return set_.initialize(d, {{gpu_texture_bake_detail::trace(true), gpu_texture_bake_detail::trace(false), 6},
                                   {gpu_texture_bake_detail::wear(true), gpu_texture_bake_detail::wear(false), 2}}, "GPU modeling texture bake");
    }
    // Texels [first, first + count) of `texels` -> same slots of `samples`. Buffers: nodes (GpuBoxNode), tris (BakeTri),
    // directions / rotations (vec4, kBakeRotations rotations), texels (BakeTexel), samples (BakeSample).
    bool trace(gfx::Device& d, gfx::BufferHandle nodes, gfx::BufferHandle tris, gfx::BufferHandle directions, gfx::BufferHandle rotations,
               gfx::BufferHandle texels, gfx::BufferHandle samples, uint32_t first, uint32_t count, uint32_t nodeCount, uint32_t directionCount,
               uint32_t totalTexels, const BakeTraceSettings& o) {
        if (!set_.ready(d) || !d.frameSerial() || !count || count > spatial::kMaxGpuQueryEntries || first + count > totalTexels ||
            directionCount > 1024 || !spatial::gpuBuffersDistinct({nodes, tris, directions, rotations, texels, samples}))
            return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, texels, size_t(totalTexels) * sizeof(BakeTexel)) || !bufferFits(d, samples, size_t(totalTexels) * sizeof(BakeSample)) ||
            !bufferFits(d, nodes, size_t(nodeCount) * sizeof(spatial::GpuBoxNode)) || !bufferFits(d, rotations, size_t(kBakeRotations) * 16) ||
            !bufferFits(d, directions, size_t(directionCount) * 16))
            return false;
        GpuBakeTraceParams p;
        p.info = {count, first, directionCount, nodeCount};
        p.values = {o.distance, o.aoDistance, o.eps, 0};
        return set_.encode(d, Trace, {nodes, tris, directions, rotations, texels, samples}, &p, sizeof p, count);
    }
    bool wear(gfx::Device& d, gfx::BufferHandle samples, gfx::BufferHandle out, uint32_t first, uint32_t count, uint32_t totalTexels,
              const WearSettings& o) {
        if (!set_.ready(d) || !d.frameSerial() || !count || count > spatial::kMaxGpuQueryEntries || first + count > totalTexels ||
            !spatial::gpuBuffersDistinct({samples, out}))
            return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, samples, size_t(totalTexels) * sizeof(BakeSample)) || !bufferFits(d, out, size_t(totalTexels) * sizeof(WearTexel)))
            return false;
        const auto p = gpuBakeWearParams(o, first, count);
        return set_.encode(d, Wear, {samples, out}, &p, sizeof p, count);
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::modeling
