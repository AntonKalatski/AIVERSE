#include "engine/view/game/GameLiquids.h"
#include "engine/fluid/LiquaData.h"
#include "engine/fluid/GpuLiquaSurface.h"
#include "engine/view/View.h"
#include <cstdlib>
#include <optional>
#include <cstdio>
#include "engine/fluid/LiquaEcs.h"
#include "engine/fluid/LiquaZone.h"
#include "engine/render/Renderer3D.h"
#include "engine/render/CompositeMesh.h"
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

static void collectLiquids(const World&, float, uint32_t, LiquidSceneFrame&, std::optional<bool>);

void liquidsFromWorld(const World& world, float alpha, uint32_t tickRate, LiquidSceneFrame& out) {
    const char* mode = world.countExisting<fluid::LiquaVolume>() ? std::getenv("AIVERSE_LIQUA_MESH") : nullptr;
    std::optional<bool> overrideMesh;
    if (mode && (mode[0]=='1' || mode[0]=='0') && !mode[1]) overrideMesh = mode[0]=='1';
    collectLiquids(world,alpha,tickRate,out,overrideMesh);
}

void liquidsFromWorld(const World& world, float alpha, uint32_t tickRate, LiquidSceneFrame& out, bool mesh) {
    collectLiquids(world,alpha,tickRate,out,mesh);
}

static void collectLiquids(const World& world, float alpha, uint32_t tickRate,
                           LiquidSceneFrame& out, std::optional<bool> mesh) {
    out.surface.clear();
    out.grid = {};
    out.surfaceStart = 0;
    out.particles.clear();
    out.walls.clear();
    out.bounds.clear();
    out.zones.clear();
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
        if (mesh.value_or(look.mesh) && out.surface.empty() && !p.open && n <= 65536 &&
            std::all_of(out.particles.begin()+base,out.particles.end(),[](const auto& a) {
                return a.material == uint32_t(fluid::LiquaPreset::Water);
            })) {
            const float spacing = float(p.spacing.toDouble()) * h;
            const auto grid = fluid::liquaSurfaceGrid({box.lo[0],box.lo[1],box.lo[2]},
                                                      {box.hi[0],box.hi[1],box.hi[2]},spacing);
            const auto nodes = fluid::liquaMeshNodes(grid,n);
            if (nodes && nodes <= fluid::kLiquaSurfaceMaxNodes) {
                out.surfaceStart = base;
                out.grid = grid;
                out.surface.reserve(n);
                for (size_t i = 0; i < n; ++i) {
                    const auto& a = out.particles[base+i];
                    const auto v = s.worldVelocity(i);
                    out.surface.push_back({{a.x,a.y,a.z},1.7f*spacing,
                        {float(v.x.toDouble()),float(v.y.toDouble()),float(v.z.toDouble())},0.12f});
                }
            }
        }
        ++out.volumes;
    });
    if (!out.resolutionScale) out.resolutionScale = 1;
}

// ------------------------------------------------------------------ camera zones (view-only)
namespace {
using FR = FloatReal;
Real realOf(double v) { return Real::fromRatio(int64_t(std::llround(v * 65536.0)), 65536); }
}

struct GameLiquidCameraZones::Impl {
    struct Zone {
        fluid::BasicLiquaSolver<FR> solver;
        fluid::BasicLiquaZone<FR> zone;
        uint32_t substeps = 2;
        std::array<uint32_t, fluid::kLiquaMaxMaterials> slot{};
        float radius = 0;
        int scale = 1;
    };
    std::vector<Zone> zones;
    std::vector<lib::nereid::WaterBodyComponent> water;
    uint32_t tickRate = 20;
    double acc = 0;
    float lead = 0;   // seconds since the last tick (drawn ahead along the velocity)

    fluid::BasicLiquaZoneWater<FR> waterAt(const fluid::BasicLiquaZone<FR>& z, float x, float zc) const {
        const Vec3 at{realOf(x), Real{}, realOf(zc)};
        const lib::nereid::WaterBodyComponent* best = nullptr;
        for (const auto& b : water)
            if (lib::nereid::validWaterBody(b) && lib::nereid::coversXZ(b, at) && (!best || best->priority < b.priority)) best = &b;
        if (best)
            return fluid::liquaZoneWaterAt(z, true, FR::fromDouble(best->surfaceY.toDouble()), FR::fromDouble(best->bottomY.toDouble()));
        return fluid::liquaZoneWaterAt(z, false, FR{}, FR{});
    }
};

