// SpectraFX GPU billboard renderer. Samples position/lifetime from the
// compute-written RGBA32F texture, one instanced draw for a single batch.
// This is opt-in. The CPU ParticleSystem remains the complete fallback.
#pragma once
#include "engine/gfx/MetalShaderSource.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include "../gfx/Gfx.h"
#include "../render/Math3D.h"
#include "SpectraFxGpuEvolution.h"
#include "SpectraFxGpuCompaction.h"
#include "SpectraFxGpuAlphaSort.h"
#include "SpectraFxCrystalParticleShaders.h"
#include "FxLiveAppearance.h"
#include "../render/MacroCrystal.h"

namespace aiverse::fx {
namespace gpu_render_shaders {
inline constexpr const char* kVS=R"GLSL(
layout(location=0) in vec2 a_corner;
layout(std140) uniform U0 {
    mat4 u_viewProj;
    vec4 u_cameraRight;
    vec4 u_cameraUp;
    vec4 u_colorSize;
    vec4 u_meta;
};
uniform highp sampler2D tex0;
uniform highp sampler2D tex1;
uniform highp sampler2D tex2;
out mediump vec2 v_uv;
out lowp vec4 v_color;
void main() {
    int instance=gl_InstanceID;
    int width=int(u_meta.x);
    // GPU compaction maps packed instance indices to live particle slots.
    // The fallback uses the original full-capacity slot ID.
    int slot=u_meta.y>0.5
        ? int(texelFetch(tex1,ivec2(instance%width,instance/width),0).x+0.5)
        : instance;
    vec4 p=texelFetch(tex0,ivec2(slot%width,slot/width),0);
    vec4 tint=vec4(1.0);float scale=1.0;
    if(u_meta.w>0.5){
        ivec2 at=ivec2(2*(slot%width),slot/width);
        tint=texelFetch(tex2,at,0);scale=texelFetch(tex2,at+ivec2(1,0),0).x;
    }
    vec3 world=p.xyz+(u_cameraRight.xyz*a_corner.x+
                       u_cameraUp.xyz*a_corner.y)*(u_colorSize.w*scale);
    gl_Position=u_viewProj*vec4(world,1.0);
    v_uv=a_corner*0.5+0.5;
    v_color=vec4(u_colorSize.rgb*tint.rgb,p.w*u_meta.z*tint.a);
}
)GLSL";
inline constexpr const char* kFS=R"GLSL(
precision mediump float;
in mediump vec2 v_uv;
in lowp vec4 v_color;
out lowp vec4 o_color;
void main() {
    vec2 uv=v_uv*2.0-1.0;
    float alpha=clamp(1.0-dot(uv,uv),0.0,1.0);
    o_color=vec4(v_color.rgb,v_color.a*alpha);
}
)GLSL";
inline constexpr const char* kMetal=AIVERSE_MSL_SOURCE(R"MSL(
#include <metal_stdlib>
using namespace metal;
struct U0 {
    float4x4 viewProj;
    float4 cameraRight;
    float4 cameraUp;
    float4 colorSize;
    float4 meta;
};
struct VIn { float2 corner [[attribute(0)]]; };
struct VOut { float4 position [[position]]; float2 uv; half4 color; };
vertex VOut vs_main(VIn in [[stage_in]],
                    uint instance [[instance_id]],
                    constant U0& u [[buffer(1)]],
                    texture2d<float> tex0 [[texture(0)]],
                    texture2d<float> tex1 [[texture(1)]],
                    texture2d<float> tex2 [[texture(2)]]) {
    const uint width=uint(u.meta.x);
    const uint slot=u.meta.y>0.5f
        ? uint(tex1.read(uint2(instance%width,instance/width)).x+0.5f)
        : instance;
    const float4 p=tex0.read(uint2(slot%width,slot/width));
    float4 tint=float4(1.0f);float scale=1.0f;
    if(u.meta.w>0.5f){
        const uint2 at=uint2(2u*(slot%width),slot/width);
        tint=tex2.read(at);scale=tex2.read(at+uint2(1u,0u)).x;
    }
    const float3 world=p.xyz+(u.cameraRight.xyz*in.corner.x+
                               u.cameraUp.xyz*in.corner.y)*(u.colorSize.w*scale);
    VOut o;
    o.position=u.viewProj*float4(world,1.0);
    o.uv=in.corner*0.5+0.5;
    // Metal does not implicitly narrow float3/float to half4 components.
    // Convert explicitly to half before interpolating across the rasterizer.
    o.color=half4(half(u.colorSize.r*tint.r),half(u.colorSize.g*tint.g),
                  half(u.colorSize.b*tint.b),half(p.w*u.meta.z*tint.a));
    return o;
}
fragment half4 fs_main(VOut in [[stage_in]]) {
    const float2 xy=in.uv*2.0-1.0;
    const float alpha=clamp(1.0-dot(xy,xy),0.0,1.0);
    return half4(in.color.rgb,in.color.a*half(alpha));
}
)MSL");
} // namespace gpu_render_shaders

