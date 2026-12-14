// WebGPU web backend smoke app (docs/webgpu.md, stages W1-W2). Production platform + Device, standard shell.
// Pass A renders a red/green gradient into a render target; pass B draws an indexed, tinted quad that samples
// it onto the screen. The frame is read back through the device and the four quadrant colours are published,
// so tools/webgpu/smoke.mjs can compare the WebGPU path (?gfx=webgpu) with the WebGL2 fallback on one build:
// orientation of render targets, uniforms, vertex/index buffers, textures, samplers and presentation.
#include "engine/platform/Platform.h"
#include "engine/gfx/Gfx.h"
#include "tests/webgpu/webgpu_smoke_shaders.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <cstring>
#include <vector>
#include <emscripten.h>
#include <emscripten/html5.h>

using namespace aiverse;

namespace {
const char* backendName(gfx::Backend b) {
    switch (b) {
    case gfx::Backend::WebGPU: return "webgpu";
    case gfx::Backend::GLES3: return "webgl2";
    default: return "other";
    }
}
uint64_t g_frames = 0;
struct Scene {
    gfx::TextureHandle target;
    gfx::PipelineHandle gradient, quad;
    gfx::BufferHandle vertices, indices;
    bool ok = false;
} g_scene;

void createScene(gfx::Device& d) {
    gfx::TextureDesc rt;
    rt.width = 64; rt.height = 64; rt.renderTarget = true; rt.filter = gfx::Filter::Linear;
    g_scene.target = d.createTexture(rt);
    gfx::ShaderDesc a;
    a.glslVertex = webgpu_smoke::kGradientVertex; a.glslFragment = webgpu_smoke::kGradientFragment; a.uniformSlots = 0;
    gfx::ShaderDesc b;
    b.glslVertex = webgpu_smoke::kQuadVertex; b.glslFragment = webgpu_smoke::kQuadFragment; b.textureSlots = 1;
    const gfx::ShaderHandle sa = d.createShader(a), sb = d.createShader(b);
    if (!sa.valid() || !sb.valid()) std::printf("[webgpu-smoke] shader error: %s\n", d.lastError().c_str());
    gfx::PipelineDesc pa;
    pa.shader = sa; pa.depthTest = false; pa.depthWrite = false; pa.cull = gfx::CullMode::None; pa.indexType = gfx::IndexType::None;
    g_scene.gradient = d.createPipeline(pa);
    gfx::PipelineDesc pb;
    pb.shader = sb; pb.depthTest = false; pb.depthWrite = false; pb.cull = gfx::CullMode::Back;
    pb.attrCount = 1; pb.attrs[0] = {0, gfx::VertexFormat::Float2, 0}; pb.stride = 8;
    g_scene.quad = d.createPipeline(pb);
    const float quad[8] = {-1, -1, 1, -1, 1, 1, -1, 1};
    const uint16_t idx[6] = {0, 1, 2, 0, 2, 3};   // counter-clockwise (GL front faces): back-face culling keeps it
    gfx::BufferDesc vb;
    vb.type = gfx::BufferType::Vertex; vb.size = sizeof quad; vb.data = quad;
    g_scene.vertices = d.createBuffer(vb);
    gfx::BufferDesc ib;
    ib.type = gfx::BufferType::Index; ib.size = sizeof idx; ib.data = idx;
    g_scene.indices = d.createBuffer(ib);
    g_scene.ok = g_scene.target.valid() && g_scene.gradient.valid() && g_scene.quad.valid() &&
                 g_scene.vertices.valid() && g_scene.indices.valid();
}
}

