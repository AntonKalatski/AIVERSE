// Modeling library: sculpt brushes (push, pull, smooth, flatten, mask), symmetry, strokes in documents and strokes
// drawn on the preview.
#include <aiverselib/modeling/SculptDocument.h>
#include <cmath>
#include <functional>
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
static bool throws(const std::function<void()> &f) {
    try {
        f();
    } catch (const std::exception &) {
        return true;
    }
    return false;
}
static Json doc(const std::string &nodes) {
    return Json::parse(R"({"version":1,"parameters":{},"materials":[{"id":"default"}],"clips":[],"skins":[],"graph":null,"nodes":)" + nodes + "}");
}
static const std::string kSphere = R"({"kind":"sphere","radius":1,"segments":64,"rings":48)";
static Json sphereDoc(const std::string &modifiers = "") {
    return doc(R"([{"id":"ball","geometry":)" + kSphere + (modifiers.empty() ? "" : R"(,"modifiers":[)" + modifiers + "]") + "}}]");
}
// Node vertex positions of the first node in the built model (node-local).
static std::vector<float3> positions(const Json &d) {
    const auto b = build(d);
    std::vector<float3> out;
    for (const auto &v : b.model->vertices) out.push_back(v.pos);
    return out;
}
static float maxAbs(const std::vector<float3> &a, const std::vector<float3> &b) {
    float e = 0;
    for (size_t i = 0; i < a.size(); ++i) e = std::max(e, length(a[i] - b[i]));
    return e;
}
static std::string point(float3 p, float3 n, float pressure = 1) {
    char s[160];
    std::snprintf(s, sizeof s, "[%g,%g,%g,%g,%g,%g,%g]", p.x, p.y, p.z, n.x, n.y, n.z, pressure);
    return s;
}
static std::string stroke(const std::string &brush, float radius, float strength, const std::vector<float3> &pts, const std::string &symmetry = "") {
    std::string s = R"({"brush":")" + brush + R"(","radius":)" + std::to_string(radius) + R"(,"strength":)" + std::to_string(strength);
    if (!symmetry.empty()) s += R"(,"symmetry":")" + symmetry + "\"";
    s += R"(,"points":[)";
    for (size_t i = 0; i < pts.size(); ++i) s += (i ? "," : "") + point(pts[i], normalize(pts[i]));
    return s + "]}";
}
static std::string sculptMod(const std::string &strokes, bool showMask = false) {
    return std::string(R"({"kind":"sculpt",)") + (showMask ? R"("showMask":true,)" : "") + R"("strokes":[)" + strokes + "]}";
}

