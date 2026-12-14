// Compute GI in the browser (docs/webgpu.md, W6): a room open to the sky, white floor between a red and a green
// wall, a yellow box. Direct sun from Renderer3D; one-bounce indirect light from the GPU GI bridge
// (GiMainGpuBridge -> GiGpuSmallScene compute, RGBA16F atlas) sampled by the model shader. No ASYNCIFY: like the
// game build, the page never blocks; GI jobs complete through WebGPU fences while frames keep running.
//
// ?gi=gpu (default) | cpu (GiMainCpuBridge, the reference transport) | off. ?gfx=webgpu|webgl2 as everywhere.
// GPU culling check: ?boxes=N adds N small boxes (half on the floor, half behind the camera) and ?gpudraws=1 turns
// on the GPU-authored model draws (compute frustum culling writes the indexed indirect arguments; WebGPU opt-in).
// Hi-Z check (W6e): ?prisma=1 renders through PRISMA (offscreen HDR main pass, which the two-pass occlusion needs),
// ?occluded=N adds N boxes behind the back wall, ?hiz=0 turns the two-pass occlusion off. With gpudraws=1 the page
// reads the last partition back and logs "[gi-web] hiz: commands=.. heldEarly=.. culled=.. retests=..".
// VSM check (W6f): ?vsm=1 with ?prisma=1&webgputier=desktop (or &webgpuslots=32) draws the sun's shadows from
// virtual shadow map pages (Renderer3D::requestSunVsmLighting) and logs "[gi-web] vsm: admitted=.. ...";
// ?shadows=high draws the same scene with the conventional high-quality shadow map (reference frame).
// The page logs "[gi-web] ..." lines; when GI has converged (or with gi=off after 30 frames) it reads the frame
// back and publishes Module.aiverseGiWeb = {backend, gi, frames, ms, rgb: [red wall, floor, green wall]}.
// Run: node tools/webgpu/record_misses.mjs --dir $WEB --corpus $C --page webgpu-gi.html --play 1 --query '&gi=gpu'
//      --until 'gi-web\] captured' --show 'gi-web' --screenshot gi.png   (without --play: records pack misses)
#include "engine/platform/Platform.h"
#include "engine/gfx/Gfx.h"
#include "engine/render/Renderer3D.h"
#include "engine/render/SunShadowCasterPages.h"
#include "engine/render/SunShadowReceiverFeedback.h"
#include "engine/render/Model.h"
#include "engine/render/GiMainCpuBridge.h"
#include "engine/render/GiMainGpuBridge.h"
#include "engine/render/Prisma.h"

#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
#include <emscripten.h>

using namespace aiverse;
using namespace aiverse::render;

