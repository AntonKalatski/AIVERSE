// LIQUA CPU reference solver: rest stability, dam break, container bounds, determinism, both scalars.
#include "engine/fluid/Liqua.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace aiverse;
using namespace aiverse::fluid;

static int g_failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_failures; std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

template <class S>
static BasicLiquaParams<S> boxParams(int sizeTenths) {
    BasicLiquaParams<S> p;
    p.boxHi = {S::fromRatio(sizeTenths, 10), S::fromRatio(sizeTenths, 10), S::fromRatio(sizeTenths / 2, 10)};
    return p;
}

struct Stats { double meanX = 0, meanY = 0, maxY = 0, minX = 1e9, maxX = -1e9, maxSpeed = 0, maxDensity = 0, meanDensity = 0; bool finite = true; bool inside = true; };

template <class S>
static Stats stats(const BasicLiquaSolver<S>& s) {
    Stats st;
    const auto& c = s.constants();
    for (size_t i = 0; i < s.size(); ++i) {
        const auto& x = s.positions()[i];
        const auto& v = s.velocities()[i];
        const double px = x.x.toDouble(), py = x.y.toDouble(), pz = x.z.toDouble();
        if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz)) st.finite = false;
        if (x.x < c.lo.x || c.hi.x < x.x || x.y < c.lo.y || c.hi.y < x.y || x.z < c.lo.z || c.hi.z < x.z) st.inside = false;
        st.meanX += px; st.meanY += py; st.maxY = std::max(st.maxY, py);
        st.minX = std::min(st.minX, px); st.maxX = std::max(st.maxX, px);
        const double sp = std::sqrt(v.x.toDouble() * v.x.toDouble() + v.y.toDouble() * v.y.toDouble() + v.z.toDouble() * v.z.toDouble());
        st.maxSpeed = std::max(st.maxSpeed, sp);
    }
    for (size_t i = 0; i < s.densityRatio().size(); ++i) {
        const double d = s.densityRatio()[i].toDouble();
        st.maxDensity = std::max(st.maxDensity, d); st.meanDensity += d;
    }
    if (s.size()) { st.meanX /= double(s.size()); st.meanY /= double(s.size()); st.meanDensity /= double(s.size()); }
    return st;
}

template <class S>
static void testKernels(const char* mode) {
    const S one = S::fromInt(1);
    CHECK(liquaPoly6(S{}) == one, "%s poly6(0) == 1", mode);
    CHECK(liquaPoly6(one) == S{}, "%s poly6(1) == 0", mode);
    CHECK(liquaSpikyOverR(S{}, S::fromRatio(64, 7)) == S{}, "%s spiky(0) == 0", mode);
    const double d0 = liquaLatticeDensity(S::fromRatio(1, 2)).toDouble();
    CHECK(d0 > 3.0 && d0 < 12.0, "%s lattice density %f", mode, d0);
    BasicLiquaParams<S> bad; bad.iterations = 0;
    CHECK(!validLiquaParams(bad), "%s rejects zero iterations", mode);
    bad = {}; bad.boxHi = bad.boxLo;
    CHECK(!validLiquaParams(bad), "%s rejects empty box", mode);
    BasicLiquaSolver<S> s;
    CHECK(!s.addParticle({}), "%s add before configure refused", mode);
}

// A resting block settles without exploding or drifting: speeds die down and density stays near rest.
template <class S>
static void testRest(const char* mode) {
    BasicLiquaSolver<S> s;
    CHECK(s.configure(boxParams<S>(6)), "%s configure", mode);
    const uint32_t n = s.fillBox({S{}, S{}, S{}}, {S::fromRatio(6, 10), S::fromRatio(2, 10), S::fromRatio(3, 10)});
    CHECK(n == 288, "%s fill %u", mode, n);
    const double startMeanY = stats(s).meanY;
    for (int k = 0; k < 240; ++k) s.step();
    const Stats st = stats(s);
    CHECK(st.finite && st.inside, "%s rest finite/inside", mode);
    CHECK(st.maxSpeed < 2.0, "%s rest max speed %f kernel units/s", mode, st.maxSpeed);
    CHECK(st.maxDensity < 1.25, "%s rest max density ratio %f", mode, st.maxDensity);
    CHECK(std::fabs(st.meanY - startMeanY) < 0.1, "%s rest mean height %f -> %f", mode, startMeanY, st.meanY);
    std::printf("%s rest: n=%u meanY %.3f->%.3f maxSpeed %.3f maxDensity %.3f meanDensity %.3f\n", mode, n, startMeanY,
                st.meanY, st.maxSpeed, st.maxDensity, st.meanDensity);
}

