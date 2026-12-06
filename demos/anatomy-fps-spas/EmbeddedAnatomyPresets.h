#pragma once
// Self-contained fallback profile constructors using AnatomyProfileBuilder + AnatomyLayerFactory
// so aiverse_demo_anatomy_fps_spas.exe can launch from ANY folder by double-click even if
// external JSON preset files were not copied next to the executable.

#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <stdexcept>
#include <string>

namespace aiverse::demo::anatomy_fps {

inline lib::mechanics::AnatomyProfileDef buildEmbeddedHumanoidProfile(bool multiLayerFlesh) {
    using namespace lib::mechanics;

    AnatomyProfileBuilder b;
    b.withId(multiLayerFlesh ? 1002 : 1001, 1)
     .withFragmentBudget(32u, multiLayerFlesh ? 6u : 5u);

    AnatomyCapabilityRules rules;
    rules.crawlSlotId = 1;
    rules.crawlThresholdMilli = 500;
    rules.knockdownSlotId = 1;
    rules.knockdownDropMilli = 300;
    rules.disarmSlotIds = {2, 3};
    rules.disarmThresholdMilli = 400;
    rules.staggerTraumaThresholdMilli = multiLayerFlesh ? 400 : 350;
    b.withCapabilityRules(std::move(rules));

    auto makeTissueLayers = [&](int32_t singleBone,
                                int32_t skinHp,
                                int32_t fleshHp,
                                int32_t boneHp,
                                int32_t armorHp = 0) -> std::vector<AnatomyLayerDef> {
        std::vector<AnatomyLayerDef> layers;
        int32_t nextId = 1;
        if (!multiLayerFlesh) {
            layers.push_back(AnatomyLayerFactory::makeSingleZone(nextId++, singleBone, 3));
            return layers;
        }
        if (armorHp > 0) {
            layers.push_back(AnatomyLayerFactory::makeArmor(nextId++, armorHp, 1));
        }
        layers.push_back(AnatomyLayerFactory::makeSkin(nextId++, skinHp, 2));
        layers.push_back(AnatomyLayerFactory::makeFlesh(nextId++, fleshHp, 3));
        layers.push_back(AnatomyLayerFactory::makeBone(nextId++, boneHp, 4));
        return layers;
    };

    auto makeBox = [](int32_t ax, int32_t ay, int32_t az, int32_t hx, int32_t hy, int32_t hz) {
        CombatShape s;
        s.kind = ShapeKind::Box;
        s.a = {policyMilli(ax), policyMilli(ay), policyMilli(az)};
        s.half = {policyMilli(hx), policyMilli(hy), policyMilli(hz)};
        return s;
    };
    auto makeSphere = [](int32_t ax, int32_t ay, int32_t az, int32_t r) {
        CombatShape s;
        s.kind = ShapeKind::Sphere;
        s.a = {policyMilli(ax), policyMilli(ay), policyMilli(az)};
        s.radius = policyMilli(r);
        return s;
    };
    auto makeCapsule = [](int32_t ax, int32_t ay, int32_t az, int32_t bx, int32_t by, int32_t bz, int32_t r) {
        CombatShape s;
        s.kind = ShapeKind::Capsule;
        s.a = {policyMilli(ax), policyMilli(ay), policyMilli(az)};
        s.b = {policyMilli(bx), policyMilli(by), policyMilli(bz)};
        s.radius = policyMilli(r);
        return s;
    };

    auto addZone = [&](int64_t id, int64_t parent, const char* name, int32_t mass,
                       bool vital, bool severable, bool gibable, int32_t bodyScale,
                       int32_t gibMult, const CombatShape& shape,
                       std::vector<AnatomyLayerDef> layers,
                       std::vector<AnatomyCapabilityContribution> caps = {}) {
        AnatomyZoneDef z;
        z.id = id;
        z.parentId = parent;
        z.name = name;
        z.visualBoneId = static_cast<int32_t>(id);
        z.stumpCapId = static_cast<int32_t>((multiLayerFlesh ? 200 : 100) + id);
        z.massMilli = mass;
        z.vital = vital;
        z.severable = severable;
        z.gibable = gibable;
        z.bodyDamageScaleMilli = bodyScale;
        z.fractureBoneRatioMilli = multiLayerFlesh ? 400 : 350;
        z.severIntegrityThresholdMilli = severable ? 100 : 0;
        z.gibOverkillMultiplierMilli = gibMult;
        z.localBoneAxis = {Fixed{}, 1_fx, Fixed{}};
        z.cutAngleCosMaxMilli = 450;
        z.severAngleBonusMilli = 600;
        z.hasLocalShape = true;
        z.localShape = shape;
        z.layers = std::move(layers);
        z.capabilities = std::move(caps);
        z.cutWoundType = 1;
        z.fractureWoundType = 2;
        z.severWoundType = 3;
        b.addZone(std::move(z));
    };

    addZone(1, 0, "pelvis", 14000, false, false, true, 950, 450,
            makeBox(0, 970, 0, 170, 110, 120), makeTissueLayers(1200, 260, 520, 700));
    addZone(2, 1, "spine_01", 12000, true, false, true, 1100, 450,
            makeBox(0, 1160, 0, 165, 110, 115), makeTissueLayers(1100, 220, 480, 560));
    addZone(3, 2, "spine_03", 16000, true, false, true, 1250, 450,
            makeBox(0, 1360, 0, 190, 125, 125), makeTissueLayers(1300, 260, 550, 680, 400));
    addZone(4, 3, "head", 4800, true, true, true, 2500, 1200,
            makeSphere(0, 1650, 0, 145), makeTissueLayers(450, 120, 180, 280),
            {{4, 1000, 350, 0}});

    addZone(5, 3, "upperarm_l", 2400, false, true, true, 700, 1800,
            makeCapsule(250, 1430, 0, 260, 1130, 0, 80), makeTissueLayers(500, 140, 240, 300),
            {{2, 150, 60, 0}});
    addZone(6, 5, "lowerarm_l", 1600, false, true, true, 550, 1600,
            makeCapsule(260, 1110, 0, 265, 870, 0, 68), makeTissueLayers(380, 100, 180, 230),
            {{2, 200, 80, 0}});
    addZone(7, 6, "hand_l", 600, false, true, true, 400, 1500,
            makeSphere(265, 790, 10, 70), makeTissueLayers(260, 75, 120, 150),
            {{2, 650, 100, 0}});

    addZone(8, 3, "upperarm_r", 2400, false, true, true, 700, 1800,
            makeCapsule(-250, 1430, 0, -260, 1130, 0, 80), makeTissueLayers(500, 140, 240, 300),
            {{3, 150, 60, 0}});
    addZone(9, 8, "lowerarm_r", 1600, false, true, true, 550, 1600,
            makeCapsule(-260, 1110, 0, -265, 870, 0, 68), makeTissueLayers(380, 100, 180, 230),
            {{3, 200, 80, 0}});
    addZone(10, 9, "hand_r", 600, false, true, true, 400, 1500,
            makeSphere(-265, 790, 10, 70), makeTissueLayers(260, 75, 120, 150),
            {{3, 650, 100, 0}});

    addZone(11, 1, "thigh_l", 7500, false, true, true, 800, 2000,
            makeCapsule(105, 920, 0, 105, 520, 0, 105), makeTissueLayers(650, 160, 300, 380),
            {{1, 250, 100, 0}});
    addZone(12, 11, "calf_l", 3800, false, true, true, 650, 1700,
            makeCapsule(105, 490, 0, 105, 90, 0, 82), makeTissueLayers(480, 120, 220, 280),
            {{1, 250, 80, 0}});
    addZone(13, 1, "thigh_r", 7500, false, true, true, 800, 2000,
            makeCapsule(-105, 920, 0, -105, 520, 0, 105), makeTissueLayers(650, 160, 300, 380),
            {{1, 250, 100, 0}});
    addZone(14, 13, "calf_r", 3800, false, true, true, 650, 1700,
            makeCapsule(-105, 490, 0, -105, 90, 0, 82), makeTissueLayers(480, 120, 220, 280),
            {{1, 250, 80, 0}});

    std::string err;
    auto built = b.build(&err);
    if (!built) {
        throw std::runtime_error("Failed to build embedded humanoid anatomy profile: " + err);
    }
    return *built;
}

} // namespace aiverse::demo::anatomy_fps
