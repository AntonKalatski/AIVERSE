#include "engine/fluid/GpuLiquaSurface.h"
#include "engine/render/Renderer3D.h"
#include <cstdio>
#include <map>
#include <stdexcept>

using namespace aiverse;
using namespace aiverse::fluid;

static void check(bool valid, const char* message) {
    if (!valid) throw std::runtime_error(message);
}

static void testCases() {
    const auto& cases = liquaMeshCases();
    static_assert(sizeof(cases) == 256 * 11 * sizeof(uint32_t));
    // F19 (4f544f0cc1): FNV-1a over all 2816 words, including unused slots,
    // serialized least significant byte first regardless of host endianness.
    uint64_t hash = 14695981039346656037ull;
    for (const auto& row : cases)
        for (uint32_t value : row)
            for (unsigned shift = 0; shift < 32; shift += 8)
                hash = (hash ^ ((value >> shift) & 255u)) * 1099511628211ull;
    check(hash == 0x1b98dd534e406d66ull,"marching cubes table differs from F19");
    for (uint32_t code = 0; code < 256; ++code) {
        const auto& row = cases[code];
        check(row[0] <= 10,"triangle budget");
        uint32_t covered = 0;
        for (uint32_t j = 1; j <= row[0]; ++j) {
            uint32_t mask = 0;
            for (int k = 0; k < 3; ++k) {
                const auto e = (row[j]>>(4*k))&15;
                check(e < 12 && !(mask & (1u<<e)),"invalid case edge");
                mask |= 1u<<e;
            }
            covered |= mask;
        }
        for (uint32_t e = 0; e < 12; ++e) {
            const auto a = mesh_detail::base(e), b = a + (1u<<(e/4));
            const bool crossed = ((code>>a)^(code>>b))&1;
            check(bool(covered&(1u<<e))==crossed,"case does not match signed cube edges");
        }
    }
}

static void testSurface() {
    const LiquaMeshGrid g{23,21,19,{-1.1f,-1.f,-0.9f},0.1f,0.217f};
    LiquaMeshParticle p{{},0.68f,{1.f,0.f,0.f},1.25f};
    LiquaMesh mesh;
    check(buildLiquaMesh(g,{&p,1},mesh),"build anisotropic mesh");
    render::MeshBuilder builder;
    check(mesh.append(builder,0xffeeeeff) && !builder.empty(),"renderer mesh assembly");
    float rx = 0, ry = 0;
    for (const auto& v : builder.vertices()) {
        check(render::dot(v.pos,v.nrm)>0.f,"inward gradient");
        check(std::abs(render::length(v.nrm)-1.f)<1e-5f,"unit normal");
        rx = std::max(rx,v.pos.x);
        ry = std::max(ry,v.pos.y);
    }
    check(rx>1.45f*ry && rx<1.8f*ry,"velocity stretch");
    const auto& idx = builder.indices();
    std::map<std::pair<uint32_t,uint32_t>,int> edges;
    for (size_t j = 0; j < idx.size(); j+=3) {
        const auto a = builder.vertices().at(idx[j]).pos;
        const auto b = builder.vertices().at(idx[j+1]).pos;
        const auto c = builder.vertices().at(idx[j+2]).pos;
        check(render::dot(render::cross(b-a,c-a),a)>0,"outward winding");
        for (int k=0;k<3;++k) ++edges[{idx[j+k],idx[j+(k+1)%3]}];
    }
    for (const auto& [edge,count] : edges) {
        const auto reverse = edges.find({edge.second,edge.first});
        check(count==1 && reverse!=edges.end() && reverse->second==1,"surface crack");
    }
    std::printf("LIQUA mesh PASS: 256 cases, %zu vertices and %zu triangles, closed, aspect %.3f\n",
                builder.vertexCount(),idx.size()/3,rx/ry);
    auto invalid = g;
    invalid.nx = UINT32_MAX;
    check(!buildLiquaMesh(invalid,{&p,1},mesh),"oversized volume");
    check(!liquaMeshNodes(g,65536),"unbounded sample budget");
    p.radius = 0;
    check(!buildLiquaMesh(g,{&p,1},mesh),"invalid radius");
    mesh.cells[0][0] = UINT32_MAX;
    const auto size = builder.vertexCount();
    check(!mesh.append(builder,0) && size==builder.vertexCount(),"bad readback mutated builder");
    check(buildLiquaMesh(g,{},mesh),"empty field");
    render::MeshBuilder empty;
    check(mesh.append(empty,0) && empty.empty(),"stale empty mesh");
}

int main() {
    try {
        testCases();
        testSurface();
        const auto tank = liquaSurfaceGrid({1.5f,0,1.5f},{3.5f,2.4f,3.5f},0.175f);
        check(liquaMeshNodes(tank,300)>0 && liquaMeshNodes(tank,300)<=32768,"demo tank budget");
        check(tank.origin.x < 1.5f-3.4f*0.175f && tank.origin.y+(tank.ny-1)*tank.step > 2.4f+3.4f*0.175f,
              "padded tank");
        check(!liquaMeshNodes(liquaSurfaceGrid({},{100,1,1},0.1f),1),"reject wide tank");
        check(!liquaMeshNodes(liquaSurfaceGrid({},{1,1,1},0.f),1),"reject zero spacing");
        LiquaSolver solver;
        LiquaParams params;
        check(solver.configure(params),"configure LIQUA");
        const auto half = Real::fromRatio(1,2);
        check(solver.addParticle({half,half,half},{half,{},{}},1),"add tagged particle");
        check(liquaMeshParticles(solver,0.2f,1).empty(),"mixed materials");
        const auto part = liquaMeshParticles(solver,0.2f,1,1);
        check(part.size()==1 && std::abs(part[0].velocity.x-.5f)<.001f,"solver velocity");
        return 0;
    } catch (const std::exception& e) {
        std::printf("FAIL %s\n", e.what());
        return 1;
    }
}
