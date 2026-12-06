// Cross-genre ECS proof for AIVERSE::lib_anatomy_damage:
// Runs the SAME AnatomyEcsSystem in two independent GameModule hosts (a layered
// humanoid FLESH host with WoundsDisease + HostHealth, and a repairable
// combat-mech host), verifying no genre dependency, stale-entity safety,
// persistent v10 serialization, COW rollback and deterministic replay checksums.

#include "tests/AlwaysCheck.h"
#include <aiverselib/mechanics/anatomy/AnatomyEcs.h>
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace aiverse;
using namespace aiverse::lib::mechanics;

namespace host_types {
struct HostHealth {
    int32_t current = 5000;
    int32_t maximum = 5000;
};
inline void io(Archive& a, HostHealth& h) {
    a(h.current, h.maximum);
}
} // namespace host_types

using host_types::HostHealth;

namespace {

int32_t applyDamageClamped(int32_t& current, int32_t incoming) noexcept {
    if (current <= 0 || incoming <= 0) {
        return 0;
    }
    const int32_t applied = std::min(current, incoming);
    current -= applied;
    return applied;
}

// Host 1: Humanoid FLESH combatant composing AnatomyEcsSystem + HostHealth + WoundsDisease.
class HumanoidFleshHost final : public GameModule {
public:
    explicit HumanoidFleshHost(std::string presetPath)
        : presetPath_(std::move(presetPath)) {}

    Entity actor = kNullEntity;
    Entity staleTarget = kNullEntity;
    HealthData healthData;
    HealthState healthState;

    std::string name() const override { return "cross-genre-anatomy-humanoid"; }

    void setup(Simulation& sim, const Json&, const Json&) override {
        AnatomyEcsSystem::registerPersistence(sim);
        sim.registerPersistentComponent<HostHealth>("test.hp", 1);

        auto profile = AnatomyJsonReader::parseFile(presetPath_);
        AnatomyProfileRegistry registry;
        AIVERSE_TEST_CHECK(registry.registerProfile(profile));

        healthData.wounds[1] = {1, 40, 1, 60, TreatBandage, 0, 0, TreatDisinfect, 0};
        healthData.wounds[2] = {2, 10, 3, 180, TreatBandage, TreatSplint, 0, 0, 0};
        healthData.wounds[3] = {3, 600, 5, 600, TreatBandage | TreatSurgery, TreatSurgery, 0, 0, 0};

        World& world = sim.world();
        world.setResource<AnatomyProfileRegistry>(std::move(registry));
        world.setResource<AnatomyCommandQueue>();
        world.setResource<AnatomyTickEventLog>();

        actor = world.create();
        auto bodyOpt = makeAnatomyBodyState(profile, 42);
        AIVERSE_TEST_CHECK(bodyOpt.has_value());
        world.add<AnatomyBodyComponent>(actor, AnatomyBodyComponent{*bodyOpt});
        world.add<HostHealth>(actor, HostHealth{5000, 5000});

        staleTarget = world.create();
        world.destroy(staleTarget); // Recycled/dead entity handle must be rejected.

        AnatomyEcsSystem::addSystem(
            sim, "anatomy.damage",
            [this](Simulation& current, Entity entity, const AnatomyStepResult& result) {
                if (auto* hp = current.world().tryGet<HostHealth>(entity)) {
                    (void)applyDamageClamped(hp->current, result.totalBodyDamage);
                    if (result.fatal) {
                        hp->current = 0;
                    }
                }
                const auto* reg = current.world().resourceConst<AnatomyProfileRegistry>();
                const auto* body = current.world().tryGetConst<AnatomyBodyComponent>(entity);
                if (reg && body) {
                    if (const auto* prof = reg->find(body->state.profileId)) {
                        const auto wounds = AnatomyWoundsBridge::buildRequests(
                            *prof, static_cast<int64_t>(entity.index + 1), result);
                        const uint32_t tick = static_cast<uint32_t>(current.tick());
                        (void)stepHealth(healthData, healthState, tick, wounds, {}, {});
                    }
                }
            });
    }