// Dam break: a tall column in a corner collapses and spreads over the floor; nothing leaves the container.
template <class S>
static Stats testDamBreak(const char* mode, int steps) {
    BasicLiquaSolver<S> s;
    CHECK(s.configure(boxParams<S>(8)), "%s configure", mode);
    const uint32_t n = s.fillBox({S{}, S{}, S{}}, {S::fromRatio(2, 10), S::fromRatio(5, 10), S::fromRatio(4, 10)});
    const Stats st0 = stats(s);
    for (int k = 0; k < steps; ++k) s.step();
    const Stats st = stats(s);
    CHECK(st.finite && st.inside, "%s dam finite/inside", mode);
    CHECK(st.maxX > st0.maxX + 2.0, "%s dam spread maxX %f -> %f", mode, st0.maxX, st.maxX);
    CHECK(st.meanY < st0.meanY - 0.5, "%s dam fell meanY %f -> %f", mode, st0.meanY, st.meanY);
    std::printf("%s dam: n=%u meanY %.3f->%.3f maxX %.3f->%.3f maxSpeed %.3f\n", mode, n, st0.meanY, st.meanY, st0.maxX,
                st.maxX, st.maxSpeed);
    return st;
}

// Two runs from the same input give the same bits.
template <class S>
static void testDeterminism(const char* mode) {
    uint64_t h[2];
    for (int r = 0; r < 2; ++r) {
        BasicLiquaSolver<S> s;
        s.configure(boxParams<S>(6));
        s.fillBox({S{}, S{}, S{}}, {S::fromRatio(2, 10), S::fromRatio(3, 10), S::fromRatio(3, 10)});
        for (int k = 0; k < 60; ++k) s.step();
        h[r] = s.hash();
    }
    CHECK(h[0] == h[1], "%s hash %llx vs %llx", mode, (unsigned long long)h[0], (unsigned long long)h[1]);
}

// A jet: particles added with a velocity travel along it before gravity bends them down.
template <class S>
static void testJet(const char* mode) {
    BasicLiquaSolver<S> s;
    s.configure(boxParams<S>(10));
    const S speed = S::fromInt(2);
    for (int k = 0; k < 120; ++k) {
        if (k % 4 == 0)
            for (int a = 0; a < 3; ++a)
                s.addParticle({S::fromRatio(5, 100), S::fromRatio(50 + a * 4, 100), S::fromRatio(25, 100)}, {speed, S{}, S{}});
        s.step();
    }
    const Stats st = stats(s);
    CHECK(st.finite && st.inside, "%s jet finite/inside", mode);
    CHECK(st.maxX > 4.0, "%s jet reached x %f kernel units", mode, st.maxX);
}

