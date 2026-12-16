// LIQUA in the standard GameCore host: a map "liqua" section installs the liquid systems and spawns the volumes;
// maps without it keep their checksums; save/load mid-match continues identically. Skips (77) without the
// installed sample templates (AIVERSE_TEMPLATES_DIR).
#include "engine/data/JsonCompose.h"
#include "engine/fluid/LiquaData.h"
#include "engine/game/GameCore.h"
#include "engine/sim/Simulation.h"
#include <cstdio>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>

using namespace aiverse;

static void check(bool ok, const std::string& why) { if (!ok) throw std::runtime_error(why); }

static const char* kLiqua = R"({"volumes":[{"id":"pond","box":{"lo":[2,0,2],"hi":[3,0.8,2.6]},
  "materials":[{"preset":"water"},{"preset":"mud"}],
  "fills":[{"lo":[2,0,2],"hi":[2.35,0.4,2.6]}],
  "emitters":[{"position":[2.9,0.6,2.3],"velocity":[-1,0,0],"radius":0.05,"material":1}]}]})";

static std::unique_ptr<Simulation> make(const std::string& base, bool liquid) {
    Json rules = readComposedJson(base + "rules.json", fileReader());
    Json map = Json::parseFile(base + "maps/duel.json");
    if (liquid) map.set("liqua", Json::parse(kLiqua));
    auto sim = std::make_unique<Simulation>(SimConfig{7, 20, 0, true}, std::make_unique<game::GameCore>());
    sim->setup(rules, map);
    return sim;
}

static void authoredFlood(const std::string& base) {
    namespace nw = lib::nereid;
    const auto rules = readComposedJson(base+"rules.json",fileReader());
    auto map = Json::parseFile(base+"maps/duel.json");
    map.set("liqua",Json::parse(R"({"volumes":[{"id":"sluice","box":{"lo":[0,0,0],"hi":[0.6,0.5,0.4]},"gravity":[0,0,0],"fills":[{"lo":[0,0,0],"hi":[0.2,0.2,0.2]}],"flood":{"surfaceId":17,"gridCm":25,"cells":[[0,0,0],[1,0,-2]],"ports":[{"kind":"inflow","x":0,"z":0,"maxCmPerTick":6,"maxIntake":25,"lipCm":25},{"kind":"outflow","x":1,"z":0,"maxCmPerTick":1,"jetCmPerSec":20}]}}]})"));
    auto start = [&] {
        auto sim = std::make_unique<Simulation>(SimConfig{7,20,0,true},std::make_unique<game::GameCore>());
        sim->setup(rules,map);
        return sim;
    };
    map.set("nereidWater",Json::parse(R"({"surfaces":[]})"));
    bool refused = false;
    try { (void)start(); } catch (const std::exception& e) { refused = std::string(e.what()).find("surfaceId")!=std::string::npos; }
    check(refused,"unbound flood rejected");
    map.set("nereidWater",Json::parse(R"({"surfaces":[{"id":17,"kind":"lake","shape":"box","center":[0.25,0,0.125],"halfExtents":[0.25,0.125],"surfaceY":0.1,"bottomY":-1}]})"));
    auto sim = start();
    auto& w = sim->world();
    check(w.countExisting<fluid::LiquaFloodLink>()==2,"two authored ports");
    const auto total = [&] {
        const auto& g = *w.resourceConst<nw::WaterFloodResource>();
        uint64_t volume = g.externalVolumeCm*625000;
        for (const auto& c : g.cells) volume += c.volumeCm*625000ull;
        w.eachExistingConst<fluid::LiquaVolume>([&](Entity,const auto& v) { volume+=125000*v.solver.size(); });
        w.eachExistingConst<fluid::LiquaFloodLink>([&](Entity,const auto& link) { volume+=link.carryMm3; });
        return volume;
    };
    const auto initial = total();
    check(initial==64*125000,"initial flood particle count");
    bool routed = false, returned = false;
    for (int i=0;i<6;++i) {
        sim->step();
        check(total()==initial,"map flood volume");
        const auto& grid = *w.resourceConst<nw::WaterFloodResource>();
        // Routing moves one column cm per step here. The outlet drains
        // that cm in the same step. Flow records the actual edge crossing.
        routed |= grid.cells[0].flowXcmPerSec>0 && grid.cells[1].flowXcmPerSec>0;
        w.eachExistingConst<fluid::LiquaFloodLink>([&](Entity,const auto& l) { returned |= l.release && l.carryMm3>0; });
    }
    check(routed,"positive flow across the authored edge");
    check(returned,"particle released from the authored outlet");
    auto copy = start();
    std::string error;
    check(copy->deserialize(sim->serialize(),&error),"flood reload "+error);
    for (int i=0;i<10;++i) {
        sim->step(); copy->step();
        check(total()==initial && sim->checksum()==copy->checksum(),"map flood replay");
    }
    std::printf("LIQUA authored flood PASS: two ports, routed and returned, 8000000 mm3 conserved, 10 replay ticks\n");
}

