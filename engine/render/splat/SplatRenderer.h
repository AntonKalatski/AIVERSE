// Splat draw (stage G3). Per frame, outside render passes: projection + depth sort (GPU twin
// GpuSplatProject, or the CPU reference when the device has no compute, e.g. WebGL2), gather into
// back-to-front order, upload as an RGBA32F texture. Inside the main pass: one instanced draw of
// screen-aligned quads, premultiplied "over" blending, depth test against the scene, no depth write;
// then (G6, "depth from alpha") the same quads again with colour writes off, writing the splat centre depth
// where a splat's own alpha reaches the cut, so later passes (PRISMA fog/SSAO/DOF, overlays) see the scan.
// The GPU and CPU paths fill the same texture layout; the CPU rasterizer in SplatRender.h is the
// reference for the rendered pixels (tolerance, tests/render/splat_gpu_fixture.h).
#pragma once

#include "GpuSplatProject.h"
#include "SplatRender.h"
#include "engine/gfx/BufferTextureCopy.h"
#include "engine/gfx/Gfx.h"
#include "engine/gfx/MetalShaderSource.h"
#include "engine/render/Math3D.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace aiverse::render::splat {
namespace splat_draw_shaders {

inline constexpr const char* kVS = R"GLSL(
layout(location=0) in vec2 a_corner;
layout(std140) uniform U0 { highp mat4 u_proj; highp vec4 u_viewport; highp vec4 u_meta; };
uniform highp sampler2D tex0;
out highp vec2 v_off;
out highp vec3 v_conic;
out mediump vec4 v_color;
flat out highp float v_cut;
void main() {
    int r=gl_InstanceID;
    v_cut=u_meta.z;
    int per=int(u_meta.x);
    ivec2 at=ivec2(2*(r%per),r/per);
    vec4 a=texelFetch(tex0,at,0);
    vec4 b=texelFetch(tex0,at+ivec2(1,0),0);
    float radius=b.z;
    if(r>=int(u_meta.y)||!(radius>0.0)){
        gl_Position=vec4(2.0,2.0,2.0,1.0);v_off=vec2(0.0);v_conic=vec3(0.0);v_color=vec4(0.0);return;
    }
    float d=b.y;
    vec3 vp=vec3((a.x-0.5*u_viewport.x)*d/u_viewport.z,(a.y-0.5*u_viewport.y)*d/u_viewport.w,-d);
    vec4 clip=u_proj*vec4(vp,1.0);
    vec2 off=a_corner*radius;
    clip.xy+=off*2.0/u_viewport.xy*clip.w;
    gl_Position=clip;
    v_off=off;
    v_conic=vec3(a.z,a.w,b.x);
    uint c=floatBitsToUint(b.w);
    v_color=vec4(float(c&255u),float((c>>8u)&255u),float((c>>16u)&255u),float(c>>24u))/255.0;
}
)GLSL";

inline constexpr const char* kFS = R"GLSL(
precision highp float;
in highp vec2 v_off;
in highp vec3 v_conic;
in mediump vec4 v_color;
flat in highp float v_cut;
out vec4 o_color;
void main() {
    float power=-0.5*(v_conic.x*v_off.x*v_off.x+v_conic.z*v_off.y*v_off.y)-v_conic.y*v_off.x*v_off.y;
    if(power>0.0) discard;
    float alpha=min(0.99,v_color.a*exp(power));
    if(alpha<max(1.0/255.0,v_cut)) discard;
    vec3 rgb=v_color.rgb;
#if AIVERSE_HDR
    rgb=rtsSrgbDecode(rgb);
#endif
    o_color=vec4(rgb*alpha,alpha);
}
)GLSL";

