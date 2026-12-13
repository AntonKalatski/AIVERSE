// GPU twin parity for splat projection + depth sort (stage G2): the shared kernel in
// engine/render/splat/GpuSplatProject.h against the CPU reference SplatProject.h on one device.
// Run by splat_gpu_vulkan / splat_gpu_gles / splat_gpu_metal.
#pragma once
#include "engine/render/splat/GpuSplatProject.h"
#include "engine/render/splat/SplatRenderer.h"
#include "engine/render/CameraPng.h"
#include "engine/render/Math3D.h"

#include <cstdlib>
#include <filesystem>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace aiverse::render::splat::test {

inline void require(bool ok, const std::string& why, const gfx::Device& d) {
    if (!ok) throw std::runtime_error(why + ": " + d.lastError());
}

// Deterministic synthetic cloud: anisotropic splats in a 20 m box around the origin, SH degree 3,
// with groups behind the camera, off screen and below the alpha threshold.
inline SplatCloud makeCloud(uint32_t n) {
    SplatCloud c;
    c.resize(n, 3);
    c.antialiased = true;
    uint64_t s = 0x9e3779b97f4a7c15ull ^ n;
    auto rnd = [&s] { s = s * 6364136223846793005ull + 1442695040888963407ull; return float(uint32_t(s >> 40)) / float(1u << 24); };
    for (uint32_t i = 0; i < n; ++i) {
        for (int k = 0; k < 3; ++k) {
            c.position[size_t(i) * 3 + size_t(k)] = (rnd() - 0.5f) * 20.0f;
            c.scale[size_t(i) * 3 + size_t(k)] = 0.004f + 0.25f * rnd() * rnd();
            c.shDc[size_t(i) * 3 + size_t(k)] = (rnd() - 0.5f) * 3.0f;
        }
        float q[4] = {rnd() - 0.5f, rnd() - 0.5f, rnd() - 0.5f, rnd() - 0.5f};
        const float qn = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]) + 1e-6f;
        for (int k = 0; k < 4; ++k) c.rotation[size_t(i) * 4 + size_t(k)] = q[k] / qn;
        c.opacity[i] = i % 97 == 0 ? 0.002f : rnd();
        for (size_t j = 0; j < c.restPerSplat(); ++j) c.shRest[size_t(i) * c.restPerSplat() + j] = (rnd() - 0.5f) * 0.6f;
    }
    canonicaliseRotations(c);
    return c;
}

struct ParityStats {
    uint32_t visibleCpu = 0, visibleGpu = 0, visibilityMismatch = 0, keyOffByOne = 0, colourOffByOne = 0, radiusUp = 0;
    double maxCentre = 0, maxConic = 0, maxDepth = 0;
};

inline ParityStats compare(const SplatCpuProjection& cpu, const std::vector<SplatProjected>& gpu,
                           const std::vector<SplatSortKey>& gpuSorted, uint32_t n, const gfx::Device& d) {
    ParityStats st;
    std::vector<uint32_t> cpuKey(n);
    for (const auto& k : cpu.order) cpuKey[k.index] = k.key;
    // GPU order: a permutation, keys non-decreasing, equal keys by ascending index (stable).
    std::vector<uint8_t> seen(n, 0);
    for (uint32_t r = 0; r < n; ++r) {
        const SplatSortKey& k = gpuSorted[r];
        require(k.index < n && !seen[k.index], "GPU sort output is a permutation", d);
        seen[k.index] = 1;
        if (r) {
            const SplatSortKey& p = gpuSorted[r - 1];
            require(p.key < k.key || (p.key == k.key && p.index < k.index), "GPU sort is stable and ordered", d);
        }
        const uint32_t ck = cpuKey[k.index];
        const bool cv = ck != kSplatCulledKey, gv = k.key != kSplatCulledKey;
        st.visibleCpu += cv; st.visibleGpu += gv;
        if (cv != gv) { ++st.visibilityMismatch; continue; }
        if (!cv) continue;
        const uint32_t dk = ck > k.key ? ck - k.key : k.key - ck;
        require(dk <= 1, "depth key within one step", d);
        st.keyOffByOne += dk;
        const SplatProjected& a = cpu.projected[k.index];
        const SplatProjected& b = gpu[k.index];
        auto rel = [](float x, float y, float floor) { return double(std::fabs(x - y)) / std::max(double(floor), double(std::fabs(x))); };
        st.maxCentre = std::max({st.maxCentre, rel(a.a[0], b.a[0], 1.0f), rel(a.a[1], b.a[1], 1.0f)});
        const float conicScale = std::max({std::fabs(a.a[2]), std::fabs(a.b[0]), 1e-6f});
        st.maxConic = std::max({st.maxConic, rel(a.a[2], b.a[2], conicScale), rel(a.a[3], b.a[3], conicScale), rel(a.b[0], b.b[0], conicScale)});
        st.maxDepth = std::max(st.maxDepth, rel(a.b[1], b.b[1], 1.0f));
        if (a.b[2] != b.b[2]) {
            require(std::fabs(a.b[2] - b.b[2]) <= 1.0f, "radius within one pixel", d);
            ++st.radiusUp;
        }
        uint32_t ca, cb;
        std::memcpy(&ca, &a.b[3], 4); std::memcpy(&cb, &b.b[3], 4);
        for (int ch = 0; ch < 4; ++ch) {
            const int x = int((ca >> (8 * ch)) & 255u), y = int((cb >> (8 * ch)) & 255u);
            require(std::abs(x - y) <= 1, "colour byte within one", d);
            st.colourOffByOne += x != y;
        }
    }
    return st;
}

