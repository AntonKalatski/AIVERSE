// LIQUA surface rendering on a real device (shared by the Vulkan, GLES and Metal runners).
// Simulates water, mud and lava dam breaks with the CPU reference solver, renders each with LiquaRenderer over a
// checker floor into an offscreen RGBA8 target (water refracts the scene texture), reads it back and checks the
// frames: liquid coverage, a smooth surface (no per-sphere speckle), water tinted blue, mud opaque brown, lava
// glowing hot. Frames are written as PNG (liqua_<backend>_<case>.png) for docs/evidence.
#pragma once
#include "engine/fluid/LiquaRender.h"
#include "liqua_surface_fixture.h"
#include "demos/liqua-optics/Checker.h"
#include "third_party/stb_image_write/stb_image_write.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::fluid::test {
using namespace aiverse;
namespace detail {
inline int failures = 0;
#define CHECK(c, ...) do { if (!(c)) { ++failures; std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)
constexpr int W = 640, H = 400;

using demo::Background;

std::vector<LiquaRenderParticle> simulate(LiquaPreset preset, double temperature, int substeps) {
    LiquaParams p;
    p.h = Real::fromRatio(6, 100);
    p.boxHi = {Real::fromRatio(15, 10), Real::fromRatio(8, 10), Real::fromRatio(6, 10)};
    p.materials[0] = liquaPreset<Real>(preset);
    LiquaSolver s;
    if (!s.configure(p)) return {};
    s.fillBox({Real{}, Real{}, Real{}}, {Real::fromRatio(45, 100), Real::fromRatio(45, 100), Real::fromRatio(6, 10)}, 0,
              Real::fromInt(int64_t(temperature)));
    for (int i = 0; i < substeps; ++i) s.step();
    std::vector<LiquaRenderParticle> out;
    liquaRenderParticles(s, out);
    return out;
}

struct Frame { std::vector<uint8_t> rgba; };

Frame renderFrame(gfx::Device& d, Background& bg, LiquaRenderer* liquid, gfx::TextureHandle sceneRt, gfx::TextureHandle sceneDepth,
                  gfx::TextureHandle finalRt, const LiquaCamera& cam, bool refract, bool occluder = false,
                  LiquaRenderer::WaterSurface surface = {}) {
    auto out = std::make_shared<std::vector<uint8_t>>();
    auto done = std::make_shared<bool>(false);
    d.beginFrame(W, H);
    const auto vp = cam.proj * cam.view;
    gfx::PassDesc scene; scene.colorTarget = sceneRt; scene.depthTarget = sceneDepth;
    d.beginPass(scene); d.setViewport({0, 0, W, H}); bg.draw(d, vp); d.endPass();
    const bool ready = liquid && liquid->prepare(cam,surface);
    gfx::PassDesc final; final.colorTarget = finalRt; final.depthTarget = sceneDepth;
    d.beginPass(final); d.setViewport({0, 0, W, H}); bg.draw(d, vp, occluder);
    if (ready) liquid->composite(gfx::PixelFormat::RGBA8, refract ? sceneRt : gfx::TextureHandle{});
    d.endPass();
    auto store = [out, done](int w, int h, std::vector<uint8_t> px) { if (w == W && h == H) *out = std::move(px); *done = true; };
    const bool queued = d.readColorTextureAsync(finalRt, store) || d.captureTexture(finalRt, store);
    d.endFrame();
    for (int i = 0; i < 12 && queued && !*done; ++i) { d.beginFrame(W, H); d.endFrame(); }
    return {*out};
}

struct Diff { double coverage = 0, r = 0, g = 0, b = 0, speckle = 0; int glow = 0; };

Diff compare(const Frame& base, const Frame& f) {
    Diff s; size_t n = 0, edges = 0, changed = 0;
    if (base.rgba.size() != size_t(W * H * 4) || f.rgba.size() != base.rgba.size()) return s;
    auto at = [&](const Frame& fr, int x, int y, int c) { return int(fr.rgba[size_t((y * W + x) * 4 + c)]); };
    for (int y = 1; y < H - 1; ++y)
        for (int x = 1; x < W - 1; ++x) {
            int d = 0; for (int c = 0; c < 3; ++c) d += std::abs(at(f, x, y, c) - at(base, x, y, c));
            if (d < 24) continue;
            ++changed; s.r += at(f, x, y, 0); s.g += at(f, x, y, 1); s.b += at(f, x, y, 2);
            if (at(f, x, y, 0) > 200 && at(f, x, y, 0) > at(f, x, y, 1) && at(f, x, y, 1) > at(f, x, y, 2)) ++s.glow;
            // speckle: luminance jump against all four neighbours inside the liquid
            const auto lum = [&](int xx, int yy) { return at(f, xx, yy, 0) + at(f, xx, yy, 1) + at(f, xx, yy, 2); };
            const int c0 = lum(x, y), j = std::min({std::abs(c0 - lum(x - 1, y)), std::abs(c0 - lum(x + 1, y)),
                                                     std::abs(c0 - lum(x, y - 1)), std::abs(c0 - lum(x, y + 1))});
            ++n; if (j > 90) ++edges;
        }
    s.coverage = double(changed) / double((W - 2) * (H - 2));
    if (changed) { s.r /= double(changed); s.g /= double(changed); s.b /= double(changed); }
    s.speckle = n ? double(edges) / double(n) : 0;
    return s;
}

void writePng(const std::string& dir, const char* name, const Frame& f) {
    if (f.rgba.empty()) return;
    const std::string path = dir + "/" + name;
    if (stbi_write_png(path.c_str(), W, H, 4, f.rgba.data(), W * 4)) std::printf("  wrote %s\n", name);
}
} // namespace detail