GameLiquidCameraZones::GameLiquidCameraZones() : impl_(std::make_unique<Impl>()) {}
GameLiquidCameraZones::~GameLiquidCameraZones() = default;
void GameLiquidCameraZones::clear() { impl_->zones.clear(); impl_->water.clear(); impl_->acc = 0; }
bool GameLiquidCameraZones::active() const { return !impl_->zones.empty(); }
size_t GameLiquidCameraZones::particles() const {
    size_t n = 0;
    for (const auto& z : impl_->zones) n += z.solver.size();
    return n;
}

void GameLiquidCameraZones::setMap(const Json& map, const std::function<float(float, float)>& ground,
                                   const std::vector<lib::nereid::WaterBodyComponent>& water, uint32_t tickRate) {
    clear();
    std::vector<fluid::LiquaVolumeDesc> vols;
    std::string err;
    if (!fluid::liquaParseSection(map["liqua"], vols, err)) return;   // GameCore reports the error
    impl_->water = water;
    impl_->tickRate = std::max(tickRate, 1u);
    const Json& authored = map["liqua"]["volumes"];
    for (size_t i = 0; i < vols.size(); ++i) {
        auto& d = vols[i];
        if (!d.zone || !d.zoneCamera) continue;
        // same time step as the simulation's volumes (GameCore::setupLiquids)
        if (authored[i]["substeps"].isNull()) d.substeps = std::clamp((120u + impl_->tickRate / 2) / impl_->tickRate, 1u, 8u);
        d.params.dt = Real::fromRatio(1, int64_t(impl_->tickRate) * int64_t(d.substeps));
        fluid::liquaDefaultLimit(d, map);
        Impl::Zone z;
        z.substeps = d.substeps;
        if (!z.solver.configure(fluid::liquaParamsCast<FR>(d.params))) continue;
        if (d.terrain) {
            const auto sdf = fluid::liquaHeightSdf(d.params, [&](Real x, Real zc) { return realOf(ground(float(x.toDouble()), float(zc.toDouble()))); });
            fluid::BasicLiquaSdf<FR> f;
            f.dims = sdf.dims; f.origin = fluid::liquaVecCast<FR>(sdf.origin); f.cell = FR::fromDouble(sdf.cell.toDouble());
            f.values.reserve(sdf.values.size());
            for (Real v : sdf.values) f.values.push_back(FR::fromDouble(v.toDouble()));
            if (!f.values.empty()) z.solver.setSdf(f);
        }
        const auto& zd = d.zoneDesc;
        z.zone.radius = FR::fromDouble(zd.radius.toDouble()); z.zone.depth = FR::fromDouble(zd.depth.toDouble());
        z.zone.margin = FR::fromDouble(zd.margin.toDouble()); z.zone.hasLevel = zd.hasLevel; z.zone.level = FR::fromDouble(zd.level.toDouble());
        z.zone.center = {FR::fromDouble(zd.center.x.toDouble()), FR{}, FR::fromDouble(zd.center.z.toDouble())};
        for (uint32_t m = 0; m < fluid::kLiquaMaxMaterials; ++m) {
            fluid::LiquaPreset preset;
            z.slot[m] = m < d.materialCount && fluid::liquaPresetFromName(d.presets[m], preset) ? uint32_t(preset)
                                                                                                 : uint32_t(liquidLookGuess(d.params.materials[m]));
        }
        const float h = float(d.params.h.toDouble());
        z.radius = d.renderRadius > 0 ? float(d.renderRadius) : 0.6f * float(d.params.spacing.toDouble()) * h;
        z.scale = liquidResolutionScale(d.renderResolution);
        impl_->zones.push_back(std::move(z));
    }
}

void GameLiquidCameraZones::update(float x, float z, double seconds) {
    auto& I = *impl_;
    if (I.zones.empty()) return;
    const double tick = 1.0 / double(I.tickRate);
    I.acc += std::clamp(seconds, 0.0, 0.25);
    int ticks = 0;
    const bool first = !I.zones.front().zone.placed;
    while ((I.acc >= tick || (first && ticks == 0)) && ticks < 3) {
        if (I.acc >= tick) I.acc -= tick;
        for (auto& zn : I.zones) {
            if (zn.zone.placed) for (uint32_t k = 0; k < zn.substeps; ++k) zn.solver.step();
            zn.solver.removeOutsideLimit();
            const BasicVec3<FR> c{FR::fromDouble(x), FR{}, FR::fromDouble(z)};
            zn.zone.center = c;
            fluid::liquaZoneUpdate(zn.solver, zn.zone, c, I.waterAt(zn.zone, x, z));
        }
        ++ticks;
    }
    if (ticks == 3) I.acc = 0;
    I.lead = float(I.acc);
}

