#pragma once
// AIVERSE XR · the phone camera picture behind the 3D scene (roadmap xr-ar, stage X8d).
//
//   ArCameraBackground bg;  bg.init(dev);
//   per frame, after Renderer3D::beginScene:
//     ArCameraImage img;  if (session.cameraImage(img)) bg.upload(dev, img);
//     bg.draw(r3d);            // first opaque draw at the far plane, no depth write: the scene covers it
//   bg.shutdown(dev);
//
// The backend fills ArCameraImage (ARCore CPU image, ARKit capturedImage): full-range YCbCr 4:2:0 and the
// view -> image transform for the current display orientation and aspect (crop to fill). Luma goes to an R8 texture,
// chroma to RG8; the shader converts BT.601 full range to RGB, decodes it like any display-authored colour and writes
// it to the scene at depth 0.9999, the same way the planet sky does. Web AR needs none of this: the browser
// composites the camera under the WebXR layer.
//
// GPU-TWIN: exempt — rendering: the per-pixel conversion runs in this shader; arCameraRgb (ArNativeMapping.h) is
// its CPU reference for tests.
#include "engine/gfx/Gfx.h"
#include "engine/render/Renderer3D.h"
#include "engine/render/WebShaderSource.h"
#include "engine/gfx/MetalShaderSource.h"
#include "engine/xr/ArSession.h"

#include <cstdio>

namespace aiverse::xr {

namespace ar_background_shaders {
// U0: vec4 uvA (a, b, c, d), vec4 uvT (tx, ty, has image, unused)
#define AIVERSE_AR_BG_GLSL_U0 "layout(std140) uniform U0 { vec4 u_uvA; vec4 u_uvT; };\n"
AIVERSE_WEB_SHADER_SOURCE(kVS, AIVERSE_AR_BG_GLSL_U0 R"(
out vec2 v_view;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)) * 2.0 - 1.0;
    v_view = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);   // view-normalized, origin top-left
    gl_Position = vec4(p, 0.9999, 1.0);
}
)");
AIVERSE_WEB_SHADER_SOURCE(kFS, AIVERSE_AR_BG_GLSL_U0 R"(
in vec2 v_view;
out vec4 o_color;
uniform sampler2D tex0;   // luma (R8)
uniform sampler2D tex1;   // chroma Cb, Cr (RG8)
void main() {
    vec2 uv = vec2(u_uvA.x * v_view.x + u_uvA.z * v_view.y + u_uvT.x, u_uvA.y * v_view.x + u_uvA.w * v_view.y + u_uvT.y);
    vec3 rgb = vec3(0.0);
    if (u_uvT.z > 0.5 && uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0) {
        float y = texture(tex0, uv).r;
        vec2 c = texture(tex1, uv).rg - 0.5;
        rgb = clamp(vec3(y + 1.402 * c.y, y - 0.344136 * c.x - 0.714136 * c.y, y + 1.772 * c.x), 0.0, 1.0);
    }
    o_color = vec4(rtsEncodeScene(rtsDecodeScene(rgb)), 1.0);
}
)");
#if !AIVERSE_MSL_SOURCE_KEPT
inline constexpr const char* kMSL = "";
#else
inline const char* kMSL =
    "#include <metal_stdlib>\nusing namespace metal;\n"
    "struct BU0 { float4 uvA; float4 uvT; };\n"
    R"(
struct VOut { float4 pos [[position]]; float2 view; };
vertex VOut vs_main(uint vid [[vertex_id]], constant BU0& u [[buffer(1)]]) {
    VOut o;
    float2 p = float2(float((vid << 1) & 2), float(vid & 2)) * 2.0 - 1.0;
    o.view = float2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    o.pos = float4(p, 0.9999, 1.0);
    return o;
}
fragment float4 fs_main(VOut in [[stage_in]], constant BU0& u [[buffer(1)]],
                        texture2d<float> tex0 [[texture(0)]], sampler s0 [[sampler(0)]],
                        texture2d<float> tex1 [[texture(1)]], sampler s1 [[sampler(1)]]) {
    float2 v = in.view;
    float2 uv = float2(u.uvA.x * v.x + u.uvA.z * v.y + u.uvT.x, u.uvA.y * v.x + u.uvA.w * v.y + u.uvT.y);
    float3 rgb = float3(0.0);
    if (u.uvT.z > 0.5 && uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0) {
        float y = tex0.sample(s0, uv).r;
        float2 c = tex1.sample(s1, uv).rg - 0.5;
        rgb = clamp(float3(y + 1.402 * c.y, y - 0.344136 * c.x - 0.714136 * c.y, y + 1.772 * c.x), 0.0, 1.0);
    }
    return float4(rtsEncodeScene(rtsDecodeScene(rgb)), 1.0);
}
)";
#endif
} // namespace ar_background_shaders

