#pragma once
#include "engine/mechanics/SensesPersistence.h"
#include "engine/mechanics/WoundsDisease.h"

namespace aiverse::game {
struct CampaignFight {
    lib::mechanics::SensesState senses;
    lib::mechanics::HealthState health;
    Real lastHp{};
    int64_t penaltyMilli = 0;
    bool crouching = false;
    Real aimYaw{};
    Vec3 previousPosition{};
    bool shotNoisePending = false;
};

inline void io(Archive& a, CampaignFight& fight) {
    a(fight.senses, fight.health, fight.lastHp, fight.penaltyMilli, fight.crouching, fight.aimYaw,
      fight.previousPosition, fight.shotNoisePending);
}
}
