#pragma once
// GPU XPBD cloth (ClothGpu.cpp): one kernel body for Metal, Vulkan and OpenGL ES 3.1.
// clothComputeSource(metal) wraps kClothComputeBody in a small per-dialect prelude (types, atomics, bit casts,
// buffer declarations). ABI: storage buffers 0..6, std140 uniform block at slot 8 (Vulkan StorageUniforms with 9
// slots, GLES portable compute with buffer mask 0x7f, Metal buffer(8)). Render positions go to buffer 6 (row pitch
// u.pitch texels); GpuSolver copies it into the renderer's RGBA32F texture with copyStorageBufferToTexture2D.
//   0 particles  vec4  positions [0,total) | previous [total,2 total) | velocities [2 total,3 total)
//   1 edges      Edge  colour-ordered constraints (ClothColoring.h)
//   2 lambdas    float per object and edge
//   3 indices    uint  jobs [0,objects) | source of every object [objects,2 objects)
//   4 inputs     vec4  6 per object (forceH, pinFloor, solver, meta bits, sleep, epoch bits) | capsules (2 each)
//   5 status     uint  8 per object (quiet bits, candidate, sleeping, epochLo, epochHi, pad x3) | moving [2 objects]
//   6 renderOut  vec4  render positions (object tiles, columns per row)
#include "engine/gfx/MetalShaderSource.h"
#include <string>
namespace aiverse::cloth {

inline constexpr const char* kClothComputeMetalPrelude = AIVERSE_MSL_SOURCE(R"GPU(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define uvec2 uint2
#define uvec4 uint4
#define BITS4(v) as_type<uint4>(v)
#define AS_FLOAT(x) as_type<float>(x)
#define AS_UINT(x) as_type<uint>(x)
#define NONFINITE(x) (!isfinite(x))
#define ATOMIC_OR(at,v) atomic_fetch_or_explicit(((device atomic_uint*)status)+(at),(v),memory_order_relaxed)
#define ATOMIC_READ(at) atomic_load_explicit(((device atomic_uint*)status)+(at),memory_order_relaxed)
#define ATOMIC_WRITE(at,v) atomic_store_explicit(((device atomic_uint*)status)+(at),(v),memory_order_relaxed)
struct Edge {uint a;uint b;float rest;float compliance;};
struct Uniforms {uint mode;uint n;uint edgeTotal;uint jobCount;uint edgeStart;uint edgeCount;uint sub;uint iter;uint objects;uint columns;uint total;uint pitch;float4 physical;};
kernel void cs_main(uint2 id [[thread_position_in_grid]],
 device float4* particles [[buffer(0)]],device const Edge* edges [[buffer(1)]],device float* lambdas [[buffer(2)]],
 device const uint* indices [[buffer(3)]],device const float4* inputs [[buffer(4)]],device uint* status [[buffer(5)]],
 device float4* renderOut [[buffer(6)]],constant Uniforms& u [[buffer(8)]]){
)GPU");

inline constexpr const char* kClothComputeGlslPrelude = R"GPU(layout(local_size_x=64,local_size_y=1) in;
#define BITS4(v) floatBitsToUint(v)
#define AS_FLOAT(x) uintBitsToFloat(x)
#define AS_UINT(x) floatBitsToUint(x)
#define NONFINITE(x) (isnan(x)||isinf(x))
#define ATOMIC_OR(at,v) atomicOr(status[at],(v))
#define ATOMIC_READ(at) atomicOr(status[at],0u)
#define ATOMIC_WRITE(at,v) atomicExchange(status[at],(v))
struct Edge {uint a;uint b;float rest;float compliance;};
struct Uniforms {uint mode;uint n;uint edgeTotal;uint jobCount;uint edgeStart;uint edgeCount;uint sub;uint iter;uint objects;uint columns;uint total;uint pitch;vec4 physical;};
layout(std430,binding=0) buffer Particles {vec4 particles[];};
layout(std430,binding=1) readonly buffer Edges {Edge edges[];};
layout(std430,binding=2) buffer Lambdas {float lambdas[];};
layout(std430,binding=3) readonly buffer Indices {uint indices[];};
layout(std430,binding=4) readonly buffer Inputs {vec4 inputs[];};
layout(std430,binding=5) buffer Status {uint status[];};
layout(std430,binding=6) buffer RenderOut {vec4 renderOut[];};
layout(std140,binding=8) uniform U {Uniforms u;};
void main(){uvec2 id=gl_GlobalInvocationID.xy;
)GPU";

// Body shared by every backend (GLSL spelling; the Metal prelude maps the types). No early-return barrier, no
// shared memory: mode 3 sets the per-object "moving" flag with a read-then-or.
inline constexpr const char* kClothComputeBody = R"GPU(
#define POS(k) particles[k]
#define PREV(k) particles[u.total+(k)]
#define VEL(k) particles[2u*u.total+(k)]
#define JOB(k) indices[k]
#define SOURCE(k) indices[u.objects+(k)]
#define IN_FORCEH(o) inputs[6u*(o)]
#define IN_PIN(o) inputs[6u*(o)+1u]
#define IN_SOLVER(o) inputs[6u*(o)+2u]
#define IN_META(o) BITS4(inputs[6u*(o)+3u])
#define IN_SLEEP(o) inputs[6u*(o)+4u]
#define IN_EPOCH(o) BITS4(inputs[6u*(o)+5u])
#define CAPSULE_A(k) inputs[6u*u.objects+2u*(k)]
#define CAPSULE_B(k) inputs[6u*u.objects+2u*(k)+1u]
#define ST_QUIET(o) status[8u*(o)]
#define ST_CANDIDATE(o) status[8u*(o)+1u]
#define ST_SLEEPING(o) status[8u*(o)+2u]
#define ST_EPOCH_LO(o) status[8u*(o)+3u]
#define ST_EPOCH_HI(o) status[8u*(o)+4u]
#define MOVING(k) (8u*u.objects+(k))
    uint particle=id.x;
    // These passes run one lane per object, with an RHI barrier between modes.
    if(u.mode==5u){
        if(particle!=0u||id.y>=u.objects)return;
        uint object=id.y;uvec4 epoch=IN_EPOCH(object);
        if(ST_EPOCH_LO(object)!=epoch.x||ST_EPOCH_HI(object)!=epoch.y){
            ST_QUIET(object)=0u;ST_CANDIDATE(object)=0u;ST_SLEEPING(object)=0u;
            ST_EPOCH_LO(object)=epoch.x;ST_EPOCH_HI(object)=epoch.y;
        }
        ATOMIC_WRITE(MOVING(object),0u);ATOMIC_WRITE(MOVING(u.objects+object),0u);return;
    }
    if(u.mode==6u){
        if(particle!=0u||id.y>=u.objects)return;
        uint object=id.y,source=SOURCE(object);vec4 sleep=IN_SLEEP(object);
        if(sleep.w<=0.0||ST_SLEEPING(object)!=0u)return;
        bool quiet=sleep.x>=0.0&&ATOMIC_READ(MOVING(source))==0u;
        float quietTime=quiet?AS_FLOAT(ST_QUIET(object))+sleep.w:0.0;
        ST_QUIET(object)=AS_UINT(quietTime);
        ST_CANDIDATE(object)=quiet&&quietTime>=sleep.z?1u:0u;
        if(ST_CANDIDATE(object)==0u)ATOMIC_OR(MOVING(u.objects+source),1u);return;
    }
    if(u.mode==7u){
        if(particle!=0u||id.y>=u.objects)return;
        uint object=id.y;if(IN_SLEEP(object).w<=0.0)return;
        ST_SLEEPING(object)=ATOMIC_READ(MOVING(u.objects+SOURCE(object)))==0u?1u:0u;
        return;
    }
    if(u.mode==4u){
        if(id.y>=u.objects||particle>=u.n*u.n)return;
        uint object=id.y,source=SOURCE(object),dst=object*u.n*u.n+particle,src=source*u.n*u.n+particle;
        if(source!=object){if(IN_FORCEH(source).w>0.0&&ST_SLEEPING(source)==0u){POS(dst)=POS(src);VEL(dst)=VEL(src);}return;}
        uint x=(object%u.columns)*u.n+particle%u.n,y=(object/u.columns)*u.n+particle/u.n;
        renderOut[y*u.pitch+x]=POS(src);return;
    }
    if(id.y>=u.jobCount)return;
    uint object=JOB(id.y);
    if(ST_SLEEPING(object)!=0u)return;
    uvec4 meta=IN_META(object);
    if(u.sub>=meta.x)return;
    uint base=object*u.n*u.n;
    vec4 forceH=IN_FORCEH(object),solver=IN_SOLVER(object);
    float h=forceH.w;
    if(u.mode==1u){
        if(particle>=u.edgeCount||u.iter>=meta.y)return;
        uint ei=u.edgeStart+particle;Edge e=edges[ei];uint a=base+e.a,b=base+e.b;
        float wa=POS(a).w,wb=POS(b).w;if(wa+wb==0.0)return;
        uint li=object*u.edgeTotal+ei;float lam=u.iter==0u?0.0:lambdas[li];
        vec3 d=POS(a).xyz-POS(b).xyz;float l2=dot(d,d);if(l2<1e-16){lambdas[li]=lam;return;}
        float len=sqrt(l2),alpha=e.compliance*solver.x;
        float dl=(-(len-e.rest)-alpha*lam)/(wa+wb+alpha);lambdas[li]=lam+dl;
        vec3 correction=d*(dl/len);
        POS(a)=vec4(POS(a).xyz+correction*wa,wa);POS(b)=vec4(POS(b).xyz-correction*wb,wb);return;
    }
    if(u.mode==3u){
        if(particle>=u.n*u.n)return;
        uint index=base+particle;vec4 p=POS(index);vec4 sleep=IN_SLEEP(object);
        vec3 v=p.w>0.0?(p.xyz-PREV(index).xyz)*solver.z:vec3(0.0);VEL(index)=vec4(v,0.0);
        float speed2=dot(v,v);
        bool moved=NONFINITE(speed2)||speed2>sleep.x||speed2*sleep.w*sleep.w>sleep.y;
        if(sleep.x>=0.0&&moved&&ATOMIC_READ(MOVING(object))==0u)ATOMIC_OR(MOVING(object),1u);
        return;
    }
    if(particle>=u.n*u.n)return;
    uint index=base+particle;vec4 p=POS(index);vec4 pin=IN_PIN(object);
    if(u.mode==0u){
        PREV(index)=p;
        if(p.w==0.0){p.xyz=vec3(u.physical.x*float(particle%u.n)/float(u.n-1u),-u.physical.y*float(particle/u.n)/float(u.n-1u),0.0)+pin.xyz;}
        else {VEL(index)=vec4(VEL(index).xyz*solver.y+forceH.xyz*h,0.0);p.xyz+=VEL(index).xyz*h;}
        POS(index)=p;return;
    }
    if(u.mode==2u){
        if(p.w==0.0||u.iter>=meta.y)return;
        p.y=max(p.y,pin.w+solver.w);
        for(uint ci=0u;ci<meta.w;++ci){vec4 ca=CAPSULE_A(meta.z+ci),cb=CAPSULE_B(meta.z+ci);float radius=ca.w+solver.w;
            vec3 lo=min(ca.xyz,cb.xyz)-vec3(radius),hi=max(ca.xyz,cb.xyz)+vec3(radius);
            if(p.x<lo.x||p.y<lo.y||p.z<lo.z||p.x>hi.x||p.y>hi.y||p.z>hi.z)continue;
            vec3 ab=cb.xyz-ca.xyz;float l2=dot(ab,ab);float t=clamp(dot(p.xyz-ca.xyz,ab)*(l2>1e-12?1.0/l2:0.0),0.0,1.0);
            vec3 center=ca.xyz+ab*t,delta=p.xyz-center;float d2=dot(delta,delta);
            if(d2<radius*radius)p.xyz=center+(d2>1e-16?delta*(radius/sqrt(d2)):vec3(0.0,0.0,radius));
        }
        POS(index)=p;return;
    }
}
)GPU";

inline std::string clothComputeSource(bool metal) {
    if (metal) {
        const std::string prelude = kClothComputeMetalPrelude;
        return prelude.empty() ? std::string{} : prelude + kClothComputeBody;
    }
    return std::string(kClothComputeGlslPrelude) + kClothComputeBody;
}
}
