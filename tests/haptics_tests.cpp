// Haptic feedback (engine/platform/Haptics.h, HapticsData.h, HapticSources.h): envelopes, motor mapping,
// phone waveforms, JSON config / settings validation, rules with cooldowns, the mixer, the device system
// against a fake backend, and the event sources over the real vehicle telemetry and PHYSIS quake types.
#include "engine/platform/HapticSources.h"
#include "engine/platform/Haptics.h"
#include "engine/mechanics/VehicleControllers.h"
#include "engine/physis/PhysisDisasters.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace aiverse;
namespace hp = aiverse::platform::haptics;

static int g_failed = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); ++g_failed; } } while (0)
static bool near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

// ---------------------------------------------------------------- fake backend
struct Fake {
    int pads = 1;
    bool phone = false;
    bool dual = true;
    std::vector<std::pair<float, float>> motors;
    std::vector<hp::Pattern> patterns;
    int stops = 0;
} g_fake;

static int fakeDevices(hp::DeviceInfo* out, int max) {
    int n = 0;
    for (int i = 0; i < g_fake.pads && n < max; ++i) { out[n].index = i; out[n].kind = hp::DeviceKind::Gamepad; out[n].name = "fake"; out[n].dualMotor = g_fake.dual; n++; }
    if (g_fake.phone && n < max) { out[n].index = hp::kPhoneDevice; out[n].kind = hp::DeviceKind::Phone; out[n].name = "phone"; out[n].dualMotor = false; n++; }
    return n;
}
static void fakeMotors(int, float low, float high) { g_fake.motors.push_back({low, high}); }
static void fakePattern(int, const hp::Pattern& p) { g_fake.patterns.push_back(p); }
static void fakeStop(int) { g_fake.stops++; }
static const hp::Backend kFake{"fake", fakeDevices, fakeMotors, fakePattern, fakeStop};

static void envelopes() {
    hp::Effect e;
    e.duration = 0.2f;
    e.keys = {{0, 1, 0}, {0.1f, 0.5f, 1}, {0.2f, 0, 1}};
    CHECK(near(hp::sampleEffect(e, 0).intensity, 1));
    CHECK(near(hp::sampleEffect(e, 0.05f).intensity, 0.75f) && near(hp::sampleEffect(e, 0.05f).sharpness, 0.5f));
    CHECK(near(hp::sampleEffect(e, 0.15f).intensity, 0.25f));
    CHECK(hp::sampleEffect(e, 0.25f).intensity == 0 && hp::sampleEffect(e, -0.01f).intensity == 0);
    hp::Effect flat;
    flat.duration = 0.1f; flat.intensity = 0.4f; flat.sharpness = 0.2f;
    CHECK(near(hp::sampleEffect(flat, 0.05f).intensity, 0.4f) && near(hp::sampleEffect(flat, 0.05f).sharpness, 0.2f));
    // motors: 0 heavy only, 1 light only, 0.5 both full
    CHECK(hp::motorsFor({1, 0}) == (hp::Motors{1, 0}));
    CHECK(hp::motorsFor({1, 1}) == (hp::Motors{0, 1}));
    CHECK(hp::motorsFor({0.8f, 0.5f}) == (hp::Motors{0.8f, 0.8f}));
    CHECK(near(hp::motorsFor({1, 0.25f}).high, 0.5f) && near(hp::motorsFor({1, 0.25f}).low, 1));
    // waveform: 200 ms in 10 ms steps, equal steps merged, total kept
    const hp::Pattern p = hp::patternFor(e, 1, 10);
    CHECK(p.totalMs() == 200);
    CHECK(p.ms.size() == p.amplitude.size() && p.ms.size() == p.sharpness.size());
    CHECK(p.amplitude.front() > p.amplitude.back());
    const hp::Pattern merged = hp::patternFor(flat, 1, 10);
    CHECK(merged.ms.size() == 1 && merged.ms[0] == 100 && merged.amplitude[0] == 102);
    CHECK(hp::patternFor(flat, 3, 10).amplitude[0] == 255);   // scale clamps
}

