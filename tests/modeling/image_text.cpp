// Modeling library: 3D text and logos (Outline.h) and model from a picture (ImageMatch.h).
#include <aiverselib/modeling/ImageMatch.h>
#include <aiverselib/modeling/Modeling.h>
#include <aiverselib/modeling/Outline.h>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <tuple>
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
    return Json::parse(R"({"version":1,"parameters":{},"materials":[{"id":"default","color":[0.8,0.5,0.2,1]}],"clips":[],"skins":[],"graph":null,"nodes":)" +
                       nodes + "}");
}
struct Stats {
    float3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    double volume = 0;
    size_t openEdges = 0, edges = 0;
};
// Bounds, signed volume (divergence theorem) and closedness: after welding equal positions every undirected edge must
// be used by exactly two triangles, once in each direction.
static Stats stats(const Mesh &m) {
    Stats s;
    std::map<std::tuple<float, float, float>, uint32_t> weld;
    std::vector<uint32_t> id(m.vertices.size());
    for (size_t i = 0; i < m.vertices.size(); ++i) {
        const auto p = m.vertices[i].pos;
        s.lo = {std::min(s.lo.x, p.x), std::min(s.lo.y, p.y), std::min(s.lo.z, p.z)};
        s.hi = {std::max(s.hi.x, p.x), std::max(s.hi.y, p.y), std::max(s.hi.z, p.z)};
        id[i] = weld.emplace(std::make_tuple(p.x, p.y, p.z), uint32_t(weld.size())).first->second;
    }
    std::map<std::pair<uint32_t, uint32_t>, int> directed;
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const auto a = m.vertices[m.indices[t]].pos, b = m.vertices[m.indices[t + 1]].pos, c = m.vertices[m.indices[t + 2]].pos;
        s.volume += double(a.x) * (double(b.y) * c.z - double(b.z) * c.y) - double(a.y) * (double(b.x) * c.z - double(b.z) * c.x) +
                    double(a.z) * (double(b.x) * c.y - double(b.y) * c.x);
        for (int k = 0; k < 3; ++k) {
            const uint32_t u = id[m.indices[t + size_t(k)]], v = id[m.indices[t + size_t((k + 1) % 3)]];
            if (u != v) ++directed[{u, v}];
        }
    }
    s.volume /= 6;
    for (const auto &[e, n] : directed) {
        ++s.edges;
        const auto it = directed.find({e.second, e.first});
        if (n != 1 || it == directed.end() || it->second != 1) ++s.openEdges;
    }
    return s;
}
static void writeFile(const std::string &path, const std::string &bytes) {
    std::ofstream f(path, std::ios::binary);
    f.write(bytes.data(), std::streamsize(bytes.size()));
}
// Synthetic picture: background colour, foreground drawn by a predicate over normalised (u, v) in 0..1, v down.
static std::vector<uint8_t> picture(int w, int h, const std::function<bool(float, float)> &inside, bool alpha = false) {
    std::vector<uint8_t> img(size_t(w) * size_t(h) * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t *p = &img[(size_t(y) * size_t(w) + size_t(x)) * 4];
            const bool in = inside((x + .5f) / float(w), (y + .5f) / float(h));
            if (in) p[0] = 40, p[1] = 90, p[2] = 160, p[3] = 255;
            else if (alpha) p[0] = 255, p[1] = 255, p[2] = 255, p[3] = 0;
            else p[0] = 250, p[1] = 248, p[2] = 245, p[3] = 255;
        }
    return img;
}
int main(int argc, char **argv) {
    const std::string dumpDir = argc > 1 ? argv[1] : "";
    try {
        // ---------------------------------------------------------------- text
        Json info;
        auto text = Json::parse(R"({"kind":"text","text":"AIVERSE","size":0.2,"depth":0.05})");
        auto mesh = outlineGeometry(text, nullptr, &info);
        auto s = stats(mesh);
        check(s.openEdges == 0, "text without bevel is closed (" + std::to_string(s.openEdges) + " open edges)");
        check(std::abs(s.lo.y) < 1e-6f && s.hi.y > .195f && s.hi.y < .215f, "cap height 0.2 m, bottom at 0: " + std::to_string(s.hi.y));
        check(std::abs(s.lo.z + .025f) < 1e-6f && std::abs(s.hi.z - .025f) < 1e-6f, "depth centred on z");
        check(std::abs(s.lo.x + s.hi.x) < .01f && s.hi.x - s.lo.x > .8f, "centred line, width " + std::to_string(s.hi.x - s.lo.x));
        check(info["regions"].integer() == 7 && info["holes"].integer() == 2, "AIVERSE: 7 letters, holes in A and R: " + info.dump(-1));
        check(s.volume > 0, "outward winding (positive volume)");
        // volume = cap area x depth without a bevel; cap area from the front cap triangles
        double capArea = 0;
        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            const auto &a = mesh.vertices[mesh.indices[t]], &b = mesh.vertices[mesh.indices[t + 1]], &c = mesh.vertices[mesh.indices[t + 2]];
            if (a.nrm.z > .99f && b.nrm.z > .99f && c.nrm.z > .99f)
                capArea += .5 * ((double(b.pos.x) - a.pos.x) * (double(c.pos.y) - a.pos.y) - (double(b.pos.y) - a.pos.y) * (double(c.pos.x) - a.pos.x));
        }
        check(std::abs(s.volume - capArea * .05) < 1e-6 * std::max(1.0, s.volume * 1e3), "volume = area x depth");
        // 'O' and 'B' holes, two lines, round bevel
        info = Json();
        auto round = Json::parse(R"({"kind":"text","text":"BOX\nob8","size":0.1,"depth":0.03,"bevel":0.002,"bevelProfile":"round","bevelSegments":4})");
        mesh = outlineGeometry(round, nullptr, &info);
        s = stats(mesh);
        check(s.openEdges == 0, "round-bevelled text is closed (" + std::to_string(s.openEdges) + ")");
        check(info["holes"].integer() == 7 && std::abs(info["bevel"].toDouble() - .002) < 1e-6, "holes B2 O1 o1 b1 8x2: " + info.dump(-1));
        check(s.hi.y > .2f, "two lines stack upwards from the bottom");
        // chamfer: the bevel insets the caps, not the outline
        auto chamfer = Json::parse(R"({"kind":"text","text":"H","size":0.5,"depth":0.1,"bevel":0.02})");
        auto plain = Json::parse(R"({"kind":"text","text":"H","size":0.5,"depth":0.1})");
        const auto sc = stats(outlineGeometry(chamfer)), sp = stats(outlineGeometry(plain));
        check(sc.openEdges == 0 && std::abs(sc.hi.y - sp.hi.y) < 1e-5f && std::abs(sc.lo.x - sp.lo.x) < 1e-5f, "chamfer keeps the outline");
        check(sc.volume < sp.volume && sc.volume > sp.volume * .7, "chamfer removes some volume");
        // too large a bevel for thin strokes is reduced with a warning
        info = Json();
        outlineGeometry(Json::parse(R"({"kind":"text","text":"il","size":0.1,"depth":0.5,"bevel":0.2})"), nullptr, &info);
        check(info["bevel"].toDouble() < .02 && info["warnings"].dump(-1).find("bevel reduced") != std::string::npos, "bevel reduced: " + info.dump(-1));
        check(throws([] { outlineGeometry(Json::parse(R"({"kind":"text","text":"x","font":"fonts/missing.ttf"})")); }), "project font needs a project");
        check(throws([] { outlineGeometry(Json::parse(R"({"kind":"text","text":"x","font":"../etc/x.ttf"})")); }), "no escaping paths");
        check(throws([] { outlineGeometry(Json::parse(R"({"kind":"text","text":""})")); }), "empty text rejected");
        info = Json();
        outlineGeometry(Json::parse(R"({"kind":"text","text":"A世B","size":0.1})"), nullptr, &info);
        check(info["warnings"].dump(-1).find("U+4E16") != std::string::npos, "missing glyph warned");
        check(builtinFonts().size() == 2, "two built-in fonts");
        // project fonts: copy a built-in TTF next to a temporary project
        {
            namespace fs = std::filesystem;
            const auto root = fs::temp_directory_path() / "aiverse_modeling_text_test";
            fs::create_directories(root / "fonts");
            // regular weight differs from semibold: different width for the same text
            setModelingProjectRoot(root.string());
            check(throws([] { outlineGeometry(Json::parse(R"({"kind":"text","text":"x","font":"fonts/none.otf"})")); }), "missing project font");
            setModelingProjectRoot("");
            const auto regular = stats(outlineGeometry(Json::parse(R"({"kind":"text","text":"WWW","font":"inter","size":0.1})")));
            const auto semibold = stats(outlineGeometry(Json::parse(R"({"kind":"text","text":"WWW","size":0.1})")));
            check(std::abs((regular.hi.x - regular.lo.x) - (semibold.hi.x - semibold.lo.x)) > 1e-3f, "built-in weights differ");
            fs::remove_all(root);
        }
        // ---------------------------------------------------------------- SVG
        const std::string svg = R"SVG(<?xml version="1.0"?>
<!-- logo -->
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 200 100">
  <defs><circle id="c" r="5"/></defs>
  <path fill-rule="evenodd" d="M0 0 H100 V100 H0 Z M50 25 A25 25 0 1 1 49.999 25 Z"/>
  <g transform="translate(150 50)"><circle r="40" style="fill:#f00"/></g>
  <rect x="0" y="0" width="10" height="10" fill="none"/>
  <use href="#c"/>
</svg>)SVG";
        info = Json();
        mesh = outlineGeometry(Json::parse(R"({"kind":"svg","height":1,"depth":0.1,"svg":)" + Json::string(svg).dump(-1) + "}"), nullptr, &info);
        s = stats(mesh);
        check(s.openEdges == 0, "SVG extrusion closed");
        check(info["regions"].integer() == 2 && info["holes"].integer() == 1, "square with hole + circle: " + info.dump(-1));
        check(std::abs(s.hi.y - 1) < 1e-4f && std::abs(s.lo.y) < 1e-6f && std::abs((s.hi.x - s.lo.x) - 1.9f) < 2e-3f, "fitted to 1 m high, 1.9 m wide");
        const double area = 1 - 3.14159265 * .0625 + 3.14159265 * .16;   // square minus r .25 plus circle r .4
        check(std::abs(s.volume - area * .1) < area * .1 * .01, "SVG area x depth within 1%: " + std::to_string(s.volume / .1) + " vs " + std::to_string(area));
        check(info["warnings"].dump(-1).find("unfilled") != std::string::npos && info["warnings"].dump(-1).find("<use>") != std::string::npos,
              "skipped elements reported: " + info["warnings"].dump(-1));
        check(throws([] { outlineGeometry(Json::parse(R"({"kind":"svg","svg":"<html></html>"})")); }), "not an SVG");
        check(throws([] { outlineGeometry(Json::parse(R"({"kind":"svg","svg":"<svg><path d='M0 0 Q'/></svg>"})")); }), "bad path data");
        // relative commands, smooth curves, polygon, transform matrix/rotate/scale
        mesh = outlineGeometry(Json::parse(R"({"kind":"svg","width":2,"depth":0.02,"bevel":0.003,"svg":"<svg><g transform='rotate(30 10 10) scale(2)'><path d='m0 0 c5 -5 10 5 15 0 s10 5 15 0 l0 20 q-15 10 -30 0 t0 0 z'/></g><polygon transform='matrix(1 0 0 1 60 0)' points='0,0 20,0 10,15'/></svg>"})"),
                               nullptr, &info);
        s = stats(mesh);
        check(s.openEdges == 0 && std::abs((s.hi.x - s.lo.x) - 2) < 1e-3f, "curves and transforms, width 2 m");
        // outline kind: square with a square hole
        mesh = outlineGeometry(Json::parse(R"({"kind":"outline","depth":1,"contours":[[[0,0],[2,0],[2,2],[0,2]],[[0.5,0.5],[0.5,1.5],[1.5,1.5],[1.5,0.5]]]})"));
        s = stats(mesh);
        check(s.openEdges == 0 && std::abs(s.volume - 3) < 1e-4, "outline square with hole: volume 3");
        // through a model document (geometry kind) and the catalog
        const auto built = build(doc(R"([{"id":"sign","geometry":{"kind":"text","text":"Hi","size":0.3,"depth":0.04,"bevel":0.004}}])"));
        const auto described = describeModel(*built.model);
        check(described.dump(-1).find("bottom") == std::string::npos || described["warnings"].size() == 0, "text rests on y = 0");
        check(catalog()["geometry"].dump(-1).find("\"svg\"") != std::string::npos, "catalog lists text/svg/outline");
        // twinned ring inputs reproduce the mesh's cap positions
        {
            Outlines o;
            o.contours = {{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
            OutlineRingInputs in;
            ExtrudeOptions e;
            e.depth = .2f;
            e.bevel = .05f;
            const auto r = extrudeOutlines(o, e, nullptr, &in);
            check(in.vertices.size() == 4 && in.rings.size() == 6, "ring inputs: 4 vertices, 6 chamfer rings");
            const auto first = outlineRingVertex(in.vertices[0], in.rings.back());
            check(std::abs(first.position.x - .05f) < 1e-6f && std::abs(first.position.y - .05f) < 1e-6f && std::abs(first.position.z - .1f) < 1e-6f,
                  "front cap corner inset by the bevel");
            check(stats(r.mesh).openEdges == 0, "square chamfer closed");
        }
        // ---------------------------------------------------------------- render views
        const auto boxDoc = doc(R"([{"id":"body","geometry":{"kind":"box","size":[1,2,0.5]}},{"id":"knob","translation":[0,1.2,0],"geometry":{"kind":"sphere","radius":0.2}}])");
        const auto boxModel = build(boxDoc);
        ViewSpec front;
        front.width = front.height = 256;
        auto view = renderView(*boxModel.model, front);
        check(view.raster.triangle.size() == 256u * 256u && view.metresPerPixel > 0, "front ortho view");
        int minX = 1 << 30, maxX = -1, minY = 1 << 30, maxY = -1;
        for (int y = 0; y < 256; ++y)
            for (int x = 0; x < 256; ++x)
                if (view.raster.triangle[size_t(y) * 256 + size_t(x)] >= 0) minX = std::min(minX, x), maxX = std::max(maxX, x), minY = std::min(minY, y), maxY = std::max(maxY, y);
        const float hMetres = float(maxY - minY + 1) * view.metresPerPixel, wMetres = float(maxX - minX + 1) * view.metresPerPixel;
        check(std::abs(hMetres - 2.4f) < 3 * view.metresPerPixel && std::abs(wMetres - 1) < 3 * view.metresPerPixel,
              "front view measures 1 x 2.4 m: " + std::to_string(wMetres) + " x " + std::to_string(hMetres));
        check(view.camera.getStr("screenRight") == "+X" && view.camera.getStr("screenUp") == "+Y", "front: right +X, up +Y");
        ViewSpec side = front;
        side.view = "right";
        const auto sideView = renderView(*boxModel.model, side);
        check(sideView.camera.getStr("screenRight") == "-Z" && sideView.camera.getStr("lookDirection") == "-X", "right view looks along -X");
        ViewSpec top = front;
        top.view = "top";
        const auto topView = renderView(*boxModel.model, top);
        check(topView.camera.getStr("lookDirection") == "-Y", "top view looks down");
        auto spec = viewSpec(Json::parse(R"({"view":"iso","width":200,"height":120})"));
        check(!spec.ortho && spec.width == 200 && spec.height == 120, "iso defaults to perspective");
        const auto iso = renderView(*boxModel.model, spec);
        size_t covered = 0;
        for (auto t : iso.raster.triangle) covered += t >= 0;
        check(covered > 2000, "perspective view draws the model");
        check(throws([] { viewSpec(Json::parse(R"({"view":"sideways"})")); }), "unknown view rejected");
        // PNG round trip
        const auto png = encodeRgbaPng(view.rgba, 256, 256);
        std::vector<uint8_t> back;
        int bw = 0, bh = 0;
        std::string error;
        check(png.size() > 100 && decodeReferenceImage(png, back, bw, bh, error) && bw == 256 && back == view.rgba, "PNG round trip");
        check(!decodeReferenceImage("not an image", back, bw, bh, error) && !error.empty(), "bad picture rejected");
        // ---------------------------------------------------------------- silhouettes and matching
        // picture of the same object (box 1 x 2 + ball .4 on top), drawn at another scale and offset
        auto same = [](float u, float v) {
            const float x = (u - .5f) * 3.f, y = (.85f - v) * 3.f;   // 3 m across the frame, bottom at v = .85
            const bool box = std::abs(x) <= .5f && y >= 0 && y <= 2;
            const bool ball = x * x + (y - 2.2f) * (y - 2.2f) <= .04f;
            return box || ball;
        };
        auto pic = picture(300, 300, same);
        auto sil = extractSilhouette(pic, 300, 300);
        check(sil.pixels > 0 && sil.classify.alphaMode == 0, "colour background detected");
        std::vector<uint8_t> overlay;
        auto match = matchSilhouettes(view, sil, Json::object(), &overlay);
        check(match["iou"].toDouble() > .95, "same shape matches: " + match.dump(-1));
        check(std::abs(match["scale"]["right"].toDouble() - 1) < .04, "no rescale needed");
        check(overlay.size() == view.rgba.size(), "overlay image");
        // picture 40% wider body: hints name the wider bands and the proportions
        auto wide = [](float u, float v) {
            const float x = (u - .5f) * 3.f, y = (.85f - v) * 3.f;
            return (std::abs(x) <= .7f && y >= 0 && y <= 2) || x * x + (y - 2.2f) * (y - 2.2f) <= .04f;
        };
        auto widePic = picture(300, 300, wide, true);
        auto wideSil = extractSilhouette(widePic, 300, 300);
        check(wideSil.classify.alphaMode == 1, "transparent background detected");
        match = matchSilhouettes(view, wideSil, Json::object());
        check(match["iou"].toDouble() < .85 && match["scale"]["right"].toDouble() > 1.3, "wider picture: scale right > 1.3: " + match["scale"].dump(-1));
        const auto hints = match["hints"].dump(-1);
        check(hints.find("wider") != std::string::npos && hints.find("m from the bottom") != std::string::npos, "hints in metres: " + hints);
        bool bandWide = false;
        for (const auto &b : match["bands"].items())
            if (b["ratio"].isNumber() && b["ratio"].toDouble() > 1.3 && b["ratio"].toDouble() < 1.5) bandWide = true;
        check(bandWide, "body bands report the 1.4 ratio");
        // stretch fit compares shape only
        auto stretch = Json::parse(R"({"fit":"stretch"})");
        check(matchSilhouettes(view, wideSil, stretch)["iou"].toDouble() > match["iou"].toDouble(), "stretch fit ignores proportions");
        // specks removed, holes optionally filled, contours and lathe profiles
        auto ring = [](float u, float v) {
            const float r = std::hypot(u - .5f, v - .5f);
            return (r <= .4f && r >= .2f) || (std::abs(u - .05f) < .006f && std::abs(v - .05f) < .006f);   // ring + speck
        };
        auto ringPic = picture(200, 200, ring);
        auto ringSil = extractSilhouette(ringPic, 200, 200);
        check(ringSil.notes.size() >= 2 && ringSil.minX > 10, "speck removed: " + silhouetteSummary(ringSil).dump(-1));
        auto contours = silhouetteContours(ringSil, 1.f, 1.f);
        check(contours.size() == 2, "ring: outer and inner contour");
        auto ringOutline = Json::parse(R"({"kind":"outline","depth":0.1})");
        ringOutline.set("contours", contours);
        info = Json();
        s = stats(outlineGeometry(ringOutline, nullptr, &info));
        check(s.openEdges == 0 && info["holes"].integer() == 1 && std::abs(s.hi.y - 1) < .02f, "ring contours extrude with a hole");
        const double ringArea = 3.14159265 * (.16 - .04) / .64;   // (r .4^2 - .2^2) scaled to 1 m high (0.8 -> 1)
        check(std::abs(s.volume / .1 - ringArea) < ringArea * .03, "ring area within 3%: " + std::to_string(s.volume / .1));
        auto filled = extractSilhouette(ringPic, 200, 200, Json::parse(R"({"fillHoles":true})"));
        check(filled.pixels > ringSil.pixels * 1.25, "fillHoles fills the ring");
        // vase: lathe profile from the picture, then match the built lathe from the side
        auto vase = [](float u, float v) {
            const float y = 1 - v;   // 0..1 up
            if (y < .1f || y > .9f) return false;
            const float t = (y - .1f) / .8f;
            const float r = .12f + .18f * std::sin(t * 3.14159265f) + (t > .8f ? (t - .8f) * .6f : 0);
            return std::abs(u - .5f) <= r;
        };
        auto vasePic = picture(256, 256, vase);
        auto vaseSil = extractSilhouette(vasePic, 256, 256);
        auto profile = latheProfile(vaseSil, .4f, 32);
        check(profile.size() == 36 && profile[0][0].toDouble() == 0 && std::abs(profile[35][1].toDouble() - .4) < 1e-6, "lathe profile closed");
        auto lathe = Json::parse(R"({"kind":"lathe","segments":48})");
        lathe.set("profile", profile);
        auto vaseDoc = doc("[]");
        auto node = Json::object();
        node.set("id", Json::string("vase"));
        node.set("geometry", lathe);
        vaseDoc.member("nodes").push(node);
        const auto vaseModel = build(vaseDoc);
        const auto vaseView = renderView(*vaseModel.model, front);
        match = matchSilhouettes(vaseView, vaseSil, Json::object(), &overlay);
        check(match["iou"].toDouble() > .95, "lathe from the picture matches it: " + std::to_string(match["iou"].toDouble()));
        check(std::abs(match["model"]["size"][1].toDouble() - .4) < .01, "vase is 0.4 m high");
        // compareMasks: classes add up
        std::vector<uint32_t> mm(64 * 64), pm(32 * 32), mx(64), my(64);
        for (size_t i = 0; i < mm.size(); ++i) mm[i] = (i * 7) % 3 == 0;
        for (size_t i = 0; i < pm.size(); ++i) pm[i] = (i * 5) % 4 == 0;
        for (uint32_t i = 0; i < 64; ++i) mx[i] = i < 60 ? i / 2 : 0xffffffffu, my[i] = i / 2;
        const auto cmp = compareMasks(mm, 64, 64, pm, 32, mx, my);
        check(cmp.counts[0] + cmp.counts[1] + cmp.counts[2] + cmp.counts[3] == 64u * 64u, "class counts add up");
        if (!dumpDir.empty()) {
            writeFile(dumpDir + "/view-front.png", encodeRgbaPng(view.rgba, 256, 256));
            writeFile(dumpDir + "/view-iso.png", encodeRgbaPng(iso.rgba, 200, 120));
            writeFile(dumpDir + "/vase-picture.png", encodeRgbaPng(vasePic, 256, 256));
            writeFile(dumpDir + "/vase-overlay.png", encodeRgbaPng(overlay, 256, 256));
            ViewSpec isoVase;
            isoVase.view = "iso";
            isoVase.ortho = false;
            isoVase.width = isoVase.height = 256;
            writeFile(dumpDir + "/vase-iso.png", encodeRgbaPng(renderView(*vaseModel.model, isoVase).rgba, 256, 256));
        }
    } catch (const std::exception &e) {
        std::cerr << "FAIL after " << checks << " checks: " << e.what() << "\n";
        return 1;
    }
    std::cout << "modeling image/text: " << checks << " checks passed\n";
    return 0;
}
