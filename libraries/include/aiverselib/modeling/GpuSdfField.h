// Modeling library: GPU twin of the volume field program (SdfField.h), Vulkan / GLES 3.1 / Metal from one kernel body.
// One thread per lattice node evaluates the whole program (every operation kind, frames, Density texels, baked
// MeshDistance grids, integer value noise) and writes the value the CPU's sampleSdfLattice gives for that node.
//
// Check: Tolerance (render / baked geometry, not simulation state). The CPU evaluates in float with the same formulas
// in the same order; differences come from GPU sqrt/sin/cos precision and fused multiply-adds. The noise lattice
// itself is GpuNoise's latticeSample (bit-identical integer value noise); only its input coordinate is rounded from a
// float product on the GPU (the CPU rounds a double product), which moves a noise sample by at most one 1/65536
// lattice unit. Fixture tolerance: |gpu - cpu| <= 2e-4 + 2e-5 |cpu| (tests/render/compute_gpu_modeling_fixture.h).
//
// Layout: operations are packed as kGpuSdfOpVec4 uvec4 each (gpuSdfPackProgram); Density texels (0..255) and
// MeshDistance grids are appended to one float data buffer. Every thread keeps its operation values in a scratch
// buffer row (threads x operations floats) instead of a dynamically indexed private array (Adreno).
// A node whose noise coordinate does not fit the GPU's 32-bit rounding (|c * frequency| >= 32768 m) reports ok = 0;
// the CPU throws for coordinates outside the noise range, so callers fall back to the CPU for such nodes.
#pragma once
#include "SdfField.h"
#include "../algorithms/GpuNoise.h"
#include <cstring>
#include <optional>

