#pragma once
// AIVERSE XR · the phone camera picture behind the 3D scene (roadmap xr-ar, stage X8d).
//
//   ArCameraBackground bg;  bg.init(dev);
//   per frame, after Renderer3D::beginScene:
//     ArCameraImage img;  if (session.cameraImage(img)) bg.upload(dev, img);
//     bg.draw(r3d);            // first opaque draw at the far plane, no depth write: the scene covers it
//   bg.shutdown(dev);
//
// Depth occlusion (X8f): with ArSessionConfig::depth on a device that has depth (LiDAR, ARCore Depth API), also
//     ArDepthImage d;  if (session.depthImage(d)) bg.uploadDepth(dev, d);
//     bg.setOcclusion(true, camera.zNear, camera.zFar, dev.info().clipDepthZeroToOne);
// and render the scene with the AR camera (arCameraView below: pose + session.fov()). The background
// then writes the real world's depth, so virtual surfaces behind a real one fail the depth test and the camera
// picture shows there. Unknown depth (0) is the far plane: nothing is hidden.
//
// The backend fills ArCameraImage (ARCore CPU image, ARKit capturedImage): full-range YCbCr 4:2:0 and the
// view -> image transform for the current display orientation and aspect (crop to fill). Luma goes to an R8 texture,
// chroma to RG8; the shader converts BT.601 full range to RGB, decodes it like any display-authored colour and writes
// it to the scene at depth 0.9999, the same way the planet sky does. Web AR needs none of this: the browser
// composites the camera under the WebXR layer.
//
// GPU-TWIN: exempt — rendering: the per-pixel conversion and depth write run in this shader; arCameraRgb, arDepthAt
// and arDepthToWindow (ArNativeMapping.h) are its CPU reference for tests.
#include "engine/gfx/Gfx.h"
#include "engine/render/Renderer3D.h"
#include "engine/render/WebShaderSource.h"
#include "engine/gfx/MetalShaderSource.h"
#include "engine/xr/ArNativeMapping.h"
#include "engine/xr/ArSession.h"

#include <cstdio>

