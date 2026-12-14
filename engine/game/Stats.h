// Effective unit stats: base value of the unit type, script override, technology modifiers of the owner, hero
// levels, buffs, statuses (unit and player), then the game's own modifiers, then the final hooks (perks) and the
// pull toward 1 of "lerp" statuses. Header-only and inlined: stats are read very often.
#pragma once
#include "../../engine/core/ECS.h"
#include "../../engine/core/Fixed.h"
#include "../../engine/sim/CommonComponents.h"
#include "../../engine/sim/Simulation.h"
#include "Components.h"
#include "GameData.h"
#include <vector>

namespace aiverse::game {

// Per unit type technology modifiers of a player (index = Stat).
struct TypeMods { Real add[size_t(Stat::Count)]; Real mul[size_t(Stat::Count)]; };

// Base value of stat s of unit type t (before any modifier).
inline Real baseStat(const UnitType& t, Stat s) {
    const Real one = Real::fromInt(1);
    switch (s) {
        case Stat::MaxHp: return t.maxHp;
        case Stat::Armor: return t.armor;
        case Stat::Damage: return one;          // multiplier on weapon damage
        case Stat::Range: return Real{};       // bonus added to weapon range
        case Stat::Speed: return t.speed;
        case Stat::Sight: return t.sight;
        case Stat::GatherRate: return one;
        case Stat::AttackSpeed: return one;
        case Stat::ProductionSpeed: return one;
        case Stat::EnergyRegen: case Stat::Defense: case Stat::CooldownRate: case Stat::UpgradeCost: case Stat::DamageTaken: case Stat::Scale: return one;
        case Stat::GarrisonCap: return Real::fromInt(t.garrisonMax);
        case Stat::Lifesteal: return Real{};
        case Stat::Armor2: return t.armor2;
        default: return Real{};
    }
}

// What the game supplies besides the unit itself.
struct StatSources {
    bool scriptBase = false;                                   // ScriptStats on units may replace the base value
    const TypeMods* mods = nullptr;                            // the owner's modifiers of this unit type (null: none)
    const std::vector<StatusInst>* playerStatuses = nullptr;   // the owner's statuses (advanced effects only)
};

// extra(add, mul): the game's own modifiers (applied in its order); finish(v): final hooks on the result (perks).
template <class Extra, class Finish>
Real effectiveStat(Simulation& sim, const Rules& rules, Entity e, Stat s, const StatSources& src, Extra&& extra, Finish&& finish) {
    World& w = sim.world();
    const Real kOne = Real::fromInt(1);
    const Unit& u = w.get<Unit>(e);
    const UnitType& t = rules.types[u.type];
    Real base = baseStat(t, s);
    if (src.scriptBase)
        if (auto* ss = w.tryGet<ScriptStats>(e))
            for (auto& x : ss->list) if (x.stat == uint8_t(s)) base = x.base;
    Real add{}, mul = kOne, lerp{};
    if (src.mods) { add += src.mods->add[size_t(s)]; mul *= src.mods->mul[size_t(s)]; }
    if (auto* h = w.tryGet<Hero>(e)) for (auto& pl : t.perLevel) if (pl.stat == s) { add += pl.add * (h->level - 1); }
    // Group candidates are compared against the same authored/script base,
    // before other modifiers. Equal-strength ties use add then mul, independent of arrival order.
    struct Winner { uint16_t group; Real add, mul, strength; };
    std::vector<Winner> winners;
    auto grouped = [&](uint16_t group, Real a, Real m) {
        const Real strength = fxAbs((base + a) * m - base);
        for (auto& winner : winners) if (winner.group == group) {
            if (strength > winner.strength || (strength == winner.strength &&
                (a > winner.add || (a == winner.add && m > winner.mul))))
                winner = {group, a, m, strength};
            return;
        }
        winners.push_back({group, a, m, strength});
    };
    if (auto* b = w.tryGet<Buffs>(e)) {
        for (auto& bf : b->list) if (bf.stat == s && bf.until > sim.tick()) { if (bf.stackingGroup) grouped(bf.stackingGroup, bf.add, bf.mul); else { add += bf.add; mul *= bf.mul; } }
    }
    if (rules.advancedEffects) {
        Real smul = kOne, floor{};
        if (auto* st = w.tryGet<Statuses>(e))
            for (auto& in : st->list)
                for (auto& m : rules.statuses[in.def].mods)
                    if (m.stat == s && !m.stackingGroup) floor = fxMax(floor, m.floor);
        if (auto* st = w.tryGet<Statuses>(e))
            for (auto& in : st->list)
                for (auto& m : rules.statuses[in.def].mods)
                    if (m.stat == s) {
                        if (m.stackingGroup) { if (in.until > sim.tick() && in.stacks) grouped(m.stackingGroup, m.add, m.mul); }
                        else { add += m.add * in.stacks; lerp += m.lerp * in.stacks; for (int k = 0; k < in.stacks; ++k) (floor > Real{} ? smul : mul) *= m.mul; }
                    }
        if (floor > Real{}) mul *= fxMax(smul, floor);
        if (src.playerStatuses)
            for (auto& in : *src.playerStatuses)
                for (auto& m : rules.statuses[in.def].mods)
                    if (m.stat == s) {
                        if (m.stackingGroup) { if (in.until > sim.tick() && in.stacks) grouped(m.stackingGroup, m.add, m.mul); }
                        else { add += m.add * in.stacks; for (int k = 0; k < in.stacks; ++k) mul *= m.mul; }
                    }
    }
    // Apply winners in stable group-ID order (fixed-point multiplication rounds).
    for (size_t group = 1; group <= rules.modifierGroups.size(); ++group)
        for (const auto& winner : winners) if (winner.group == group) {
            add += winner.add; mul *= winner.mul; break;
        }
    extra(add, mul);
    // Damage/Range/GatherRate/AttackSpeed "add" are fractional bonuses on top of 1 / absolute range
    Real v = (base + add) * mul;
    finish(v);
    if (lerp > Real{}) v = v + (kOne - v) * fxMin(kOne, lerp);   // statuses that pull the stat toward 1
    if (s == Stat::Speed && t.speed > Real{}) {
        if (rules.hasMinUnitSpeed) v = fxMax(v, rules.minUnitSpeed);
        if (rules.hasMaxUnitSpeed) v = fxMin(v, rules.maxUnitSpeed);
    }
    return v;
}

} // namespace aiverse::game
