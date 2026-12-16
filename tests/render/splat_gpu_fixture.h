// GPU twin parity for splat projection + depth sort (stage G2): the shared kernel in
// engine/render/splat/GpuSplatProject.h against the CPU reference SplatProject.h on one device.
// Run by splat_gpu_vulkan / splat_gpu_gles / splat_gpu_metal.
#pragma once
#include "engine/render/splat/GpuSplatProject.h"
#include "engine/render/splat/SplatRenderer.h"
#include "engine/render/splat/SplatAspl.h"
#include "engine/render/splat/GpuSplatProxy.h"
#include "engine/render/splat/GpuSplatLight.h"
#include "engine/render/CameraPng.h"
#include "engine/render/Math3D.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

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

// lod < 0: plain record layout; lod >= 0: chunked layout (G4) with that LOD bias (0 = chunk culling only).
inline void runCase(gfx::Device& d, GpuSplatProject& gpu, uint32_t n, int view, float lod = -1.0f) {
    const SplatCloud cloud = makeCloud(n);
    const SplatChunkOrder chunkOrder = buildSplatChunkOrder(cloud);
    const auto records = lod < 0 ? packSplatRecords(cloud) : packSplatRecordsChunked(cloud, chunkOrder);
    const auto sh = lod < 0 ? packSplatSh(cloud) : packSplatShChunked(cloud, chunkOrder);
    // Camera inside the box for view 0 (splats behind and around), outside looking in for view 1;
    // the entity transform rotates and scales the cloud.
    // Views: 0 inside the cloud, 1 outside looking in, 2 inside looking sideways (chunks behind and beside
    // the camera are culled), 3 far away (chunks are a few pixels: LOD applies).
    const float3 eyes[4] = {{1.0f, 2.0f, 3.0f}, {0.0f, 6.0f, 28.0f}, {2.0f, 3.0f, -1.0f}, {0.0f, 40.0f, 260.0f}};
    const float3 targets[4] = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {20.0f, 2.0f, -1.0f}, {0.0f, 0.0f, 0.0f}};
    const float3 eye = eyes[view];
    const mat4 camera = mat4::lookAt(eye, targets[view], {0.0f, 1.0f, 0.0f});
    const mat4 model = mat4::translate({0.5f, -0.25f, 0.0f}) * mat4::rotateY(0.6f) * mat4::scale({1.5f, 1.5f, 1.5f});
    const mat4 mv = camera * model;
    // Camera position in object space: inverse of the similarity transform.
    float3 local = eye - float3{0.5f, -0.25f, 0.0f};
    local = mat4::rotateY(-0.6f).transformPoint(local);
    const float camObj[3] = {local.x / 1.5f, local.y / 1.5f, local.z / 1.5f};
    const float width = 1280.0f, height = 720.0f, fy = 0.5f * height / std::tan(0.5f * 1.0f), fx = fy;
    SplatViewParams p = makeSplatViewParams(mv.m, camObj, fx, fy, width, height, 0.2f, cloud);
    if (lod >= 0) setSplatChunked(p, lod);

    SplatCpuProjection cpu;
    projectAndSortSplatsCpu(records, sh, p, cpu);
    uint32_t plainVisible = cpu.visible;
    if (lod >= 0) {   // what the plain layout keeps: chunk culling keeps all of it, LOD a subset
        SplatViewParams plain = makeSplatViewParams(mv.m, camObj, fx, fy, width, height, 0.2f, cloud);
        SplatCpuProjection ref;
        projectAndSortSplatsCpu(packSplatRecords(cloud), packSplatSh(cloud), plain, ref);
        plainVisible = ref.visible;
        if (lod == 0.0f) require(cpu.visible == plainVisible, "chunk culling keeps every visible splat", d);
        else require(cpu.visible <= plainVisible, "LOD only removes splats", d);
        if (view == 3 && lod > 0.0f && n > 10000) require(cpu.visible < plainVisible, "far view: LOD drops splats", d);
    }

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
                  "splat parity n=%u view=%d lod=%.1f (plain visible %u): visible cpu=%u gpu=%u mismatch=%u keys+-1=%u colour+-1=%u radius+1=%u "
                  "max rel centre=%.2e conic=%.2e depth=%.2e",
                  n, view, double(lod), plainVisible, st.visibleCpu, st.visibleGpu, st.visibilityMismatch, st.keyOffByOne, st.colourOffByOne,
                  st.radiusUp, st.maxCentre, st.maxConic, st.maxDepth);
    std::cout << line << '\n';
    require(n < 100 || view == 3 || st.visibleCpu > n / 20, "a meaningful share of splats is visible", d);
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

