// Modeling library stage M2 mesh operations (docs/modeling.md, "Mesh operations").
// Smoothing and displacement / solidify offsets have GPU twins (GpuMeshOps.h, catalog modeling.mesh_smooth and
// modeling.mesh_displace); remesh is the volume path (twins modeling.sdf_field + modeling.volume_mesh, mesh field baked
// by bake.mesh_distance_grid).
// GPU-TWIN: exempt — decimate is meshoptimizer's quadric simplifier and unwrap is xatlas (third-party import-time
// code, shared with AutoLOD / STRATA and the light baker), and weld / solidify rims / selection extrude are topology construction (control code, linear
// in the input).
#include <aiverselib/modeling/MeshOps.h>
#include <aiverselib/modeling/Modeling.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#ifdef AIVERSE_MODELING_MESHOPT
#include "meshoptimizer.h"
#endif
#ifdef AIVERSE_MODELING_XATLAS
#include "xatlas.h"
#endif

namespace aiverse::modeling {
namespace {
int integerIn(const Json& v, int fallback, int lo, int hi, const std::string& message) {
    if (v.isNull()) return fallback;
    require(v.isNumber() && v.toDouble() == std::floor(v.toDouble()) && v.toDouble() >= lo && v.toDouble() <= hi, message);
    return int(v.toDouble());
}
void recomputeNormals(Mesh& m) { modifier(m, Json::parse(R"({"kind":"normals"})")); }

DisplaceOptions displaceOptions(const Json& op) {
    DisplaceOptions o;
    o.amplitude = number(op["amplitude"], .05f, "displace amplitude");
    o.frequency = number(op["frequency"], 4, "displace frequency");
    o.seed = integerIn(op["seed"], 0, -2147483647, 2147483647, "displace seed must be an integer");
    o.octaves = integerIn(op["octaves"], 1, 1, 8, "displace octaves must be an integer in [1,8]");
    require(std::abs(o.amplitude) <= 10, "displace amplitude must be within [-10,10] metres");
    require(o.frequency > 0 && o.frequency <= 1000, "displace frequency must be in (0,1000]");
    return o;
}

// Triangle selection (stage M3): face normal within `angle` degrees of `normal`, and/or centroid inside [min, max].
// An empty selection object selects every triangle.
std::vector<bool> selectTriangles(const Mesh& m, const Json& select) {
    const size_t count = m.indices.size() / 3;
    std::vector<bool> chosen(count, true);
    if (select.isNull()) return chosen;
    require(select.isObject(), "select must be an object");
    const bool byNormal = select.has("normal"), byBox = select.has("min") || select.has("max");
    float3 axis{0, 1, 0};
    float cosine = 0;
    if (byNormal) {
        axis = vector3(select["normal"], {0, 1, 0}, "select normal");
        require(length(axis) > 1e-6f, "select normal must not be zero");
        axis = normalize(axis);
        const float angle = number(select["angle"], 30, "select angle");
        require(angle >= 0 && angle <= 180, "select angle must be in [0,180] degrees");
        cosine = std::cos(angle * 3.14159265f / 180.f);
    }
    const float3 lo = vector3(select["min"], {-1e9f, -1e9f, -1e9f}, "select min"), hi = vector3(select["max"], {1e9f, 1e9f, 1e9f}, "select max");
    for (size_t t = 0; t < count; ++t) {
        const float3 a = m.vertices[m.indices[t * 3]].pos, b = m.vertices[m.indices[t * 3 + 1]].pos, c = m.vertices[m.indices[t * 3 + 2]].pos;
        const float3 n = cross(b - a, c - a);
        bool ok = true;
        if (byNormal) ok = length(n) > 1e-12f && dot(normalize(n), axis) >= cosine - 1e-6f;
        if (ok && byBox) {
            const float3 g = (a + b + c) * (1.f / 3.f);
            ok = g.x >= lo.x && g.y >= lo.y && g.z >= lo.z && g.x <= hi.x && g.y <= hi.y && g.z <= hi.z;
        }
        chosen[t] = ok;
    }
    return chosen;
}
} // namespace

bool meshOperation(Mesh& m, const Json& op, const std::atomic<bool>* cancel) {
    const auto kind = op.getStr("kind");
    if (kind == "weld") {
        const float distance = number(op["distance"], 1e-5f, "weld distance");
        require(distance >= 1e-6f && distance <= 1, "weld distance must be in [0.000001,1] metres");
        std::map<std::array<int64_t, 3>, uint32_t> ids;
        Mesh out;
        std::vector<uint32_t> remap;
        for (const auto& v : m.vertices) {
            const std::array<int64_t, 3> key{int64_t(std::llround(double(v.pos.x) / distance)), int64_t(std::llround(double(v.pos.y) / distance)),
                                             int64_t(std::llround(double(v.pos.z) / distance))};
            auto [it, added] = ids.emplace(key, uint32_t(out.vertices.size()));
            if (added) out.vertices.push_back(v);
            remap.push_back(it->second);
        }
        for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
            const uint32_t a = remap[m.indices[i]], b = remap[m.indices[i + 1]], c = remap[m.indices[i + 2]];
            if (a != b && b != c && a != c) out.indices.insert(out.indices.end(), {a, b, c});
        }
        require(!out.indices.empty(), "weld removed all faces");
        m = std::move(out);
        recomputeNormals(m);
        return true;
    }
    if (kind == "smooth") {
        const int iterations = integerIn(op["iterations"], 10, 1, 200, "smooth iterations must be an integer in [1,200]");
        const float lambda = number(op["lambda"], .5f, "smooth lambda"), mu = number(op["mu"], -.53f, "smooth mu");
        require(lambda > 0 && lambda <= 1, "smooth lambda must be in (0,1]");
        require(mu >= -1 && mu <= 0, "smooth mu must be in [-1,0] (0 = plain Laplacian, shrinks)");
        const bool pin = op.getBool("pinBoundary", true);
        const auto topology = meshTopology(m);
        scatterPositions(m, topology, taubinSmooth(topology, topology.positions, iterations, lambda, mu, pin));
        recomputeNormals(m);
        return true;
    }
    if (kind == "displace") {
        const auto topology = meshTopology(m);
        const auto moved = displaceAlongNormals(topology, topology.positions, displaceOptions(op));
        require(moved.has_value(), "displace noise coordinate outside range (|position * frequency * 2^octave| < 32768)");
        scatterPositions(m, topology, *moved);
        recomputeNormals(m);
        return true;
    }
    if (kind == "solidify") {
        const float thickness = number(op["thickness"], .02f, "solidify thickness");
        require(thickness > 0 && thickness <= 10, "solidify thickness must be in (0,10] metres");
        const auto topology = meshTopology(m);
        DisplaceOptions inward;inward.noise = false;inward.amplitude = -thickness;
        const auto inner = *displaceAlongNormals(topology, topology.positions, inward);
        Mesh out = m;
        const uint32_t base = uint32_t(out.vertices.size());
        for (size_t i = 0; i < m.vertices.size(); ++i) {
            auto v = m.vertices[i];
            v.pos = inner[topology.remap[i]];
            v.nrm = -v.nrm;
            out.vertices.push_back(v);
        }
        for (size_t i = 0; i + 2 < m.indices.size(); i += 3)
            out.indices.insert(out.indices.end(), {base + m.indices[i], base + m.indices[i + 2], base + m.indices[i + 1]});
        // Rim along open edges: directed edge a -> b of its only triangle, quad (a, a', b') + (a, b', b) faces outward.
        std::map<std::pair<uint32_t, uint32_t>, int> uses;
        for (size_t i = 0; i + 2 < m.indices.size(); i += 3)
            for (int k = 0; k < 3; ++k) {
                const uint32_t a = topology.remap[m.indices[i + k]], b = topology.remap[m.indices[i + (k + 1) % 3]];
                if (a != b) ++uses[{std::min(a, b), std::max(a, b)}];
            }
        for (size_t i = 0; i + 2 < m.indices.size(); i += 3)
            for (int k = 0; k < 3; ++k) {
                const uint32_t a = topology.remap[m.indices[i + k]], b = topology.remap[m.indices[i + (k + 1) % 3]];
                if (a == b || uses[{std::min(a, b), std::max(a, b)}] != 1) continue;
                const float3 pa = topology.positions[a], pb = topology.positions[b], qa = inner[a], qb = inner[b];
                for (const auto& t : {std::array<float3, 3>{pa, qa, qb}, std::array<float3, 3>{pa, qb, pb}}) {
                    const float3 n = normalize(cross(t[1] - t[0], t[2] - t[0]));
                    for (const auto& p : t) {
                        ModelVertex v{};
                        v.pos = p;v.nrm = n;
                        out.indices.push_back(uint32_t(out.vertices.size()));
                        out.vertices.push_back(v);
                    }
                }
            }
        require(out.vertices.size() <= 500000 && out.indices.size() <= 1500000, "solidify exceeds the geometry budget");
        m = std::move(out);
        return true;
    }
    if (kind == "decimate") {
        const float ratio = number(op["ratio"], .5f, "decimate ratio"), error = number(op["error"], .01f, "decimate error");
        require(ratio >= .01f && ratio <= 1, "decimate ratio must be in [0.01,1]");
        require(error > 0 && error <= 1, "decimate error must be in (0,1] (fraction of the mesh extent)");
#ifdef AIVERSE_MODELING_MESHOPT
        const auto topology = meshTopology(m);
        std::vector<uint32_t> indices;indices.reserve(m.indices.size());
        for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
            const uint32_t a = topology.remap[m.indices[i]], b = topology.remap[m.indices[i + 1]], c = topology.remap[m.indices[i + 2]];
            if (a != b && b != c && a != c) indices.insert(indices.end(), {a, b, c});
        }
        const size_t target = std::max<size_t>(3, size_t(double(indices.size()) * ratio) / 3 * 3);
        std::vector<uint32_t> result(indices.size());
        const unsigned options = op.getBool("lockBorder", false) ? meshopt_SimplifyLockBorder : 0;
        result.resize(meshopt_simplify(result.data(), indices.data(), indices.size(), &topology.positions[0].x, topology.positions.size(),
                                       sizeof(float3), target, error, options, nullptr));
        require(!result.empty(), "decimate removed all faces");
        Mesh out;
        std::vector<int64_t> first(topology.positions.size(), -1);
        for (size_t i = 0; i < m.vertices.size(); ++i)
            if (first[topology.remap[i]] < 0) first[topology.remap[i]] = int64_t(i);
        std::vector<uint32_t> id(topology.positions.size(), UINT32_MAX);
        for (uint32_t u : result) {
            if (id[u] == UINT32_MAX) {
                id[u] = uint32_t(out.vertices.size());
                out.vertices.push_back(m.vertices[size_t(first[u])]);
            }
            out.indices.push_back(id[u]);
        }
        m = std::move(out);
        recomputeNormals(m);
        return true;
#else
        require(false, "decimate needs meshoptimizer (build with AIVERSE_RUNTIME_AUTOLOD or AIVERSE_BUILD_STRATA)");
#endif
    }
    if (kind == "extrude") {
        // Region extrude: each connected group of selected triangles moves by `distance` along its mean normal (or
        // `direction`) and scales by `scale` about its centroid; walls join the open border. distance 0 with
        // scale < 1 is an inset.
        const float distance = number(op["distance"], .1f, "extrude distance"), scale = number(op["scale"], 1, "extrude scale");
        require(std::abs(distance) <= 100, "extrude distance must be within [-100,100] metres");
        require(scale > 0 && scale <= 10, "extrude scale must be in (0,10]");
        require(distance != 0 || scale != 1, "extrude needs a distance or a scale");
        const bool fixedDirection = op.has("direction");
        float3 direction = vector3(op["direction"], {0, 1, 0}, "extrude direction");
        if (fixedDirection) {
            require(length(direction) > 1e-6f, "extrude direction must not be zero");
            direction = normalize(direction);
        }
        const auto chosen = selectTriangles(m, op["select"]);
        const auto topology = meshTopology(m);
        const size_t nu = topology.positions.size();
        // Union-find over welded vertices of selected triangles: one group per connected region.
        std::vector<uint32_t> parent(nu);
        for (uint32_t u = 0; u < nu; ++u) parent[u] = u;
        auto root = [&](uint32_t u) { while (parent[u] != u) u = parent[u] = parent[parent[u]]; return u; };
        std::vector<bool> inRegion(nu, false);
        size_t selected = 0;
        for (size_t t = 0; t < chosen.size(); ++t) {
            if (!chosen[t]) continue;
            ++selected;
            const uint32_t a = topology.remap[m.indices[t * 3]], b = topology.remap[m.indices[t * 3 + 1]], c = topology.remap[m.indices[t * 3 + 2]];
            inRegion[a] = inRegion[b] = inRegion[c] = true;
            parent[root(b)] = root(a);
            parent[root(c)] = root(a);
        }
        require(selected > 0, "extrude selection matches no triangles");
        std::map<uint32_t, float3> normalSum, centroidSum;
        std::map<uint32_t, float> weight;
        std::map<uint32_t, int> members;
        for (size_t t = 0; t < chosen.size(); ++t) {
            if (!chosen[t]) continue;
            const uint32_t a = topology.remap[m.indices[t * 3]], b = topology.remap[m.indices[t * 3 + 1]], c = topology.remap[m.indices[t * 3 + 2]];
            const float3 pa = topology.positions[a], pb = topology.positions[b], pc = topology.positions[c];
            normalSum[root(a)] += cross(pb - pa, pc - pa);
        }
        for (uint32_t u = 0; u < nu; ++u)
            if (inRegion[u]) { centroidSum[root(u)] += topology.positions[u]; ++members[root(u)]; }
        std::vector<float3> moved(nu);
        for (uint32_t u = 0; u < nu; ++u) {
            if (!inRegion[u]) continue;
            const uint32_t r = root(u);
            const float3 c = centroidSum[r] * (1.f / float(members[r]));
            const float3 d = fixedDirection ? direction : normalize(normalSum[r]);
            moved[u] = c + (topology.positions[u] - c) * scale + d * distance;
        }
        // Border edges: directed edge a -> b of a selected triangle whose twin is not selected.
        std::map<std::pair<uint32_t, uint32_t>, int> selectedUses;
        for (size_t t = 0; t < chosen.size(); ++t)
            if (chosen[t])
                for (int k = 0; k < 3; ++k) {
                    const uint32_t a = topology.remap[m.indices[t * 3 + k]], b = topology.remap[m.indices[t * 3 + (k + 1) % 3]];
                    ++selectedUses[{std::min(a, b), std::max(a, b)}];
                }
        Mesh out;
        out.vertices = m.vertices;
        for (size_t t = 0; t < chosen.size(); ++t)
            if (!chosen[t]) out.indices.insert(out.indices.end(), {m.indices[t * 3], m.indices[t * 3 + 1], m.indices[t * 3 + 2]});
        for (size_t t = 0; t < chosen.size(); ++t) {
            if (!chosen[t]) continue;
            for (int k = 0; k < 3; ++k) {
                auto v = m.vertices[m.indices[t * 3 + k]];
                v.pos = moved[topology.remap[m.indices[t * 3 + k]]];
                out.indices.push_back(uint32_t(out.vertices.size()));
                out.vertices.push_back(v);
            }
            for (int k = 0; k < 3; ++k) {
                const uint32_t a = topology.remap[m.indices[t * 3 + k]], b = topology.remap[m.indices[t * 3 + (k + 1) % 3]];
                if (selectedUses[{std::min(a, b), std::max(a, b)}] != 1) continue;
                const float3 pa = topology.positions[a], pb = topology.positions[b], qa = moved[a], qb = moved[b];
                for (const auto& tri : {std::array<float3, 3>{pa, pb, qb}, std::array<float3, 3>{pa, qb, qa}}) {
                    const float3 n = cross(tri[1] - tri[0], tri[2] - tri[0]);
                    if (length(n) < 1e-12f) continue;
                    for (const auto& p : tri) {
                        ModelVertex v{};
                        v.pos = p;v.nrm = normalize(n);
                        out.indices.push_back(uint32_t(out.vertices.size()));
                        out.vertices.push_back(v);
                    }
                }
            }
        }
        // Drop the original copies of moved vertices that no triangle uses any more.
        std::vector<uint32_t> keep(out.vertices.size(), UINT32_MAX);
        Mesh compact;
        for (uint32_t& i : out.indices) {
            if (keep[i] == UINT32_MAX) { keep[i] = uint32_t(compact.vertices.size()); compact.vertices.push_back(out.vertices[i]); }
            compact.indices.push_back(keep[i]);
        }
        require(compact.vertices.size() <= 500000 && compact.indices.size() <= 1500000, "extrude exceeds the geometry budget");
        m = std::move(compact);
        return true;
    }
    if (kind == "unwrap") {
        // Seam-aware UV atlas: charts follow the welded surface (xatlas), packed into [0,1]^2. Hard-edge normals and
        // other attributes of every corner are kept; only uv changes.
        const int resolution = integerIn(op["resolution"], 1024, 64, 8192, "unwrap resolution must be an integer in [64,8192]");
        const int padding = integerIn(op["padding"], 4, 0, 32, "unwrap padding must be an integer in [0,32] texels");
#ifdef AIVERSE_MODELING_XATLAS
        const auto topology = meshTopology(m);
        std::vector<uint32_t> indices;indices.reserve(m.indices.size());
        for (uint32_t i : m.indices) indices.push_back(topology.remap[i]);
        xatlas::Atlas* atlas = xatlas::Create();
        xatlas::MeshDecl d;
        d.vertexCount = uint32_t(topology.positions.size());
        d.vertexPositionData = topology.positions.data();
        d.vertexPositionStride = sizeof(float3);
        d.indexCount = uint32_t(indices.size());
        d.indexData = indices.data();
        d.indexFormat = xatlas::IndexFormat::UInt32;
        const auto added = xatlas::AddMesh(atlas, d, 1);
        if (added != xatlas::AddMeshError::Success) {
            xatlas::Destroy(atlas);
            require(false, std::string("unwrap: ") + xatlas::StringForEnum(added));
        }
        xatlas::ChartOptions co;
        xatlas::PackOptions po;
        po.padding = uint32_t(padding);
        po.resolution = uint32_t(resolution);
        po.bilinear = true;
        xatlas::Generate(atlas, co, po);
        const bool ok = atlas->meshCount == 1 && atlas->width > 0 && atlas->height > 0 && atlas->meshes[0].indexCount == indices.size();
        if (!ok) {
            xatlas::Destroy(atlas);
            require(false, "unwrap could not chart this mesh");
        }
        const xatlas::Mesh& xm = atlas->meshes[0];
        const float w = float(atlas->width), h = float(atlas->height);
        Mesh out;
        // Corners sharing an atlas vertex (same position and chart) and the same normal become one vertex.
        std::map<std::array<uint32_t, 4>, uint32_t> corner;
        for (uint32_t k = 0; k < xm.indexCount; ++k) {
            const uint32_t source = m.indices[k], av = xm.indexArray[k];
            std::array<uint32_t, 4> key{av, 0, 0, 0};
            std::memcpy(&key[1], &m.vertices[source].nrm, 12);
            auto [it, fresh] = corner.emplace(key, uint32_t(out.vertices.size()));
            if (fresh) {
                auto v = m.vertices[source];
                v.uv = {xm.vertexArray[av].uv[0] / w, xm.vertexArray[av].uv[1] / h};
                out.vertices.push_back(v);
            }
            out.indices.push_back(it->second);
        }
        xatlas::Destroy(atlas);
        m = std::move(out);
        return true;
#else
        (void)resolution;(void)padding;
        require(false, "unwrap needs xatlas (host builds with the light baker)");
#endif
    }
    if (kind == "remesh") {
        const int resolution = integerIn(op["resolution"], 64, 8, 256, "remesh resolution must be an integer in [8,256]");
        const int dimension = integerIn(op["dimension"], 64, 4, 128, "remesh dimension must be an integer in [4,128]");
        m = remeshVolume(m, resolution, dimension, cancel);
        return true;
    }
    return false;
}

} // namespace aiverse::modeling
