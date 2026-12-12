// Modeling library M1: volume field primitives, smooth booleans, local frames, mesh fields and sparse bricks.
#include <aiverselib/modeling/Modeling.h>
#include <aiverselib/modeling/SdfField.h>
#include <cmath>
#include <iostream>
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
static Mesh volumeOf(const std::string &fields, const std::string &root, int resolution, float half = 1.5f,
                     const std::string &extra = "") {
    const std::string h = std::to_string(half);
    return geometry(Json::parse(R"({"kind":"volumeCsg","resolution":)" + std::to_string(resolution) + R"(,"min":[-)" + h +
                                "," + "-" + h + ",-" + h + R"(],"max":[)" + h + "," + h + "," + h + R"(],"fields":)" +
                                fields + R"(,"root":")" + root + "\"" + extra + "}"));
}
static void near(double got, double want, double relative, const std::string &what) {
    check(std::abs(got - want) <= relative * std::abs(want), what + ": " + std::to_string(got) + " vs " + std::to_string(want));
}
int main() {
    try {
        const double pi = 3.14159265358979;
        // Exact primitives: enclosed volume against the closed form at 96 cells (sparse bricks).
        near(volume(volumeOf(R"([{"id":"b","op":"roundedBox","size":[1.6,1,1.2],"radius":0.1}])", "b", 96)),
             1.6 * 1 * 1.2 - (8 - 4 * pi / 3) * 0.001 - 2 * (1.4 + 0.8 + 1.0) * (4 - pi) * 0.01 / 1, 0.02, "rounded box volume");
        near(volume(volumeOf(R"([{"id":"t","op":"torus","radius":0.8,"tube":0.25}])", "t", 96)),
             2 * pi * pi * 0.8 * 0.25 * 0.25, 0.02, "torus volume");
        near(volume(volumeOf(R"([{"id":"c","op":"capsule","radius":0.3,"size":[1,1.2,1]}])", "c", 96)),
             pi * 0.09 * 1.2 + 4. / 3 * pi * 0.027, 0.02, "capsule volume");
        near(volume(volumeOf(R"([{"id":"c","op":"cone","radius":0.6,"topRadius":0.2,"size":[1,1.4,1]}])", "c", 96)),
             pi * 1.4 / 3 * (0.36 + 0.12 + 0.04), 0.02, "capped cone volume");
        near(volume(volumeOf(R"([{"id":"e","op":"ellipsoid","size":[2,1,1.4]}])", "e", 96)), 4. / 3 * pi * 0.35, 0.02,
             "ellipsoid volume");
        near(volume(volumeOf(R"([{"id":"p","op":"plane","center":[0,-0.5,0]}])", "p", 48)), 3 * 3 * 1.0, 0.01,
             "half space closed by the domain");

        // Smooth booleans add a fillet: more than the hard union, less than union plus a sphere around the join.
        const std::string two = R"([{"id":"a","op":"sphere","center":[-0.45,0,0],"radius":0.5},)"
                                R"({"id":"b","op":"sphere","center":[0.45,0,0],"radius":0.5},)";
        const double hard = volume(volumeOf(two + R"({"id":"u","op":"union","a":"a","b":"b"}])", "u", 96));
        const double soft = volume(volumeOf(two + R"({"id":"u","op":"smoothUnion","a":"a","b":"b","k":0.3}])", "u", 96));
        check(soft > hard * 1.01 && soft < hard * 1.25, "smooth union adds a fillet");
        const double cut = volume(volumeOf(two + R"({"id":"u","op":"subtract","a":"a","b":"b"}])", "u", 96));
        const double softCut = volume(volumeOf(two + R"({"id":"u","op":"smoothSubtract","a":"a","b":"b","k":0.3}])", "u", 96));
        check(softCut < cut && softCut > 0.5 * cut, "smooth subtract rounds the cut");
        const double meet = volume(volumeOf(two + R"({"id":"u","op":"intersect","a":"a","b":"b"}])", "u", 96));
        const double softMeet = volume(volumeOf(two + R"({"id":"u","op":"smoothIntersect","a":"a","b":"b","k":0.1}])", "u", 96));
        check(softMeet < meet && softMeet > 0, "smooth intersect shrinks the lens");

        // Shell keeps a wall of the given thickness; offset inflates.
        near(volume(volumeOf(R"([{"id":"s","op":"sphere","radius":1},{"id":"w","op":"shell","input":"s","thickness":0.1}])", "w", 128)),
             4. / 3 * pi * (std::pow(1.05, 3) - std::pow(0.95, 3)), 0.04, "shell volume");
        near(volume(volumeOf(R"([{"id":"s","op":"sphere","radius":0.8},{"id":"o","op":"offset","input":"s","amount":0.2}])", "o", 96)),
             4. / 3 * pi, 0.02, "offset sphere volume");

        // Local frames: rotation keeps the volume and moves the extent; mirror and repeat copy the shape.
        const Mesh slab = volumeOf(R"([{"id":"b","op":"roundedBox","size":[2,0.2,0.2],"radius":0,"rotation":[0,0,1.5707963]}])", "b", 96);
        float maxY = -1e9f, maxX = -1e9f;
        for (const auto &v : slab.vertices) maxY = std::max(maxY, v.pos.y), maxX = std::max(maxX, v.pos.x);
        check(maxY > 0.95f && maxX < 0.15f, "rotation about Z turns X into Y");
        near(volume(slab), 2 * 0.2 * 0.2, 0.03, "rotated box volume");
        near(volume(volumeOf(R"([{"id":"s","op":"sphere","center":[0.6,0,0],"radius":0.3,"mirror":"x"}])", "s", 96)),
             2 * 4. / 3 * pi * 0.027, 0.03, "mirror copies the sphere");
        near(volume(volumeOf(R"([{"id":"s","op":"sphere","radius":0.15,"repeat":{"spacing":[0.5,0,0.5],"count":[4,1,3]}}])", "s", 128)),
             12 * 4. / 3 * pi * 0.003375, 0.05, "repeat makes 4 x 3 spheres");
        const Mesh twisted = volumeOf(R"([{"id":"b","op":"roundedBox","size":[1,2,0.3],"radius":0,"twist":0.7}])", "b", 96);
        near(volume(twisted), 1 * 2 * 0.3, 0.05, "twist keeps volume");

        // Mesh distance field from a closed mesh geometry.
        near(volume(volumeOf(R"([{"id":"m","op":"mesh","geometry":{"kind":"box","size":[1,0.8,0.6]},"dimension":48}])", "m", 96)),
             1 * 0.8 * 0.6, 0.03, "mesh field volume");
        near(volume(volumeOf(R"([{"id":"m","op":"mesh","geometry":{"kind":"sphere","radius":0.7,"segments":48,"rings":24},"dimension":48},)"
                             R"({"id":"c","op":"capsule","radius":0.2,"size":[1,3,1]},{"id":"s","op":"smoothSubtract","a":"m","b":"c","k":0.05}])", "s", 96)),
             4. / 3 * pi * 0.343 - pi * 0.04 * 1.4, 0.05, "mesh field minus a capsule");

        // Sparse bricks: skipping empty bricks gives exactly the triangles of meshing every brick.
        const std::string ring = R"([{"id":"t","op":"torus","radius":0.9,"tube":0.2,"rotation":[0.4,0,0]},)"
                                 R"({"id":"b","op":"roundedBox","center":[0.5,0.3,0],"size":[0.6,0.6,0.6],"radius":0.1},)"
                                 R"({"id":"u","op":"smoothUnion","a":"t","b":"b","k":0.2},)"
                                 R"({"id":"n","op":"noise","input":"u","frequency":4,"amplitude":0.02,"seed":3}])";
        const Mesh sparse = volumeOf(ring, "n", 160);
        const Mesh full = volumeOf(ring, "n", 160, 1.5f, R"(,"skipEmpty":false)");
        bool same = sparse.indices == full.indices && sparse.vertices.size() == full.vertices.size();
        for (size_t i = 0; same && i < sparse.vertices.size(); ++i)
            same = sparse.vertices[i].pos.x == full.vertices[i].pos.x && sparse.vertices[i].pos.y == full.vertices[i].pos.y &&
                   sparse.vertices[i].pos.z == full.vertices[i].pos.z && sparse.vertices[i].nrm.x == full.vertices[i].nrm.x;
        check(same && !sparse.vertices.empty(), "skipped bricks hold no surface");
        // A field that reaches the domain bounds is closed there, also across brick edges at 120 cells (not a multiple of 16).
        near(volume(volumeOf(R"([{"id":"b","op":"box","size":[5,5,5]}])", "b", 120, 1.0f)), 8.0, 0.001, "closed domain");
        // Higher resolution converges on the sphere volume.
        near(volume(volumeOf(R"([{"id":"s","op":"sphere","radius":1}])", "s", 200)), 4. / 3 * pi, 0.003, "sphere at 200 cells");

        // Validation.
        auto rejects = [&](const std::string &fields, const std::string &root, const std::string &why, int resolution = 16) {
            bool threw = false;
            try { volumeOf(fields, root, resolution); } catch (const std::exception &) { threw = true; }
            check(threw, why);
        };
        rejects(R"([{"id":"b","op":"roundedBox","size":[1,1,1],"radius":0.6}])", "b", "rounded box radius above half size");
        rejects(R"([{"id":"a","op":"sphere"},{"id":"b","op":"sphere"},{"id":"u","op":"smoothUnion","a":"a","b":"b","k":0}])", "u", "k must be positive");
        rejects(R"([{"id":"s","op":"sphere","mirror":"w"}])", "s", "unknown mirror axis");
        rejects(R"([{"id":"s","op":"sphere","repeat":{"spacing":[1,1,1],"count":[65,1,1]}}])", "s", "repeat count limit");
        rejects(R"([{"id":"m","op":"mesh","geometry":{"kind":"volumeCsg"}}])", "m", "nested volume mesh field");
        rejects(R"([{"id":"s","op":"sphere"}])", "s", "resolution above 512", 513);
        std::cout << checks << " volume field checks passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
