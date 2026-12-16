// Modeling library stage M2 mesh operations (docs/modeling.md, "Mesh operations").
// Smoothing and displacement / solidify offsets have GPU twins (GpuMeshOps.h, catalog modeling.mesh_smooth and
// modeling.mesh_displace); remesh is the volume path (twins modeling.sdf_field + modeling.volume_mesh, mesh field baked
// by bake.mesh_distance_grid).
// GPU-TWIN: exempt — decimate is meshoptimizer's quadric simplifier and unwrap is xatlas (third-party import-time
// code, shared with AutoLOD / STRATA and the light baker), and weld / solidify rims / selection extrude are topology construction (control code, linear
// in the input).
#include <aiverselib/modeling/MeshOps.h>
#include "FurBuild.h"
#include <aiverselib/modeling/Fur.h>
#include <aiverselib/modeling/Generators.h>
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

namespace aiverse::modeling {
// GPU-TWIN: exempt — bounded one-time connectivity and attributes for the
// curved tuft. Indexed tips reuse its nine slots and never enter the lower LODs.
static void appendFurLock(Mesh& mesh, float3 root, float3 tip, float3 n, float3 across,
                          float2 uv, uint32_t pigment, float width, float bend,
                          float wave, float tint, float loft, bool splitTips, float stagger) {
    const auto growth = tip-root;
    const auto middle = root+growth*.46f+n*bend+across*(.21f*width*wave);
    const auto foot = root-n*(bend*.85f);
    const auto slope = normalize(growth);
    const auto tangent = slope-n*dot(slope,n);
    const auto peak = std::max({pigment&255u,(pigment>>8)&255u,(pigment>>16)&255u,1u});
    const auto point = [&](float3 center, float dx, float dy, float gain) {
        ModelVertex vertex{};
        vertex.pos = center+across*(.5f*width*dx);
        vertex.uv = {uv.x+.012f*dx,uv.y+.095f*dy};
        vertex.nrm = normalize(n+across*(dx*.066f)+tangent*(.087f*dy-.035f));
        vertex.color = 0xff000000u;
        const float weight = std::min(255.f/float(peak),gain*tint);
        for (int c : {0,8,16})
            vertex.color |= uint32_t(float((pigment>>c)&255u)*weight+.5f)<<c;
        return vertex;
    };
    const auto a0 = point(foot,-1,0,.78f);
    const auto a1 = point(foot, 1,0,.78f);
    if (splitTips) {
        // Four shared points across the arch feed three tapered ends. Vary
        // their heights and lengths without introducing holes in the stem.
        const auto start = uint32_t(mesh.vertices.size());
        const float lean = .18f*wave;
        const auto fork = [&](float t, float dx, float height, float shade) {
            return point(root + growth*t + n*(bend*height), dx+lean, t, shade+.12f*loft);
        };
        mesh.vertices.insert(mesh.vertices.end(), {
            a0, a1,
            point(middle,-.84f,.46f,.95f), point(middle+n*(.28f*bend),-.31f,.46f,1.01f),
            point(middle+n*(.32f*bend),.24f,.46f,1.03f), point(middle,.81f,.46f,.97f),
            fork(.74f+.22f*stagger,-.64f,.45f+.33f*stagger,1.09f),
            fork(1.f,.04f,1.16f,1.17f),
            fork(.95f-.19f*stagger,.61f,.88f-.42f*stagger,1.11f)
        });
        const auto emit = [&](uint32_t i, uint32_t j, uint32_t k) {
            const auto& v = mesh.vertices;
            const auto p = v[start+i].pos;
            if (dot(cross(v[start+j].pos-p,v[start+k].pos-p),n)<0) std::swap(j,k);
            mesh.indices.insert(mesh.indices.end(), {start+i,start+j,start+k});
        };
        emit(0,1,3);
        emit(0,3,2);
        emit(1,4,3);
        emit(1,5,4);
        for (uint32_t i=0; i<3; ++i) emit(2+i,3+i,6+i);
        return;
    }
    const auto b0 = point(middle,-.51f,.46f,.98f);
    const auto b1 = point(middle, .51f,.46f,1.02f);
    const auto end = point(tip,0,1,1.12f+.21f*loft);
    const auto faceOut = [&](const ModelVertex& p,const ModelVertex& q,const ModelVertex& r) {
        const auto idx = uint32_t(mesh.vertices.size());
        mesh.vertices.insert(mesh.vertices.end(),{p,q,r});
        if (dot(cross(q.pos-p.pos,r.pos-p.pos),n)<0)
            mesh.indices.insert(mesh.indices.end(),{idx,idx+2,idx+1});
        else
            mesh.indices.insert(mesh.indices.end(),{idx,idx+1,idx+2});
    };
    faceOut(a0,a1,b0);
    faceOut(a1,b1,b0);
    faceOut(b0,b1,end);
}

// GPU-TWIN: exempt — bounded root selection, blade grouping, guard placement, UV layout and connectivity are one-time topology setup.
// The three-sided taper uses the existing modeling.generator_mesh tube kernel.
uint32_t appendFurTufts(Mesh& mesh, const Json& spec) {
    const uint32_t count = uint32_t(integerIn(spec["tufts"], 384, 0, 2048, "fur.tufts must be an integer in [0,2048]"));
    const float h = number(spec["length"], .035f, "fur.length");
    const float radius = number(spec["radius"], .003f, "fur.radius");
    require(h >= .0001f && h <= 1 && radius >= .00001f && radius <= h * .5f, "fur requires length 0.0001..1 m and radius 0.00001..length/2");
    const uint32_t seed = uint32_t(spec.getInt("seed", 7));
    const float comb = number(spec["comb"], .35f, "fur.comb");
    const auto flow = spec.getStr("flow", "v");
    require((!spec.has("flow") || spec["flow"].isString()) && (flow == "v" || flow == "-v" || flow == "u" || flow == "-u"),
            "fur.flow must be u, -u, v or -v");
    const float taper = number(spec["taper"], 0, "fur.taper");
    const float lay = number(spec["lay"], .65f, "fur.lay");
    require(std::abs(taper) <= .95f && lay >= 0 && lay <= 3, "fur requires taper -0.95..0.95 and lay 0..3");
    float first = INFINITY, last = -INFINITY;
    const float repeat = number(spec["repeat"], 1, "fur.repeat");
    require(repeat >= .125f && repeat <= 32, "fur.repeat must be in [0.125,32]");
    const float along = number(spec["along"], repeat, "fur.along");
    require(along >= .125f && along <= 32, "fur.along must be in [0.125,32]");
    for (auto& vertex : mesh.vertices) {
        const float u = vertex.uv.x, v = vertex.uv.y;
        vertex.uv = flow == "u" ? float2{-v,u} : flow == "-u" ? float2{v,-u} :
                    flow == "-v" ? float2{-u,-v} : float2{u,v};
        vertex.uv.x *= repeat;
        vertex.uv.y *= along;
        first = std::min(first, vertex.uv.y);
        last = std::max(last, vertex.uv.y);
    }
    const float lockWidth = number(spec["lockWidth"], 0, "fur.lockWidth");
    require(lockWidth >= 0 && lockWidth <= h, "fur.lockWidth must be in [0,length]");
    require(!spec.has("splitTips") || spec["splitTips"].type() == Json::Type::Bool, "fur.splitTips must be boolean");
    const bool splitTips = spec.getBool("splitTips");
    const float guard = number(spec["guard"], 0, "fur.guard");
    require(guard >= 0 && guard <= 1, "fur.guard must be in [0,1]");
    const float clump = number(spec["clump"], 0, "fur.clump");
    require(clump >= 0 && clump <= 1, "fur.clump must be in [0,1]");
    const float softness = number(spec["softness"], 0, "fur.softness");
    require(softness >= 0 && softness <= 1, "fur.softness must be in [0,1]");
    const float fade = number(spec["fade"], 0, "fur.fade");
    require(fade >= -1 && fade <= 1, "fur.fade must be in [-1,1]");
    const auto progress = [&](float y) {
        return std::clamp((y-first)/std::max(last-first, 1.e-6f), 0.f, 1.f);
    };
    const auto shade = [&](float y, uint32_t color) {
        if (fade == 0) return color;
        const float t = fade < 0 ? 1-progress(y) : progress(y);
        const float m = 1-std::abs(fade)*t*t*(3-2*t);
        uint32_t result = color & 0xff000000u;
        for (int k : {0, 8, 16}) result |= uint32_t(m*float((color >> k)&255)+.5f) << k;
        return result;
    };
    if (fade != 0)
        for (auto& vertex : mesh.vertices) vertex.color = shade(vertex.uv.y, vertex.color);
    const auto selected = selectTriangles(mesh, spec["select"]);
    if (!count) return 0;
    const bool split = spec.getStr("style", "short") != "short";
    // Give each blade a finite texture footprint. A near-constant UV on
    // subpixel geometry otherwise picks a single high-contrast texel while
    // the surface below it already samples a filtered mip level.
    const float soft = split ? softness : 0.f;
    const bool grouped = split && clump > 0;
    const float halfWidthUV = .0006f + soft * .008f;
    const float lengthUV = .006f + soft * .064f;
    const float rootNormalWeight = split ? .22f * (1.f-soft) : .5f;
    const uint32_t rootShade = split ? 204u + uint32_t(46.f * soft + .5f) : 176u;
    const uint32_t vertexBudget = (split ? 9 : 4) * count;
    const uint32_t forks = split && splitTips && lockWidth > 0 ? (count - count/4 + 1)/2 : 0;
    const uint32_t indexBudget = 9*count + 12*forks;
    require(mesh.vertices.size() + vertexBudget <= 500000 && mesh.indices.size() + indexBudget <= 1500000, "fur exceeds the geometry budget");
    std::vector<double> area;
    area.reserve(selected.size());
    double total = 0;
    for (size_t i = 0; i < selected.size(); ++i) {
        if (selected[i]) {
            const auto a = mesh.vertices[mesh.indices[i*3]].pos;
            const auto b = mesh.vertices[mesh.indices[i*3+1]].pos;
            const auto c = mesh.vertices[mesh.indices[i*3+2]].pos;
            const float twiceArea = length(cross(b-a, c-a));
            if (twiceArea > 1e-10f) total += twiceArea;
        }
        area.push_back(total);
    }
    require(total > 0 && std::isfinite(total), "fur selection needs a nondegenerate face");
    mesh.vertices.reserve(mesh.vertices.size() + vertexBudget);
    mesh.indices.reserve(mesh.indices.size() + indexBudget);
    // A scrambled radical inverse keeps each prefix well distributed when the budget drops.
    const double phase = double(bake_detail::hash(seed)) / 4294967296.;
    // Distribute the three long-coat faces independently. A shared
    // base left distinct spikes and three dark lines at the same root.
    const uint32_t roots = split ? 3*count : count;
    for (uint32_t i = 0; i < roots; ++i) {
        const double sample = std::fmod(double(bakeRadicalInverse(i)) + phase, 1.);
        const auto face = size_t(std::upper_bound(area.begin(), area.end(), std::min(sample * total, std::nextafter(total, 0.))) - area.begin());
        const auto& a = mesh.vertices[mesh.indices[face*3]];
        const auto& b = mesh.vertices[mesh.indices[face*3+1]];
        const auto& c = mesh.vertices[mesh.indices[face*3+2]];
        const auto random = [&](uint32_t lane) {
            return float(bake_detail::hash((i * 4u + lane) ^ bake_detail::hash(seed)) >> 8) / 16777216.f;
        };
        const float r = std::sqrt(random(0)), x = 1-r, y = r * random(1), z = r-y;
        const auto root = a.pos*x + b.pos*y + c.pos*z;
        const float2 uv{a.uv.x*x + b.uv.x*y + c.uv.x*z, a.uv.y*x + b.uv.y*y + c.uv.y*z};
        // A tuft inherits the painted root, even where material tint
        // varies within one face. Vertex colors already include fade.
        uint32_t pigment = 0xff000000u;
        for (int k : {0, 8, 16}) {
            const float channel = float((a.color>>k)&255)*x + float((b.color>>k)&255)*y + float((c.color>>k)&255)*z;
            pigment |= uint32_t(channel+.5f) << k;
        }
        const auto faceNormal = normalize(cross(b.pos-a.pos, c.pos-a.pos));
        auto n = normalize(a.nrm*x + b.nrm*y + c.nrm*z);
        if (dot(n, faceNormal) < .5f) n = faceNormal;
        float3 u, v;
        gen_detail::frame(n, u, v);
        const auto du = b.pos-a.pos, dv = c.pos-a.pos;
        const float det = (b.uv.x-a.uv.x)*(c.uv.y-a.uv.y) - (b.uv.y-a.uv.y)*(c.uv.x-a.uv.x);
        if (std::abs(det) > 1e-8f) {
            const auto tangent = (du*(c.uv.y-a.uv.y) - dv*(b.uv.y-a.uv.y)) * (det < 0 ? -1.f : 1.f);
            if (length(cross(n,tangent)) > 1e-8f) {
                u = normalize(tangent - n*dot(n,tangent));
                v = cross(n,u) * (det < 0 ? -1.f : 1.f);
            }
        }
        // The signed gradient spans the entire unwrapped node, independent of tile repeat.
        const float span = progress(uv.y);
        const float scale = 1 - std::abs(taper)*(taper < 0 ? span : 1-span);
        const float tx = uv.x - std::floor(uv.x), ty = uv.y - std::floor(uv.y);
        const float wave = split ? furNoise(tx, ty, 7, 5, seed+7) : 0;
        const float lean = split ? lay*scale*(.59f + .66f*random(2) + .36f*wave) : lay*scale;
        float side = split ? .78f*(random(1)-random(2)) + .61f*wave : .5f*(random(2)-.5f);
        float ridge = 0;
        if (grouped) {
            // Bend a periodic set of locks across the growth axis. Tips lean
            // toward the nearest centre, with a little independent scatter.
            // Sample by root UV so each LOD prefix keeps the same locks.
            const float warped = tx + .024f*wave;
            const float cx = warped - std::floor(warped);
            const float guide = furNoise(cx, ty, 22, 6, seed+23);
            const float across = (cx + .008f*guide)*22.f;
            const float lane = across - std::floor(across) - .5f;
            ridge = clump*(.72f*guide + .28f*(1.f-4.f*std::abs(lane)));
            side += clump*(1.02f*wave - .79f*side - 1.4f*lane);
        }
        // Stable guard hairs among the long blades. Keep the same roots at each
        // LOD and tilt a subset out of the undercoat, without adding faces.
        const float rank = split && guard > 0 ? random(3) : 0.f;
        const float loft = guard*rank*rank;
        const auto axis = normalize(n*(1.f + .55f*loft) + v*lean + u*(comb*.35f + side));
        const float fraction = split ? .5f + .52f*random(3) + .15f*wave : .6f + .6f*random(3);
        const auto tip = root + axis*(h*scale*fraction*(1.f+.185f*ridge+.12f*loft));
        // Keep the entire mid LOD prefix. Beyond it, alternate bent locks
        // with fine hairs, following the texture's V direction even on skew UVs.
        if (split && lockWidth > 0 && i%3 == 0 && i/3 >= count/4 && (i/3-count/4)%2 == 0) {
            const float reach = length(tip-root);
            auto alongV = v;
            if (std::abs(det)>1e-8f) {
                auto guide = (dv*(b.uv.x-a.uv.x)-du*(c.uv.x-a.uv.x))*(det<0 ? -1.f : 1.f);
                guide = guide-n*dot(guide,n);
                if (length(guide)>1e-8f) alongV = normalize(guide);
            }
            const auto direction = normalize(alongV*.74f+v*.26f+u*(comb*.10f+side*.21f));
            const auto across = cross(direction,n)*(det<0 ? -1.f : 1.f);
            const float lift = dot(axis,n)*(splitTips ? .59f+.24f*random(1) : .29f+.15f*random(1));
            const float run = length(axis-n*dot(axis,n));
            const auto lockTip = root+(direction*run+n*lift)*reach;
            const float width = lockWidth*scale*(.64f+.54f*random(0));
            const float bend = (.036f+.043f*random(2))*reach;
            const float tint = 1.f+.19f*ridge+.13f*(random(1)-.5f);
            appendFurLock(mesh,root,lockTip,n,across,uv,pigment,width,bend,wave,tint,loft,splitTips,random(2));
            i+=2;
            continue;
        }
        const GenTube tube{root.x,root.y,root.z,tip.x,tip.y,tip.z,radius*scale,0};
        const auto base = uint32_t(mesh.vertices.size());
        for (uint32_t k = 0; k < (split ? 3u : 4u); ++k) {
            const bool end = k == (split ? 2u : 3u);
            const auto q = genTubeVertex(tube, end ? 4 : split ? (k+i)%3 : k, 3);
            ModelVertex vertex{};
            vertex.pos = q.p;
            vertex.nrm = end ? n : normalize(n + q.n*rootNormalWeight);
            vertex.uv = uv;
            if (split) {
                vertex.uv.y += end ? lengthUV : 0;
                vertex.uv.x += end ? 0 : (k==0 ? -halfWidthUV : halfWidthUV);
            }
            vertex.color = pigment;
            if (grouped) {
                const float tint = (end ? 1.f+.046f*clump : (rootShade/255.f)*(1.f-.12f*clump)) + .145f*ridge;
                vertex.color = 0xff000000u;
                for (int c : {0,8,16})
                    vertex.color |= uint32_t(std::clamp(float((pigment>>c)&255u)*tint+.5f, 0.f, 255.f)) << c;
            } else if (!end) {
                vertex.color = 0xff000000u;
                for (int c : {0,8,16})
                    vertex.color |= ((((pigment>>c)&255u)*rootShade+127u)/255u) << c;
            }
            if (split && guard > 0) {
                // Scale all channels together so bright tips retain their hue.
                const auto rgb = vertex.color;
                const auto peak = std::max({rgb&255u, (rgb>>8)&255u, (rgb>>16)&255u, 1u});
                const float weight = end ? std::min(255.f/peak, 1.f + loft*(.8f+.4f*ridge))
                                         : 1.f-.43f*guard;
                uint32_t color = 0xff000000u;
                for (int c : {0,8,16}) {
                    const float value = float((rgb>>c)&255u);
                    color |= uint32_t(std::min(255.f, value*weight+.5f)) << c;
                }
                vertex.color = color;
            }
            mesh.vertices.push_back(vertex);
        }
        if (split) {
            // Keep each thin face oriented towards the exterior. Winding
            // determines which side gets the interpolated surface normal.
            const auto& p = mesh.vertices[base].pos;
            const auto faceDir = cross(mesh.vertices[base+1].pos-p, tip-p);
            mesh.indices.insert(mesh.indices.end(), {base, base+1, base+2});
            if (dot(faceDir,n) < 0)
                std::swap(mesh.indices[mesh.indices.size()-2],mesh.indices.back());
        } else {
            for (uint32_t k = 0; k < 3; ++k)
                mesh.indices.insert(mesh.indices.end(), {base+k, base+(k+1)%3, base+3});
        }
    }
    return count;
}

// The native mesh and both lower levels share one immutable vertex/index prefix.
void addFurLods(Model& model, uint32_t tufts, uint32_t verticesPerTuft, uint32_t surfaceIndices) {
    const auto owner = model.meshes.size() - 1;
    for (uint32_t levelIndex = tufts < 4 ? 1u : 0u; levelIndex < 2; ++levelIndex) {
        const uint32_t keep = levelIndex == 0 ? tufts / 4 : 0;
        MeshDef level;
        level.name = model.meshes[owner].name + (keep ? "_fur_mid" : "_fur_base");
        auto p = model.meshes[owner].primitives.front();
        p.vertexCount -= (tufts - keep) * verticesPerTuft;
        // Only the prefix has a fixed three triangles per tuft.
        p.indexCount = surfaceIndices + keep * 9;
        level.primitives.push_back(p);
        model.meshes[owner].lods.push_back({int(model.meshes.size()), keep ? 320.f : 112.f, {}});
        model.meshes.push_back(std::move(level));
    }
}
} // namespace aiverse::modeling
