#pragma once
// Presentation only. Marching cubes on a bounded lattice, one shared vertex
// per grid edge. The simulation never reads the mesh or any render floats.
#include "Liqua.h"
#include "engine/spatial/FloatVector.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <vector>

namespace aiverse::fluid {
struct LiquaMeshGrid {
    uint32_t nx = 0, ny = 0, nz = 0; // samples, one more than cells
    render::float3 origin{};
    float step = 0.05f, iso = 0.3f;
};
struct LiquaMeshParticle {
    render::float3 position;
    float radius;
    render::float3 velocity;
    float stretch; // seconds per metre. Zero selects an isotropic kernel.
};
struct LiquaMeshSample { render::float3 outward; float density; };
struct LiquaMeshVertex { render::float3 position; float active; render::float3 normal; float pad; };
using LiquaMeshTriangles = std::array<uint32_t,31>; // count, up to 10 index triples per node
static_assert(sizeof(LiquaMeshParticle)==32 && sizeof(LiquaMeshSample)==16 && sizeof(LiquaMeshVertex)==32);

inline uint32_t liquaMeshNodes(const LiquaMeshGrid& g, size_t particles) {
    auto valid = [](uint32_t n) { return n >= 2 && n <= 64; };
    if (!valid(g.nx) || !valid(g.ny) || !valid(g.nz) || !(g.step >= 1e-5f && g.step <= 1000) ||
        !(g.iso > 0 && g.iso <= 65536) || !std::isfinite(g.origin.x) || !std::isfinite(g.origin.y) ||
        !std::isfinite(g.origin.z)) return 0;
    const uint32_t n = g.nx*g.ny*g.nz;
    return particles <= 65536 && uint64_t(particles)*n <= (1u<<25) ? n : 0;
}

template<class S>
inline std::vector<LiquaMeshParticle> liquaMeshParticles(const BasicLiquaSolver<S>& s, float radius,
                                                        float stretch, uint32_t material = 0) {
    const auto vec = [](BasicVec3<S> v) {
        return render::float3{float(v.x.toDouble()),float(v.y.toDouble()),float(v.z.toDouble())};
    };
    std::vector<LiquaMeshParticle> out;
    for (size_t i = 0; i < s.size(); ++i)
        if (s.materials()[i] == material)
            out.push_back({vec(s.worldPosition(i)), radius, vec(s.worldVelocity(i)), stretch});
    return out;
}

namespace mesh_detail {
// Corner bits are xyz. Edges are grouped by axis. Every face is wound
// outwards. A checkerboard face joins the two crossings around each high
// corner, so neighbouring cells always make the same choice at a saddle.
inline constexpr uint32_t base(uint32_t edge) {
    const uint32_t q = edge%4;
    return edge < 4 ? 2*q : edge < 8 ? (q&1) + 4*(q>>1) : q;
}
inline constexpr uint32_t edgeOf(uint32_t a, uint32_t b) {
    const uint32_t k = a&b;
    return (a^b)==1 ? k/2 : (a^b)==2 ? 4+(k&1)+2*(k>>2) : 8+k;
}
using Case = std::array<uint32_t,11>;
inline Case triangulate(uint32_t code) {
    constexpr uint32_t faces[6][4] = {{0,4,6,2},{1,3,7,5},{0,1,5,4},{2,6,7,3},{0,2,3,1},{4,5,7,6}};
    auto inside = [code](uint32_t c) { return code & (1u<<c); };
    uint32_t next[12]{}, used = 0;
    for (const auto& face : faces) for (uint32_t j = 0; j < 4; ++j) {
        if (inside(face[j]) || !inside(face[(j+1)%4])) continue;
        uint32_t k = (j+1)%4;
        while (inside(face[(k+1)%4])) k = (k+1)%4;
        const uint32_t edge = edgeOf(face[j],face[(j+1)%4]);
        next[edge] = edgeOf(face[k],face[(k+1)%4]);
        used |= 1u<<edge;
    }
    Case row{};
    for (uint32_t a = 0; a < 12; ++a) {
        if (!(used & (1u<<a))) continue;
        used &= ~(1u<<a);
        for (uint32_t b = next[a]; b != a; b = next[b]) {
            used &= ~(1u<<b);
            if (next[b] != a) row[++row[0]] = a | (b<<4) | (next[b]<<8);
        }
    }
    return row;
}
inline render::float3 world(const LiquaMeshGrid& g, uint32_t i) {
    return g.origin + render::float3{float(i%g.nx),float((i/g.nx)%g.ny),float(i/(g.nx*g.ny))}*g.step;
}
inline LiquaMeshSample sample(render::float3 x, std::span<const LiquaMeshParticle> particles) {
    LiquaMeshSample result{};
    for (const auto& p : particles) {
        const auto v = p.velocity*p.stretch;
        const float stretch = std::min(3.f,render::dot(v,v));
        const auto axis = v*(1.f/std::sqrt(std::max(1.f,render::dot(v,v)/3.f)));
        const auto d = x - p.position;
        const auto grad = (d - axis*(render::dot(axis,d)/(1.f+stretch)))*(1.f/(p.radius*p.radius));
        const float w = std::max(0.f,1.f-render::dot(d,grad));
        const float scale = w*w/std::sqrt(1.f+stretch);
        result.density += scale*w;
        result.outward = result.outward + grad*(6.f*scale);
    }
    return result;
}
} // namespace mesh_detail

// One immutable table for CPU extraction and GPU upload. Build it on first
// use since MSVC can reject even a single row during constant evaluation.
inline const auto& liquaMeshCases() {
    static const std::array<mesh_detail::Case,256> cases = [] {
        std::array<mesh_detail::Case,256> table{};
        for (uint32_t i = 0; i < table.size(); ++i) table[i] = mesh_detail::triangulate(i);
        return table;
    }();
    return cases;
}

struct LiquaMesh {
    std::vector<LiquaMeshVertex> vertices;
    std::vector<LiquaMeshTriangles> cells;

