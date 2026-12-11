#pragma once
// anatomy-damage: thin transactional pipeline facade orchestrating AnatomyContext,
// AnatomyPasses, and AnatomyRepair over a working state copy.

#include "AnatomyContext.h"
#include "AnatomyPasses.h"
#include "AnatomyRepair.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace aiverse::lib::mechanics {

class AnatomyDamagePipeline final {
public:
    AnatomyDamagePipeline() noexcept
        : layerPass_(defaultPolicy_) {}

    explicit AnatomyDamagePipeline(const IAnatomyLayerDamagePolicy& customPolicy) noexcept
        : layerPass_(customPolicy) {}

    explicit AnatomyDamagePipeline(const IAnatomyLayerDamagePolicy&&) = delete;
    AnatomyDamagePipeline(const AnatomyDamagePipeline&) = delete;
    AnatomyDamagePipeline& operator=(const AnatomyDamagePipeline&) = delete;
    AnatomyDamagePipeline(AnatomyDamagePipeline&&) = delete;
    AnatomyDamagePipeline& operator=(AnatomyDamagePipeline&&) = delete;

    std::optional<AnatomyStepResult> step(
        const AnatomyProfileDef& profile,
        AnatomyBodyState& state,
        uint32_t tick,
        std::span<const AnatomyHitInput> hits,
        std::span<const AnatomyRepairCommand> repairs = {}) const {
        if (!AnatomyProfileValidator::validateState(profile, state) ||
            !policyTickOk(state.initialized, state.lastTick, tick) ||
            hits.size() > kPolicyMaxCommands ||
            repairs.size() > kPolicyMaxCommands) {
            return std::nullopt;
        }

        for (const auto& hit : hits) {
            if (!validateHitInput(profile, hit)) {
                return std::nullopt;
            }
        }
        for (const auto& cmd : repairs) {
            if (!validateRepairCommand(profile, cmd)) {
                return std::nullopt;
            }
        }

        AnatomyBodyState working = state;
        working.initialized = true;
        working.lastTick = tick;

        const auto previousSlots = AnatomyStepContext::computeCapabilitySlots(profile, working);
        AnatomyStepResult result;
        AnatomyStepContext ctx(profile, working, tick, result);

        int32_t tickTraumaMilli = 0;
        AnatomyTickImpactSummary impactSummary{};
        int64_t bestImpactScore = -1;
        const std::array<const IAnatomyOutcomePass*, 4> passes{
            &layerPass_, &fracturePass_, &woundPass_, &severPass_
        };

        for (const auto& hit : hits) {
            AnatomyHitOutcome outcome;
            for (const auto* pass : passes) {
                pass->execute(ctx, hit, outcome);
            }
            if (outcome.hitApplied) {
                tickTraumaMilli = static_cast<int32_t>(std::min<int64_t>(
                    int64_t(tickTraumaMilli) + outcome.mitigatedTraumaMilli,
                    kAnatomyMaxLayerIntegrity));
                const int64_t score =
                    int64_t(hit.amount) * std::max<int64_t>(1, hit.impulseScaleMilli);
                if (score > bestImpactScore) {
                    bestImpactScore = score;
                    impactSummary.strongestZoneId = hit.zoneId;
                    impactSummary.strongestLocalPoint = hit.localPoint;
                    impactSummary.strongestDirection = hit.direction.lengthSq().raw > 0
                        ? fxNormalize(hit.direction)
                        : Vec3{Fixed{}, Fixed{}, 1_fx};
                    impactSummary.strongestImpulseMilli = hit.impulseScaleMilli;
                }
            }
        }

        for (const auto& cmd : repairs) {
            if (AnatomyRepairService::apply(ctx, cmd)) {
                result.repairedZones.push_back(cmd.zoneId);
            } else {
                result.rejectedRepairs.push_back(cmd.zoneId);
            }
        }

        VitalAndCapabilityPass::finalize(ctx, previousSlots, tickTraumaMilli, impactSummary);
        ctx.flushRng();

        state = std::move(working);
        return result;
    }

private:
    static bool validateHitInput(const AnatomyProfileDef& profile,
                                 const AnatomyHitInput& hit) noexcept {
        return profile.zones.contains(hit.zoneId) &&
            isValidDamageType(hit.damageType) &&
            hit.amount > 0 && hit.amount <= kAnatomyMaxLayerIntegrity &&
            policyBounded(hit.localPoint) &&
            policyBounded(hit.direction) &&
            policyBounded(hit.cutNormal) &&
            hit.impulseScaleMilli >= 0 && hit.impulseScaleMilli <= 100000 &&
            hit.traumaAmountMilli >= 0 && hit.traumaAmountMilli <= kAnatomyMaxLayerIntegrity &&
            hit.caliberRadiusMilli >= 0 && hit.caliberRadiusMilli <= 500;
    }

    static bool validateRepairCommand(const AnatomyProfileDef& profile,
                                      const AnatomyRepairCommand& cmd) noexcept {
        return profile.zones.contains(cmd.zoneId) &&
            static_cast<uint8_t>(cmd.kind) <= static_cast<uint8_t>(AnatomyRepairKind::ReattachZone) &&
            cmd.layerIndex >= -1 &&
            cmd.amount >= 0 && cmd.amount <= kAnatomyMaxLayerIntegrity;
    }

    LayeredFleshDamagePolicy defaultPolicy_;
    LayerMitigationPass layerPass_;
    FractureEvaluationPass fracturePass_;
    WoundEmissionPass woundPass_;
    SeverAndGibPass severPass_;
};

inline std::optional<AnatomyStepResult> stepAnatomy(
    const AnatomyProfileDef& profile,
    AnatomyBodyState& state,
    uint32_t tick,
    std::span<const AnatomyHitInput> hits,
    std::span<const AnatomyRepairCommand> repairs = {}) {
    AnatomyDamagePipeline pipeline;
    return pipeline.step(profile, state, tick, hits, repairs);
}

} // namespace aiverse::lib::mechanics