namespace aiverse::modeling {

inline constexpr uint32_t kGpuSdfOpVec4 = 12;

struct alignas(16) GpuSdfParams {
    std::array<float, 4> origin{};        // lattice origin xyz, 0
    std::array<float, 4> step{};          // node spacing per axis xyz, 0
    std::array<uint32_t, 4> dims{};       // nx, ny, nz, node count
    std::array<uint32_t, 4> program{};    // operation count, first node index (batches), close boundary (0/1), 0
};

struct GpuSdfPacked {
    std::vector<std::array<uint32_t, 4>> ops;
    std::vector<float> data;
};

// Packs a compiled program; nullopt when it is empty or larger than kSdfMaxFields.
inline std::optional<GpuSdfPacked> gpuSdfPackProgram(const SdfProgram& program) {
    if (program.ops.empty() || program.ops.size() > kSdfMaxFields) return std::nullopt;
    GpuSdfPacked out;
    out.ops.resize(program.ops.size() * kGpuSdfOpVec4);
    auto bits = [](float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; };
    for (size_t i = 0; i < program.ops.size(); ++i) {
        const SdfOp& f = program.ops[i];
        auto* v = &out.ops[i * kGpuSdfOpVec4];
        uint32_t offset = uint32_t(out.data.size());
        if (f.kind == SdfKind::Density) for (uint8_t t : f.texels) out.data.push_back(float(t));
        else if (f.kind == SdfKind::MeshDistance) out.data.insert(out.data.end(), f.grid.begin(), f.grid.end());
        else offset = 0;
        const auto& r = f.rotation;
        v[0] = {uint32_t(f.kind), uint32_t(f.left), uint32_t(f.right), uint32_t(f.dimension)};
        v[1] = {uint32_t(f.seed), f.mirror, f.rotated ? 1u : 0u, offset};
        v[2] = {bits(f.center.x), bits(f.center.y), bits(f.center.z), bits(f.radius)};
        v[3] = {bits(f.size.x), bits(f.size.y), bits(f.size.z), bits(f.radius2)};
        v[4] = {bits(f.frequency), bits(f.amplitude), bits(f.threshold), bits(f.k)};
        v[5] = {bits(r[0]), bits(r[1]), bits(r[2]), bits(f.twist)};
        v[6] = {bits(r[3]), bits(r[4]), bits(r[5]), bits(f.bend)};
        v[7] = {bits(r[6]), bits(r[7]), bits(r[8]), bits(f.gridSpacing)};
        v[8] = {bits(f.repeatSpacing.x), bits(f.repeatSpacing.y), bits(f.repeatSpacing.z), 0};
        v[9] = {uint32_t(f.repeatCount[0]), uint32_t(f.repeatCount[1]), uint32_t(f.repeatCount[2]), 0};
        v[10] = {bits(f.gridOrigin.x), bits(f.gridOrigin.y), bits(f.gridOrigin.z), 0};
        v[11] = {};
    }
    if (out.data.empty()) out.data.push_back(0);
    return out;
}

// Dispatch parameters for nodes [first, first + count) of an nx x ny x nz lattice (x fastest).
// closeBoundary: nodes on the lattice faces take min(0, value), as volumeCsgGeometry closes the extraction domain.
inline GpuSdfParams gpuSdfParams(const SdfProgram& program, render::float3 origin, render::float3 step,
                                 std::array<uint32_t, 3> dims, uint32_t first, uint32_t count, bool closeBoundary = false) {
    GpuSdfParams p;
    p.origin = {origin.x, origin.y, origin.z, 0};
    p.step = {step.x, step.y, step.z, 0};
    p.dims = {dims[0], dims[1], dims[2], count};
    p.program = {uint32_t(program.ops.size()), first, closeBoundary ? 1u : 0u, 0};
    return p;
}

namespace gpu_sdf_detail {
// Formulas of SdfField.h (sdf_detail), same order. No buffer access here (shared declarations).
inline constexpr char kDecl[] = R"S(
struct Op { int kind; int left; int right; int dim; int seed; uint mirror; bool rotated; uint offset;
    vec3 center; float radius; vec3 size; float radius2; float frequency; float amplitude; float threshold; float k;
    vec3 r0; vec3 r1; vec3 r2; float twist; float bend; float gridSpacing; vec3 repeatSpacing; ivec3 repeatCount;
    vec3 gridOrigin; };
float sdfLen2(float x,float y){return sqrt(x*x+y*y);}
float sdfLen3(vec3 v){return sqrt(v.x*v.x+v.y*v.y+v.z*v.z);}
float sdfSmin(float a,float b,float k){
    float h=max(k-abs(a-b),0.0)/k;
    return min(a,b)-h*h*k*0.25;
}
float sdfRoundAway(float a){return a<0.0?-floor(-a+0.5):floor(a+0.5);}
float sdfRepeat(float v,float s,int c){
    if(s<=0.0||c<=1)return v;
    float a=v+s*float(c-1)*0.5;
    return a-s*clamp(sdfRoundAway(a/s),0.0,float(c-1));
}
vec3 sdfLocal(Op f,vec3 p){
    if((f.mirror&1u)!=0u)p.x=abs(p.x);
    if((f.mirror&2u)!=0u)p.y=abs(p.y);
    if((f.mirror&4u)!=0u)p.z=abs(p.z);
    vec3 q=p-f.center;
    if(f.rotated){
        q=vec3(f.r0.x*q.x+f.r1.x*q.y+f.r2.x*q.z,f.r0.y*q.x+f.r1.y*q.y+f.r2.y*q.z,f.r0.z*q.x+f.r1.z*q.y+f.r2.z*q.z);
    }
    q=vec3(sdfRepeat(q.x,f.repeatSpacing.x,f.repeatCount.x),sdfRepeat(q.y,f.repeatSpacing.y,f.repeatCount.y),
           sdfRepeat(q.z,f.repeatSpacing.z,f.repeatCount.z));
    if(f.twist!=0.0){
        float a=f.twist*q.y;float c=cos(a);float s=sin(a);
        q=vec3(c*q.x+s*q.z,q.y,-s*q.x+c*q.z);
    }
    if(f.bend!=0.0){
        float a=f.bend*q.x;float c=cos(a);float s=sin(a);
        q=vec3(c*q.x+s*q.y,-s*q.x+c*q.y,q.z);
    }
    return q;
}
// Exact primitives except MeshDistance (kinds 8..13), signed distance negative inside.
float sdfPrimitive(Op f,vec3 q){
    if(f.kind==8){
        float r=f.radius;
        vec3 d=vec3(abs(q.x)-(0.5*f.size.x-r),abs(q.y)-(0.5*f.size.y-r),abs(q.z)-(0.5*f.size.z-r));
        vec3 o=vec3(max(d.x,0.0),max(d.y,0.0),max(d.z,0.0));
        return sdfLen3(o)+min(max(max(d.x,d.y),d.z),0.0)-r;
    }
    if(f.kind==9){
        float h=0.5*f.size.y;float y=q.y-clamp(q.y,-h,h);
        return sdfLen3(vec3(q.x,y,q.z))-f.radius;
    }
    if(f.kind==10)return sdfLen2(sdfLen2(q.x,q.z)-f.radius,q.y)-f.radius2;
    if(f.kind==11){
        float h=0.5*f.size.y;float r1=f.radius;float r2=f.radius2;
        float qx=sdfLen2(q.x,q.z);float qy=q.y;
        float k1x=r2;float k1y=h;float k2x=r2-r1;float k2y=2.0*h;
        float rr=r2;if(qy<0.0)rr=r1;
        float cax=qx-min(qx,rr);float cay=abs(qy)-h;
        float t=clamp(((k1x-qx)*k2x+(k1y-qy)*k2y)/(k2x*k2x+k2y*k2y),0.0,1.0);
        float cbx=qx-k1x+k2x*t;float cby=qy-k1y+k2y*t;
        float s=1.0;if(cbx<0.0&&cay<0.0)s=-1.0;
        return s*sqrt(min(cax*cax+cay*cay,cbx*cbx+cby*cby));
    }
    if(f.kind==12){
        vec3 r=vec3(0.5*f.size.x,0.5*f.size.y,0.5*f.size.z);
        float k0=sdfLen3(vec3(q.x/r.x,q.y/r.y,q.z/r.z));
        float k1=sdfLen3(vec3(q.x/(r.x*r.x),q.y/(r.y*r.y),q.z/(r.z*r.z)));
        if(k1>0.0)return k0*(k0-1.0)/k1;
        return -min(min(r.x,r.y),r.z);
    }
    return q.y;   // Plane
}
)S";

// One thread per node. ops: uvec4, data: float, scratch: float (threads x operations), res: uvec2 (value bits, ok).
inline constexpr char kBody[] = R"S(
    uint n=p.dims.w;
    if(i>=n)return;
    uint node=i+p.program.y;
    uint nx=p.dims.x;uint ny=p.dims.y;
    uint gx=node%nx;uint gy=(node/nx)%ny;uint gz=node/(nx*ny);
    vec3 pt=vec3(p.origin.x+float(gx)*p.step.x,p.origin.y+float(gy)*p.step.y,p.origin.z+float(gz)*p.step.z);
    bool boundary=p.program.z!=0u&&(gx==0u||gy==0u||gz==0u||gx==nx-1u||gy==ny-1u||gz==p.dims.z-1u);
    uint count=p.program.x;
    uint row=i*count;
    bool ok=true;
    float v=0.0;
    for(uint j=0u;j<count;++j){
        uint b=j*12u;
        uvec4 h0=ops[b];uvec4 h1=ops[b+1u];
        Op f;
        f.kind=int(h0.x);f.left=int(h0.y);f.right=int(h0.z);f.dim=int(h0.w);
        f.seed=int(h1.x);f.mirror=h1.y;f.rotated=h1.z!=0u;f.offset=h1.w;
        uvec4 a=ops[b+2u];f.center=vec3(uintBitsToFloat(a.x),uintBitsToFloat(a.y),uintBitsToFloat(a.z));f.radius=uintBitsToFloat(a.w);
        a=ops[b+3u];f.size=vec3(uintBitsToFloat(a.x),uintBitsToFloat(a.y),uintBitsToFloat(a.z));f.radius2=uintBitsToFloat(a.w);
        a=ops[b+4u];f.frequency=uintBitsToFloat(a.x);f.amplitude=uintBitsToFloat(a.y);f.threshold=uintBitsToFloat(a.z);f.k=uintBitsToFloat(a.w);
        a=ops[b+5u];f.r0=vec3(uintBitsToFloat(a.x),uintBitsToFloat(a.y),uintBitsToFloat(a.z));f.twist=uintBitsToFloat(a.w);
        a=ops[b+6u];f.r1=vec3(uintBitsToFloat(a.x),uintBitsToFloat(a.y),uintBitsToFloat(a.z));f.bend=uintBitsToFloat(a.w);
        a=ops[b+7u];f.r2=vec3(uintBitsToFloat(a.x),uintBitsToFloat(a.y),uintBitsToFloat(a.z));f.gridSpacing=uintBitsToFloat(a.w);
        a=ops[b+8u];f.repeatSpacing=vec3(uintBitsToFloat(a.x),uintBitsToFloat(a.y),uintBitsToFloat(a.z));
        a=ops[b+9u];f.repeatCount=ivec3(int(a.x),int(a.y),int(a.z));
        a=ops[b+10u];f.gridOrigin=vec3(uintBitsToFloat(a.x),uintBitsToFloat(a.y),uintBitsToFloat(a.z));
        float lv=0.0;float rv=0.0;
        if(f.left>=0)lv=scratch[row+uint(f.left)];
        if(f.right>=0)rv=scratch[row+uint(f.right)];
        int kind=f.kind;
        if(kind==0){vec3 q=sdfLocal(f,pt);v=f.radius-sdfLen3(q);}
        else if(kind==1){vec3 q=sdfLocal(f,pt);v=min(min(0.5*f.size.x-abs(q.x),0.5*f.size.y-abs(q.y)),0.5*f.size.z-abs(q.z));}
        else if(kind==2){vec3 q=sdfLocal(f,pt);v=min(f.radius-sdfLen2(q.x,q.z),0.5*f.size.y-abs(q.y));}
        else if(kind==5)v=max(lv,rv);
        else if(kind==6)v=min(lv,-rv);
        else if(kind==7)v=min(lv,rv);
        else if(kind==3||kind==14){
            // Trilinear lattice sample (Density texels / MeshDistance grid), sdf_detail::trilinear.
            int side=f.dim;float gx;float gy;float gz;float boundary=0.0;vec3 q=pt;
            if(kind==3){
                q=pt-f.center;
                vec3 uv=vec3(q.x/f.size.x+0.5,q.y/f.size.y+0.5,q.z/f.size.z+0.5);
                boundary=min(min(min(uv.x,uv.y),min(uv.z,1.0-uv.x)),min(1.0-uv.y,1.0-uv.z));
                float scale=float(side-1);
                gx=uv.x*scale;gy=uv.y*scale;gz=uv.z*scale;
            }else{
                q=sdfLocal(f,pt);
                gx=(q.x-f.gridOrigin.x)/f.gridSpacing;gy=(q.y-f.gridOrigin.y)/f.gridSpacing;gz=(q.z-f.gridOrigin.z)/f.gridSpacing;
            }
            float top=float(side-1);
            gx=clamp(gx,0.0,top);gy=clamp(gy,0.0,top);gz=clamp(gz,0.0,top);
            int x0=min(int(gx),side-2);int y0=min(int(gy),side-2);int z0=min(int(gz),side-2);
            float tx=gx-float(x0);float ty=gy-float(y0);float tz=gz-float(z0);
            uint s=uint(side);
            uint a00=f.offset+(uint(z0)*s+uint(y0))*s+uint(x0);
            uint a10=a00+s;uint a01=a00+s*s;uint a11=a01+s;
            float r00=data[a00]+(data[a00+1u]-data[a00])*tx;
            float r10=data[a10]+(data[a10+1u]-data[a10])*tx;
            float r01=data[a01]+(data[a01+1u]-data[a01])*tx;
            float r11=data[a11]+(data[a11+1u]-data[a11])*tx;
            float c0=r00+(r10-r00)*ty;float c1=r01+(r11-r01)*ty;
            float t=c0+(c1-c0)*tz;
            if(kind==3){
                v=min(boundary,t/255.0-f.threshold);
            }else{
                float extent=f.gridSpacing*float(side-1);
                vec3 c=vec3(clamp(q.x,f.gridOrigin.x,f.gridOrigin.x+extent),clamp(q.y,f.gridOrigin.y,f.gridOrigin.y+extent),
                            clamp(q.z,f.gridOrigin.z,f.gridOrigin.z+extent));
                v=-(t+sdfLen3(q-c));
            }
        }
        else if(kind==4){
            vec3 q=pt-f.center;
            vec3 sc=q*f.frequency;
            if(!(abs(sc.x)<32768.0&&abs(sc.y)<32768.0&&abs(sc.z)<32768.0))ok=false;
            P np;
            np.c[0]=L(ok?int(sdfRoundAway(sc.x*65536.0)):0);
            np.c[1]=L(ok?int(sdfRoundAway(sc.y*65536.0)):0);
            np.c[2]=L(ok?int(sdfRoundAway(sc.z*65536.0)):0);
            S ns=latticeSample(np,L(f.seed),ivec4(0,0,0,0),0u);
            if(!ns.ok)ok=false;
            v=lv+f.amplitude*float(int(ns.v.x))/65536.0;
        }
        else if(kind>=8&&kind<=13)v=-sdfPrimitive(f,sdfLocal(f,pt));
        else if(kind==15)v=-sdfSmin(-lv,-rv,f.k);
        else if(kind==16)v=sdfSmin(lv,-rv,f.k);
        else if(kind==17)v=sdfSmin(lv,rv,f.k);
        else if(kind==18)v=0.5*f.radius2-abs(lv);
        else if(kind==19)v=lv+f.radius;
        scratch[row+j]=v;
    }
    if(boundary)v=min(0.0,v);
    res[i]=uvec2(floatBitsToUint(v),ok?1u:0u);
)S";