class ArCameraBackground {
public:
    // Needs a vertex buffer to keep bound for the attribute-less draw (GL/Metal want a valid layout): any small one.
    bool init(gfx::Device& dev) {
        dev_ = &dev;
        gfx::ShaderDesc sd;
        sd.glslVertex = ar_background_shaders::kVS;
        sd.glslFragment = ar_background_shaders::kFS;
        sd.msl = ar_background_shaders::kMSL;
        sd.uniformSlots = 1;
        sd.textureSlots = 2;
        sd.label = "ar camera background";
        shader_ = dev.createShader(sd);
        if (!shader_.valid()) { std::fprintf(stderr, "[xr] AR background shader: %s\n", dev.lastError().c_str()); return false; }
        const float dummy[4] = {0, 0, 0, 0};
        gfx::BufferDesc bd;
        bd.type = gfx::BufferType::Vertex;
        bd.size = sizeof dummy;
        bd.data = dummy;
        bd.label = "ar background dummy";
        vb_ = dev.createBuffer(bd);
        gfx::PipelineDesc p;
        p.shader = shader_;
        p.attrs[0] = {0, gfx::VertexFormat::Float4, 0};
        p.attrCount = 1;
        p.stride = sizeof dummy;
        p.indexType = gfx::IndexType::None;
        p.cull = gfx::CullMode::None;
        p.depthWrite = false;
        p.label = "ar camera background";
        pipe_ = dev.createPipeline(p);
        return pipe_.valid() && vb_.valid();
    }

    // Copies the picture into the two textures (recreated when the size changes).
    void upload(gfx::Device& dev, const ArCameraImage& img) {
        if (!img.valid() || !pipe_.valid()) return;
        if (img.width != w_ || img.height != h_) {
            destroyTextures(dev);
            w_ = img.width; h_ = img.height;
            gfx::TextureDesc ld;
            ld.width = w_; ld.height = h_; ld.format = gfx::PixelFormat::R8; ld.label = "ar camera luma";
            luma_ = dev.createTexture(ld);
            gfx::TextureDesc cd;
            cd.width = w_ / 2; cd.height = h_ / 2; cd.format = gfx::PixelFormat::RG8; cd.label = "ar camera chroma";
            chroma_ = dev.createTexture(cd);
        }
        if (!luma_.valid() || !chroma_.valid()) return;
        dev.updateTexture(luma_, 0, 0, w_, h_, img.luma.data(), w_);
        dev.updateTexture(chroma_, 0, 0, w_ / 2, h_ / 2, img.chroma.data(), (w_ / 2) * 2);
        uv_ = img.viewToImage;
        hasImage_ = true;
    }

    // Queues the background as the first opaque draw of this scene (call after beginScene).
    void draw(render::Renderer3D& r) {
        if (!pipe_.valid() || !hasImage_) return;
        struct U { float uvA[4]; float uvT[4]; } u{{uv_.a, uv_.b, uv_.c, uv_.d}, {uv_.tx, uv_.ty, 1, 0}};
        const auto pipe = pipe_;
        const auto vb = vb_;
        const auto luma = luma_, chroma = chroma_;
        r.drawCustomOpaque([u, pipe, vb, luma, chroma](gfx::Device& d) {
            d.setPipeline(pipe);
            d.setVertexBuffer(vb);
            d.setTexture(0, luma);
            d.setTexture(1, chroma);
            d.setUniforms(0, &u, sizeof u);
            d.draw(3);
        });
    }

    bool hasImage() const { return hasImage_; }

    void shutdown(gfx::Device& dev) {
        destroyTextures(dev);
        if (pipe_.valid()) dev.destroyPipeline(pipe_);
        if (shader_.valid()) dev.destroyShader(shader_);
        if (vb_.valid()) dev.destroyBuffer(vb_);
        pipe_ = {}; shader_ = {}; vb_ = {};
        hasImage_ = false;
        dev_ = nullptr;
    }

private:
    void destroyTextures(gfx::Device& dev) {
        if (luma_.valid()) dev.destroyTexture(luma_);
        if (chroma_.valid()) dev.destroyTexture(chroma_);
        luma_ = {}; chroma_ = {};
        w_ = h_ = 0;
    }

    gfx::Device* dev_ = nullptr;
    gfx::ShaderHandle shader_{};
    gfx::PipelineHandle pipe_{};
    gfx::BufferHandle vb_{};
    gfx::TextureHandle luma_{}, chroma_{};
    int w_ = 0, h_ = 0;
    ArUvTransform uv_{};
    bool hasImage_ = false;
};

} // namespace aiverse::xr