inline void runCase(gfx::Device& d, GpuSplatProject& gpu, uint32_t n, int view) {
    const SplatCloud cloud = makeCloud(n);
    const auto records = packSplatRecords(cloud);
    const auto sh = packSplatSh(cloud);
    // Camera inside the box for view 0 (splats behind and around), outside looking in for view 1;
    // the entity transform rotates and scales the cloud.
    const float3 eye = view == 0 ? float3{1.0f, 2.0f, 3.0f} : float3{0.0f, 6.0f, 28.0f};
    const mat4 camera = mat4::lookAt(eye, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f});
    const mat4 model = mat4::translate({0.5f, -0.25f, 0.0f}) * mat4::rotateY(0.6f) * mat4::scale({1.5f, 1.5f, 1.5f});
    const mat4 mv = camera * model;
    // Camera position in object space: inverse of the similarity transform.
    float3 local = eye - float3{0.5f, -0.25f, 0.0f};
    local = mat4::rotateY(-0.6f).transformPoint(local);
    const float camObj[3] = {local.x / 1.5f, local.y / 1.5f, local.z / 1.5f};
    const float width = 1280.0f, height = 720.0f, fy = 0.5f * height / std::tan(0.5f * 1.0f), fx = fy;
    const SplatViewParams p = makeSplatViewParams(mv.m, camObj, fx, fy, width, height, 0.2f, cloud);

    SplatCpuProjection cpu;
    projectAndSortSplatsCpu(records, sh, p, cpu);

    auto allocate = [&](size_t bytes, const void* data = nullptr) {
        gfx::BufferDesc bd{};
        bd.type = gfx::BufferType::Storage; bd.size = bytes; bd.data = data;
        const auto h = d.createBuffer(bd);
        require(h.valid(), "allocate splat buffer", d);
        return h;
    };
    GpuSplatBuffers b;
    b.records = allocate(records.size() * sizeof(SplatGpuRecord), records.data());
    b.sh = allocate(sh.size() * sizeof(float), sh.data());
    b.projected = allocate(size_t(n) * sizeof(SplatProjected));
    b.keysA = allocate(size_t(n) * sizeof(SplatSortKey));
    b.keysB = allocate(size_t(n) * sizeof(SplatSortKey));
    b.radixScratch = allocate(spatial::gpuRadixScratchBytes(n));
    const gfx::BufferHandle gathered = allocate(size_t(n) * sizeof(SplatProjected));
    d.beginFrame(8, 8);
    gfx::BufferHandle sorted{};
    require(gpu.projectAndSort(d, b, p, sorted), "encode splat projection + sort", d);
    require(gpu.gather(d, b.projected, sorted, gathered, n), "encode splat draw-order gather", d);
    d.endFrame();
    require(d.waitForSubmittedGpuWork() && d.gpuHealthy(), "splat GPU completion", d);
    std::vector<SplatProjected> projected(n);
    std::vector<SplatSortKey> order(n);
    require(d.readBuffer(b.projected, projected.data(), projected.size() * sizeof(SplatProjected)), "projected readback", d);
    require(d.readBuffer(sorted, order.data(), order.size() * sizeof(SplatSortKey)), "keys readback", d);
    std::vector<SplatProjected> gpuGathered(n);
    require(d.readBuffer(gathered, gpuGathered.data(), gpuGathered.size() * sizeof(SplatProjected)), "gather readback", d);
    for (auto h : {b.records, b.sh, b.projected, b.keysA, b.keysB, b.radixScratch, gathered}) d.destroyBuffer(h);
    // The gather is a permutation: bit-exact against the CPU gather of the GPU's own outputs.
    std::vector<SplatProjected> cpuGathered;
    gatherSplatsCpu(projected, order, cpuGathered);
    require(std::memcmp(cpuGathered.data(), gpuGathered.data(), size_t(n) * sizeof(SplatProjected)) == 0,
            "GPU gather equals the CPU gather bit for bit", d);

    const ParityStats st = compare(cpu, projected, order, n, d);
    char line[400];
    std::snprintf(line, sizeof line,
                  "splat parity n=%u view=%d: visible cpu=%u gpu=%u mismatch=%u keys+-1=%u colour+-1=%u radius+1=%u "
                  "max rel centre=%.2e conic=%.2e depth=%.2e",
                  n, view, st.visibleCpu, st.visibleGpu, st.visibilityMismatch, st.keyOffByOne, st.colourOffByOne,
                  st.radiusUp, st.maxCentre, st.maxConic, st.maxDepth);
    std::cout << line << '\n';
    require(n < 100 || st.visibleCpu > n / 20, "a meaningful share of splats is visible", d);
    require(st.visibilityMismatch * 1000u <= n, "visibility differs for at most 0.1% of splats", d);
    require(st.keyOffByOne * 1000u <= n, "keys differ by one step for at most 0.1% of splats", d);
    require(st.colourOffByOne * 100u <= n, "colour bytes differ by one for at most 1% of splats", d);
    require(st.maxCentre <= 1e-4 && st.maxDepth <= 1e-5 && st.maxConic <= 1e-3, "projection within tolerance", d);
}

