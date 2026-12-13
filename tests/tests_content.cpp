// aiverse_tests part 1: texture atlases, models, heightfield terrain, split packs, music, audio
// packing, particles, abilities and effects (registered after part 0, see tests/UnitTests.h).
#define AIVERSE_TEST_PART 1
#include "UnitTests.h"
#include "engine/view/game/MainCameraShake.h"
#include "engine/i18n/GameLanguage.h"
#include "engine/pack/PackWriter.h"
#include "engine/pack/ProtectedKey.h"
#include "engine/audio/Audio.h"
#include "engine/audio/AudioMixer.h"
#include "engine/audio/GameAudio.h"
#include "engine/render/Model.h"
#include "engine/gfx/Gfx.h"
#include "tools/branding/BrandImage.h"
#include "tools/atlas/AtlasPacker.h"
#include "UnitTestsFiles.h"
#include "UnitTestsAudio.h"
#include "UnitTestsAtlas.h"
#include "UnitTestsModels.h"
#include "UnitTestsFx.h"


// ------------------------------------------------------------------ texture atlases
#include <cstring>
#include <map>
#include <set>

#include "engine/atlas/AtlasFormat.h"
#include "tools/atlas/AtlasBuild.h"

#include "UnitTestsAtlas.h"

TEST(atlas_maxrects_no_overlap_bounds_padding) {
    using namespace aiverse::atlas;
    for (int pass = 0; pass < 3; ++pass) {
        PackSettings s;
        s.maxPage = pass == 2 ? 256 : 1024;   // pass 2 forces several pages
        s.padding = 2 + pass;
        s.extrude = pass;
        s.pow2 = pass != 1;
        std::vector<PackItem> items;
        uint32_t r = 12345 + uint32_t(pass);
        for (int i = 0; i < 160; ++i) {
            r = r * 1664525u + 1013904223u;
            PackItem it;
            it.w = 4 + int((r >> 8) % 60);
            it.h = 4 + int((r >> 20) % 50);
            it.allowRotate = pass == 1 && i % 3 == 0;
            it.cluster = "c" + std::to_string(i / 16);
            it.key = "k" + std::to_string(1000 + i);
            items.push_back(it);
        }
        PackedPages pp = packRects(items, s);
        CHECK(pp.ok);
        if (!pp.ok) continue;
        if (pass == 2) CHECK(pp.pages.size() > 1);
        else CHECK(pp.pages.size() == 1);
        bool inside = true, apart = true, sizesOk = true;
        for (auto& pg : pp.pages) {
            sizesOk &= pg.w <= s.maxPage && pg.h <= s.maxPage && pg.w % 4 == 0 && pg.h % 4 == 0;
            if (s.pow2) sizesOk &= (pg.w & (pg.w - 1)) == 0 && (pg.h & (pg.h - 1)) == 0;
        }
        for (size_t i = 0; i < items.size(); ++i) {
            const Placement& a = pp.placements[i];
            int aw = a.rotated ? items[i].h : items[i].w, ah = a.rotated ? items[i].w : items[i].h;
            const PackRect& pg = pp.pages[size_t(a.page)];
            inside &= a.x - s.extrude >= 0 && a.y - s.extrude >= 0 && a.x + aw + s.extrude <= pg.w && a.y + ah + s.extrude <= pg.h;
            if (!items[i].allowRotate) inside &= !a.rotated;
            for (size_t j = i + 1; j < items.size(); ++j) {
                const Placement& b = pp.placements[j];
                if (b.page != a.page) continue;
                int bw = b.rotated ? items[j].h : items[j].w, bh = b.rotated ? items[j].w : items[j].h;
                // extruded rects must be separated by at least `padding` along x or y
                int ax0 = a.x - s.extrude, ax1 = a.x + aw + s.extrude, ay0 = a.y - s.extrude, ay1 = a.y + ah + s.extrude;
                int bx0 = b.x - s.extrude, bx1 = b.x + bw + s.extrude, by0 = b.y - s.extrude, by1 = b.y + bh + s.extrude;
                bool sepX = ax1 + s.padding <= bx0 || bx1 + s.padding <= ax0, sepY = ay1 + s.padding <= by0 || by1 + s.padding <= ay0;
                apart &= sepX || sepY;
            }
        }
        CHECK(inside);
        CHECK(apart);
        CHECK(sizesOk);
        if (pass == 2) { // clusters that fit on a page are never split
            std::map<std::string, std::set<int>> pagesOf;
            for (size_t i = 0; i < items.size(); ++i) pagesOf[items[i].cluster].insert(pp.placements[i].page);
            bool whole = true;
            for (auto& [c, ps] : pagesOf) whole &= ps.size() == 1;
            CHECK(whole);
        }
    }
    PackSettings s;
    s.maxPage = 64;
    CHECK(!packRects({PackItem{100, 10, false, "", "big", {}}}, s).ok); // too large -> readable error
}

TEST(atlas_build_is_deterministic) {
    using namespace aiverse::atlas;
    std::vector<SourceImage> in;
    for (int i = 0; i < 40; ++i)
        in.push_back(atlasSrc("units/u" + std::to_string(i % 5) + "/f" + std::to_string(i) + ".png", atlasTestImage(40, 40, i % 7, i % 5, 10 + i % 23, 12 + i % 17, uint32_t(i))));
    for (int i = 0; i < 6; ++i) in.push_back(atlasSrc("ui/icon" + std::to_string(i) + ".png", atlasTestImage(24, 24, 2, 2, 20, 20, uint32_t(100 + i))));
    AtlasConfig cfg = atlasCfg(R"({"atlas": {"maxPage": 256}})");
    AtlasOutput a, b;
    CHECK(buildAtlas(in, cfg, a));
    std::vector<SourceImage> rev(in.rbegin(), in.rend()); // input order must not matter
    CHECK(buildAtlas(rev, cfg, b));
    CHECK(a.files.size() == b.files.size() && a.files.size() >= 3);
    bool same = a.files.size() == b.files.size();
    for (size_t i = 0; same && i < a.files.size(); ++i) same = a.files[i] == b.files[i];
    CHECK(same);
    CHECK(a.stats.atlased == 46 && a.stats.pages >= 2);
    // the manifest survives a round trip
    Manifest m;
    CHECK(m.parse(a.manifest.serialize()));
    CHECK(m.serialize() == a.manifest.serialize());
    CHECK(m.regions().size() == 46);
}

TEST(atlas_dedupe_trim_rotation_extract) {
    using namespace aiverse::atlas;
    Image blob = atlasTestImage(30, 20, 0, 0, 30, 20, 7);
    auto placed = [&](int cw, int ch, int ox, int oy) {
        Image img;
        img.width = cw; img.height = ch;
        img.rgba.assign(size_t(cw) * size_t(ch) * 4, 0);
        for (int y = 0; y < blob.height; ++y) for (int x = 0; x < blob.width; ++x) std::memcpy(img.px(ox + x, oy + y), blob.px(x, y), 4);
        return img;
    };
    Image a = placed(64, 64, 5, 9), b = placed(48, 40, 13, 2), c = atlasTestImage(16, 50, 0, 0, 16, 50, 9, true);
    std::vector<SourceImage> in = {atlasSrc("sprites/a.png", a), atlasSrc("sprites/b.png", b), atlasSrc("sprites/tall.png", c),
                                   atlasSrc("sprites/empty.png", atlasTestImage(32, 32, 0, 0, 0, 0, 1))};
    AtlasConfig cfg = atlasCfg(R"({"atlas": {"files": {"sprites/tall.png": {"rotate": true}}}})");
    AtlasOutput out;
    CHECK(buildAtlas(in, cfg, out));
    const Region *ra = out.manifest.find("sprites/a.png"), *rb = out.manifest.find("sprites/b.png"), *re = out.manifest.find("sprites/empty.png");
    CHECK(ra && rb && re);
    if (!ra || !rb || !re) return;
    CHECK(out.stats.duplicates == 1);
    CHECK(ra->x == rb->x && ra->y == rb->y && ra->page == rb->page);        // one region for identical pixels
    CHECK(ra->offsetX == 5 && ra->offsetY == 9 && ra->w == 30 && ra->h == 20); // trimmed, offsets kept
    CHECK(rb->offsetX == 13 && rb->offsetY == 2 && rb->sourceW == 48 && rb->sourceH == 40);
    CHECK(re->w == 1 && re->h == 1);
    Image back;
    const Image& page = out.pageImages[size_t(ra->page)];
    CHECK(extractRegion(page, *ra, back) && sameImage(back, a));
    CHECK(extractRegion(page, *rb, back) && sameImage(back, b));
    const Region* rc = out.manifest.find("sprites/tall.png");
    CHECK(rc && extractRegion(out.pageImages[size_t(rc->page)], *rc, back) && sameImage(back, c)); // with or without rotation
    // extrusion: the texel left of the content repeats the content's first column
    CHECK(std::memcmp(page.px(ra->x - 1, ra->y), page.px(ra->x, ra->y), 4) == 0);
    // UVs follow the region
    float uv[8];
    regionUVs(*ra, page.width, page.height, uv);
    CHECK(uv[0] == float(ra->x) / float(page.width) && uv[4] == float(ra->x + ra->w) / float(page.width));
    // .rtex round trip, both filters
    for (bool delta : {false, true}) {
        Image d;
        uint32_t flags = 0;
        CHECK(decodeRtex(encodeRtex(page, true, false, delta), d, &flags) && sameImage(d, page) && ((flags & 4u) != 0) == delta);
    }
}

