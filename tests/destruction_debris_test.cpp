// SHATTER D4: deterministic debris integrator (CPU reference of the GPU twin) and debris bodies in the tick.
#include "engine/destruction/Destruction.h"
#include "tests/AlwaysCheck.h"
#include <iostream>
#include <memory>

using namespace aiverse;
namespace ds = aiverse::destruction;
namespace fr = aiverse::fracture;

static world::Bounds box(int x0, int y0, int x1, int y1) {
    return {{Real::fromInt(x0), Real::fromInt(y0), Real{}}, {Real::fromInt(x1), Real::fromInt(y1), Real::fromInt(1)}};
}
static ds::DebrisParams params(int gravity, int ground, int bounce, int friction, int rest, int lifetime, int count) {
    ds::DebrisParams p;
    p.motion = {gravity, ground, bounce, friction};
    p.limits = {rest, lifetime, count, 0};
    return p;
}

static void reference() {
    // A 1 m cube (half 128) dropped from 3 m: falls, bounces lower each time and rests exactly on the ground.
    ds::DebrisState s;
    s.pos = {0, 3 * 256, 0, 0};
    s.half = {128, 128, 128, 0};
    s.vel = {1000, 0, -500, 0};
    const auto p = params(65536 * 98 / 10 / 3600, 0, 64, 200, 2000, 100000, 1);
    AIVERSE_TEST_CHECK(ds::validDebrisParams(p) && ds::validDebrisState(s));
    int contacts = 0, restTick = -1;
    std::int32_t prevVy = 0;
    for (int t = 0; t < 2000 && restTick < 0; ++t) {
        prevVy = s.vel[1];
        ds::debrisStep(s, p);
        AIVERSE_TEST_CHECK(s.pos[1] - s.half[1] >= 0);  // never below the ground
        if (s.vel[1] > 0 && prevVy <= 0) ++contacts;
        if (s.pos[3] & ds::kDebrisResting) restTick = t;
    }
    AIVERSE_TEST_CHECK(restTick > 30 && contacts >= 1);
    AIVERSE_TEST_CHECK(s.pos[1] == 128 && s.vel == (std::array<std::int32_t, 4>{0, 0, 0, 0}) && s.sub[0] == 0);
    AIVERSE_TEST_CHECK(s.pos[0] > 0 && s.pos[2] < 0);  // drifted along its velocity, slowed by friction
    const auto rested = s;
    ds::debrisStep(s, p);  // resting: only the age moves
    AIVERSE_TEST_CHECK(s.pos == rested.pos && s.sub[3] == rested.sub[3] + 1);

    // Lifetime: expires after exactly `lifetime` steps, then never changes.
    ds::DebrisState e;
    e.pos = {0, 2560, 0, 0};
    e.half = {10, 10, 10, 0};
    const auto pl = params(100, 0, 0, 0, 1, 5, 1);
    for (int t = 0; t < 5; ++t) ds::debrisStep(e, pl);
    AIVERSE_TEST_CHECK(!(e.pos[3] & ds::kDebrisExpired) && e.sub[3] == 5);
    ds::debrisStep(e, pl);
    AIVERSE_TEST_CHECK(e.pos[3] & ds::kDebrisExpired);
    const auto frozen = e;
    ds::debrisStep(e, pl);
    AIVERSE_TEST_CHECK(e.pos == frozen.pos && e.sub == frozen.sub);

    // Negative sub-step motion: floor division keeps sub in 0..255 and is exact.
    ds::DebrisState n;
    n.pos = {0, 100000, 0, 0};
    n.vel = {-300, 0, 77, 0};
    const auto p0 = params(0, -ds::kMaxDebrisGround, 0, 0, 0, 1000, 1);
    std::int64_t x = 0;
    for (int t = 0; t < 10; ++t) {
        ds::debrisStep(n, p0);
        AIVERSE_TEST_CHECK(n.sub[0] >= 0 && n.sub[0] <= 255);
    }
    x = std::int64_t(n.pos[0]) * 256 + n.sub[0];
    AIVERSE_TEST_CHECK(x == -3000);
    AIVERSE_TEST_CHECK(std::int64_t(n.pos[2]) * 256 + n.sub[2] == 770);

    // Velocity clamp and invalid inputs.
    ds::DebrisState fast;
    fast.pos = {0, 1 << 20, 0, 0};
    fast.vel = {ds::kMaxDebrisSpeed, 0, 0, 0};
    ds::debrisStep(fast, params(ds::kMaxDebrisSpeed, 0, 0, 0, 0, 1000, 1));
    AIVERSE_TEST_CHECK(fast.vel[1] == -ds::kMaxDebrisSpeed);
    AIVERSE_TEST_CHECK(!ds::validDebrisParams(params(-1, 0, 0, 0, 0, 1, 1)));
    AIVERSE_TEST_CHECK(!ds::validDebrisParams(params(1, 0, 256, 0, 0, 1, 1)));
    AIVERSE_TEST_CHECK(!ds::validDebrisParams(params(1, 0, 0, 0, 0, 0, 1)));
    ds::DebrisState bad;
    bad.sub = {256, 0, 0, 0};
    AIVERSE_TEST_CHECK(!ds::validDebrisState(bad));
}