inline constexpr const char* kMetal = AIVERSE_MSL_SOURCE(R"MSL(
#include <metal_stdlib>
using namespace metal;
struct U0 { float4x4 proj; float4 viewport; float4 meta; };
struct VIn { float2 corner [[attribute(0)]]; };
struct VOut { float4 position [[position]]; float2 off; float3 conic; float4 color; float cut [[flat]]; };
vertex VOut vs_main(VIn in [[stage_in]], uint instance [[instance_id]],
                    constant U0& u [[buffer(1)]], texture2d<float> tex0 [[texture(0)]]) {
    VOut o;
    o.cut=u.meta.z;
    const uint per=uint(u.meta.x);
    const uint2 at=uint2(2u*(instance%per),instance/per);
    const float4 a=tex0.read(at);
    const float4 b=tex0.read(at+uint2(1u,0u));
    const float radius=b.z;
    if(instance>=uint(u.meta.y)||!(radius>0.0f)){
        o.position=float4(2.0f,2.0f,2.0f,1.0f);o.off=float2(0.0f);o.conic=float3(0.0f);o.color=float4(0.0f);return o;
    }
    const float d=b.y;
    const float3 vp=float3((a.x-0.5f*u.viewport.x)*d/u.viewport.z,(a.y-0.5f*u.viewport.y)*d/u.viewport.w,-d);
    float4 clip=u.proj*float4(vp,1.0f);
    const float2 off=in.corner*radius;
    clip.xy+=off*2.0f/u.viewport.xy*clip.w;
    o.position=clip;
    o.off=off;
    o.conic=float3(a.z,a.w,b.x);
    const uint c=as_type<uint>(b.w);
    o.color=float4(float(c&255u),float((c>>8u)&255u),float((c>>16u)&255u),float(c>>24u))/255.0f;
    return o;
}
fragment float4 fs_main(VOut in [[stage_in]]) {
    const float power=-0.5f*(in.conic.x*in.off.x*in.off.x+in.conic.z*in.off.y*in.off.y)-in.conic.y*in.off.x*in.off.y;
    if(power>0.0f) discard_fragment();
    const float alpha=min(0.99f,in.color.a*exp(power));
    if(alpha<max(1.0f/255.0f,in.cut)) discard_fragment();
    float3 rgb=in.color.rgb;
#if AIVERSE_HDR
    rgb=rtsSrgbDecode(rgb);
#endif
    return float4(rgb*alpha,alpha);
}
)MSL");

} // namespace splat_draw_shaders

// Camera of the pass the splats are drawn into (world space). `proj` must be the projection the
// pass uses (jitter and lens shift included); orthographic projections are not supported yet.
struct SplatDrawView {
    mat4 view, proj;
    float3 eye{};
    int width = 0, height = 0;   // pixels of the pass viewport
    float nearCull = 0.05f;      // splats closer than this (view depth) are skipped
};

// Vertex uniforms of one prepared instance (std140 / Metal constant, 96 bytes).
struct alignas(16) SplatDrawUniforms { float proj[16]; float viewport[4]; float meta[4]; };   // meta: per row, count, alpha cut, 0
static_assert(sizeof(SplatDrawUniforms) == 96);

// GPU resources and per-frame state of one cloud instance.
struct SplatDrawInstance {
    uint32_t count = 0, shDegree = 0, restPerSplat = 0, chunkCount = 0;
    bool antialiased = false;
    SplatBounds bounds{};                   // object space, for the sort key depth range
    std::vector<SplatGpuRecord> records;    // CPU path inputs (empty on the GPU path unless kept)
    std::vector<float> sh;
    SplatDrawUniforms uniforms{};
    GpuSplatBuffers buffers;
    gfx::BufferHandle gathered{};
    gfx::TextureHandle drawTexture{};
    uint32_t rows = 0;
    bool gpu = false;            // projection/sort run on the GPU
    bool prepared = false;       // texture holds this frame's draw order
    bool lastFrameUsedGpu = false;
    std::vector<SplatProjected> cpuGathered;   // CPU path scratch
};

class SplatRenderer {
public:
    SplatRenderer() = default;
    SplatRenderer(const SplatRenderer&) = delete;
    SplatRenderer& operator=(const SplatRenderer&) = delete;
    ~SplatRenderer() { shutdown(); }

