// engine/world/TerrainBrush.h: the shared brush kernel is bit-identical to the editor code it was moved from
// (frozen copy in terrain_brush_legacy.h), touches only its rect, and terrain scatter / terrain patch helpers
// (TerrainScatter.h, livepatch TerrainPatch.h) are deterministic and bounded.
#include "engine/world/TerrainBrush.h"
#include "engine/world/TerrainScatter.h"
#include "engine/livepatch/TerrainPatch.h"
#include "terrain_brush_legacy.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

namespace tb = aiverse::world::terrain_brush;
namespace tl = terrain_brush_legacy;

static uint64_t rng = 0x9e3779b97f4a7c15ull;
static uint32_t next() { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return uint32_t(rng); }
static float frand(float lo, float hi) { return lo + (hi - lo) * float(next() % 100000) / 100000.0f; }

static void sculptParity() {
    tl::LegacyMap m;
    m.w = 20; m.h = 14; m.detailScale = 4;
    const int SW = m.w * 4 + 1, SH = m.h * 4 + 1;
    m.detail.resize(size_t(SW) * size_t(SH));
    for (auto& v : m.detail) v = int16_t(int(next() % 400) - 200);
    std::vector<int16_t> grid = m.detail;
    const auto stamp = tb::builtinStamp("dunes", 5);
    const tb::Stamp image{stamp.data(), 64, 64};
    int dabs = 0;
    for (int round = 0; round < 40; ++round)
        for (int op = 0; op < 8; ++op) {
            tb::Dab d;
            d.op = tb::Op(op);
            d.x = frand(-2, 22); d.z = frand(-2, 16); d.radius = frand(0.1f, 5); d.strength = frand(-1, 3);
            d.hardness = frand(0, 1); d.angle = frand(-3, 3); d.seed = next();
            const auto r = tl::detailDab(m, tl::Sculpt(op), d.x, d.z, d.radius, d.strength, d.hardness, d.seed, &stamp, 64, 64, d.angle);
            const auto q = tb::applyDab({grid.data(), SW, SH, 4}, d, &image);
            if (!q.empty()) assert(q.i0 == r.i0 && q.j0 == r.j0 && q.i1 == r.i1 && q.j1 == r.j1);
            assert(std::memcmp(grid.data(), m.detail.data(), grid.size() * 2) == 0);
            ++dabs;
        }
    std::printf("terrain_brush: %d dabs bit-identical to the frozen editor kernel\n", dabs);
}

static void splatParity() {
    tl::LegacyMap m;
    m.w = 12; m.h = 9; m.detailScale = 2;
    const int SW = 25, SH = 19;
    m.detailSplat.resize(size_t(SW) * size_t(SH) * 4);
    for (auto& v : m.detailSplat) v = uint8_t(next());
    std::vector<uint8_t> grid = m.detailSplat;
    for (int s = 0; s < 200; ++s) {
        const float x = frand(-1, 13), z = frand(-1, 10), radius = frand(0.1f, 4), strength = frand(-0.5f, 1.5f), hardness = frand(0, 1);
        const int layer = int(next() % 4);
        tl::paintSplat(m, x, z, radius, layer, strength, hardness);
        tb::paintSplat({grid.data(), SW, SH, 2}, x, z, radius, layer, strength, hardness);
        assert(grid == m.detailSplat);
    }
    std::printf("terrain_brush: 200 splat dabs bit-identical\n");
}

static void rectOnly() {
    const int SW = 41, SH = 41;
    std::vector<int16_t> g(size_t(SW * SH), 100), before = g;
    tb::Dab d;
    d.op = tb::Op::Raise; d.x = 5; d.z = 5; d.radius = 2; d.strength = 1;
    const auto r = tb::applyDab({g.data(), SW, SH, 4}, d);
    for (int j = 0; j < SH; ++j)
        for (int i = 0; i < SW; ++i)
            if (i < r.i0 || i > r.i1 || j < r.j0 || j > r.j1) assert(g[size_t(j * SW + i)] == before[size_t(j * SW + i)]);
    assert(g[size_t(20 * SW + 20)] == 100 + 16);   // centre: +1 world unit = 16 steps
    tb::Op op;
    assert(tb::parseOp("erode", op) && op == tb::Op::Erode && !tb::parseOp("melt", op));
}

