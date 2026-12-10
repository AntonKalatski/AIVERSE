#pragma once
// aiverse_tests helpers: texture atlas test images and configs.
#include "UnitTests.h"
#include "tools/atlas/AtlasBuild.h"
namespace {
// Opaque blob of `w x h` inside a transparent canvas at (ox, oy); `seed` varies the pixels.
inline aiverse::atlas::Image atlasTestImage(int cw, int ch, int ox, int oy, int w, int h, uint32_t seed, bool opaqueCanvas = false) {
    aiverse::atlas::Image img;
    img.width = cw; img.height = ch;
    img.rgba.assign(size_t(cw) * size_t(ch) * 4, 0);
    uint32_t s = seed * 2654435761u + 1;
    for (int y = 0; y < ch; ++y)
        for (int x = 0; x < cw; ++x) {
            bool in = x >= ox && y >= oy && x < ox + w && y < oy + h;
            if (!in && !opaqueCanvas) continue;
            s = s * 1664525u + 1013904223u;
            uint8_t* p = img.px(x, y);
            p[0] = uint8_t(s >> 24); p[1] = uint8_t(x * 7 + seed); p[2] = uint8_t(y * 5); p[3] = in && !opaqueCanvas ? uint8_t(128 + (s >> 25)) : 255;
        }
    return img;
}
inline aiverse::atlas::SourceImage atlasSrc(const std::string& path, const aiverse::atlas::Image& img) { return {path, aiverse::atlas::encodePng(img)}; }
inline aiverse::atlas::AtlasConfig atlasCfg(const std::string& json, const std::string& profile = "linux") {
    return aiverse::atlas::AtlasConfig::fromGame(aiverse::Json::parse(json), profile);
}
inline bool sameImage(const aiverse::atlas::Image& a, const aiverse::atlas::Image& b) { return a.width == b.width && a.height == b.height && a.rgba == b.rgba; }
} // namespace