static void config() {
    const hp::Config d = hp::defaultConfig();
    CHECK(d.effects.count("impact") && d.effects.count("explosion") && d.effects.count("road"));
    CHECK(!d.rules.empty());
    for (const auto& r : d.rules) CHECK(d.effects.count(r.effect));
    // round trip
    hp::Config back;
    std::string err;
    CHECK(hp::parseConfig(hp::writeConfig(d), back, &err, false));
    CHECK(back.effects.size() == d.effects.size() && back.rules.size() == d.rules.size());
    CHECK(hp::writeConfig(back).dump() == hp::writeConfig(d).dump());
    // project block: a new effect, rules replace the defaults, effects merge over the library
    Json j = Json::parse(R"({"effects": {"thud": {"duration": 0.2, "keys": [[0, 1, 0.1], [0.2, 0]]}},
                             "rules": [{"event": "hit", "effect": "thud", "who": "target", "magnitude": "fixed", "min": 0, "max": 50, "cooldown": 0.1}]})");
    hp::Config c;
    CHECK(hp::parseConfig(j, c, &err));
    CHECK(c.rules.size() == 1 && c.rules[0].who == "target" && c.rules[0].magnitude == "fixed");
    CHECK(c.effects.count("thud") && c.effects.count("impact"));
    CHECK(near(c.effects["thud"].keys[1].sharpness, 0.5f));   // missing sharpness = the effect's default
    // readable errors, nothing returned on failure
    auto bad = [&](const char* text, const char* expect) {
        hp::Config out;
        std::string e;
        const bool ok = hp::parseConfig(Json::parse(text), out, &e);
        if (ok || e.find(expect) == std::string::npos) std::fprintf(stderr, "bad config %s -> %s\n", text, e.c_str());
        CHECK(!ok && e.find(expect) != std::string::npos);
    };
    bad(R"({"rules": [{"event": "x", "effect": "nope"}]})", "unknown effect 'nope'");
    bad(R"({"rules": [{"event": "x", "effect": "tap", "min": 2, "max": 1}]})", "max must be greater");
    bad(R"({"effects": {"e": {"duration": 0.1, "keys": [[0.05, 1], [0.01, 0]]}}})", "sorted");
    bad(R"({"effects": {"e": {"duration": 0.1, "keys": [[0.5, 1]]}}})", "inside 0..duration");
    bad(R"({"effects": {"e": {"duration": 30}}})", "duration");
    bad(R"({"effects": {"e": {"duration": 0.1, "colour": 1}}})", "unknown field");
    bad(R"({"rules": [{"event": "x", "effect": "tap", "target": "watch"}]})", "one of auto");
    bad(R"({"sounds": {}})", "unknown field");
}

static void rules() {
    hp::Rule r;
    r.min = 2; r.max = 10; r.threshold = 0.05f;
    CHECK(hp::normalizeMagnitude(r, 1) == 0);
    CHECK(near(hp::normalizeMagnitude(r, 6), 0.5f));
    CHECK(near(hp::normalizeMagnitude(r, 50), 1));
    CHECK(hp::normalizeMagnitude(r, NAN) == 0);
    r.curve = 2;
    CHECK(near(hp::normalizeMagnitude(r, 6), 0.25f));
    r.gain = 2;
    CHECK(near(hp::normalizeMagnitude(r, 10), 2));
    hp::RuleSet set;
    set.configure(hp::defaultConfig());
    CHECK(set.evaluate("physics.contact", 0.5f, 0).empty());          // below min
    CHECK(set.evaluate("physics.contact", 8, 0).size() == 1);
    CHECK(set.evaluate("physics.contact", 8, 0.03).empty());          // cooldown 0.06 s
    CHECK(set.evaluate("physics.contact", 8, 0.07).size() == 1);
    CHECK(set.evaluate("vehicle.road", 1, 0).size() == 1 && set.evaluate("vehicle.road", 1, 0).size() == 1);   // continuous: no cooldown
    CHECK(set.evaluate("unknown", 1, 0).empty());
    CHECK(set.evaluateRule(0, 8, 10).rule == &set.config().rules[0]);
    CHECK(!set.evaluateRule(0, 8, 10.01).rule && !set.evaluateRule(999, 8, 20).rule);
}