namespace aiverse::xr {

namespace ar_background_shaders {
// U0: vec4 uvA (a, b, c, d), vec4 uvT (tx, ty, has image, unused), vec4 dA (depth map a, b, c, d),
//     vec4 dT (tx, ty, has depth, unused), vec4 dP (A, B, zeroToOne, unused): window depth of d metres is
//     ndc = −A + B / d (render::mat4::perspective depth rows), mapped to 0..1 unless zeroToOne.
#define AIVERSE_AR_BG_GLSL_U0 "layout(std140) uniform U0 { vec4 u_uvA; vec4 u_uvT; vec4 u_dA; vec4 u_dT; vec4 u_dP; };\n"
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
uniform sampler2D tex2;   // real-world depth, metres (R32F, nearest), 0 = unknown
void main() {
    vec2 uv = vec2(u_uvA.x * v_view.x + u_uvA.z * v_view.y + u_uvT.x, u_uvA.y * v_view.x + u_uvA.w * v_view.y + u_uvT.y);
    vec3 rgb = vec3(0.0);
    if (u_uvT.z > 0.5 && uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0) {
        float y = texture(tex0, uv).r;
        vec2 c = texture(tex1, uv).rg - 0.5;
        rgb = clamp(vec3(y + 1.402 * c.y, y - 0.344136 * c.x - 0.714136 * c.y, y + 1.772 * c.x), 0.0, 1.0);
    }
    o_color = vec4(rtsEncodeScene(rtsDecodeScene(rgb)), 1.0);
    float depth = 0.9999;
    if (u_dT.z > 0.5) {
        vec2 dv = vec2(u_dA.x * v_view.x + u_dA.z * v_view.y + u_dT.x, u_dA.y * v_view.x + u_dA.w * v_view.y + u_dT.y);
        float m = (dv.x >= 0.0 && dv.x <= 1.0 && dv.y >= 0.0 && dv.y <= 1.0) ? texture(tex2, dv).r : 0.0;
        depth = 1.0;
        if (m > 0.0) {
            float ndc = -u_dP.x + u_dP.y / m;
            depth = clamp(u_dP.z > 0.5 ? ndc : ndc * 0.5 + 0.5, 0.0, 1.0);
        }
    }
    gl_FragDepth = depth;
}
)");
#if !AIVERSE_MSL_SOURCE_KEPT
inline constexpr const char* kMSL = "";
#else
inline const char* kMSL =
    "#include <metal_stdlib>\nusing namespace metal;\n"
    "struct BU0 { float4 uvA; float4 uvT; float4 dA; float4 dT; float4 dP; };\n"
    R"(
struct VOut { float4 pos [[position]]; float2 view; };
vertex VOut vs_main(uint vid [[vertex_id]], constant BU0& u [[buffer(1)]]) {
    VOut o;
    float2 p = float2(float((vid << 1) & 2), float(vid & 2)) * 2.0 - 1.0;
    o.view = float2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    o.pos = float4(p, 0.9999, 1.0);
    return o;
}
struct FOut { float4 color [[color(0)]]; float depth [[depth(any)]]; };
fragment FOut fs_main(VOut in [[stage_in]], constant BU0& u [[buffer(1)]],
                      texture2d<float> tex0 [[texture(0)]], sampler s0 [[sampler(0)]],
                      texture2d<float> tex1 [[texture(1)]], sampler s1 [[sampler(1)]],
                      texture2d<float> tex2 [[texture(2)]], sampler s2 [[sampler(2)]]) {
    float2 v = in.view;
    float2 uv = float2(u.uvA.x * v.x + u.uvA.z * v.y + u.uvT.x, u.uvA.y * v.x + u.uvA.w * v.y + u.uvT.y);
    float3 rgb = float3(0.0);
    if (u.uvT.z > 0.5 && uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0) {
        float y = tex0.sample(s0, uv).r;
        float2 c = tex1.sample(s1, uv).rg - 0.5;
        rgb = clamp(float3(y + 1.402 * c.y, y - 0.344136 * c.x - 0.714136 * c.y, y + 1.772 * c.x), 0.0, 1.0);
    }
    FOut o;
    o.color = float4(rtsEncodeScene(rtsDecodeScene(rgb)), 1.0);
    o.depth = 0.9999;
    if (u.dT.z > 0.5) {
        float2 dv = float2(u.dA.x * v.x + u.dA.z * v.y + u.dT.x, u.dA.y * v.x + u.dA.w * v.y + u.dT.y);
        float m = (dv.x >= 0.0 && dv.x <= 1.0 && dv.y >= 0.0 && dv.y <= 1.0) ? tex2.sample(s2, dv).r : 0.0;
        o.depth = 1.0;
        if (m > 0.0) {
            float ndc = -u.dP.x + u.dP.y / m;
            o.depth = clamp(u.dP.z > 0.5 ? ndc : ndc * 0.5 + 0.5, 0.0, 1.0);
        }
    }
    return o;
}
)";
#endif
} // namespace ar_background_shaders

