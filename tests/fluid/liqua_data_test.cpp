// LIQUA scene data: parse + validate the "liqua" section, JSON round trip, error messages naming the field,
// spawning into a Simulation (emitters, drains, NEREID link) and the deterministic headless preview.
#include "engine/fluid/LiquaData.h"
#include "engine/fluid/LiquaInstall.h"
#include "engine/world/nereid/NereidWaterSystems.h"
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>

using namespace aiverse;
using namespace aiverse::fluid;

static int failures = 0;
#define CHECK(c, ...) do { if (!(c)) { ++failures; std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const char* kScene = R"({"liqua":{"volumes":[
 {"id":"vessel","box":{"lo":[0,0,0],"hi":[0.8,0.6,0.4]},"h":0.1,"spacing":0.5,"substeps":2,
  "materials":[{"preset":"water"},{"preset":"lava","coolRate":0.3}],
  "fills":[{"lo":[0,0,0],"hi":[0.3,0.3,0.4],"material":0}],
  "emitters":[{"position":[0.7,0.45,0.2],"velocity":[-1,0,0],"radius":0.05,"material":1,"temperature":1150}],
  "drains":[{"lo":[0.0,0.0,0.0],"hi":[0.05,0.05,0.4]}],
  "nereid":true,"render":{"radius":0.03}},
 {"id":"mud-slide","box":{"lo":[2,0,0],"hi":[3,0.5,0.5]},"materials":[{"preset":"mud"}],
  "fills":[{"lo":[2,0,0],"hi":[2.3,0.3,0.5]}]}
]}})";

static std::string expectError(const std::string& volume) {
    LiquaVolumeDesc d;
    std::string err;
    if (liquaParseVolume(Json::parse(volume), d, err)) return "<accepted>";
    return err;
}

struct Host final : GameModule {
    std::vector<LiquaSpawned> spawned;
    std::string name() const override { return "liqua-data-test"; }
    void setup(Simulation& s, const Json&, const Json& map) override {
        install(s);
        lib::nereid::registerNereidWaterPersistence(s);
        installNereidHandover(s);
        std::vector<LiquaVolumeDesc> vols;
        std::string err;
        if (!liquaParseSection(map["liqua"], vols, err)) throw std::runtime_error(err);
        for (const auto& d : vols) spawned.push_back(liquaSpawn(s.world(), d, true));
    }
    void applyCommand(Simulation&, const Command&) override {}
    void hashState(Simulation&, Hasher&) override {}
    int result(Simulation&) override { return 0; }
    bool serializeState(Simulation&, Archive& a) override { return a.ok(); }
};

int main() {
    try {
        const Json scene = Json::parse(kScene);
        std::vector<LiquaVolumeDesc> vols;
        std::string err;
        CHECK(liquaParseSection(scene["liqua"], vols, err), "parse: %s", err.c_str());
        CHECK(vols.size() == 2, "two volumes");
        if (vols.size() == 2) {
            const auto& v = vols[0];
            CHECK(v.materialCount == 2 && v.presets[1] == "lava", "materials");
            CHECK(v.params.materials[1].coolRate == Real::fromRatio(3, 10), "override coolRate");
            CHECK(v.params.materials[1].solidifies, "lava preset kept");
            CHECK(v.emitters.size() == 1 && v.drains.size() == 1 && v.nereid, "links");
            // round trip: desc -> json -> desc -> json is stable
            const Json once = liquaVolumeJson(v);
            LiquaVolumeDesc again;
            CHECK(liquaParseVolume(once, again, err), "reparse: %s", err.c_str());
            CHECK(liquaVolumeJson(again) == once, "round trip changed:\n%s\n%s", once.dump().c_str(), liquaVolumeJson(again).dump().c_str());
            CHECK(!once["materials"][size_t(0)].has("viscosity"), "unchanged preset fields are not written");
            CHECK(once["materials"][size_t(1)].has("coolRate"), "override written back");
        }
        // errors name the field
        const std::string base = R"("id":"a","box":{"lo":[0,0,0],"hi":[1,1,1]})";
        const std::pair<std::string, std::string> bad[] = {
            {R"({"id":"bad id","box":{"lo":[0,0,0],"hi":[1,1,1]}})", "id:"},
            {R"({"id":"a","box":{"lo":[0,0],"hi":[1,1,1]}})", "box.lo"},
            {"{" + base + R"(,"materials":[{"preset":"glue"}]})", "materials[0].preset"},
            {"{" + base + R"(,"fills":[{"lo":[0,0,0],"hi":[1,1,1],"material":3}]})", "fills[0].material"},
            {"{" + base + R"(,"emitters":[{"position":[0.5,0.5,0.5],"velocity":[0,0,0]}]})", "emitters[0].velocity"},
            {"{" + base + R"(,"emitters":[{"position":[5,0.5,0.5],"velocity":[1,0,0]}]})", "emitters[0].position"},
            {"{" + base + R"(,"substeps":20})", "substeps"},
            {"{" + base + R"(,"h":-1})", "parameters"},
        };
        for (const auto& [text, field] : bad) {
            const std::string e = expectError(text);
            CHECK(e.find(field) != std::string::npos, "expected error about %s, got: %s", field.c_str(), e.c_str());
        }
        Json dup = Json::parse(R"({"volumes":[{"id":"a","box":{"lo":[0,0,0],"hi":[1,1,1]}},{"id":"a","box":{"lo":[0,0,0],"hi":[1,1,1]}}]})");
        CHECK(!liquaParseSection(dup, vols, err) && err.find("duplicate") != std::string::npos, "duplicate id: %s", err.c_str());

        // headless preview: deterministic and meaningful
        CHECK(liquaParseSection(scene["liqua"], vols, err), "reparse section");
        const auto a = liquaRun(vols[0], 30), b = liquaRun(vols[0], 30);
        std::printf("preview vessel 30 ticks: %u particles, emitted %u, drained %u, mean y %.3f, max speed %.2f m/s, mean T %.0f C\n",
                    a.particles, a.emitted, a.drained, a.meanY, a.maxSpeed, a.meanTemp);
        CHECK(a.hash == b.hash && a.particles == b.particles, "preview not deterministic");
        CHECK(a.emitted > 0 && a.drained > 0 && a.steps == 60, "preview emitter/drain/steps");
        CHECK(a.meanTemp > 20, "hot lava stream mixed in");

        // spawn into a Simulation from the map section
        auto sim = std::make_unique<Simulation>(SimConfig{}, std::make_unique<Host>());
        sim->setup(Json::object(), scene);
        auto& host = static_cast<Host&>(sim->module());
        CHECK(host.spawned.size() == 2 && host.spawned[0].links.size() == 3 && host.spawned[1].links.empty(), "spawned entities");
        for (int t = 0; t < 10; ++t) sim->step();
        const auto& vol = sim->world().get<LiquaVolume>(host.spawned[0].volume);
        CHECK(vol.steps == 20, "liqua.step ran: %llu", (unsigned long long)vol.steps);
        if (failures) { std::printf("liqua data: %d failure(s)\n", failures); return 1; }
        std::printf("liqua data: parse, round trip, errors, preview and spawn passed\n");
        return 0;
    } catch (const std::exception& e) {
        std::printf("FAIL %s\n", e.what());
        return 1;
    }
}
