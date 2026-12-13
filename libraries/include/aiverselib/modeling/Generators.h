// Modeling library: parametric object generators (docs/modeling.md, "Generators", 4.1.0).
//
// A generator turns a kind (building, room, stairs, fence, tree, bush, rock), a few parameters and a 64-bit seed
// into an ordinary model document. Parameters left out are drawn from their variation range by the seed, so one
// description gives many different objects; the same kind + parameters + seed always gives the same document
// (integer SplitMix64 stream, no platform random). Generators are authoring: they write documents, not simulation
// state, so they use float and need no Real.
//
// A document node {"id":"house","generator":{"kind":"building","seed":7,"parameters":{...}}} is expanded before
// parts and parameters (expandGenerators, called by expandParts), so the document stays small and parametric.
//
// The bulk meshes generators emit use three element geometry kinds, meshed per vertex by the header-only CPU
// references below; GpuGenerators.h is their GPU twin (catalog modeling.generator_mesh, Tolerance):
//   boxes    {"kind":"boxes","boxes":[[cx,cy,cz, sx,sy,sz, rx,ry,rz, taperX,taperZ, shiftX,shiftZ], ...]}  oriented
//            boxes (6, 9, 11 or 13 numbers), full sizes, Euler XYZ radians (R = Rz Ry Rx, like the transform
//            modifier); the top face is scaled by taperX / taperZ (1 = box, 0 = wedge or pyramid: hip roofs, gable
//            ends) and then moved by shiftX / shiftZ half sizes (-1..1; taperZ 0 + shiftZ -1 = right-angled wedge)
//   skeleton {"kind":"skeleton","sides":3..16,"segments":[[ax,ay,az, bx,by,bz, ra,rb], ...]}  open tapered tubes
//            (branches, posts, railings, handrails); joints overlap, ends are open (tips taper to ~0)
//   foliage  {"kind":"foliage","cards":[[cx,cy,cz, nx,ny,nz, size, angle], ...]}  three crossed double-sided
//            cards per cluster around axis n, turned by angle (leaf clusters, grass tufts)
#pragma once
#include "engine/data/Json.h"
#include "engine/render/Math3D.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace aiverse::modeling {

// ---- element meshing (CPU reference of GpuGenerators.h)
struct GenVertex {
    render::float3 p, n;
    render::float2 uv;
};
using GenBox = std::array<float, 13>;
using GenTube = std::array<float, 8>;
using GenCard = std::array<float, 8>;
inline constexpr uint32_t kGenBoxVertices = 24, kGenBoxIndices = 36;
inline constexpr uint32_t kGenCardVertices = 24, kGenCardIndices = 36;
inline uint32_t genTubeVertices(uint32_t sides) { return 2 * (sides + 1); }
inline uint32_t genTubeIndices(uint32_t sides) { return 6 * sides; }