    bool init(gfx::Device& d) {
        shutdown();
        if (!d.supports(gfx::PixelFormat::RGBA32F)) { error_ = "splats need RGBA32F vertex texture fetch"; return false; }
        device_ = &d;
        gfx::ShaderDesc sd{};
        sd.glslVertex = splat_draw_shaders::kVS;
        sd.glslFragment = splat_draw_shaders::kFS;
        sd.msl = splat_draw_shaders::kMetal;
        sd.textureSlots = 1;
        sd.uniformSlots = 1;
        sd.label = "Gaussian splats";
        shader_ = d.createShader(sd);
        const float corners[] = {-1, -1, 1, -1, 1, 1, -1, 1};
        const uint16_t indices[] = {0, 1, 2, 0, 2, 3};
        quad_ = d.createBuffer({gfx::BufferType::Vertex, gfx::Usage::Immutable, sizeof corners, corners, "Splat quad"});
        index_ = d.createBuffer({gfx::BufferType::Index, gfx::Usage::Immutable, sizeof indices, indices, "Splat quad indices"});
        if (shader_.valid()) {
            gfx::PipelineDesc pd{};
            pd.shader = shader_;
            pd.attrs[0] = {0, gfx::VertexFormat::Float2, 0};
            pd.attrCount = 1;
            pd.stride = sizeof(float) * 2;
            pd.indexType = gfx::IndexType::UInt16;
            pd.cull = gfx::CullMode::None;
            pd.blend = gfx::BlendMode::Premultiplied;
            pd.depthTest = true;
            pd.depthWrite = false;
            pd.label = "Gaussian splats";
            pipeline_ = d.createPipeline(pd);
            pd.blend = gfx::BlendMode::Opaque;
            pd.colorWrite = false;
            pd.depthWrite = true;
            pd.label = "Gaussian splats depth";
            depthPipeline_ = d.createPipeline(pd);   // optional: without it the scan just writes no depth
        }
        if (!shader_.valid() || !pipeline_.valid() || !quad_.valid() || !index_.valid()) {
            error_ = "splat draw pipeline: " + d.lastError();
            shutdown();
            return false;
        }
        gpuCompute_ = GpuSplatProject::supported(d) && d.supportsStorageBufferTextureCopy() && project_.initialize(d);
        error_.clear();
        return true;
    }
    bool ready() const { return device_ && pipeline_.valid(); }
    bool gpuCompute() const { return gpuCompute_; }
    // Test hook and kill switch: run projection/sort on the CPU even with compute.
    void forceCpuPath(bool on) { forceCpu_ = on; }
    // LOD: a chunk draws about lodBias x (its pixel radius)^2 of its most important splats (all of them
    // once that reaches 256, at least 16). <= 0 draws every splat of every visible chunk.
    void setLodBias(float bias) { lodBias_ = bias; }
    // Depth from alpha: after the colour draw, write depth where a splat's alpha reaches `cut` (0..1).
    // <= 0 turns it off (the scan then hides nothing drawn after it). Default 0.5.
    void setDepthAlphaCut(float cut) { depthCut_ = cut; }
    float depthAlphaCut() const { return depthCut_; }
    bool writesDepth() const { return depthPipeline_.valid() && depthCut_ > 0.0f; }
    float lodBias() const { return lodBias_; }
    const std::string& lastError() const { return error_; }

