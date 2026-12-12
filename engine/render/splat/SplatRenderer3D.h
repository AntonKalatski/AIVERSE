// Renderer3D glue for the splat draw. Call drawSplats() after Renderer3D::beginScene() and before
// render(): it prepares the draw order now (outside passes) and registers the instanced draw as a
// custom draw (main pass, after opaque and translucent meshes, before PRISMA), so meshes occlude the
// scan through the depth test and lights, characters and effects drawn as meshes sit inside it.
#pragma once

#include "SplatRenderer.h"
#include "engine/render/Renderer3D.h"

namespace aiverse::render::splat {

// The view Renderer3D::beginScene() set up (same projection formula, jitter and lens shift included).
inline SplatDrawView splatDrawView(const Renderer3D& r) {
    SplatDrawView v;
    const Camera3D& cam = r.camera();
    v.width = r.sceneWidth();
    v.height = r.sceneHeight();
    const float aspect = v.height > 0 ? float(v.width) / float(v.height) : 1.0f;
    v.view = cam.view();
    v.proj = cam.proj(aspect, r.clipDepthZeroToOne());
    v.eye = cam.eye();
    v.nearCull = cam.zNear;
    return v;
}

// `renderer` and `inst` must stay alive until Renderer3D::render() has run.
inline bool drawSplats(Renderer3D& r, SplatRenderer& renderer, SplatDrawInstance& inst, const mat4& model) {
    if (!renderer.prepare(inst, splatDrawView(r), model)) return false;
    r.drawCustom([&renderer, &inst](gfx::Device&) { renderer.draw(inst); });
    return true;
}

} // namespace aiverse::render::splat