// Renders the three cases on the device; frames go to dir with the backend name in the file name.
inline int runLiquaRender(gfx::Device& d, const std::string& dir, const char* backend) {
    using namespace detail;
    CHECK(checkLiquaSurface(d), "resident geometry: %s", d.lastError().c_str());
    Background bg;
    LiquaRenderer liquid;
    CHECK(bg.init(d), "background init: %s", d.lastError().c_str());
    CHECK(liquid.init(d), "renderer init: %s", liquid.error().c_str());
    if (failures) return 1;
    gfx::TextureDesc t; t.width = W; t.height = H; t.renderTarget = true; t.format = gfx::PixelFormat::RGBA8; t.label = "scene";
    auto sceneRt = d.createTexture(t);
    t.format = gfx::PixelFormat::Depth; t.label = "scene depth";
    auto sceneDepth = d.createTexture(t);
    t.format = gfx::PixelFormat::RGBA8; t.label = "final";
    auto finalRt = d.createTexture(t);

    LiquaCamera cam;
    cam.width = W; cam.height = H; cam.depthZeroToOne = d.info().clipDepthZeroToOne;
    cam.view = render::mat4::lookAt({0.95f, 0.95f, 2.1f}, {0.75f, 0.18f, 0.3f}, {0, 1, 0});
    cam.proj = render::mat4::perspective(0.75f, float(W) / H, 0.05f, 20.f, cam.depthZeroToOne);
    liquid.setRadius(0.6f * 0.06f * 0.5f * 1.25f);

    const Frame base = renderFrame(d, bg, nullptr, sceneRt, sceneDepth, finalRt, cam, false);
    CHECK(base.rgba.size() == size_t(W * H * 4), "no background capture");

    struct Case { const char* name; LiquaPreset preset; double temp; int steps; bool refract; };
    const Case cases[] = {{"water", LiquaPreset::Water, 20, 36, true},
                          {"mud", LiquaPreset::Mud, 20, 90, false},
                          {"lava", LiquaPreset::Lava, 1150, 90, false}};
    std::vector<Frame> frames;
    for (const auto& c : cases) {
        auto particles = simulate(c.preset, c.temp, c.steps);
        CHECK(particles.size() > 1000, "%s: %zu particles", c.name, particles.size());
        liquid.setMaterial(0, liquaRenderPreset(c.preset));
        CHECK(liquid.upload(particles), "%s upload", c.name);
        const Frame f = renderFrame(d, bg, &liquid, sceneRt, sceneDepth, finalRt, cam, c.refract);
        CHECK(!f.rgba.empty(), "%s: no capture (%s)", c.name, liquid.error().c_str());
        const Diff s = compare(base, f);
        std::printf("%s: %zu particles, coverage %.3f, mean rgb %.0f %.0f %.0f, glow px %d, speckle %.3f, upload %zu B\n",
                    c.name, particles.size(), s.coverage, s.r, s.g, s.b, s.glow, s.speckle, liquid.uploadBytes());
        CHECK(s.coverage > 0.04, "%s coverage %.3f", c.name, s.coverage);
        CHECK(s.speckle < 0.08, "%s surface speckle %.3f (unsmoothed spheres?)", c.name, s.speckle);
        if (c.preset == LiquaPreset::Water) CHECK(s.b > s.r + 10, "water not blue: %.0f %.0f %.0f", s.r, s.g, s.b);
        if (c.preset == LiquaPreset::Mud) CHECK(s.r > s.b + 10 && s.r < 170, "mud not brown: %.0f %.0f %.0f", s.r, s.g, s.b);
        if (c.preset == LiquaPreset::Lava) CHECK(s.glow > 200, "lava does not glow: %d px", s.glow);
        writePng(dir, ("liqua_" + std::string(backend) + "_" + c.name + ".png").c_str(), f);
        frames.push_back(f);
    }
    GpuLiquaSurface mesh;
    LiquaRenderer::WaterSurface surface;
    const bool compute = spatial::gpuKernelSupported(d,4) && d.info().backend != gfx::Backend::WebGPU;
    if (compute) {
        const auto water = simulate(LiquaPreset::Water,20,36);
        std::vector<LiquaMeshParticle> points;
        for (const auto& a : water) points.push_back({{a.x,a.y,a.z},.051f,{},0});
        const LiquaMeshGrid grid{28,16,15,{-.1f,-.1f,-.1f},.063f,.42f};
        GpuLiquaSurface::Output output;
        d.beginFrame(W,H);
        const bool ok = mesh.encode(d,grid,points,0xffca9726,output);
        d.endFrame();
        CHECK(ok && output.indexCount, "resident mesh encoding");
        if (!ok) return 1;
        surface = {output.vb,output.ib,output.indexCount,water.size()};
        liquid.setMaterial(0, liquaRenderPreset(LiquaPreset::Water));
        CHECK(liquid.upload(water), "mesh water upload");
        auto invalid = surface;
        ++invalid.count;
        CHECK(!liquid.prepare(cam,invalid), "invalid surface range accepted");
        const auto optical = renderFrame(d,bg,&liquid,sceneRt,sceneDepth,finalRt,cam,true,false,surface);
        liquid.setRefraction(0);
        const auto straight = renderFrame(d,bg,&liquid,sceneRt,sceneDepth,finalRt,cam,true,false,surface);
        liquid.setRefraction(18);
        const auto stats = compare(base,optical);
        const auto bent = compare(straight,optical).coverage;
        const auto geometry = compare(frames[0],optical).coverage;
        std::printf("LIQUA mesh optics coverage %.4f, refracted %.4f, mesh vs splats %.4f, speckle %.4f\n",
                    stats.coverage,bent,geometry,stats.speckle);
        CHECK(stats.coverage > .04 && stats.speckle < .08 && stats.b > stats.r + 10, "mesh coverage or tint");
        CHECK(bent > .001 && geometry > .001, "missing refraction or geometry change");
        writePng(dir, ("liqua_" + std::string(backend) + "_mesh.png").c_str(), optical);
    }
    // Occlusion: a post in front of the water hides it exactly (composite depth-tests its surface depth).
    for (int mode = 0; mode <= int(compute); ++mode) {
        const auto depth = mode ? surface : LiquaRenderer::WaterSurface{};
        auto particles = simulate(LiquaPreset::Water, 20, 36);
        liquid.setMaterial(0, liquaRenderPreset(LiquaPreset::Water));
        liquid.upload(particles);
        const Frame open = renderFrame(d, bg, &liquid, sceneRt, sceneDepth, finalRt, cam, true, false, depth);
        const Frame postOnly = renderFrame(d, bg, nullptr, sceneRt, sceneDepth, finalRt, cam, false, true);
        const Frame hidden = renderFrame(d, bg, &liquid, sceneRt, sceneDepth, finalRt, cam, true, true, depth);
        size_t post = 0, waterBehindPost = 0, leaked = 0;
        if (open.rgba.size() == base.rgba.size() && postOnly.rgba.size() == base.rgba.size() && hidden.rgba.size() == base.rgba.size())
            for (size_t px = 0; px < base.rgba.size(); px += 4) {
                int dPost = 0, dWater = 0, dLeak = 0;
                for (int c = 0; c < 3; ++c) {
                    dPost += std::abs(int(postOnly.rgba[px + c]) - int(base.rgba[px + c]));
                    dWater += std::abs(int(open.rgba[px + c]) - int(base.rgba[px + c]));
                    dLeak += std::abs(int(hidden.rgba[px + c]) - int(postOnly.rgba[px + c]));
                }
                if (dPost < 24) continue;
                ++post;
                if (dWater >= 24) ++waterBehindPost;
                if (dLeak > 3) ++leaked;
            }
        std::printf("occlusion: post %zu px, water behind it %zu px, leaked through %zu px\n", post, waterBehindPost, leaked);
        CHECK(post > 1000 && waterBehindPost > 500, "occlusion case does not overlap the water (%zu / %zu)", post, waterBehindPost);
        CHECK(leaked * 100 < post, "liquid drawn over the occluder: %zu px", leaked);
        writePng(dir, ("liqua_" + std::string(backend) + (mode ? "_mesh_occluded.png" : "_occluded.png")).c_str(), hidden);
    }
    liquid.shutdown();
    d.destroyTexture(sceneRt); d.destroyTexture(sceneDepth); d.destroyTexture(finalRt);
    if (failures) { std::printf("LIQUA render: %d failure(s)\n", failures); return 1; }
    std::printf("LIQUA render PASS: water/mud/lava surfaces on %s\n", backend);
    return 0;
}
} // namespace aiverse::fluid::test