    // Creates the instance's buffers and texture. The CPU copy of the records is kept when the CPU
    // path runs, or on request (tests, devices that may lose compute); otherwise it is dropped.
    // `drawOrderChunks`: the cloud is already in chunk draw order with this table (.aspl import,
    // SplatImportResult::chunks); otherwise the order is built here.
    bool upload(SplatDrawInstance& inst, const SplatCloud& cloud, bool keepCpuCopy = false,
                const std::vector<SplatChunk>* drawOrderChunks = nullptr) {
        release(inst);
        if (!ready()) return false;
        if (cloud.count == 0 || cloud.count > kSplatsPerDrawRow * kSplatDrawMaxRows) {
            error_ = "splat cloud size out of range for drawing";
            return false;
        }
        gfx::Device& d = *device_;
        inst.count = cloud.count;
        inst.rows = splatDrawRows(cloud.count);
        {
            SplatChunkOrder order;
            if (drawOrderChunks && !drawOrderChunks->empty() &&
                drawOrderChunks->size() == (cloud.count + kSplatChunkSize - 1) / kSplatChunkSize) {
                order.chunks = *drawOrderChunks;
                order.order.resize(cloud.count);
                for (uint32_t k = 0; k < cloud.count; ++k) order.order[k] = k;
            } else {
                order = buildSplatChunkOrder(cloud);
            }
            inst.chunkCount = uint32_t(order.chunks.size());
            inst.records = packSplatRecordsChunked(cloud, order);
            inst.sh = packSplatShChunked(cloud, order);
        }
        inst.gpu = gpuCompute_;
        bool ok = true;
        auto storage = [&](size_t bytes, const void* data, const char* label) {
            gfx::BufferDesc bd{};
            bd.type = gfx::BufferType::Storage; bd.size = bytes; bd.data = data; bd.label = label;
            const auto h = d.createBuffer(bd);
            ok = ok && h.valid();
            return h;
        };
        if (inst.gpu) {
            const size_t n = cloud.count;
            inst.buffers.records = storage(inst.records.size() * sizeof(SplatGpuRecord), inst.records.data(), "Splat records");
            inst.buffers.sh = storage(inst.sh.size() * sizeof(float), inst.sh.data(), "Splat SH");
            inst.buffers.projected = storage(n * sizeof(SplatProjected), nullptr, "Splat projected");
            inst.buffers.keysA = storage(n * sizeof(SplatSortKey), nullptr, "Splat keys A");
            inst.buffers.keysB = storage(n * sizeof(SplatSortKey), nullptr, "Splat keys B");
            inst.buffers.radixScratch = storage(spatial::gpuRadixScratchBytes(cloud.count), nullptr, "Splat radix scratch");
            inst.gathered = storage(size_t(inst.rows) * kSplatDrawRowBytes, nullptr, "Splat draw order");
        }
        inst.shDegree = cloud.shDegree;
        inst.restPerSplat = uint32_t(cloud.restPerSplat());
        inst.antialiased = cloud.antialiased;
        inst.bounds = splatBounds(cloud);
        if (inst.gpu && !keepCpuCopy) { inst.records = {}; inst.sh = {}; }
        gfx::TextureDesc td{};
        td.width = int(kSplatDrawTexWidth); td.height = int(inst.rows);
        td.format = gfx::PixelFormat::RGBA32F; td.filter = gfx::Filter::Nearest;
        td.label = "Splat draw texture";
        inst.drawTexture = d.createTexture(td);
        if (!ok || !inst.drawTexture.valid()) {
            error_ = "splat buffers: " + d.lastError();
            release(inst);
            return false;
        }
        return true;
    }