static void settings() {
    hp::Settings s;
    std::string err;
    CHECK(hp::parseSettings(Json::parse(R"({"enabled": false, "strength": 0.5, "phone": false})"), s, &err));
    CHECK(!s.enabled && near(s.strength, 0.5f) && !s.phone && s.gamepad);
    hp::Settings back;
    CHECK(hp::parseSettings(hp::writeSettings(s), back, &err) && back == s);
    CHECK(!hp::parseSettings(Json::parse(R"({"strength": 5})"), back, &err) && back == s);
    CHECK(!hp::parseSettings(Json::parse(R"({"volume": 1})"), back, &err));
}

static void mixer() {
    hp::Mixer m;
    hp::Effect heavy; heavy.duration = 0.1f; heavy.intensity = 1; heavy.sharpness = 0;
    hp::Effect light; light.duration = 0.05f; light.intensity = 0.5f; light.sharpness = 1;
    CHECK(m.play(heavy, 1, hp::Target::Gamepad) != 0);
    CHECK(m.play(light, 1, hp::Target::Gamepad) != 0);
    auto out = m.advance(0.01f, true);
    CHECK(near(out.gamepad.low, 1) && near(out.gamepad.high, 0.5f));   // max per motor
    CHECK(out.phone.low == 0 && out.phone.high == 0);
    out = m.advance(0.06f, true);                                         // light ends
    out = m.advance(0.01f, true);
    CHECK(near(out.gamepad.low, 1) && out.gamepad.high == 0 && m.voices() == 1);
    m.advance(0.2f, true);
    CHECK(m.voices() == 0);
    // Auto routes to the phone without a pad
    m.play(heavy, 0.5f, hp::Target::Auto);
    out = m.advance(0.01f, false);
    CHECK(near(out.phone.low, 0.5f) && out.gamepad.low == 0);
    m.stopAll();
    // continuous channels expire unless refreshed
    m.setContinuous("road", 0.6f, 0.5f, hp::Target::Gamepad, 0.1f);
    CHECK(near(m.advance(0.05f, true).gamepad.low, 0.6f));
    CHECK(near(m.advance(0.04f, true).gamepad.high, 0.6f));
    m.advance(0.05f, true);   // the frame that crosses the hold still plays it, then the channel expires
    CHECK(m.channels() == 0 && m.advance(0.01f, true).gamepad.low == 0);
    // voice limit: a lower priority than every voice is dropped, a higher one replaces the weakest
    for (size_t i = 0; i < hp::Mixer::kMaxVoices; ++i) CHECK(m.play(heavy, 1, hp::Target::Gamepad, 5) != 0);
    CHECK(m.play(heavy, 1, hp::Target::Gamepad, 1) == 0);
    CHECK(m.play(heavy, 1, hp::Target::Gamepad, 9) != 0 && m.voices() == hp::Mixer::kMaxVoices);
}

