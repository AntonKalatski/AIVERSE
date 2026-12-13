// LIQUA -> NEREID hand-over: a dam break runs into a NEREID lake that covers the far end of the container; the
// particles below the lake surface leave the solver, their volume is counted, nothing remains inside the lake and
// a save/load mid-run continues with identical checksums.
#include "engine/fluid/LiquaInstall.h"
#include "engine/fluid/LiquaNereid.h"
#include "engine/world/nereid/NereidWaterSystems.h"
#include <cmath>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>

using namespace aiverse;
using namespace aiverse::fluid;

static void check(bool ok, const std::string& why) { if (!ok) throw std::runtime_error(why); }

struct Host final : GameModule {
    Entity volume, lake, link;
    std::string name() const override { return "liqua-nereid-test"; }
    void setup(Simulation& s, const Json&, const Json&) override {
        install(s);
        lib::nereid::registerNereidWaterPersistence(s);
        installNereidHandover(s);
        World& w = s.world();
        volume = w.create();
        LiquaVolume vol;
        LiquaParams p;
        p.boxHi = {Real::fromInt(1), Real::fromRatio(6, 10), Real::fromRatio(4, 10)};
        check(vol.solver.configure(p), "configure");
        vol.solver.fillBox({}, {Real::fromRatio(3, 10), Real::fromRatio(4, 10), Real::fromRatio(4, 10)});
        w.add<LiquaVolume>(volume, std::move(vol));
        lake = w.create();
        lib::nereid::WaterBodyComponent b;
        b.kind = lib::nereid::WaterKind::Lake;
        b.footprint = lib::nereid::WaterFootprint::Box;
        b.center = {Real::fromRatio(85, 100), Real{}, Real::fromRatio(2, 10)};
        b.halfExtents = {Real::fromRatio(15, 100), Real::fromRatio(3, 10)};
        b.surfaceY = Fixed::fromRatio(15, 100);
        b.bottomY = Fixed::fromInt(-1);
        w.add<lib::nereid::WaterBodyComponent>(lake, b);
        link = w.create();
        LiquaNereidLink l;
        l.volume = volume;
        l.water = lake;
        w.add<LiquaNereidLink>(link, l);
    }
    void applyCommand(Simulation&, const Command&) override {}
    void hashState(Simulation&, Hasher&) override {}
    int result(Simulation&) override { return 0; }
    bool serializeState(Simulation&, Archive& a) override { return a.ok(); }
};

static std::unique_ptr<Simulation> make() {
    auto s = std::make_unique<Simulation>(SimConfig{}, std::make_unique<Host>());
    s->setup(Json::object(), Json::object());
    return s;
}

int main() {
    try {
        auto sim = make();
        auto& host = static_cast<Host&>(sim->module());
        World& w = sim->world();
        const size_t start = w.get<LiquaVolume>(host.volume).solver.size();
        for (int t = 0; t < 60; ++t) sim->step();
        const auto& l = w.get<LiquaNereidLink>(host.link);
        const auto& vol = w.get<LiquaVolume>(host.volume);
        const auto& lakeBody = w.get<lib::nereid::WaterBodyComponent>(host.lake);
        check(l.handed > 0, "nothing handed over");
        check(vol.solver.size() + l.handed == start, "particle count does not balance");
        for (size_t i = 0; i < vol.solver.size(); ++i)
            check(!liquaInsideWater(lakeBody, vol.solver.worldPosition(i)), "particle left inside the lake");
        const double litres = l.handedVolume.toDouble() * 1000.0;
        std::printf("liqua->nereid: %u of %zu particles handed over after 60 ticks (%.2f L)\n", l.handed, start, litres);
        check(std::abs(litres - double(l.handed) * 0.125) < 0.01, "handed volume");

        const std::string save = sim->serialize();
        auto copy = make();
        std::string err;
        check(copy->deserialize(save, &err), "load: " + err);
        for (int t = 0; t < 20; ++t) {
            sim->step();
            copy->step();
            check(sim->checksum() == copy->checksum(), "checksum diverged after load at tick " + std::to_string(t));
        }
        check(w.get<LiquaNereidLink>(host.link).handed == copy->world().get<LiquaNereidLink>(host.link).handed, "handed count after load");
        std::printf("liqua->nereid PASS: hand-over, volume balance, save/load continuity (%u handed after 80 ticks)\n",
                    w.get<LiquaNereidLink>(host.link).handed);
        return 0;
    } catch (const std::exception& e) {
        std::printf("FAIL %s\n", e.what());
        return 1;
    }
}
