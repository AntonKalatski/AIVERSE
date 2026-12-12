#pragma once
// Model texture memory budget (issue #484: keep a working lower tier when memory is limited). Before the first
// upload, estimate the GPU bytes of a loaded Model's images and, when they exceed a budget, lower the largest
// RGBA8 images by halving (2x2 box filter, the same reduction as the VT coarse fallback in Model.cpp) until the
// estimate fits. The reduced image replaces the source in the Model before uploadModel creates its texture, so a
// texture is never bound before its mip chain exists (createTexture builds level 0 and the mips in one call).
// KTX2 / DDS block-compressed images, HDR radiance and textures already on the GPU are left alone and reported.
// GPU-TWIN: exempt — load-time asset preparation, once per image before upload (docs/agents/render-resources.md).
#include "Model.h"
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace aiverse::render {

struct ModelTextureBudgetReport {
    uint64_t budgetBytes = 0;
    uint64_t estimatedBytesBefore = 0, estimatedBytesAfter = 0;   // RGBA8 with a full mip chain (x 4/3); blocks as stored
    int maxDimension = 0;                                         // 0: no reduction was needed
    size_t images = 0, reduced = 0, compressedKept = 0, notReducible = 0;
    std::string reason;                                           // why reduced / why it still does not fit, "" when fits
    struct Entry { std::string name; int width = 0, height = 0, sourceWidth = 0, sourceHeight = 0; uint64_t bytes = 0; bool compressed = false; };
    std::vector<Entry> largest;                                   // up to 8, by bytes after the budget
};

inline uint64_t modelImageGpuBytes(const Image& img) {
    if(img.compressed && !img.compressed->levels.empty()) {
        uint64_t s = 0; for(const auto& level : img.compressed->levels) s += level.size(); return s;
    }
    if(img.width <= 0 || img.height <= 0) return 0;
    const uint64_t texel = img.importedLinearRadiance ? 8u : 4u;
    const uint64_t base = uint64_t(img.width) * uint64_t(img.height) * texel;
    return img.nearest ? base : base + base / 3u;   // mip chain
}

// One 2x2 box reduction of RGBA8 pixels; odd edges repeat the last texel.
inline std::vector<uint8_t> halveRgba8(const std::vector<uint8_t>& src, int width, int height, int& outW, int& outH) {
    outW = std::max(1, (width + 1) / 2); outH = std::max(1, (height + 1) / 2);
    std::vector<uint8_t> dst(size_t(outW) * size_t(outH) * 4u);
    for(int y = 0; y < outH; ++y)
        for(int x = 0; x < outW; ++x) {
            uint32_t channel[4] = {};
            for(int dy = 0; dy < 2; ++dy)
                for(int dx = 0; dx < 2; ++dx) {
                    const int sx = std::min(width - 1, x * 2 + dx), sy = std::min(height - 1, y * 2 + dy);
                    const size_t pos = (size_t(sy) * size_t(width) + size_t(sx)) * 4u;
                    for(int c = 0; c < 4; ++c) channel[c] += src[pos + size_t(c)];
                }
            const size_t at = (size_t(y) * size_t(outW) + size_t(x)) * 4u;
            for(int c = 0; c < 4; ++c) dst[at + size_t(c)] = uint8_t((channel[c] + 2u) / 4u);
        }
    return dst;
}

inline bool modelImageReducible(const Image& img) {
    if(img.tex.valid() || img.borrowedTexture || img.textureCache || img.importedLinearRadiance || img.virtualFallbackMaxDimension > 0) return false;
    if(img.compressed && !img.compressed->levels.empty()) return false;
    const auto& pixels = img.sharedRgba ? *img.sharedRgba : img.rgba;
    return img.width > 0 && img.height > 0 && pixels.size() == size_t(img.width) * size_t(img.height) * 4u;
}

// Applies the budget to every model (all share it). budgetBytes 0: only measures. Call before uploadModel.
inline ModelTextureBudgetReport applyModelTextureBudget(const std::vector<Model*>& models, uint64_t budgetBytes) {
    ModelTextureBudgetReport r; r.budgetBytes = budgetBytes;
    std::vector<Image*> all;
    for(Model* m : models) if(m) for(auto& img : m->images) all.push_back(&img);
    std::vector<std::pair<int, int>> source;
    for(Image* img : all) {
        r.estimatedBytesBefore += modelImageGpuBytes(*img); source.push_back({img->width, img->height});
        if(img->compressed && !img->compressed->levels.empty()) ++r.compressedKept;
        else if(!modelImageReducible(*img)) ++r.notReducible;
    }
    r.images = all.size();
    uint64_t total = r.estimatedBytesBefore;
    if(budgetBytes > 0 && total > budgetBytes) {
        // Lower the cap one power of two at a time; each step halves every reducible image above it.
        int cap = 1; for(Image* img : all) if(modelImageReducible(*img)) cap = std::max(cap, std::max(img->width, img->height));
        while(total > budgetBytes && cap > 64) {
            cap = std::max(64, cap / 2);
            for(Image* img : all) {
                if(!modelImageReducible(*img) || std::max(img->width, img->height) <= cap) continue;
                const auto& pixels = img->sharedRgba ? *img->sharedRgba : img->rgba;
                std::vector<uint8_t> cur(pixels.begin(), pixels.end());
                int w = img->width, h = img->height;
                total -= modelImageGpuBytes(*img);
                while(std::max(w, h) > cap) { int nw, nh; cur = halveRgba8(cur, w, h, nw, nh); w = nw; h = nh; }
                img->sharedRgba.reset(); img->rgba = std::move(cur); img->width = w; img->height = h;
                img->sourcePixelGeneration.reset(); img->invalidateRayAlphaCoverage();
                total += modelImageGpuBytes(*img);
            }
            r.maxDimension = cap;
        }
        for(size_t i = 0; i < all.size(); ++i) if(all[i]->width != source[i].first) ++r.reduced;
        r.reason = total > budgetBytes
            ? "over budget after reducing RGBA8 images to 64 px: compressed / HDR images or geometry dominate"
            : "RGBA8 images reduced to fit the texture budget";
    }
    r.estimatedBytesAfter = total;
    std::vector<size_t> order(all.size());
    for(size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return modelImageGpuBytes(*all[a]) > modelImageGpuBytes(*all[b]); });
    for(size_t k = 0; k < std::min<size_t>(8, order.size()); ++k) {
        const Image& img = *all[order[k]];
        r.largest.push_back({img.name, img.width, img.height, source[order[k]].first, source[order[k]].second,
                             modelImageGpuBytes(img), bool(img.compressed && !img.compressed->levels.empty())});
    }
    return r;
}
}  // namespace aiverse::render
