#pragma once
// SHATTER D7 adapter: breakable objects (Breakables.h) as SHATTER destructibles. A breakable becomes a destructible
// with one chunk; damage keeps the breakable rules (per type scale, threshold) and goes through the SHATTER inbox, so
// the break joins the shared cascade, events, debris and saves. Stages are read back from the chunk health.
// Legacy stepBreakables stays for existing callers.
//
// GPU-TWIN: exempt — control glue: one request per hit; the damage itself is the SHATTER core.
#include "Breakables.h"
#include "engine/destruction/Adapters.h"

namespace aiverse::lib::mechanics {

// The chunk of a new destructible for `def` (health capped at the SHATTER limit), or kNullEntity.
inline Entity addShatterBreakable(World& world, const BreakableDef& def, const world::Bounds& box, bool anchored = true) {
    if (!valid(def) || def.health > destruction::kMaxHealth) return kNullEntity;
    const Entity d = destruction::createDestructible(world, {static_cast<std::uint64_t>(def.id), 0, destruction::DebrisMode::Cosmetic});
    if (!d.valid()) return kNullEntity;
    return destruction::addChunk(world, d, {kNullEntity, def.health, 0, anchored, box, 1});
}
enum class ShatterBreakableResult : std::uint8_t { Queued, Immune, BelowThreshold, Broken, Rejected };
// One hit with the breakable's rules. Queued means the SHATTER inbox took it (it applies in the next tick).
inline ShatterBreakableResult applyShatterBreakableDamage(World& world, const BreakableDef& def, Entity chunk, const DamageInput& hit) {
    const auto* c = world.alive(chunk) ? static_cast<const World&>(world).tryGetConst<destruction::Chunk>(chunk) : nullptr;
    if (!c || hit.type <= 0 || hit.amount < 0) return ShatterBreakableResult::Rejected;
    if (c->health == 0) return ShatterBreakableResult::Broken;
    const std::int64_t amount = breakableScaled(def, hit);
    if (amount <= 0) return ShatterBreakableResult::Immune;
    if (amount < breakableThreshold(def, hit.type)) return ShatterBreakableResult::BelowThreshold;
    const destruction::DamageRequest q{destruction::allocateDamageKey(world), chunk, std::min<std::int64_t>(amount, destruction::kMaxHealth)};
    return destruction::applyDamage(world, q) ? ShatterBreakableResult::Queued : ShatterBreakableResult::Rejected;
}
// The highest stage whose health the chunk has reached (0 = none yet).
inline std::int64_t shatterBreakableStage(const BreakableDef& def, const World& world, Entity chunk) {
    const auto* c = world.alive(chunk) ? world.tryGetConst<destruction::Chunk>(chunk) : nullptr;
    std::int64_t stage = 0;
    if (!c) return stage;
    for (const auto& s : def.stages)
        if (c->health <= s.health) stage = s.stage;
    return stage;
}

}  // namespace aiverse::lib::mechanics