// CPU reference only: image with LOD at `bias` against every splat of the visible chunks.
inline void lodReport(const gfx::Device& d, const SplatCloud& cloud, const SplatDrawView& v, const mat4& model, float bias,
                      const char* label) {
    const int W = v.width, H = v.height;
    const float fx = v.proj.m[0] * 0.5f * float(W), fy = v.proj.m[5] * 0.5f * float(H);
    const mat4 mv = v.view * model;
    const float3 co = model.inverse().transformPoint(v.eye);
    const float cam3[3] = {co.x, co.y, co.z};
    const SplatChunkOrder order = buildSplatChunkOrder(cloud);
    const auto rec = packSplatRecordsChunked(cloud, order);
    const auto sh = packSplatShChunked(cloud, order);
    SplatViewParams pl = makeSplatViewParams(mv.m, cam3, fx, fy, float(W), float(H), v.nearCull, cloud), pf = pl;
    setSplatChunked(pl, bias);
    setSplatChunked(pf, 0.0f);
    SplatCpuProjection lod, full;
    projectAndSortSplatsCpu(rec, sh, pl, lod);
    projectAndSortSplatsCpu(rec, sh, pf, full);
    std::vector<SplatProjected> gl, gf;
    gatherSplatsCpu(lod.projected, lod.order, gl);
    gatherSplatsCpu(full.projected, full.order, gf);
    std::vector<float> lodImg, fullImg;
    rasterizeSplatsCpu(gl, cloud.count, W, H, lodImg);
    rasterizeSplatsCpu(gf, cloud.count, W, H, fullImg);
    std::vector<uint8_t> fullBytes(fullImg.size());
    for (int y = 0; y < H; ++y)   // compareImage takes the GPU-side image top-down
        for (size_t k = 0; k < size_t(W) * 4u; ++k)
            fullBytes[size_t(H - 1 - y) * size_t(W) * 4u + k] =
                uint8_t(std::floor(std::clamp(fullImg[size_t(y) * size_t(W) * 4u + k], 0.0f, 1.0f) * 255.0f + 0.5f));
    const ImageStats st = compareImage(fullBytes, lodImg, W, H);
    char line[240];
    std::snprintf(line, sizeof line, "splat LOD %s, bias %.2f: draws %u of %u splats, PSNR vs all splats %.2f dB", label,
                  double(bias), lod.visible, full.visible, st.psnr);
    std::cout << line << '\n';
    require(lod.visible <= full.visible, "LOD never adds splats", d);
    require(st.psnr >= 35.0, "LOD at the default bias stays close to the full cloud (PSNR >= 35 dB)", d);
}


