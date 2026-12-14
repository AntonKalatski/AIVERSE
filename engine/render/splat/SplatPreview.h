// CPU preview of a splat cloud (docs/splats.md, stage G5): an orbit view around the cloud's bounds, drawn
// with the CPU reference path (projection + stable sort + gather + rasterizer, the same steps the GPU twin is
// checked against) into top-down RGBA8 over a background colour. Used by the MCP splat_preview operation and
// Studio thumbnails; it is a thin composition of reference code, no new algorithm.
#pragma once
#include "engine/render/Math3D.h"
#include "engine/render/splat/SplatProject.h"
#include "engine/render/splat/SplatRender.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aiverse::render::splat {

struct SplatPreviewView {
    int width = 480, height = 320;
    float yawDeg = 30.0f, pitchDeg = 20.0f;   // orbit around the bounds centre
    float distance = 1.6f;                     // times the bounds radius
    float fovYDeg = 50.0f;
    uint32_t background = 0xff201c18u;         // RGBA8, little endian (R in the low byte)
};

struct SplatPreviewResult {
    std::vector<uint8_t> rgba;   // width * height * 4, top row first
    uint32_t visible = 0;
};

inline SplatPreviewResult renderSplatPreviewCpu(const SplatCloud& cloud, const SplatPreviewView& v) {
    SplatPreviewResult out;
    const int W = std::max(1, v.width), H = std::max(1, v.height);
    out.rgba.assign(size_t(W) * size_t(H) * 4u, 0);
    const SplatBounds b = splatBounds(cloud);
    float3 centre{0, 0, 0};
    float radius = 1.0f;
    if (b.valid) {
        centre = {0.5f * (b.lo[0] + b.hi[0]), 0.5f * (b.lo[1] + b.hi[1]), 0.5f * (b.lo[2] + b.hi[2])};
        const float dx = b.hi[0] - b.lo[0], dy = b.hi[1] - b.lo[1], dz = b.hi[2] - b.lo[2];
        radius = std::max(1e-3f, 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz));
    }
    const float yaw = v.yawDeg * 3.14159265f / 180.0f, pitch = v.pitchDeg * 3.14159265f / 180.0f;
    const float dist = std::max(0.05f, v.distance) * radius / std::tan(0.5f * v.fovYDeg * 3.14159265f / 180.0f) * 0.5f + radius;
    const float3 eye{centre.x + dist * std::cos(pitch) * std::sin(yaw), centre.y + dist * std::sin(pitch),
                     centre.z + dist * std::cos(pitch) * std::cos(yaw)};
    const mat4 view = mat4::lookAt(eye, centre, {0.0f, 1.0f, 0.0f});
    const float fy = 0.5f * float(H) / std::tan(0.5f * v.fovYDeg * 3.14159265f / 180.0f), fx = fy;
    const float cam[3] = {eye.x, eye.y, eye.z};
    const SplatViewParams p = makeSplatViewParams(view.m, cam, fx, fy, float(W), float(H), 0.01f * radius, cloud);
    const auto records = packSplatRecords(cloud);
    const auto sh = packSplatSh(cloud);
    SplatCpuProjection proj;
    projectAndSortSplatsCpu(records, sh, p, proj);
    out.visible = proj.visible;
    std::vector<SplatProjected> gathered;
    gatherSplatsCpu(proj.projected, proj.order, gathered);
    std::vector<float> img;
    rasterizeSplatsCpu(gathered, cloud.count, W, H, img);
    const float bg[3] = {float(v.background & 0xff) / 255.0f, float((v.background >> 8) & 0xff) / 255.0f,
                         float((v.background >> 16) & 0xff) / 255.0f};
    for (int y = 0; y < H; ++y) {
        const float* src = &img[size_t(H - 1 - y) * size_t(W) * 4u];   // rows bottom-up -> top-down
        uint8_t* dst = &out.rgba[size_t(y) * size_t(W) * 4u];
        for (int x = 0; x < W; ++x) {
            const float a = std::clamp(src[x * 4 + 3], 0.0f, 1.0f);
            for (int k = 0; k < 3; ++k)
                dst[x * 4 + k] = uint8_t(std::lround(std::clamp(src[x * 4 + k] + bg[k] * (1.0f - a), 0.0f, 1.0f) * 255.0f));
            dst[x * 4 + 3] = 255;
        }
    }
    return out;
}

} // namespace aiverse::render::splat
