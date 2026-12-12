// Modeling library M8: pre-fractured pieces for FRACTURE (engine/world/FractureEcs.h).
//
// fractureDocument splits one node into Voronoi pieces that stay editable: the node becomes a construction node, each
// Voronoi cell becomes a construction mesh node, and each piece is a boolean intersect of the two (so changing the
// original geometry re-cuts every piece). Cells are the node's box clipped by the bisector planes of seeded sites
// (deterministic for a seed). Pieces whose cells share a face get a bond with the shared cell-face area, the input a
// FRACTURE author needs for Member / Bond. Authoring-time and rare, so out of the GPU twin rule's scope.
#include <aiverselib/modeling/Modeling.h>
#include <aiverselib/algorithms/Random.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <tuple>
namespace aiverse::modeling {
namespace {
struct D3 {
    double x = 0, y = 0, z = 0;
};
D3 operator+(D3 a, D3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
D3 operator-(D3 a, D3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
D3 operator*(D3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dotd(D3 a, D3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
D3 crossd(D3 a, D3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double lend(D3 a) { return std::sqrt(dotd(a, a)); }
struct Face {
    std::vector<D3> points; // convex, any winding
    int neighbour = -1;     // -1: bounding box side
};
using Cell = std::vector<Face>;

Cell boxCell(D3 lo, D3 hi) {
    auto p = [&](int i) { return D3{i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z}; };
    const int faces[6][4] = {{0, 2, 6, 4}, {1, 5, 7, 3}, {0, 4, 5, 1}, {2, 3, 7, 6}, {0, 1, 3, 2}, {4, 6, 7, 5}};
    Cell c;
    for (auto &f : faces) c.push_back({{p(f[0]), p(f[1]), p(f[2]), p(f[3])}, -1});
    return c;
}
// Keep the half space dot(n, x) <= d; the cut face is tagged with `neighbour`.
void clip(Cell &cell, D3 n, double d, int neighbour) {
    Cell out;
    std::vector<D3> cut;
    for (auto &f : cell) {
        Face kept{{}, f.neighbour};
        const size_t m = f.points.size();
        for (size_t i = 0; i < m; ++i) {
            const D3 a = f.points[i], b = f.points[(i + 1) % m];
            const double da = dotd(n, a) - d, db = dotd(n, b) - d;
            if (da <= 0) kept.points.push_back(a);
            if ((da < 0 && db > 0) || (da > 0 && db < 0)) {
                const D3 x = a + (b - a) * (da / (da - db));
                kept.points.push_back(x);
                cut.push_back(x);
            } else if (da == 0)
                cut.push_back(a);
        }
        if (kept.points.size() >= 3) out.push_back(std::move(kept));
    }
    if (cut.size() >= 3) {
        D3 c{};
        for (auto p : cut) c = c + p;
        c = c * (1.0 / double(cut.size()));
        D3 u = std::fabs(n.x) < .9 ? crossd(n, {1, 0, 0}) : crossd(n, {0, 1, 0});
        u = u * (1 / lend(u));
        const D3 v = crossd(n, u);
        std::sort(cut.begin(), cut.end(), [&](D3 a, D3 b) {
            return std::atan2(dotd(a - c, v), dotd(a - c, u)) < std::atan2(dotd(b - c, v), dotd(b - c, u));
        });
        Face cap{{}, neighbour};
        for (auto p : cut)
            if (cap.points.empty() || lend(p - cap.points.back()) > 1e-9) cap.points.push_back(p);
        if (cap.points.size() > 2 && lend(cap.points.front() - cap.points.back()) <= 1e-9) cap.points.pop_back();
        if (cap.points.size() >= 3) out.push_back(std::move(cap));
    }
    cell = std::move(out);
}
double area(const Face &f) {
    D3 s{};
    for (size_t i = 1; i + 1 < f.points.size(); ++i) s = s + crossd(f.points[i] - f.points[0], f.points[i + 1] - f.points[0]);
    return lend(s) * .5;
}
D3 centroid(const Cell &cell) {
    D3 c{};
    size_t n = 0;
    for (auto &f : cell)
        for (auto p : f.points) c = c + p, ++n;
    return n ? c * (1.0 / double(n)) : c;
}
Json number3(D3 p) {
    auto a = Json::array();
    for (double c : {p.x, p.y, p.z}) a.push(Json::number(c, 6));
    return a;
}
// Closed, outward-wound triangle mesh of a convex cell with welded corners.
Json cellMesh(const Cell &cell) {
    const D3 centre = centroid(cell);
    std::map<std::tuple<double, double, double>, int64_t> index;
    auto vertices = Json::array(), indices = Json::array();
    auto at = [&](D3 p) {
        auto [it, added] = index.emplace(std::make_tuple(p.x, p.y, p.z), int64_t(index.size()));
        if (added) vertices.push(number3(p));
        return it->second;
    };
    for (auto &f : cell) {
        D3 normal{};
        for (size_t i = 1; i + 1 < f.points.size(); ++i)
            normal = normal + crossd(f.points[i] - f.points[0], f.points[i + 1] - f.points[0]);
        const bool flip = dotd(normal, f.points[0] - centre) < 0;
        for (size_t i = 1; i + 1 < f.points.size(); ++i) {
            const int64_t a = at(f.points[0]), b = at(f.points[i]), c = at(f.points[i + 1]);
            indices.push(Json::number(a));
            indices.push(Json::number(flip ? c : b));
            indices.push(Json::number(flip ? b : c));
        }
    }
    auto g = Json::object();
    g.set("kind", Json::string("mesh"));
    g.set("vertices", vertices);
    g.set("indices", indices);
    return g;
}
} // namespace

Json fractureDocument(const Json &document, const std::string &nodeId, int pieces, uint64_t seed) {
    require(pieces >= 2 && pieces <= 32, "pieces must be 2..32");
    const auto built = build(document);
    const auto &model = *built.model;
    const int index = model.findNode(nodeId);
    require(index >= 0 && model.nodes[size_t(index)].mesh >= 0, "node '" + nodeId + "' has no geometry to fracture");
    Json doc = document;
    Json *original = nullptr;
    for (auto &n : doc.member("nodes").itemsMut())
        if (n.getStr("id") == nodeId) original = &n;
    require(original != nullptr, "fracture a document node (not a part instance child)");
    require((*original)["geometry"].isObject(), "node has no geometry");
    // Node-local bounds of the built mesh, padded so cell sides never coincide with the surface.
    D3 lo{1e30, 1e30, 1e30}, hi{-1e30, -1e30, -1e30};
    for (const auto &p : model.meshes[size_t(model.nodes[size_t(index)].mesh)].primitives)
        for (uint32_t j = 0; j < p.indexCount; ++j) {
            const auto v = model.vertices[model.indices[p.firstIndex + j]].pos;
            lo = {std::min(lo.x, double(v.x)), std::min(lo.y, double(v.y)), std::min(lo.z, double(v.z))};
            hi = {std::max(hi.x, double(v.x)), std::max(hi.y, double(v.y)), std::max(hi.z, double(v.z))};
        }
    const D3 pad = (hi - lo) * 0.0371 + D3{1e-3, 1e-3, 1e-3};
    lo = lo - pad;
    hi = hi + pad;
    // Sites inside the unpadded bounds, deterministic for the seed.
    lib::algorithms::Pcg32 rng(seed, 0x6672616374ull);
    auto unit = [&] { return double(rng.next()) / 4294967296.0; };
    std::vector<D3> sites;
    for (int k = 0; k < pieces; ++k) {
        const D3 a = lo + pad, b = hi - pad;
        sites.push_back({a.x + (b.x - a.x) * unit(), a.y + (b.y - a.y) * unit(), a.z + (b.z - a.z) * unit()});
    }
    std::vector<Cell> cells;
    for (int i = 0; i < pieces; ++i) {
        Cell cell = boxCell(lo, hi);
        for (int j = 0; j < pieces && cell.size() >= 4; ++j) {
            if (i == j) continue;
            const D3 n = sites[size_t(j)] - sites[size_t(i)];
            const double len = lend(n);
            if (len < 1e-9) continue;
            const D3 u = n * (1 / len);
            clip(cell, u, dotd(u, (sites[size_t(i)] + sites[size_t(j)]) * .5), j);
        }
        cells.push_back(std::move(cell));
    }
    // Rewrite: original -> construction; cell k -> construction mesh; piece k = original ∩ cell k, child of original.
    original->set("construction", Json::fromBool(true));
    const Json material = (*original)["material"];
    auto &nodes = doc.member("nodes");
    std::vector<std::string> ids;
    for (int k = 0; k < pieces; ++k) {
        if (cells[size_t(k)].size() < 4) continue;
        const std::string cellId = nodeId + ".cell" + std::to_string(k), pieceId = nodeId + ".piece" + std::to_string(k);
        auto cellNode = Json::object();
        cellNode.set("id", Json::string(cellId));
        cellNode.set("construction", Json::fromBool(true));
        cellNode.set("geometry", cellMesh(cells[size_t(k)]));
        nodes.push(cellNode);
        auto piece = Json::object();
        piece.set("id", Json::string(pieceId));
        piece.set("parent", Json::string(nodeId));
        if (!material.isNull()) piece.set("material", material);
        auto g = Json::object();
        g.set("kind", Json::string("boolean"));
        g.set("operation", Json::string("intersect"));
        g.set("a", Json::string(nodeId));
        g.set("b", Json::string(cellId));
        piece.set("geometry", g);
        nodes.push(piece);
        ids.push_back(pieceId);
    }
    // Drop pieces the intersection leaves empty (cells outside a non-box shape).
    std::set<std::string> kept;
    {
        const auto again = build(doc);
        for (auto &id : ids) {
            const int n = again.model->findNode(id);
            if (n < 0 || again.model->nodes[size_t(n)].mesh < 0) continue;
            size_t triangles = 0;
            for (auto &p : again.model->meshes[size_t(again.model->nodes[size_t(n)].mesh)].primitives) triangles += p.indexCount / 3;
            if (triangles) kept.insert(id);
        }
    }
    auto &list = nodes.itemsMut();
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&](const Json &n) {
                                  const auto id = n.getStr("id");
                                  const auto dot = id.rfind(".piece");
                                  if (dot != std::string::npos && id.compare(0, dot, nodeId) == 0 && !kept.count(id)) return true;
                                  const auto cdot = id.rfind(".cell");
                                  if (cdot != std::string::npos && id.compare(0, cdot, nodeId) == 0 &&
                                      !kept.count(nodeId + ".piece" + id.substr(cdot + 5)))
                                      return true;
                                  return false;
                              }),
               list.end());
    auto bonds = Json::array();
    for (int i = 0; i < pieces; ++i)
        for (auto &f : cells[size_t(i)]) {
            const int j = f.neighbour;
            if (j <= i) continue;
            const auto a = nodeId + ".piece" + std::to_string(i), b = nodeId + ".piece" + std::to_string(j);
            if (!kept.count(a) || !kept.count(b)) continue;
            auto bond = Json::object();
            bond.set("a", Json::string(a));
            bond.set("b", Json::string(b));
            bond.set("area", Json::number(area(f), 6));
            bonds.push(bond);
        }
    auto piecesJson = Json::array();
    for (int k = 0; k < pieces; ++k) {
        const auto id = nodeId + ".piece" + std::to_string(k);
        if (!kept.count(id)) continue;
        auto p = Json::object();
        p.set("id", Json::string(id));
        p.set("site", number3(sites[size_t(k)]));
        piecesJson.push(p);
    }
    auto out = Json::object();
    out.set("document", doc);
    out.set("pieces", piecesJson);
    out.set("bonds", bonds);
    return out;
}
} // namespace aiverse::modeling