// Solid blue full-screen quad at a fixed NDC depth, drawn after the splats: shows where the splats wrote depth.
struct ProbeQuad {
    gfx::ShaderHandle shader{};
    gfx::PipelineHandle pipeline{};
    gfx::BufferHandle vb{}, ib{};
    bool init(gfx::Device& d) {
        gfx::ShaderDesc sd{};
        sd.glslVertex = "layout(location=0) in vec2 a_corner;\nlayout(std140) uniform U0 { highp vec4 u_z; };\n"
                        "void main(){gl_Position=vec4(a_corner,u_z.x,1.0);}\n";
        sd.glslFragment = "precision highp float;\nout vec4 o_color;\nvoid main(){o_color=vec4(0.0,0.0,1.0,1.0);}\n";
        sd.msl = AIVERSE_MSL_SOURCE(R"MSL(
#include <metal_stdlib>
using namespace metal;
struct U0 { float4 z; };
struct VIn { float2 corner [[attribute(0)]]; };
struct VOut { float4 position [[position]]; };
vertex VOut vs_main(VIn in [[stage_in]], constant U0& u [[buffer(1)]]) { VOut o; o.position=float4(in.corner,u.z.x,1.0f); return o; }
fragment float4 fs_main(VOut in [[stage_in]]) { return float4(0.0f,0.0f,1.0f,1.0f); }
)MSL");
        sd.uniformSlots = 1;
        sd.label = "splat test probe";
        shader = d.createShader(sd);
        const float corners[] = {-1, -1, 1, -1, 1, 1, -1, 1};
        const uint16_t indices[] = {0, 1, 2, 0, 2, 3};
        vb = d.createBuffer({gfx::BufferType::Vertex, gfx::Usage::Immutable, sizeof corners, corners, "probe quad"});
        ib = d.createBuffer({gfx::BufferType::Index, gfx::Usage::Immutable, sizeof indices, indices, "probe indices"});
        if (!shader.valid()) return false;
        gfx::PipelineDesc pd{};
        pd.shader = shader;
        pd.attrs[0] = {0, gfx::VertexFormat::Float2, 0};
        pd.attrCount = 1;
        pd.stride = sizeof(float) * 2;
        pd.indexType = gfx::IndexType::UInt16;
        pd.cull = gfx::CullMode::None;
        pd.depthTest = true;
        pd.depthWrite = false;
        pd.label = "splat test probe";
        pipeline = d.createPipeline(pd);
        return pipeline.valid() && vb.valid() && ib.valid();
    }
    void draw(gfx::Device& d, float ndcZ) {
        const float u[4] = {ndcZ, 0, 0, 0};
        d.setPipeline(pipeline); d.setVertexBuffer(vb); d.setIndexBuffer(ib);
        d.setUniforms(0, u, sizeof u);
        d.drawIndexed(6, 0, 0, 1);
    }
    void release(gfx::Device& d) {
        if (pipeline.valid()) d.destroyPipeline(pipeline);
        if (shader.valid()) d.destroyShader(shader);
        if (vb.valid()) d.destroyBuffer(vb);
        if (ib.valid()) d.destroyBuffer(ib);
    }
};

