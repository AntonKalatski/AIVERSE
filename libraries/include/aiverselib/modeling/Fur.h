// FUR authoring kernel. The undercoat is integrated in linear light before encoding
// a tileable opaque base texture. Runtime cost is independent of fiber density.
#pragma once
#include "TextureBake.h"

namespace aiverse::modeling {

struct alignas(16) FurTile {
    uint32_t size = 256, columns = 64, rows = 12, seed = 7;
    float density = .8f, comb = .35f, variation = .6f, style = 0;
    float occlusion = 0, reserved[3]{};
};
struct FurSample {
    float tone, coverage, slopeX, slopeY;
};
static_assert(sizeof(FurTile) == 48 && sizeof(FurSample) == 16);

inline bool validFurTile(const FurTile& t) {
    return (t.size == 64 || t.size == 128 || t.size == 256 || t.size == 512) &&
           t.columns >= 8 && t.columns <= t.size / 2 && t.rows >= 2 && t.rows <= t.size / 4 &&
           t.density >= 0 && t.density <= 1 && t.comb >= -1 && t.comb <= 1 &&
           t.occlusion >= 0 && t.occlusion <= 1 && t.variation >= 0 && t.variation <= 1 && (t.style == 0 || t.style == 1 || t.style == 2 || t.style == 3);
}

// Periodic, signed value noise. Stretch the noise along growth to group adjacent hairs.
inline float furNoise(float x, float y, uint32_t cols, uint32_t rows, uint32_t seed) {
    x *= cols;
    y *= rows;
    const int a = int(std::floor(x)), b = int(std::floor(y));
    x -= float(a);
    y -= float(b);
    x *= x * (3 - 2*x);
    y *= y * (3 - 2*y);
    auto sample = [&](int i, int j) {
        const auto key = (uint32_t(j + int(rows)) % rows) * cols + uint32_t(i + int(cols)) % cols;
        return float(bake_detail::hash(key ^ seed) >> 8) / 8388608.f - 1.f;
    };
    return (1-y)*((1-x)*sample(a,b) + x*sample(a+1,b)) + y*((1-x)*sample(a,b+1) + x*sample(a+1,b+1));
}

// Two distances per azimuth. For a cosine-weighted hemisphere, a horizon
// at elevation a hides sin(a)^2 of that sector. Work directly with tan(a).
inline float furHorizon(float x, float y, float dx, float dy, float height, uint32_t seed) {
    const float a = furNoise(x+dx, y+dy, 22, 6, seed) - height;
    const float b = furNoise(x+3*dx, y+3*dy, 22, 6, seed) - height;
    const float slope = std::max(0.f, std::max(3.6f*a, 1.2f*b));
    return slope*slope/(1.f+slope*slope);
}

// UV cell coordinates. The three lanes have different lengths and pigmentation.
// Total optical depth resolves overlaps without a draw or a sort per fiber.
inline FurSample furPoint(const FurTile& t, float x, float y) {
    float shade = 1, hidden = 0, bendX = 0, bendY = 0;
    float lock = 0, fine = 0;
    if (t.style > 0) {
        const float u = x / t.columns, v = y / t.rows;
        const float drift = furNoise(u,v,5,4,t.seed+7) + .28f*furNoise(u,v,14,9,t.seed+12);
        const float bend = (t.style == 3 ? .058f : .024f)*drift;
        const float s = u + bend;
        const float grouped = furNoise(s,v,22,6,t.seed+23);
        const float strength = t.occlusion*t.density;
        if (strength > 0) {
            const float left = furHorizon(s,v,-.014f,0,grouped,t.seed+23);
            const float right = furHorizon(s,v,.014f,0,grouped,t.seed+23);
            const float down = furHorizon(s,v,0,-.038f,grouped,t.seed+23);
            const float up = furHorizon(s,v,0,.038f,grouped,t.seed+23);
            hidden = strength*(.34f*(left+right) + .16f*(down+up));
            bendX = strength*(left-right);
            bendY = .55f*strength*(down-up);
        }
        const float strands = furNoise(s+.005f*grouped,v,73,11,t.seed+47);
        lock = .56f*grouped + .44f*strands;
        fine = furNoise(s+.004f*strands,v,196,19,t.seed+92);
        x = (s + .0045f*grouped) * t.columns;
        y += .55f*strands;
        if (t.style == 2) {
            const float spot = furNoise(u+.4f*bend,v,7,5,t.seed+61) + .21f*lock + .13f*fine;
            shade = .028f + .972f*std::clamp(.85f - 3.2f*spot, 0.f, 1.f);
        }
    }
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    float depth = 0, pigment = 0, slope = 0, along = 0;
    for (int j = iy - 1; j <= iy + 1; ++j) {
        const uint32_t row = uint32_t(j + 2*int(t.rows)) % t.rows;
        for (int i = ix - 1; i <= ix + 1; ++i) {
            const uint32_t col = uint32_t(i + 2*int(t.columns)) % t.columns;
            for (uint32_t lane = 0; lane < 3; ++lane) {
                const uint32_t h = bake_detail::hash(t.seed ^ ((row * t.columns + col) * 3u + lane));
                const float alongHair = t.style > 0 ? .9f + .54f * float(h >> 24) / 255.f : 1.25f + .5f * float(h >> 24) / 255.f;
                const float v = (y - float(j) - .1f - .8f * float(h & 255) / 255.f) * alongHair;
                if (std::abs(v) >= 1) continue;
                const float lean = t.comb * .45f + (float((h >> 16) & 255) / 255.f - .5f) * (t.style > 0 ? 1.34f : .52f);
                const float curve = t.style > 0 ? .24f*float(int(lane)-1)*(1.f-v*v) : 0.f;
                const float u = x - float(i) - .1f - .8f * float((h >> 8) & 255) / 255.f - lean * v - curve;
                const float width = t.style > 0 ? (.13f + .13f*t.density)*(1.f-v*v) : (.16f + .14f * t.density) * (1.f - v * v);
                if (std::abs(u) >= width) continue;
                const float r = u / width;
                const float w = (1.f - r * r) * (1.f - v * v) * t.density * 3.f;
                const float tint = .75f + .22f * v + t.variation * (float(h >> 24) / 255.f - .5f) * .5f;
                const float luster = float((h >> 3) & 255) / 255.f;
                depth += w;
                pigment += w * (t.style > 0 ? (.38f + .24f*v + t.variation*(luster*luster-.33f)) : std::clamp(tint, .2f, 1.f));
                slope += w * r;
                along += w * (v * .25f - r * lean);
            }
        }
    }
    const float coverage = 1.f - std::exp(-depth);
    const float scale = coverage / std::max(depth, 1.e-6f);
    float tone = .32f * (1.f - coverage) + pigment * scale;
    if (t.style > 0) {
        const float value = .075f*(1.f-coverage) + pigment*scale;
        const float shadow = .66f + t.variation*(.5f*lock + .25f*fine);
        tone = shade*(.038f + 1.82f*std::max(.02f,value)*shadow*shadow);
    }
    tone = std::clamp(tone, 0.f, 1.f);
    return {tone*(1-hidden), coverage, slope * scale + bendX, along * scale + bendY};
}

inline FurSample furTexel(const FurTile& t, uint32_t index) {
    FurSample avg{};
    for (uint32_t k = 0; k < 4; ++k) {
        const float u = (float(index % t.size) + .25f + .5f * float(k & 1u)) / float(t.size);
        const float v = (float(index / t.size) + .25f + .5f * float(k >> 1u)) / float(t.size);
        const auto s = furPoint(t, u * t.columns, v * t.rows);
        avg.tone += .25f * s.tone;
        avg.coverage += .25f * s.coverage;
        avg.slopeX += .25f * s.slopeX;
        avg.slopeY += .25f * s.slopeY;
    }
    return avg;
}
} // namespace aiverse::modeling