namespace {
const char* backendName(gfx::Backend b) {
    return b == gfx::Backend::WebGPU ? "webgpu" : b == gfx::Backend::GLES3 ? "webgl2" : "other";
}
std::string query(const char* key) {
    char out[64] = {};
    EM_ASM({ var v = new URLSearchParams(location.search).get(UTF8ToString($0)) || ""; stringToUTF8(v, $1, $2); }, key, out,
           int(sizeof out));
    return out;
}
struct Surface { float3 a, b, c, d; float3 albedo; };
struct App {
    Renderer3D renderer;
    std::unique_ptr<Model> room, box;
    std::vector<mat4> boxes;
    bool gpuDraws = false, usePrisma = false, hiZ = true, vsm = false, shadowsHigh = false;
    Prisma prisma;
    bool prismaReady = false;
    GiMainGpuBridge gpu;
    GiMainCpuBridge cpu;
    std::string mode = "gpu";
    bool useGpu = false, useCpu = false, ready = false, captured = false, failed = false;
    uint64_t frames = 0;
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    double convergedMs = 0;
    GiMainCpuConfig cfg;
    GiEnvironmentLight env;
    std::shared_ptr<GiChunkedGeometrySnapshot> scene;
    bool published = false;
} g;

std::vector<Surface> surfaces() {
    const float3 white{.6f, .6f, .6f}, red{.75f, .08f, .06f}, green{.08f, .6f, .1f}, yellow{.8f, .65f, .15f};
    std::vector<Surface> s;
    s.push_back({{-4, 0, -4}, {-4, 0, 4}, {4, 0, 4}, {4, 0, -4}, white});      // floor, facing +Y
    s.push_back({{-4, 0, -4}, {4, 0, -4}, {4, 5, -4}, {-4, 5, -4}, white});    // back wall, facing +Z
    s.push_back({{-4, 0, 4}, {-4, 0, -4}, {-4, 5, -4}, {-4, 5, 4}, red});      // left wall, facing +X
    s.push_back({{4, 0, -4}, {4, 0, 4}, {4, 5, 4}, {4, 5, -4}, green});       // right wall, facing -X
    // box 1.4 x 1.4 x 1.4 at (0.6, 0, 0.4): top and the three visible sides
    const float x0 = -.1f, x1 = 1.3f, z0 = -.3f, z1 = 1.1f, h = 1.4f;
    s.push_back({{x0, h, z0}, {x0, h, z1}, {x1, h, z1}, {x1, h, z0}, yellow});
    s.push_back({{x0, 0, z1}, {x1, 0, z1}, {x1, h, z1}, {x0, h, z1}, yellow});
    s.push_back({{x0, 0, z0}, {x0, 0, z1}, {x0, h, z1}, {x0, h, z0}, yellow});
    s.push_back({{x1, 0, z1}, {x1, 0, z0}, {x1, h, z0}, {x1, h, z1}, yellow});
    return s;
}

void init(gfx::Device& d) {
    std::printf("[gi-web] backend %s (%s)\n", backendName(d.info().backend), d.info().name.c_str());
    if (!g.renderer.init(d)) { std::printf("[gi-web] FAIL renderer init: %s\n", d.lastError().c_str()); g.failed = true; return; }
    const std::string m = query("gi");
    if (!m.empty()) g.mode = m;
    const auto list = surfaces();
    std::vector<MeshBuilder> meshes(list.size());
    std::vector<ModelPart> parts;
    GiChunkedGeometryBuilder geometry;
    std::vector<StaticShadowGeometry::Triangle> tris;
    std::vector<float3> albedos;
    for (size_t i = 0; i < list.size(); ++i) {
        const Surface& s = list[i];
        meshes[i].quad(s.a, s.b, s.c, s.d);
        Material mat;
        mat.shading = ShadingModel::Pbr;
        mat.baseColor = {s.albedo.x, s.albedo.y, s.albedo.z, 1};
        mat.roughness = 1; mat.metallic = 0; mat.vertexColors = false;
        parts.push_back({"surface" + std::to_string(i), &meshes[i], mat, {}});
        tris.push_back({s.a, s.b, s.c, uint32_t(i)});
        tris.push_back({s.a, s.c, s.d, uint32_t(i)});
        albedos.push_back(s.albedo);
    }
    g.room = modelFromParts("gi room", parts);
    const int boxes = std::atoi(query("boxes").c_str());
    if (boxes > 0 || std::atoi(query("occluded").c_str()) > 0) {
        MeshBuilder cube;
        cube.box({0, .15f, 0}, {.3f, .3f, .3f});
        Material bm;
        bm.shading = ShadingModel::Pbr; bm.baseColor = {.35f, .45f, .8f, 1}; bm.roughness = .7f; bm.vertexColors = false;
        g.box = modelFromParts("gi boxes", {{"box", &cube, bm, {}}});
        if (!uploadModel(d, *g.box)) { g.failed = true; return; }
        const int occluded = std::atoi(query("occluded").c_str());   // behind the back wall (z = -4, 5 high)
        for (int i = 0; i < occluded; ++i)
            g.boxes.push_back(mat4::translate({-3.3f + float(i % 12) * .6f, 0.f, -5.f - float(i / 12) * .6f}));
        for (int i = 0; i < boxes; ++i) {
            const bool behind = i % 2 == 1;   // behind the camera: frustum culling drops these
            const int k = i / 2, row = k / 12, col = k % 12;
            const float x = -3.3f + float(col) * .6f, z = behind ? 14.f + float(row) * .6f : -3.3f + float(row % 12) * .6f;
            g.boxes.push_back(mat4::translate({x, behind ? 0.f : .001f, z}));
        }
    }
    if (!uploadModel(d, *g.room)) { std::printf("[gi-web] FAIL model upload: %s\n", d.lastError().c_str()); g.failed = true; return; }
    geometry.replace(1, tris, albedos);
    auto scene = std::make_shared<GiChunkedGeometrySnapshot>(geometry.publish());

    auto& L = g.renderer.lighting;
    L.sunDir = normalize(float3{.45f, .8f, .35f});
    L.sunIntensity = 1.1f; L.sunColor = {1, .95f, .85f};
    L.skyColor = {.25f, .3f, .4f}; L.groundColor = {.08f, .08f, .08f};
    GiEnvironmentLight env;
    env.sunDirection = L.sunDir; env.sunColor = L.sunColor; env.sunIntensity = L.sunIntensity;
    env.skyColor = {.45f, .6f, .9f}; env.skyIntensity = .5f;
    GiMainCpuConfig& cfg = g.cfg;
    cfg.origin = {-3.6f, .3f, -3.6f}; cfg.nx = 7; cfg.ny = 4; cfg.nz = 7; cfg.spacing = 1.2f;
    cfg.samples = 48; cfg.traceDistance = 10; cfg.cpuBudgetMs = 50; cfg.maxProbesPerFrame = 64;
    g.env = env;
    g.scene = scene;
    g.ready = true;
}

void publish(gfx::Device& d, int w, int h, const std::vector<uint8_t>& px) {
    // Three 8x8 patches: red wall (sunlit), floor, green wall (in shade: lit only by bounce light). Mean RGB.
    auto patch = [&](float fx, float fy) {
        double c[3] = {};
        const int cx = int(fx * w), cy = int(fy * h);
        for (int y = cy - 4; y < cy + 4; ++y)
            for (int x = cx - 4; x < cx + 4; ++x)
                for (int k = 0; k < 3; ++k) c[k] += px[size_t(y * w + x) * 4 + k] / 64.0;
        return std::array<double, 3>{c[0], c[1], c[2]};
    };
    const auto l = patch(.2f, .45f), c = patch(.5f, .75f), r = patch(.8f, .45f);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - g.started).count();
    std::printf("[gi-web] captured backend=%s gi=%s frames=%llu convergedMs=%.0f red=%.1f,%.1f,%.1f floor=%.1f,%.1f,%.1f "
                "green=%.1f,%.1f,%.1f\n", backendName(d.info().backend), g.mode.c_str(), (unsigned long long)g.frames,
                g.convergedMs ? g.convergedMs : ms, l[0], l[1], l[2], c[0], c[1], c[2], r[0], r[1], r[2]);
    char json[512];
    std::snprintf(json, sizeof json, "{\"backend\":\"%s\",\"gi\":\"%s\",\"frames\":%llu,\"ms\":%.0f,"
                  "\"rgb\":[[%.2f,%.2f,%.2f],[%.2f,%.2f,%.2f],[%.2f,%.2f,%.2f]]}", backendName(d.info().backend),
                  g.mode.c_str(), (unsigned long long)g.frames, g.convergedMs ? g.convergedMs : ms,
                  l[0], l[1], l[2], c[0], c[1], c[2], r[0], r[1], r[2]);
    EM_ASM({ Module.aiverseGiWeb = JSON.parse(UTF8ToString($0)); }, json);
}