namespace gen_detail {
// Face corners of the unit box, counter-clockwise seen from outside: +X, -X, +Y, -Y, +Z, -Z.
inline constexpr float kCorner[24][3] = {
    {1, -1, 1},   {1, -1, -1},  {1, 1, -1},   {1, 1, 1},   {-1, -1, -1}, {-1, -1, 1}, {-1, 1, 1},  {-1, 1, -1},
    {-1, 1, 1},   {1, 1, 1},    {1, 1, -1},   {-1, 1, -1}, {-1, -1, -1}, {1, -1, -1}, {1, -1, 1},  {-1, -1, 1},
    {-1, -1, 1},  {1, -1, 1},   {1, 1, 1},    {-1, 1, 1},  {1, -1, -1},  {-1, -1, -1}, {-1, 1, -1}, {1, 1, -1}};
inline constexpr float kQuadUv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
// R = Rz Ry Rx applied to v (same float operation order as the GPU kernel).
inline render::float3 rotateXyz(render::float3 r, render::float3 v) {
    const float cx = std::cos(r.x), sx = std::sin(r.x), cy = std::cos(r.y), sy = std::sin(r.y), cz = std::cos(r.z), sz = std::sin(r.z);
    const render::float3 a{v.x, cx * v.y - sx * v.z, sx * v.y + cx * v.z};
    const render::float3 b{cy * a.x + sy * a.z, a.y, cy * a.z - sy * a.x};
    return {cz * b.x - sz * b.y, sz * b.x + cz * b.y, b.z};
}
// Box corner c before rotation and translation (taper and shift applied to the top face).
inline render::float3 boxLocalCorner(const GenBox& e, int c) {
    float x = kCorner[c][0], y = kCorner[c][1], z = kCorner[c][2];
    if (y > 0) { x = x * e[9] + e[11]; z = z * e[10] + e[12]; }
    return {x * e[3] * 0.5f, y * e[4] * 0.5f, z * e[5] * 0.5f};
}
inline render::float3 boxCorner(const GenBox& e, int c) {
    const render::float3 w = rotateXyz({e[6], e[7], e[8]}, boxLocalCorner(e, c));
    return {e[0] + w.x, e[1] + w.y, e[2] + w.z};
}
inline render::float3 unit(render::float3 v) {
    const float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return l > 1e-12f ? render::float3{v.x / l, v.y / l, v.z / l} : render::float3{0, 1, 0};
}
// Frame around an axis: u, v perpendicular to a (a must be unit).
inline void frame(render::float3 a, render::float3& u, render::float3& v) {
    const render::float3 h = std::abs(a.y) < 0.99f ? render::float3{0, 1, 0} : render::float3{1, 0, 0};
    u = unit(render::cross(h, a));
    v = render::cross(a, u);
}
} // namespace gen_detail