// A cup: solid block with a cylindrical cavity, as an SDF. Liquid poured in stays in the cavity and never enters the
// solid; a stream dropped beside it piles up outside.
template <class S>
static BasicLiquaSdf<S> cupSdf(double cx, double cz) {
    BasicLiquaSdf<S> g;
    const double cell = 0.02;
    g.dims = {41, 21, 41};
    g.origin = {S::fromRatio(int64_t((cx - 0.4) * 1000), 1000), S{}, S::fromRatio(int64_t((cz - 0.4) * 1000), 1000)};
    g.cell = S::fromRatio(2, 100);
    g.values.resize(size_t(41) * 21 * 41);
    for (uint32_t z = 0; z < 41; ++z)
        for (uint32_t y = 0; y < 21; ++y)
            for (uint32_t x = 0; x < 41; ++x) {
                const double px = cx - 0.4 + x * cell, py = y * cell, pz = cz - 0.4 + z * cell;
                // box |x-cx|<=0.25, 0<=y<=0.3, |z-cz|<=0.25
                const double qx = std::fabs(px - cx) - 0.25, qy = std::fabs(py - 0.15) - 0.15, qz = std::fabs(pz - cz) - 0.25;
                const double ox = std::max(qx, 0.0), oy = std::max(qy, 0.0), oz = std::max(qz, 0.0);
                const double box = std::sqrt(ox * ox + oy * oy + oz * oz) + std::min(std::max(qx, std::max(qy, qz)), 0.0);
                // cavity: cylinder radius 0.18 around the y axis, from y = 0.06 up
                const double rr = std::sqrt((px - cx) * (px - cx) + (pz - cz) * (pz - cz)) - 0.18;
                const double cav = std::max(rr, 0.06 - py);
                const double d = std::max(box, -cav);
                g.values[x + 41 * (y + 21 * size_t(z))] = S::fromRatio(int64_t(std::llround(d * 100000)), 100000);
            }
    return g;
}

template <class S>
static void testCup(const char* mode) {
    BasicLiquaSolver<S> s;
    BasicLiquaParams<S> p;
    p.boxHi = {S::fromInt(1), S::fromRatio(6, 10), S::fromInt(1)};
    CHECK(s.configure(p), "%s cup configure", mode);
    CHECK(s.setSdf(cupSdf<S>(0.5, 0.5)), "%s cup sdf", mode);
    // Pour: a column above the cavity, and a stream beside the cup.
    const uint32_t inCup = s.fillBox({S::fromRatio(40, 100), S::fromRatio(10, 100), S::fromRatio(40, 100)},
                                     {S::fromRatio(60, 100), S::fromRatio(50, 100), S::fromRatio(60, 100)});
    for (int k = 0; k < 360; ++k) {
        if (k < 120 && k % 6 == 0)
            for (int a = 0; a < 4; ++a) s.addParticle({S::fromRatio(88, 100), S::fromRatio(50, 100), S::fromRatio(30 + a * 5, 100)});
        s.step();
    }
    const Stats st = stats(s);
    CHECK(st.finite && st.inside, "%s cup finite/inside", mode);
    double worstSolid = 1e9;
    uint32_t leaked = 0, outsideStream = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        S d; BasicVec3<S> n;
        if (s.sampleSdf(s.positions()[i], d, n)) worstSolid = std::min(worstSolid, d.toDouble());
        const auto w = s.worldPosition(i);
        const double rx = w.x.toDouble() - 0.5, rz = w.z.toDouble() - 0.5, r = std::sqrt(rx * rx + rz * rz);
        if (i < inCup && (r > 0.18 || w.y.toDouble() < 0.06)) ++leaked;
        if (i >= inCup && r < 0.18) ++outsideStream;
    }
    CHECK(worstSolid > 0.0, "%s cup: a particle is inside the solid (sdf %f kernel units)", mode, worstSolid);
    CHECK(leaked == 0, "%s cup: %u particles left the cavity", mode, leaked);
    CHECK(outsideStream == 0, "%s cup: %u stream particles got into the cavity", mode, outsideStream);
    std::printf("%s cup: %u in cup, %zu total, min sdf %.3f kernel units, maxSpeed %.3f\n", mode, inCup, s.size(), worstSolid, st.maxSpeed);
}

