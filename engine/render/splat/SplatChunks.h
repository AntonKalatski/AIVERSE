// Splat chunks (stage G4): the cloud is drawn in a spatial order, 256 splats per chunk (Morton order of
// the centres), most important splats first inside each chunk (opacity times projected area of the
// largest axes). Each chunk keeps a bounding sphere that covers the 3-sigma extent of its splats.
// Per view, a chunk outside the frustum draws nothing and a small (distant) chunk draws only its
// first k splats (LOD by importance prefix, k ~ lodBias x pixel radius^2, at least kSplatLodMinCount).
// The per-view test runs inside
// the projection twin (SplatProject.h / GpuSplatProject.h), so it has no separate GPU kernel.
//
// GPU-TWIN: exempt — the chunk order is built once per cloud when it is loaded or converted
// (rare, load-time code); the per-frame chunk test is part of the render.splat_project twin.
#pragma once

#include "SplatCloud.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <vector>

namespace aiverse::render::splat {

inline constexpr uint32_t kSplatChunkShift = 8;
inline constexpr uint32_t kSplatChunkSize = 1u << kSplatChunkShift;   // splats per chunk
inline constexpr uint32_t kSplatLodMinCount = 16;                      // splats a visible chunk always keeps

struct SplatChunk {
    float centre[3] = {0, 0, 0};
    float radius = 0;          // covers every splat centre plus 3 x its largest sigma
    uint32_t first = 0, count = 0;
};

struct SplatChunkOrder {
    std::vector<uint32_t> order;   // draw position -> source splat index
    std::vector<SplatChunk> chunks;
};

namespace chunk_detail {
inline uint32_t spread10(uint32_t v) {
    v &= 1023u;
    v = (v | (v << 16)) & 0x030000FFu;
    v = (v | (v << 8)) & 0x0300F00Fu;
    v = (v | (v << 4)) & 0x030C30C3u;
    v = (v | (v << 2)) & 0x09249249u;
    return v;
}
} // namespace chunk_detail

inline float splatImportance(const SplatCloud& c, uint32_t i) {
    float s[3] = {c.scale[size_t(i) * 3], c.scale[size_t(i) * 3 + 1], c.scale[size_t(i) * 3 + 2]};
    std::sort(s, s + 3);
    return c.opacity[i] * s[1] * s[2];   // opacity x area of the two largest axes
}

// Deterministic: same cloud -> same order (stable sorts, ties by source index).
inline SplatChunkOrder buildSplatChunkOrder(const SplatCloud& c) {
    SplatChunkOrder out;
    const uint32_t n = c.count;
    out.order.resize(n);
    std::iota(out.order.begin(), out.order.end(), 0u);
    if (!n) return out;
    const SplatBounds b = splatBounds(c);
    float ext[3], inv[3];
    for (int k = 0; k < 3; ++k) {
        ext[k] = std::max(b.hi[size_t(k)] - b.lo[size_t(k)], 1e-6f);
        inv[k] = 1023.0f / ext[k];
    }
    std::vector<uint32_t> code(n);
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t q[3];
        for (int k = 0; k < 3; ++k) {
            const float v = (c.position[size_t(i) * 3 + size_t(k)] - b.lo[size_t(k)]) * inv[k];
            q[k] = uint32_t(std::clamp(v, 0.0f, 1023.0f));
        }
        code[i] = chunk_detail::spread10(q[0]) | chunk_detail::spread10(q[1]) << 1 | chunk_detail::spread10(q[2]) << 2;
    }
    std::stable_sort(out.order.begin(), out.order.end(), [&](uint32_t x, uint32_t y) { return code[x] < code[y]; });
    const uint32_t chunkCount = (n + kSplatChunkSize - 1) / kSplatChunkSize;
    out.chunks.resize(chunkCount);
    for (uint32_t ch = 0; ch < chunkCount; ++ch) {
        SplatChunk& k = out.chunks[ch];
        k.first = ch * kSplatChunkSize;
        k.count = std::min(kSplatChunkSize, n - k.first);
        auto begin = out.order.begin() + k.first, end = begin + k.count;
        std::stable_sort(begin, end, [&](uint32_t x, uint32_t y) { return splatImportance(c, x) > splatImportance(c, y); });
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (auto it = begin; it != end; ++it)
            for (int a = 0; a < 3; ++a) {
                lo[a] = std::min(lo[a], c.position[size_t(*it) * 3 + size_t(a)]);
                hi[a] = std::max(hi[a], c.position[size_t(*it) * 3 + size_t(a)]);
            }
        for (int a = 0; a < 3; ++a) k.centre[a] = 0.5f * (lo[a] + hi[a]);
        float r = 0;
        for (auto it = begin; it != end; ++it) {
            const size_t i = *it;
            float d2 = 0;
            for (int a = 0; a < 3; ++a) { const float d = c.position[i * 3 + size_t(a)] - k.centre[a]; d2 += d * d; }
            const float sigma = std::max({c.scale[i * 3], c.scale[i * 3 + 1], c.scale[i * 3 + 2]});
            r = std::max(r, std::sqrt(d2) + 3.0f * sigma);
        }
        k.radius = r * 1.0001f + 1e-6f;   // float slack: the sphere must contain what it bounds
    }
    return out;
}

} // namespace aiverse::render::splat