// Points a scene camera like the phone's camera: pose and frustum of the last AR frame (needed for occlusion and for
// virtual objects to stay on real surfaces). Keeps the camera's clip planes. False until tracking reports both.
inline bool arCameraView(const ArSession& session, render::Camera& cam) {
    const XrPose& p = session.camera();
    const ArFov& f = session.fov();
    if (!p.valid || !f.valid) return false;
    if (!cam.setFrustumTangents(f.left, f.right, f.down, f.up)) return false;
    cam.ortho = false;
    cam.setPose({p.position.x, p.position.y, p.position.z}, {p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w});
    return true;
}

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
        sd.textureSlots = 3;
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
        p.depthWrite = true;   // occlusion: the background writes the real world's depth
        p.label = "ar camera background (depth occlusion)";
        pipeOcclusion_ = dev.createPipeline(p);
        // Bound while there is no depth map, so the third slot is never empty.
        const float zero = 0;
        gfx::TextureDesc zd;
        zd.width = zd.height = 1; zd.format = gfx::PixelFormat::R32F; zd.filter = gfx::Filter::Nearest;
        zd.data = &zero; zd.label = "ar depth (none)";
        noDepth_ = dev.createTexture(zd);
        return pipe_.valid() && vb_.valid() && noDepth_.valid();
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

    // Copies the real-world depth (X8f) into an R32F texture (nearest), dropping samples below `minConfidence`.
    void uploadDepth(gfx::Device& dev, const ArDepthImage& in, std::uint8_t minConfidence = 1) {
        if (!in.valid() || !pipe_.valid()) return;
        ArDepthImage d = in;
        arDepthFilter(d, minConfidence);
        if (d.width != dw_ || d.height != dh_) {
            if (depth_.valid()) dev.destroyTexture(depth_);
            dw_ = d.width; dh_ = d.height;
            gfx::TextureDesc td;
            td.width = dw_; td.height = dh_; td.format = gfx::PixelFormat::R32F; td.filter = gfx::Filter::Nearest;
            td.label = "ar depth";
            depth_ = dev.createTexture(td);
        }
        if (!depth_.valid()) return;
        dev.updateTexture(depth_, 0, 0, dw_, dh_, d.metres.data(), dw_ * int(sizeof(float)));
        depthUv_ = d.viewToDepth;
        hasDepth_ = true;
    }

    // Depth occlusion on or off, with the clip planes and depth convention of the camera the scene uses.
    void setOcclusion(bool on, float zNear, float zFar, bool zeroToOne) {
        occlusion_ = on && zFar > zNear && zNear > 0;
        zNear_ = zNear; zFar_ = zFar; zeroToOne_ = zeroToOne;
    }
    bool occluding() const { return occlusion_ && hasDepth_ && pipeOcclusion_.valid(); }

    // Queues the background as the first opaque draw of this scene (call after beginScene).
    void draw(render::Renderer3D& r) {
        if (!pipe_.valid() || !hasImage_) return;
        const bool occ = occluding();
        const float n = zNear_, f = zFar_;
        const float A = zeroToOne_ ? f / (n - f) : (f + n) / (n - f);
        const float B = zeroToOne_ ? n * f / (n - f) : 2 * f * n / (n - f);
        struct U { float uvA[4]; float uvT[4]; float dA[4]; float dT[4]; float dP[4]; } u{
            {uv_.a, uv_.b, uv_.c, uv_.d}, {uv_.tx, uv_.ty, 1, 0},
            {depthUv_.a, depthUv_.b, depthUv_.c, depthUv_.d}, {depthUv_.tx, depthUv_.ty, occ ? 1.0f : 0.0f, 0},
            {occ ? A : 0, occ ? B : 0, zeroToOne_ ? 1.0f : 0.0f, 0}};
        const auto pipe = occ ? pipeOcclusion_ : pipe_;
        const auto vb = vb_;
        const auto luma = luma_, chroma = chroma_;
        const auto depth = occ ? depth_ : noDepth_;
        r.drawCustomOpaque([u, pipe, vb, luma, chroma, depth](gfx::Device& d) {
            d.setPipeline(pipe);
            d.setVertexBuffer(vb);
            d.setTexture(0, luma);
            d.setTexture(1, chroma);
            d.setTexture(2, depth);
            d.setUniforms(0, &u, sizeof u);
            d.draw(3);
        });
    }

    bool hasImage() const { return hasImage_; }

    void shutdown(gfx::Device& dev) {
        destroyTextures(dev);
        if (pipe_.valid()) dev.destroyPipeline(pipe_);
        if (pipeOcclusion_.valid()) dev.destroyPipeline(pipeOcclusion_);
        if (depth_.valid()) dev.destroyTexture(depth_);
        if (noDepth_.valid()) dev.destroyTexture(noDepth_);
        pipeOcclusion_ = {}; depth_ = {}; noDepth_ = {};
        dw_ = dh_ = 0;
        hasDepth_ = false;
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
    gfx::PipelineHandle pipe_{}, pipeOcclusion_{};
    gfx::BufferHandle vb_{};
    gfx::TextureHandle luma_{}, chroma_{}, depth_{}, noDepth_{};
    int w_ = 0, h_ = 0, dw_ = 0, dh_ = 0;
    ArUvTransform depthUv_{};
    bool hasDepth_ = false, occlusion_ = false, zeroToOne_ = false;
    float zNear_ = 0.05f, zFar_ = 100.0f;
    ArUvTransform uv_{};
    bool hasImage_ = false;
};

} // namespace aiverse::xr