inline std::vector<uint8_t> renderFrame(gfx::Device& d, SplatRenderer& sr, SplatDrawInstance& inst, const SplatDrawView& v,
                                        const mat4& model, gfx::TextureHandle colour, gfx::TextureHandle depth,
                                        float clearDepth, bool& usedGpu, ProbeQuad* probe = nullptr, float probeZ = 0.0f) {
    d.beginFrame(v.width, v.height);
    require(sr.prepare(inst, v, model), "prepare splat draw: " + sr.lastError(), d);
    usedGpu = inst.lastFrameUsedGpu;
    gfx::PassDesc pass{};
    pass.colorTarget = colour; pass.depthTarget = depth;
    pass.clearColor[0] = pass.clearColor[1] = pass.clearColor[2] = pass.clearColor[3] = 0.0f;
    pass.clearDepth = clearDepth;
    d.beginPass(pass);
    require(sr.draw(inst), "draw splats", d);
    if (probe) probe->draw(d, probeZ);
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
    // The renderer draws the chunked layout with its LOD bias; reference the same, and measure what LOD
    // costs against drawing every splat.
    SplatViewParams p = makeSplatViewParams(mv.m, cam3, fx, fy, float(W), float(H), v.nearCull, cloud);
    const SplatChunkOrder chunkOrder = buildSplatChunkOrder(cloud);
    const auto chunkedRecords = packSplatRecordsChunked(cloud, chunkOrder);
    const auto chunkedSh = packSplatShChunked(cloud, chunkOrder);
    setSplatChunked(p, sr.lodBias());
    SplatCpuProjection cpu;
    projectAndSortSplatsCpu(chunkedRecords, chunkedSh, p, cpu);
    std::vector<SplatProjected> gathered;
    gatherSplatsCpu(cpu.projected, cpu.order, gathered);
    lodReport(d, cloud, v, model, sr.lodBias(), "near");
    {   // the same cloud far away, where LOD drops splats
        Camera3D far = cam;
        far.distance = 40.0f;
        SplatDrawView fv = v;
        fv.view = far.view(); fv.eye = far.eye();
        lodReport(d, cloud, fv, model, sr.lodBias(), "far");
    }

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
    {   // The same scan through .aspl (quantised, chunk table from the file) against the original reference.
        std::vector<uint8_t> file;
        require(writeSplatAspl(cloud, file), "write .aspl", d);
        const SplatImportResult imported = importSplats("scan.aspl", file);
        require(imported.ok && !imported.chunks.empty(), "import .aspl: " + imported.error, d);
        SplatDrawInstance fromFile;
        require(sr.upload(fromFile, imported.cloud, false, &imported.chunks), "upload .aspl cloud", d);
        std::vector<float> ref;
        rasterizeSplatsCpu(gathered, cloud.count, W, H, ref);
        bool usedGpu = false;
        const auto img = renderFrame(d, sr, fromFile, v, model, colour, depth, 1.0f, usedGpu);
        const ImageStats st = compareImage(img, ref, W, H);
        char line[240];
        std::snprintf(line, sizeof line, "splat render aspl (%s path, %zu bytes): PSNR vs original %.2f dB, >32: %u px",
                      usedGpu ? "GPU" : "CPU", file.size(), st.psnr, st.over32);
        std::cout << line << '\n';
        writeCapture(captureDir, "splat-aspl", img, W, H);
        require(st.psnr >= 35.0, ".aspl scan renders close to the original (PSNR >= 35 dB)", d);
        sr.release(fromFile);
    }
    {   // Depth from alpha (G6): a blue quad at view depth D drawn after the scan shows only where no splat of
        // alpha >= cut lies in front of D; with the cut off the quad covers the whole frame.
        ProbeQuad probe;
        require(probe.init(d), "probe quad pipeline: " + d.lastError(), d);
        const float probeZ = zeroToOne ? depthD : 2.0f * depthD - 1.0f;
        std::vector<float> ref, alphaDepth;
        rasterizeSplatsCpu(gathered, cloud.count, W, H, ref);
        splatAlphaDepthCpu(gathered, cloud.count, W, H, sr.depthAlphaCut(), alphaDepth);
        uint32_t hidden = 0;
        for (size_t i = 0; i < alphaDepth.size(); ++i) {
            if (alphaDepth[i] < D) { ++hidden; continue; }
            ref[i * 4 + 0] = 0.0f; ref[i * 4 + 1] = 0.0f; ref[i * 4 + 2] = 1.0f; ref[i * 4 + 3] = 1.0f;
        }
        require(sr.writesDepth(), "depth-from-alpha pipeline exists", d);
        bool usedGpu = false;
        const auto img = renderFrame(d, sr, inst, v, model, colour, depth, 1.0f, usedGpu, &probe, probeZ);
        const ImageStats st = compareImage(img, ref, W, H);
        char line[300];
        std::snprintf(line, sizeof line, "splat depth from alpha (cut %.2f, %s path): scan in front of the probe at %u px, "
                      "PSNR=%.2f dB, >32: %u px", double(sr.depthAlphaCut()), usedGpu ? "GPU" : "CPU", hidden, st.psnr, st.over32);
        std::cout << line << '\n';
        writeCapture(captureDir, "splat-depth-alpha", img, W, H);
        require(hidden > uint32_t(W * H / 20), "dense splats hide the probe", d);
        require(st.psnr >= 30.0 && st.over32 * 200u <= uint32_t(W * H), "probe visibility matches the CPU depth reference", d);
        const float cut = sr.depthAlphaCut();
        sr.setDepthAlphaCut(0.0f);
        const auto off = renderFrame(d, sr, inst, v, model, colour, depth, 1.0f, usedGpu, &probe, probeZ);
        uint32_t blue = 0;
        for (size_t i = 0; i < off.size(); i += 4) blue += off[i] == 0 && off[i + 1] == 0 && off[i + 2] == 255;
        std::snprintf(line, sizeof line, "splat depth from alpha off: probe covers %u of %d px", blue, W * H);
        std::cout << line << '\n';
        require(blue == uint32_t(W * H), "without depth writes the probe covers every pixel", d);
        sr.setDepthAlphaCut(cut);
        probe.release(d);
    }
    sr.release(inst);
    d.destroyTexture(colour); d.destroyTexture(depth);
    sr.shutdown();
    std::cout << "splat render PASS\n";
}


