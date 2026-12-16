#include "engine/game/Native.h"
#include "engine/game/GameCore.h"
#include <stdexcept>

namespace {
class Income final : public aiverse::game::NativeModule {
public:
    // tick: the seats and their stock (ECS-only rule: every tick declares what it reads and writes)
    Income() { tickAccess_ = aiverse::game::nativeOpsAccess(aiverse::game::NativeOps::Match | aiverse::game::NativeOps::Economy); }
    void setup(aiverse::game::GameCore& game, aiverse::Simulation&, aiverse::game::NativeState& state,
               const aiverse::Json& config) const override {
        const auto resource = config.getStr("resource", "gold");
        const int id = game.rules().findResource(resource);
        if (id < 0) throw std::runtime_error("native module 'income': unknown resource '" + resource + "'");
        const aiverse::Real amount = config.getFx("amount", aiverse::Real::fromInt(5));
        if (amount < aiverse::Real{}) throw std::runtime_error("native module 'income': amount must be non-negative");
        state.values["resource"] = id;
        state.values["amount"] = q16(amount);
    }
    void tick(aiverse::game::GameCore&, aiverse::Simulation& sim, aiverse::game::NativeState& state) const override {
        if (sim.tick() % sim.tickRate() != 0) return;
        const size_t resource = size_t(state.values.at("resource"));
        const auto amount = aiverse::fromQ16(state.values.at("amount"));
        for (const auto& player : sim.players())
            if (player.alive) aiverse::game::sideEconomy(sim.world(), player.slot).stock[resource] += amount;
    }
};
}
std::unique_ptr<aiverse::game::NativeModule> createIncomeModule() { return std::make_unique<Income>(); }

#if defined(AIVERSE_NATIVE_HOT)   // Debug hot-reload library / web side module (docs/livepatch.md Stage 35, livepatch-web-code)
#include "engine/game/NativeAbi.h"
AIVERSE_NATIVE_MODULE_EXPORT(income, 1, createIncomeModule)
#endif