// A tower: base (anchored) - mid - top, plus a loose pair and a lone chunk. Mid's bond carries 20 > 15 and breaks:
// mid + top fall as one island (their bond holds).
struct DebrisHost final : GameModule {
    Entity base = kNullEntity, mid = kNullEntity, top = kNullEntity, other = kNullEntity, cosmeticTop = kNullEntity;
    ds::DebrisMode mode = ds::DebrisMode::Gameplay;
    std::uint32_t maxBodies = 512;
    std::string name() const override { return "destruction-debris-host"; }
    void setup(Simulation& sim, const Json&, const Json&) override {
        ds::install(sim);
        auto& w = sim.world();
        auto& settings = w.get<ds::DebrisSettings>(ds::root(w));
        settings.tickRate = 20;
        settings.lifetime = 400;
        settings.maxBodies = maxBodies;
        const Entity t = ds::createDestructible(w, {0, 0, mode});
        base = ds::addChunk(w, t, {kNullEntity, 100, 0, true, box(0, 0, 1, 1), 10});
        mid = ds::addChunk(w, t, {kNullEntity, 100, 0, false, box(0, 1, 1, 2), 10});
        top = ds::addChunk(w, t, {kNullEntity, 100, 0, false, box(0, 2, 1, 3), 10});
        ds::addBond(w, base, mid, 15);
        ds::addBond(w, mid, top, 15);
        // A separate unsupported chunk high up: its own island.
        other = ds::addChunk(w, t, {kNullEntity, 100, 0, false, box(10, 5, 11, 6), 1});
    }
    void applyCommand(Simulation&, const Command&) override {}
    void hashState(Simulation&, Hasher&) override {}
    int result(Simulation&) override { return 0; }
    bool serializeState(Simulation&, Archive& ar) override { return ar.ok(); }
};
static std::unique_ptr<Simulation> make(ds::DebrisMode mode = ds::DebrisMode::Gameplay, std::uint32_t maxBodies = 512) {
    auto host = std::make_unique<DebrisHost>();
    host->mode = mode;
    host->maxBodies = maxBodies;
    auto sim = std::make_unique<Simulation>(SimConfig{1, 20, 0, true}, std::move(host));
    sim->setup(Json::object(), Json::object());
    return sim;
}