inline std::string source(bool metal) {
    const std::string decl = std::string("#define NDIM 3\n") + spatial::kGpuFixedFunctions + kGpuInt64Functions +
                             lib::algorithms::gpu_noise_detail::kInt64 + lib::algorithms::gpu_noise_detail::kNoise + kDecl;
    return spatial::gpuKernelSource(metal, {{"uvec4", "ops"}, {"float", "data"}, {"float", "scratch", false}, {"uvec2", "res", false}},
                                    "vec4 origin; vec4 step; uvec4 dims; uvec4 program;", decl, kBody);
}
} // namespace gpu_sdf_detail

class GpuSdfField {
    spatial::GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 4); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        return set_.initialize(d, {{gpu_sdf_detail::source(true), gpu_sdf_detail::source(false), 4}}, "GPU modeling field");
    }
    // ops/data from gpuSdfPackProgram; scratch: count x operations floats; res: count x (value bits, ok).
    bool sample(gfx::Device& d, gfx::BufferHandle ops, gfx::BufferHandle data, gfx::BufferHandle scratch, gfx::BufferHandle res,
                const GpuSdfParams& p) {
        const uint32_t n = p.dims[3], count = p.program[0];
        if (!set_.ready(d) || !d.frameSerial() || !n || n > spatial::kMaxGpuQueryEntries || !count || count > kSdfMaxFields ||
            !spatial::gpuBuffersDistinct({ops, data, scratch, res}))
            return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, ops, size_t(count) * kGpuSdfOpVec4 * 16) || !bufferFits(d, scratch, size_t(n) * count * 4) ||
            !bufferFits(d, res, size_t(n) * 8))
            return false;
        return set_.encode(d, 0, {ops, data, scratch, res}, &p, sizeof p, n);
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::modeling
