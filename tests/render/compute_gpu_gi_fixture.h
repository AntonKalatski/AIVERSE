#pragma once
// Dynamic bounced GI (engine/render/GiGpuSmallScene.h) against its CPU reference
// (engine/render/GiDynamicProbeReference.h): same scene, lights, sun, sky and probe positions; the GPU kernel
// writes the RGBA16F probe atlas, the CPU reference its L1 coefficients. Float presentation data: compared
// by tolerance (relative to the largest coefficient, the atlas is half precision).
//
// The GPU side uses only the resident-compute path (docs/webgpu.md, W6): dispatch, wait for the GPU fence by
// running frames, read the atlas with readTextureAsync. No blocking readBuffer / waitForSubmittedGpuWork, so
// the same family runs in the web game build's WebGPU device. Metal, Vulkan, WebGPU; GLES prints SKIP.
#include "engine/bake/Half.h"
#include "engine/render/GiDynamicProbeReference.h"
#include "engine/render/GiChunkedGeometry.h"
#include "engine/render/GiGpuSmallScene.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

namespace aiverse::computegpu::test {
// One empty frame plus a yield, so asynchronous completions (fences, map callbacks) can arrive.
inline void giPumpFrame(gfx::Device& d) {
    d.beginFrame(8, 8);
    d.endFrame();
#if defined(__EMSCRIPTEN__)
    emscripten_sleep(1);
#else
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
#endif
}
inline void giRequire(bool ok, const std::string& why, const gfx::Device& d) {
    if (!ok) throw std::runtime_error("gi: " + why + ": " + d.lastError());
}
inline void giQuad(std::vector<render::StaticShadowGeometry::Triangle>& out, render::float3 a, render::float3 b, render::float3 c, render::float3 e,
                   uint32_t surface) {
    out.push_back({a, b, c, surface});
    out.push_back({a, c, e, surface});
}

inline void runGi(gfx::Device& d) {
    using namespace render;
    if (!GiGpuSmallScene::backendSupported(d)) { std::cout << "gi GPU twin: SKIP (no Metal/Vulkan/WebGPU compute)\n"; return; }
    // A room open to the sky: red-ish floor, green and grey walls, a low box. Probes on a 4x2x3 grid inside.
    GiChunkedGeometryBuilder builder;
    std::vector<StaticShadowGeometry::Triangle> room;
    giQuad(room, {-4, 0, -4}, {4, 0, -4}, {4, 0, 4}, {-4, 0, 4}, 0);        // floor
    giQuad(room, {-4, 0, -4}, {-4, 5, -4}, {4, 5, -4}, {4, 0, -4}, 1);      // back wall
    giQuad(room, {-4, 0, -4}, {-4, 0, 4}, {-4, 5, 4}, {-4, 5, -4}, 2);      // left wall
    giQuad(room, {4, 0, -4}, {4, 5, -4}, {4, 5, 4}, {4, 0, 4}, 2);          // right wall
    builder.replace(1, room, {{.8f, .35f, .3f}, {.3f, .75f, .35f}, {.6f, .6f, .62f}});
    std::vector<StaticShadowGeometry::Triangle> box;
    giQuad(box, {.5f, 1.2f, .5f}, {1.7f, 1.2f, .5f}, {1.7f, 1.2f, 1.7f}, {.5f, 1.2f, 1.7f}, 0);   // top
    giQuad(box, {.5f, 0, 1.7f}, {1.7f, 0, 1.7f}, {1.7f, 1.2f, 1.7f}, {.5f, 1.2f, 1.7f}, 0);       // front
    giQuad(box, {.5f, 0, .5f}, {.5f, 0, 1.7f}, {.5f, 1.2f, 1.7f}, {.5f, 1.2f, .5f}, 0);           // side
    builder.replace(2, box, {{.9f, .85f, .4f}});
    const auto scene = builder.publish();

    constexpr int nx = 4, ny = 2, nz = 3, samples = 48;
    constexpr float spacing = 1.7f, trace = 12.f;
    const float3 origin{-2.6f, .9f, -2.4f};
    std::vector<GiMovingLight> lights;
    lights.push_back({7, {-1.5f, 2.5f, -1.f}, {1.f, .8f, .55f}, 7.f, 6.f});
    GiMovingLight spot{9, {2.2f, 3.6f, 1.6f}, {.5f, .7f, 1.f}, 8.f, 9.f};
    spot.direction = normalize(float3{-.3f, -1.f, -.2f});
    spot.cosInner = .9f; spot.cosOuter = .7f;
    lights.push_back(spot);
    GiEnvironmentLight env;
    env.sunDirection = normalize(float3{.35f, .8f, .45f});
    env.sunColor = {1.f, .95f, .85f}; env.sunIntensity = 2.f;
    env.skyColor = {.45f, .6f, .9f}; env.skyIntensity = .6f;

    GiDynamicProbeReference cpu;
    cpu.configure(origin, spacing, nx, ny, nz, samples, trace);
    cpu.setTraceGeometry(scene.traceView(), 1);
    cpu.setLights(lights);
    cpu.setEnvironment(env);
    const size_t probes = cpu.scheduler().size();
    cpu.update(probes, {0, 1, 0});
    giRequire(!cpu.scheduler().pending(), "CPU reference left probes pending", d);

    GiGpuSmallScene gpu;
    d.beginFrame(8, 8);
    const bool init = gpu.initialize(d, probes);
    d.endFrame();
    giRequire(init, "initialize GPU transport (kernel missing from the WGSL pack?)", d);
    d.beginFrame(8, 8);
    const bool staged = gpu.setGeometry(scene, 1) && gpu.setLights(lights) && gpu.setEnvironment(env);
    std::vector<GiProbeTicket> jobs;
    uint64_t fence = 0;
    bool submitted = staged;
    for (uint32_t i = 0; staged && i < probes; ++i) {
        jobs.push_back({i, 0, 0, cpu.scheduler().position(i)});
        if (jobs.size() == GiGpuSmallScene::kMaxJobs || i + 1 == probes) {
            submitted = submitted && gpu.dispatch(jobs, samples, trace).submitted;
            jobs.clear();
        }
    }
    fence = d.gpuSubmissionFence();
    d.endFrame();
    giRequire(staged, "upload geometry/lights/environment", d);
    giRequire(submitted, "dispatch", d);

    // Fence first (real GPU completion, nonblocking), then the asynchronous atlas read.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);   // software adapters compile slowly
    if (fence) {
        while (d.gpuCompletedFence() < fence && d.gpuHealthy() && std::chrono::steady_clock::now() < deadline) giPumpFrame(d);
        giRequire(d.gpuCompletedFence() >= fence, "GPU fence never completed", d);
    }
    gfx::TextureReadbackResult atlas;
    bool arrived = false;
    d.beginFrame(8, 8);
    const bool queued = d.readTextureAsync(gpu.atlas().texture(), {}, [&](gfx::TextureReadbackResult r) { atlas = std::move(r); arrived = true; });
    d.endFrame();
    giRequire(queued, "readTextureAsync of the probe atlas", d);
    while (!arrived && d.gpuHealthy() && std::chrono::steady_clock::now() < deadline) giPumpFrame(d);
    giRequire(arrived && atlas.success() && atlas.format == gfx::PixelFormat::RGBA16F &&
                  atlas.width == GiDynamicProbeTexture::kTextureWidth, "atlas readback", d);

    const auto* half = reinterpret_cast<const uint16_t*>(atlas.pixels.data());
    float peak = 0, worst = 0;
    uint32_t worstProbe = 0;
    size_t lit = 0;
    for (uint32_t i = 0; i < probes; ++i) {
        const auto& c = cpu.coefficient(i);
        for (int ch = 0; ch < 3; ++ch) {
            const float4 v = c.irradiance[size_t(ch)];
            peak = std::max({peak, std::abs(v.x), std::abs(v.y), std::abs(v.z), std::abs(v.w)});
        }
        if (c.irradiance[0].x > 0 || c.irradiance[1].x > 0 || c.irradiance[2].x > 0) ++lit;
    }
    giRequire(peak > 0 && lit * 2 > probes, "CPU reference produced no bounce (scene setup)", d);
    for (uint32_t i = 0; i < probes; ++i) {
        const auto& c = cpu.coefficient(i);
        for (int ch = 0; ch < 3; ++ch) {
            const size_t texel = size_t(i) * 3 + size_t(ch);
            const size_t x = texel % size_t(atlas.width), y = texel / size_t(atlas.width);
            const uint16_t* p = half + (y * size_t(atlas.width) + x) * 4;
            const float4 want = c.irradiance[size_t(ch)];
            const float got[4] = {bake::halfToFloat(p[0]), bake::halfToFloat(p[1]), bake::halfToFloat(p[2]), bake::halfToFloat(p[3])};
            const float ref[4] = {want.x, want.y, want.z, want.w};
            for (int k = 0; k < 4; ++k) {
                const float err = std::abs(got[k] - ref[k]);
                if (err > worst) { worst = err; worstProbe = i; }
            }
        }
    }
    const float relative = worst / peak;
    std::cout << "gi GPU twin: " << probes << " probes, " << samples << " samples, " << scene.triangleCount()
              << " triangles, 2 lights + sun + sky, peak " << peak << ", max error " << worst << " (" << relative * 100
              << "% of peak, probe " << worstProbe << ")\n";
    // Half precision (11-bit mantissa) plus float order differences between the CPU and the GPU kernel.
    giRequire(relative <= 4e-3f, "GPU GI differs from the CPU reference by " + std::to_string(relative * 100) + "% of peak", d);
    d.beginFrame(8, 8);
    gpu.shutdown();
    d.endFrame();
    for (int i = 0; i < 4; ++i) giPumpFrame(d);
    gpu.collectRetirements();
}
} // namespace aiverse::computegpu::test