static void deviceSystem() {
    hp::detail::setBackend(&kFake);
    hp::System s;   // a private instance: the global one is the same class
    g_fake = Fake{};
    CHECK(s.devices().size() == 1 && s.gamepadConnected());
    CHECK(s.trigger("physics.contact", 12) == 1);
    CHECK(!s.triggerRule(0, 12));   // the same rule, inside its cooldown
    s.update(0.016f);
    CHECK(!g_fake.motors.empty() && g_fake.motors.back().first > 0.5f);
    const size_t calls = g_fake.motors.size();
    s.update(0.016f);   // impact decays: a new level is sent
    CHECK(g_fake.motors.size() > calls);
    for (int i = 0; i < 20; ++i) s.update(0.016f);
    CHECK(g_fake.motors.back() == (std::pair<float, float>{0, 0}));   // silence is sent once the voice ends
    const size_t quiet = g_fake.motors.size();
    s.update(0.5f);
    CHECK(g_fake.motors.size() == quiet);   // nothing changes: no traffic
    // keep-alive while a level holds
    s.setContinuous("hold", 0.5f, 0.5f, hp::Target::Gamepad);
    s.update(0.01f);
    const size_t held = g_fake.motors.size();
    for (int i = 0; i < 5; ++i) { s.setContinuous("hold", 0.5f, 0.5f, hp::Target::Gamepad); s.update(0.03f); }
    CHECK(g_fake.motors.size() > held);
    // settings: strength scales, off silences, gamepad off routes nothing to pads
    s.stopAll();
    CHECK(g_fake.stops == hp::kMaxDevices);
    hp::Settings half; half.strength = 0.5f;
    s.setSettings(half);
    hp::Effect flat; flat.duration = 1; flat.intensity = 1; flat.sharpness = 0;
    s.play(flat);
    s.update(0.01f);
    CHECK(near(s.stats().lastGamepad.low, 0.5f));
    hp::Settings off; off.enabled = false;
    s.setSettings(off);
    CHECK(s.play(flat) == 0 && s.trigger("physics.contact", 12) == 1);   // the rule matches, nothing plays
    s.update(0.01f);
    CHECK(s.stats().lastGamepad == hp::Motors{});
    s.setSettings({});
    // phone: one-shot waveform on play; continuous levels as slices
    g_fake = Fake{};
    g_fake.pads = 0; g_fake.phone = true;
    CHECK(!s.gamepadConnected());
    s.play("explosion");
    CHECK(g_fake.patterns.size() == 1 && g_fake.patterns[0].totalMs() == 900);
    hp::Settings noPhone; noPhone.phone = false;
    s.setSettings(noPhone);
    s.play("explosion");
    CHECK(g_fake.patterns.size() == 1);
    s.setSettings({});
    s.trigger("quake", 3);
    s.update(0.01f);
    CHECK(g_fake.patterns.size() == 2 && g_fake.patterns[1].ms[0] == 80);
    s.trigger("quake", 3); s.update(0.03f);
    CHECK(g_fake.patterns.size() == 2);   // the slice is still playing
    s.trigger("quake", 3); s.update(0.06f);
    CHECK(g_fake.patterns.size() == 3);
    // single-motor pads get the stronger motor on both
    g_fake = Fake{};
    g_fake.dual = false;
    s.stopAll();
    hp::Effect crisp; crisp.duration = 1; crisp.intensity = 0.8f; crisp.sharpness = 1;
    s.play(crisp);
    s.update(0.01f);
    CHECK(near(g_fake.motors.back().first, 0.8f) && near(g_fake.motors.back().second, 0.8f));
    // no backend: everything is a no-op
    hp::detail::setBackend(nullptr);
    hp::System none;
    CHECK(none.devices().empty());
    none.play("impact");
    none.update(0.016f);
    CHECK(none.stats().lastGamepad == hp::Motors{});
}

// ---------------------------------------------------------------- sources
struct V3 { float x = 0, y = 0, z = 0; };
struct FakeContact { int a = 0, b = 0; V3 point, normal; };
struct FakeScene {
    std::vector<FakeContact> contacts;
    std::vector<V3> velocity;
    const std::vector<FakeContact>& contactBegins() const { return contacts; }
    V3 linearVelocity(int h) const { return velocity[size_t(h)]; }
};

static void physicsSource() {
    FakeScene scene;
    scene.velocity = {{0, 0, 0}, {0, -6, 3}, {0, 0, 0}};
    scene.contacts.push_back({1, 0, {}, {0, 1, 0}});   // body 1 lands on the ground at 6 m/s (sideways speed ignored)
    scene.contacts.push_back({2, 0, {}, {0, 1, 0}});   // resting
    std::vector<hp::SourceEvent> out;
    hp::physicsContacts(scene, [](int) { return true; }, out);
    CHECK(out.size() == 1 && out[0].event == "physics.contact" && near(out[0].magnitude, 6));
    out.clear();
    hp::physicsContacts(scene, [](int h) { return h == 2; }, out);
    CHECK(out.empty());
}