    // CPU reference and GPU readback use the same layout. Only referenced
    // vertices are appended to render::MeshBuilder, with no simulation writes.
    template<class Builder> bool append(Builder& out, uint32_t color) const {
        if (vertices.size() != cells.size()*3) return false;
        for (const auto& cell : cells) {
            if (cell[0] > 10) return false;
            for (uint32_t j = 1; j <= 3*cell[0]; ++j) {
                if (cell[j] >= vertices.size()) return false;
                const auto& v = vertices[cell[j]];
                if (v.active != 1 || !std::isfinite(render::dot(v.position,v.position)) ||
                    !(std::abs(render::dot(v.normal,v.normal)-1.f) < 1e-3f)) return false;
            }
        }
        std::vector<uint32_t> ids(vertices.size(),UINT32_MAX);
        for (const auto& cell : cells) for (uint32_t j = 0; j < cell[0]; ++j) {
            uint32_t tri[3]{};
            for (uint32_t k = 0; k < 3; ++k) {
                const uint32_t index = cell[1+3*j+k];
                const auto& v = vertices[index];
                if (ids[index] == UINT32_MAX) ids[index] = out.addVertex(v.position,v.normal,color);
                tri[k] = ids[index];
            }
            out.addTriangle(tri[0],tri[1],tri[2]);
        }
        return true;
    }
};

inline bool buildLiquaMesh(const LiquaMeshGrid& g, std::span<const LiquaMeshParticle> particles, LiquaMesh& out) {
    using namespace mesh_detail;
    const auto n = liquaMeshNodes(g,particles.size());
    if (!n) return false;
    for (const auto& p : particles)
        if (!(p.radius >= 1e-5f && p.radius <= 1000 && p.stretch >= 0 && p.stretch <= 1000) ||
            !std::isfinite(render::dot(p.position,p.position)) || !(render::dot(p.velocity,p.velocity) <= 1e12f))
            return false;
    std::vector<LiquaMeshSample> field(n);
    for (uint32_t i = 0; i < n; ++i) field[i] = sample(world(g,i), particles);
    out.vertices.assign(3*n, {});
    out.cells.assign(n, {});
    const auto& cases = liquaMeshCases();
    const uint32_t stride[] = {1,g.nx,g.nx*g.ny};
    auto off = [&](uint32_t k) { return (k&1) + ((k>>1)&1)*g.nx + (k>>2)*g.nx*g.ny; };
    for (uint32_t i = 0; i < n; ++i) {
        const bool valid[] = {i%g.nx+1 < g.nx, i/g.nx%g.ny+1 < g.ny, i/stride[2]+1 < g.nz};
        const auto a = field[i];
        for (uint32_t axis = 0; axis < 3; ++axis) if (valid[axis]) {
            const auto j = i + stride[axis];
            const auto b = field[j];
            if ((a.density >= g.iso) == (b.density >= g.iso)) continue;
            const float t = (g.iso-a.density)/(b.density-a.density);
            const auto normal = render::normalize(render::lerp(a.outward,b.outward,t));
            out.vertices[i*3+axis] = {render::lerp(world(g,i),world(g,j),t),1,normal,0};
        }
        if (!valid[0] || !valid[1] || !valid[2]) continue;
        uint32_t code = 0;
        for (uint32_t k = 0; k < 8; ++k) if (field[i+off(k)].density >= g.iso) code |= 1u<<k;
        const auto& row = cases[code];
        auto& dst = out.cells[i];
        dst[0] = row[0];
        for (uint32_t k = 0; k < row[0]*3; ++k) {
            const auto edge = (row[1+k/3] >> (4*(k%3))) & 15;
            dst[k+1] = (i+off(base(edge)))*3+edge/4;
        }
    }
    return true;
}
} // namespace aiverse::fluid