    // Inside a recording frame, outside render passes. Fills the draw texture for this view.
    bool prepare(SplatDrawInstance& inst, const SplatDrawView& v, const mat4& model) {
        inst.prepared = false;
        if (!ready() || !inst.drawTexture.valid() || v.width <= 0 || v.height <= 0) return false;
        if (v.proj.m[15] != 0.0f || v.proj.m[11] == 0.0f) { error_ = "orthographic splat views are not supported"; return false; }
        const mat4 mv = v.view * model;
        const float3 camObj = model.inverse().transformPoint(v.eye);
        const float cam[3] = {camObj.x, camObj.y, camObj.z};
        const float W = float(v.width), H = float(v.height);
        const float fx = v.proj.m[0] * 0.5f * W, fy = v.proj.m[5] * 0.5f * H;
        SplatViewParams p = makeSplatViewParams(mv.m, cam, fx, fy, W, H, v.nearCull, inst.bounds, inst.count,
                                                      inst.shDegree, inst.restPerSplat, inst.antialiased);
        setSplatChunked(p, lodBias_);
        SplatDrawUniforms& u = inst.uniforms;
        u = {};
        std::memcpy(u.proj, v.proj.m, sizeof u.proj);
        u.viewport[0] = W; u.viewport[1] = H; u.viewport[2] = fx; u.viewport[3] = fy;
        u.meta[0] = float(kSplatsPerDrawRow); u.meta[1] = float(inst.count);
        gfx::Device& d = *device_;
        if (inst.gpu && !forceCpu_) {
            gfx::BufferHandle sorted{};
            gfx::BufferTextureCopy2D copy{};
            copy.width = int(kSplatDrawTexWidth); copy.height = int(inst.rows);
            copy.rowPitchBytes = kSplatDrawRowBytes; copy.bytesPerPixel = 16;
            if (project_.projectAndSort(d, inst.buffers, p, sorted) &&
                project_.gather(d, inst.buffers.projected, sorted, inst.gathered, inst.count) &&
                d.copyStorageBufferToTexture2D(inst.gathered, inst.drawTexture, copy)) {
                inst.prepared = inst.lastFrameUsedGpu = true;
                return true;
            }
        }
        if (inst.records.empty()) { error_ = "splat GPU encode failed and no CPU copy is kept"; return false; }
        SplatCpuProjection cpu;
        projectAndSortSplatsCpu(inst.records, inst.sh, p, cpu);
        gatherSplatsCpu(cpu.projected, cpu.order, inst.cpuGathered);
        d.updateTexture(inst.drawTexture, 0, 0, int(kSplatDrawTexWidth), int(inst.rows), inst.cpuGathered.data(),
                        int(kSplatDrawRowBytes));
        inst.lastFrameUsedGpu = false;
        inst.prepared = true;
        return true;
    }

    // Inside the open pass the scene is drawn into (Renderer3D::drawCustom callback).
    bool draw(const SplatDrawInstance& inst) {
        if (!ready() || !inst.prepared) return false;
        gfx::Device& d = *device_;
        d.setPipeline(pipeline_);
        d.setVertexBuffer(quad_);
        d.setIndexBuffer(index_);
        d.setTexture(0, inst.drawTexture);
        d.setUniforms(0, &inst.uniforms, sizeof inst.uniforms);
        d.drawIndexed(6, 0, 0, inst.count);
        if (writesDepth()) {
            SplatDrawUniforms u = inst.uniforms;
            u.meta[2] = std::min(depthCut_, 0.99f);
            d.setPipeline(depthPipeline_);
            d.setVertexBuffer(quad_);
            d.setIndexBuffer(index_);
            d.setTexture(0, inst.drawTexture);
            d.setUniforms(0, &u, sizeof u);
            d.drawIndexed(6, 0, 0, inst.count);
        }
        return true;
    }

    void release(SplatDrawInstance& inst) {
        if (device_) {
            for (auto h : {inst.buffers.records, inst.buffers.sh, inst.buffers.projected, inst.buffers.keysA,
                           inst.buffers.keysB, inst.buffers.radixScratch, inst.gathered})
                if (h.valid()) device_->destroyBuffer(h);
            if (inst.drawTexture.valid()) device_->destroyTexture(inst.drawTexture);
        }
        inst = SplatDrawInstance{};
    }

    void shutdown() {
        if (!device_) return;
        project_.shutdown(*device_);
        if (pipeline_.valid()) device_->destroyPipeline(pipeline_);
        if (depthPipeline_.valid()) device_->destroyPipeline(depthPipeline_);
        if (shader_.valid()) device_->destroyShader(shader_);
        if (quad_.valid()) device_->destroyBuffer(quad_);
        if (index_.valid()) device_->destroyBuffer(index_);
        pipeline_ = {}; depthPipeline_ = {}; shader_ = {}; quad_ = {}; index_ = {};
        device_ = nullptr;
        gpuCompute_ = false;
    }

private:
    gfx::Device* device_ = nullptr;
    gfx::ShaderHandle shader_{};
    gfx::PipelineHandle pipeline_{}, depthPipeline_{};
    gfx::BufferHandle quad_{}, index_{};
    GpuSplatProject project_;
    bool gpuCompute_ = false, forceCpu_ = false;
    float lodBias_ = 1.0f, depthCut_ = 0.5f;
    std::string error_;
};

} // namespace aiverse::render::splat