// G8 optional garden workload. Keep timing separate from correctness gates.
// Wall time includes encoding, submission and a real GPU completion wait,
// excluding asset I/O, upload, readback and PNG output. This is not game FPS.
inline void runGarden(gfx::Device& d, const char* file) {
    std::ifstream input(file, std::ios::binary);
    require(bool(input), "open garden scan", d);
    const std::vector<uint8_t> bytes(std::istreambuf_iterator<char>(input), {});
    const auto scan = importSplats("garden.aspl", bytes);
    require(scan.ok && scan.format == SplatFormat::Aspl && scan.cloud.count == 40000, "load 40k garden", d);
    constexpr int width = 960, height = 540;
    SplatRenderer sr;
    require(sr.init(d), "initialize garden renderer", d);
    SplatDrawInstance instance;
    require(sr.upload(instance, scan.cloud, false, &scan.chunks), "upload garden scan", d);
    gfx::TextureDesc td{};
    td.width = width;
    td.height = height;
    td.renderTarget = true;
    td.filter = gfx::Filter::Nearest;
    const auto colour = d.createTexture(td);
    td.format = gfx::PixelFormat::Depth;
    const auto depth = d.createTexture(td);
    require(colour.valid() && depth.valid(), "garden render targets", d);
    Camera3D camera;
    camera.target = {0, 0.3f, 0};
    camera.fovY = 0.8f;
    camera.distance = 9.7f;
    camera.yaw = 0.7f;
    camera.pitch = 0.44f;
    camera.zNear = 0.1f;
    camera.zFar = 100.0f;
    SplatDrawView view;
    view.width = width;
    view.height = height;
    view.view = camera.view();
    view.proj = camera.proj(float(width) / height, d.info().clipDepthZeroToOne);
    view.eye = camera.eye();
    view.nearCull = camera.zNear;
    const auto model = mat4::identity();
    using Clock = std::chrono::steady_clock;
    constexpr int warmup = 10, samples = 60;
    std::vector<double> timings;
    timings.reserve(samples);
    for (int i = -warmup; i < samples; ++i) {
        const auto start = Clock::now();
        d.beginFrame(width, height);
        require(sr.prepare(instance, view, model), "prepare garden draw", d);
        require(instance.lastFrameUsedGpu, "garden GPU path", d);
        gfx::PassDesc pass{};
        pass.colorTarget = colour;
        pass.depthTarget = depth;
        pass.clearColor[0] = pass.clearColor[1] = pass.clearColor[2] = pass.clearColor[3] = 0;
        pass.clearDepth = 1;
        d.beginPass(pass);
        require(sr.draw(instance), "draw garden", d);
        d.endPass();
        d.endFrame();
        require(d.waitForSubmittedGpuWork(), "garden GPU completion", d);
        if (i >= 0) timings.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
    }
    std::sort(timings.begin(), timings.end());
    bool usedGpu = false;
    const auto pixels = renderFrame(d, sr, instance, view, model, colour, depth, 1, usedGpu);
    size_t covered = 0;
    for (size_t i = 3; i < pixels.size(); i += 4) covered += pixels[i] > 32;
    require(usedGpu && covered > size_t(width * height / 10), "garden GPU frame has content", d);
    writeCapture(std::getenv("AIVERSE_SPLAT_CAPTURE"), "splat-garden", pixels, width, height);
    std::cout << "splat garden GPU 40000 at 960x540, covered=" << covered << " warmup=" << warmup
              << " samples=" << samples << " submit+wait median_ms=" << 0.5 * (timings[(samples - 1) / 2] + timings[samples / 2])
              << " p95_ms=" << timings[(samples * 95 + 99) / 100 - 1] << '\n';
    sr.release(instance);
    d.destroyTexture(colour);
    d.destroyTexture(depth);
    sr.shutdown();
}