class SpectraFxGpuBillboardRenderer {
public:
    enum class Shape : uint8_t { Billboard=0, HexCrystal=8, Snowflake=9 };
    struct Appearance {
        render::float3 color{1,1,1};
        float radius=0.2f;
        bool additive=false;
        Shape shape=Shape::Billboard;
        // Full crystal thickness divided by its circumscribed radius.
        // Base orientation in WORLD axes, not an authoritative collision shape.
        float crystalThicknessRatio=.10f;
        render::float3 crystalNormal{0,0,1};
        float crystalVariation=0.f; // [0,1], seeded initial shape/orientation
        float crystalTumbleTurns=0.f; // [0,8], turns over normalized lifetime
        bool crystalEdgeAA=false; // opt-in four analytic subpixel rays
        uint32_t crystalSeed=1; // exactly representable in float U0 (24 bits)
    };
    static bool requiresCrystalIdentity(const Appearance& a) noexcept {
        return a.shape!=Shape::Billboard&&(a.crystalVariation>0.f||a.crystalTumbleTurns>0.f);
    }

    static bool validAppearance(const Appearance& a) noexcept {
        const auto finite=[](render::float3 v){
            return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);
        };
        if(!finite(a.color)||!std::isfinite(a.radius)||a.radius<=0||a.radius>1000)return false;
        if(a.shape!=Shape::Billboard&&!render::macro::crystalLayout(static_cast<uint8_t>(a.shape)))return false;
        if(!std::isfinite(a.crystalThicknessRatio)||a.crystalThicknessRatio<.01f||
           a.crystalThicknessRatio>1.f||!finite(a.crystalNormal)||
           !std::isfinite(a.crystalVariation)||a.crystalVariation<0.f||a.crystalVariation>1.f||
           !std::isfinite(a.crystalTumbleTurns)||a.crystalTumbleTurns<0.f||a.crystalTumbleTurns>8.f||
           a.crystalSeed>0xffffffu)return false;
        const float n2=render::dot(a.crystalNormal,a.crystalNormal);
        return std::isfinite(n2)&&n2>=1e-8f&&n2<=1e8f;
    }

    // Compose only plain billboards; authored configuration stays unchanged.
    static bool composeLiveBillboard(const Appearance& base,const LiveFxAppearance& value,Appearance& out) noexcept {
        if(base.shape!=Shape::Billboard||!value.valid()||!validAppearance(base))return false;
        auto next=base;
        next.color={base.color.x*value.tint[0],base.color.y*value.tint[1],base.color.z*value.tint[2]};
        next.radius=base.radius*value.size;
        if(!validAppearance(next))return false;
        out=next;return true;
    }

    // Only at resource-safe admission, never inside draw(). A legacy
    // renderer never compiles/allocates the optional crystal pipeline.
    bool prepareAppearance(const Appearance& appearance) {
        if(!ready()||!validAppearance(appearance))return false;
        if(appearance.shape==Shape::Billboard)return true;
        if(crystalShader_.valid()&&crystalAlpha_.valid()&&crystalAdditive_.valid())return true;
        releaseCrystal();
        gfx::ShaderDesc shader{};
        shader.glslVertex=gpu_render_shaders::kCrystalParticleVS;
        shader.glslFragment=gpu_render_shaders::kCrystalParticleFS.c_str();
        shader.msl=gpu_render_shaders::kCrystalParticleMetal.c_str();
        shader.textureSlots=3;
        shader.uniformSlots=1;
        shader.label="SpectraFX analytic crystals";
        crystalShader_=device_->createShader(shader);
        if(!crystalShader_.valid()){
            error_=device_->lastError();releaseCrystal();return false;
        }
        gfx::PipelineDesc pipeline{};
        pipeline.shader=crystalShader_;
        pipeline.attrs[0]={0,gfx::VertexFormat::Float2,0};
        pipeline.attrCount=1;
        pipeline.stride=sizeof(float)*2;
        pipeline.indexType=gfx::IndexType::UInt16;
        pipeline.primitive=gfx::Primitive::Triangles;
        pipeline.cull=gfx::CullMode::None;
        pipeline.depthTest=true;
        pipeline.depthWrite=false;
        pipeline.blend=gfx::BlendMode::Alpha;
        pipeline.label="SpectraFX analytic alpha crystals";
        crystalAlpha_=device_->createPipeline(pipeline);
        pipeline.blend=gfx::BlendMode::Additive;
        pipeline.label="SpectraFX analytic additive crystals";
        crystalAdditive_=device_->createPipeline(pipeline);
        if(!crystalAlpha_.valid()||!crystalAdditive_.valid()){
            error_="SpectraFX crystal pipeline unavailable: "+device_->lastError();
            releaseCrystal();return false;
        }
        error_.clear();return true;
    }

    bool init(gfx::Device& device) {
        release();
        device_=&device;
        // Compute is NOT required: the CPU twin (SpectraFxGpuEvolution
        // cpuTwin mode) uploads the same RGBA32F position texture layout.
        if(!device.supports(gfx::PixelFormat::RGBA32F)) {
            error_="SpectraFX billboards need RGBA32F vertex texture fetch";
            device_=nullptr;return false;
        }
        gfx::ShaderDesc shader{};
        shader.glslVertex=gpu_render_shaders::kVS;
        shader.glslFragment=gpu_render_shaders::kFS;
        shader.msl=gpu_render_shaders::kMetal;
        shader.textureSlots=3;
        shader.uniformSlots=1;
        shader.label="SpectraFX GPU billboards";
        vertexShader_=device.createShader(shader);
        if(!vertexShader_.valid()) {
            error_=device.lastError();release();return false;
        }
        struct Corner {float x,y;};
        const Corner vertices[]={{-1,-1},{1,-1},{1,1},{-1,1}};
        const uint16_t indices[]={0,1,2,0,2,3};
        vertex_=device.createBuffer({gfx::BufferType::Vertex,gfx::Usage::Immutable,
                                     sizeof(vertices),vertices,"SpectraFX GPU quad"});
        index_=device.createBuffer({gfx::BufferType::Index,gfx::Usage::Immutable,
                                    sizeof(indices),indices,"SpectraFX GPU indices"});
        gfx::PipelineDesc pipeline{};
        pipeline.shader=vertexShader_;
        pipeline.attrs[0]={0,gfx::VertexFormat::Float2,0};
        pipeline.attrCount=1;
        pipeline.stride=sizeof(Corner);
        pipeline.indexType=gfx::IndexType::UInt16;
        pipeline.primitive=gfx::Primitive::Triangles;
        pipeline.cull=gfx::CullMode::None;
        pipeline.depthTest=true;
        pipeline.depthWrite=false;
        pipeline.blend=gfx::BlendMode::Alpha;
        pipeline.label="SpectraFX GPU alpha quads";
        alpha_=device.createPipeline(pipeline);
        pipeline.blend=gfx::BlendMode::Additive;
        pipeline.label="SpectraFX GPU additive quads";
        additive_=device.createPipeline(pipeline);
        if(!vertex_.valid()||!index_.valid()||!alpha_.valid()||!additive_.valid()) {
            error_="SpectraFX GPU draw buffers/pipeline unavailable: "+device.lastError();
            release();return false;
        }
        error_.clear();
        return true;
    }

    // Call only inside an open compatible render pass, after the compute
    // stage ended. The supplied orientation axes are world-space camera right
    // and up (normalized by caller). No CPU readback of positions.
    bool draw(const SpectraFxGpuEvolution& particles,
              const render::mat4& viewProj,render::float3 cameraRight,
              render::float3 cameraUp,const Appearance& appearance,
              const SpectraFxGpuCompaction* compaction=nullptr,
              const SpectraFxGpuAlphaSort* alphaSort=nullptr,
              float opacity=1.f,gfx::TextureHandle slotAppearance={}) {
        if(!ready()||!particles.ready()||!particles.count()||
           !particles.positionTexture().valid()) return false;
        // CPU twin: the upload is already packed/sorted; nothing to draw is OK.
        if(particles.cpuTwin()) {compaction=nullptr;alphaSort=nullptr;}
        if(particles.drawCount()==0) return true;
        auto finite=[](render::float3 v) {
            return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);
        };
        if(!finite(cameraRight)||!finite(cameraUp)||!validAppearance(appearance))return false;
        const bool crystal=appearance.shape!=Shape::Billboard;
        if(!std::isfinite(opacity)||opacity<0.f||opacity>1.f||(crystal&&(opacity!=1.f||slotAppearance.valid()))||
           (slotAppearance.valid()&&particles.cpuTwin()))return false;
        if(crystal&&(!crystalAlpha_.valid()||!crystalAdditive_.valid()))return false;
        const bool animated=requiresCrystalIdentity(appearance);
        if(animated&&!particles.crystalIdentityReady())return false;
        struct alignas(16) Uniforms {
            float viewProj[16];
            render::float4 cameraRight;
            render::float4 cameraUp;
            render::float4 colorSize;
            render::float4 metadata;
        } u{};
        static_assert(sizeof(Uniforms)==128);
        std::memcpy(u.viewProj,viewProj.m,sizeof(u.viewProj));
        u.cameraRight={cameraRight.x,cameraRight.y,cameraRight.z,0};
        u.cameraUp={cameraUp.x,cameraUp.y,cameraUp.z,0};
        u.colorSize={appearance.color.x,appearance.color.y,
                     appearance.color.z,appearance.radius};
        // Alpha sort takes priority over unsorted compaction. Indirect
        // compaction is only used when there is no sorted index texture.
        const bool sorted=alphaSort && alphaSort->preparedFor(particles);
        const bool compacted=!sorted && compaction &&
                             compaction->preparedFor(particles);
        u.metadata={float(SpectraFxGpuEvolution::kTextureWidth),
                    sorted||compacted?1.0f:0.0f,opacity,slotAppearance.valid()?1.f:0.f};
        // Crystal-only packet: legacy U0 stays byte-identical (128 B).
        struct alignas(16) CrystalUniforms {
            float viewProj[16],inverseViewProj[16];
            render::float4 colorSize,metadata,axisX,axisY,axisZ,animation;
        } cu{};
        static_assert(sizeof(CrystalUniforms)==224);
        if(crystal){
            const auto inverse=viewProj.inverse();
            const auto identity=viewProj*inverse;
            // Math3D::inverse() returns identity for a singular matrix.
            // Reject invalid/noninvertible views instead of tracing nonsense.
            for(unsigned i=0;i<16;++i){
                if(!std::isfinite(viewProj.m[i])||!std::isfinite(inverse.m[i])||
                   !std::isfinite(identity.m[i])||
                   std::fabs(identity.m[i]-(i%5==0?1.f:0.f))>.02f)return false;
            }
            std::memcpy(cu.viewProj,viewProj.m,sizeof(cu.viewProj));
            std::memcpy(cu.inverseViewProj,inverse.m,sizeof(cu.inverseViewProj));
            cu.colorSize=u.colorSize;
            cu.metadata={u.metadata.x,u.metadata.y,float(static_cast<uint8_t>(appearance.shape)),
                         device_->info().clipDepthZeroToOne?1.f:0.f};
            const auto z=render::normalize(appearance.crystalNormal);
            const auto ref=std::fabs(z.y)<.99f?render::float3{0,1,0}:render::float3{0,0,1};
            const auto x=render::normalize(render::cross(ref,z)),y=render::cross(z,x);
            const render::macro::CrystalVariation variation{};
            cu.axisX={x.x,x.y,x.z,variation.armLength};
            cu.axisY={y.x,y.y,y.z,variation.branchLength};
            cu.axisZ={z.x,z.y,z.z,appearance.crystalThicknessRatio};
            cu.animation={appearance.crystalVariation,appearance.crystalTumbleTurns,
                          appearance.crystalEdgeAA?1.f:0.f,float(appearance.crystalSeed)};
        }
        const auto uniforms=[&](){
            if(crystal){
                cu.metadata.y=u.metadata.y;
                device_->setUniforms(0,&cu,sizeof(cu));
            }else device_->setUniforms(0,&u,sizeof(u));
        };
        device_->setPipeline(crystal?(appearance.additive?crystalAdditive_:crystalAlpha_):
                                   (appearance.additive?additive_:alpha_));
        device_->setVertexBuffer(vertex_);
        device_->setIndexBuffer(index_);
        device_->setTexture(0,particles.positionTexture());
        // Bind tex1 even in legacy draw mode: native shader resources
        // are declared unconditionally, while the selection branch is not.
        device_->setTexture(1,sorted ? alphaSort->sortedIndexTexture() :
                                   compacted ? compaction->denseIndexTexture()
                                             : particles.positionTexture());
        if(crystal)device_->setTexture(2,animated?particles.crystalIdentityTexture():
                                                  particles.positionTexture());
        else device_->setTexture(2,slotAppearance.valid()?slotAppearance:particles.positionTexture());
        uniforms();
        if(compacted && device_->drawIndexedGpuIndirect(
                          compaction->indirectArguments(),0)) return true;
        // Failed/unsupported Metal indirect submission: restore original
        // full-capacity indexing before issuing the existing safe draw.
        if(compacted) {
            u.metadata.y=0;
            device_->setTexture(1,particles.positionTexture());
            uniforms();
        }
        device_->drawIndexed(6,0,0,particles.drawCount());
        return true;
    }

    bool ready() const {
        return device_&&vertexShader_.valid()&&vertex_.valid()&&
               index_.valid()&&alpha_.valid()&&additive_.valid();
    }
    const std::string& lastError() const {return error_;}
    void release() {
        releaseCrystal();
        if(device_) {
            if(alpha_.valid()) device_->destroyPipeline(alpha_);
            if(additive_.valid()) device_->destroyPipeline(additive_);
            if(vertex_.valid()) device_->destroyBuffer(vertex_);
            if(index_.valid()) device_->destroyBuffer(index_);
            if(vertexShader_.valid()) device_->destroyShader(vertexShader_);
        }
        device_=nullptr;alpha_={};additive_={};vertex_={};index_={};vertexShader_={};
    }
private:
    void releaseCrystal(){
        if(device_){
            if(crystalAlpha_.valid())device_->destroyPipeline(crystalAlpha_);
            if(crystalAdditive_.valid())device_->destroyPipeline(crystalAdditive_);
            if(crystalShader_.valid())device_->destroyShader(crystalShader_);
        }
        crystalAlpha_={};crystalAdditive_={};crystalShader_={};
    }
    gfx::ShaderHandle crystalShader_;
    gfx::PipelineHandle crystalAlpha_,crystalAdditive_;
    gfx::Device* device_=nullptr;
    gfx::ShaderHandle vertexShader_;
    gfx::PipelineHandle alpha_,additive_;
    gfx::BufferHandle vertex_,index_;
    std::string error_;
};
} // namespace aiverse::fx