// Buoyancy: a light box floats at the surface, a heavy box sinks; the box is integrated here from the liquid's
// impulses plus gravity (stand-in for a physics engine body).
template <class S>
static double floatingBox(const char* mode, int densityKg, int steps) {
    BasicLiquaSolver<S> s;
    BasicLiquaParams<S> p;
    p.boxHi = {S::fromRatio(6, 10), S::fromRatio(6, 10), S::fromRatio(4, 10)};
    s.configure(p);
    s.fillBox({S{}, S{}, S{}}, {S::fromRatio(6, 10), S::fromRatio(25, 100), S::fromRatio(4, 10)});
    const double half = 0.07, mass = densityKg * (2 * half) * (2 * half) * (2 * half);
    double y = 0.40, vy = 0.0;
    const double dt = p.dt.toDouble(), g = -9.81;
    for (int k = 0; k < steps; ++k) {
        BasicLiquaBody<S> b;
        b.shape = LiquaShape::Box;
        b.center = {S::fromRatio(3, 10), S::fromRatio(int64_t(std::llround(y * 100000)), 100000), S::fromRatio(2, 10)};
        b.halfExtents = {S::fromRatio(7, 100), S::fromRatio(7, 100), S::fromRatio(7, 100)};
        s.setBodies({b});
        s.step();
        vy += g * dt + s.bodyImpulse(0).y.toDouble() / mass;
        vy *= 0.995;
        y += vy * dt;
        y = std::clamp(y, half, 0.6 - half);
    }
    const Stats st = stats(s);
    CHECK(st.finite && st.inside, "%s float box finite/inside", mode);
    std::printf("%s box %d kg/m^3: centre y %.3f m (water depth 0.25 m)\n", mode, densityKg, y);
    return y;
}

// Materials: honey and mud spread less than water; hot lava cools, freezes into a crust that no longer moves.
template <class S>
static double spread(LiquaPreset preset, int steps) {
    BasicLiquaSolver<S> s;
    BasicLiquaParams<S> p = boxParams<S>(8);
    p.materials[1] = liquaPreset<S>(preset);
    s.configure(p);
    s.fillBox({S{}, S{}, S{}}, {S::fromRatio(2, 10), S::fromRatio(4, 10), S::fromRatio(4, 10)}, 1);
    for (int k = 0; k < steps; ++k) s.step();
    return stats(s).meanX;
}

template <class S>
static void testMaterials(const char* mode) {
    const double water = spread<S>(LiquaPreset::Water, 120), honey = spread<S>(LiquaPreset::Honey, 120),
                 mud = spread<S>(LiquaPreset::Mud, 120);
    CHECK(honey < water - 0.5, "%s honey %f should spread less than water %f", mode, honey, water);
    CHECK(mud < water - 0.5, "%s mud %f should spread less than water %f", mode, mud, water);
    std::printf("%s mean x after 1 s (kernel units): water %.2f honey %.2f mud %.2f\n", mode, water, honey, mud);

    BasicLiquaSolver<S> s;
    BasicLiquaParams<S> p = boxParams<S>(8);
    p.materials[2] = liquaPreset<S>(LiquaPreset::Lava);
    p.materials[2].coolRate = S::fromInt(1);      // fast cooling for the test
    s.configure(p);
    s.fillBox({S{}, S{}, S{}}, {S::fromRatio(2, 10), S::fromRatio(3, 10), S::fromRatio(4, 10)}, 2, S::fromInt(1150));
    for (int k = 0; k < 120; ++k) s.step();
    size_t frozen = 0;
    for (size_t i = 0; i < s.size(); ++i) frozen += s.frozen(i);
    const auto before = s.positions();
    for (int k = 0; k < 10; ++k) s.step();
    bool still = true;
    for (size_t i = 0; i < s.size(); ++i) if (s.frozen(i) && !(s.positions()[i] == before[i])) still = false;
    CHECK(frozen == s.size(), "%s lava: %zu of %zu frozen after 1 s of fast cooling", mode, frozen, s.size());
    CHECK(still, "%s lava: frozen particles moved", mode);
    const double t = s.temperatures()[0].toDouble();
    CHECK(t < 700 && t > 20, "%s lava temperature %f", mode, t);
    std::printf("%s lava: %zu/%zu frozen, T0 %.1f C, crust still\n", mode, frozen, s.size(), t);
}

