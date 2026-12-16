#pragma once
#include "compute_gpu_common.h"
#include "engine/fluid/GpuLiquaMesh.h"

namespace aiverse::computegpu::test {
inline void runLiquaMesh(gfx::Device& d) {
    using namespace aiverse::fluid;
    const LiquaMeshGrid g{17,15,13,{-1.f,-0.875f,-0.75f},0.125f,0.231f};
    const std::vector<LiquaMeshParticle> particles{
        {{-0.18f,0.02f,0},0.48f,{1.f,0.15f,-0.3f},0.9f},
        {{0.22f,0.005f,0.03f},0.42f,{-0.05f,2.f,0.1f},1.f},
        {{0.09f,0.04f,0.14f},0.4f,{},0.f}};
    const auto n = liquaMeshNodes(g,particles.size());
    GpuLiquaMesh kernel;
    require(kernel.initialize(d),"compile LIQUA mesh",d);
    Buffers buffers(d);
    const auto points = buffers.upload(particles);
    const auto table = buffers.make(sizeof(liquaMeshCases()),liquaMeshCases().data());
    const auto field = buffers.make(n*sizeof(LiquaMeshSample));
    const auto vertices = buffers.make(n*3*sizeof(LiquaMeshVertex));
    const auto triangles = buffers.make(n*sizeof(LiquaMeshTriangles));
    submit(d,[&] {
        require(!kernel.encode(d,g,3,points,table,field,vertices,vertices),"accepted mesh alias",d);
        require(!kernel.encode(d,g,4,points,table,field,vertices,triangles),"short particle buffer",d);
        return kernel.encode(d,g,3,points,table,field,vertices,triangles);
    });
    LiquaMesh cpu;
    require(buildLiquaMesh(g,particles,cpu),"CPU mesh reference",d);
    const auto got = buffers.read<LiquaMeshVertex>(vertices,3*n);
    const auto indices = buffers.read<LiquaMeshTriangles>(triangles,n);
    require(indices==cpu.cells,"marching cubes topology mismatch",d);
    float error = 0;
    uint32_t active = 0;
    for (size_t i = 0; i < got.size(); ++i) {
        const auto& a = got[i];
        const auto& b = cpu.vertices[i];
        require(a.active==b.active,"mesh active edge mismatch",d);
        if (!a.active) continue;
        ++active;
        const float delta = render::length(a.position-b.position) + render::length(a.normal-b.normal);
        require(delta<=2e-4f,"interpolated mesh mismatch",d);
        error = std::max(error,delta);
    }
    require(active>0,"empty mesh",d);
    submit(d,[&] { return kernel.encode(d,g,0,points,table,field,vertices,triangles); });
    for (const auto& cell : buffers.read<LiquaMeshTriangles>(triangles,n))
        require(cell[0]==0,"stale triangles after empty upload",d);
    kernel.shutdown(d);
    std::cout << "LIQUA mesh " << active << " edges, exact topology, max error " << error << '\n';
}
} // namespace aiverse::computegpu::test