TEST(atlas_grouping_rules) {
    using namespace aiverse::atlas;
    Image col = atlasTestImage(32, 32, 0, 0, 32, 32, 3, true);
    std::vector<SourceImage> in = {
        atlasSrc("units/knight/body.png", col), atlasSrc("units/knight/body_n.png", atlasTestImage(32, 32, 0, 0, 32, 32, 4, true)),
        atlasSrc("tiles/water_repeat.png", col), atlasSrc("tiles/grass.png", atlasTestImage(16, 16, 0, 0, 16, 16, 5, true)),
        atlasSrc("tiles/bush.png", atlasTestImage(16, 16, 2, 2, 8, 8, 6)), atlasSrc("models/rock.png", col),
        atlasSrc("ui/logo.png", col), atlasSrc("ui/big.png", atlasTestImage(700, 20, 0, 0, 700, 20, 8, true)),
        atlasSrc("textures/fx/spark.png", col), atlasSrc("ui/cursor.png", atlasTestImage(16, 16, 0, 0, 16, 16, 9)),
        // second members: a group holding a single image is left standalone
        atlasSrc("units/knight/legs.png", atlasTestImage(20, 20, 0, 0, 20, 20, 13, true)), atlasSrc("units/knight/legs_n.png", atlasTestImage(20, 20, 0, 0, 20, 20, 14, true)),
        atlasSrc("tiles/grass2.png", atlasTestImage(16, 16, 0, 0, 16, 16, 15, true)), atlasSrc("tiles/bush2.png", atlasTestImage(16, 16, 1, 1, 9, 9, 16)),
        atlasSrc("textures/fx/spark2.png", atlasTestImage(8, 8, 0, 0, 8, 8, 17)), atlasSrc("ui/cursor2.png", atlasTestImage(16, 16, 0, 0, 12, 12, 18)),
        atlasSrc("effects/lonely.png", atlasTestImage(8, 8, 0, 0, 8, 8, 19))};
    AtlasConfig cfg = atlasCfg(R"({"atlas": {"files": {"ui/logo.png": {"noAtlas": true}, "textures/fx/*": {"group": "fx2"}}}})", "web");
    CHECK(cfg.pack.maxPage == 2048);
    AtlasOutput out;
    CHECK(buildAtlas(in, cfg, out));
    auto pageOf = [&](const char* p) { const Region* r = out.manifest.find(p); return r ? r->page : -1; };
    CHECK(pageOf("units/knight/body.png") >= 0 && pageOf("units/knight/body_n.png") >= 0);
    CHECK(pageOf("units/knight/body.png") != pageOf("units/knight/body_n.png"));  // normal maps never mixed with colour
    CHECK(pageOf("tiles/water_repeat.png") < 0);                                    // repeat wrap stays standalone
    CHECK(pageOf("tiles/grass.png") >= 0 && pageOf("tiles/bush.png") >= 0 && pageOf("tiles/grass.png") != pageOf("tiles/bush.png")); // opaque vs alpha tiles
    CHECK(pageOf("models/rock.png") < 0);                                           // 3D textures are not candidates
    CHECK(pageOf("ui/logo.png") < 0 && pageOf("ui/big.png") < 0);                   // noAtlas, too large (> maxPage/4)
    CHECK(pageOf("textures/fx/spark.png") >= 0 && out.manifest.pages()[size_t(pageOf("textures/fx/spark.png"))].group == "fx2");
    CHECK(pageOf("effects/lonely.png") < 0);                                        // alone in its group
    CHECK(pageOf("ui/cursor.png") >= 0);
    const Region* g = out.manifest.find("tiles/grass.png");
    CHECK(g && !out.manifest.pages()[size_t(g->page)].alpha);
    CHECK(out.stats.excluded.size() == 4);
    bool threw = false;
    try { atlasCfg(R"({"atlas": {"files": {"x": {"grup": "a"}}}})"); } catch (const std::exception& e) { threw = std::string(e.what()).find("grup") != std::string::npos; }
    CHECK(threw);
}

TEST(atlas_sprite_sheets_are_never_trimmed) {
    using namespace aiverse;
    pack::PackWriter w;
    atlas::Image sheet = atlasTestImage(64, 32, 3, 2, 50, 28, 31), other = atlasTestImage(64, 32, 3, 2, 50, 28, 32);
    CHECK(w.addData("rules.json", R"({"types": {"tank": {"sprite": {"sheet": "sprites/tank.png", "frame": [32, 32]}}}})"));
    CHECK(w.addData("sprites/tank.png", atlas::encodePng(sheet)));
    CHECK(w.addData("sprites/other.png", atlas::encodePng(other)));
    atlas::AtlasStats st;
    CHECK(atlas::applyAtlas(w, atlas::AtlasConfig::fromGame(Json::object(), "linux"), st));
    std::string bytes;
    CHECK(w.writeToString(bytes, pack::WriteOptions{}));
    auto p = pack::Pack::open(pack::memorySource(bytes));
    std::string text;
    atlas::Manifest m;
    CHECK(p && p->read(atlas::kManifestPath, text) && m.parse(text));
    const atlas::Region *s = m.find("sprites/tank.png"), *o = m.find("sprites/other.png");
    CHECK(s && s->w == 64 && s->h == 32 && s->offsetX == 0 && !s->rotated); // frame grid intact
    CHECK(o && o->w == 50 && o->offsetX == 3);                             // standalone sprite trimmed
}

TEST(atlas_pack_integration_and_runtime_lookup) {
    using namespace aiverse;
    pack::PackWriter w;
    atlas::Image sprite = atlasTestImage(40, 30, 6, 4, 20, 18, 11), tile = atlasTestImage(16, 16, 0, 0, 16, 16, 12, true);
    CHECK(w.addData("game.json", R"({"name": "t", "atlas": {"maxPage": {"default": 512}}})"));
    CHECK(w.addData("units/a/walk.png", atlas::encodePng(sprite)));
    CHECK(w.addData("units/a/run.png", atlas::encodePng(atlasTestImage(12, 12, 0, 0, 12, 12, 13))));
    CHECK(w.addData("tiles/t.png", atlas::encodePng(tile)));
    CHECK(w.addData("tiles/t2.png", atlas::encodePng(atlasTestImage(16, 16, 0, 0, 16, 16, 14, true))));
    CHECK(w.addData("models/m.png", atlas::encodePng(tile)));
    atlas::AtlasStats st;
    CHECK(atlas::applyAtlas(w, atlas::AtlasConfig::fromGame(Json::parse(R"({"atlas": {"maxPage": {"default": 512}}})"), "linux"), st));
    CHECK(st.atlased == 4 && st.pages == 2);
    std::string bytes, bytes2;
    pack::WriteStats ws;
    CHECK(w.writeToString(bytes, pack::WriteOptions{}, &ws));
    CHECK(w.writeToString(bytes2, pack::WriteOptions{}));
    CHECK(bytes == bytes2);
    atlas::finishStats(st, ws);
    CHECK(st.storedBytes > 0);
    CHECK(st.toJson()["pages"].integer() == 2);
    auto p = pack::Pack::open(pack::memorySource(bytes));
    CHECK(p != nullptr);
    if (!p) return;
    CHECK(!p->contains("units/a/walk.png") && p->contains("models/m.png") && p->contains(atlas::kManifestPath));
    atlas::ImageSource src([&](const std::string& path, std::string& out) { return p->read(path, out); }, atlas::decodeImageFile);
    atlas::Image back;
    CHECK(src.atlased("units/a/walk.png") && src.load("units/a/walk.png", back) && sameImage(back, sprite));
    CHECK(src.load("tiles/t.png", back) && sameImage(back, tile));
    CHECK(!src.load("models/m.png", back));
    CHECK(src.loadImage("units/a/walk.png", back) && sameImage(back, sprite));
    CHECK(src.loadImage("models/m.png", back) && sameImage(back, tile));
    CHECK(!src.loadImage("missing.png", back) && sameImage(back, tile));
    atlas::ImageSource broken([&](const std::string& path, std::string& out) {
        if (path == atlas::kManifestPath) return p->read(path, out);
        if (path == "units/a/walk.png") { out = atlas::encodePng(tile); return true; }
        return false;
    }, atlas::decodeImageFile);
    CHECK(!broken.loadImage("units/a/walk.png", back)); // corrupt atlas must not silently use stale raw pixels

}

// ---------------- models (models agent): loaders, animation, procedural ----------------
#include "engine/render/Animation.h"
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

#include "UnitTestsModels.h"

TEST(models_quat_matches_matrices) {
    using namespace modeltest;
    quat q = quat::axisAngle({0, 1, 0}, 0.7f);
    float3 v{1, 0.5f, -2};
    float3 a = q.rotate(v), b = mat4::rotateY(0.7f).transformPoint(v), c = mat4::rotate(q).transformPoint(v);
    CHECK(near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z));
    CHECK(near(c.x, b.x) && near(c.y, b.y) && near(c.z, b.z));
    quat h = slerp(quat{}, quat::axisAngle({0, 1, 0}, 1.0f), 0.5f), e = quat::axisAngle({0, 1, 0}, 0.5f);
    CHECK(near(h.y, e.y) && near(h.w, e.w));
    mat4 t = mat4::trs({1, 2, 3}, q, {2, 2, 2});
    float3 p = t.transformPoint({1, 0, 0}), r = q.rotate({2, 0, 0});
    CHECK(near(p.x, r.x + 1) && near(p.y, r.y + 2) && near(p.z, r.z + 3));
    mat4 n = mat4::scale({2, 1, 1}).normalMatrix();
    CHECK(near(n.at(0, 0), 0.5f) && near(n.at(1, 1), 1.0f));
}

TEST(models_gltf_skin_and_clips) {
    using namespace modeltest;
    std::vector<std::string> warn;
    auto m = loadGltf("t.gltf", skinnedGltf(), mapReader({}), &warn);
    CHECK(m->nodes.size() == 3 && m->skins.size() == 1 && m->clips.size() == 1);
    CHECK(m->meshes.size() == 1 && m->meshes[0].primitives.size() == 1);
    const Primitive& p = m->meshes[0].primitives[0];
    CHECK(p.indexCount == 3 && p.jointPalette.size() == 2);
    const Material& mt = m->materials[size_t(p.material)];
    CHECK(mt.name == "TeamCloth" && mt.alpha == AlphaMode::Mask && near(mt.alphaCutoff, 0.3f) && mt.doubleSided && near(mt.metallic, 0.2f));
    CHECK(near(mt.baseColor.y, 0.25f));
    // weights normalized to bytes, palette slots resolve to the skin joints
    const ModelVertex& v2 = m->vertices[m->indices[p.firstIndex + 2]];
    CHECK(v2.weights[0] + v2.weights[1] >= 254 && v2.weights[0] + v2.weights[1] <= 256);
    // bind pose: joint world * inverse bind = identity
    std::vector<mat4> pal;
    paletteMatrices(*m, m->skins[0], p, m->bindWorld, pal);
    bool identity = true;
    for (auto& x : pal) for (int i = 0; i < 16; ++i) identity &= near(x.m[i], (i % 5 == 0) ? 1.0f : 0.0f);
    CHECK(identity);
    // clip sampling: linear rotation at half time, step translation
    Pose pose;
    bindPose(*m, pose);
    sampleClip(m->clips[0], 0.5f, pose);
    quat e = quat::axisAngle({0, 1, 0}, 0.785398f);
    CHECK(near(std::fabs(pose[1].r.y), e.y, 2e-3f) && near(pose[0].t.x, 0));
    sampleClip(m->clips[0], 1.0f, pose);
    CHECK(near(pose[0].t.x, 5));
    CHECK(near(m->clips[0].duration, 1));
    CHECK(m->findClip("spin") == 0 && m->findNode("bone") == 1);
}

TEST(models_gltf_readable_errors) {
    using namespace modeltest;
    bool threw = false;
    try { loadGltf("bad.gltf", skinnedGltf(R"("KHR_draco_mesh_compression")"), mapReader({}), nullptr); }
    catch (const std::exception& e) { threw = std::string(e.what()).find("KHR_draco_mesh_compression") != std::string::npos && std::string(e.what()).find("bad.gltf") == 0; }
    CHECK(threw);
    threw = false;
    try { loadModel("missing.glb", mapReader({}), nullptr); }
    catch (const std::exception& e) { threw = std::string(e.what()).find("missing.glb") != std::string::npos; }
    CHECK(threw);
    threw = false;
    try { loadModel("x.blend", mapReader({{"x.blend", "data"}}), nullptr); }
    catch (const std::exception& e) { threw = std::string(e.what()).find("unsupported model format") != std::string::npos; }
    CHECK(threw);
    // accessor pointing past its buffer view
    std::string g = skinnedGltf();
    size_t at = g.find(R"("bufferView":0,"componentType":5126,"count":3)");
    g.replace(at, std::strlen(R"("bufferView":0,"componentType":5126,"count":3)"), R"("bufferView":0,"componentType":5126,"count":9)");
    threw = false;
    try { loadGltf("range.gltf", g, mapReader({}), nullptr); }
    catch (const std::exception& e) { threw = std::string(e.what()).find("out of range") != std::string::npos; }
    CHECK(threw);
}

TEST(models_obj_and_mtl) {
    using namespace modeltest;
    std::string obj = "mtllib m.mtl\no Box\nv 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nvn 0 0 1\n"
                      "usemtl Glass\nf 1/1/1 2/2/1 3/3/1 4/4/1\nusemtl Missing\nf -4 -3 -2\n";
    std::string mtl = "newmtl Glass\nKd 0.2 0.4 0.6\nd 0.5\nNs 98\nKe 1 0 0\n";
    std::vector<std::string> warn;
    auto m = loadModel("dir/x.obj", mapReader({{"dir/x.obj", obj}, {"dir/m.mtl", mtl}}), &warn);
    CHECK(m->materials.size() >= 2);
    int glass = m->findMaterial("Glass");
    CHECK(glass >= 0);
    if (glass >= 0) {
        const Material& g = m->materials[size_t(glass)];
        CHECK(g.alpha == AlphaMode::Blend && near(g.baseColor.w, 0.5f) && near(g.roughness, 0.1414f, 1e-3f) && near(g.emissive.x, 1));
    }
    size_t tris = 0;
    for (auto& md : m->meshes) for (auto& p : md.primitives) tris += p.indexCount / 3;
    CHECK(tris == 3);                       // quad -> 2 triangles + 1 triangle with negative indices
    CHECK(!warn.empty());                   // unknown material 'Missing'
    CHECK(near(m->boundsMax.x, 1) && near(m->boundsMax.y, 1));
}

TEST(models_animator_crossfade_and_layers) {
    using namespace modeltest;
    auto m = loadGltf("t.gltf", skinnedGltf(), mapReader({}), nullptr);
    // second clip: translate the bone up
    AnimClip up;
    up.name = "Up"; up.duration = 1;
    AnimChannel ch; ch.node = 1; ch.path = AnimChannel::Translation; ch.times = {0, 1}; ch.values = {0, 3, 0, 0, 3, 0};
    up.channels.push_back(ch);
    m->clips.push_back(up);
    Animator a;
    a.setModel(m.get());
    Animator::Play p; p.fade = 0.5f;
    a.play(0, 0, p);
    a.update(0.1f);
    a.play(0, 1, p);                        // cross-fade Spin -> Up over 0.5 s
    a.update(0.25f);
    Pose pose;
    a.evaluate(pose);
    CHECK(pose[1].t.y > 1.5f && pose[1].t.y < 2.5f);   // halfway between bind (1) and Up (3)
    a.update(0.5f);
    a.evaluate(pose);
    CHECK(near(pose[1].t.y, 3));
    // overlay restricted to the root's subtree: node 2 (mesh node) stays untouched
    Animator::Play once; once.loop = false; once.fade = 0;
    a.play(1, 0, once);
    a.setMask(1, 1);
    a.update(2.0f);
    CHECK(a.finished(1));
    a.evaluate(pose);
    CHECK(near(pose[0].t.x, 0));            // root not in the mask: the step translation is not applied
}

TEST(models_procedural_modifiers) {
    using namespace modeltest;
    std::vector<ProcAnim> mods(3);
    mods[0].channel = ProcAnim::Translate; mods[0].axis = {0, 1, 0}; mods[0].amp = 0.5f; mods[0].wave = ProcAnim::Const; mods[0].fade = 0; mods[0].randomPhase = false;
    mods[1].special = ProcAnim::Aim; mods[1].channel = ProcAnim::Rotate; mods[1].node = 0; mods[1].turnSpeed = 100; mods[1].limit = 3;
    mods[2].special = ProcAnim::Fall; mods[2].channel = ProcAnim::Rotate; mods[2].axis = {1, 0, 0}; mods[2].amp = 1.5f; mods[2].on = kProcEvDeath; mods[2].decay = 1; mods[2].node = 0; mods[2].fade = 0;
    ProcInputs in;
    in.dt = 0.1f; in.hasTarget = true; in.aimYaw = 0.6f;
    in.eventAge[kProcEvDeath] = 0.5f;
    std::vector<ProcRuntime> rt;
    Pose pose(1);
    mat4 obj;
    applyProcedural(mods, in, rt, pose, obj);
    CHECK(near(obj.at(1, 3), 0.5f));        // whole-object translation
    CHECK(near(rt[1].aim, 0.6f));           // turret reached the target angle
    // fall: half way through (age 0.5 of 1 s) with ease-in -> amp * 0.25 on top of the aim rotation
    float3 f = pose[0].r.rotate({0, 1, 0});
    CHECK(f.y < 0.99f);
}

TEST(models_sample_assets_load) {
    using namespace modeltest;
    const std::string dir = std::string(AIVERSE_TEMPLATES_DIR) + "/showcase/models/";
    std::vector<std::string> warn;
    auto golem = loadModel(dir + "golem.glb", diskReader(), &warn);
    CHECK(golem->clips.size() == 6 && golem->skins.size() == 1 && golem->skins[0].joints.size() == 8);
    CHECK(golem->findClip("Death") >= 0 && golem->images.size() == 3);
    auto tank = loadModel(dir + "tank.glb", diskReader(), &warn);
    CHECK(tank->variants.size() == 2 && tank->findNode("Turret") >= 0 && tank->findVariant("winter") == 1);
    auto mill = loadModel(dir + "windmill.gltf", diskReader(), &warn);
    int sail = mill->findMaterial("Sail");
    CHECK(sail >= 0 && mill->materials[size_t(sail)].alpha == AlphaMode::Mask && mill->materials[size_t(sail)].baseTex >= 0);
    if (sail >= 0) CHECK(near(mill->materials[size_t(sail)].uvScale.y, 2));
    auto crystal = loadModel(dir + "crystal.obj", diskReader(), &warn);
    CHECK(crystal->findMaterial("Crystal") >= 0 && crystal->images.size() == 1);
    for (auto& w : warn) std::printf("  warning: %s\n", w.c_str());
    CHECK(warn.empty());
}

TEST(i18n_ui_markup_keys) {
    CHECK((i18n::markupKeys(R"(<h2>{{ 'menu.map' | tr(lang) }}</h2><b data-if="screen == 'menu'">{{"a.b"|tr}}</b>{{ 'x' | trim }}<!-- {{ 'c' | tr(lang) }} -->)")
           == std::vector<std::string>{"menu.map", "a.b"}));
}

TEST(i18n_saved_language_roundtrip) {
    // The user data dir does not exist on first run; saving must create it.
    const auto root = std::filesystem::temp_directory_path() / "rts-test-i18n-userdir";
    const std::string dir = (root / "nested").string();
    std::filesystem::remove_all(root);
    CHECK(i18n::readSavedLanguage(dir).empty());
    CHECK(i18n::saveLanguage(dir, "ru_RU"));
    CHECK(i18n::readSavedLanguage(dir) == "ru-RU");
    std::filesystem::remove_all(root);
}

TEST(i18n_placeholder_only_strings_are_not_untranslated) {
    // "{name}: {text}" (net.chat_line) is the same in every language: no "not translated" warning.
    CHECK(i18n::visibleText("{name}: {text}") == ": ");
    CHECK(i18n::visibleText("{{x}} {n} ok") == "{x}  ok");
    i18n::Catalog en, ru;
    en.merge(Json::parse(R"({"chat": "{name}: {text}", "score": "{a} – {b}", "lit": "{{raw}}", "hi": "Hello, {name}"})"));
    ru.merge(Json::parse(R"({"chat": "{name}: {text}", "score": "{a} – {b}", "lit": "{{raw}}", "hi": "Hello, {name}"})"));
    std::vector<std::string> flagged;
    for (auto& i : i18n::check(en, "en", ru, "ru"))
        if (i.message.find("not translated yet") != std::string::npos) flagged.push_back(i.key);
    // literal braces are visible text, so "{{raw}}" still counts as words
    CHECK((flagged == std::vector<std::string>{"hi", "lit"}));
}

TEST(i18n_ui_documents_translated) {
    // Every {{ 'key' | tr(lang) }} in the engine's documents exists in every engine table, and the
    // documents have no hard-coded Cyrillic (menu, hud, lobby, and any document added later).
    namespace fs = std::filesystem;
    auto read = contentReader("skirmish");
    int docs = 0;
    for (auto& entry : fs::directory_iterator(fs::path(AIVERSE_SOURCE_DIR) / "engine" / "assets" / "ui")) {
        if (entry.path().extension() != ".rml") continue;
        ++docs;
        const std::string doc = entry.path().filename().string();
        std::string rml;
        CHECK(read("engine/ui/" + doc, rml));
        auto keys = i18n::markupKeys(rml);
        if (doc != "keyboard.rml") CHECK(!keys.empty()); // the on-screen keyboard has only key caps, no text
        for (const char* lang : {"en", "ru"}) {
            std::string text;
            CHECK(read(std::string("engine/lang/") + lang + ".json", text));
            i18n::Catalog c;
            c.merge(Json::parse(text));
            for (auto& k : keys)
                if (!c.find(k)) { CHECK(false); std::printf("  %s: '%s' missing in %s\n", doc.c_str(), k.c_str(), lang); }
        }
        bool cyrillic = false;
        for (size_t i = 0; i + 1 < rml.size(); ++i)
            if ((unsigned char)rml[i] == 0xD0 || (unsigned char)rml[i] == 0xD1) cyrillic = true;
        CHECK(!cyrillic);
    }
    CHECK(docs >= 3);   // menu, hud, lobby
}

#include "engine/atlas/TextureLibrary.h"

namespace {
// Records texture creation; everything else is a no-op.
class FakeDevice final : public aiverse::gfx::Device {
public:
    std::vector<std::pair<int, int>> created;
    int alive = 0;
    aiverse::gfx::DeviceInfo info_;
    std::string err_;
    const aiverse::gfx::DeviceInfo& info() const override { return info_; }
    // This recording backend executes all mock work synchronously. A device
    // idle check is therefore successful unless a fault-injection subclass
    // explicitly overrides it to simulate an unresponsive GPU.
    bool waitForResourceIdle() override { return true; }
    aiverse::gfx::BufferHandle createBuffer(const aiverse::gfx::BufferDesc&) override { return {}; }
    void updateBuffer(aiverse::gfx::BufferHandle, const void*, size_t, size_t) override {}
    void destroyBuffer(aiverse::gfx::BufferHandle) override {}
    aiverse::gfx::TextureHandle createTexture(const aiverse::gfx::TextureDesc& d) override { created.push_back({d.width, d.height}); ++alive; return {uint32_t(created.size())}; }
    void updateTexture(aiverse::gfx::TextureHandle, int, int, int, int, const void*, int) override {}
    void destroyTexture(aiverse::gfx::TextureHandle) override { --alive; }
    aiverse::gfx::ShaderHandle createShader(const aiverse::gfx::ShaderDesc&) override { return {}; }
    void destroyShader(aiverse::gfx::ShaderHandle) override {}
    aiverse::gfx::PipelineHandle createPipeline(const aiverse::gfx::PipelineDesc&) override { return {}; }
    void destroyPipeline(aiverse::gfx::PipelineHandle) override {}
    const std::string& lastError() const override { return err_; }
    void beginFrame(int, int) override {}
    void endFrame() override {}
    void beginPass(const aiverse::gfx::PassDesc&) override {}
    void endPass() override {}
    void setViewport(const aiverse::gfx::Rect&) override {}
    void setScissor(const aiverse::gfx::Rect&) override {}
    void setPipeline(aiverse::gfx::PipelineHandle) override {}
    void setVertexBuffer(aiverse::gfx::BufferHandle, size_t) override {}
    void setIndexBuffer(aiverse::gfx::BufferHandle, size_t) override {}
    void setTexture(int, aiverse::gfx::TextureHandle) override {}
    void setUniforms(int, const void*, size_t) override {}
    void draw(uint32_t, uint32_t) override {}
    void drawIndexed(uint32_t, uint32_t, int32_t, uint32_t) override {}
};
} // namespace

TEST(pack_encrypted_round_trip) {
    using namespace aiverse::pack;
    Key key{};
    for (size_t i = 0; i < key.size(); ++i) key[i] = uint8_t(i * 7 + 1);

    PackWriter w;
    std::string big(4000, '\0');
    for (size_t i = 0; i < big.size(); ++i) big[i] = char('a' + (i % 7));   // compressible -> Zstd codec
    CHECK(w.addData("rules.json", R"({"name":"secret"})"));                 // small -> Stored codec
    CHECK(w.addData("data/big.txt", big));
    CHECK(w.addData("data/copy.txt", big));                                 // duplicate -> shared blob
    CHECK(w.addData("tiny.bin", std::string("\x01\x02\x03", 3)));

    WriteOptions opt;
    opt.encrypt = true;
    opt.key = key;
    std::string bytes, bytes2;
    CHECK(w.writeToString(bytes, opt));
    CHECK(w.writeToString(bytes2, opt));
    CHECK(bytes == bytes2);                                                 // still reproducible

    CHECK(bytes.find("secret") == std::string::npos);                      // plaintext not on disk
    CHECK(bytes.find(big.substr(0, 64)) == std::string::npos);

    // Correct key: every file reads back exactly.
    auto p = Pack::open(memorySource(bytes), &key);
    CHECK(p != nullptr);
    if (!p) return;
    CHECK(p->encrypted() && p->hasKey());
    std::string out;
    CHECK(p->read("rules.json", out, true) && out == R"({"name":"secret"})");
    CHECK(p->read("data/big.txt", out, true) && out == big);
    CHECK(p->read("data/copy.txt", out, true) && out == big);              // de-duplicated blob decodes
    CHECK(p->read("tiny.bin", out, true) && out == std::string("\x01\x02\x03", 3));

    // No key: the sealed table of contents does not open, so not even the file names are readable.
    CHECK(bytes.find("rules.json") == std::string::npos && bytes.find("data/big.txt") == std::string::npos);
    std::string why;
    CHECK(Pack::open(memorySource(bytes), &why) == nullptr && why.find("key") != std::string::npos);

    // Wrong key: the TOC seal rejects it before any file is touched.
    Key bad = key;
    bad[0] ^= 0xff;
    CHECK(Pack::open(memorySource(bytes), &bad) == nullptr);

    // A flipped byte in the sealed TOC (the end of the file) is caught by its MAC.
    std::string badToc = bytes;
    badToc[badToc.size() - 3] ^= 0x01;
    CHECK(Pack::open(memorySource(badToc), &key) == nullptr);

    // encryptToc = false (older protected packs): paths visible, data not; wrong key fails on read.
    WriteOptions openToc = opt;
    openToc.encryptToc = false;
    std::string visible;
    CHECK(w.writeToString(visible, openToc));
    auto noKey = Pack::open(memorySource(visible));
    CHECK(noKey && noKey->encrypted() && !noKey->hasKey());
    CHECK(noKey && noKey->contains("rules.json"));
    CHECK(noKey && !noKey->read("rules.json", out));
    auto wrong = Pack::open(memorySource(visible), &bad);
    CHECK(wrong && !wrong->read("rules.json", out));

    // A flipped byte in the first blob's ciphertext is caught by the MAC on that entry.
    std::string tampered = bytes;
    tampered[kHeaderSize + 8] ^= 0x01;   // first blob is placed right after the 64-byte header
    auto tp = Pack::open(memorySource(tampered), &key);
    CHECK(tp && !tp->read("data/big.txt", out));
}

TEST(protected_key_scramble) {
    using namespace aiverse::pack;
    Key k{};
    for (size_t i = 0; i < k.size(); ++i) k[i] = uint8_t(i * 13 + 5);
    Key s = scrambleKey(k);
    CHECK(s != k);                 // not stored as a usable constant
    CHECK(scrambleKey(s) == k);    // symmetric: the runtime unscrambles with the same call
    // An all-zero key still scrambles to the keystream (not zero), and back.
    Key z{};
    CHECK(scrambleKey(z) != z && scrambleKey(scrambleKey(z)) == z);
    // Ordinary (unprotected) build: no key is compiled in, nothing is refused.
    Key none{};
    CHECK(!protectedBuildKey(none) && !isProtectedBuild() && !protectedAntiDebug());
}

TEST(protected_key_layout_and_binding) {
    using namespace aiverse::pack;
    // Stage 5: each build wraps the key with its own random layout (share + byte order).
    Key k{};
    for (size_t i = 0; i < k.size(); ++i) k[i] = uint8_t(i * 13 + 5);
    KeyLayout a = randomKeyLayout(), b = randomKeyLayout();
    CHECK(validKeyLayout(a) && validKeyLayout(b));
    CHECK(a.share != b.share || a.perm != b.perm);                 // two builds, two layouts
    Key wa = wrapBuildKey(k, a), wb = wrapBuildKey(k, b);
    CHECK(wa != k && wb != k && wa != wb);                         // same key, different bytes in each binary
    CHECK(unwrapBuildKey(wa, a) == k && unwrapBuildKey(wb, b) == k);
    CHECK(unwrapBuildKey(wa, b) != k);                             // another build's layout does not open it
    KeyLayout broken = a;
    broken.perm[1] = broken.perm[0];                               // not a permutation
    CHECK(!validKeyLayout(broken));
    // Other compiled-in settings (key server URL) are masked with the layout: not readable, round trip.
    std::string url = "https://keys.example.com/activate-with-a-long-path-over-32-bytes", masked = url;
    maskWithLayout(reinterpret_cast<uint8_t*>(masked.data()), masked.size(), a);
    CHECK(masked != url && masked.find("example") == std::string::npos);
    maskWithLayout(reinterpret_cast<uint8_t*>(masked.data()), masked.size(), a);
    CHECK(masked == url);

    // Encrypted pack: TOC digest pins the exact content; unencrypted packs have none.
    PackWriter w;
    CHECK(w.addData("game.json", R"({"name":"bound"})"));
    CHECK(w.addData("data/a.txt", std::string(3000, 'q')));
    WriteOptions opt;
    opt.encrypt = true;
    opt.key = k;
    std::string bytes, plain;
    CHECK(w.writeToString(bytes, opt));
    CHECK(w.writeToString(plain, WriteOptions{}));
    auto p = Pack::open(memorySource(bytes), &k);
    auto u = Pack::open(memorySource(plain));
    CHECK(p && u);
    if (!p || !u) return;
    const std::array<uint8_t, 32> zero{};
    CHECK(p->tocDigest() != zero && u->tocDigest() == zero);
    auto again = Pack::open(memorySource(bytes), &k);              // same digest on every open
    CHECK(again && again->tocDigest() == p->tocDigest());
    PackWriter w2;
    CHECK(w2.addData("game.json", R"({"name":"other"})"));
    CHECK(w2.addData("data/a.txt", std::string(3000, 'q')));
    std::string other;
    CHECK(w2.writeToString(other, opt));
    auto o = Pack::open(memorySource(other), &k);
    CHECK(o && o->tocDigest() != p->tocDigest());                  // other content, other digest

    // Ordinary build: acceptProtectedPack lets any pack through; reads still work with forced verify.
    std::string why, out;
    CHECK(acceptProtectedPack(*u, &why) && acceptProtectedPack(*p, &why));
    p->setVerifyReads(true);
    CHECK(p->read("game.json", out) && out == R"({"name":"bound"})");
    CHECK(p->read("data/a.txt", out) && out == std::string(3000, 'q'));   // key stays usable across reads (masked)

    // Buffer wipe helpers.
    std::string secret = "plaintext";
    wipeString(secret);
    CHECK(secret == std::string(9, '\0'));                    // zeroed in place
}

TEST(protected_server_grant) {
    using namespace aiverse::pack;
    // Build side: resource key K, build secret S, build id, grant nonce.
    Key k{}, secret{};
    BuildId build{};
    GrantNonce nonce{};
    for (size_t i = 0; i < 32; ++i) { k[i] = uint8_t(i * 7 + 1); secret[i] = uint8_t(200 - i); }
    for (size_t i = 0; i < 16; ++i) build[i] = uint8_t(i + 40);
    for (size_t i = 0; i < 24; ++i) nonce[i] = uint8_t(i * 3);
    ServerGrant grant{nonce, wrapServerKey(secret, build, nonce, k)};
    CHECK(grant.wrapped != k);   // the server never holds K in the clear

    // Device side: compiled secret + build + key check unwrap the grant.
    ServerConfig cfg;
    cfg.secret = secret; cfg.build = build; cfg.check = keyCheck(k);
    Key out{};
    std::string why;
    CHECK(unlockGrant(cfg, grant, out, &why) && out == k);

    // Wrong secret (another build's binary), tampered grant, other build id: rejected by the key check.
    ServerConfig other = cfg;
    other.secret[0] ^= 1;
    CHECK(!unlockGrant(other, grant, out, &why) && !why.empty());
    ServerGrant bad = grant;
    bad.wrapped[5] ^= 0x80;
    CHECK(!unlockGrant(cfg, bad, out, &why));
    ServerConfig moved = cfg;
    moved.build[0] ^= 1;
    CHECK(!unlockGrant(moved, grant, out, &why));

    // Wire format round trip and refusal of malformed / foreign answers.
    ServerGrant parsed;
    CHECK(parseGrant(grantJson(build, grant), build, parsed, &why));
    CHECK(parsed.nonce == grant.nonce && parsed.wrapped == grant.wrapped);
    CHECK(!parseGrant("{\"nonce\":\"zz\"}", build, parsed, &why));
    CHECK(!parseGrant("{\"nonce\":\"00\",\"wrapped\":\"11\"}", build, parsed, &why));
    BuildId foreign = build;
    foreign[3] ^= 1;
    CHECK(!parseGrant(grantJson(foreign, grant), build, parsed, &why));
    // Hex helpers.
    uint8_t two[2];
    CHECK(fromHex("a0Ff", two, 2) && two[0] == 0xa0 && two[1] == 0xff && toHex(two, 2) == "a0ff");
    CHECK(!fromHex("a0f", two, 2) && !fromHex("g0ff", two, 2));
    // Ordinary build: no server mode compiled in.
    CHECK(protectedServerConfig() == nullptr);
}

TEST(atlas_texture_library_is_transparent) {
    using namespace aiverse;
    pack::PackWriter w;
    atlas::Image a = atlasTestImage(40, 40, 8, 6, 20, 24, 21), b = atlasTestImage(40, 40, 0, 0, 30, 30, 22), m = atlasTestImage(8, 4, 0, 0, 8, 4, 23, true);
    CHECK(w.addData("units/x/a.png", atlas::encodePng(a)));
    CHECK(w.addData("units/x/b.png", atlas::encodePng(b)));
    CHECK(w.addData("models/m.png", atlas::encodePng(m)));
    atlas::AtlasStats st;
    CHECK(atlas::applyAtlas(w, atlas::AtlasConfig::fromGame(Json::object(), "web"), st));
    std::string bytes;
    CHECK(w.writeToString(bytes, pack::WriteOptions{}));
    auto p = pack::Pack::open(pack::memorySource(bytes));
    if (!p) { CHECK(false); return; }
    FakeDevice dev;
    {
        atlas::TextureLibrary lib(dev, [&](const std::string& path, std::string& out) { return p->read(path, out); });
        const atlas::TextureRef* ra = lib.get("units/x/a.png");
        const atlas::TextureRef* rb = lib.get("units/x/b.png");
        const atlas::TextureRef* rm = lib.get("models/m.png");
        CHECK(ra && rb && rm && !lib.get("nope.png"));
        if (!ra || !rb || !rm) return;
        CHECK(ra->texture == rb->texture && ra->page >= 0);          // same page: no texture switch
        CHECK(ra->offsetX == 8 && ra->offsetY == 6 && ra->w == 20 && ra->h == 24 && ra->sourceW == 40);
        CHECK(rm->page == -1 && rm->w == 8 && rm->h == 4 && rm->opaque && rm->uv[4] == 1.0f);
        CHECK(dev.created.size() == 2 && lib.residentPages() == 1);  // one page + one standalone texture
        CHECK(lib.get("units/x/a.png") == ra);                      // cached
        float u = 0, v = 0;
        atlas::mapUV(*ra, float(ra->offsetX), float(ra->offsetY), u, v);
        CHECK(u == ra->uv[0] && v == ra->uv[1]);
        atlas::mapUV(*rm, 8.0f, 4.0f, u, v);
        CHECK(u == 1.0f && v == 1.0f);
        atlas::Image back;
        CHECK(lib.loadImage("units/x/b.png", back) && sameImage(back, b));
    }
    CHECK(dev.alive == 0);
}

// ------------------------------------------------------------------ heightfield terrain (agent-terrain-sim)
// corners in 1/16 units, row-major (w+1)*(h+1)
static std::string cornersJson(int w, int h, const std::function<int(int, int)>& f) {
    std::string out = "[";
    for (int y = 0; y <= h; ++y)
        for (int x = 0; x <= w; ++x) out += (x || y ? "," : "") + std::to_string(f(x, y));
    return out + "]";
}
static std::string hfMap(int w, int h, const std::function<int(int, int)>& f, const std::string& extra) {
    std::string rows;
    for (int y = 0; y < h; ++y) rows += std::string(y ? "," : "") + "\"" + std::string(size_t(w), '.') + "\"";
    return "{\"size\":[" + std::to_string(w) + "," + std::to_string(h) + "],\"players\":[{\"name\":\"A\",\"team\":1},{\"name\":\"B\",\"team\":2}]," +
           "\"terrain\":{\"rows\":[" + rows + "],\"corners\":" + cornersJson(w, h, f) + "}" + extra + "}";
}

TEST(terrain_surface_height_and_slope) {
    game::MapGrid g;
    g.init(2, 2);
    g.corner = {0, 16, 32, 0, 16, 32, 0, 16, 32};     // plane rising 1 unit per cell along x
    g.enableHeightfield(Fixed::fromInt(1));
    CHECK(g.surfaceHeight(Fixed::fromInt(0), Fixed::fromInt(0)) == Fixed{});
    CHECK(g.surfaceHeight(Fixed::fromRatio(1, 2), Fixed::fromRatio(3, 2)) == Fixed::fromRatio(1, 2));
    CHECK(g.surfaceHeight(Fixed::fromRatio(5, 4), Fixed::fromInt(1)) == Fixed::fromRatio(5, 4));
    CHECK(g.surfaceHeight(Fixed::fromInt(9), Fixed::fromInt(9)) == Fixed::fromInt(2));   // clamped to the map
    CHECK(g.cellHeight(1, 0) == Fixed::fromRatio(3, 2));
    CHECK(g.slope[0] == 256 && g.slope[1] == 256);       // rise 1 per cell, 1/256 units
    CHECK(g.level[1] == 1 && g.level[0] == 0);           // cliff level = floor(h / levelHeight)
    Vec3 gr = g.gradient(Fixed::fromRatio(1, 2), Fixed::fromRatio(1, 2));
    CHECK(gr.x == Fixed::fromInt(1) && gr.z == Fixed{});
    // bilinear inside a twisted cell
    g.corner = {0, 16, 0, 16, 0, 16, 0, 16, 0};
    g.enableHeightfield(Fixed::fromInt(1));
    CHECK(g.surfaceHeight(Fixed::fromRatio(1, 2), Fixed::fromRatio(1, 2)) == Fixed::fromRatio(1, 2));
    CHECK(g.slope[0] >= 256);                            // steep edges count even without a gradient
}

TEST(terrain_slope_passability_per_type) {
    const char* rules = R"({
      "terrain": {"model": "heightfield", "maxSlope": {"ground": 0.7}, "material": "ignored-visual-key"},
      "types": {
        "tank": {"move": {"speed": 2, "radius": 0.4}},
        "kbot": {"move": {"speed": 2, "radius": 0.4, "maxSlope": 2.5}},
        "plane": {"move": {"speed": 3, "layer": "air"}}
      }})";
    // a wall at x=10..11: rises 2 units over one cell (slope 2) except a gentle gap at the bottom rows
    auto f = [](int x, int y) { return (x == 11 && y < 12) ? 32 : 0; };
    auto sim = makeSimJson(rules, hfMap(24, 16, f, R"(,"entities":[])"));
    auto& R = mod(*sim).rules();
    auto& g = mod(*sim).state(*sim).grid;
    const game::UnitType& tank = R.types[size_t(R.findType("tank"))];
    const game::UnitType& kbot = R.types[size_t(R.findType("kbot"))];
    CHECK(g.hf && R.terrain.heightfield());
    CHECK(!g.passable(10, 5, tank.pathLayer) && g.passable(10, 5, kbot.pathLayer));
    CHECK(g.passable(10, 14, tank.pathLayer));
    std::vector<Vec3> path;
    CHECK(g.findPath(g.cellCenter(4, 5), g.cellCenter(18, 5), tank.pathLayer, path));
    bool detour = false;
    for (auto& p : path) if (p.z.floorInt() >= 12) detour = true;
    CHECK(detour);                                        // the tank goes around through the gentle gap
    CHECK(g.findPath(g.cellCenter(4, 5), g.cellCenter(18, 5), kbot.pathLayer, path) && path.size() == 1); // straight over
    CHECK(!g.areaBuildable(10, 4, 2, 2) && g.areaBuildable(3, 3, 2, 2));
    bool threw = false;
    try { game::loadRules(Json::parse(R"({"terrain": {"model": "hills"}, "types": {"a": {}}})")); } catch (const std::exception& e) {
        threw = std::string(e.what()).find("terrain.model") != std::string::npos;
    }
    CHECK(threw);
}

TEST(terrain_line_of_sight_behind_ridge) {
    const char* rules = R"({
      "terrain": {"model": "heightfield", "maxSlope": 3},
      "types": {"scout": {"move": {"speed": 2}, "sight": 14}}})";
    // ridge 4 units high around x=12, valley floor 0 on both sides
    auto f = [](int x, int) { int d = std::abs(x - 12); return d >= 3 ? 0 : (3 - d) * 22; };
    auto sim = makeSimJson(rules, hfMap(32, 8, f, R"(,"entities":[{"type":"scout","owner":1,"pos":[5.5,4.5]},{"type":"scout","owner":2,"pos":[30.5,4.5]}])"));
    run(*sim, 1);
    auto& gs = mod(*sim).state(*sim);
    auto vis = [&](int x) { return gs.vision[1][size_t(gs.grid.index(x, 4))] == 2; };
    CHECK(vis(6) && vis(10) && vis(12));                  // up to the crest
    CHECK(!vis(16) && !vis(17));                          // behind the ridge: hidden
    // the same map as plain cliff levels sees everything in range
    std::string flatRules = R"({"types": {"scout": {"move": {"speed": 2}, "sight": 14}}})";
    auto sim2 = makeSimJson(flatRules, hfMap(32, 8, f, R"(,"entities":[{"type":"scout","owner":1,"pos":[5.5,4.5]},{"type":"scout","owner":2,"pos":[30.5,4.5]}])"));
    run(*sim2, 1);
    CHECK(mod(*sim2).state(*sim2).vision[1][size_t(gs.grid.index(17, 4))] == 2);
    CHECK(!mod(*sim2).state(*sim2).grid.hf);
}

// ------------------------------------------------------------------ split packs (downloadable chunks)

#include "engine/pack/Chunks.h"
#include "engine/pack/FileCopy.h"
#include "engine/pack/Sha256.h"

TEST(pack_sha256_vectors) {
    using namespace aiverse::pack;
    auto a = sha256("abc", 3);
    CHECK(toHex(a.data(), a.size()) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    std::string m(1000000, 'a');
    auto b = sha256(m.data(), m.size());
    CHECK(toHex(b.data(), b.size()) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

namespace {
std::string noise(size_t n, uint32_t seed) {   // incompressible test data (not simulation)
    std::string s(n, '\0');
    for (char& c : s) { seed = seed * 1664525u + 1013904223u; c = char(seed >> 24); }
    return s;
}
aiverse::pack::PackWriter splitInputs() {
    aiverse::pack::PackWriter w;
    w.addData("game.json", "{\"name\":\"x\"}");
    w.addData("rules.json", "{}");
    w.addData("maps/a.json", noise(3000, 1));
    for (int i = 0; i < 6; ++i) w.addData("music/track" + std::to_string(i) + ".ogg", noise(40000, 10 + uint32_t(i)));
    w.addData("music/copy.ogg", noise(40000, 10));   // duplicate of track0
    return w;
}
} // namespace

TEST(pack_split_layout_and_reading) {
    using namespace aiverse::pack;
    PackWriter w = splitInputs();
    SplitOptions so;
    so.chunkSize = 100000;
    so.base = {"game.json", "rules.json", "maps/*"};
    std::string base;
    std::vector<std::string> chunks;
    SplitResult sr;
    WriteStats st;
    std::string err;
    CHECK(w.writeSplit(base, chunks, WriteOptions{}, so, &st, &sr, &err));
    CHECK(base.size() < 10000);                                  // only what must ship
    CHECK(chunks.size() == 3 && sr.chunks.size() == 3);          // 6 x 40 KB in chunks of <= 100 KB
    for (auto& c : chunks) CHECK(c.size() <= so.chunkSize);
    auto p = Pack::open(memorySource(base), &err);
    CHECK(p && p->chunks().size() == 3 && p->size() == 10);
    if (!p) return;
    std::string out;
    CHECK(p->read("game.json", out) && out == "{\"name\":\"x\"}");
    CHECK(!p->read("music/track3.ogg", out) && p->lastError().find("not downloaded") != std::string::npos);
    PackSet set;
    Pack& ref = *p;
    set.mount(std::move(p));
    CHECK(set.state("music/track3.ogg") == PackSet::State::NotDownloaded && set.state("maps/a.json") == PackSet::State::Ready);
    // A chunk from another build or the wrong slot is refused; the right one attaches.
    CHECK(!ref.attachChunk(1, memorySource(chunks[1]), &err));
    for (size_t i = 0; i < chunks.size(); ++i) CHECK(ref.attachChunk(i + 1, memorySource(chunks[i]), &err));
    for (int i = 0; i < 6; ++i) CHECK(set.read("music/track" + std::to_string(i) + ".ogg", out) && out == noise(40000, 10 + uint32_t(i)));
    CHECK(set.read("music/copy.ogg", out) && out == noise(40000, 10));
    CHECK(set.state("music/track3.ogg") == PackSet::State::Ready);
    // Same content split or not has the same content hash (identifies the data, not the layout).
    PackWriter w2 = splitInputs();
    std::string whole;
    WriteStats st2;
    CHECK(w2.writeToString(whole, WriteOptions{}, &st2));
    CHECK(st2.contentHash == st.contentHash);
}

TEST(pack_split_budgets) {
    using namespace aiverse::pack;
    std::string base, err;
    std::vector<std::string> chunks;
    SplitOptions tight;
    tight.chunkSize = 100000;
    tight.base = {"music/*"};
    tight.baseSize = 50000;                                      // must-ship files don't fit
    PackWriter w1 = splitInputs();
    CHECK(!w1.writeSplit(base, chunks, WriteOptions{}, tight, nullptr, nullptr, &err) && err.find("music/") != std::string::npos);
    SplitOptions fill;
    fill.chunkSize = 100000;
    fill.baseSize = 100000;
    fill.fillBase = true;                                        // base filled up to the limit
    PackWriter w2 = splitInputs();
    SplitResult sr;
    CHECK(w2.writeSplit(base, chunks, WriteOptions{}, fill, nullptr, &sr, &err));
    CHECK(base.size() <= 100000 && base.size() > 80000 && chunks.size() == 2);
    SplitOptions total;
    total.chunkSize = 100000;
    total.totalBudget = 100000;                                  // whole content over the limit
    PackWriter w3 = splitInputs();
    CHECK(!w3.writeSplit(base, chunks, WriteOptions{}, total, nullptr, nullptr, &err) && err.find("whole content") != std::string::npos);
}

// A file source over 2 GiB reports its full size and reads past 2 GiB (Windows long is 32-bit).
TEST(pack_file_source_over_2gib) {
    tfs::path p = testDir("pack_large") / "big.bin";
    { std::ofstream f(p, std::ios::binary); }
    const uint64_t size = (uint64_t(1) << 31) + 4096;
    std::error_code ec;
    tfs::resize_file(p, size, ec);   // extends without writing data (sparse on most file systems)
    if (ec) { std::printf("  (skipped: cannot create a %llu-byte file)\n", (unsigned long long)size); return; }
    {
        auto src = aiverse::pack::openFileSource(p.string());
        CHECK(src && src->size() == size);
        uint8_t buf[16] = {1};
        CHECK(src && src->read(size - sizeof buf, buf, sizeof buf) && buf[0] == 0);
    }
    tfs::remove_all(p.parent_path(), ec);
}

TEST(pack_chunk_manager_sources_cache_and_tampering) {
    using namespace aiverse::pack;
    tfs::path d = testDir("chunks");
    PackWriter w = splitInputs();
    SplitOptions so;
    so.chunkSize = 100000;
    so.base = {"game.json", "rules.json", "maps/*"};
    SplitResult sr;
    std::string err;
    CHECK(w.writeSplitFiles((d / "app" / "content.rpak").string(), (d / "cdn").string(), WriteOptions{}, so, nullptr, &sr, &err));
    // A bad mirror first: chunk 2 tampered there, everything else missing.
    tfs::create_directories(d / "badmirror");
    std::string c2;
    { std::ifstream f(d / "cdn" / sr.chunks[1].file, std::ios::binary); std::ostringstream ss; ss << f.rdbuf(); c2 = ss.str(); }
    c2[c2.size() / 2] ^= 1;
    writeFile(d / "badmirror" / sr.chunks[1].file, c2);
    auto runAll = [&](ChunkManager& m) {
        m.requestAll();
        for (int i = 0; i < 1000 && m.progress().busy; ++i) m.poll();
    };
    auto p = Pack::openFile((d / "app" / "content.rpak").string(), &err);
    CHECK(p != nullptr);
    if (!p) return;
    ChunkManager m;
    m.setCacheDir((d / "cache").string());
    m.setSources({(d / "badmirror").string(), "file://" + (d / "cdn").string() + "/{file}"});
    m.setVerifyBytesPerPoll(1 << 16);                            // several polls per chunk
    m.addPack(*p);
    runAll(m);
    auto pr = m.progress();
    CHECK(pr.ready == 3 && pr.failed == 0 && pr.bytesReady == pr.bytesTotal);
    std::string out;
    CHECK(p->read("music/track4.ogg", out) && out == noise(40000, 14));
    // Next start: everything comes from the cache, no source needed.
    auto p2 = Pack::openFile((d / "app" / "content.rpak").string(), &err);
    ChunkManager m2;
    m2.setCacheDir((d / "cache").string());
    m2.addPack(*p2);
    CHECK(m2.progress().ready == 3 && p2->read("music/track1.ogg", out));
    // No working source: readable failure.
    auto p3 = Pack::openFile((d / "app" / "content.rpak").string(), &err);
    ChunkManager m3;
    m3.setCacheDir((d / "cache-empty").string());
    m3.setSources({(d / "nowhere").string()});
    m3.addPack(*p3);
    runAll(m3);
    CHECK(m3.progress().failed == 3 && !m3.chunks()[0].error.empty());
    std::error_code ec;
    tfs::remove_all(d, ec);
}

TEST(audio_3d_distance_models_and_pose) {
    audio::DistanceDef d;
    d.minDistance = 10; d.maxDistance = 50;
    for (auto model : {audio::Rolloff::Inverse, audio::Rolloff::Linear, audio::Rolloff::Exponential}) {
        d.model = model;
        CHECK(audio::distanceGain(d, 5, 1) == 1.0f && audio::distanceGain(d, 50, 1) == 0.0f);
        float prev = 1.0f;
        bool monotonic = true;
        for (float x = 10; x <= 50; x += 1) { float g = audio::distanceGain(d, x, 1); monotonic = monotonic && g <= prev; prev = g; }
        CHECK(monotonic);
        CHECK(audio::distanceGain(d, 40, 2) > audio::distanceGain(d, 40, 1));  // more hearing = farther
    }
    audio::Environment env;
    audio::ListenerPose ear;   // at the origin, looking down -z
    auto above = audio::spatialize(ear, env, d, 0, 30, 0), side = audio::spatialize(ear, env, d, 30, 0, 0);
    CHECK(std::fabs(above.distance - 30) < 1e-3f && std::fabs(above.gain - side.gain) < 1e-5f);  // height counts as distance
    CHECK(std::fabs(above.pan) < 1e-3f && side.pan > 0.8f);
    ear.forward[0] = 0; ear.forward[1] = -1; ear.forward[2] = 0;          // top-down camera
    ear.up[0] = 0; ear.up[1] = 0; ear.up[2] = -1;                          // screen up = world -z
    CHECK(audio::spatialize(ear, env, d, 20, -5, 0).pan > 0.5f);          // world +x is screen right
    env.rear = 1;
    ear = audio::ListenerPose{};
    auto front = audio::spatialize(ear, env, d, 0, 0, -20), back = audio::spatialize(ear, env, d, 0, 0, 20);
    CHECK(back.gain < front.gain && back.cutoff > 0 && (front.cutoff == 0 || back.cutoff < front.cutoff));
    CHECK(front.t > 0.2f && front.send > env.reverbNear);                  // farther = more reverb
    CHECK(audio::farWeight(0.1f, 0.3f) == 0.0f && audio::farWeight(1.0f, 0.3f) == 1.0f && audio::farWeight(0.65f, 0.3f) > 0.3f);
}

#include "UnitTestsAudio.h"

TEST(audio_air_absorption_dulls_far_sounds) {
    // linear rolloff 0 keeps the level until the last 20 %: only the air filter differs
    auto a = offlineAudio();
    CHECK(loadBank(*a, R"({"spatial":{"model":"linear","rolloff":0,"minDistance":5,"maxDistance":100,"airAbsorption":1000,"reverb":false},
        "sounds":{"hiss":{"synth":{"wave":"noise","freq":20000,"duration":0.5,"attack":0,"release":0}}}})"));
    a->setListener(0, 0, 0, 5);
    audio::PlayParams p;
    p.positional = true;
    p.x = 2;
    a->play("hiss", p);
    const double nearB = brightness(renderBuf(*a, 0.4f));
    renderBuf(*a, 0.3f);
    p.x = 75;
    a->play("hiss", p);
    const auto farBuf = renderBuf(*a, 0.4f);
    CHECK(energy(farBuf, 0, 19200) > 1.0);                                  // still clearly audible
    CHECK(brightness(farBuf) < nearB * 0.3);                                // but much duller
}

TEST(audio_reverb_grows_with_distance) {
    auto a = offlineAudio();
    CHECK(loadBank(*a, R"({"spatial":{"model":"linear","rolloff":0,"minDistance":5,"maxDistance":100,"airAbsorption":false,
        "reverb":{"size":0.7,"wet":0.6,"near":0.0,"far":1.0}},
        "sounds":{"tick":{"synth":{"wave":"square","freq":300,"duration":0.04,"attack":0,"release":0.01}}}})"));
    a->setListener(0, 0, 0, 5);
    auto tailRatio = [&](float x) {
        audio::PlayParams p;
        p.positional = true;
        p.x = x;
        a->play("tick", p);
        auto b = renderBuf(*a, 0.8f);
        const double direct = energy(b, 0, 2400), tail = energy(b, 9600, 38400);  // 0..50 ms vs 200..800 ms
        renderBuf(*a, 4.0f);                                                       // let the tail die
        return direct > 0 ? tail / direct : 0.0;
    };
    const double nearR = tailRatio(2), farR = tailRatio(75);
    CHECK(nearR < 0.01 && farR > 0.05 && farR > nearR * 10);
    auto after = renderBuf(*a, 0.1f);                                       // the reverb decays (stable, no NaN)
    CHECK(energy(after, 0, 4800) < 1e-6 && std::isfinite(energy(after, 0, 4800)));
}

TEST(audio_far_variant_crossfade) {
    auto a = offlineAudio();
    CHECK(loadBank(*a, R"({"spatial":{"model":"linear","rolloff":0,"minDistance":5,"maxDistance":100,"airAbsorption":false,"reverb":false},
        "sounds":{"boom":{"synth":{"wave":"sine","freq":2000,"duration":1},"far":{"sound":"boomFar","from":0.2},"maxDistance":100},
                  "boomFar":{"synth":{"wave":"sine","freq":100,"duration":1},"maxDistance":160}}})"));
    CHECK(a->sound(a->find("boom"))->far == a->find("boomFar"));
    a->setListener(0, 0, 0, 5);
    auto crossings = [&](float x) {
        audio::PlayParams p;
        p.positional = true;
        p.x = x;
        audio::VoiceId v = a->play("boom", p);
        auto b = renderBuf(*a, 0.3f);
        int zc = 0;
        for (size_t i = 2; i < b.size(); i += 2) zc += (b[i] > 0) != (b[i - 2] > 0);
        a->stop(v, 0.01f);
        renderBuf(*a, 0.05f);
        CHECK(a->activeVoices() == 0);                                      // stop() ends both halves
        return zc;
    };
    CHECK(crossings(3) > 1000);    // near: the bright 2 kHz version
    CHECK(crossings(95) < 100);    // far: the 100 Hz rumble
    CHECK(a->audibility(a->find("boom"), 130, 0, 0) > 0.0f);  // heard as far as its far variant carries
    std::string err;
    CHECK(loadBank(*a, R"({"sounds":{"x":{"synth":{},"far":"nope"}}})", &err) && a->warnings().size() == 1);
    CHECK(!loadBank(*a, R"({"spatial":{"model":"cubic"}})", &err) && err.find("unknown model 'cubic'") != std::string::npos);
    CHECK(!loadBank(*a, R"({"sounds":{"x":{"synth":{},"minDistance":30,"maxDistance":20}}})", &err) && err.find("minDistance < maxDistance") != std::string::npos);
}

TEST(audio_speed_of_sound_delay) {
    auto a = offlineAudio();
    CHECK(loadBank(*a, R"({"spatial":{"model":"linear","rolloff":0,"minDistance":5,"maxDistance":200,"airAbsorption":false,"reverb":false,"speedOfSound":100},
        "sounds":{"bang":{"synth":{"wave":"square","freq":200,"duration":0.2,"attack":0}}}})"));
    a->setListener(0, 0, 0, 5);
    audio::PlayParams p;
    p.positional = true;
    p.x = 50;                                                                 // 0.5 s away
    a->play("bang", p);
    auto b = renderBuf(*a, 0.8f);
    CHECK(energy(b, 0, 22000) < 1e-9);                                        // nothing before ~0.46 s
    CHECK(energy(b, 24500, 33000) > 1.0);                                     // then the bang
    p.x = 0.5f;
    a->play("bang", p);
    b = renderBuf(*a, 0.05f);
    CHECK(energy(b, 0, 2400) > 0.1);                                          // close sounds are immediate
}

// ---------------- Music (loops, layers, quantized transitions, stingers, ducking) ----------------
#include "tools/audiopack/AudioPack.h"

#include "UnitTestsAudio.h"

TEST(audio_repeated_selection_mixer_order_and_resets) {
    auto sim = makeSimJson(R"({"types":{"scout":{"health":{"max":10}}}})",
        flatMap(16,16,R"(,"entities":[{"type":"scout","owner":1,"pos":[3,3]},{"type":"scout","owner":1,"pos":[8,8]}])"));
    std::vector<Entity> scouts;
    sim->world().each<game::Unit>([&](Entity e, game::Unit&) { scouts.push_back(e); });
    CHECK(scouts.size() == 2);
    if (scouts.size() != 2) return;
    auto a = offlineAudio();
    const std::map<std::string,std::string> clips = {
        {"normal.wav", wavOf(48000,.12f,[](float t){return tone(440,t);})},
        {"first.wav", wavOf(48000,.12f,[](float t){return tone(660,t);})},
        {"second.wav", wavOf(48000,.12f,[](float t){return tone(880,t);})}};
    Json bank = Json::parse(R"({"sounds":{
        "normal":{"files":["normal.wav"],"spatial":false},
        "repeat":{"files":["first.wav","second.wav"],"spatial":false}},
        "types":{"scout":{"select":"normal","repeatSelect":{
            "sound":"repeat","count":3,"order":"sequential","cycle":true,"window":0}}}})");
    CHECK(loadBank(*a,bank.dump(),nullptr,clips));
    game::GameAudio sound;
    CHECK(sound.init(*a,mod(*sim).rules(),bank));
    auto click = [&](Entity who, int expectedHz) {
        CHECK(sound.onSelectionClick(*sim,who));
        const auto pcm = renderBuf(*a,.2f);
        CHECK(level(pcm,expectedHz,.02,.10) > .1);
        for (int other : {440,660,880})
            if (other != expectedHz) CHECK(level(pcm,other,.02,.10) < .03);
    };
    click(scouts[0],440); click(scouts[0],440); click(scouts[0],660);
    sound.update(*sim,10); // window=0 must retain next variant after a long gap
    click(scouts[0],880); click(scouts[0],440); // cycle returns to the normal voice
    click(scouts[0],440); click(scouts[0],660);
    sound.onCommand(*sim,scouts[0],game::kCmdMove);
    click(scouts[0],440); // the order resets even without a move acknowledgement sound
    click(scouts[0],440); click(scouts[0],660);
    click(scouts[1],440); click(scouts[0],440); // changed entity resets
    click(scouts[0],440); click(scouts[0],660);
    sound.resetSelectionClicks(); // client clearing/group selection uses this API
    click(scouts[0],440);
    bank.member("types").member("scout").member("repeatSelect").set("window", Json::number(int64_t(1)));
    CHECK(sound.init(*a,mod(*sim).rules(),bank));
    click(scouts[0],440); click(scouts[0],440); click(scouts[0],660);
    sound.update(*sim,1.1);
    click(scouts[0],440); // an explicitly positive window expires
}

TEST(audio_music_loop_points) {
    auto a = offlineAudio();
    // 0..0.5 s: 200 Hz intro, 0.5..1 s: 800 Hz loop body
    std::map<std::string, std::string> files = {{"m.wav", wavOf(48000, 1.0f, [](float t) { return t < 0.5f ? tone(200, t) : tone(800, t); })}};
    CHECK(loadBank(*a, R"({"music":{"match":[{"file":"m.wav","loopStart":0.5}]}})", nullptr, files));
    a->playMusic("match", 0.01f);
    auto b = renderBuf(*a, 3.0f);
    CHECK(level(b, 200, 0.1, 0.45) > 0.3 && level(b, 800, 0.1, 0.45) < 0.03);   // intro once
    CHECK(level(b, 800, 1.2, 2.9) > 0.3 && level(b, 200, 1.2, 2.9) < 0.03);     // then the loop body only
}

TEST(audio_music_layers_follow_intensity) {
    auto a = offlineAudio();
    std::map<std::string, std::string> files = {{"base.wav", wavOf(48000, 1.0f, [](float t) { return 0.5f * tone(200, t); })},
                                                {"drums.wav", wavOf(48000, 1.0f, [](float t) { return 0.5f * tone(1500, t); })}};
    CHECK(loadBank(*a, R"({"music":{"match":{"layers":[{"file":"base.wav"},{"file":"drums.wav","intensity":0.5}]}}})", nullptr, files));
    CHECK(a->musicHasLayers("match"));
    a->playMusic("match", 0.01f);
    auto calm = renderBuf(*a, 1.5f);
    CHECK(level(calm, 200, 0.5, 1.5) > 0.2 && level(calm, 1500, 0.5, 1.5) < 0.02);  // stems loop: still playing after 1 s
    a->setMusicIntensity(1.0f);
    auto fight = renderBuf(*a, 4.0f);
    CHECK(level(fight, 1500, 3.0, 4.0) > 0.2 && level(fight, 200, 3.0, 4.0) > 0.2);
    a->setMusicIntensity(0.0f);
    auto after = renderBuf(*a, 5.0f);
    CHECK(level(after, 1500, 4.0, 5.0) < 0.02);
}

TEST(audio_music_transition_on_bar) {
    auto a = offlineAudio();
    std::map<std::string, std::string> files = {{"a.wav", wavOf(48000, 4.0f, [](float t) { return 0.5f * tone(300, t); })},
                                                {"b.wav", wavOf(48000, 4.0f, [](float t) { return 0.5f * tone(900, t); })}};
    CHECK(loadBank(*a, R"({"music":{"calm":{"files":["a.wav"],"bpm":120,"beatsPerBar":4},"fight":"b.wav"}})", nullptr, files));
    a->playMusic("calm", 0.01f);
    renderBuf(*a, 0.3f);
    a->playMusic("fight", 0.02f);                 // bar = 2 s at 120 bpm: the switch waits until 2.0 s
    auto b = renderBuf(*a, 2.5f);                 // covers 0.3 .. 2.8 s
    CHECK(level(b, 300, 0.9, 1.6) > 0.2 && level(b, 900, 0.0, 1.6) < 0.02);
    CHECK(level(b, 900, 1.9, 2.4) > 0.2 && level(b, 300, 1.9, 2.4) < 0.02);
    std::string err;
    CHECK(!loadBank(*a, R"({"music":{"x":{"files":["a.wav"],"transition":"soon"}}})", &err, files) && err.find("unknown transition 'soon'") != std::string::npos);
    CHECK(!loadBank(*a, R"({"music":{"x":{"files":["a.wav"],"layers":["b.wav"]}}})", &err, files) && err.find("either") != std::string::npos);
}

TEST(audio_stinger_sync_and_ducking) {
    auto a = offlineAudio();
    std::map<std::string, std::string> files = {{"m.wav", wavOf(48000, 4.0f, [](float t) { return 0.5f * tone(300, t); })}};
    CHECK(loadBank(*a, R"({"music":{"match":{"files":["m.wav"],"bpm":120}},
        "sounds":{"sting":{"synth":{"wave":"sine","freq":1200,"duration":0.3},"bus":"music","sync":"beat","spatial":false},
                  "say":{"synth":{"wave":"sine","freq":2000,"duration":1.0,"attack":0.01,"release":0.01},"bus":"voice","volume":0.3}}})", nullptr, files));
    CHECK(a->sound(a->find("say"))->duckMusic > 0.3f);   // voice ducks music by default
    a->playMusic("match", 0.01f);
    renderBuf(*a, 0.1f);
    a->play("sting");                                    // asked at 0.1 s: lands on the beat at 0.5 s
    auto b = renderBuf(*a, 0.8f);                         // 0.1 .. 0.9 s
    CHECK(level(b, 1200, 0.0, 0.35) < 0.02 && level(b, 1200, 0.42, 0.65) > 0.2);
    renderBuf(*a, 1.0f);
    const double before = level(renderBuf(*a, 0.5f), 300, 0.0, 0.5);
    a->play("say");
    auto during = renderBuf(*a, 0.8f);
    const double ducked = level(during, 300, 0.3, 0.8);
    CHECK(ducked < before * 0.75 && ducked > before * 0.45);           // voice ducks by 0.4 by default
    renderBuf(*a, 2.5f);                                   // released after the voice ends
    CHECK(level(renderBuf(*a, 0.5f), 300, 0.0, 0.5) > before * 0.95);
    std::string err;
    CHECK(!loadBank(*a, R"({"sounds":{"x":{"synth":{},"sync":"later"}}})", &err) && err.find("unknown sync") != std::string::npos);
}

TEST(audio_music_per_map) {
    const std::string dir = "templates/skirmish/";
    Json rulesJson = Json::parse(readSource(dir + "rules.json"));
    game::Rules rules = game::loadRules(rulesJson);
    auto a = offlineAudio();
    std::map<std::string, std::string> files = {{"m.wav", wavOf(48000, 0.5f, [](float t) { return tone(300, t); })}};
    Json bank = Json::parse(R"({"music":{"match":"m.wav","match.valley":"m.wav"}})");
    CHECK(loadBank(*a, bank.dump(), nullptr, files));
    game::GameAudio s;
    CHECK(s.init(*a, rules, bank));
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>());
    sim.setup(rulesJson, Json::parse(readSource(dir + "maps/valley.json")));
    s.attach(sim, 1, "maps/valley.json");
    CHECK(a->currentMusic() == "match.valley");
    s.attach(sim, 1, "maps/other.json");
    CHECK(a->currentMusic() == "match");
}

// ---------------- Build-time compression (tools/audiopack) ----------------

namespace {
double snrDb(const std::vector<int16_t>& a, const std::vector<int16_t>& b) {
    const size_t n = std::min(a.size(), b.size());
    double s = 0, e = 0;
    for (size_t i = 0; i < n; ++i) { s += double(a[i]) * a[i]; const double d = double(a[i]) - b[i]; e += d * d; }
    return e > 0 ? 10 * std::log10(s / e) : 200;
}
std::vector<int16_t> sinePcm(int channels, size_t frames, int rate) {
    std::vector<int16_t> p(frames * size_t(channels));
    for (size_t i = 0; i < frames; ++i)
        for (int c = 0; c < channels; ++c) p[i * size_t(channels) + size_t(c)] = int16_t(std::lrint(std::sin(6.2831853 * (440 + 220 * c) * double(i) / rate) * 16000));
    return p;
}
} // namespace

TEST(audiopack_adpcm_roundtrip) {
    for (int ch : {1, 2}) {
        for (size_t frames : {size_t(1), size_t(1017), size_t(1018), size_t(30000)}) {
            auto pcm = sinePcm(ch, frames, 44100);
            const std::string wav = audiopack::encodeAdpcm(pcm, ch, 44100);
            audio::Clip c;
            std::string err;
            CHECK(audio::decodeClip(wav, c, err));
            CHECK(c.channels == ch && c.sampleRate == 44100 && c.frames() >= frames && c.frames() <= frames + 7);
            if (frames > 1000) CHECK(snrDb(pcm, c.pcm) > 30);
            CHECK(wav.size() < pcm.size() * 2 / 3 || frames < 2000);   // about 4:1
        }
    }
}

TEST(audiopack_vorbis_roundtrip) {
    auto pcm = sinePcm(2, 44100, 44100);
    std::string ogg, ogg2, err;
    CHECK(audiopack::encodeVorbis(pcm, 2, 44100, 0.4f, 7, ogg, &err));
    CHECK(audiopack::encodeVorbis(pcm, 2, 44100, 0.4f, 7, ogg2, &err) && ogg == ogg2);   // reproducible builds
    CHECK(ogg.size() < pcm.size() * 2 / 10);
    audio::Clip c;
    CHECK(audio::decodeClip(ogg, c, err));
    CHECK(c.channels == 2 && c.frames() == 44100);
    CHECK(snrDb(pcm, c.pcm) > 25);
}

TEST(audiopack_profiles_and_conversion) {
    using audiopack::Codec;
    audiopack::Settings st;
    std::string err;
    CHECK(audiopack::settingsFor(Json::parse("{}"), "desktop", st, &err) && st.sounds == Codec::Keep && st.music == Codec::Keep);
    CHECK(audiopack::settingsFor(Json::parse("{}"), "mobile", st, &err) && st.sounds == Codec::Adpcm && st.music == Codec::Vorbis && st.maxRate == 32000);
    CHECK(audiopack::settingsFor(Json::parse(R"({"build":{"desktop":{"music":"vorbis","musicQuality":0.6}}})"), "desktop", st, &err) &&
          st.music == Codec::Vorbis && std::fabs(st.musicQuality - 0.6f) < 1e-3f);
    CHECK(!audiopack::settingsFor(Json::parse(R"({"build":{"mobile":{"music":"mp4"}}})"), "mobile", st, &err) && err.find("unknown codec 'mp4'") != std::string::npos);
    CHECK(!audiopack::settingsFor(Json::parse(R"({"build":{"mobile":{"bitrate":1}}})"), "mobile", st, &err) && err.find("unknown key 'bitrate'") != std::string::npos);
    CHECK(audiopack::profileForTarget("android") == "mobile" && audiopack::profileForTarget("web") == "web" && audiopack::profileForTarget("macos") == "desktop");

    // a bank with a positional effect, a UI sound kept on purpose, an already-lossy file and music
    std::map<std::string, std::string> files = {
        {"sfx/hit.wav", audiopack::encodeWav(sinePcm(2, 24000, 48000), 2, 48000)},
        {"ui/click.wav", audiopack::encodeWav(sinePcm(1, 4800, 48000), 1, 48000)},
        {"sfx/old.ogg", readSource("tests/data/audio/tone.ogg")},
        {"music/a.wav", audiopack::encodeWav(sinePcm(2, 96000, 48000), 2, 48000)},
    };
    Json bank = Json::parse(R"({"sounds":{"hit":{"files":["sfx/hit.wav"]},"click":{"file":"ui/click.wav","bus":"ui","compress":"keep"},
        "old":{"file":"sfx/old.ogg"}},"music":{"match":{"files":[{"file":"music/a.wav","loopStart":0.5}],"bpm":100}}})");
    CHECK(audiopack::settingsFor(bank, "mobile", st, &err));
    audiopack::Output out;
    auto reader = [&](const std::string& p, std::string& o) { auto it = files.find(p); if (it == files.end()) return false; o = it->second; return true; };
    CHECK(audiopack::convert(bank, reader, st, out, &err));
    CHECK(out.files.count("sfx/hit.wav") && out.files.count("music/a.ogg") && !out.files.count("ui/click.wav") && !out.files.count("sfx/old.ogg"));
    CHECK(out.replaced.size() == 1 && out.replaced[0] == "music/a.wav");
    CHECK(out.report.after() < out.report.before() / 3);
    audio::Clip hit;
    CHECK(audio::decodeClip(out.files["sfx/hit.wav"], hit, err) && hit.channels == 1 && hit.sampleRate == 32000);  // mono, resampled
    // the rewritten bank loads with the converted files, loop points and grid intact
    auto a = offlineAudio();
    Json nb = Json::parse(out.audioJson);
    CHECK(nb["music"]["match"]["files"][size_t(0)].getStr("file") == "music/a.ogg");
    CHECK(a->loadBank(nb, [&](const std::string& p, std::string& o) {
        if (auto it = out.files.find(p); it != out.files.end()) { o = it->second; return true; }
        return reader(p, o);
    }, &err));
    CHECK(a->warnings().empty());
    CHECK(a->playMusic("match") && !a->sound(a->find("hit"))->clips.empty());
}

TEST(audiopack_stage_game_folder) {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "aiverse_audiopack_test";
    std::error_code cleanup;
    fs::remove_all(root, cleanup);
    fs::create_directories(root / "game" / "music");
    auto write = [](const fs::path& p, const std::string& s) { std::ofstream f(p, std::ios::binary); f << s; };
    write(root / "game" / "game.json", R"({"name":"T","audio":"sound.json"})");
    write(root / "game" / "sound.json", R"({"music":{"match":"music/a.wav"},"build":{"web":{"musicQuality":0.1}}})");
    write(root / "game" / "music" / "a.wav", audiopack::encodeWav(sinePcm(2, 48000, 48000), 2, 48000));
    write(root / "game" / "rules.json", "{}");
    audiopack::Report rep;
    std::string err;
    const bool staged = audiopack::stageGame((root / "game").string(), (root / "web").string(), "web", rep, &err);
    if (!staged) std::printf("    stageGame: %s\n", err.c_str());
    CHECK(staged);
    CHECK(fs::exists(root / "web" / "music" / "a.ogg") && !fs::exists(root / "web" / "music" / "a.wav") && fs::exists(root / "web" / "rules.json"));
    // a failed staging must fail the check, not abort every following test with an exception
    CHECK(fs::exists(root / "web" / "sound.json") && Json::parseFile((root / "web" / "sound.json").string())["music"].getStr("match") == "music/a.ogg");
    CHECK(fs::exists(root / "game" / "music" / "a.wav"));                 // the project itself is untouched
    CHECK(audiopack::stageGame((root / "game").string(), (root / "desktop").string(), "desktop", rep, &err));
    CHECK(fs::exists(root / "desktop" / "music" / "a.wav") && rep.items.empty());   // desktop keeps files by default
    write(root / "game" / "sound.json", R"({"sounds":{"x":{"file":"../../../etc/passwd"}},"build":{"web":{"sounds":"pcm"}}})");
    CHECK(audiopack::stageGame((root / "game").string(), (root / "web2").string(), "web", rep, &err));
    CHECK(rep.items.empty() && rep.warnings.size() == 1);                  // nothing outside the game folder is read
    fs::remove_all(root, cleanup);   // never throws: a locked temp file on Windows must not abort the run
}

// ---------------- particles (engine/fx, engine/fx) ----------------
#include <cstdlib>
#include "engine/fx/ParticleSystem.h"
#include "engine/fx/FxModelMesh.h"
#include "engine/fx/GameFx.h"

#include "UnitTestsFx.h"

TEST(fx_parse_validates_and_round_trips) {
    std::vector<std::string> errs;
    fx::EffectDef d = fxParse(R"({"emitters": [{ "texture": "builtin:smoke", "blend": "alpha", "align": "velocity", "burst": 12,
        "life": [0.5, 1], "speed": 3, "size": [0.2, 0.4], "spread": 30, "shape": "ring", "radius": 2, "gravity": [0, -9, 0],
        "color": [[0, "#ff8000ff"], [1, "#20202000"]], "sizeOverLife": [[0, 1], [1, 3]], "minQuality": "medium" }]})", &errs);
    CHECK(errs.empty());
    CHECK(d.emitters.size() == 1);
    auto& e = d.emitters[0];
    CHECK(e.blend == fx::FxBlend::Alpha && e.align == fx::FxAlign::Velocity && e.shape == fx::FxShape::Ring);
    CHECK(e.burst == 12 && e.speed.min == 3 && e.speed.max == 3 && e.minQuality == fx::FxQuality::Medium);
    CHECK(std::fabs(e.color[0].rgba.y - 128 / 255.0f) < 1e-3f && e.color[1].rgba.w == 0);
    fx::EffectDef back;
    std::vector<std::string> e2;
    CHECK(fx::parseEffect(fx::effectToJson(d), "t.json", back, e2) && e2.empty());
    CHECK(back.emitters.size() == 1 && back.emitters[0].burst == 12 && back.emitters[0].radius == 2 && back.emitters[0].gravity.y == -9);

    fxParse(R"({"emitters": [{ "burst": 3, "blend": "screen", "colour": "#fff" }]})", &errs);
    CHECK(errs.size() == 2);   // unknown blend, unknown field (typos must not pass silently)
    fxParse(R"({"emitters": [{ "rate": 5 }]})", &errs);
    CHECK(errs.size() == 1 && errs[0].find("duration") != std::string::npos);
    fxParse(R"({"emitters": []})", &errs);
    CHECK(!errs.empty());
}

TEST(fx_quality_tiers_bound_particles) {
    fx::EffectDef d = fxParse(R"({"emitters": [{ "burst": 2000, "life": 5 }, { "burst": 10, "life": 5, "minQuality": "high" }]})");
    auto count = [&](fx::FxQuality q) {
        fx::ParticleSystem ps;
        ps.setQuality(q);
        ps.init(nullptr);
        int id = ps.define("boom", d);
        ps.play(id, {0, 0, 0});
        ps.update(0.016f);
        return ps.stats().particles;
    };
    CHECK(count(fx::FxQuality::Off) == 0);
    CHECK(count(fx::FxQuality::Low) == fx::limitsFor(fx::FxQuality::Low).maxParticles);   // budget is a hard cap
    CHECK(count(fx::FxQuality::Medium) == 1400);                                           // 2000 x 0.7, high-only emitter off
    CHECK(count(fx::FxQuality::High) == 2010);
    CHECK(fx::defaultQualityFor("Mali-T720", true) == fx::FxQuality::Low || std::getenv("AIVERSE_PARTICLES"));
    CHECK(fx::defaultQualityFor("Adreno (TM) 640", true) == fx::FxQuality::Medium || std::getenv("AIVERSE_PARTICLES"));
    CHECK(fx::defaultQualityFor("Apple M2", false) == fx::FxQuality::High || std::getenv("AIVERSE_PARTICLES"));
}

TEST(fx_node_binding_selects_entity_and_falls_back_to_terrain) {
    auto sim = makeSimJson(R"({"types":{"unit":{}}})", flatMap(12,12,""));
    const Entity caster = sim->world().create();
    const Entity target = sim->world().create();
    fx::ParticleSystem ps;
    CHECK(ps.init(nullptr));
    ps.setQuality(fx::FxQuality::High);
    CHECK(ps.define("marker", fxParse(R"({"emitters":[{"burst":1,"life":2,"speed":0}]})")) >= 0);
    game::GameFx bridge;
    const Json bank = Json::parse(R"({"events":{
        "attack":{"effect":"marker","node":"weapon","offset":[1,2,3]},
        "ability":{"effect":"marker","node":"chest","anchor":"target"},
        "hit":{"effect":"marker","node":"missing","height":4}}})");
    CHECK(bridge.init(ps, mod(*sim).rules(), bank) && bridge.warnings().empty());
    bridge.setNodeFn([&](Entity entity, const std::string& node, render::mat4& frame) {
        if (node == "weapon") CHECK(entity == caster);
        else CHECK(entity == target);
        if (node == "missing") return false;
        frame.at(0,3) = entity == caster ? 10.f : 20.f;
        return true;
    });
    bridge.setHeightFn([](float, float) { return 7.f; });
    sim->addSystem("test.node.events", [=](Simulation& s) {
        s.emit({game::kEvAttack,1,caster,target});
        s.emit({game::kEvAbility,1,caster,target});
        s.emit({game::kEvHit,1,target,caster});
    });
    bridge.attach(*sim, 0);
    sim->step();
    bridge.update(*sim, nullptr);
    ps.update(.01f);
    std::vector<fx::FxParticleInfo> particles;
    ps.snapshot(particles);
    CHECK(particles.size() == 3);
    for (fx::float3 expected : {fx::float3{11,2,3}, fx::float3{20,0,0}, fx::float3{0,11,0}}) {
        CHECK(std::any_of(particles.begin(), particles.end(), [&](const auto& p) {
            return render::length(p.pos - expected) < .01f;
        }));
    }
}

TEST(main_camera_shake_distance_pause_and_expiry) {
    const Json binding = Json::parse(R"({"amplitude":2,"duration":1,"radius":10,"frequency":12})");
    game::MainCameraShake near, halfway, outside;
    near.start(binding, 0, 0);
    halfway.start(binding, 5, 0);
    outside.start(binding, 10, 0);
    render::Camera navigation;
    const auto first = near.sample(navigation, 0).target;
    CHECK(render::length(first) > 0);
    CHECK(render::length(halfway.sample(navigation, 0).target - first * .5f) < .0001f);
    CHECK(render::length(outside.sample(navigation, 0).target) == 0);
    CHECK(render::length(near.sample(navigation, 1).target - first) == 0);
    CHECK(render::length(near.sample(navigation, 0).target) == 0);
    CHECK(render::length(navigation.target) == 0);
}

TEST(animated_model_effect_uses_existing_handle_lifecycle) {
    const auto source = R"({"model":{"source":"models/aura.glb","clip":"idle","duration":0.5,"loop":true,"castShadow":false,
        "materials":[{"material":"Glow","blend":"additive","color":[[0,"#ffffff00"],[1,"#ff0000ff"]],"uvSpeed":[1,-2],"textures":["a","b"]}]}})";
    auto definition = fxParse(source);
    auto roundTrip = fxParse(fx::effectToJson(definition).dump().c_str());
    CHECK(roundTrip.model.source == definition.model.source);
    CHECK(!definition.model.castShadow && !roundTrip.model.castShadow);
    CHECK(roundTrip.model.materials[0].blend=="additive");
    CHECK(roundTrip.model.materials.size() == 1 && roundTrip.model.materials[0].textures.size() == 2);
    fx::ParticleSystem ps;
    CHECK(ps.init(nullptr));
    const auto id = ps.define("aura",roundTrip);
    const auto handle = ps.play(id,{2,3,4});
    CHECK(handle.valid());
    std::vector<fx::ParticleSystem::ModelInstance> models;
    ps.update(.1f);
    ps.move(handle,{4,5,6});
    ps.modelInstances(models);
    CHECK(models.size() == 1);
    if (!models.empty()) {
        CHECK(models[0].handle == handle && models[0].time > 0);
        CHECK(models[0].world.at(0,3) == 4 && models[0].world.at(1,3) == 5);
    }
    ps.stop(handle);
    ps.modelInstances(models);
    CHECK(models.empty());
    definition.model.loop=false;
    const auto shot=ps.play(ps.define("shot",definition),{});
    CHECK(shot.valid());
    for (int i=0;i<12;++i) ps.update(.05f);
    CHECK(!ps.alive(shot));
}

TEST(fx_chain_jump_retains_both_endpoints_after_tick_and_expires) {
    auto sim = makeSimJson(R"({"types":{"unit":{}}})", flatMap(12,12,""));
    fx::ParticleSystem ps;
    CHECK(ps.init(nullptr));
    game::GameFx bridge;
    CHECK(bridge.init(ps, mod(*sim).rules(), Json::parse(R"({"events":{"chainJump":{"mode":"beam","scale":2,"height":1,"lifetime":0.25}}})")));
    CHECK(bridge.warnings().empty());
    sim->addSystem("test.chain.presentation", [](Simulation& s) {
        SimEvent jump{game::kEvChainJump};
        jump.pos = {Fixed::fromInt(8), {}, Fixed::fromInt(7)};
        jump.chain = std::make_shared<ChainJumpPresentation>(ChainJumpPresentation{{Fixed::fromInt(2), {}, Fixed::fromInt(3)}, -1});
        s.emit(jump);
    });
    bridge.attach(*sim, 0);
    sim->step();
    bridge.update(*sim, nullptr);
    CHECK(bridge.chainLinks().size() == 1);
    const auto link = bridge.chainLinks().front();
    CHECK(link.beam && link.scale == 2 && link.from.x == 2 && link.from.y == 1 && link.from.z == 3);
    CHECK(link.to.x == 8 && link.to.y == 1 && link.to.z == 7);
    bridge.update(*sim, nullptr, .125f);
    CHECK(bridge.chainLinks().size() == 1);
    bridge.update(*sim, nullptr, .125f);
    CHECK(bridge.chainLinks().empty());
}

TEST(fx_budget_config_limits_particles_and_counts_skipped_events) {
    auto sim = makeSimJson(R"({"types":{"unit":{}}})", flatMap(12,12,""));
    fx::ParticleSystem ps;
    ps.setQuality(fx::FxQuality::High);
    CHECK(ps.init(nullptr));
    game::GameFx bridge;
    const Json bank = Json::parse(R"({"limits":{"combatPerFrame":2,"particles":{"high":5,"low":1}}})");
    CHECK(bridge.init(ps, mod(*sim).rules(), bank) && bridge.warnings().empty());
    const int effect = ps.define("burst", fxParse(R"({"emitters":[{"burst":20,"life":2,"speed":0}]})"));
    CHECK(ps.play(effect, {}).valid());
    ps.update(.01f);
    CHECK(ps.stats().particles == 5 && ps.stats().dropped > 0);
    ps.setQuality(fx::FxQuality::Low);
    ps.update(.01f);
    CHECK(ps.stats().particles == 1);
    sim->addSystem("test.budget.events", [](Simulation& s) {
        for (int i = 0; i < 4; ++i) s.emit({game::kEvHit});
        s.emit({game::kEvMiss});
        s.emit({game::kEvWave});
    });
    bridge.attach(*sim, 0);
    sim->step();
    bridge.update(*sim, nullptr);
    CHECK(bridge.skippedCombatEvents() == 3);
    sim->step();
    bridge.update(*sim, nullptr);
    CHECK(bridge.skippedCombatEvents() == 6);
    bridge.detach();
    CHECK(bridge.init(ps, mod(*sim).rules(), Json::parse(R"({"limits":{"combatPerFrame":0,"particles":{"low":0}}})")));
    bridge.attach(*sim, 0);
    sim->step();
    bridge.update(*sim, nullptr);
    ps.update(.01f);
    CHECK(bridge.skippedCombatEvents() == 5 && ps.stats().particles == 0);
    bridge.detach();
    CHECK(bridge.init(ps, mod(*sim).rules(), Json::parse(R"({"limits":{"particles":{"low":-2},"combatPerFrame":1.5}})")));
    CHECK(bridge.warnings().size() == 2);
    bridge.attach(*sim, 0);
    sim->step();
    bridge.update(*sim, nullptr);
    CHECK(bridge.skippedCombatEvents() == 0);
    bridge.detach();
}

TEST(fx_attached_trail_follows_and_stops) {
    fx::ParticleSystem ps;
    ps.setQuality(fx::FxQuality::High);
    ps.init(nullptr);
    int id = ps.define("trail", fxParse(R"({"emitters": [{ "perMeter": 10, "loop": true, "life": 0.5, "speed": 0 }]})"));
    fx::FxHandle h = ps.play(id, {0, 1, 0});
    CHECK(h.valid() && ps.playing(h));
    for (int i = 1; i <= 10; ++i) { ps.move(h, {float(i), 1, 0}); ps.update(0.01f); }
    CHECK(ps.stats().particles >= 99 && ps.stats().particles <= 101);   // 10 m x 10 per metre, wherever the frames fall
    ps.stop(h);
    ps.update(0.01f);
    CHECK(!ps.playing(h));
    for (int i = 0; i < 60; ++i) ps.update(0.02f);
    CHECK(ps.stats().particles == 0);
    CHECK(ps.effect("missing") < 0 && !ps.errors().empty());
}

TEST(fx_offscreen_one_shots_are_not_spawned) {
    fx::ParticleSystem ps;
    ps.setQuality(fx::FxQuality::High);
    ps.init(nullptr);
    int id = ps.define("puff", fxParse(R"({"emitters": [{ "burst": 5, "life": 1, "speed": 1 }]})"));
    render::Camera cam;
    cam.target = {50, 0, 50};
    ps.setView(cam, cam.proj(16.0f / 9.0f, false) * cam.view(), 1600, 900);
    CHECK(ps.play(id, {50, 0, 50}).valid());
    CHECK(!ps.play(id, {50, 0, 140}).valid());   // behind the camera
    CHECK(!ps.play(id, {400, 0, 50}).valid());   // far off to the side
    CHECK(ps.stats().culled == 2);
}

TEST(fx_sample_games_have_valid_effects) {
    for (std::string g : {"skirmish", "mushrooms"}) {
        const std::string dir = "templates/" + g + "/";
        fx::ParticleSystem ps;
        ps.init(nullptr);
        ps.setFileReader([&](const std::string& p, std::string& out) { out = readSource(dir + p); return !out.empty(); });
        game::Rules rules = game::loadRules(Json::parse(readSource(dir + "rules.json")));
        game::GameFx bridge;
        std::string err;
        CHECK(bridge.init(ps, rules, Json::parse(readSource(dir + "fx/fx.json")), &err));
        for (auto& w : bridge.warnings()) std::printf("    %s: %s\n", g.c_str(), w.c_str());
        CHECK(bridge.warnings().empty());
        for (auto& entry : std::filesystem::directory_iterator(std::string(AIVERSE_TEMPLATES_DIR) + "/" + g + "/fx")) {
            if (!entry.is_regular_file()) continue;   // fx/gpu/ holds SpectraFX GPU assets, not ParticleSystem effects
            const std::string name = entry.path().stem().string();
            if (name == "fx") continue;
            CHECK(ps.effect(name) >= 0);
        }
        for (auto& e : ps.errors()) std::printf("    %s\n", e.c_str());
        CHECK(ps.errors().empty());
    }
}

TEST(fx_aiverse_events_keep_sim_deterministic) {
    // Same bot match with and without effects: identical checksums, and effects actually played.
    const std::string dir = "templates/skirmish/";
    Json rulesJson = Json::parse(readSource(dir + "rules.json"));
    Json map = Json::parse(readSource(dir + "maps/valley.json"));
    Json bank = Json::parse(readSource(dir + "fx/fx.json"));
    game::Rules rules = game::loadRules(rulesJson);
    auto play = [&](bool withFx, int& played) {
        fx::ParticleSystem ps;
        ps.setQuality(fx::FxQuality::Low);
        ps.init(nullptr);
        ps.setFileReader([&](const std::string& p, std::string& out) { out = readSource(dir + p); return !out.empty(); });
        game::GameFx bridge;
        if (withFx) bridge.init(ps, rules, bank);
        SimConfig cfg;
        cfg.seed = 11;
        Simulation sim(cfg, std::make_unique<game::GameCore>());
        sim.setup(rulesJson, map);
        std::vector<game::ComputerPlayer> bots;
        for (auto& p : sim.players()) bots.emplace_back(p.slot, 11);
        if (withFx) bridge.attach(sim, 0);
        for (int t = 0; t < 20 * 240 && sim.result() == 0; ++t) {
            for (auto& b : bots) b.update(sim);
            sim.step();
            if (t % 2) continue;   // two ticks per frame: the collector keeps both ticks' events
            bridge.update(sim, nullptr);
            ps.update(0.1f);
        }
        played = bridge.played();
        bridge.detach();
        return sim.checksum();
    };
    int none = 0, some = 0;
    const uint64_t without = play(false, none), with = play(true, some);
    CHECK(without == with);
    CHECK(none == 0 && some > 20);   // first four minutes of a bot match: deaths, hits, buildings
}

// ------------------------------------------------------------------ abilities and effects


TEST(fx_projectile_homing_arc_collide) {
    {   // homing rocket: damage arrives after the flight, not at once
        auto sim = fxSim(kFxRules, dummy(13, 10));
        Entity mage = findType(*sim, "mage", 1);
        castAbility(*sim, mage, 0, unitAt(*sim, Fixed::fromInt(13), Fixed::fromInt(10)), {});
        bool launched = false;
        for (int i = 0; i < 12; ++i) { sim->step(); for (auto& ev : sim->events()) if (ev.type == game::kEvProjectileLaunch) launched = true; }
        CHECK(launched);
        CHECK(hpAt(*sim, 13, 10) == Fixed::fromInt(1000));
        run(*sim, 2.5);
        CHECK(hpAt(*sim, 13, 10) == Fixed::fromInt(960));
    }
    {   // ballistic mortar: splash with falloff around the impact point
        auto sim = fxSim(kFxRules, dummy(12, 10) + dummy(13.5, 10));
        castAbility(*sim, findType(*sim, "mage", 1), 1, kNullEntity, P(12, 10));
        bool high = false;
        for (int i = 0; i < 40; ++i) { sim->step(); sim->world().each<game::Projectile, Transform>([&](Entity, game::Projectile&, Transform& t) { if (t.pos.y > Fixed::fromInt(1)) high = true; }); }
        CHECK(high);                                                      // it flew an arc
        CHECK(hpAt(*sim, 12, 10) == Fixed::fromInt(970));
        Fixed far = sim->world().get<game::Unit>(unitAt(*sim, Fixed::fromRatio(27, 2), Fixed::fromInt(10))).hp;
        CHECK(far > Fixed::fromInt(970) && far < Fixed::fromInt(1000));   // less at the edge
    }
    {   // colliding lance hits the first enemy on its way
        auto sim = fxSim(kFxRules, dummy(9, 10) + dummy(12, 10));
        castAbility(*sim, findType(*sim, "mage", 1), 2, kNullEntity, P(15, 10));
        run(*sim, 2);
        CHECK(hpAt(*sim, 9, 10) == Fixed::fromInt(975));
        CHECK(hpAt(*sim, 12, 10) == Fixed::fromInt(1000));
    }
}

TEST(fx_delayed_area_channel_chain_cone_windup) {
    {   // artillery: a marker, then the hit after the delay
        auto sim = fxSim(kFxRules, dummy(15, 10));
        castAbility(*sim, findType(*sim, "mage", 1), 3, kNullEntity, P(15, 10));
        bool marker = false;
        for (int i = 0; i < 30; ++i) { sim->step(); for (auto& ev : sim->events()) if (ev.type == game::kEvAreaStart) marker = true; }
        CHECK(marker && hpAt(*sim, 15, 10) == Fixed::fromInt(1000));
        run(*sim, 1.2);
        CHECK(hpAt(*sim, 15, 10) == Fixed::fromInt(940));
        CHECK(sim->world().count<game::Area>() == 0);
    }
    {   // channel: ticks while channelling; a stun interrupts it
        auto sim = fxSim(kFxRules, dummy(9, 10));
        Entity mage = findType(*sim, "mage", 1);
        castAbility(*sim, mage, 4, unitAt(*sim, Fixed::fromInt(9), Fixed::fromInt(10)), {});
        run(*sim, 3.5);
        Fixed full = Fixed::fromInt(1000) - hpAt(*sim, 9, 10);
        CHECK(full >= Fixed::fromInt(60) && full <= Fixed::fromInt(70));
        auto sim2 = fxSim(kFxRules, dummy(9, 10));
        Entity m2 = findType(*sim2, "mage", 1);
        castAbility(*sim2, m2, 4, unitAt(*sim2, Fixed::fromInt(9), Fixed::fromInt(10)), {});
        run(*sim2, 1.1);
        sim2->world().get<game::Buffs>(m2).stunUntil = sim2->tick() + 10;
        run(*sim2, 2.5);
        Fixed cut = Fixed::fromInt(1000) - hpAt(*sim2, 9, 10);
        CHECK(cut > Fixed{} && cut <= Fixed::fromInt(30));
    }
    {   // chain lightning: 80, 40, 20, 10 and nothing beyond the jump radius
        auto sim = fxSim(kFxRules, dummy(9, 10) + dummy(11, 10) + dummy(13, 10) + dummy(15, 10) + dummy(25, 10));
        castAbility(*sim, findType(*sim, "mage", 1), 5, unitAt(*sim, Fixed::fromInt(9), Fixed::fromInt(10)), {});
        run(*sim, 0.5);
        CHECK(hpAt(*sim, 9, 10) == Fixed::fromInt(920) && hpAt(*sim, 11, 10) == Fixed::fromInt(960));
        CHECK(hpAt(*sim, 13, 10) == Fixed::fromInt(980) && hpAt(*sim, 15, 10) == Fixed::fromInt(990));
        CHECK(hpAt(*sim, 25, 10) == Fixed::fromInt(1000));
    }
    {   // cone: in front only
        auto sim = fxSim(kFxRules, dummy(8, 10) + dummy(8, 13) + dummy(2, 10));
        castAbility(*sim, findType(*sim, "mage", 1), 6, kNullEntity, P(10, 10));
        run(*sim, 0.5);
        CHECK(hpAt(*sim, 8, 10) == Fixed::fromInt(980));
        CHECK(hpAt(*sim, 8, 13) == Fixed::fromInt(1000) && hpAt(*sim, 2, 10) == Fixed::fromInt(1000));
    }
    {   // windup: nothing before the cast time, then the hit; backswing keeps the caster busy
        auto sim = fxSim(kFxRules, dummy(9, 10));
        Entity mage = findType(*sim, "mage", 1);
        castAbility(*sim, mage, 7, unitAt(*sim, Fixed::fromInt(9), Fixed::fromInt(10)), {});
        bool windup = false;
        for (int i = 0; i < 12; ++i) { sim->step(); for (auto& ev : sim->events()) if (ev.type == game::kEvCastStart) windup = true; }
        CHECK(windup && hpAt(*sim, 9, 10) == Fixed::fromInt(1000));
        run(*sim, 0.8);
        CHECK(hpAt(*sim, 9, 10) == Fixed::fromInt(950));
        CHECK(sim->world().get<game::AbilityState>(mage).busyUntil > sim->tick());
    }
}


TEST(fx_statuses_dot_hot_mods_flags) {
    auto sim = fx2(dummy(10, 10) + dummy(20, 10, 1) + dummy(30, 5, 1));
    World& w = sim->world();
    auto& m = mod(*sim);
    Entity foe = unitAt(*sim, Fixed::fromInt(10), Fixed::fromInt(10)), mine = unitAt(*sim, Fixed::fromInt(20), Fixed::fromInt(10));
    for (int k = 0; k < 4; ++k) { cast(*sim, 1, "poison", P(10, 10)); sim->step(); }
    run(*sim, 0.2);
    auto& st = w.get<game::Statuses>(foe).list;
    CHECK(st.size() == 1 && st[0].stacks == 3);                           // stacks capped at 3
    run(*sim, 2.05);
    CHECK(w.get<game::Unit>(foe).hp == Fixed::fromInt(970));              // 2 ticks x 15
    w.get<game::Unit>(mine).hp = Fixed::fromInt(500);
    cast(*sim, 1, "regen", P(20, 10));
    run(*sim, 3.5);
    CHECK(w.get<game::Unit>(mine).hp == Fixed::fromInt(530));             // HoT 3 x 10
    cast(*sim, 1, "frost", P(10, 10));
    run(*sim, 0.2);
    CHECK(m.stat(*sim, foe, game::Stat::Speed) == Fixed::fromInt(1));     // slowed by half
    cast(*sim, 2, "root", P(20, 10));
    run(*sim, 0.2);
    Vec3 before = w.get<Transform>(mine).pos;
    Command mv; mv.player = 1; mv.type = game::kCmdMove; mv.units = {mine}; mv.point = P(25, 10);
    sim->submit(mv);
    run(*sim, 1);
    CHECK((w.get<Transform>(mine).pos - before).xz().length() < Fixed::fromRatio(1, 10));  // rooted
    run(*sim, 3);
    CHECK(w.get<Transform>(mine).pos.x > before.x + Fixed::fromInt(2));   // free again
    // dispel only what enemies cast: the own shield stays, the enemy frost goes
    Entity far = unitAt(*sim, Fixed::fromInt(30), Fixed::fromInt(5));
    cast(*sim, 1, "shield", P(30, 5));
    cast(*sim, 2, "frost", P(30, 5));
    run(*sim, 0.3);
    CHECK(w.get<game::Statuses>(far).list.size() == 2);
    cast(*sim, 1, "cleanse", P(30, 5));
    run(*sim, 0.3);
    CHECK(w.get<game::Statuses>(far).list.size() == 1 && m.rules().statuses[w.get<game::Statuses>(far).list[0].def].id == "shielded");
    // the shield absorbs 50 damage, then breaks
    m.dealDamage(*sim, far, Fixed::fromInt(30), 0, kNullEntity, 2);
    CHECK(w.get<game::Unit>(far).hp == Fixed::fromInt(1000));
    m.dealDamage(*sim, far, Fixed::fromInt(30), 0, kNullEntity, 2);
    CHECK(w.get<game::Unit>(far).hp == Fixed::fromInt(990));
    // invulnerable
    cast(*sim, 1, "stone", P(30, 5));
    run(*sim, 0.2);
    m.dealDamage(*sim, far, Fixed::fromInt(100), 0, kNullEntity, 2);
    CHECK(w.get<game::Unit>(far).hp == Fixed::fromInt(990));
}

TEST(fx_silence_disarm_invisibility_lifesteal_onhit) {
    auto sim = fx2(dummy(6, 10, 1, "hero") + dummy(10, 10, 2, "archer") + dummy(13, 10) + dummy(30, 10, 1, "archer") + dummy(34, 10, 2));
    World& w = sim->world();
    auto& m = mod(*sim);
    Entity hero = findType(*sim, "hero", 1);
    Entity archer = unitAt(*sim, Fixed::fromInt(10), Fixed::fromInt(10));
    cast(*sim, 2, "silence", P(6, 10));
    run(*sim, 0.2);
    CHECK(!m.canCast(*sim, hero, 0));
    run(*sim, 3.2);
    CHECK(m.canCast(*sim, hero, 0));
    // the enemy archer shoots the hero; its arrows poison
    bool poisoned = false;
    for (int i = 0; i < 60 && !poisoned; ++i) {
        sim->step();
        for (auto& in : w.get<game::Statuses>(hero).list) if (m.rules().statuses[in.def].id == "poison") poisoned = true;
    }
    CHECK(poisoned);
    // disarm: no more shots
    cast(*sim, 1, "disarm", P(10, 10));
    run(*sim, 0.3);
    bool shot = false;
    for (int i = 0; i < 40; ++i) { sim->step(); for (auto& ev : sim->events()) if (ev.type == game::kEvAttack && ev.a == archer) shot = true; }
    CHECK(!shot);
    // cloak: an enemy archer next to it doesn't see it as a target
    Entity mine = findType(*sim, "archer", 1);
    Entity sneaky = unitAt(*sim, Fixed::fromInt(34), Fixed::fromInt(10));
    (void)sneaky;
    cast(*sim, 1, "cloak", P(30, 10));
    run(*sim, 0.3);
    w.get<game::Combat>(mine).target = kNullEntity;
    // vampiric archer heals from its hits
    w.get<game::Unit>(mine).hp = Fixed::fromInt(200);
    cast(*sim, 1, "vamp", P(30, 10));
    run(*sim, 3);
    CHECK(w.get<game::Unit>(mine).hp > Fixed::fromInt(200));
    // invisible units can't be acquired by enemies
    Entity foeArcher = archer;
    w.get<Transform>(foeArcher).pos = P(27, 10);
    run(*sim, 0.5);
    CHECK(w.get<game::Combat>(foeArcher).target != mine);
}

TEST(fx_knockback_summon_teleport_resource_burn_reveal) {
    auto sim = fx2(dummy(10, 10) + dummy(12, 10) + dummy(35, 15, 1) + dummy(36, 15, 1));
    World& w = sim->world();
    auto& m = mod(*sim);
    Entity a = unitAt(*sim, Fixed::fromInt(12), Fixed::fromInt(10));
    cast(*sim, 1, "stomp", P(10, 10));
    run(*sim, 0.2);
    CHECK(w.get<Transform>(a).pos.x > Fixed::fromInt(14));                   // pushed away
    cast(*sim, 1, "pull", P(5, 10));
    run(*sim, 0.2);
    CHECK(w.get<Transform>(a).pos.x < Fixed::fromInt(13));                   // pulled in
    for (int k = 0; k < 3; ++k) { cast(*sim, 1, "wolves", P(20, 5)); run(*sim, 0.2); }
    CHECK(countType(*sim, "wolf", 1) == 3);                                  // summon limit
    cast(*sim, 1, "recall", P(20, 18));
    run(*sim, 0.2);
    CHECK(dist2DTest(w.get<Transform>(unitAt(*sim, Fixed::fromInt(20), Fixed::fromInt(18))).pos, P(20, 18)) < Fixed::fromInt(2));
    CHECK(w.get<Owner>(unitAt(*sim, Fixed::fromInt(35), Fixed::fromInt(15))).player != 1 || dist2DTest(w.get<Transform>(unitAt(*sim, Fixed::fromInt(35), Fixed::fromInt(15))).pos, P(35, 15)) > Fixed::fromInt(3));
    Fixed g1 = stockOf(*sim, 1, "gold"), g2 = stockOf(*sim, 2, "gold");
    cast(*sim, 1, "tithe", P(1, 1));
    run(*sim, 0.2);
    cast(*sim, 1, "rob", P(1, 1));
    run(*sim, 0.2);
    CHECK(stockOf(*sim, 1, "gold") == g1 + Fixed::fromInt(90) && stockOf(*sim, 2, "gold") == g2 - Fixed::fromInt(40));
    Entity foe = unitAt(*sim, Fixed::fromInt(10), Fixed::fromInt(10));
    Fixed hp = w.get<game::Unit>(foe).hp;
    cast(*sim, 1, "burn", w.get<Transform>(foe).pos);
    run(*sim, 0.2);
    CHECK(w.get<game::Unit>(foe).energy < Fixed::fromInt(50) && w.get<game::Unit>(foe).hp < hp - Fixed::fromInt(50));
    CHECK(!m.isVisible(*sim, 1, P(5, 3)));
    cast(*sim, 1, "flare", P(5, 3));
    run(*sim, 0.5);
    CHECK(m.isVisible(*sim, 1, P(5, 3)));
    run(*sim, 5);
    CHECK(!m.isVisible(*sim, 1, P(5, 3)));
}

TEST(fx_unit_ability_charges_levels_requires_smart) {
    auto sim = fx2(dummy(6, 10, 1, "hero") + dummy(9, 10) + dummy(7, 13, 1) + dummy(3, 3, 1, "school"));
    World& w = sim->world();
    auto& m = mod(*sim);
    Entity hero = findType(*sim, "hero", 1), foe = unitAt(*sim, Fixed::fromInt(9), Fixed::fromInt(10));
    for (int k = 0; k < 3; ++k) { castAbility(*sim, hero, 0, foe, {}); run(*sim, 0.3); }
    CHECK(w.get<game::Unit>(foe).hp == Fixed::fromInt(980));               // two charges, the third cast fails
    CHECK(!m.canCast(*sim, hero, 1));                                     // needs the tech
    Command r; r.player = 1; r.type = game::kCmdResearch; r.units = {findType(*sim, "school", 1)}; r.param = m.rules().findTech("lore");
    sim->submit(r);
    run(*sim, 1.5);
    CHECK(m.canCast(*sim, hero, 1));
    w.get<game::Hero>(hero).level = 2;                                    // level 2 table: 30 damage
    run(*sim, 6.5);
    castAbility(*sim, hero, 0, foe, {});
    run(*sim, 0.3);
    CHECK(w.get<game::Unit>(foe).hp == Fixed::fromInt(950));
    // smart autocast heals the most wounded ally
    Entity hurt = unitAt(*sim, Fixed::fromInt(7), Fixed::fromInt(13));
    w.get<game::Unit>(hurt).hp = Fixed::fromInt(300);
    run(*sim, 1);
    CHECK(w.get<game::Unit>(hurt).hp == Fixed::fromInt(400));
    // energy regen stat from a status
    Fixed e0 = w.get<game::Unit>(hurt).energy;
    cast(*sim, 1, "focus", w.get<Transform>(hurt).pos);
    run(*sim, 2);
    CHECK(w.get<game::Unit>(hurt).energy >= e0 + Fixed::fromInt(5));
}
