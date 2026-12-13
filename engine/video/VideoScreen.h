// REEL in-world screens (docs/video.md, stage V2): show a video texture on one material of a model, as its base
// colour and emission, so the screen glows like a display in any lighting. The texture is borrowed (the
// VideoSystem/VideoTexture owns it); the model only references it through a runtime image.
#pragma once
#include "engine/render/Model.h"
#include <string>

namespace aiverse::video {

inline std::string videoScreenImageName(int materialIndex) { return "#video/screen/" + std::to_string(materialIndex); }

// Binds `tex` (width x height) to material `materialIndex`. `glow` scales the emission (1 = the picture's own
// brightness); `base` is the unlit surface colour under the picture (a dark screen). Returns false for a bad index.
// Call again when the handle changes (a resized clip); content updates need no call.
inline bool bindVideoScreen(render::Model& model, int materialIndex, gfx::TextureHandle tex, int width, int height,
                            float glow = 1.0f, float base = 0.04f) {
    if (materialIndex < 0 || size_t(materialIndex) >= model.materials.size()) return false;
    const std::string name = videoScreenImageName(materialIndex);
    int index = -1;
    for (size_t i = 0; i < model.images.size(); ++i) if (model.images[i].name == name) { index = int(i); break; }
    if (index < 0) {
        render::Image img;
        img.name = name;
        img.borrowedTexture = true;
        img.repeat = false;
        model.images.push_back(std::move(img));
        index = int(model.images.size() - 1);
    }
    render::Image& img = model.images[size_t(index)];
    render::Material& m = model.materials[size_t(materialIndex)];
    const bool changed = img.tex != tex || m.baseTex != index || m.emissiveTex != index;
    img.tex = tex; img.width = width; img.height = height;
    render::setImportedMaterialImage(m, &render::Material::baseTex, index);
    render::setImportedMaterialImage(m, &render::Material::emissiveTex, index);
    m.baseColor = {base, base, base, 1.0f};
    m.emissive = {glow, glow, glow};
    m.emissiveStrength = 1.0f;
    m.vertexColors = false;
    if (changed) model.markMaterialChanged();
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