// A nozzle builds a column; a drain removes what reaches it.
template <class S>
static void testEmitDrain(const char* mode) {
    BasicLiquaSolver<S> s;
    s.configure(boxParams<S>(8));
    BasicLiquaEmitter<S> e;
    e.position = {S::fromRatio(10, 100), S::fromRatio(50, 100), S::fromRatio(20, 100)};
    e.velocity = {S::fromRatio(15, 10), S{}, S{}};
    uint32_t added = 0, drained = 0;
    for (int k = 0; k < 240; ++k) {
        added += s.emit(e);
        s.step();
        drained += s.drainBox({S::fromRatio(60, 100), S{}, S{}}, {S::fromRatio(80, 100), S::fromRatio(80, 100), S::fromRatio(40, 100)});
    }
    CHECK(added > 100, "%s emitted %u", mode, added);
    CHECK(drained > 10, "%s drained %u", mode, drained);
    CHECK(s.size() == added - drained, "%s count %zu vs %u - %u", mode, s.size(), added, drained);
    std::printf("%s emitter: %u added, %u drained, %zu left\n", mode, added, drained, s.size());
}


// Open volume ("bounds": "open"): no walls, hashed neighbour grid. A floor SDF (plane y = 0 over |x|,|z| <= 2 m)
// holds the liquid. (1) With the same particles and the walls far away, the open run equals a boxed run bit for
// bit in the fixed mode (hashed lists == dense lists). (2) A dam spreads past its box. (3) Liquid running off the
// floor's edge falls out of the limit and is removed.
template <class S>
static BasicLiquaSdf<S> floorSdf(int halfMetres) {
    BasicLiquaSdf<S> g;
    const uint32_t n = uint32_t(halfMetres * 20 + 1);   // 0.1 m cells
    g.dims = {n, 11, n};
    g.origin = {S::fromInt(-halfMetres), S::fromRatio(-5, 10), S::fromInt(-halfMetres)};
    g.cell = S::fromRatio(1, 10);
    g.values.resize(size_t(n) * 11 * n);
    for (uint32_t z = 0; z < n; ++z)
        for (uint32_t y = 0; y < 11; ++y)
            for (uint32_t x = 0; x < n; ++x) g.values[x + n * (y + 11 * size_t(z))] = S::fromRatio(int64_t(y) - 5, 10);
    return g;
}
template <class S>
static void fillDam(BasicLiquaSolver<S>& s) {
    const S step = s.params().spacing * s.params().h;
    for (int z = 0; z < 6; ++z)
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 6; ++x)
                s.addParticle({S::fromRatio(3, 100) + step * S::fromInt(x), S::fromRatio(3, 100) + step * S::fromInt(y),
                               S::fromRatio(3, 100) + step * S::fromInt(z)});
}
template <class S>
static void testOpen(const char* mode, bool exact) {
    BasicLiquaParams<S> boxed;
    boxed.boxLo = {S::fromInt(-3), S::fromInt(-1), S::fromInt(-3)};
    boxed.boxHi = {S::fromInt(3), S::fromInt(2), S::fromInt(3)};
    BasicLiquaParams<S> open = boxed;
    open.boxHi = {S::fromRatio(-27, 10), S::fromRatio(-7, 10), S::fromRatio(-27, 10)};   // a small anchor box
    open.open = true;
    open.limitLo = {S::fromInt(-3), S::fromInt(-1), S::fromInt(-3)};
    open.limitHi = {S::fromInt(3), S::fromInt(2), S::fromInt(3)};
    BasicLiquaSolver<S> a, b;
    CHECK(a.configure(boxed) && b.configure(open), "%s open configure", mode);
    CHECK(a.setSdf(floorSdf<S>(2)) && b.setSdf(floorSdf<S>(2)), "%s open sdf", mode);
    fillDam(a); fillDam(b);
    CHECK(b.neighborParams().origin[3] == 1, "%s open uses the hashed grid", mode);
    for (int i = 0; i < 120; ++i) { a.step(); b.step(); }
    if (exact) CHECK(a.hash() == b.hash(), "%s open == boxed with far walls: %llx vs %llx", mode,
                     (unsigned long long)a.hash(), (unsigned long long)b.hash());
    double maxX = -1e9, minY = 1e9;
    for (size_t i = 0; i < b.size(); ++i) {
        const auto w = b.worldPosition(i);
        maxX = std::max(maxX, w.x.toDouble()); minY = std::min(minY, w.y.toDouble());
    }
    CHECK(maxX > -2.7 + 0.3, "%s open dam spread past its box: max x %f", mode, maxX);
    CHECK(minY > -0.02, "%s open liquid stays on the floor: min y %f", mode, minY);
    // run off the floor's edge: a block placed at x 1.9 flows over x = 2 and falls below the limit
    BasicLiquaParams<S> edge = open;
    edge.limitLo.y = S::fromRatio(-5, 10);
    edge.boxLo.y = S::fromRatio(-5, 10); edge.boxHi.y = S::fromRatio(-2, 10);
    BasicLiquaSolver<S> c;
    CHECK(c.configure(edge) && c.setSdf(floorSdf<S>(2)), "%s edge configure", mode);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            c.addParticle({S::fromRatio(19, 10) + S::fromRatio(5 * x, 100), S::fromRatio(5 + 5 * y, 100), S{}}, {S::fromInt(2), S{}, S{}});
    const size_t before = c.size();
    uint32_t lost = 0;
    for (int t = 0; t < 120; ++t) { c.step(); lost += c.removeOutsideLimit(); }
    CHECK(lost > before / 2, "%s edge: %u of %zu particles fell off and were removed", mode, lost, before);
    CHECK(c.size() + lost == before, "%s edge: count %zu + %u == %zu", mode, c.size(), lost, before);
    BasicLiquaParams<S> bad = open;
    bad.limitHi.x = S::fromRatio(-28, 10);   // the limit must contain the box
    CHECK(!validLiquaParams(bad), "%s open: a limit inside the box is refused", mode);
}