static void ticks() {
    auto sim = make();
    auto& h = static_cast<DebrisHost&>(sim->module());
    auto& w = sim->world();
    sim->step();
    AIVERSE_TEST_CHECK(w.tryGetConst<fr::Member>(h.mid)->detached && w.tryGetConst<fr::Member>(h.top)->detached);
    auto st = ds::stats(w);
    AIVERSE_TEST_CHECK(st.debrisBodies == 2 && st.restingBodies == 0 && st.droppedIslands == 0);
    const auto* pm = w.tryGetConst<ds::DebrisPiece>(h.mid);
    const auto* pt = w.tryGetConst<ds::DebrisPiece>(h.top);
    const auto* po = w.tryGetConst<ds::DebrisPiece>(h.other);
    AIVERSE_TEST_CHECK(pm && pt && po && pm->body == pt->body && pm->body != po->body);
    AIVERSE_TEST_CHECK(!w.has<ds::DebrisPiece>(h.base));
    const auto* island = w.tryGetConst<ds::DebrisBody>(pm->body);
    AIVERSE_TEST_CHECK(island->mass == 20 && island->state.half[1] == 256);  // 2 m tall island, half 1 m

    // Mid-fall save: a restored copy continues bit for bit.
    for (int t = 0; t < 5; ++t) sim->step();
    const std::string saved = sim->serialize();
    auto copy = make();
    std::string why;
    AIVERSE_TEST_CHECK(copy->deserialize(saved, &why));
    for (int t = 0; t < 40; ++t) {
        sim->step();
        copy->step();
    }
    AIVERSE_TEST_CHECK(sim->checksum() == copy->checksum());
    // Both islands rest on the ground plane (y = 0): the chunk boxes moved with their bodies.
    st = ds::stats(w);
    AIVERSE_TEST_CHECK(st.restingBodies == 2);
    AIVERSE_TEST_CHECK(ds::chunkBox(w, h.mid).min.y == Real{} && ds::chunkBox(w, h.top).min.y == Real::fromInt(1));
    AIVERSE_TEST_CHECK(ds::chunkBox(w, h.other).min.y == Real{});
    AIVERSE_TEST_CHECK(ds::chunkBox(w, h.base).min.y == Real{} && w.tryGetConst<ds::Chunk>(h.mid)->box.min.y == Real::fromInt(1));

    // Lifetime: bodies leave the world, chunks are marked gone, the dirty region covers the rubble.
    for (int t = 0; t < 400; ++t) sim->step();
    st = ds::stats(w);
    AIVERSE_TEST_CHECK(st.debrisBodies == 0 && st.goneChunks == 3);
    AIVERSE_TEST_CHECK(w.tryGetConst<ds::DebrisPiece>(h.top)->gone);

    // Cosmetic destructibles spawn no bodies; a full budget drops islands and counts them.
    auto cosmetic = make(ds::DebrisMode::Cosmetic);
    cosmetic->step();
    AIVERSE_TEST_CHECK(ds::stats(cosmetic->world()).debrisBodies == 0);
    auto tight = make(ds::DebrisMode::Gameplay, 1);
    tight->step();
    st = ds::stats(tight->world());
    AIVERSE_TEST_CHECK(st.debrisBodies == 1 && st.droppedIslands == 1);

    // External motion: only in the float mode; in the deterministic mode SHATTER keeps integrating.
    auto ext = make();
    ext->world().get<ds::DebrisSettings>(ds::root(ext->world())).external = true;
    ext->step();
    auto& ew = ext->world();
    const auto bodies = ds::externalDebris(ew);
    if (ds::externalDebrisAllowed()) {
        AIVERSE_TEST_CHECK(bodies.size() == 2);
        AIVERSE_TEST_CHECK(ds::setDebrisPose(ew, bodies[0], {Real{}, Real::fromInt(4), Real{}}, {Real{}, Real{}, Real{}, Real::fromInt(1)}, true));
        const auto* b = ew.tryGetConst<ds::DebrisBody>(bodies[0]);
        AIVERSE_TEST_CHECK(b->state.pos[1] == 1024 && (b->state.pos[3] & ds::kDebrisResting) && b->rotation[3] == 16384);
    } else {
        AIVERSE_TEST_CHECK(bodies.empty() && ds::stats(ew).externalBodies == 0);
        const Entity body = ew.tryGetConst<ds::DebrisPiece>(static_cast<DebrisHost&>(ext->module()).top)->body;
        AIVERSE_TEST_CHECK(!ds::setDebrisPose(ew, body, {}, {Real{}, Real{}, Real{}, Real::fromInt(1)}, false));
    }

    // Same inputs, same state.
    auto a = make(), b = make();
    for (int t = 0; t < 30; ++t) {
        a->step();
        b->step();
    }
    AIVERSE_TEST_CHECK(a->checksum() == b->checksum());
}

int main() {
    reference();
    ticks();
    std::cout << "PASS SHATTER D4: debris integrator, islands, rest on ground, save mid-fall, lifetime, budget, external mode\n";
    return 0;
}
