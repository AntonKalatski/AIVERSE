// Unit and regression suite for AIVERSE::lib_anatomy_damage.
// Uses AIVERSE_TEST_CHECK (always active in Debug and Release).

#include "tests/AlwaysCheck.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <cstdlib>
#include <iostream>
#include <map>
#include <string>
#include <vector>

using namespace aiverse;
using namespace aiverse::lib::mechanics;

namespace {

struct FakeNativeState {
    std::map<std::string, std::vector<int64_t>> arrays;
};

AnatomyProfileDef buildTestFleshProfile() {
    AnatomyCapabilityRules rules;
    rules.crawlSlotId = 1;
    rules.crawlThresholdMilli = 500;
    rules.knockdownSlotId = 1;
    rules.knockdownDropMilli = 300;
    rules.disarmSlotIds = {2};
    rules.disarmThresholdMilli = 400;
    rules.staggerTraumaThresholdMilli = 350;

    AnatomyZoneDef torso;
    torso.id = 1;
    torso.parentId = 0;
    torso.name = "torso";
    torso.massMilli = 20000;
    torso.vital = true;
    torso.severable = false;
    torso.gibable = false;
    torso.hasLocalShape = true;
    torso.localShape = {ShapeKind::Box, {Fixed{}, policyMilli(1250), Fixed{}}, {},
                        {policyMilli(180), policyMilli(220), policyMilli(120)}, Fixed{}, Fixed{}};
    torso.layers = {
        AnatomyLayerFactory::makeArmor(1, 300, 1),
        AnatomyLayerFactory::makeSkin(2, 150, 2),
        AnatomyLayerFactory::makeFlesh(3, 350, 3),
        AnatomyLayerFactory::makeBone(4, 500, 4)
    };
    torso.cutWoundType = 1;
    torso.fractureWoundType = 2;
    torso.severWoundType = 3;

    AnatomyZoneDef head;
    head.id = 2;
    head.parentId = 1;
    head.name = "head";
    head.massMilli = 4500;
    head.vital = true;
    head.severable = true;
    head.gibable = true;
    head.stumpCapId = 102;
    head.bodyDamageScaleMilli = 2500;
    head.gibOverkillMultiplierMilli = 1200;
    head.hasLocalShape = true;
    head.localShape = {ShapeKind::Sphere, {Fixed{}, policyMilli(1650), Fixed{}}, {}, {},
                       policyMilli(140), Fixed{}};
    head.layers = {
        AnatomyLayerFactory::makeSkin(1, 100, 2),
        AnatomyLayerFactory::makeFlesh(2, 150, 3),
        AnatomyLayerFactory::makeBone(3, 250, 4)
    };
    head.cutWoundType = 1;
    head.fractureWoundType = 2;
    head.severWoundType = 3;

    AnatomyZoneDef upperArm;
    upperArm.id = 3;
    upperArm.parentId = 1;
    upperArm.name = "upperarm_l";
    upperArm.massMilli = 2400;
    upperArm.stumpCapId = 103;
    upperArm.severable = true;
    upperArm.gibable = true;
    upperArm.localBoneAxis = {Fixed{}, 1_fx, Fixed{}};
    upperArm.cutAngleCosMaxMilli = 450;
    upperArm.severAngleBonusMilli = 600;
    upperArm.hasLocalShape = true;
    upperArm.localShape = {ShapeKind::Capsule,
                           {policyMilli(240), policyMilli(1400), policyMilli(150)},
                           {policyMilli(240), policyMilli(1100), policyMilli(150)},
                           {}, policyMilli(80), Fixed{}};
    upperArm.layers = {
        AnatomyLayerFactory::makeSkin(1, 100, 2),
        AnatomyLayerFactory::makeFlesh(2, 160, 3),
        AnatomyLayerFactory::makeBone(3, 220, 4)
    };
    upperArm.capabilities = {{2, 400, 150, 0}};
    upperArm.cutWoundType = 1;
    upperArm.fractureWoundType = 2;
    upperArm.severWoundType = 3;

    AnatomyZoneDef foreArm;
    foreArm.id = 4;
    foreArm.parentId = 3;
    foreArm.name = "lowerarm_l";
    foreArm.massMilli = 1600;
    foreArm.stumpCapId = 104;
    foreArm.severable = true;
    foreArm.gibable = true;
    foreArm.hasLocalShape = true;
    foreArm.localShape = {ShapeKind::Capsule,
                          {Fixed{}, policyMilli(1250), policyMilli(320)},
                          {Fixed{}, policyMilli(1050), policyMilli(320)},
                          {}, policyMilli(75), Fixed{}};
    foreArm.layers = {
        AnatomyLayerFactory::makeSkin(1, 80, 2),
        AnatomyLayerFactory::makeFlesh(2, 120, 3),
        AnatomyLayerFactory::makeBone(3, 180, 4)
    };
    foreArm.capabilities = {{2, 600, 150, 0}};
    foreArm.cutWoundType = 1;
    foreArm.fractureWoundType = 2;
    foreArm.severWoundType = 3;

    AnatomyZoneDef legLeft;
    legLeft.id = 5;
    legLeft.parentId = 1;
    legLeft.name = "thigh_l";
    legLeft.massMilli = 7000;
    legLeft.stumpCapId = 105;
    legLeft.severable = true;
    legLeft.gibable = true;
    legLeft.regrowable = false;
    legLeft.fractureBoneRatioMilli = 400;
    legLeft.hasLocalShape = true;
    legLeft.localShape = {ShapeKind::Capsule,
                          {policyMilli(110), policyMilli(920), Fixed{}},
                          {policyMilli(110), policyMilli(450), Fixed{}},
                          {}, policyMilli(100), Fixed{}};
    legLeft.layers = {
        AnatomyLayerFactory::makeSkin(1, 140, 2),
        AnatomyLayerFactory::makeFlesh(2, 240, 3),
        AnatomyLayerFactory::makeBone(3, 300, 4)
    };
    legLeft.capabilities = {{1, 500, 150, 0}};
    legLeft.cutWoundType = 1;
    legLeft.fractureWoundType = 2;
    legLeft.severWoundType = 3;

    AnatomyZoneDef legRight = legLeft;
    legRight.id = 6;
    legRight.name = "thigh_r";
    legRight.stumpCapId = 106;
    legRight.localShape.a.x = -policyMilli(110);
    legRight.localShape.b.x = -policyMilli(110);

    const auto built = AnatomyProfileBuilder()
        .withId(500, 1)
        .withFragmentBudget(3, 3)
        .withCapabilityRules(rules)
        .addZone(torso)
        .addZone(head)
        .addZone(upperArm)
        .addZone(foreArm)
        .addZone(legLeft)
        .addZone(legRight)
        .build();
    AIVERSE_TEST_CHECK(built.has_value());
    return *built;
}

void testValidationAndCycles() {
    // Cycle detection: 1 -> 2 -> 1 (plus root 3 so rootCount > 0).
    AnatomyProfileDef cyclic;
    cyclic.id = 1;
    cyclic.version = 1;
    AnatomyZoneDef z1;
    z1.id = 1; z1.parentId = 2; z1.layers = {AnatomyLayerFactory::makeSingleZone(1, 100)};
    AnatomyZoneDef z2;
    z2.id = 2; z2.parentId = 1; z2.layers = {AnatomyLayerFactory::makeSingleZone(1, 100)};
    AnatomyZoneDef z3;
    z3.id = 3; z3.parentId = 0; z3.layers = {AnatomyLayerFactory::makeSingleZone(1, 100)};
    cyclic.zones[1] = z1;
    cyclic.zones[2] = z2;
    cyclic.zones[3] = z3;

    std::string err;
    AIVERSE_TEST_CHECK(!AnatomyProfileValidator::validate(cyclic, &err));
    AIVERSE_TEST_CHECK(err.find("cycle") != std::string::npos);

    // Missing parent.
    AnatomyProfileDef broken = cyclic;
    broken.zones.erase(2);
    AIVERSE_TEST_CHECK(!AnatomyProfileValidator::validate(broken, &err));
    AIVERSE_TEST_CHECK(err.find("parentId") != std::string::npos);

    // Empty layers rejected.
    AnatomyProfileDef emptyLayer;
    emptyLayer.id = 2;
    emptyLayer.version = 1;
    AnatomyZoneDef zEmpty;
    zEmpty.id = 1;
    zEmpty.parentId = 0;
    emptyLayer.zones[1] = zEmpty;
    AIVERSE_TEST_CHECK(!AnatomyProfileValidator::validate(emptyLayer, &err));
}

void testInvalidInputAndTicksPreserveState() {
    const auto profile = buildTestFleshProfile();
    auto stateOpt = makeAnatomyBodyState(profile, 123);
    AIVERSE_TEST_CHECK(stateOpt.has_value());
    auto state = *stateOpt;

    // Tick 5 succeeds.
    const AnatomyHitInput okHit{5, AnatomyDamageType::Slash, 50, {}, {1_fx, Fixed{}, Fixed{}}};
    const auto r1 = stepAnatomy(profile, state, 5, std::span<const AnatomyHitInput>(&okHit, 1));
    AIVERSE_TEST_CHECK(r1.has_value());
    const AnatomyBodyState snapshot = state;
    const uint64_t hashBefore = anatomyHash(profile, state);

    // Repeated tick 5 rejected; state untouched.
    const auto rep = stepAnatomy(profile, state, 5, std::span<const AnatomyHitInput>(&okHit, 1));
    AIVERSE_TEST_CHECK(!rep.has_value());
    AIVERSE_TEST_CHECK(state == snapshot);
    AIVERSE_TEST_CHECK(anatomyHash(profile, state) == hashBefore);

    // Backward tick 4 rejected; state untouched.
    const auto back = stepAnatomy(profile, state, 4, std::span<const AnatomyHitInput>(&okHit, 1));
    AIVERSE_TEST_CHECK(!back.has_value());
    AIVERSE_TEST_CHECK(state == snapshot);

    // Unknown zone rejected; state untouched.
    const AnatomyHitInput badZone{999, AnatomyDamageType::Slash, 50};
    const auto bad1 = stepAnatomy(profile, state, 6, std::span<const AnatomyHitInput>(&badZone, 1));
    AIVERSE_TEST_CHECK(!bad1.has_value());
    AIVERSE_TEST_CHECK(state == snapshot);

    // Non-positive damage rejected; state untouched.
    const AnatomyHitInput zeroDmg{5, AnatomyDamageType::Slash, 0};
    const auto bad2 = stepAnatomy(profile, state, 6, std::span<const AnatomyHitInput>(&zeroDmg, 1));
    AIVERSE_TEST_CHECK(!bad2.has_value());
    AIVERSE_TEST_CHECK(state == snapshot);
}

void testLayeredFleshBluntFractureAndAcidDot() {
    const auto profile = buildTestFleshProfile();
    auto state = *makeAnatomyBodyState(profile, 11);

    // Blunt hit passes through skin (80%) and flesh (75%) to shatter leg bone while skin remains intact!
    const AnatomyHitInput hammer{5, AnatomyDamageType::Blunt, 320, {}, {Fixed{}, Fixed{}, 1_fx}};
    const auto r1 = stepAnatomy(profile, state, 1, std::span<const AnatomyHitInput>(&hammer, 1));
    AIVERSE_TEST_CHECK(r1.has_value());
    AIVERSE_TEST_CHECK(state.zones.at(5).layerIntegrity[0] > 0); // Skin still intact!
    AIVERSE_TEST_CHECK(state.zones.at(5).fractured);             // Bone broke inside!
    AIVERSE_TEST_CHECK(r1->fractures.size() == 1 && r1->fractures[0].zoneId == 5);
    AIVERSE_TEST_CHECK(r1->capabilities.slotsMilli.at(1) == 650); // 150 (fractured L) + 500 (intact R)
    AIVERSE_TEST_CHECK(r1->capabilities.knockedDown);             // Dropped by 350 >= 300!

    // External Acid DoT ticks strip armor -> skin -> flesh on torso sequentially.
    const AnatomyHitInput acidTick{1, AnatomyDamageType::Acid, 240, {}, {Fixed{}, Fixed{}, 1_fx}};
    const auto r2 = stepAnatomy(profile, state, 2, std::span<const AnatomyHitInput>(&acidTick, 1));
    AIVERSE_TEST_CHECK(r2.has_value());
    AIVERSE_TEST_CHECK(state.zones.at(1).layerIntegrity[0] == 0); // Armor melted off!
    AIVERSE_TEST_CHECK(state.zones.at(1).exposedLayerIndex >= 1);
    AIVERSE_TEST_CHECK(!r2->surfaceCues.empty());
}

void testCutAngleBonusAndCascadingSever() {
    const auto profile = buildTestFleshProfile();

    // State A: glancing Slash parallel to bone axis (0, 1, 0) -> no cross-cut bonus.
    auto stateParallel = *makeAnatomyBodyState(profile, 7);
    const AnatomyHitInput parallelSlash{
        3, AnatomyDamageType::Slash, 360,
        {policyMilli(240), policyMilli(1250), Fixed{}},
        {Fixed{}, 1_fx, Fixed{}}, {1_fx, Fixed{}, Fixed{}}, 1000, 300
    };
    const auto rp = stepAnatomy(profile, stateParallel, 1,
                                std::span<const AnatomyHitInput>(&parallelSlash, 1));
    AIVERSE_TEST_CHECK(rp.has_value());
    AIVERSE_TEST_CHECK(stateParallel.zones.at(3).isAlive()); // Glancing cut did NOT sever!

    // State B: perpendicular Slash across bone axis (1, 0, 0) -> triggers cross-cut sever bonus!
    auto statePerp = *makeAnatomyBodyState(profile, 7);
    const AnatomyHitInput perpSlash{
        3, AnatomyDamageType::Slash, 360,
        {policyMilli(240), policyMilli(1250), Fixed{}},
        {1_fx, Fixed{}, Fixed{}}, {Fixed{}, 1_fx, Fixed{}}, 1000, 300
    };
    const auto rc = stepAnatomy(profile, statePerp, 1,
                                std::span<const AnatomyHitInput>(&perpSlash, 1));
    AIVERSE_TEST_CHECK(rc.has_value());
    AIVERSE_TEST_CHECK(!statePerp.zones.at(3).isAlive());
    AIVERSE_TEST_CHECK(!statePerp.zones.at(4).isAlive()); // Child forearm detached in cascade!
    AIVERSE_TEST_CHECK(rc->stumpCaps.size() == 1 && rc->stumpCaps[0].parentZoneId == 1);
    AIVERSE_TEST_CHECK(rc->severedFragments.size() == 1);
    AIVERSE_TEST_CHECK(rc->severedFragments[0].includedZones == std::vector<int64_t>({3, 4}));
    AIVERSE_TEST_CHECK(rc->severedFragments[0].totalMassMilli == 4000); // 2400 + 1600
    AIVERSE_TEST_CHECK(rc->capabilities.disarmedSlots == std::vector<int32_t>({2}));
    AIVERSE_TEST_CHECK(rc->capabilities.slotsMilli.at(2) == 0);
}

void testGibbingFatalAndFragmentBudget() {
    const auto profile = buildTestFleshProfile(); // maxActiveFragments = 3, maxGibsPerSever = 3
    auto state = *makeAnatomyBodyState(profile, 55);

    // Tick 1: sever left leg (fragment 1) -> triggers crawling!
    const AnatomyHitInput legBlast{5, AnatomyDamageType::Ballistic, 900, {}, {Fixed{}, Fixed{}, 1_fx}};
    const auto r1 = stepAnatomy(profile, state, 1, std::span<const AnatomyHitInput>(&legBlast, 1));
    AIVERSE_TEST_CHECK(r1.has_value());
    AIVERSE_TEST_CHECK(!state.zones.at(5).isAlive());
    AIVERSE_TEST_CHECK(r1->capabilities.crawling);
    AIVERSE_TEST_CHECK(state.activeFragments.size() == 1);

    // Tick 2: point-blank massive overkill to head -> ZoneGibbed (3 gibs) + vital fatal + retires fragment 1!
    const AnatomyHitInput headGib{2, AnatomyDamageType::Explosive, 2000, {}, {Fixed{}, Fixed{}, 1_fx}};
    const auto r2 = stepAnatomy(profile, state, 2, std::span<const AnatomyHitInput>(&headGib, 1));
    AIVERSE_TEST_CHECK(r2.has_value());
    AIVERSE_TEST_CHECK(state.zones.at(2).gibbed);
    AIVERSE_TEST_CHECK(state.dead && r2->fatal);
    AIVERSE_TEST_CHECK(r2->severedFragments.size() == 3);
    for (const auto& frag : r2->severedFragments) {
        AIVERSE_TEST_CHECK(frag.isGib);
    }
    AIVERSE_TEST_CHECK(state.activeFragments.size() == 3);
    AIVERSE_TEST_CHECK(r2->retiredFragments.size() == 1);
    AIVERSE_TEST_CHECK(r2->retiredFragments[0].fragmentId == 1);
}

void testRayPenetrationBlastAndDetachedSkip() {
    const auto profile = buildTestFleshProfile();
    auto state = *makeAnatomyBodyState(profile, 9);
    const CombatPose pose{{Fixed{}, Fixed{}, Fixed{}}, Fixed{}};

    // Ray from +Z towards -Z passes through forearm (z = 0.32m) and then torso (z = 0m).
    const auto hits1 = AnatomyHitResolver::resolveRayHits(
        profile, state, pose,
        {Fixed{}, policyMilli(1180), Fixed::fromInt(2)},
        {Fixed{}, policyMilli(1180), Fixed::fromInt(-2)},
        AnatomyDamageType::Ballistic, 1000, 2, 400, 1000);
    AIVERSE_TEST_CHECK(hits1.has_value());
    AIVERSE_TEST_CHECK(hits1->size() == 2);
    AIVERSE_TEST_CHECK((*hits1)[0].zoneId == 4); // Forearm first
    AIVERSE_TEST_CHECK((*hits1)[1].zoneId == 1); // Torso second
    AIVERSE_TEST_CHECK((*hits1)[0].amount == 1000);
    AIVERSE_TEST_CHECK((*hits1)[1].amount == 600); // 40% attenuated

    // Sever forearm at tick 1; same ray at tick 2 must skip detached forearm and hit torso directly!
    const auto r1 = stepAnatomy(profile, state, 1, *hits1);
    AIVERSE_TEST_CHECK(r1.has_value());
    AIVERSE_TEST_CHECK(!state.zones.at(4).isAlive());

    const auto hits2 = AnatomyHitResolver::resolveRayHits(
        profile, state, pose,
        {Fixed{}, policyMilli(1180), Fixed::fromInt(2)},
        {Fixed{}, policyMilli(1180), Fixed::fromInt(-2)},
        AnatomyDamageType::Ballistic, 1000, 2, 400, 1000);
    AIVERSE_TEST_CHECK(hits2.has_value());
    AIVERSE_TEST_CHECK(hits2->size() == 1);
    AIVERSE_TEST_CHECK((*hits2)[0].zoneId == 1);

    // Blast near both thighs hits both legs deterministically.
    const auto blast = AnatomyHitResolver::resolveBlastHits(
        profile, state, pose,
        {Fixed{}, policyMilli(700), policyMilli(150)},
        policyMilli(500), AnatomyDamageType::Explosive, 500, 1200);
    AIVERSE_TEST_CHECK(blast.has_value());
    AIVERSE_TEST_CHECK(blast->size() >= 2);
}

void testRepairHealingAndReattach() {
    const auto profile = buildTestFleshProfile();
    auto state = *makeAnatomyBodyState(profile, 31);

    // Fracture leg and damage torso armor.
    const AnatomyHitInput hits[2] = {
        {5, AnatomyDamageType::Blunt, 320, {}, {Fixed{}, Fixed{}, 1_fx}},
        {1, AnatomyDamageType::Ballistic, 200, {}, {Fixed{}, Fixed{}, 1_fx}}
    };
    const auto r1 = stepAnatomy(profile, state, 1, hits);
    AIVERSE_TEST_CHECK(r1.has_value() && state.zones.at(5).fractured);
    AIVERSE_TEST_CHECK(state.zones.at(1).layerIntegrity[0] < 300);

    // Heal leg bone and repair torso armor.
    const AnatomyRepairCommand repairs[2] = {
        {AnatomyRepairKind::HealLayer, 5, 2, 250},
        {AnatomyRepairKind::RepairArmor, 1, 0, 250}
    };
    const auto r2 = stepAnatomy(profile, state, 2, {}, repairs);
    AIVERSE_TEST_CHECK(r2.has_value());
    AIVERSE_TEST_CHECK(r2->repairedZones.size() == 2);
    AIVERSE_TEST_CHECK(!state.zones.at(5).fractured);
    AIVERSE_TEST_CHECK(state.zones.at(1).layerIntegrity[0] == 300);
    AIVERSE_TEST_CHECK(r2->capabilities.slotsMilli.at(1) == 1000);

    // Sever non-regrowable leg -> ReattachZone must be rejected!
    const AnatomyHitInput severHit{5, AnatomyDamageType::Ballistic, 950};
    const auto r3 = stepAnatomy(profile, state, 3, std::span<const AnatomyHitInput>(&severHit, 1));
    AIVERSE_TEST_CHECK(r3.has_value() && !state.zones.at(5).isAlive());

    const AnatomyRepairCommand badReattach{AnatomyRepairKind::ReattachZone, 5, -1, 0};
    const auto r4 = stepAnatomy(profile, state, 4, {},
                                std::span<const AnatomyRepairCommand>(&badReattach, 1));
    AIVERSE_TEST_CHECK(r4.has_value());
    AIVERSE_TEST_CHECK(r4->rejectedRepairs == std::vector<int64_t>({5}));
    AIVERSE_TEST_CHECK(!state.zones.at(5).isAlive());
}

void testWoundsDiseaseBridgeIntegration() {
    const auto profile = buildTestFleshProfile();
    auto anatomyState = *makeAnatomyBodyState(profile, 77);

    HealthData healthData;
    healthData.wounds[1] = {1, 40, 1, 60, TreatBandage, 0, 0, TreatDisinfect, 0};       // Cut
    healthData.wounds[2] = {2, 10, 3, 180, TreatBandage, TreatSplint, 0, 0, 0};         // Fracture
    healthData.wounds[3] = {3, 600, 5, 600, TreatBandage | TreatSurgery, TreatSurgery, 0, 0, 0}; // Arterial
    HealthState healthState;

    const AnatomyHitInput slash{3, AnatomyDamageType::Slash, 800, {}, {1_fx, Fixed{}, Fixed{}}};
    const auto anatRes = stepAnatomy(profile, anatomyState, 1,
                                     std::span<const AnatomyHitInput>(&slash, 1));
    AIVERSE_TEST_CHECK(anatRes.has_value());
    const auto wounds = AnatomyWoundsBridge::buildRequests(profile, 42, *anatRes);
    AIVERSE_TEST_CHECK(wounds.size() == 1);
    AIVERSE_TEST_CHECK(wounds[0].type == 3 && wounds[0].part == 3 && wounds[0].severity == 1000);

    const auto hRes = stepHealth(healthData, healthState, 1, wounds, {}, {});
    AIVERSE_TEST_CHECK(hRes.has_value());
    AIVERSE_TEST_CHECK(hRes->bodies.size() == 1);
    AIVERSE_TEST_CHECK(hRes->bodies[0].bleeding);
    AIVERSE_TEST_CHECK(hRes->bodies[0].bloodMilli < 1000000);
}

void testPersistenceCorruptionAndGoldenHash() {
    const auto profile = buildTestFleshProfile();
    auto state = *makeAnatomyBodyState(profile, 2026);

    const AnatomyHitInput h1{5, AnatomyDamageType::Blunt, 320, {}, {Fixed{}, Fixed{}, 1_fx}};
    const AnatomyHitInput h2{3, AnatomyDamageType::Slash, 420, {}, {1_fx, Fixed{}, Fixed{}}};
    AIVERSE_TEST_CHECK(stepAnatomy(profile, state, 1, std::span<const AnatomyHitInput>(&h1, 1)).has_value());
    AIVERSE_TEST_CHECK(stepAnatomy(profile, state, 2, std::span<const AnatomyHitInput>(&h2, 1)).has_value());

    const std::string saved = saveAnatomy(profile, state);
    AIVERSE_TEST_CHECK(!saved.empty());
    const uint64_t expectedHash = anatomyHash(profile, state);
    AIVERSE_TEST_CHECK(expectedHash != 0);

    // Repeat identical run from scratch to confirm bit-identical determinism.
    auto replay = *makeAnatomyBodyState(profile, 2026);
    AIVERSE_TEST_CHECK(stepAnatomy(profile, replay, 1, std::span<const AnatomyHitInput>(&h1, 1)).has_value());
    AIVERSE_TEST_CHECK(stepAnatomy(profile, replay, 2, std::span<const AnatomyHitInput>(&h2, 1)).has_value());
    AIVERSE_TEST_CHECK(anatomyHash(profile, replay) == expectedHash);
    AIVERSE_TEST_CHECK(saveAnatomy(profile, replay) == saved);

    // Roundtrip load.
    AnatomyBodyState loaded;
    AIVERSE_TEST_CHECK(loadAnatomy(profile, saved, loaded));
    AIVERSE_TEST_CHECK(loaded == state);
    AIVERSE_TEST_CHECK(anatomyHash(profile, loaded) == expectedHash);

    // NativeState store/restore roundtrip.
    FakeNativeState nativeState;
    AIVERSE_TEST_CHECK(AnatomySerializer::store(nativeState, "anat.hero", profile, state));
    AnatomyBodyState fromNative;
    AIVERSE_TEST_CHECK(AnatomySerializer::restore(nativeState, "anat.hero", profile, fromNative));
    AIVERSE_TEST_CHECK(fromNative == state);

    // Reject truncated, trailing, wrong kind, wrong version without touching destination.
    const AnatomyBodyState sentinel = loaded;
    AIVERSE_TEST_CHECK(!loadAnatomy(profile, saved.substr(0, saved.size() - 1), loaded));
    AIVERSE_TEST_CHECK(loaded == sentinel);

    std::string extended = saved + "X";
    AIVERSE_TEST_CHECK(!loadAnatomy(profile, extended, loaded));
    AIVERSE_TEST_CHECK(loaded == sentinel);

    std::string wrongKind = saved;
    wrongKind[4] = char(wrongKind[4] ^ 1); // Mutate kind low byte (bytes 4..5)
    AIVERSE_TEST_CHECK(!loadAnatomy(profile, wrongKind, loaded));
    AIVERSE_TEST_CHECK(loaded == sentinel);

    std::string wrongVersion = saved;
    wrongVersion[0] = char(9); // Mutate version byte 0
    AIVERSE_TEST_CHECK(!loadAnatomy(profile, wrongVersion, loaded));
    AIVERSE_TEST_CHECK(loaded == sentinel);

    // Pin deterministic golden hash (portable across compilers & AIVERSE_FORCE_PORTABLE_MUL).
    constexpr uint64_t kExpectedGoldenHash = 4687937066034402219ull;
    AIVERSE_TEST_CHECK(expectedHash == kExpectedGoldenHash);
    std::cout << "anatomy_tests golden_hash=" << expectedHash << "\n";
}

void testJsonPresetsAndErrorDiagnostics(const std::string& presetsDir) {
    // Load and execute all 3 real preset files.
    const auto sof = AnatomyJsonReader::parseFile(presetsDir + "/humanoid_sof.json");
    const auto flesh = AnatomyJsonReader::parseFile(presetsDir + "/humanoid_flesh.json");
    const auto mech = AnatomyJsonReader::parseFile(presetsDir + "/combat_mech.json");

    AIVERSE_TEST_CHECK(sof.zones.size() == 14);
    AIVERSE_TEST_CHECK(flesh.zones.size() == 11);
    AIVERSE_TEST_CHECK(mech.zones.size() == 6);

    auto mechState = *makeAnatomyBodyState(mech, 88);
    const AnatomyHitInput blowArm{3, AnatomyDamageType::Explosive, 1600, {}, {-1_fx, Fixed{}, Fixed{}}};
    const auto m1 = stepAnatomy(mech, mechState, 1, std::span<const AnatomyHitInput>(&blowArm, 1));
    AIVERSE_TEST_CHECK(m1.has_value() && !mechState.zones.at(3).isAlive());
    const AnatomyRepairCommand reattach{AnatomyRepairKind::ReattachZone, 3, -1, 0};
    const auto m2 = stepAnatomy(mech, mechState, 2, {},
                                std::span<const AnatomyRepairCommand>(&reattach, 1));
    AIVERSE_TEST_CHECK(m2.has_value() && mechState.zones.at(3).isAlive());

    // Negative JSON error path checks.
    auto expectJsonError = [](const std::string& jsonText, const std::string& expectedSubstr) {
        bool threw = false;
        try {
            (void)AnatomyJsonReader::parseText(jsonText);
        } catch (const JsonError& e) {
            threw = true;
            const std::string msg = e.what();
            AIVERSE_TEST_CHECK(msg.find(expectedSubstr) != std::string::npos);
        }
        AIVERSE_TEST_CHECK(threw);
    };

    // Unknown top-level key.
    expectJsonError(R"({"id":1,"bogus":true,"zones":[{"id":1,"layers":[{"id":1,"kind":"bone","maxIntegrity":100}]}]})",
                    "anatomy.bogus");
    // Fractional integer rejected.
    expectJsonError(R"({"id":1,"zones":[{"id":1,"massMilli":12.5,"layers":[{"id":1,"kind":"bone","maxIntegrity":100}]}]})",
                    "anatomy.zones[0].massMilli");
    // Unknown damage type.
    expectJsonError(R"({"id":1,"zones":[{"id":1,"layers":[{"id":1,"kind":"skin","maxIntegrity":100,"damageMultMilli":{"plasma":500}}]}]})",
                    "anatomy.zones[0].layers[0].damageMultMilli.plasma");
    // Hierarchy cycle.
    expectJsonError(R"({"id":1,"zones":[{"id":1,"parentId":2,"layers":[{"id":1,"kind":"bone","maxIntegrity":100}]},{"id":2,"parentId":1,"layers":[{"id":1,"kind":"bone","maxIntegrity":100}]},{"id":3,"parentId":0,"layers":[{"id":1,"kind":"bone","maxIntegrity":100}]}]})",
                    "cycle");
}

} // namespace

int main(int argc, char** argv) {
    const std::string presetsDir = (argc > 1 && argv[1] && argv[1][0] != '\0')
        ? std::string(argv[1])
        : std::string("examples/libraries/mechanics/anatomy");

    testValidationAndCycles();
    testInvalidInputAndTicksPreserveState();
    testLayeredFleshBluntFractureAndAcidDot();
    testCutAngleBonusAndCascadingSever();
    testGibbingFatalAndFragmentBudget();
    testRayPenetrationBlastAndDetachedSkip();
    testRepairHealingAndReattach();
    testWoundsDiseaseBridgeIntegration();
    testPersistenceCorruptionAndGoldenHash();
    testJsonPresetsAndErrorDiagnostics(presetsDir);

    std::cout << "anatomy_tests: ALL PASSED\n";
    return 0;
}