// GI sources are published inside a GPU frame (the bridge stamps them with the frame's fence).
void publishGi(gfx::Device& d) {
    g.published = true;
    if (g.mode == "gpu") {
        const char* step = "initialize";
        g.useGpu = g.gpu.initialize(d, g.cfg);
        if (g.useGpu) { step = "geometry"; g.useGpu = g.gpu.publishGeometry(g.scene, 1); }
        if (g.useGpu) { step = "lights"; g.useGpu = g.gpu.publishLights({}); }
        if (g.useGpu) { step = "environment"; g.useGpu = g.gpu.publishEnvironment(g.env); }
        std::printf("[gi-web] GPU GI %s%s%s %s %s\n", g.useGpu ? "on" : "unavailable at ", g.useGpu ? "" : step,
                    g.useGpu ? "" : ":", g.useGpu ? "" : g.gpu.diagnostic(), g.useGpu ? "" : d.lastError().c_str());
        if (!g.useGpu) g.failed = true;
    } else if (g.mode == "cpu") {
        g.useCpu = g.cpu.initialize(d, g.cfg) && g.cpu.publishGeometry(g.scene, 1) && g.cpu.publishLights({}) &&
                   g.cpu.publishEnvironment(g.env);
        std::printf("[gi-web] CPU GI %s\n", g.useCpu ? "on" : "unavailable");
        if (!g.useCpu) g.failed = true;
    }
}