// ---- Stage G6: proxy surface twin -----------------------------------------------------------------
inline void runProxy(gfx::Device& d, const SplatCloud& cloud, const char* name, float cellSize) {
    GpuSplatProxy gpu;
    if (!GpuSplatProxy::supported(d)) { std::cout << "SKIP splat proxy: unsupported\n"; return; }
    require(gpu.initialize(d), "compile splat proxy kernel", d);
    SplatProxyParams pp;
    pp.cellSize = cellSize;
    SplatProxyGrid cpu, gg;
    SplatProxyUniforms u;
    require(makeSplatProxyGrid(cloud, pp, cpu, u), "proxy grid frame", d);
    gg = cpu;
    const auto src = packSplatProxySources(cloud);
    buildSplatProxyCpu(src, u, cpu);
    const size_t cells = cpu.top.size();
    gfx::BufferDesc bd{};
    bd.type = gfx::BufferType::Storage;
    bd.size = src.size() * sizeof(SplatProxySource); bd.data = src.data();
    const auto bs = d.createBuffer(bd);
    const std::vector<uint32_t> zeros(cells, 0u);
    bd.size = cells * 4; bd.data = zeros.data();
    const auto bt = d.createBuffer(bd), bc = d.createBuffer(bd);
    require(bs.valid() && bt.valid() && bc.valid(), "proxy buffers", d);
    d.beginFrame(8, 8);
    require(gpu.dispatch(d, bs, bt, bc, u), "encode splat proxy", d);
    d.endFrame();
    require(d.waitForSubmittedGpuWork() && d.gpuHealthy(), "splat proxy GPU completion", d);
    require(d.readBuffer(bt, gg.top.data(), cells * 4) && d.readBuffer(bc, gg.count.data(), cells * 4), "proxy readback", d);
    for (auto h : {bs, bt, bc}) d.destroyBuffer(h);
    gpu.shutdown(d);
    uint32_t countDiff = 0, topDiff = 0, worst = 0, filled = 0;
    for (size_t i = 0; i < cells; ++i) {
        countDiff += cpu.count[i] != gg.count[i];
        const uint32_t dt = cpu.top[i] > gg.top[i] ? cpu.top[i] - gg.top[i] : gg.top[i] - cpu.top[i];
        topDiff += dt != 0; worst = std::max(worst, dt); filled += cpu.top[i] != 0;
    }
    finishSplatProxy(cpu, pp.minSplats); finishSplatProxy(gg, pp.minSplats);
    char line[300];
    std::snprintf(line, sizeof line, "splat proxy %s: %u splats, grid %ux%u (cell %.2f m), hit cells %u, kept %u; "
                  "count diffs %u, top diffs %u (max %u mm)", name, cloud.count, cpu.nx, cpu.nz, double(cellSize), filled,
                  cpu.filledCells(), countDiff, topDiff, worst);
    std::cout << line << '\n';
    require(filled > cells / 20, "the proxy covers a meaningful share of the grid", d);
    require(countDiff * 1000u <= cells && topDiff * 1000u <= cells && worst <= 1u, "proxy within tolerance", d);
}