static void vehicleSource() {
    namespace lm = aiverse::lib::mechanics;
    lm::VehicleTelemetry t;
    t.wheelCount = 4;
    t.speed = Real::fromInt(20);
    for (auto& w : t.wheels) { w.grounded = true; w.compression = Real::fromRatio(10, 100); }
    hp::VehicleTracker v;
    std::vector<hp::SourceEvent> out;
    v.update(t, 0.02f, out);
    CHECK(out.empty());   // first step only records
    t.wheels[0].compression = Real::fromRatio(12, 100);   // a kerb: 2 cm in 20 ms = 1 m/s
    v.update(t, 0.02f, out);
    auto has = [&](const char* e) { for (auto& s : out) if (s.event == e) return s.magnitude; return -1.f; };
    CHECK(near(has("vehicle.kerb"), 1, 0.01f));
    CHECK(near(has("vehicle.road"), 0.25f, 0.01f));
    CHECK(has("vehicle.skid") < 0 && has("vehicle.landing") < 0);
    out.clear();
    for (auto& w : t.wheels) w.grounded = false;   // airborne
    v.update(t, 0.02f, out);
    CHECK(out.empty());
    for (auto& w : t.wheels) { w.grounded = true; w.slipping = true; w.surface = 3; }
    t.body.heaveRate = Real::fromInt(4);
    v.update(t, 0.02f, out);
    CHECK(near(has("vehicle.landing"), 4, 0.01f));
    CHECK(near(has("vehicle.skid"), 1, 0.01f));
    CHECK(has("vehicle.surface") < 0);   // touched down on a new surface: a landing, not a surface change
    out.clear();
    t.wheels[1].surface = 5;
    v.update(t, 0.02f, out);
    CHECK(near(has("vehicle.surface"), 20, 0.01f));
}

static void quakeSource() {
    physis::QuakeEvent q;
    q.centerX = 10; q.centerZ = 10; q.radiusCells = Real::fromInt(8); q.magnitude = Real::fromInt(2); q.startTick = 100; q.durationTicks = 30;
    CHECK(near(hp::quakeMagnitude(q, 110, 10.5f, 10.5f), 2));
    CHECK(near(hp::quakeMagnitude(q, 110, 14.5f, 10.5f), 1));
    CHECK(hp::quakeMagnitude(q, 110, 30.f, 10.5f) == 0);
    CHECK(hp::quakeMagnitude(q, 99, 10.5f, 10.5f) == 0 && hp::quakeMagnitude(q, 130, 10.5f, 10.5f) == 0);
    CHECK(near(hp::quakeMagnitude(q, 110, 21.f, 21.f, 2.f), 2));   // 2 m cells: centre at 21, 21
}

static void playerSource() {
    hp::PlayerTracker p;
    std::vector<hp::SourceEvent> out;
    p.update(100, 0, 1, out);
    p.update(70, 2, 1, out);
    CHECK(out.size() == 2 && out[0].event == "damage" && out[0].magnitude == 30 && out[1].event == "weapon.fire" && out[1].magnitude == 2);
    out.clear();
    p.update(100, 0, 2, out);   // respawn: no damage, no shots
    CHECK(out.empty());
}

int main() {
    envelopes();
    config();
    rules();
    settings();
    mixer();
    deviceSystem();
    physicsSource();
    vehicleSource();
    quakeSource();
    playerSource();
    if (g_failed) { std::fprintf(stderr, "haptics: %d checks failed\n", g_failed); return 1; }
    std::printf("haptics: envelopes, config, rules, settings, mixer, device system, sources OK\n");
    return 0;
}