// Vertex k (0..23) of a box element: face k / 4, corner k % 4; normal from the face diagonals (wedge faces stay valid).
inline GenVertex genBoxVertex(const GenBox& e, uint32_t k) {
    using namespace gen_detail;
    const int f = int(k / 4), c = int(k % 4);
    const auto c0 = boxCorner(e, f * 4), c1 = boxCorner(e, f * 4 + 1), c2 = boxCorner(e, f * 4 + 2), c3 = boxCorner(e, f * 4 + 3);
    const auto p = c == 0 ? c0 : c == 1 ? c1 : c == 2 ? c2 : c3;
    // Normal from the local (unrotated, untranslated) corners, so a face collapsed by a zero taper is exactly
    // degenerate on every device and takes its nominal face axis instead of rounding noise; then rotated.
    const auto l0 = boxLocalCorner(e, f * 4), l1 = boxLocalCorner(e, f * 4 + 1), l2 = boxLocalCorner(e, f * 4 + 2), l3 = boxLocalCorner(e, f * 4 + 3);
    render::float3 n = render::cross(l2 - l0, l3 - l1);
    if (!(n.x * n.x + n.y * n.y + n.z * n.z > 1e-20f)) {
        const float sgn = (f & 1) ? -1.f : 1.f;
        n = f < 2 ? render::float3{sgn, 0, 0} : f < 4 ? render::float3{0, sgn, 0} : render::float3{0, 0, sgn};
    }
    return {p, unit(rotateXyz({e[6], e[7], e[8]}, n)), {kQuadUv[c][0], kQuadUv[c][1]}};
}
// Vertex k (0..2 (sides + 1) - 1) of a tube: ring k / (sides + 1) (0 at a, 1 at b), column k % (sides + 1).
inline GenVertex genTubeVertex(const GenTube& e, uint32_t k, uint32_t sides) {
    using namespace gen_detail;
    const uint32_t ring = k / (sides + 1), j = k % (sides + 1);
    const render::float3 a{e[0], e[1], e[2]}, b{e[3], e[4], e[5]};
    const render::float3 d = b - a;
    const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    const render::float3 ax = unit(d);
    render::float3 u, v;
    frame(ax, u, v);
    const float t = 6.2831853f * float(j) / float(sides);
    const float c = std::cos(t), s = std::sin(t);
    const render::float3 o{u.x * c + v.x * s, u.y * c + v.y * s, u.z * c + v.z * s};
    const float r = ring ? e[7] : e[6];
    const render::float3 base = ring ? b : a;
    // Taper tilts the normal toward the thin end.
    const float slope = len > 1e-12f ? (e[6] - e[7]) / len : 0.f;
    return {{base.x + o.x * r, base.y + o.y * r, base.z + o.z * r},
            unit({o.x + ax.x * slope, o.y + ax.y * slope, o.z + ax.z * slope}),
            {float(j) / float(sides), ring ? len : 0.f}};
}
// Vertex k (0..23) of a card cluster: card k / 8 (turned by pi/3 each), side (k / 4) % 2, corner k % 4.
inline GenVertex genCardVertex(const GenCard& e, uint32_t k) {
    using namespace gen_detail;
    const uint32_t q = k / 8, side = (k / 4) % 2, c = k % 4;
    const render::float3 ax = unit({e[3], e[4], e[5]});
    render::float3 u, v;
    frame(ax, u, v);
    const float ang = e[7] + 1.0471976f * float(q);
    const float ca = std::cos(ang), sa = std::sin(ang);
    render::float3 t{u.x * ca + v.x * sa, u.y * ca + v.y * sa, u.z * ca + v.z * sa};
    if (side) t = render::float3{-t.x, -t.y, -t.z};
    const float h = e[6] * 0.5f;
    const float x = (c == 1 || c == 2) ? h : -h, y = c >= 2 ? h : -h;
    return {{e[0] + t.x * x + ax.x * y, e[1] + t.y * x + ax.y * y, e[2] + t.z * x + ax.z * y},
            unit(render::cross(t, ax)), {kQuadUv[c][0], kQuadUv[c][1]}};
}
// Triangle indices of element `index` (vertex base = index * vertices per element).
inline void genQuadIndices(std::vector<uint32_t>& out, uint32_t base, uint32_t quads) {
    for (uint32_t q = 0; q < quads; ++q) {
        const uint32_t b = base + q * 4;
        for (uint32_t i : {b, b + 1, b + 2, b, b + 2, b + 3}) out.push_back(i);
    }
}
inline void genTubeIndices(std::vector<uint32_t>& out, uint32_t base, uint32_t sides) {
    for (uint32_t j = 0; j < sides; ++j) {
        const uint32_t a = base + j, b = a + 1, c = base + sides + 1 + j + 1, d = base + sides + 1 + j;
        for (uint32_t i : {a, b, c, a, c, d}) out.push_back(i);
    }
}

// ---- generators (Generators.cpp)
// {kinds:[{id, description, styles, parameters:[{name, default, min, max, vary:[lo,hi]?, integer?, description}]}]}
Json generatorCatalog();
// Document for one generator. options: {"vary": true (default; unspecified parameters drawn from their range by the
// seed), "expanded": true (default; nodes, else one generator node)}. The object rests on y = 0, centred on x/z.
Json generateDocument(const std::string& kind, const Json& parameters, uint64_t seed, const Json& options = Json());
// count (1..64) variants: seeds derived from `seed`; each entry {seed, parameters (resolved), document}.
Json generatorVariants(const std::string& kind, const Json& parameters, uint64_t seed, int count, const Json& options = Json());
// Expands document nodes that carry "generator" into ordinary nodes ("<id>.<name>", parented under the node) and
// adds the generator materials ("<id>.<material>") unless the generator maps them ("materials":{name: id}).
Json expandGenerators(const Json& document);
// Meshes a boxes / skeleton / foliage geometry (used by geometry()). Returns false for other kinds.
struct Mesh;
bool generatorGeometry(const Json& specification, Mesh& out);

} // namespace aiverse::modeling