// ---- Stage G3: rendered pixels ------------------------------------------------------------------
// A scan-like cloud: a coloured sphere shell of flattened splats over a flat ground disc, SH degree 1.
inline SplatCloud makeScanCloud() {
    const uint32_t shell = 20000, ground = 12000, n = shell + ground;
    SplatCloud c;
    c.resize(n, 1);
    c.antialiased = true;
    uint64_t s = 0x2545f4914f6cdd1dull;
    auto rnd = [&s] { s = s * 6364136223846793005ull + 1442695040888963407ull; return float(uint32_t(s >> 40)) / float(1u << 24); };
    auto put = [&](uint32_t i, float3 pos, float3 scale, float3 colour, float opacity) {
        c.position[size_t(i) * 3 + 0] = pos.x; c.position[size_t(i) * 3 + 1] = pos.y; c.position[size_t(i) * 3 + 2] = pos.z;
        c.scale[size_t(i) * 3 + 0] = scale.x; c.scale[size_t(i) * 3 + 1] = scale.y; c.scale[size_t(i) * 3 + 2] = scale.z;
        const float col[3] = {colour.x, colour.y, colour.z};
        for (int k = 0; k < 3; ++k) c.shDc[size_t(i) * 3 + size_t(k)] = (col[k] - 0.5f) / kShC0;
        c.opacity[i] = opacity;
        for (int j = 0; j < 9; ++j) c.shRest[size_t(i) * 9 + size_t(j)] = (rnd() - 0.5f) * 0.15f;
    };
    for (uint32_t i = 0; i < shell; ++i) {
        const float z = rnd() * 2.0f - 1.0f, a = rnd() * 6.2831853f, r = std::sqrt(std::max(0.0f, 1.0f - z * z));
        const float3 dir{r * std::cos(a), z, r * std::sin(a)};
        const float3 colour{0.5f + 0.45f * dir.x, 0.5f + 0.45f * dir.y, 0.5f + 0.45f * dir.z};
        const float sz = 0.03f + 0.04f * rnd();
        put(i, float3{0.0f, 1.3f, 0.0f} + dir * 1.2f, {sz, sz, sz * 0.3f}, colour, 0.55f + 0.45f * rnd());
        float q[4] = {rnd() - 0.5f, rnd() - 0.5f, rnd() - 0.5f, rnd() - 0.5f};
        const float qn = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]) + 1e-6f;
        for (int k = 0; k < 4; ++k) c.rotation[size_t(i) * 4 + size_t(k)] = q[k] / qn;
    }
    for (uint32_t i = shell; i < n; ++i) {
        const float rr = 4.0f * std::sqrt(rnd()), a = rnd() * 6.2831853f;
        const float x = rr * std::cos(a), z = rr * std::sin(a);
        const bool dark = (int(std::floor(x)) + int(std::floor(z))) & 1;
        const float g = dark ? 0.25f : 0.8f;
        put(i, {x, 0.0f, z}, {0.09f, 0.006f, 0.09f}, {g, g * 0.95f, g * 0.85f}, 0.9f);
        c.rotation[size_t(i) * 4 + 0] = 0; c.rotation[size_t(i) * 4 + 1] = 0; c.rotation[size_t(i) * 4 + 2] = 0;
        c.rotation[size_t(i) * 4 + 3] = 1;
    }
    canonicaliseRotations(c);
    return c;
}