    void applyCommand(Simulation&, const Command&) override {}
    void hashState(Simulation&, Hasher&) override {}
    int result(Simulation&) override { return 0; }
    bool serializeState(Simulation&, Archive& a) override { return a.ok(); }

private:
    std::string presetPath_;
};

// Host 2: Repairable combat mech composing the exact same AnatomyEcsSystem + HostHealth.
class CombatMechHost final : public GameModule {
public:
    explicit CombatMechHost(std::string presetPath)
        : presetPath_(std::move(presetPath)) {}

    Entity mech = kNullEntity;

    std::string name() const override { return "cross-genre-anatomy-mech"; }

    void setup(Simulation& sim, const Json&, const Json&) override {
        AnatomyEcsSystem::registerPersistence(sim);
        sim.registerPersistentComponent<HostHealth>("test.hp", 1);

        auto profile = AnatomyJsonReader::parseFile(presetPath_);
        AnatomyProfileRegistry registry;
        AIVERSE_TEST_CHECK(registry.registerProfile(profile));

        World& world = sim.world();
        world.setResource<AnatomyProfileRegistry>(std::move(registry));
        world.setResource<AnatomyCommandQueue>();
        world.setResource<AnatomyTickEventLog>();

        mech = world.create();
        auto bodyOpt = makeAnatomyBodyState(profile, 99);
        AIVERSE_TEST_CHECK(bodyOpt.has_value());
        world.add<AnatomyBodyComponent>(mech, AnatomyBodyComponent{*bodyOpt});
        world.add<HostHealth>(mech, HostHealth{10000, 10000});

        AnatomyEcsSystem::addSystem(
            sim, "anatomy.damage",
            [](Simulation& current, Entity entity, const AnatomyStepResult& result) {
                if (auto* hp = current.world().tryGet<HostHealth>(entity)) {
                    (void)applyDamageClamped(hp->current, result.totalBodyDamage);
                    if (result.fatal) {
                        hp->current = 0;
                    }
                }
            });
    }

    void applyCommand(Simulation&, const Command&) override {}
    void hashState(Simulation&, Hasher&) override {}
    int result(Simulation&) override { return 0; }
    bool serializeState(Simulation&, Archive& a) override { return a.ok(); }

private:
    std::string presetPath_;
};

void verifyHumanoidHost(const std::string& presetPath) {
    auto module = std::make_unique<HumanoidFleshHost>(presetPath);
    auto* host = module.get();
    Simulation sim(SimConfig{31, 20, 0, true}, std::move(module));
    sim.setup(Json::object(), Json::object());
    sim.world().enableCowSnapshots(true);

    SimSnapshot startSnap;
    sim.saveState(startSnap);

    // Enqueue hit against dead entity handle -> must be rejected cleanly.
    const AnatomyHitInput slash{5, AnatomyDamageType::Slash, 850, {}, {1_fx, Fixed{}, Fixed{}}};
    AIVERSE_TEST_CHECK(!AnatomyEcsSystem::enqueueHit(sim.world(), host->staleTarget, slash));

    // Enqueue valid arm-severing slash and step.
    AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueHit(sim.world(), host->actor, slash));
    sim.step();

    const auto* body = sim.world().tryGetConst<AnatomyBodyComponent>(host->actor);
    const auto* hp = sim.world().tryGetConst<HostHealth>(host->actor);
    const auto* log = sim.world().resourceConst<AnatomyTickEventLog>();
    AIVERSE_TEST_CHECK(body && hp && log);
    AIVERSE_TEST_CHECK(!body->state.zones.at(5).isAlive()); // upperarm_l detached
    AIVERSE_TEST_CHECK(!body->state.zones.at(6).isAlive()); // lowerarm_l cascaded
    AIVERSE_TEST_CHECK(!body->state.zones.at(7).isAlive()); // hand_l cascaded
    AIVERSE_TEST_CHECK(hp->current < 5000);
    AIVERSE_TEST_CHECK(log->byEntityPacked.contains(host->actor.packed()));
    AIVERSE_TEST_CHECK(!host->healthState.bodies.empty());
    AIVERSE_TEST_CHECK(host->healthState.bodies.begin()->second.bloodMilli < 1000000);

    // Binary v10 persistence roundtrip on a fresh simulation.
    const std::string saved = sim.serialize();
    const uint64_t expectedChecksum = sim.checksum();