int main() {
    try {
        // Dab placement: spacing along the polyline, first point always a dab; mirrors per symmetry axis.
        {
            SculptStroke s;
            s.radius = .2f;
            s.spacing = .25f;   // 0.05 apart
            s.points = {{{0, 0, 0}, {0, 1, 0}, 1}, {{1, 0, 0}, {0, 1, 0}, 0}};
            const auto d = sculptDabs(s);
            check(d.size() == 21, "1 m at 5 cm spacing gives 21 dabs, got " + std::to_string(d.size()));
            check(std::abs(d[10].center.x - .5f) < 1e-4f && std::abs(d[10].strength - .25f) < 1e-3f, "dabs interpolate position and pressure");
            s.symmetry = 1;
            s.points = {{{.5f, .1f, 0}, {1, 0, 0}, 1}};
            const auto m = sculptDabs(s);
            check(m.size() == 2 && m[1].center.x == -.5f && m[1].normal.x == -1 && m[1].center.y == .1f, "x mirror flips centre and normal");
            check((m[0].clip & 3u) == 1u && (m[1].clip & 3u) == 2u, "mirror pair splits the mesh at x = 0");
            s.symmetry = 7;
            check(sculptDabs(s).size() == 8, "xyz symmetry gives eight dabs");
            SculptStroke inv;
            inv.brush = SculptBrush::MaskInvert;
            check(sculptDabs(inv).size() == 1, "mask invert is one global dab");
        }
        const auto base = positions(sphereDoc());
        const float3 top{0, 1, 0};
        // Pull raises the surface under the stroke, push lowers it, far vertices keep their place.
        {
            const auto pulled = positions(sphereDoc(sculptMod(stroke("pull", .3f, 1, {top}))));
            const auto pushed = positions(sphereDoc(sculptMod(stroke("push", .3f, 1, {top}))));
            check(pulled.size() == base.size(), "sculpt keeps the vertex count");
            float up = 0, down = 0, far = 0;
            for (size_t i = 0; i < base.size(); ++i) {
                if (length(base[i] - top) < .05f) { up = std::max(up, length(pulled[i])); down = std::max(down, 1 - length(pushed[i])); }
                if (length(base[i] - top) > .31f) far = std::max({far, length(pulled[i] - base[i]), length(pushed[i] - base[i])});
            }
            check(up > 1.025f && up < 1.031f, "pull moves the centre out by ~r * 0.1, got " + std::to_string(up));
            check(down > .025f && down < .031f, "push moves the centre in by ~r * 0.1");
            check(far < 1e-6f, "vertices outside the radius stay put, moved " + std::to_string(far));
            check(maxAbs(positions(sphereDoc(sculptMod(stroke("pull", .3f, 1, {top})))), pulled) == 0, "sculpt replay is deterministic");
        }
        // A stroke along an arc keeps pulling: more dabs, larger displacement.
        {
            std::vector<float3> arc;
            for (int k = 0; k <= 10; ++k) arc.push_back(normalize(float3{std::sin(k * .05f), std::cos(k * .05f), 0}));
            const auto a = positions(sphereDoc(sculptMod(stroke("pull", .2f, .5f, arc))));
            check(maxAbs(a, base) > .012f, "an arc stroke accumulates");
        }
        // Smooth flattens a pulled bump; flatten pulls vertices towards the dab plane.
        {
            const std::string bump = stroke("pull", .25f, 1, {top});
            const auto bumped = positions(sphereDoc(sculptMod(bump + "," + bump + "," + bump)));
            const auto smoothed = positions(sphereDoc(sculptMod(bump + "," + bump + "," + bump + "," + stroke("smooth", .4f, 1, {top}))));
            float hb = 0, hs = 0;
            for (size_t i = 0; i < base.size(); ++i) { hb = std::max(hb, length(bumped[i])); hs = std::max(hs, length(smoothed[i])); }
            check(hs < hb - .005f, "smooth lowers the bump peak");
            const auto flat = positions(sphereDoc(sculptMod(stroke("flatten", .4f, 1, {top}))));
            float before = 0, after = 0;
            for (size_t i = 0; i < base.size(); ++i)
                if (length(base[i] - top) < .3f) { before += 1 - base[i].y; after += 1 - flat[i].y; }
            check(after < before * .7f, "flatten moves the cap towards the tangent plane y = 1");
        }
        // Mask protects; unmask, invert and clear change what is protected.
        {
            const std::string mask = stroke("mask", .5f, 1, {top});
            const std::string pull = stroke("pull", .3f, 1, {top});
            const auto masked = positions(sphereDoc(sculptMod(mask + "," + pull)));
            float centre = 0;
            for (size_t i = 0; i < base.size(); ++i)
                if (length(base[i] - top) < .05f) centre = std::max(centre, length(masked[i] - base[i]));
            check(centre < 1e-4f, "fully masked centre does not move");
            const auto inverted = positions(sphereDoc(sculptMod(mask + R"(,{"brush":"maskInvert"},)" + pull)));
            check(maxAbs(inverted, base) > .025f, "inverted mask frees the centre");
            const auto cleared = positions(sphereDoc(sculptMod(mask + R"(,{"brush":"maskClear"},)" + pull)));
            check(maxAbs(cleared, positions(sphereDoc(sculptMod(pull)))) < 1e-6f, "cleared mask equals no mask");
            const auto erased = positions(sphereDoc(sculptMod(mask + "," + stroke("unmask", .5f, 1, {top}) + "," + pull)));
            check(maxAbs(erased, base) > .02f, "unmask erases the mask");
            const auto shown = build(sphereDoc(sculptMod(mask, true)));
            bool tinted = false;
            for (const auto &v : shown.model->vertices) tinted = tinted || (v.color & 0xffu) != ((v.color >> 8) & 0xffu);
            check(tinted, "showMask tints masked vertices");
        }
        // Symmetry: a stroke on +x with x symmetry gives a mirror-symmetric result.
        {
            const float3 side = normalize(float3{.97f, .15f, .1f});
            auto extent = [](const std::vector<float3> &p) {
                float lo = 0, hi = 0;
                for (auto v : p) { lo = std::min(lo, v.x); hi = std::max(hi, v.x); }
                return std::pair{lo, hi};
            };
            const auto one = extent(positions(sphereDoc(sculptMod(stroke("pull", .4f, 1, {side})))));
            const auto both = extent(positions(sphereDoc(sculptMod(stroke("pull", .4f, 1, {side}, "x")))));
            check(one.second > -one.first + .01f, "without symmetry only +x grows");
            check(std::abs(both.second + both.first) < 1e-4f && both.second > 1.01f, "x symmetry grows both sides equally");
        }
        // Documents: strokes append to the trailing sculpt modifier; errors are reported.
        {
            const auto d0 = sphereDoc();
            const auto d1 = sculptDocument(d0, "ball", Json::parse(stroke("pull", .3f, 1, {top})));
            const auto d2 = sculptDocument(d1, "ball", Json::parse(stroke("smooth", .3f, 1, {top})));
            const auto &mods = d2["nodes"][0]["geometry"]["modifiers"];
            check(mods.size() == 1 && mods[0]["strokes"].size() == 2, "second stroke joins the same sculpt modifier");
            check(mods[0]["strokes"][0]["points"][0].size() == 7, "stored points carry normal and pressure");
            check(maxAbs(positions(d1), base) > .02f, "document stroke sculpts the build");
            const auto d3 = edit(d2, Json::parse(R"([{"op":"put","collection":"nodes","id":"ball","value":{"geometry":)" + kSphere +
                                                 R"(,"modifiers":[{"kind":"sculpt","strokes":[]},{"kind":"smooth","iterations":1}]}}}])"));
            check(sculptDocument(d3, "ball", Json::parse(stroke("pull", .3f, 1, {top})))["nodes"][0]["geometry"]["modifiers"].size() == 3,
                  "a stroke after another modifier starts a new sculpt modifier");
            const auto rt = sculptStrokeJson(sculptStroke(Json::parse(stroke("push", .3f, .7f, {top}, "xz"))));
            check(rt.getStr("brush") == "push" && rt.getStr("symmetry") == "xz", "stroke JSON round trip");
            check(throws([&] { sculptDocument(d0, "nope", Json::parse(stroke("pull", .3f, 1, {top}))); }), "unknown node rejected");
            check(throws([&] { sculptDocument(d0, "ball", Json::parse(R"({"brush":"carve","points":[[0,1,0]]})")); }), "unknown brush rejected");
            check(throws([&] { sculptDocument(d0, "ball", Json::parse(R"({"brush":"pull","points":[]})")); }), "empty stroke rejected");
            check(throws([&] { sculptDocument(d0, "ball", Json::parse(R"({"brush":"pull","strength":2,"points":[[0,1,0]]})")); }), "strength > 1 rejected");
            check(throws([&] { sculptDocument(d0, "ball", Json::parse(R"({"brush":"pull","symmetry":"w","points":[[0,1,0]]})")); }), "bad symmetry rejected");
            const auto inst = doc(R"([{"id":"w","instance":{"part":"wheel"}}])");
            check(throws([&] { sculptDocument(inst, "w", Json::parse(stroke("pull", .3f, 1, {top}))); }), "instance node refused");
            check(catalog().dump().find("\"sculpt\"") != std::string::npos, "catalog lists the sculpt modifier");
        }
        // Strokes drawn on the preview: front view (yaw 0), a horizontal line through the centre of the sphere.
        {
            const auto d0 = sphereDoc();
            auto req = Json::parse(R"({"brush":"pull","yaw":0,"pitch":0,"radiusView":0.1,"strength":1,"symmetry":"x","points":[[0.4,0.5],[0.5,0.5,0.6],[0.6,0.5],[0.01,0.01]]})");
            const auto r = sculptScreenStroke(d0, req);
            check(r.getStr("node") == "ball" && r.getInt("used") == 3 && r.getInt("dropped") == 1, "three samples hit the ball, the corner misses");
            const auto &pts = r["stroke"]["points"];
            const float3 p0{float(pts[0][0].toDouble()), float(pts[0][1].toDouble()), float(pts[0][2].toDouble())};
            check(std::abs(length(p0) - 1) < .01f && p0.z > .7f, "picked point lies on the front of the sphere");
            check(std::abs(pts[1][6].toDouble() - .6) < 1e-6, "pen pressure is kept");
            const float radius = float(r["stroke"]["radius"].toDouble());
            check(radius > .1f && radius < .6f, "radiusView converts to a node-local radius, got " + std::to_string(radius));
            check(r["stroke"].getStr("symmetry") == "x", "brush settings pass through");
            const auto d1 = sculptDocument(d0, r.getStr("node"), r["stroke"]);
            float front = 0;
            for (const auto &v : positions(d1)) front = std::max(front, v.z);
            check(front > 1.02f, "preview stroke pulls the front surface towards the viewer");
            check(sculptScreenStroke(d0, Json::parse(R"({"points":[[0,0]],"yaw":0,"pitch":0})")).getStr("node").empty(), "all-miss stroke has no node");
        }
        // Mac recheck (Studio default view yaw .65, pitch .4, "Prepare mesh" remesh 96): a Mirror X stroke on the
        // remeshed (not mirror-symmetric) surface grows both sides by the same amount.
        {
            const auto d0 = sphereDoc(R"({"kind":"remesh","resolution":96,"dimension":96})");
            auto req = Json::parse(R"({"brush":"pull","yaw":0.65,"pitch":0.4,"radiusView":0.06,"strength":0.5,"symmetry":"x","points":[[0.62,0.45],[0.64,0.5],[0.62,0.55]]})");
            const auto r = sculptScreenStroke(d0, req);
            check(r.getInt("used") == 3, "remeshed ball takes the default-view stroke");
            const auto before = positions(d0), after = positions(sculptDocument(d0, r.getStr("node"), r["stroke"]));
            float pos = 0, neg = 0;
            for (size_t i = 0; i < before.size(); ++i) {
                const float grow = length(after[i]) - length(before[i]);
                (before[i].x >= 0 ? pos : neg) = std::max(before[i].x >= 0 ? pos : neg, grow);
            }
            std::cout << "mirror x on remeshed ball: +x " << pos << " -x " << neg << "\n";
            check(pos > .005f && std::abs(pos - neg) < .1f * pos, "mirror x grows both sides of the remeshed ball equally");
        }
        // Work budget: 4 m at 0.05 mm spacing is 80001 dabs (> 65536).
        {
            const std::string big = R"({"brush":"pull","radius":0.001,"spacing":0.05,"points":[[-2,1,0],[2,1,0]]})";
            check(throws([&] { build(sphereDoc(sculptMod(big))); }), "dab budget enforced");
        }
    } catch (const std::exception &e) {
        std::cerr << "modeling sculpt FAIL after " << checks << " checks: " << e.what() << "\n";
        return 1;
    }
    std::cout << "modeling sculpt PASS (" << checks << " checks)\n";
    return 0;
}