void frame(gfx::Device& d) {
    ++g.frames;
    if (!g.ready || g.failed) return;
    if (!g.published) publishGi(d);
    if (g.failed) return;
    const int w = d.framebufferWidth(), h = d.framebufferHeight();
    bool converged = false;
    if (g.useGpu) {
        g.gpu.updateFrame({0, 1, 0}, 32);
        converged = g.gpu.canPresent() && !g.gpu.pendingProbes();
    } else if (g.useCpu) {
        converged = g.cpu.updateFrame({0, 1, 0}).pending == 0;
    } else converged = g.frames > 30;
    if (converged && !g.convergedMs)
        g.convergedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - g.started).count();
    Camera cam;
    cam.target = {0, 1.4f, 0}; cam.distance = 11.5f; cam.pitch = .38f; cam.yaw = 0; cam.fovY = .9f;
    g.renderer.beginScene(cam, w, h);
    bool vsmAsked = false;
    if (g.shadowsHigh && !g.vsm) {   // conventional reference for the VSM frame: same quality, same bounds
        g.renderer.setShadowQuality(ShadowQuality::High);
        g.renderer.setModelMultiDrawEnabled(false);
        g.renderer.setShadowBounds({-6, -1, -6}, {6, 6, 6});
    }
    if (g.vsm && g.usePrisma) {
        g.renderer.setShadowQuality(ShadowQuality::High);
        g.renderer.setModelMultiDrawEnabled(false); // VSM pages record their own caster draws
        g.renderer.setGpuAuthoredDrawEnabled(false);
        g.renderer.setShadowBounds({-6, -1, -6}, {6, 6, 6});
        vsmAsked = g.renderer.setSunVsmAudience({1, 3, 1, UINT32_MAX, 0}) && g.renderer.requestSunVsmLighting(1);
    }
    if (g.useGpu && g.gpu.canPresent()) g.renderer.setDynamicGiOverlay(g.gpu);
    if (g.useCpu) g.renderer.setDynamicGiOverlay(g.cpu);
    ModelDraw draw;
    draw.model = g.room.get();
    draw.flags = kDrawStatic;
    g.renderer.drawModel(draw);
    for (const mat4& world : g.boxes) {
        ModelDraw b;
        b.model = g.box.get();
        b.world = world;
        b.flags = kDrawStatic;
        g.renderer.drawModel(b);
    }
    gfx::PassDesc screen;
    screen.clearColor[0] = .02f; screen.clearColor[1] = .02f; screen.clearColor[2] = .03f;
    if (g.usePrisma && !g.prismaReady) {
        g.prismaReady = g.prisma.init(d);
        if (g.prismaReady) {
            PrismaSettings settings;
            settings.hdr = HdrMode::On;
            settings.effects.clear();
            g.prisma.setQuality(PrismaQuality::High);
            g.prisma.setSettings(settings);
        }
        std::printf("[gi-web] PRISMA %s\n", g.prismaReady && g.prisma.active() ? "on" : "unavailable");
        if (!g.prismaReady) g.usePrisma = false;
    }
    g.renderer.setGpuTwoPassOcclusionEnabled(g.hiZ);
    if (g.usePrisma) { g.renderer.render(screen, &g.prisma); g.renderer.resolvePrisma(); }
    else g.renderer.render(screen);
    bool readHiZ = false;
    if (converged && !g.captured && g.frames > 10) {
        g.captured = true;
        const auto st = g.renderer.gpuModelDrawStats();
        std::printf("[gi-web] draws: calls=%u gpuDraws=%d eligible=%u gpuSubmitted=%u boxes=%zu\n", g.renderer.drawCalls(),
                    int(g.gpuDraws), st.eligible, st.submitted, g.boxes.size());
        readHiZ = true;
        if (g.vsm) {
            const auto& vs = g.renderer.sunVsmLightingStats();
            const auto* pages = g.renderer.sunVsmCasterPages();
            std::printf("[gi-web] vsm: asked=%d slots=%d admitted=%d meshDraws=%llu modelDraws=%llu conventionalMesh=%llu "
                        "conventionalModel=%llu casters=%zu encoded=%zu\n", int(vsmAsked), d.maxFragmentTextureSlots(),
                        int(vs.admitted), (unsigned long long)vs.meshDraws, (unsigned long long)vs.modelDraws,
                        (unsigned long long)vs.conventionalMeshDraws, (unsigned long long)vs.conventionalModelDraws,
                        pages ? pages->stats().testedCasters : size_t(0), pages ? pages->stats().encodedCasters : size_t(0));
            std::printf("[gi-web] vsm fallbacks=%llu\n", (unsigned long long)vs.pipelineFallbacks);
            if (const auto* fb = g.renderer.sunVsmReceiverFeedback()) {
                const auto& f = fb->stats();
                std::printf("[gi-web] vsm feedback: captured=%llu consumed=%llu prepared=%llu receivers=%zu expanded=%zu pending=%d valid=%d src=%dx%d\n",
                            (unsigned long long)f.capturedFence, (unsigned long long)f.consumedFence,
                            (unsigned long long)f.preparedFence, f.receiverRequests, f.expandedRequests, int(f.pending),
                            int(f.validFrame), f.sourceWidth, f.sourceHeight);
            } else std::printf("[gi-web] vsm feedback: none\n");
            if (pages) {
                const auto& r = pages->roster().stats();
                std::printf("[gi-web] vsm roster: casters=%zu excluded=%zu complete=%d refusal=%d\n", r.casters,
                            r.excludedSources, int(r.complete), int(r.refusal));
                const auto& ps = pages->stats();
                std::printf("[gi-web] vsm pages: refusal=%d pool=%zu resident=%zu requests=%zu jobs=%zu rendered=%zu "
                            "failed=%zu published=%zu table=%d sampleable=%d\n", int(ps.refusal), ps.depth.poolCapacity,
                            ps.depth.residentPages, ps.depth.requests, ps.depth.jobsScheduled, ps.depth.pagesRendered,
                            ps.depth.pagesFailed, ps.depth.pagesPublished, int(ps.depth.tableReady), int(ps.depth.sampleable));
            }
        }
        d.captureNextFrame([&d](int cw, int ch, std::vector<uint8_t> px) {
            if (cw < 16 || ch < 16 || px.size() != size_t(cw * ch * 4)) { std::printf("[gi-web] FAIL capture\n"); return; }
            publish(d, cw, ch, px);
        });
    }
    d.endPass();
    if (readHiZ) {   // outside the pass: the readbacks are recorded into the frame
        const auto hz = g.renderer.gpuOcclusionDebug();
        const uint32_t retests = g.renderer.gpuOcclusionRetestSlots();
        if (hz.count && hz.early.valid() && hz.late.valid()) {   // the last partition: instances == 0 per command
            auto early = std::make_shared<std::vector<uint8_t>>();
            const size_t bytes = size_t(hz.count) * 20;
            d.readBufferAsync(hz.early, bytes, [early](std::vector<uint8_t> b) { *early = std::move(b); });
            d.readBufferAsync(hz.late, bytes, [early, n = hz.count, retests](std::vector<uint8_t> late) {
                uint32_t held = 0, culled = 0;
                if (early->size() >= size_t(n) * 20 && late.size() >= size_t(n) * 20)
                    for (uint32_t i = 0; i < n; ++i) {
                        uint32_t e = 0, l = 0;
                        std::memcpy(&e, early->data() + size_t(i) * 20 + 4, 4);
                        std::memcpy(&l, late.data() + size_t(i) * 20 + 4, 4);
                        held += e == 0;
                        culled += e == 0 && l == 0;
                    }
                std::printf("[gi-web] hiz: commands=%u heldEarly=%u culled=%u retests=%u\n", n, held, culled, retests);
            });
        } else std::printf("[gi-web] hiz: inactive (retests=%u)\n", retests);
    }
}
} // namespace

int aiverseMain(int, char**) {
    // Before the renderer reads its policy (GpuDrawPolicy::current() is evaluated once).
    g.gpuDraws = query("gpudraws") == "1";
    g.usePrisma = query("prisma") == "1";
    g.hiZ = query("hiz") != "0";
    g.vsm = query("vsm") == "1";
    g.shadowsHigh = query("shadows") == "high";
    if (g.gpuDraws) setenv("AIVERSE_GPU_AUTHORED_DRAWS", "1", 1);
    platform::AppConfig c;
    c.title = "AIVERSE compute GI on WebGPU";
    c.width = 960; c.height = 600;
    platform::AppCallbacks cb;
    cb.init = [](gfx::Device& d) { init(d); };
    cb.frame = [](gfx::Device& d, double) { frame(d); };
    return platform::run(c, cb);
}
