#pragma once
#include "engine/fluid/GpuLiquaSurface.h"
#include <cstdio>

namespace aiverse::fluid::test {
// Read back the actual vertex and index streams consumed by View, including
// the unused slots. Exercise growth and then shrink on the same buffers.
inline bool checkLiquaSurface(gfx::Device& d) {
    if (!spatial::gpuKernelSupported(d,4)) {
        std::puts("LIQUA resident geometry SKIP (no four-buffer compute)");
        return true;
    }
    GpuLiquaSurface surface;
    constexpr uint32_t color = 0xffca9726;
    struct Vertex { render::float3 pos, normal; uint32_t rgba; };
    static_assert(sizeof(Vertex)==28);
    const std::vector<LiquaMeshParticle> particles{
        {{-0.18f,0.02f,0},0.48f,{1.f,0.15f,-0.3f},0.9f},
        {{0.22f,0.005f,0.03f},0.42f,{-0.05f,2.f,0.1f},1.f},
        {{0.09f,0.04f,0.14f},0.4f,{},0.f}};
    for (uint32_t count : {1u,3u,1u}) {
        LiquaMeshGrid g{count==3 ? 17u : 16u,15,13,{-1.f,-0.875f,-0.75f},0.125f,0.231f};
        std::span<const LiquaMeshParticle> points(particles.data(),count);
        LiquaMesh cpu;
        if (!buildLiquaMesh(g,points,cpu)) return false;
        GpuLiquaSurface::Output output;
        d.beginFrame(8,8);
        const bool ok = surface.encode(d,g,points,color,output);
        d.endFrame();
        if (!ok || !d.waitForSubmittedGpuWork() || !d.gpuHealthy() ||
            output.indexCount != cpu.cells.size()*30) return false;
        std::vector<Vertex> vertices(cpu.vertices.size());
        std::vector<uint32_t> indices(output.indexCount);
        if (!d.readBuffer(output.vb,vertices.data(),vertices.size()*sizeof(Vertex)) ||
            !d.readBuffer(output.ib,indices.data(),indices.size()*sizeof(uint32_t))) return false;
        float maxError = 0;
        size_t triangles = 0;
        for (size_t i = 0; i < cpu.cells.size(); ++i) {
            const auto& cell = cpu.cells[i];
            triangles += cell[0];
            for (size_t j = 0; j < 30; ++j) {
                const auto k = indices[30*i+j];
                if (k != cell[j+1] || k >= vertices.size()) return false;
                if (j >= 3*cell[0]) continue;
                const auto& v = vertices[k];
                const auto& ref = cpu.vertices[k];
                const float error = render::length(v.pos-ref.position)+render::length(v.normal-ref.normal);
                if (v.rgba != color || !(error <= 2e-4f)) return false;
                maxError = std::max(maxError,error);
            }
        }
        if (!triangles) return false;
        std::printf("LIQUA resident geometry: %u particles, %zu triangles, exact indices, max error %.8g\n",
                    count,triangles,maxError);
    }
    return true;
}
} // namespace aiverse::fluid::test