int aiverseMain(int, char**) {
    platform::AppConfig cfg;
    cfg.title = "AIVERSE WebGPU smoke";
    platform::AppCallbacks cb;
    cb.init = [](gfx::Device& d) {
        // Exercise the resource paths of W1: a vertex buffer with an unaligned update and an RGBA8 texture.
        const float tri[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
        gfx::BufferDesc bd;
        bd.type = gfx::BufferType::Vertex;
        bd.usage = gfx::Usage::Dynamic;
        bd.size = sizeof tri;
        bd.data = tri;
        const gfx::BufferHandle b = d.createBuffer(bd);
        const uint8_t three[3] = {1, 2, 3};
        d.updateBuffer(b, three, 3, 5);       // unaligned offset and size
        d.updateBuffer(b, tri, sizeof tri, 64); // grows the dynamic buffer
        const uint8_t px[16] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
        gfx::TextureDesc td;
        td.width = 2; td.height = 2; td.data = px;
        const gfx::TextureHandle t = d.createTexture(td);
        d.updateTexture(t, 1, 1, 1, 1, px, 4);
        createScene(d);
        std::printf("[webgpu-smoke] init backend=%s name=%s buffer=%d texture=%d scene=%d\n", backendName(d.info().backend),
                    d.info().name.c_str(), int(b.valid()), int(t.valid()), int(g_scene.ok));
        EM_ASM({ Module.aiverseSmokeBackend = UTF8ToString($0); }, backendName(d.info().backend));
    };
    cb.frame = [](gfx::Device& d, double) {
        // GPU pass timeline (W5): on from frame 10 where supported; frames with labelled passes come back late.
        if (g_frames == 10) EM_ASM({ Module.aiverseSmokeTimeline = $0 ? 0 : -1; }, int(d.enableGpuPassTimeline(true)));
        if (g_frames > 10) {
            for (const auto& f : d.takeGpuPassTimeline()) {
                bool labelled = false;
                for (const auto& pt : f.passes) labelled = labelled || std::string(pt.label) == "smoke-scene";
                if (labelled && f.passes.size() >= 2) {
                    static bool printed = false;
                    if (!printed && (printed = true))
                        std::printf("[webgpu-smoke] timeline frame=%llu passes=%zu frameMs=%.3f\n",
                                    static_cast<unsigned long long>(f.frame), f.passes.size(), f.frameMs);
                    EM_ASM({ Module.aiverseSmokeTimeline = $0; }, int(f.passes.size()));
                }
            }
        }
        d.setGpuPassLabel("smoke-scene");
        if (g_scene.ok) {
            gfx::PassDesc a;
            a.colorTarget = g_scene.target;
            a.clearColor[0] = a.clearColor[1] = a.clearColor[2] = 0.0f; a.clearColor[3] = 1.0f;
            d.beginPass(a);
            d.setPipeline(g_scene.gradient);
            d.draw(3);
            d.endPass();
        }
        d.setGpuPassLabel("smoke-present");
        gfx::PassDesc p;
        p.clearColor[0] = 0.0f; p.clearColor[1] = 0.5f; p.clearColor[2] = 1.0f; p.clearColor[3] = 1.0f;
        d.beginPass(p);
        if (g_scene.ok) {
            const float tint[4] = {1, 1, 1, 1};
            d.setPipeline(g_scene.quad);
            d.setVertexBuffer(g_scene.vertices);
            d.setIndexBuffer(g_scene.indices);
            d.setTexture(0, g_scene.target);
            d.setUniforms(0, tint, sizeof tint);
            d.drawIndexed(6);
            // Scissor in top-left window coordinates (WebGPU flips y like GL): only the 16x16 corner at the
            // top-right is redrawn black; the bright bottom-right corner must keep the scene.
            int cw = 0, chh = 0;
            emscripten_get_canvas_element_size("#canvas", &cw, &chh);
            const float black[4] = {0, 0, 0, 1};
            d.setScissor({cw - 16, 0, 16, 16});
            d.setUniforms(0, black, sizeof black);
            d.drawIndexed(6);
            d.setScissor({});
        }
        d.endPass();
        if (++g_frames == 45) {
            // Quadrant centres of the read-back frame (top-down rows): TL, TR, BL, BR.
            d.captureNextFrame([](int w, int h, std::vector<uint8_t> rgba) {
                int c[12];
                for (int& v : c) v = -1;
                if (w > 0 && h > 0 && rgba.size() >= size_t(w) * h * 4) {
                    const int xs[4] = {w / 4, 3 * w / 4, w / 4, 3 * w / 4}, ys[4] = {h / 4, h / 4, 3 * h / 4, 3 * h / 4};
                    for (int i = 0; i < 4; ++i)
                        for (int k = 0; k < 3; ++k) c[i * 3 + k] = rgba[(size_t(ys[i]) * w + xs[i]) * 4 + k];
                }
                std::printf("[webgpu-smoke] capture %dx%d TL=%d,%d,%d TR=%d,%d,%d BL=%d,%d,%d BR=%d,%d,%d\n", w, h,
                            c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8], c[9], c[10], c[11]);
                EM_ASM({ Module.aiverseSmokeQuadrants = []; }, 0);
                // Scissor corners: top-right (w - 8, 8) black, bottom-right (w - 8, h - 8) bright scene; sum of RGB.
                if (w > 16 && h > 16 && rgba.size() >= size_t(w) * h * 4) {
                    auto sum = [&](int x, int y) { const uint8_t* p = &rgba[(size_t(y) * w + x) * 4]; return int(p[0]) + p[1] + p[2]; };
                    std::printf("[webgpu-smoke] scissor TR=%d BR=%d\n", sum(w - 8, 8), sum(w - 8, h - 8));
                    EM_ASM({ Module.aiverseSmokeScissor = new Array(2); Module.aiverseSmokeScissor[0] = $0; Module.aiverseSmokeScissor[1] = $1; }, sum(w - 8, 8), sum(w - 8, h - 8));
                }
                for (int v : c) EM_ASM({ Module.aiverseSmokeQuadrants.push($0); }, v);
            });
        }
        if (g_frames == 50 && g_scene.ok) {
            // Async readbacks (W2): one render-target texel (top-left coordinates) and the quad's index buffer.
            const bool px = d.readTexturePixelAsync(g_scene.target, 48, 16, [](std::vector<uint8_t> v) {
                std::printf("[webgpu-smoke] texel %d,%d,%d\n", v.size() == 4 ? v[0] : -1, v.size() == 4 ? v[1] : -1, v.size() == 4 ? v[2] : -1);
                if (v.size() == 4) EM_ASM({ Module.aiverseSmokeTexel = new Array(3); Module.aiverseSmokeTexel[0] = $0; Module.aiverseSmokeTexel[1] = $1; Module.aiverseSmokeTexel[2] = $2; }, v[0], v[1], v[2]);
            });
            const bool buf = d.readBufferAsync(g_scene.indices, 12, [](std::vector<uint8_t> v) {
                uint16_t idx[6] = {};
                if (v.size() == 12) std::memcpy(idx, v.data(), 12);
                std::printf("[webgpu-smoke] indices %u %u %u %u %u %u\n", idx[0], idx[1], idx[2], idx[3], idx[4], idx[5]);
                EM_ASM({ Module.aiverseSmokeIndices = $0; }, v.size() == 12 && idx[2] == 2 && idx[5] == 3 ? 1 : 0);
            });
            EM_ASM({ Module.aiverseSmokeReadSupport = new Array(2); Module.aiverseSmokeReadSupport[0] = $0; Module.aiverseSmokeReadSupport[1] = $1; }, int(px), int(buf));
        }
        if (g_frames % 30 == 0) {
            std::printf("[webgpu-smoke] frame=%llu backend=%s\n", static_cast<unsigned long long>(g_frames),
                        backendName(d.info().backend));
            EM_ASM({ Module.aiverseSmokeFrames = $0; }, double(g_frames));
        }
    };
    return platform::run(cfg, std::move(cb));
}
