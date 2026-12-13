// Modeling library M2: mesh operations (weld, smooth, displace, solidify, decimate, remesh).
#include <aiverselib/modeling/MeshOps.h>
#include <aiverselib/modeling/Modeling.h>
#include <cmath>
#include <iostream>
#include <map>
using namespace aiverse;
using namespace aiverse::modeling;
namespace aiverse::platform {
bool readContentFile(const std::string &, std::string &) { return false; }
} // namespace aiverse::platform
static int checks = 0;
static void check(bool b, const std::string &s) {
    ++checks;
    if (!b) throw std::runtime_error(s);
}
static double volume(const Mesh &m) {
    double v = 0;
    for (size_t i = 0; i < m.indices.size(); i += 3)
        v += dot(m.vertices[m.indices[i]].pos, cross(m.vertices[m.indices[i + 1]].pos, m.vertices[m.indices[i + 2]].pos)) / 6.;
    return v;
}
[[maybe_unused]] static double area(const Mesh &m) {
    double a = 0;
    for (size_t i = 0; i < m.indices.size(); i += 3)
        a += .5 * length(cross(m.vertices[m.indices[i + 1]].pos - m.vertices[m.indices[i]].pos,
                               m.vertices[m.indices[i + 2]].pos - m.vertices[m.indices[i]].pos));
    return a;
}
// Mean squared distance from the origin minus r, a roughness measure for spheres.
static double sphereError(const Mesh &m, double r) {
    double e = 0;
    for (const auto &v : m.vertices) e += std::pow(length(v.pos) - r, 2);
    return std::sqrt(e / double(m.vertices.size()));
}
static bool closed(const Mesh &m) {
    const auto t = meshTopology(m);
    std::map<std::pair<uint32_t, uint32_t>, int> uses;
    for (size_t i = 0; i < m.indices.size(); i += 3)
        for (int k = 0; k < 3; ++k) {
            const uint32_t a = t.remap[m.indices[i + k]], b = t.remap[m.indices[i + (k + 1) % 3]];
            ++uses[{std::min(a, b), std::max(a, b)}];
        }
    for (const auto &[e, n] : uses)
        if (n != 2) return false;
    return true;
}
static Mesh build(const std::string &spec) { return geometry(Json::parse(spec)); }
static bool throws(const std::string &spec) {
    try {
        build(spec);
    } catch (const std::exception &) {
        return true;
    }
    return false;
}
int main() {
    try {
        const std::string sphere = R"({"kind":"sphere","radius":1,"segments":48,"rings":32,"modifiers":[)";
        // Displace: deterministic, seams stay closed, the surface gets rough.
        const Mesh rough = build(sphere + R"({"kind":"displace","amplitude":0.08,"frequency":10,"seed":7,"octaves":2}]})");
        const Mesh rough2 = build(sphere + R"({"kind":"displace","amplitude":0.08,"frequency":10,"seed":7,"octaves":2}]})");
        check(rough.vertices.size() == rough2.vertices.size() && std::equal(rough.vertices.begin(), rough.vertices.end(), rough2.vertices.begin(),
              [](const ModelVertex &a, const ModelVertex &b) { return a.pos.x == b.pos.x && a.pos.y == b.pos.y && a.pos.z == b.pos.z; }),
              "displace is deterministic");
        const double e0 = sphereError(build(sphere + "]}"), 1), e1 = sphereError(rough, 1);
        check(e1 > 4 * e0 && e1 < 0.12, "displace roughens within its amplitude: " + std::to_string(e1));
        check(closed(rough), "displaced sphere stays closed (seams move together)");
        // Smooth: Taubin removes the roughness without shrinking; plain Laplacian (mu 0) shrinks.
        const Mesh smooth = build(sphere + R"({"kind":"displace","amplitude":0.08,"frequency":10,"seed":7,"octaves":2},)"
                                           R"({"kind":"smooth","iterations":20}]})");
        const Mesh shrunk = build(sphere + R"({"kind":"displace","amplitude":0.08,"frequency":10,"seed":7,"octaves":2},)"
                                           R"({"kind":"smooth","iterations":20,"mu":0}]})");
        auto meanRadius = [](const Mesh &m) { double s = 0; for (const auto &v : m.vertices) s += length(v.pos); return s / double(m.vertices.size()); };
        check(sphereError(smooth, meanRadius(smooth)) < 0.5 * sphereError(rough, meanRadius(rough)), "smooth reduces roughness");
        check(std::abs(meanRadius(smooth) - meanRadius(rough)) < 0.02, "Taubin keeps the size: " + std::to_string(meanRadius(smooth)));
        check(meanRadius(shrunk) < meanRadius(smooth) - 0.02, "plain Laplacian shrinks");
        // Open grid: pinned boundary stays, solidify closes it with the expected volume.
        std::string grid = R"({"kind":"mesh","vertices":[)";
        std::string idx;
        const int g = 8;
        for (int z = 0; z <= g; ++z)
            for (int x = 0; x <= g; ++x)
                grid += (x || z ? "," : "") + std::string("[") + std::to_string(x / double(g)) + ",0," + std::to_string(z / double(g)) + "]";
        for (int z = 0; z < g; ++z)
            for (int x = 0; x < g; ++x) {
                const int a = z * (g + 1) + x, b = a + 1, c = a + g + 1, d = c + 1;
                idx += (idx.empty() ? "" : ",") + std::to_string(a) + "," + std::to_string(c) + "," + std::to_string(b) + "," +
                       std::to_string(b) + "," + std::to_string(c) + "," + std::to_string(d);
            }
        grid += "],\"indices\":[" + idx + "]";
        const Mesh plate = build(grid + R"(,"modifiers":[{"kind":"solidify","thickness":0.05}]})");
        check(closed(plate), "solidify closes an open sheet");
        check(std::abs(std::abs(volume(plate)) - 0.05) < 1e-4, "solidify volume = area x thickness: " + std::to_string(volume(plate)));
        check(volume(plate) > 0, "solidify keeps outward winding");
        const Mesh bumpy = build(grid + R"(,"modifiers":[{"kind":"displace","amplitude":0.05,"frequency":5},{"kind":"smooth","iterations":5}]})");
        bool cornersStay = false;
        for (const auto &v : bumpy.vertices) cornersStay |= v.pos.x == 0 && v.pos.z == 0;
        check(cornersStay, "pinned boundary keeps the corner in the plane footprint");
        // Weld: a box's split faces become 8 shared corners.
        const Mesh box = build(R"({"kind":"box","modifiers":[{"kind":"weld"}]})");
        check(box.vertices.size() == 8 && closed(box), "weld merges box corners: " + std::to_string(box.vertices.size()));
        // Decimate: fewer triangles, shape kept.
        const Mesh dense = build(sphere + "]}");
        const Mesh lean = build(sphere + R"({"kind":"decimate","ratio":0.25}]})");
        check(lean.indices.size() <= dense.indices.size() * 0.3 && lean.indices.size() > dense.indices.size() * 0.1,
              "decimate reaches about the ratio: " + std::to_string(lean.indices.size() / 3) + " of " + std::to_string(dense.indices.size() / 3));
        check(std::abs(volume(lean) - volume(dense)) < 0.03 * volume(dense), "decimate keeps the volume");
        // Remesh: a box becomes an even surface with the same volume.
        const Mesh re = build(R"({"kind":"box","size":[1,0.6,0.8],"modifiers":[{"kind":"remesh","resolution":64}]})");
        check(std::abs(volume(re) - 0.48) < 0.03 * 0.48, "remesh keeps the box volume: " + std::to_string(volume(re)));
        check(closed(re) && re.indices.size() > 3000, "remesh gives a closed dense surface");
        // CPU reference functions used by the GPU twin.
        const auto topology = meshTopology(dense);
        check(topology.offsets.size() == topology.positions.size() + 1 && topology.neighbors.size() == topology.offsets.back(), "CSR topology");
        // Rejected parameters.
        check(throws(sphere + R"({"kind":"smooth","iterations":0}]})"), "smooth iterations 0 rejected");
        check(throws(sphere + R"({"kind":"smooth","lambda":1.5}]})"), "smooth lambda > 1 rejected");
        check(throws(sphere + R"({"kind":"displace","octaves":9}]})"), "displace octaves > 8 rejected");
        check(throws(sphere + R"({"kind":"displace","frequency":0}]})"), "displace frequency 0 rejected");
        check(throws(sphere + R"({"kind":"solidify","thickness":-1}]})"), "negative solidify rejected");
        check(throws(sphere + R"({"kind":"decimate","ratio":0}]})"), "decimate ratio 0 rejected");
        check(throws(sphere + R"({"kind":"remesh","resolution":4}]})"), "remesh resolution 4 rejected");
        check(throws(sphere + R"({"kind":"weld","distance":5}]})"), "weld distance 5 rejected");
        // The catalog lists the new modifiers.
        const auto cat = catalog().dump();
        for (const char *k : {"weld", "smooth", "displace", "solidify", "decimate", "remesh"})
            check(cat.find(std::string("\"") + k + "\"") != std::string::npos, std::string("catalog lists ") + k);
    } catch (const std::exception &e) {
        std::cerr << "modeling mesh ops FAIL after " << checks << " checks: " << e.what() << "\n";
        return 1;
    }
    std::cout << "modeling mesh ops PASS (" << checks << " checks)\n";
    return 0;
}
