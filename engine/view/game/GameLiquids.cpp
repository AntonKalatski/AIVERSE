#include "engine/view/game/GameLiquids.h"
#include "engine/fluid/LiquaEcs.h"
#include "engine/render/Renderer3D.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>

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

void liquidsFromWorld(const World& world, float alpha, uint32_t tickRate, LiquidSceneFrame& out) {
    out.particles.clear();
    out.radius = 0;
    out.volumes = 0;
    if (world.countExisting<fluid::LiquaVolume>() == 0) return;
    std::unordered_map<uint32_t, fluid::LiquaLook> looks;
    world.eachExistingConst<fluid::LiquaLook>([&](Entity e, const fluid::LiquaLook& l) { looks[e.index] = l; });
    const float lead = (std::clamp(alpha, 0.0f, 1.0f) - 1.0f) / float(std::max(tickRate, 1u));
    world.eachExistingConst<fluid::LiquaVolume>([&](Entity e, const fluid::LiquaVolume& v) {
        const auto& s = v.solver;
        if (!v.enabled || !s.configured() || s.positions().empty()) return;
        const auto& p = s.params();
        fluid::LiquaLook look;
        if (auto it = looks.find(e.index); it != looks.end()) look = it->second;
        std::array<uint32_t, fluid::kLiquaMaxMaterials> slot{};
        for (uint32_t i = 0; i < fluid::kLiquaMaxMaterials; ++i)
            slot[i] = look.presets[i] != fluid::kLiquaLookAuto && look.presets[i] <= uint8_t(fluid::LiquaPreset::Lava)
                          ? look.presets[i] : uint32_t(liquidLookGuess(p.materials[i]));
        const float h = float(p.h.toDouble());
        const float radius = look.radiusMm ? float(look.radiusMm) * 0.001f : 0.6f * float(p.spacing.toDouble()) * h;
        out.radius = std::max(out.radius, radius);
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
}

GameLiquidsView::GameLiquidsView() = default;
GameLiquidsView::~GameLiquidsView() { shutdown(); }

bool GameLiquidsView::draw(render::Renderer3D& r, gfx::Device& dev, const LiquidSceneFrame& frame) {
    if (failed_ || frame.particles.empty() || r.sceneWidth() <= 0 || r.sceneHeight() <= 0) return false;
    if (renderer_ && dev_ != &dev) shutdown();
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
    fluid::LiquaRenderer* lr = renderer_.get();
    r.drawCustom([lr](gfx::Device&) { lr->composite(gfx::PixelFormat::RGBA8, {}, true); });
    return true;
}

void GameLiquidsView::shutdown() {
    if (renderer_) renderer_->shutdown();
    renderer_.reset();
    dev_ = nullptr;
}

} // namespace aiverse::game
