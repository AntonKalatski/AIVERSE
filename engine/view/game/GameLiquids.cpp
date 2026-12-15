#include "engine/view/game/GameLiquids.h"
#include "engine/fluid/LiquaEcs.h"
#include "engine/render/Renderer3D.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

namespace aiverse::game {

fluid::LiquaPreset liquidLookGuess(const fluid::BasicLiquaMaterial<Real>& m) {
    using fluid::LiquaPreset;
    if (m.solidifies) return LiquaPreset::Lava;
    if (m.yieldSpeed.toDouble() > 0) return LiquaPreset::Mud;
    const double visc = std::max(m.viscosity.toDouble(), m.viscosityCold.toDouble());
    if (m.cohesion.toDouble() > 0 && visc >= 0.2) return LiquaPreset::Honey;
    if (visc >= 0.1) return LiquaPreset::Oil;
    return LiquaPreset::Water;
}

int liquidResolutionScale(uint8_t resolution) {
    if (resolution == 1) return 1;
    if (resolution == 2) return 2;
#if defined(__EMSCRIPTEN__) || defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
    return 2;
#else
    return 1;
#endif
}

void liquidsFromWorld(const World& world, float alpha, uint32_t tickRate, LiquidSceneFrame& out) {
    out.particles.clear();
    out.walls.clear();
    out.bounds.clear();
    out.radius = 0; out.spacing = 0;
    out.volumes = 0;
    out.resolutionScale = 1;
    if (world.countExisting<fluid::LiquaVolume>() == 0) return;
    out.resolutionScale = 0;
    std::unordered_map<uint32_t, fluid::LiquaLook> looks;
    world.eachExistingConst<fluid::LiquaLook>([&](Entity e, const fluid::LiquaLook& l) { looks[e.index] = l; });
    const float lead = (std::clamp(alpha, 0.0f, 1.0f) - 1.0f) / float(std::max(tickRate, 1u));
    world.eachExistingConst<fluid::LiquaVolume>([&](Entity e, const fluid::LiquaVolume& v) {
        const auto& s = v.solver;
        if (!v.enabled || !s.configured()) return;
        const auto& p = s.params();
        fluid::LiquaLook look;
        if (auto it = looks.find(e.index); it != looks.end()) look = it->second;
        const LiquidSceneFrame::Box box{{float(p.boxLo.x.toDouble()), float(p.boxLo.y.toDouble()), float(p.boxLo.z.toDouble())},
                                        {float(p.boxHi.x.toDouble()), float(p.boxHi.y.toDouble()), float(p.boxHi.z.toDouble())}};
        if (look.walls) out.walls.push_back(box);   // an empty container is still drawn
        if (s.positions().empty()) return;
        if (!p.open) out.bounds.push_back(box);   // open volumes have no walls to cut the surface at
        std::array<uint32_t, fluid::kLiquaMaxMaterials> slot{};
        for (uint32_t i = 0; i < fluid::kLiquaMaxMaterials; ++i)
            slot[i] = look.presets[i] != fluid::kLiquaLookAuto && look.presets[i] <= uint8_t(fluid::LiquaPreset::Lava)
                          ? look.presets[i] : uint32_t(liquidLookGuess(p.materials[i]));
        const float h = float(p.h.toDouble());
        const float radius = look.radiusMm ? float(look.radiusMm) * 0.001f : 0.6f * float(p.spacing.toDouble()) * h;
        if (radius >= out.radius) { out.radius = radius; out.spacing = float(p.spacing.toDouble()) * h; }
        // the finest resolution any volume asks for wins (one surface for all volumes)
        const int scale = liquidResolutionScale(look.resolution);
        out.resolutionScale = out.resolutionScale ? std::min(out.resolutionScale, scale) : scale;
        const auto& vel = s.velocities();
        const auto& mat = s.materials();
        const auto& temp = s.temperatures();
        const size_t n = s.positions().size();
        const size_t base = out.particles.size();
        out.particles.resize(base + n);
        for (size_t i = 0; i < n; ++i) {
            const auto w = s.worldPosition(i);
            // velocities are kernel units per second
            const float k = lead * h;
            out.particles[base + i] = {float(w.x.toDouble()) + float(vel[i].x.toDouble()) * k,
                                       float(w.y.toDouble()) + float(vel[i].y.toDouble()) * k,
                                       float(w.z.toDouble()) + float(vel[i].z.toDouble()) * k,
                                       float(temp[i].toDouble()), slot[mat[i] < slot.size() ? mat[i] : 0]};
        }
        ++out.volumes;
    });
    if (!out.resolutionScale) out.resolutionScale = 1;
}

GameLiquidsView::GameLiquidsView() = default;
GameLiquidsView::~GameLiquidsView() { shutdown(); }

void GameLiquidsView::drawWalls(render::Renderer3D& r, gfx::Device& dev, const LiquidSceneFrame& frame) {
    if (frame.walls.empty()) return;
    if (!cube_) {
        render::MeshBuilder b;
        b.color(render::rgba(255, 255, 255)).box({0, 0, 0}, {1, 1, 1});
        cube_ = std::make_unique<render::Mesh>(b.upload(dev));
    }
    if (!cube_->vb.valid()) return;
    auto slab = [&](render::float3 lo, render::float3 hi, render::float4 color, uint32_t flags, float spec) {
        const render::float3 size{hi.x - lo.x, hi.y - lo.y, hi.z - lo.z};
        const render::float3 mid{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
        r.drawMesh(*cube_, render::mat4::translate(mid) * render::mat4::scale(size), color, flags, spec);
    };
    const render::float4 glass{0.78f, 0.88f, 0.96f, 0.16f}, frameCol{0.22f, 0.25f, 0.29f, 1.f};
    const uint32_t glassFlags = render::kDrawTransparent | render::kDrawNoCastShadow;
    for (const auto& w : frame.walls) {
        const float x0 = w.lo[0], y0 = w.lo[1], z0 = w.lo[2], x1 = w.hi[0], y1 = w.hi[1], z1 = w.hi[2];
        const float t = std::clamp(0.02f * std::max({x1 - x0, z1 - z0}), 0.02f, 0.08f);   // wall thickness, outside
        const float f = t * 1.6f;                                                        // frame bar size
        // glass: floor and four walls just outside the container
        // (the floor's top sits a little under the container: boxes usually stand on the ground, a coplanar
        //  transparent face would z-fight with it)
        slab({x0 - t, y0 - t, z0 - t}, {x1 + t, y0 - 0.3f * t, z1 + t}, glass, glassFlags, 0.9f);
        slab({x0 - t, y0, z0 - t}, {x0, y1, z1 + t}, glass, glassFlags, 0.9f);
        slab({x1, y0, z0 - t}, {x1 + t, y1, z1 + t}, glass, glassFlags, 0.9f);
        slab({x0, y0, z0 - t}, {x1, y1, z0}, glass, glassFlags, 0.9f);
        slab({x0, y0, z1}, {x1, y1, z1 + t}, glass, glassFlags, 0.9f);
        // frame: top rim and the four vertical edges
        for (float z : {z0 - t, z1 + t}) slab({x0 - f, y1 - f * 0.5f, z - f * 0.5f}, {x1 + f, y1 + f * 0.5f, z + f * 0.5f}, frameCol, 0, 0.3f);
        for (float x : {x0 - t, x1 + t}) slab({x - f * 0.5f, y1 - f * 0.5f, z0 - f}, {x + f * 0.5f, y1 + f * 0.5f, z1 + f}, frameCol, 0, 0.3f);
        for (float x : {x0 - t, x1 + t})
            for (float z : {z0 - t, z1 + t})
                slab({x - f * 0.5f, y0 - t, z - f * 0.5f}, {x + f * 0.5f, y1, z + f * 0.5f}, frameCol, 0, 0.3f);
    }
}

bool GameLiquidsView::draw(render::Renderer3D& r, gfx::Device& dev, const LiquidSceneFrame& frame) {
    if (r.sceneWidth() <= 0 || r.sceneHeight() <= 0) return false;
    if (dev_ && dev_ != &dev) shutdown();   // GPU objects belong to the old device
    dev_ = &dev;
    drawWalls(r, dev, frame);
    if (failed_ || frame.particles.empty()) return false;
    if (!renderer_) {
        renderer_ = std::make_unique<fluid::LiquaRenderer>();
        if (!renderer_->init(dev)) {
            error_ = "LIQUA renderer: " + renderer_->error();
            renderer_.reset();
            failed_ = true;
            return false;
        }
        for (uint32_t i = 0; i <= uint32_t(fluid::LiquaPreset::Lava); ++i)
            renderer_->setMaterial(i, fluid::liquaRenderPreset(fluid::LiquaPreset(i)));
        dev_ = &dev;
    }
    renderer_->setRadius(frame.radius > 0 ? frame.radius : 0.03f);
    renderer_->setThicknessScale(fluid::liquaThicknessScale(frame.spacing, renderer_->radius()));
    {   // cut the surface to the volumes' boxes (flat against glass and floors); more than 8 volumes: no cut
        std::vector<fluid::LiquaRenderer::ClipBox> clip;
        if (frame.bounds.size() <= 8)
            for (const auto& b : frame.bounds) clip.push_back({{b.lo[0], b.lo[1], b.lo[2]}, {b.hi[0], b.hi[1], b.hi[2]}});
        renderer_->setClipBoxes(clip);
    }
    renderer_->setResolutionScale(frame.resolutionScale);
    if (!renderer_->upload(frame.particles)) return false;
    fluid::LiquaCamera cam;
    const int w = r.sceneWidth(), h = r.sceneHeight();
    const bool zeroToOne = r.clipDepthZeroToOne();
    cam.view = r.camera().view();
    cam.proj = r.camera().proj(float(w) / float(h), zeroToOne);
    cam.width = w;
    cam.height = h;
    cam.depthZeroToOne = zeroToOne;
    const auto sun = r.lighting.sunDir;
    const float len = std::sqrt(sun.x * sun.x + sun.y * sun.y + sun.z * sun.z);
    if (len > 1e-6f) cam.lightDir = {sun.x / len, sun.y / len, sun.z / len};
    if (!renderer_->prepare(cam)) return false;
    // Clear liquids refract the opaque scene behind them: ask the renderer for its opaque capture this frame.
    r.requestOpaqueCapture();
    fluid::LiquaRenderer* lr = renderer_.get();
    render::Renderer3D* rp = &r;
    r.drawCustom([lr, rp](gfx::Device&) { lr->composite(gfx::PixelFormat::RGBA8, rp->opaqueCaptureColor(), true); });
    return true;
}

void GameLiquidsView::shutdown() {
    if (dev_ && cube_) {
        if (cube_->vb.valid()) dev_->destroyBuffer(cube_->vb);
        if (cube_->ib.valid()) dev_->destroyBuffer(cube_->ib);
    }
    cube_.reset();
    if (renderer_) renderer_->shutdown();
    renderer_.reset();
    dev_ = nullptr;
}

} // namespace aiverse::game
