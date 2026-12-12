// GPU twin parity for splat projection + depth sort (stage G2): the shared kernel in
// engine/render/splat/GpuSplatProject.h against the CPU reference SplatProject.h on one device.
// Run by splat_gpu_vulkan / splat_gpu_gles / splat_gpu_metal.
#pragma once
#include "engine/render/splat/GpuSplatProject.h"
#include "engine/render/Math3D.h"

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
    d.beginFrame(8, 8);
    gfx::BufferHandle sorted{};
    require(gpu.projectAndSort(d, b, p, sorted), "encode splat projection + sort", d);
    d.endFrame();
    require(d.waitForSubmittedGpuWork() && d.gpuHealthy(), "splat GPU completion", d);
    std::vector<SplatProjected> projected(n);
    std::vector<SplatSortKey> order(n);
    require(d.readBuffer(b.projected, projected.data(), projected.size() * sizeof(SplatProjected)), "projected readback", d);
    require(d.readBuffer(sorted, order.data(), order.size() * sizeof(SplatSortKey)), "keys readback", d);
    for (auto h : {b.records, b.sh, b.projected, b.keysA, b.keysB, b.radixScratch}) d.destroyBuffer(h);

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

inline int run(gfx::Device& d) {
    try {
        GpuSplatProject gpu;
        if (!GpuSplatProject::supported(d)) { std::cout << "SKIP splat GPU projection unsupported\n"; return 77; }
        require(gpu.initialize(d), "compile splat projection kernels", d);
        for (uint32_t n : {1u, 257u, 70001u})
            for (int view : {0, 1}) runCase(d, gpu, n, view);
        gpu.shutdown(d);
        std::cout << "splat GPU projection + sort parity PASS\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}

} // namespace aiverse::render::splat::test