struct ImageStats { double psnr = 0; uint32_t over8 = 0, over32 = 0; int maxDiff = 0; uint32_t covered = 0; };

inline ImageStats compareImage(const std::vector<uint8_t>& topDown, const std::vector<float>& refBottomUp, int w, int h) {
    ImageStats st;
    double se = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint8_t* g = &topDown[(size_t(h - 1 - y) * size_t(w) + size_t(x)) * 4u];
            const float* r = &refBottomUp[(size_t(y) * size_t(w) + size_t(x)) * 4u];
            int worst = 0;
            for (int k = 0; k < 4; ++k) {
                const int ref = int(std::floor(std::clamp(r[k], 0.0f, 1.0f) * 255.0f + 0.5f));
                const int diff = std::abs(ref - int(g[k]));
                worst = std::max(worst, diff);
                if (k < 3) se += double(diff) * double(diff);
            }
            st.covered += r[3] > 0.02f;
            st.maxDiff = std::max(st.maxDiff, worst);
            st.over8 += worst > 8;
            st.over32 += worst > 32;
        }
    const double mse = se / (double(w) * double(h) * 3.0);
    st.psnr = mse > 0 ? 10.0 * std::log10(255.0 * 255.0 / mse) : 99.0;
    return st;
}

inline std::vector<uint8_t> renderFrame(gfx::Device& d, SplatRenderer& sr, SplatDrawInstance& inst, const SplatDrawView& v,
                                        const mat4& model, gfx::TextureHandle colour, gfx::TextureHandle depth,
                                        float clearDepth, bool& usedGpu) {
    d.beginFrame(v.width, v.height);
    require(sr.prepare(inst, v, model), "prepare splat draw: " + sr.lastError(), d);
    usedGpu = inst.lastFrameUsedGpu;
    gfx::PassDesc pass{};
    pass.colorTarget = colour; pass.depthTarget = depth;
    pass.clearColor[0] = pass.clearColor[1] = pass.clearColor[2] = pass.clearColor[3] = 0.0f;
    pass.clearDepth = clearDepth;
    d.beginPass(pass);
    require(sr.draw(inst), "draw splats", d);
    d.endPass();
    std::vector<uint8_t> pixels;
    bool done = false;
    require(d.readTextureAsync(colour, gfx::TextureReadbackDesc{}, [&](gfx::TextureReadbackResult r) {
                pixels = std::move(r.pixels); done = true; }),
            "request colour readback", d);
    d.endFrame();
    for (int i = 0; i < 8 && !done; ++i) {
        require(d.waitForSubmittedGpuWork(), "GPU completion", d);
        d.beginFrame(8, 8);
        d.endFrame();
    }
    require(done && pixels.size() == size_t(v.width) * size_t(v.height) * 4u, "colour readback delivered", d);
    return pixels;
}

inline void writeCapture(const char* dir, const std::string& name, const std::vector<uint8_t>& premul, int w, int h) {
    if (!dir) return;
    std::filesystem::create_directories(dir);
    std::vector<uint8_t> over(premul.size());
    for (size_t i = 0; i < premul.size(); i += 4) {   // composite over a dark studio grey
        const float a = float(premul[i + 3]) / 255.0f;
        for (int k = 0; k < 3; ++k) over[i + size_t(k)] = uint8_t(std::min(255.0f, float(premul[i + size_t(k)]) + 38.0f * (1.0f - a) + 0.5f));
        over[i + 3] = 255;
    }
    cameraWritePngRgba8(std::string(dir) + "/" + name + ".png", w, h, over);
}

