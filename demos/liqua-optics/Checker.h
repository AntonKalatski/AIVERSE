#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "engine/gfx/Gfx.h"
#include "engine/render/Math3D.h"

namespace aiverse::fluid::demo {
inline constexpr const char* kBgVertex = R"(
layout(location=0) in vec3 pos;
layout(std140) uniform U0 {mat4 vp;};
out vec3 world;
void main(){world=pos;gl_Position=vp*vec4(pos,1.0);})";
inline constexpr const char* kBgFragment = R"(
precision highp float;
in vec3 world;
layout(location=0) out vec4 frag;
void main(){
    vec2 g=world.z>0.001?world.xz:world.xy;
    float c=mod(floor(g.x*10.0)+floor(g.y*10.0),2.0);
    vec3 base=world.z>0.001?vec3(0.62,0.60,0.56):vec3(0.48,0.52,0.58);
    frag=vec4(base*mix(0.75,1.0,c),1.0);
})";

inline constexpr const char* kBgMetal = AIVERSE_MSL_SOURCE(R"(
#include <metal_stdlib>
using namespace metal;
struct U0 {float4x4 vp;};
struct VIn {float3 pos [[attribute(0)]];};
struct VOut {float4 position [[position]];float3 world;};
vertex VOut vs_main(VIn in [[stage_in]],constant U0& u [[buffer(1)]]){VOut o;o.world=in.pos;o.position=u.vp*float4(in.pos,1.0);return o;}
fragment float4 fs_main(VOut in [[stage_in]]){
    float2 g=in.world.z>0.001?in.world.xz:in.world.xy;
    float c=fmod(floor(g.x*10.0)+floor(g.y*10.0)+1000.0,2.0);
    float3 base=in.world.z>0.001?float3(0.62,0.60,0.56):float3(0.48,0.52,0.58);
    return float4(base*mix(0.75,1.0,c),1.0);
})");

struct Background {
    gfx::ShaderHandle shader; gfx::PipelineHandle pipe, occluderPipe; gfx::BufferHandle vb, ib;
    bool init(gfx::Device& d) {
        gfx::ShaderDesc s; s.glslVertex = kBgVertex; s.glslFragment = kBgFragment; s.msl = kBgMetal[0] ? kBgMetal : nullptr; s.label = "liqua test floor";
        shader = d.createShader(s);
        // floor y=0 (x -1..2.5, z 0..2), back wall z=0 (x -1..2.5, y 0..1.5) and an occluder post in front of the
        // liquid (plane z=0.9, x 0.15..0.35, y 0..0.6) that writes depth
        const float v[] = {-1, 0, 0.002f, 2.5f, 0, 0.002f, -1, 0, 2, 2.5f, 0, 2,
                           -1, 0, 0, 2.5f, 0, 0, -1, 1.5f, 0, 2.5f, 1.5f, 0,
                           0.15f, 0, 0.9f, 0.35f, 0, 0.9f, 0.15f, 0.6f, 0.9f, 0.35f, 0.6f, 0.9f};
        const uint16_t i[] = {0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 8, 9, 10, 9, 11, 10};
        vb = d.createBuffer({gfx::BufferType::Vertex, gfx::Usage::Immutable, sizeof v, v, "floor"});
        ib = d.createBuffer({gfx::BufferType::Index, gfx::Usage::Immutable, sizeof i, i, "floor idx"});
        gfx::PipelineDesc p; p.shader = shader; p.attrs[0] = {0, gfx::VertexFormat::Float3, 0}; p.attrCount = 1;
        p.stride = 12; p.indexType = gfx::IndexType::UInt16; p.cull = gfx::CullMode::None; p.depthTest = p.depthWrite = false;
        pipe = d.createPipeline(p);
        p.depthTest = p.depthWrite = true; occluderPipe = d.createPipeline(p);
        return shader.valid() && pipe.valid() && occluderPipe.valid() && vb.valid() && ib.valid();
    }
    void draw(gfx::Device& d, const render::mat4& vp, bool occluder = false) {
        d.setPipeline(pipe); d.setVertexBuffer(vb); d.setIndexBuffer(ib); d.setUniforms(0, &vp, sizeof vp); d.drawIndexed(12);
        if (occluder) { d.setPipeline(occluderPipe); d.setVertexBuffer(vb); d.setIndexBuffer(ib); d.setUniforms(0, &vp, sizeof vp); d.drawIndexed(6, 12); }
    }
};

} // namespace aiverse::fluid::demo
