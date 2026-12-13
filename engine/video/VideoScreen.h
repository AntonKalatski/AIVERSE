// REEL in-world screens (docs/video.md, stage V2): show a video texture on one material of a model, as its base
// colour and emission, so the screen glows like a display in any lighting. The texture is borrowed (the
// VideoSystem/VideoTexture owns it); the model only references it through a runtime image.
#pragma once
#include "engine/render/Model.h"
#include <string>

namespace aiverse::video {

inline std::string videoScreenImageName(int materialIndex) { return "#video/screen/" + std::to_string(materialIndex); }

// Finds or adds the borrowed runtime image `name` on `model` and points it at `tex`. Returns its index; `added`
// tells whether the image table grew (the caller marks the model's materials changed then).
inline int videoScreenImage(render::Model& model, const std::string& name, gfx::TextureHandle tex, int width, int height,
                            bool* added = nullptr) {
    int index = -1;
    for (size_t i = 0; i < model.images.size(); ++i) if (model.images[i].name == name) { index = int(i); break; }
    if (added) *added = index < 0;
    if (index < 0) {
        render::Image img;
        img.name = name;
        img.borrowedTexture = true;
        img.repeat = false;
        model.images.push_back(std::move(img));
        index = int(model.images.size() - 1);
    }
    render::Image& img = model.images[size_t(index)];
    img.tex = tex; img.width = width; img.height = height;
    return index;
}

// Makes `m` show image `index` as its base colour and emission. Returns whether anything changed.
inline bool applyVideoScreen(render::Material& m, int index, float glow = 1.0f, float base = 0.04f) {
    const bool changed = m.baseTex != index || m.emissiveTex != index;
    render::setImportedMaterialImage(m, &render::Material::baseTex, index);
    render::setImportedMaterialImage(m, &render::Material::emissiveTex, index);
    m.baseColor = {base, base, base, 1.0f};
    m.emissive = {glow, glow, glow};
    m.emissiveStrength = 1.0f;
    m.vertexColors = false;
    return changed;
}

// Binds `tex` (width x height) to material `materialIndex` of the model itself (every instance shows it; for one
// entity among many sharing a model, the game view keeps per-entity materials: GameView::setEntityScreen).
// `glow` scales the emission (1 = the picture's own brightness); `base` is the unlit surface colour under the
// picture (a dark screen). Returns false for a bad index. Call again when the handle changes (a resized clip);
// content updates need no call.
inline bool bindVideoScreen(render::Model& model, int materialIndex, gfx::TextureHandle tex, int width, int height,
                            float glow = 1.0f, float base = 0.04f) {
    if (materialIndex < 0 || size_t(materialIndex) >= model.materials.size()) return false;
    bool added = false;
    const gfx::TextureHandle before = [&] {
        for (const auto& i : model.images) if (i.name == videoScreenImageName(materialIndex)) return i.tex;
        return gfx::TextureHandle{};
    }();
    const int index = videoScreenImage(model, videoScreenImageName(materialIndex), tex, width, height, &added);
    const bool changed = applyVideoScreen(model.materials[size_t(materialIndex)], index, glow, base);
    if (added || changed || before != tex) model.markMaterialChanged();
    return true;
}

// Removes the binding (the material keeps its other textures; base/emissive textures are cleared).
inline void unbindVideoScreen(render::Model& model, int materialIndex) {
    if (materialIndex < 0 || size_t(materialIndex) >= model.materials.size()) return;
    const std::string name = videoScreenImageName(materialIndex);
    for (size_t i = 0; i < model.images.size(); ++i)
        if (model.images[i].name == name) {
            model.images[i].tex = {};
            render::Material& m = model.materials[size_t(materialIndex)];
            if (m.baseTex == int(i)) render::setImportedMaterialImage(m, &render::Material::baseTex, -1);
            if (m.emissiveTex == int(i)) render::setImportedMaterialImage(m, &render::Material::emissiveTex, -1);
            m.emissive = {0, 0, 0};
            model.markMaterialChanged();
            return;
        }
}

} // namespace aiverse::video
