#pragma once
// 3D fog of war (optional, rules/game.json fogOfWar.volume, off by default): one PRISMA LocalFog volume over the
// map whose density follows the fog-of-war field (never seen: full, remembered: `explored`, in sight: clear).
// Rendering only: the field is the view's faded/blurred copy of the viewer's vision; the simulation is unchanged.
// Draws on HDR frames (PRISMA Medium+ with HDR); elsewhere the flat look of VisibilityField is all there is.
// docs/fog-of-war.md "3D fog".
#include "engine/render/Prisma.h"
#include "engine/view/VisibilityField.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace aiverse::view {

inline constexpr uint32_t kFogOfWarVolumeId = 0xF0610u;   // reserved LocalFog volume id

// Ground heights for the layer (relief maps): an R8 texture of corner heights, normalised to [min, max], so the
// shroud / cloud bank is measured from the ground at every point. Rebuilt when the heights change (checked at
// most every `checkEvery` calls: terrain edits show up within a second). Flat maps: keep it empty.
class FogGroundHeights {
public:
    // corners: (w+1)*(h+1) heights in world units at cell corners, row-major; empty = flat (drops the texture).
    void update(gfx::Device& dev, const std::vector<float>& corners, int w, int h, int checkEvery = 60) {
        if (corners.empty() || w <= 0 || h <= 0 || corners.size() != size_t(w + 1) * size_t(h + 1)) { shutdown(dev); return; }
        if (tex_.valid() && w == w_ && h == h_ && ++calls_ < checkEvery) return;
        calls_ = 0;
        uint64_t sig = 1469598103934665603ull;
        for (float c : corners) { uint32_t b; std::memcpy(&b, &c, 4); sig = (sig ^ b) * 1099511628211ull; }
        if (tex_.valid() && w == w_ && h == h_ && sig == sig_) return;
        float lo = corners[0], hi = corners[0];
        for (float c : corners) { lo = std::min(lo, c); hi = std::max(hi, c); }
        std::vector<uint8_t> px(corners.size());
        const float range = std::max(hi - lo, 1e-4f);
        for (size_t i = 0; i < corners.size(); ++i) px[i] = uint8_t(std::lround(std::clamp((corners[i] - lo) / range, 0.0f, 1.0f) * 255.0f));
        gfx::TextureDesc td;
        td.width = w + 1; td.height = h + 1; td.format = gfx::PixelFormat::R8; td.filter = gfx::Filter::Linear;
        td.data = px.data(); td.label = "fog of war ground heights";
        gfx::TextureHandle next = dev.createTexture(td);
        if (!next.valid()) return;                                   // keep the previous one
        shutdown(dev);
        tex_ = next; w_ = w; h_ = h; sig_ = sig; min_ = lo; range_ = hi - lo;
    }
    // Old frames may still sample the texture: wait for the GPU before releasing it (rare: map change / edit).
    void shutdown(gfx::Device& dev) {
        if (tex_.valid()) { dev.waitForResourceIdle(); dev.destroyTexture(tex_); }
        tex_ = {}; w_ = h_ = 0; sig_ = 0;
    }
    void apply(render::FogFieldMask& m) const {
        if (!tex_.valid()) return;
        // corner (x, z) sits at world (x, z): texel centres at corner positions
        m.ground = tex_;
        m.groundOriginX = -0.5f; m.groundOriginZ = -0.5f;
        m.groundSizeX = float(w_ + 1); m.groundSizeZ = float(h_ + 1);
        m.groundMin = min_; m.groundRange = range_;
    }
    bool valid() const { return tex_.valid(); }
    float minHeight() const { return min_; }
    float maxHeight() const { return min_ + range_; }
private:
    gfx::TextureHandle tex_{};
    int w_ = 0, h_ = 0, calls_ = 0;
    uint64_t sig_ = 0;
    float min_ = 0, range_ = 0;
};