int main() {
    testKernels<Fixed>("fixed");
    testKernels<FloatReal>("float");
    testRest<Fixed>("fixed");
    testRest<FloatReal>("float");
    const Stats a = testDamBreak<Fixed>("fixed", 240);
    const Stats b = testDamBreak<FloatReal>("float", 240);
    // The two scalars run the same algorithm; the flow is chaotic, so compare only coarse shape.
    CHECK(std::fabs(a.meanY - b.meanY) < 0.75, "fixed/float dam mean height %f vs %f", a.meanY, b.meanY);
    testDeterminism<Fixed>("fixed");
    testDeterminism<FloatReal>("float");
    testJet<Fixed>("fixed");
    testJet<FloatReal>("float");
    testCup<Fixed>("fixed");
    testCup<FloatReal>("float");
    testMaterials<Fixed>("fixed");
    testMaterials<FloatReal>("float");
    testEmitDrain<Fixed>("fixed");
    testEmitDrain<FloatReal>("float");
    testOpen<Fixed>("fixed", true);
    testOpen<FloatReal>("float", false);
    {
        const double light = floatingBox<FloatReal>("float", 400, 600), heavy = floatingBox<FloatReal>("float", 3000, 600);
        CHECK(light > 0.22 && light < 0.32, "float light box should float near the surface: y %f", light);
        // The floor clamp and the body each keep a particle radius (2.5 cm), so one trapped layer may stay under it.
        CHECK(heavy < 0.13, "float heavy box should sink: y %f", heavy);
        const double lightFx = floatingBox<Fixed>("fixed", 400, 600);
        CHECK(lightFx > 0.22 && lightFx < 0.32, "fixed light box should float near the surface: y %f", lightFx);
    }
    if (g_failures) { std::printf("liqua: %d failures\n", g_failures); return 1; }
    std::printf("liqua: all checks passed\n");
    return 0;
}
