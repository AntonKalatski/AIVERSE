#pragma once
// GPU light baker (engine/bake/GpuBaker.h) against the CPU baker: same scene, settings and random streams;
// the comparison is statistical (GPU-TWIN exempt: baked output, tolerance-verified).
#include "tests/render/compute_gpu_common.h"
#include "engine/bake/GpuBaker.h"
#include <cmath>
#include <memory>

namespace aiverse::computegpu::test {
namespace bakegpu {
using namespace aiverse::bake;
inline BakeMesh quad(float size, float3 c, bool wall = false) {
    BakeMesh m;
    const float h = size * 0.5f;
    if (!wall) m.pos = {{c.x - h, c.y, c.z - h}, {c.x + h, c.y, c.z - h}, {c.x + h, c.y, c.z + h}, {c.x - h, c.y, c.z + h}};
    else m.pos = {{c.x - h, c.y - h, c.z}, {c.x + h, c.y - h, c.z}, {c.x + h, c.y + h, c.z}, {c.x - h, c.y + h, c.z}};
    m.nrm.assign(4, wall ? float3{0, 0, 1} : float3{0, 1, 0});
    m.uv = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    m.uv2 = m.uv;
    m.idx = wall ? std::vector<uint32_t>{0, 1, 2, 0, 2, 3} : std::vector<uint32_t>{0, 2, 1, 0, 3, 2};
    m.triMaterial = {0, 0};
    return m;
}
inline BakeMesh box(float3 c, float3 e) {
    BakeMesh m;
    const float3 n[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int f = 0; f < 6; ++f) {
        const float3 N = n[f];
        const float3 U = std::fabs(N.y) > 0.5f ? float3{1, 0, 0} : float3{0, 1, 0};
        const float3 V = render::cross(N, U);
        const uint32_t b = uint32_t(m.pos.size());
        for (int k = 0; k < 4; ++k) {
            const float su = (k == 1 || k == 2) ? 1.0f : -1.0f, sv = k >= 2 ? 1.0f : -1.0f;
            const float3 p = N + U * su + V * sv;
            m.pos.push_back({c.x + p.x * e.x, c.y + p.y * e.y, c.z + p.z * e.z});
            m.nrm.push_back(N);
        }
        m.idx.insert(m.idx.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
        m.triMaterial.insert(m.triMaterial.end(), {0, 0});
    }
    return m;
}
inline BakeScene scene() {
    BakeScene s;
    BakeMaterial ground; ground.albedo = {0.7f, 0.65f, 0.6f};
    BakeMaterial red; red.albedo = {0.8f, 0.2f, 0.15f};
    BakeMaterial glow; glow.albedo = {0.1f, 0.1f, 0.1f}; glow.emissive = {3, 2.5f, 1.2f};
    BakeMaterial card; card.albedo = {1, 1, 1}; card.alphaCutoff = 0.5f; card.doubleSided = true;
    auto img = std::make_shared<render::Image>();
    img->width = 8; img->height = 8; img->rgba.resize(8 * 8 * 4);
    for (int y = 0; y < 8; ++y) for (int x = 0; x < 8; ++x) {
        uint8_t* px = &img->rgba[size_t(y * 8 + x) * 4];
        px[0] = uint8_t(60 + x * 20); px[1] = uint8_t(200 - y * 15); px[2] = 90; px[3] = ((x + y) & 1) ? 255 : 0;
    }
    card.texture = img;
    BakeMaterial tinted; tinted.albedo = {0.9f, 0.9f, 0.9f};
    s.materials = {ground, red, glow, card, tinted};
    s.meshes.push_back(quad(10, {0, 0, 0}));                // 0 ground
    s.meshes.push_back(box({1.5f, 1, 0.5f}, {1, 1, 0.7f}));  // 1 red box (caster)
    s.meshes.push_back(box({-2.5f, 0.4f, -2}, {0.3f, 0.3f, 0.3f}));   // 2 glowing cube
    s.meshes.push_back(quad(3, {-1, 1.6f, 1.5f}, true));     // 3 alpha-tested textured card
    BakeMesh wall = quad(6, {0, 3, -4}, true);               // 4 vertex-coloured wall
    wall.colors = {0xff2040ffu, 0xff40ff20u, 0xffff4020u, 0xffffffffu};
    s.meshes.push_back(wall);
    auto inst = [&](int mesh, uint16_t mat, uint64_t key, bool receive, const char* name) {
        BakeInstance in; in.mesh = mesh; in.key = key; in.receive = receive; in.name = name; in.materials = {mat};
        s.instances.push_back(in);
    };
    inst(0, 0, 1, true, "ground"); inst(1, 1, 2, false, "box"); inst(2, 2, 3, false, "glow");
    inst(3, 3, 4, true, "card"); inst(4, 4, 5, true, "wall");
    s.sun.on = true; s.sun.dir = {0.4f, 1, 0.3f}; s.sun.color = {1.2f, 1.1f, 0.9f}; s.sun.angle = 2;
    s.sky.sky = {0.3f, 0.4f, 0.55f}; s.sky.ground = {0.08f, 0.07f, 0.05f};
    BakeLight point; point.pos = {-1, 1.5f, -1}; point.color = {2, 1.6f, 1}; point.radius = 5;
    BakeLight spot; spot.pos = {2.5f, 3, 2.5f}; spot.dir = {-0.5f, -1, -0.5f}; spot.color = {0.5f, 1.5f, 2}; spot.radius = 7;
    spot.cosOuter = 0.8f; spot.cosInner = 0.92f; spot.bakedOnly = false;
    s.lights = {point, spot};
    return s;
}
struct Diff { double psnr = 0, meanAbs = 0, maskMean = 0; size_t texels = 0; };
inline Diff compare(const LightmapData& a, const LightmapData& b, gfx::Device& d) {
    require(a.pages.size() == b.pages.size() && a.regions.size() == b.regions.size(), "same page layout", d);
    double se = 0, abs = 0, peak = 1e-6, maskAbs = 0; size_t n = 0, nm = 0;
    for (size_t p = 0; p < a.pages.size(); ++p) {
        const auto& A = a.pages[p]; const auto& B = b.pages[p];
        require(A.width == B.width && A.height == B.height && A.rgbm.size() == B.rgbm.size() && A.mask.size() == B.mask.size(), "same page size", d);
        for (size_t i = 0; i < size_t(A.width) * size_t(A.height); ++i) {
            const float3 ca = decodeRgbm(&A.rgbm[i * 4], a.rgbmRange), cb = decodeRgbm(&B.rgbm[i * 4], b.rgbmRange);
            for (float v : {ca.x, ca.y, ca.z}) peak = std::max(peak, double(v));
            const double dx = ca.x - cb.x, dy = ca.y - cb.y, dz = ca.z - cb.z;
            se += dx * dx + dy * dy + dz * dz; abs += std::fabs(dx) + std::fabs(dy) + std::fabs(dz); n += 3;
        }
        for (size_t i = 0; i < A.mask.size(); ++i) { maskAbs += std::abs(int(A.mask[i]) - int(B.mask[i])); ++nm; }
    }
    Diff r;
    const double mse = se / double(std::max<size_t>(n, 1));
    r.psnr = mse > 0 ? 10 * std::log10(peak * peak / mse) : 999;
    r.meanAbs = abs / double(std::max<size_t>(n, 1)) / peak;
    r.maskMean = nm ? maskAbs / double(nm) : 0;
    r.texels = n / 3;
    return r;
}
} // namespace bakegpu

inline int runLightBake(gfx::Device& d) {
    using namespace aiverse::bake;
    try {
        if (!GpuLightBaker::supported(d)) { std::cout << "GPU light bake SKIP (device limits)\n"; return 77; }
        GpuLightBaker baker;
        require(baker.initialize(d), "compile light bake kernel", d);
        const BakeScene s = bakegpu::scene();
        struct Case { const char* name; BakeSettings st; double minPsnr, maxMean, maxMask; };
        std::vector<Case> cases;
        BakeSettings base; base.texelsPerUnit = 4; base.samples = 32; base.bounces = 2; base.maskSamples = 8;
        base.probeSpacing = 0; base.denoise = false; base.threads = 2; base.padding = 2;
        cases.push_back({"shadowmask", base, 40, 0.005, 1.0});
        BakeSettings sub = base; sub.mode = BakedMode::Subtractive; sub.directional = true; sub.denoise = true;
        cases.push_back({"subtractive directional denoised", sub, 40, 0.005, 1.0});
        BakeSettings ao = base; ao.aoDistance = 1.5f; ao.aoStrength = 2; ao.bounces = 3; ao.samples = 48;
        cases.push_back({"ao 3 bounces", ao, 40, 0.005, 1.0});
        double worst = 999;
        for (const auto& c : cases) {
            LightmapData cpu, gpu; std::string error;
            BakeStats sc, sg;
            require(bakeLighting(s, c.st, cpu, error, {}, &sc), std::string("CPU bake: ") + error, d);
            require(bakeLightingGpu(s, c.st, gpu, error, d, baker, {}, &sg), std::string("GPU bake: ") + error, d);
            const auto r = bakegpu::compare(cpu, gpu, d);
            std::cout << "  light bake " << c.name << ": " << sc.texels << " texels, " << cpu.pages.size() << " pages, PSNR "
                      << r.psnr << " dB, mean abs " << r.meanAbs << " of peak, mask mean abs " << r.maskMean << " /255, CPU "
                      << sc.seconds << " s, GPU path " << sg.seconds << " s\n";
            if (r.psnr < c.minPsnr || r.meanAbs > c.maxMean || r.maskMean > c.maxMask)
                require(false, std::string("GPU light bake ") + c.name + " outside tolerance", d);
            worst = std::min(worst, r.psnr);
        }
        baker.shutdown(d);
        std::cout << "GPU light bake PASS (tolerance: PSNR >= 40 dB, mean abs <= 0.5% of peak, mask <= 1/255; worst " << worst << " dB)\n";
    } catch (const std::exception& e) {
        std::cout << "GPU light bake FAIL: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
} // namespace aiverse::computegpu::test