inline void runRender(gfx::Device& d) {
    constexpr int W = 480, H = 320;
    SplatRenderer sr;
    if (!sr.init(d)) { std::cout << "SKIP splat draw: " << sr.lastError() << '\n'; return; }
    const SplatCloud cloud = makeScanCloud();
    SplatDrawInstance inst;
    require(sr.upload(inst, cloud, true), "upload splat cloud: " + sr.lastError(), d);
    gfx::TextureDesc cd{};
    cd.width = W; cd.height = H; cd.renderTarget = true; cd.filter = gfx::Filter::Nearest; cd.label = "splat test colour";
    gfx::TextureDesc dd = cd;
    dd.format = gfx::PixelFormat::Depth; dd.label = "splat test depth";
    const gfx::TextureHandle colour = d.createTexture(cd), depth = d.createTexture(dd);
    require(colour.valid() && depth.valid(), "render targets", d);

    Camera3D cam;
    cam.target = {0.0f, 1.0f, 0.0f};
    cam.fovY = 0.9f; cam.zNear = 0.1f; cam.zFar = 100.0f;
    cam.distance = 6.5f; cam.yaw = 0.7f; cam.pitch = 0.35f;
    SplatDrawView v;
    v.width = W; v.height = H;
    v.view = cam.view();
    const bool zeroToOne = d.info().clipDepthZeroToOne;
    v.proj = cam.proj(float(W) / float(H), zeroToOne);
    v.eye = cam.eye();
    v.nearCull = cam.zNear;
    const mat4 model = mat4::rotateY(0.3f);
    const char* captureDir = std::getenv("AIVERSE_SPLAT_CAPTURE");

    // Reference: CPU projection + gather + CPU rasterizer of the same view.
    const float fx = v.proj.m[0] * 0.5f * float(W), fy = v.proj.m[5] * 0.5f * float(H);
    const mat4 mv = v.view * model;
    const float3 co = model.inverse().transformPoint(v.eye);
    const float cam3[3] = {co.x, co.y, co.z};
    const SplatViewParams p = makeSplatViewParams(mv.m, cam3, fx, fy, float(W), float(H), v.nearCull, cloud);
    SplatCpuProjection cpu;
    projectAndSortSplatsCpu(packSplatRecords(cloud), packSplatSh(cloud), p, cpu);
    std::vector<SplatProjected> gathered;
    gatherSplatsCpu(cpu.projected, cpu.order, gathered);

    // Occlusion: clear depth to a plane at view depth D; splat fragments carry their centre depth.
    const float D = 6.5f;
    const float4 clipD = v.proj * float4{0.0f, 0.0f, -D, 1.0f};
    const float depthD = zeroToOne ? clipD.z / clipD.w : 0.5f * clipD.z / clipD.w + 0.5f;
    std::vector<SplatProjected> nearOnly = gathered;
    for (uint32_t r = 0; r < cloud.count; ++r) if (nearOnly[r].b[1] > D) nearOnly[r].b[2] = 0.0f;

    struct Case { const char* name; bool forceCpu; bool occluded; };
    for (const Case& c : {Case{"gpu", false, false}, Case{"cpu", true, false}, Case{"gpu-occluded", false, true}}) {
        sr.forceCpuPath(c.forceCpu);
        std::vector<float> ref;
        rasterizeSplatsCpu(c.occluded ? nearOnly : gathered, cloud.count, W, H, ref);
        bool usedGpu = false;
        const auto img = renderFrame(d, sr, inst, v, model, colour, depth, c.occluded ? depthD : 1.0f, usedGpu);
        if (!c.forceCpu && sr.gpuCompute()) require(usedGpu, "GPU path used when compute is available", d);
        const ImageStats st = compareImage(img, ref, W, H);
        char line[300];
        std::snprintf(line, sizeof line,
                      "splat render %s (%s path): covered=%u px, PSNR=%.2f dB, max diff=%d, >8: %u px, >32: %u px",
                      c.name, usedGpu ? "GPU" : "CPU", st.covered, st.psnr, st.maxDiff, st.over8, st.over32);
        std::cout << line << '\n';
        writeCapture(captureDir, std::string("splat-") + c.name, img, W, H);
        require(st.covered > uint32_t(W * H / 8), "the scan covers a meaningful part of the frame", d);
        require(st.psnr >= 40.0, "rendered splats match the CPU reference (PSNR >= 40 dB)", d);
        require(st.over32 * 1000u <= uint32_t(W * H), "at most 0.1% of pixels differ by more than 32", d);
    }
    sr.forceCpuPath(false);
    sr.release(inst);
    d.destroyTexture(colour); d.destroyTexture(depth);
    sr.shutdown();
    std::cout << "splat render PASS\n";
}

inline int run(gfx::Device& d) {
    try {
        GpuSplatProject gpu;
        if (!GpuSplatProject::supported(d)) { std::cout << "SKIP splat GPU projection unsupported\n"; return 77; }
        require(gpu.initialize(d), "compile splat projection kernels", d);
        for (uint32_t n : {1u, 257u, 70001u})
            for (int view : {0, 1}) runCase(d, gpu, n, view);
        gpu.shutdown(d);
        runRender(d);
        std::cout << "splat GPU projection + sort parity PASS\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}

} // namespace aiverse::render::splat::test