    auto loadedModule = std::make_unique<HumanoidFleshHost>(presetPath);
    Simulation loadedSim(SimConfig{31, 20, 0, true}, std::move(loadedModule));
    loadedSim.setup(Json::object(), Json::object());
    std::string err;
    AIVERSE_TEST_CHECK(loadedSim.deserialize(saved, &err));
    AIVERSE_TEST_CHECK(loadedSim.checksum() == expectedChecksum);

    // COW snapshot rollback and replay parity.
    sim.loadState(startSnap);
    AIVERSE_TEST_CHECK(sim.world().tryGetConst<AnatomyBodyComponent>(host->actor)->state.zones.at(5).isAlive());
    AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueHit(sim.world(), host->actor, slash));
    sim.step();
    AIVERSE_TEST_CHECK(sim.checksum() == expectedChecksum);
}

void verifyMechHost(const std::string& presetPath) {
    auto module = std::make_unique<CombatMechHost>(presetPath);
    auto* host = module.get();
    Simulation sim(SimConfig{31, 20, 0, true}, std::move(module));
    sim.setup(Json::object(), Json::object());
    sim.world().enableCowSnapshots(true);

    SimSnapshot startSnap;
    sim.saveState(startSnap);

    // Tick 1: blow off left cannon arm.
    const AnatomyHitInput blast{3, AnatomyDamageType::Explosive, 1600, {}, {-1_fx, Fixed{}, Fixed{}}};
    AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueHit(sim.world(), host->mech, blast));
    sim.step();
    AIVERSE_TEST_CHECK(!sim.world().tryGetConst<AnatomyBodyComponent>(host->mech)->state.zones.at(3).isAlive());

    // Tick 2: reattach modular cannon arm in hangar.
    const AnatomyRepairCommand reattach{AnatomyRepairKind::ReattachZone, 3, -1, 0};
    AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueRepair(sim.world(), host->mech, reattach));
    sim.step();
    AIVERSE_TEST_CHECK(sim.world().tryGetConst<AnatomyBodyComponent>(host->mech)->state.zones.at(3).isAlive());

    const uint64_t expectedChecksum = sim.checksum();
    const std::string saved = sim.serialize();

    // Verify deserialize parity.
    auto loadedModule = std::make_unique<CombatMechHost>(presetPath);
    Simulation loadedSim(SimConfig{31, 20, 0, true}, std::move(loadedModule));
    loadedSim.setup(Json::object(), Json::object());
    std::string err;
    AIVERSE_TEST_CHECK(loadedSim.deserialize(saved, &err));
    AIVERSE_TEST_CHECK(loadedSim.checksum() == expectedChecksum);

    // Verify COW rollback and replay parity.
    sim.loadState(startSnap);
    AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueHit(sim.world(), host->mech, blast));
    sim.step();
    AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueRepair(sim.world(), host->mech, reattach));
    sim.step();
    AIVERSE_TEST_CHECK(sim.checksum() == expectedChecksum);

    // Verify stale-entity rejection for enqueueRepair AND destroy-between-enqueue-and-step.
    const auto* mechProfile = sim.world().resourceConst<AnatomyProfileRegistry>()->find(
        sim.world().tryGetConst<AnatomyBodyComponent>(host->mech)->state.profileId);
    AIVERSE_TEST_CHECK(mechProfile != nullptr);
    const Entity doomed = sim.world().create();
    sim.world().add<AnatomyBodyComponent>(
        doomed, AnatomyBodyComponent{*makeAnatomyBodyState(*mechProfile, 777)});
    AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueHit(sim.world(), doomed, blast));
    AIVERSE_TEST_CHECK(AnatomyEcsSystem::enqueueRepair(sim.world(), doomed, reattach));
    sim.world().destroy(doomed);
    AIVERSE_TEST_CHECK(!AnatomyEcsSystem::enqueueRepair(sim.world(), doomed, reattach));
    sim.step(); // Queued hit/repair for destroyed entity must be skipped cleanly without crash.
}

} // namespace

int main(int argc, char** argv) {
    const std::string dir = (argc > 1 && argv[1] && argv[1][0] != '\0')
        ? std::string(argv[1])
        : std::string("examples/libraries/mechanics/anatomy");

    verifyHumanoidHost(dir + "/humanoid_flesh.json");
    verifyMechHost(dir + "/combat_mech.json");
    std::cout << "ecs_cross_genre_anatomy_test: ALL PASSED\n";
    return 0;
}