int main() {
    const std::string base = std::string(AIVERSE_TEMPLATES_DIR) + "/mushrooms/";
    if (!std::filesystem::exists(base + "rules.json")) { std::printf("SKIP no mushrooms template\n"); return 77; }
    try {
        authoredFlood(base);
        auto plain = make(base, false), wet = make(base, true);
        size_t volumes = 0, particles = 0;
        wet->world().eachExistingConst<fluid::LiquaVolume>([&](Entity, const fluid::LiquaVolume& v) { ++volumes; particles = v.solver.size(); });
        check(volumes == 1 && particles > 100, "volume spawned from the map");
        size_t plainVolumes = 0;
        plain->world().eachExistingConst<fluid::LiquaVolume>([&](Entity, const fluid::LiquaVolume&) { ++plainVolumes; });
        check(plainVolumes == 0, "no liquid without the section");
        for (int t = 0; t < 40; ++t) { plain->step(); wet->step(); }
        uint64_t steps = 0;
        size_t now = 0;
        wet->world().eachExistingConst<fluid::LiquaVolume>([&](Entity, const fluid::LiquaVolume& v) { steps = v.steps; now = v.solver.size(); });
        // No authored substeps: 120/20 = 6 steps of 1/120 s per tick, so liquid time follows game time.
        check(steps == 240, "liqua.step runs every tick (6 substeps at 20 ticks/s)");
        bool timed = false, looked = false;
        wet->world().eachExistingConst<fluid::LiquaVolume>([&](Entity, const fluid::LiquaVolume& v) {
            timed = v.substeps == 6 && v.solver.params().dt == Real::fromRatio(1, 120);
        });
        wet->world().eachExistingConst<fluid::LiquaLook>([&](Entity, const fluid::LiquaLook& l) {
            looked = l.presets[0] == uint8_t(fluid::LiquaPreset::Water) && l.presets[1] == uint8_t(fluid::LiquaPreset::Mud) &&
                     l.presets[2] == fluid::kLiquaLookAuto && l.radiusMm == 0;
        });
        check(timed, "step length follows the tick rate");
        check(looked, "look (presets per slot) recorded for the view");
        check(now > particles, "emitter added mud");
        const std::string save = wet->serialize();
        auto copy = make(base, true);
        std::string err;
        check(copy->deserialize(save, &err), "load: " + err);
        for (int t = 0; t < 20; ++t) {
            wet->step(); copy->step();
            check(wet->checksum() == copy->checksum(), "checksum diverged after load at tick " + std::to_string(t));
        }
        bool bad = false;
        Json map = Json::parseFile(base + "maps/duel.json");
        map.set("liqua", Json::parse(R"({"volumes":[{"id":"x","box":{"lo":[0,0,0],"hi":[1,1,1]},"materials":[{"preset":"glue"}]}]})"));
        try {
            Simulation s(SimConfig{}, std::make_unique<game::GameCore>());
            s.setup(readComposedJson(base + "rules.json", fileReader()), map);
        } catch (const std::exception& e) { bad = std::string(e.what()).find("materials[0].preset") != std::string::npos; }
        check(bad, "invalid section rejected with the field name");
        std::printf("liqua gamecore: %zu -> %zu particles in 40 ticks, save %zu bytes, 20 ticks identical after load\n", particles, now, save.size());
        return 0;
    } catch (const std::exception& e) {
        std::printf("FAIL %s\n", e.what());
        return 1;
    }
}