void GameLiquidCameraZones::append(LiquidSceneFrame& out) const {
    const auto& I = *impl_;
    for (const auto& zn : I.zones) {
        const auto& s = zn.solver;
        if (s.positions().empty()) continue;
        if (zn.radius >= out.radius) { out.radius = zn.radius; out.spacing = float(s.params().spacing.toDouble() * s.params().h.toDouble()); }
        out.resolutionScale = out.volumes ? std::min(out.resolutionScale, zn.scale) : zn.scale;
        const float h = float(s.params().h.toDouble()), k = I.lead * h;
        const auto& vel = s.velocities();
        const auto& mat = s.materials();
        const auto& temp = s.temperatures();
        const size_t base = out.particles.size(), n = s.positions().size();
        out.particles.resize(base + n);
        for (size_t i = 0; i < n; ++i) {
            const auto w = s.worldPosition(i);
            out.particles[base + i] = {float(w.x.toDouble()) + float(vel[i].x.toDouble()) * k,
                                       float(w.y.toDouble()) + float(vel[i].y.toDouble()) * k,
                                       float(w.z.toDouble()) + float(vel[i].z.toDouble()) * k,
                                       float(temp[i].toDouble()), zn.slot[mat[i] < zn.slot.size() ? mat[i] : 0]};
        }
        ++out.volumes;
        const float r = float(zn.zone.radius.toDouble());
        out.zones.push_back({float(zn.zone.center.x.toDouble()), float(zn.zone.center.z.toDouble()), r, std::max(0.6f, r * 0.25f)});
    }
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

bool GameLiquidsView::prepareSurface(gfx::Device& dev, const LiquidSceneFrame& frame) {
    static_assert(sizeof(render::MeshVertex)==28 && offsetof(render::MeshVertex,rgba)==24);
    if (frame.surface.empty() || frame.surfaceStart > frame.particles.size() ||
        frame.surface.size() > frame.particles.size()-frame.surfaceStart) return false;
    if (!surface_) surface_ = std::make_unique<fluid::GpuLiquaSurface>();
    fluid::GpuLiquaSurface::Output output;
    if (!surface_->encode(dev,frame.grid,frame.surface,render::rgba(38,151,202),output)) return false;
    const auto& g = frame.grid;
    if (!water_) {
        water_ = std::make_unique<render::Mesh>();
        std::fprintf(stderr,"LIQUA resident mesh: %zu particles, %ux%ux%u samples, %u index slots\n",
                     frame.surface.size(),g.nx,g.ny,g.nz,output.indexCount);
    }
    *water_ = {output.vb,output.ib,output.indexCount,g.origin,
               g.origin + render::float3{float(g.nx-1),float(g.ny-1),float(g.nz-1)}*g.step};
    return true;
}

bool GameLiquidsView::draw(render::Renderer3D& r, gfx::Device& dev, const LiquidSceneFrame& frame) {
    if (r.sceneWidth() <= 0 || r.sceneHeight() <= 0) return false;
    if (dev_ && dev_ != &dev) shutdown();   // GPU objects belong to the old device
    dev_ = &dev;
    drawWalls(r, dev, frame);
    if (frame.particles.empty()) return false;
    if (failed_) return false;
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
    {   // particle zones fade into the NEREID surface around them
        std::vector<fluid::LiquaRenderer::FadeCircle> fade;
        for (const auto& z : frame.zones) fade.push_back({z.x, z.z, z.radius, z.width});
        renderer_->setFadeCircles(fade);
    }
    renderer_->setResolutionScale(frame.resolutionScale);
    const bool resident = prepareSurface(dev,frame);
    std::span<const fluid::LiquaRenderParticle> particles(frame.particles);
    if (resident && frame.surfaceStart + frame.surface.size() < particles.size()) {
        // Put mesh water last. The original splat shader and WebGPU pack
        // stay unchanged. Thickness still sees every particle exactly once.
        const auto start = frame.surfaceStart, end = start + frame.surface.size();
        ordered_.clear();
        ordered_.reserve(particles.size());
        ordered_.insert(ordered_.end(),particles.begin(),particles.begin()+start);
        ordered_.insert(ordered_.end(),particles.begin()+end,particles.end());
        ordered_.insert(ordered_.end(),particles.begin()+start,particles.begin()+end);
        particles = ordered_;
    }
    if (!renderer_->upload(particles)) return false;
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
    if (resident && renderer_->prepare(cam, {water_->vb,water_->ib,water_->indexCount,frame.surface.size()})) {
        view::MeshObject packet;
        packet.mesh = water_.get();
        packet.world = render::mat4::identity();
        packet.flags = render::detail::kCompositeMainView;
        packet.specular = 0.95f;
        View::submitMesh(r,packet);
    } else if (!renderer_->prepare(cam)) return false;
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
    surface_.reset();
    water_.reset();
    if (renderer_) renderer_->shutdown();
    renderer_.reset();
    dev_ = nullptr;
}

} // namespace aiverse::game