static void scatterRules() {
    namespace ts = aiverse::world::terrain_scatter;
    ts::Settings s;
    s.x = 50; s.z = 50; s.radius = 10; s.densityPer100 = 40; s.minSpacing = 1.5f; s.seed = 9;
    s.maxSlopeDeg = 30; s.minHeight = -1000; s.maxHeight = 1000; s.scaleMin = 0.8f; s.scaleMax = 1.2f; s.randomYaw = true;
    auto flat = [](float, float) { return 0.0f; };
    const auto a = ts::scatter(s, flat), b = ts::scatter(s, flat);
    assert(!a.empty() && a.size() == b.size());
    for (size_t i = 0; i < a.size(); ++i) {
        assert(a[i].x == b[i].x && a[i].z == b[i].z && a[i].yawDeg == b[i].yawDeg && a[i].scale == b[i].scale);
        assert(std::hypot(a[i].x - 50, a[i].z - 50) <= 10.0f);
        assert(a[i].scale >= 0.8f && a[i].scale <= 1.2f && a[i].yawDeg >= 0 && a[i].yawDeg < 360);
        for (size_t j = 0; j < i; ++j) assert(std::hypot(a[i].x - a[j].x, a[i].z - a[j].z) >= 1.5f - 1e-4f);
    }
    // about 40 per 100 square units over pi * 100 square units, thinned by the spacing
    assert(a.size() > 20 && a.size() <= size_t(ts::kMaxPerDab));
    // a 45 degree slope everywhere rejects every candidate at max 30 degrees
    auto steep = [](float x, float) { return x; };
    assert(ts::scatter(s, steep).empty());
    // height band
    s.minHeight = 5; assert(ts::scatter(s, flat).empty());
    // existing objects keep their distance
    s.minHeight = -1000;
    std::vector<std::pair<float, float>> existing{{50, 50}};
    for (const auto& p : ts::scatter(s, flat, existing)) assert(std::hypot(p.x - 50, p.z - 50) >= 1.5f - 1e-4f);
    std::printf("terrain_brush: scatter deterministic, spaced, slope/height filtered (%zu objects)\n", a.size());
}

static void patchParse() {
    namespace lp = aiverse::livepatch;
    const std::string ok = R"({"strokes":[{"tool":"sculpt","op":"raise","points":[[3,4],[5,6]],"radius":2,"strength":0.5},
        {"tool":"paint","layer":2,"points":[[1,1]],"radius":3,"strength":0.8,"hardness":0.2}]})";
    std::string why;
    const auto c = lp::parseTerrainCandidate({reinterpret_cast<const uint8_t*>(ok.data()), ok.size()}, &why);
    assert(c && c->strokes.size() == 2 && c->strokes[0].points.size() == 2 && c->strokes[1].layer == 2);
    for (const char* bad : {R"({"strokes":[]})", R"({"strokes":[{"tool":"melt","points":[[1,1]]}]})",
                            R"({"strokes":[{"tool":"sculpt","op":"raise","points":[],"radius":2}]})",
                            R"({"strokes":[{"tool":"sculpt","op":"raise","points":[[1,1]],"radius":900}]})", "not json"}) {
        const std::string s = bad;
        assert(!lp::parseTerrainCandidate({reinterpret_cast<const uint8_t*>(s.data()), s.size()}, &why));
    }
    // apply on a detail copy, then the exact rollback copy is unchanged
    lp::TerrainState st;
    st.w = 10; st.h = 8; st.k = 4;
    st.heights.assign(size_t(41 * 33), 0);
    st.splat.assign(size_t(41 * 33) * 4, 0);
    for (size_t i = 0; i < st.splat.size(); i += 4) st.splat[i] = 255;
    const lp::TerrainState before = st;
    lp::TerrainState after = st;
    const auto rect = lp::applyTerrainCandidate(*c, after);
    assert(!rect.empty() && after.heights != before.heights && after.splat != before.splat);
    assert(before.heights == st.heights);
    std::printf("terrain_brush: LivePatch terrain payload parsed, applied on a copy, invalid payloads refused\n");
}

int main() {
    sculptParity();
    splatParity();
    rectOnly();
    scatterRules();
    patchParse();
    std::printf("terrain_brush PASS\n");
    return 0;
}