// Call each frame after the view updated the field, before PRISMA resolves the frame. `active` false (planets,
// spectators without fog, the look's volume off) removes the layer. groundY: world height of the map floor.
inline void applyFogVolume(render::Prisma& prisma, const VisibilityField& field, bool active, float groundY = 0,
                           const FogGroundHeights* ground = nullptr) {
    const auto& V = field.look().volume;
    const bool on = active && field.look().show && V.enabled && field.texture().valid() &&
                    field.width() > 0 && field.height() > 0;
    if (!on) {
        if (prisma.localFog().removeVolume(kFogOfWarVolumeId)) prisma.setLocalFogMask({});
        return;
    }
    const float w = float(field.width()), h = float(field.height());
    const bool relief = ground && ground->valid();
    const float lowY = relief ? ground->minHeight() : groundY, highY = relief ? ground->maxHeight() : groundY;
    render::FogVolume v;
    v.id = kFogOfWarVolumeId;
    v.region.shape = render::FogShape::Obb;
    // The field sets the local top of the layer (bank): full height over never seen, `explored` of it over
    // remembered ground, sloping to the ground at the sight edge. Billows reach 1.4x the height.
    v.region.center = {w * 0.5f, (lowY + highY + V.height * 1.4f) * 0.5f, h * 0.5f};
    // Endless: the box reaches kFogOfWarMargin past every map edge; out there the mask reads unexplored.
    v.region.halfExtents = {w * 0.5f + kFogOfWarMargin, (highY - lowY + V.height * 1.5f) * 0.5f,
                            h * 0.5f + kFogOfWarMargin};
    v.region.feather = 0.3f;
    v.density = V.density;
    v.color = {V.color[0], V.color[1], V.color[2]};
    v.fieldMask = true;
    auto& s = v.structure;
    s.amount = 0.55f;                                            // texture inside the bank, not holes through it
    s.scale = {V.scale, std::max(0.1f, V.scale * 0.6f), V.scale};
    s.coverage = V.coverage;
    s.softness = V.softness;
    s.heightBase = groundY;
    s.heightFalloff = 0;                                         // the bank shape gives the top
    s.heightVariation = 0;
    s.warp = 0.7f;
    s.edgeErosion = 0;
    s.wind = {V.wind[0], 0, V.wind[1]};
    if (!prisma.localFog().upsert(v)) return;                    // all eight project volumes in use
    render::FogFieldMask m;
    m.field = field.texture();
    m.originX = 0; m.originZ = 0; m.sizeX = w; m.sizeZ = h;      // one texel per cell, world = cells
    m.unexplored = 1; m.explored = V.explored; m.visible = 0;
    m.groundY = groundY; m.height = V.height; m.softTop = 0.3f; m.billow = 0.8f; m.billowScale = V.scale;
    if (V.style == VisibilityLook::Volume::Shroud) {             // low dark layer + smoke on the sight edge
        m.shroud = true; m.edge = V.edge; m.edgeWidth = 0.15f;
        v.region.center.y = (lowY + highY + V.height * 2.0f) * 0.5f;   // box covers the edge smoke (1.8x the layer)
        v.region.halfExtents.y = (highY - lowY + V.height * 2.2f) * 0.5f;
        s.amount = 0.6f;                                         // drifting smoke, animated by the wind
        s.scale = {V.scale, std::max(0.1f, V.scale * 0.5f), V.scale};
        s.warp = 1.0f;
        if (!prisma.localFog().upsert(v)) return;
    }
    if (relief) ground->apply(m);                                 // measured from the relief at every point
    prisma.setLocalFogMask(m);
    render::LocalFogSettings settings = prisma.localFogSettings();
    if (!settings.enabled) {                                     // the project has no local fog of its own: ours
        settings.enabled = true;
        settings.ambient = V.ambient;
        settings.anisotropy = V.style == VisibilityLook::Volume::Shroud ? 0.1f : 0.45f;   // clouds: silver tops
        settings.selfShadow = V.selfShadow;
        settings.shadowDistance = std::max(4.0f, V.height * 2.5f);
        prisma.setLocalFog(settings);
    }
}

} // namespace aiverse::view
