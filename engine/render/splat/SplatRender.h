// CPU side of the splat draw (stage G3): the draw-order gather shared by both paths and the CPU
// reference rasterizer that the GPU render is compared against (render output: tolerance, see
// docs/splats.md). The rasterizer is also a software fallback for thumbnails and tests; it is not
// used per frame by the engine.
#pragma once

#include "SplatProject.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace aiverse::render::splat {

// Draw texture: RGBA32F, two texels per splat (SplatProjected a, b), rows of kSplatDrawTexWidth texels.
inline constexpr uint32_t kSplatDrawTexWidth = 4096;
inline constexpr uint32_t kSplatsPerDrawRow = kSplatDrawTexWidth / 2;
inline constexpr uint32_t kSplatDrawMaxRows = 8192;  // 16.7 M splats per drawn cloud
inline constexpr size_t kSplatDrawRowBytes = size_t(kSplatDrawTexWidth) * 16u;

inline uint32_t splatDrawRows(uint32_t count) {
    return std::max<uint32_t>(1u, (count + kSplatsPerDrawRow - 1u) / kSplatsPerDrawRow);
}

// Rank r of the back-to-front order -> projected record. Output is padded to whole rows (zero
// records have radius 0 and draw nothing). The GPU gather kernel produces the same bytes.
inline void gatherSplatsCpu(std::span<const SplatProjected> projected, std::span<const SplatSortKey> order,
                            std::vector<SplatProjected>& out) {
    const uint32_t n = uint32_t(std::min(projected.size(), order.size()));
    out.assign(size_t(splatDrawRows(n)) * kSplatsPerDrawRow, SplatProjected{});
    for (uint32_t r = 0; r < n; ++r) {
        const uint32_t idx = order[r].index;
        if (idx < projected.size()) out[r] = projected[idx];
    }
}

inline void unpackSplatRgba8(float bits, float rgba[4]) {
    uint32_t c;
    std::memcpy(&c, &bits, 4);
    for (int k = 0; k < 4; ++k) rgba[k] = float((c >> (8 * k)) & 255u) / 255.0f;
}

// Reference compositing of `count` gathered splats (back to front) into a premultiplied RGBA float
// image, rows bottom-up (pixel centre (x + 0.5, y + 0.5), the projection's pixel frame). Mirrors the
// fragment shader: power = -0.5 (A dx^2 + C dy^2) - B dx dy, alpha = min(0.99, a exp(power)),
// fragments under 1/255 discarded, quad = centre +- radius.
inline void rasterizeSplatsCpu(std::span<const SplatProjected> gathered, uint32_t count, int width, int height,
                               std::vector<float>& rgba) {
    rgba.assign(size_t(width) * size_t(height) * 4u, 0.0f);
    count = std::min<uint32_t>(count, uint32_t(gathered.size()));
    for (uint32_t r = 0; r < count; ++r) {
        const SplatProjected& s = gathered[r];
        const float radius = s.b[2];
        if (!(radius > 0.0f)) continue;
        float col[4];
        unpackSplatRgba8(s.b[3], col);
        const float sx = s.a[0], sy = s.a[1], A = s.a[2], B = s.a[3], C = s.b[0];
        const int x0 = std::max(0, int(std::ceil(sx - radius - 0.5f)));
        const int x1 = std::min(width - 1, int(std::floor(sx + radius - 0.5f)));
        const int y0 = std::max(0, int(std::ceil(sy - radius - 0.5f)));
        const int y1 = std::min(height - 1, int(std::floor(sy + radius - 0.5f)));
        for (int y = y0; y <= y1; ++y) {
            const float dy = float(y) + 0.5f - sy;
            for (int x = x0; x <= x1; ++x) {
                const float dx = float(x) + 0.5f - sx;
                const float power = -0.5f * (A * dx * dx + C * dy * dy) - B * dx * dy;
                if (power > 0.0f) continue;
                const float alpha = std::min(0.99f, col[3] * std::exp(power));
                if (alpha < kSplatMinAlpha) continue;
                float* px = &rgba[(size_t(y) * size_t(width) + size_t(x)) * 4u];
                for (int k = 0; k < 3; ++k) px[k] = col[k] * alpha + px[k] * (1.0f - alpha);
                px[3] = alpha + px[3] * (1.0f - alpha);
            }
        }
    }
}

// Reference of the depth-from-alpha pass (G6): per pixel, the smallest view depth of a splat whose own alpha
// at that pixel reaches `cut` (fragments as in rasterizeSplatsCpu), or +inf. Rows bottom-up.
inline void splatAlphaDepthCpu(std::span<const SplatProjected> gathered, uint32_t count, int width, int height,
                               float cut, std::vector<float>& depth) {
    depth.assign(size_t(width) * size_t(height), std::numeric_limits<float>::infinity());
    count = std::min<uint32_t>(count, uint32_t(gathered.size()));
    cut = std::max(cut, kSplatMinAlpha);
    for (uint32_t r = 0; r < count; ++r) {
        const SplatProjected& s = gathered[r];
        const float radius = s.b[2];
        if (!(radius > 0.0f)) continue;
        float col[4];
        unpackSplatRgba8(s.b[3], col);
        const float sx = s.a[0], sy = s.a[1], A = s.a[2], B = s.a[3], C = s.b[0];
        const int x0 = std::max(0, int(std::ceil(sx - radius - 0.5f)));
        const int x1 = std::min(width - 1, int(std::floor(sx + radius - 0.5f)));
        const int y0 = std::max(0, int(std::ceil(sy - radius - 0.5f)));
        const int y1 = std::min(height - 1, int(std::floor(sy + radius - 0.5f)));
        for (int y = y0; y <= y1; ++y) {
            const float dy = float(y) + 0.5f - sy;
            for (int x = x0; x <= x1; ++x) {
                const float dx = float(x) + 0.5f - sx;
                const float power = -0.5f * (A * dx * dx + C * dy * dy) - B * dx * dy;
                if (power > 0.0f) continue;
                if (std::min(0.99f, col[3] * std::exp(power)) < cut) continue;
                float& z = depth[size_t(y) * size_t(width) + size_t(x)];
                z = std::min(z, s.b[1]);
            }
        }
    }
}

} // namespace aiverse::render::splat