inline void runLight(gfx::Device& d, const SplatCloud& cloud, const char* name, float3 at) {
    GpuSplatLight gpu;
    if (!GpuSplatLight::supported(d)) { std::cout << "SKIP splat light: unsupported\n"; return; }
    require(gpu.initialize(d), "compile splat light kernel", d);
    const float probe[3] = {at.x, at.y, at.z};
    float weight = 0;
    const auto cpu = splatLightProbeCpu(cloud, probe, &weight);
    const auto src = packSplatProxySources(cloud);
    const auto col = packSplatLightColours(cloud);
    SplatLightUniforms u{};
    for (int k = 0; k < 3; ++k) u.probe[k] = probe[k];
    u.info[0] = cloud.count; u.info[1] = kSplatLightLanes;
    gfx::BufferDesc bd{};
    bd.type = gfx::BufferType::Storage;
    bd.size = src.size() * sizeof(SplatProxySource); bd.data = src.data();
    const auto bs = d.createBuffer(bd);
    bd.size = col.size() * 4; bd.data = col.data();
    const auto bc = d.createBuffer(bd);
    bd.size = size_t(kSplatLightLanes) * 64; bd.data = nullptr;
    const auto bl = d.createBuffer(bd);
    require(bs.valid() && bc.valid() && bl.valid(), "light buffers", d);
    d.beginFrame(8, 8);
    require(gpu.dispatch(d, bs, bc, bl, u), "encode splat light", d);
    d.endFrame();
    require(d.waitForSubmittedGpuWork() && d.gpuHealthy(), "splat light GPU completion", d);
    std::vector<float> lanes(size_t(kSplatLightLanes) * 16);
    require(d.readBuffer(bl, lanes.data(), lanes.size() * 4), "light readback", d);
    for (auto h : {bs, bc, bl}) d.destroyBuffer(h);
    gpu.shutdown(d);
    const auto g = finishSplatLight(lanes, kSplatLightLanes);
    float big = 0, worst = 0;
    for (float v : cpu) big = std::max(big, std::fabs(v));
    for (size_t k = 0; k < 12; ++k) worst = std::max(worst, std::fabs(cpu[k] - g[k]));
    const float up[3] = {0, 1, 0}, down[3] = {0, -1, 0};
    const auto eu = splatLightIrradiance(cpu, up), ed = splatLightIrradiance(cpu, down);
    char line[300];
    std::snprintf(line, sizeof line, "splat light %s: weight %.2f sr, a=(%.3f %.3f %.3f), E(up)=(%.3f %.3f %.3f) E(down)=(%.3f %.3f %.3f), "
                  "max |cpu-gpu| %.2e of %.3f", name, double(weight), double(cpu[0]), double(cpu[1]), double(cpu[2]),
                  double(eu[0]), double(eu[1]), double(eu[2]), double(ed[0]), double(ed[1]), double(ed[2]), double(worst), double(big));
    std::cout << line << '\n';
    require(big > 0.0f && worst <= 1e-4f * big, "light probe within tolerance", d);
}

inline int run(gfx::Device& d) {
    try {
        GpuSplatProject gpu;
        if (!GpuSplatProject::supported(d)) { std::cout << "SKIP splat GPU projection unsupported\n"; return 77; }
        require(gpu.initialize(d), "compile splat projection kernels", d);
        for (uint32_t n : {1u, 257u, 70001u})
            for (int view : {0, 1, 2, 3}) {
                runCase(d, gpu, n, view);
                runCase(d, gpu, n, view, 0.0f);   // chunked, culling only
                runCase(d, gpu, n, view, 0.25f);  // chunked with LOD
            }
        gpu.shutdown(d);
        runRender(d);
        if (const char* garden = std::getenv("AIVERSE_SPLAT_GARDEN")) runGarden(d, garden);
        runProxy(d, makeScanCloud(), "scan", 0.1f);
        runLight(d, makeScanCloud(), "scan centre", {0.0f, 1.0f, 0.0f});
        runLight(d, makeScanCloud(), "scan outside", {6.0f, 2.0f, 1.0f});
        {   // a big random cloud with rotated, anisotropic splats
            SplatCloud big;
            big.resize(200000, 0);
            uint64_t st = 0x9e3779b97f4a7c15ull;
            auto rnd = [&st] { st = st * 6364136223846793005ull + 1442695040888963407ull; return float(uint32_t(st >> 40)) / float(1u << 24); };
            for (uint32_t i = 0; i < big.count; ++i) {
                for (int k = 0; k < 3; ++k) big.position[size_t(i) * 3 + size_t(k)] = (k == 1 ? 3.0f : 20.0f) * rnd() - (k == 1 ? 0.0f : 10.0f);
                for (int k = 0; k < 3; ++k) big.scale[size_t(i) * 3 + size_t(k)] = 0.01f + 0.2f * rnd();
                for (int k = 0; k < 4; ++k) big.rotation[size_t(i) * 4 + size_t(k)] = rnd() - 0.5f;
                big.opacity[i] = rnd();
            }
            runProxy(d, big, "random-200k", 0.05f);
            runLight(d, big, "random-200k", {0.5f, 1.5f, -0.5f});
        }
        std::cout << "splat GPU projection + sort parity PASS\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}

} // namespace aiverse::render::splat::test
