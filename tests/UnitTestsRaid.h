#pragma once
// aiverse_tests helpers: extraction raid rules and maps.
#include "UnitTests.h"
#include "engine/game/Script.h"
#include "engine/game/Raid.h"
// from tests/tests_raid.inc
namespace {
const std::string kRaidDir = std::string(AIVERSE_TEMPLATES_DIR) + "/extraction";

inline std::unique_ptr<Simulation> raidSample(const std::string& mapFile, uint64_t seed) {
    Json rules = Json::parseFile(kRaidDir + "/rules.json");
    Json map = Json::parseFile(kRaidDir + "/maps/" + mapFile);
    std::string err;
    game::embedScripts(rules, map, [&](const std::string& p, std::string& out) {
        std::ifstream f(kRaidDir + "/" + p, std::ios::binary);
        if (!f) return false;
        out.assign(std::istreambuf_iterator<char>(f), {});
        return true;
    }, &err);
    SimConfig cfg; cfg.seed = seed;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(rules, map);
    return sim;
}
inline int runBots(Simulation& sim, int seconds) {
    std::vector<game::ComputerPlayer> bots;
    for (auto& p : sim.players()) bots.emplace_back(p.slot, sim.config().seed);
    const int limit = seconds * int(sim.tickRate());
    while (sim.result() == 0 && int(sim.tick()) < limit) { for (auto& b : bots) b.update(sim); sim.step(); }
    return sim.result();
}
inline game::RaidStore& raidStore(Simulation& sim) { return *sim.world().resource<game::RaidStore>(); }
// Raid players are RaidPlayer components on the seat entities (ECS-only E1.4), in slot order.
inline std::vector<game::RaidPlayer*> raidPlayers(Simulation& sim) {
    std::vector<game::RaidPlayer*> out;
    for (auto& p : game::sidesWith<game::RaidPlayer>(sim.world())) out.push_back(&p);
    return out;
}

// a small synthetic raid: two raiders, one point, a crate
const char* const kRaidRules = R"J({
  "resources": {"coins": {"start": 0}},
  "items": {"gem": {"cost": {"coins": 30}}, "rock": {}},
  "types": {
    "runner": {"health": {"max": 100}, "move": {"speed": 3, "radius": 0.4}, "weapons": [{"range": 3, "damage": 10, "cooldown": 1}], "inventory": {"slots": 4}},
    "box": {"structure": {"footprint": [1, 1]}, "health": {"max": 10}, "invulnerable": true}
  },
  "raid": {
    "mode": "pvp", "duration": 120, "raiders": ["runner"], "pickupRadius": 2,
    "loot": {"box": {"entries": [{"item": "gem", "count": 2}]}},
    "interact": {"box": {"hold": 1, "range": 1, "loot": "box"}},
    "extraction": {"radius": 2, "channel": 2},
    "points": [{"id": "a", "pos": [20.5, 8.5], "opensAt": 1, "open": 6, "sleep": 4, "departure": 1}],
    "objectives": [{"id": "gems", "kind": "collect", "item": "gem", "count": 2, "reward": {"bonus": 7}}]
  }
})J";
inline std::string raidMap(const std::string& entities) {
    return flatMap(32, 16, R"(,"entities":[)" + entities + "]");
}
inline Command raidCmd(uint8_t player, uint16_t type, std::vector<Entity> units = {}, Vec3 p = {}, int64_t param = 0) {
    Command c; c.player = player; c.type = type; c.units = std::move(units); c.point = p; c.param = param;
    return c;
}
inline Vec3 cellAt(double x, double z) { return {fromQ16(int64_t(x * 65536)), Real{}, fromQ16(int64_t(z * 65536))}; }
} // namespace
