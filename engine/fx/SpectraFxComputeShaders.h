// SpectraFX GPU particle evolution kernel: ONE kernel body for Metal, Vulkan
// and OpenGL ES 3.1 (GPU twin of spectraFxEvolveParticle in
// SpectraFxEvolutionKernel.h; catalog id fx.particle_evolution, Tolerance).
// Canonical gameplay remains in deterministic ECS; this is presentation-only.
//
// AIVERSE_SPFX_EVOLUTION_BODY is written in GLSL spelling; each dialect
// prelude maps the types, the thread id (SPFX_ID) and the output write
// (SPFX_WRITE_OUT). The three strings below are the same body plus a prelude:
//   kSpectraFxComputeMetal  buffers 0..2, constant buffer 8, texture(0) RGBA32F write
//   kSpectraFxComputeGLSL   Vulkan TextureResources layout: storage bindings
//                           12..14, uniform 16, rgba32f image binding 0
//   kSpectraFxComputeGLES   portable GLES subset (glesBufferMask 0xf): SSBO
//                           slots 0..3 and the std140 block at slot 8; the
//                           output goes to storage buffer slot 3 (one vec4 per
//                           texel, row pitch 256 texels) and the owner copies it
//                           into the RGBA32F position texture.
// Keep the body and spectraFxEvolveParticle in lockstep: every arithmetic step
// mirrors one line of the C++ twin, in the same order.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
namespace aiverse::fx {

#define AIVERSE_SPFX_EVOLUTION_BODY R"GPU(
    uint i=SPFX_ID.x;
    if(i>=p.count || SPFX_ID.y!=0u) return;
    vec4 a=positionAge[i];
    vec4 v=velocityLife[i];
    bool hitGround=false;
    if(v.w>0.0 && a.w<v.w) {
        vec3 velocity=(v.xyz+p.acceleration.xyz*p.dt)*p.damping;
        a.xyz+=velocity*p.dt;
        if(p.ground.w>0.5 && a.y<p.ground.x) {
            a.y=p.ground.x;
            if(velocity.y<0.0) {
                hitGround=true;
                velocity.y=-velocity.y*p.ground.y;
                velocity.xz*=p.ground.z;
            }
        }
        a.w=min(a.w+p.dt,v.w);
        velocityLife[i]=vec4(velocity,v.w);
    }
    positionAge[i]=a;
    if(p.pad>0.5) impactEvents[i]=vec4(a.xyz,hitGround?1.0:0.0);
    float remaining=v.w>0.0?clamp((v.w-a.w)/v.w,0.0,1.0):0.0;
    SPFX_WRITE_OUT(i,vec4(a.xyz,remaining));
}
)GPU"

// The Vulkan GLSL also serves the WebGPU web backend (translated offline to WGSL, docs/webgpu.md), so web
// builds with AIVERSE_WITH_WEBGPU keep it; other web builds drop every compute source.
#if !defined(__EMSCRIPTEN__) || defined(AIVERSE_WITH_WEBGPU)
inline constexpr const char* kSpectraFxComputeGLSL=R"GPU(
layout(local_size_x=64,local_size_y=1) in;
layout(std430,binding=12) buffer A { vec4 positionAge[]; };
layout(std430,binding=13) buffer B { vec4 velocityLife[]; };
layout(std430,binding=14) buffer Events { vec4 impactEvents[]; };
layout(std140,binding=16) uniform Parameters {
    uint count; float dt; float damping; float pad; vec4 acceleration; vec4 ground;
} p;
layout(rgba32f,binding=0) uniform writeonly image2D positionTexture;
#define SPFX_ID gl_GlobalInvocationID
#define SPFX_WRITE_OUT(i,value) imageStore(positionTexture,ivec2(int(i)%imageSize(positionTexture).x,int(i)/imageSize(positionTexture).x),(value))
void main() {
)GPU" AIVERSE_SPFX_EVOLUTION_BODY;
#else
inline constexpr const char* kSpectraFxComputeGLSL = "";
#endif

#if defined(__EMSCRIPTEN__)
inline constexpr const char* kSpectraFxComputeMetal = "";
inline constexpr const char* kSpectraFxComputeGLES = "";
#else
inline constexpr const char* kSpectraFxComputeMetal=AIVERSE_MSL_SOURCE(R"GPU(
#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define SPFX_ID tid
#define SPFX_WRITE_OUT(i,value) positionTexture.write((value),uint2((i)%positionTexture.get_width(),(i)/positionTexture.get_width()))
struct Parameters { uint count; float dt; float damping; float pad; float4 acceleration; float4 ground; }; // pad: impact feedback enabled
kernel void cs_main(uint2 tid [[thread_position_in_grid]],
                    device float4* positionAge [[buffer(0)]],
                    device float4* velocityLife [[buffer(1)]],
                    device float4* impactEvents [[buffer(2)]],
                    constant Parameters& p [[buffer(8)]],
                    texture2d<float,access::write> positionTexture [[texture(0)]]) {
)GPU" AIVERSE_SPFX_EVOLUTION_BODY);

inline constexpr const char* kSpectraFxComputeGLES=R"GPU(
layout(local_size_x=64,local_size_y=1) in;
layout(std430,binding=0) buffer A { vec4 positionAge[]; };
layout(std430,binding=1) buffer B { vec4 velocityLife[]; };
layout(std430,binding=2) buffer Events { vec4 impactEvents[]; };
layout(std430,binding=3) writeonly buffer RenderOut { vec4 renderOut[]; };
layout(std140,binding=8) uniform Parameters {
    uint count; float dt; float damping; float pad; vec4 acceleration; vec4 ground;
} p;
#define SPFX_ID gl_GlobalInvocationID
#define SPFX_WRITE_OUT(i,value) renderOut[i]=(value)
void main() {
)GPU" AIVERSE_SPFX_EVOLUTION_BODY;
#endif
#undef AIVERSE_SPFX_EVOLUTION_BODY
} // namespace aiverse::fx
