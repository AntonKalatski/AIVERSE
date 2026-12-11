#pragma once
// anatomy-damage: modular damage pipeline strategies and ordered outcome passes.
// Pure deterministic simulation (Q47.16 Fixed / integer only).

#include "AnatomyContext.h"
#include "engine/core/Hash.h"
#include <algorithm>
#include <cstdint>
#include <map>
#include <vector>

namespace aiverse::lib::mechanics {

// Strategy interface for tissue/armour layer damage mitigation.
class IAnatomyLayerDamagePolicy {
public:
    virtual ~IAnatomyLayerDamagePolicy() = default;
    virtual AnatomyHitOutcome applyToLayers(AnatomyStepContext& ctx,
                                            const AnatomyZoneDef& zoneDef,
                                            AnatomyZoneState& zoneState,
                                            const AnatomyHitInput& hit) const = 0;
};

// Pipeline stage interface.
class IAnatomyOutcomePass {
public:
    virtual ~IAnatomyOutcomePass() = default;
    virtual void execute(AnatomyStepContext& ctx,
                         const AnatomyHitInput& hit,
                         AnatomyHitOutcome& outcome) const = 0;
};

// Default FLESH-compatible multi-layer mitigation policy (also handles 1-layer SoF presets).
class LayeredFleshDamagePolicy final : public IAnatomyLayerDamagePolicy {
public:
    AnatomyHitOutcome applyToLayers(AnatomyStepContext& ctx,
                                    const AnatomyZoneDef& zoneDef,
                                    AnatomyZoneState& zoneState,
                                    const AnatomyHitInput& hit) const override {
        AnatomyHitOutcome outcome;
        outcome.zoneId = zoneDef.id;
        if (!zoneState.isAlive() || hit.amount <= 0) {
            return outcome;
        }

        const std::size_t typeIdx = anatomyDamageTypeIndex(hit.damageType);
        const bool armorOnly = AnatomyStepContext::isArmorOnlyZone(zoneDef);
        int64_t energy = hit.amount;
        int64_t totalApplied = 0;
        int64_t structuralApplied = 0;
        bool reachedStructural = false;
        const Vec3 surfaceNormal = hit.direction.lengthSq().raw > 0
            ? fxNormalize(Vec3{-hit.direction.x, -hit.direction.y, -hit.direction.z})
            : Vec3{Fixed{}, 1_fx, Fixed{}};

        for (std::size_t i = 0; i < zoneDef.layers.size() && energy > 0; ++i) {
            const auto& layerDef = zoneDef.layers[i];
            int32_t& integrity = zoneState.layerIntegrity[i];
            if (integrity <= 0) {
                continue;
            }
            const bool isStructuralTarget = armorOnly || layerDef.kind != AnatomyLayerKind::Armor;
            if (isStructuralTarget) {
                reachedStructural = true;
            }

            const int32_t mult = layerDef.damageMultMilli[typeIdx];
            const int32_t pass = layerDef.passThroughMilli[typeIdx];
            const int64_t passEnergy = (energy * pass) / kAnatomyMilliScale;
            const int64_t directEnergy = energy - passEnergy;

            if (mult <= 0) {
                energy = passEnergy;
                continue;
            }

            const int64_t potential = (directEnergy * mult) / kAnatomyMilliScale;
            if (potential <= 0) {
                energy = passEnergy;
                continue;
            }

            int64_t appliedHere = 0;
            if (potential >= integrity) {
                appliedHere = integrity;
                const int64_t consumedDirect = std::min<int64_t>(
                    directEnergy, (appliedHere * kAnatomyMilliScale + mult - 1) / mult);
                integrity = 0;
                totalApplied += appliedHere;
                energy = (directEnergy - consumedDirect) + passEnergy;
            } else {
                appliedHere = potential;
                integrity -= static_cast<int32_t>(potential);
                totalApplied += appliedHere;
                energy = passEnergy;
            }
            if (isStructuralTarget) {
                structuralApplied += appliedHere;
            }

            const uint8_t nextExposed = findFirstIntactLayer(zoneState.layerIntegrity);
            const AnatomyLayerKind cueKind = nextExposed < zoneDef.layers.size()
                ? zoneDef.layers[nextExposed].kind
                : layerDef.kind;
            const int32_t cueTag = nextExposed < zoneDef.layers.size()
                ? zoneDef.layers[nextExposed].surfaceCueTag
                : layerDef.surfaceCueTag;
            zoneState.exposedLayerIndex = nextExposed;

            const int32_t intensityMilli = static_cast<int32_t>(
                std::clamp<int64_t>((potential * kAnatomyMilliScale) / layerDef.maxIntegrity,
                                    1, kAnatomyMilliScale));
            ctx.result().surfaceCues.push_back({
                zoneDef.id,
                static_cast<uint8_t>(i),
                cueKind,
                cueTag,
                hit.damageType,
                hit.localPoint,
                surfaceNormal,
                intensityMilli
            });
        }

        if (totalApplied == 0 && energy == 0) {
            return outcome;
        }
        if (energy > 0) {
            reachedStructural = true;
        }

        const int64_t bodyTransfer =
            ((totalApplied + energy) * zoneDef.bodyDamageScaleMilli) / kAnatomyMilliScale;
        const int64_t nextBodyDamage = int64_t(ctx.result().totalBodyDamage) +
            std::clamp<int64_t>(bodyTransfer, 0, kAnatomyMaxLayerIntegrity);
        ctx.result().totalBodyDamage = static_cast<int32_t>(
            std::min<int64_t>(nextBodyDamage, kAnatomyMaxLayerIntegrity));

        const int64_t traumaGain = hit.traumaAmountMilli > 0
            ? hit.traumaAmountMilli
            : std::min<int64_t>(totalApplied + energy, 1000);
        zoneState.accumulatedTraumaMilli = static_cast<int32_t>(
            std::min<int64_t>(int64_t(zoneState.accumulatedTraumaMilli) + traumaGain,
                              kAnatomyMaxLayerIntegrity));

        outcome.appliedLayerDamage = static_cast<int32_t>(
            std::min<int64_t>(totalApplied, kAnatomyMaxLayerIntegrity));
        outcome.structuralDamageApplied = static_cast<int32_t>(
            std::min<int64_t>(structuralApplied, kAnatomyMaxLayerIntegrity));
        outcome.overkillEnergy = static_cast<int32_t>(
            std::min<int64_t>(energy, kAnatomyMaxLayerIntegrity));
        outcome.effectiveSeverEnergy = outcome.overkillEnergy;
        outcome.mitigatedTraumaMilli = static_cast<int32_t>(
            std::clamp<int64_t>(traumaGain, 0, kAnatomyMaxLayerIntegrity));
        outcome.reachedStructuralLayer = reachedStructural;
        outcome.hitApplied = true;
        return outcome;
    }

private:
    static uint8_t findFirstIntactLayer(const std::vector<int32_t>& integrity) noexcept {
        for (std::size_t i = 0; i < integrity.size(); ++i) {
            if (integrity[i] > 0) {
                return static_cast<uint8_t>(i);
            }
        }
        return static_cast<uint8_t>(integrity.size());
    }
};

// Pass 1: applies damage through tissue layers via the injected IAnatomyLayerDamagePolicy.
class LayerMitigationPass final : public IAnatomyOutcomePass {
public:
    explicit LayerMitigationPass(const IAnatomyLayerDamagePolicy& policy) noexcept
        : policy_(policy) {}

    void execute(AnatomyStepContext& ctx,
                 const AnatomyHitInput& hit,
                 AnatomyHitOutcome& outcome) const override {
        const auto* zoneDef = ctx.findZoneDef(hit.zoneId);
        auto* zoneState = ctx.findZoneState(hit.zoneId);
        if (!zoneDef || !zoneState || !zoneState->isAlive()) {
            return;
        }
        outcome = policy_.applyToLayers(ctx, *zoneDef, *zoneState, hit);
    }

private:
    const IAnatomyLayerDamagePolicy& policy_;
};

// Pass 2: evaluates structural Bone / Mechanical fracture thresholds.
class FractureEvaluationPass final : public IAnatomyOutcomePass {
public:
    void execute(AnatomyStepContext& ctx,
                 const AnatomyHitInput& hit,
                 AnatomyHitOutcome& outcome) const override {
        if (!outcome.hitApplied) {
            return;
        }
        const auto* zoneDef = ctx.findZoneDef(hit.zoneId);
        auto* zoneState = ctx.findZoneState(hit.zoneId);
        if (!zoneDef || !zoneState || !zoneState->isAlive() || zoneState->fractured) {
            return;
        }
        if (zoneDef->fractureBoneRatioMilli <= 0) {
            return;
        }

        for (std::size_t i = 0; i < zoneDef->layers.size(); ++i) {
            if (!isStructuralLayer(zoneDef->layers[i].kind)) {
                continue;
            }
            const int64_t curScaled = int64_t(zoneState->layerIntegrity[i]) * kAnatomyMilliScale;
            const int64_t threshold =
                int64_t(zoneDef->layers[i].maxIntegrity) * zoneDef->fractureBoneRatioMilli;
            if (curScaled <= threshold) {
                zoneState->fractured = true;
                ctx.result().fractures.push_back({zoneDef->id, static_cast<uint8_t>(i)});
                return;
            }
        }
    }
};

// Pass 2.5: emits local wound/hole/cavity records (including optional exit wounds).
class WoundEmissionPass final : public IAnatomyOutcomePass {
public:
    void execute(AnatomyStepContext& ctx,
                 const AnatomyHitInput& hit,
                 AnatomyHitOutcome& outcome) const override {
        if (!outcome.hitApplied) {
            return;
        }
        const auto* zoneDef = ctx.findZoneDef(hit.zoneId);
        const auto* zoneState = ctx.findZoneState(hit.zoneId);
        if (!zoneDef || !zoneState || !zoneState->isAlive()) {
            return;
        }
        AnatomyWoundRecord rec = AnatomyWoundHelper::buildWoundRecord(
            ctx.profile(), *zoneDef, *zoneState, hit,
            outcome.appliedLayerDamage, outcome.overkillEnergy,
            outcome.reachedStructuralLayer, ctx.tick());
        ctx.registerWound(std::move(rec));
    }
};

// Pass 3: evaluates cross-cut sever bonus, cascading limb detachment, and overkill gibbing.
class SeverAndGibPass final : public IAnatomyOutcomePass {
public:
    void execute(AnatomyStepContext& ctx,
                 const AnatomyHitInput& hit,
                 AnatomyHitOutcome& outcome) const override {
        if (!outcome.hitApplied) {
            return;
        }
        const auto* zoneDef = ctx.findZoneDef(hit.zoneId);
        auto* zoneState = ctx.findZoneState(hit.zoneId);
        if (!zoneDef || !zoneState || !zoneState->isAlive()) {
            return;
        }

        const int32_t remaining = ctx.remainingNonArmorIntegrity(zoneDef->id);
        const int32_t maxStructural = std::max<int32_t>(1, ctx.maxNonArmorIntegrity(zoneDef->id));

        // Perpendicular Slash cuts receive an explicit severing bonus only when reaching non-armor tissue.
        const bool penetratedToStructure =
            outcome.structuralDamageApplied > 0 || outcome.reachedStructuralLayer;
        int32_t bonusSeverThreshold = static_cast<int32_t>(
            (int64_t(maxStructural) * zoneDef->severIntegrityThresholdMilli) / kAnatomyMilliScale);
        if (penetratedToStructure &&
            hit.damageType == AnatomyDamageType::Slash &&
            zoneDef->severAngleBonusMilli > 0) {
            const int32_t cosDirMilli =
                AnatomyHitResolver::evaluateCutAlignmentMilli(hit.direction, zoneDef->localBoneAxis);
            const bool planeCrossesBone = hit.cutNormal.lengthSq().raw <= 0 ||
                AnatomyHitResolver::evaluateCutAlignmentMilli(hit.cutNormal, zoneDef->localBoneAxis) >=
                    (kAnatomyMilliScale - zoneDef->cutAngleCosMaxMilli);
            if (cosDirMilli <= zoneDef->cutAngleCosMaxMilli && planeCrossesBone) {
                const int64_t extra =
                    (int64_t(hit.amount) * zoneDef->severAngleBonusMilli) / kAnatomyMilliScale;
                outcome.effectiveSeverEnergy += static_cast<int32_t>(
                    std::min<int64_t>(extra, kAnatomyMaxLayerIntegrity));
                bonusSeverThreshold += static_cast<int32_t>(
                    (int64_t(maxStructural) * 150) / kAnatomyMilliScale);
            }
        }
        if (zoneState->fractured) {
            bonusSeverThreshold += static_cast<int32_t>(
                (int64_t(maxStructural) * 150) / kAnatomyMilliScale);
        }

        const auto& cfg = ctx.profile().damageConfig;
        const int64_t effGibMultMilli =
            (int64_t(zoneDef->gibOverkillMultiplierMilli) * cfg.gibThresholdScaleMilli) /
            kAnatomyMilliScale;

        const bool gibEligible = cfg.allowGibbing &&
            zoneDef->gibable &&
            zoneDef->gibOverkillMultiplierMilli > 0 &&
            effGibMultMilli > 0 &&
            remaining == 0 &&
            (int64_t(outcome.overkillEnergy) * kAnatomyMilliScale >=
             int64_t(maxStructural) * effGibMultMilli);

        if (gibEligible) {
            executeGib(ctx, *zoneDef, *zoneState, hit);
            return;
        }

        bool severThresholdMet = false;
        if (cfg.severThresholdScaleMilli <= kAnatomyMilliScale) {
            const int32_t scaledBonus = cfg.severThresholdScaleMilli == kAnatomyMilliScale
                ? bonusSeverThreshold
                : static_cast<int32_t>(
                      std::min<int64_t>(
                          maxStructural,
                          (int64_t(bonusSeverThreshold) * (2 * kAnatomyMilliScale - cfg.severThresholdScaleMilli)) /
                              kAnatomyMilliScale));
            severThresholdMet =
                (remaining == 0 ||
                 (remaining <= scaledBonus &&
                  (outcome.structuralDamageApplied > 0 || outcome.effectiveSeverEnergy > 0)));
        } else {
            const int64_t requiredOverkill =
                (int64_t(maxStructural) * (cfg.severThresholdScaleMilli - kAnatomyMilliScale)) /
                kAnatomyMilliScale;
            severThresholdMet =
                (remaining == 0 &&
                 int64_t(outcome.effectiveSeverEnergy) >= requiredOverkill);
        }

        const bool severEligible = cfg.allowDismemberment &&
            zoneDef->severable &&
            penetratedToStructure &&
            severThresholdMet;

        if (severEligible) {
            executeCleanSever(ctx, *zoneDef, hit);
        }
    }

private:
    static uint64_t deriveFractureSeed(const AnatomyStepContext& ctx,
                                       int64_t zoneId,
                                       uint64_t fragmentSalt,
                                       const AnatomyHitInput& hit) noexcept {
        // Pure hash derivation: deterministic across platforms without advancing body PCG32 state,
        // preserving exact v1/v2 golden body-state hashes.
        Hasher h;
        h.u64(0x53434849534d4652ull); // "SCHISMFR"
        h.i64(ctx.profile().id);
        h.u32(ctx.profile().version);
        h.u32(ctx.tick());
        h.i64(zoneId);
        h.u64(fragmentSalt);
        h.i64(hit.localPoint.x.raw);
        h.i64(hit.localPoint.y.raw);
        h.i64(hit.localPoint.z.raw);
        h.i64(hit.direction.x.raw);
        h.i64(hit.direction.y.raw);
        h.i64(hit.direction.z.raw);
        const uint64_t v = h.value();
        return v ? v : 1ull;
    }

    static Vec3 resolveCutNormal(const AnatomyZoneDef& zoneDef, const AnatomyHitInput& hit) noexcept {
        if (hit.cutNormal.lengthSq().raw > 0) {
            return fxNormalize(hit.cutNormal);
        }
        return fxNormalize(zoneDef.localBoneAxis);
    }

    static int32_t resolveCapSurfaceTag(const AnatomyZoneDef& zoneDef) noexcept {
        if (zoneDef.capSurfaceTag > 0) {
            return zoneDef.capSurfaceTag;
        }
        for (auto it = zoneDef.layers.rbegin(); it != zoneDef.layers.rend(); ++it) {
            if (isStructuralLayer(it->kind) && it->surfaceCueTag > 0) {
                return it->surfaceCueTag;
            }
        }
        return zoneDef.layers.empty() ? 0 : zoneDef.layers.back().surfaceCueTag;
    }

    static AnatomyFractureStyle resolveFractureStyle(const AnatomyZoneDef& zoneDef, bool isGib) noexcept {
        if (zoneDef.fractureStyle != AnatomyFractureStyle::None) {
            return zoneDef.fractureStyle;
        }
        return isGib ? AnatomyFractureStyle::Voronoi3D : AnatomyFractureStyle::PlaneCut;
    }

    static Vec3 computeLinearImpulse(Vec3 direction,
                                     int32_t impulseScaleMilli,
                                     int32_t massMilli) noexcept {
        const Vec3 dir = direction.lengthSq().raw > 0
            ? fxNormalize(direction)
            : Vec3{Fixed{}, Fixed{}, 1_fx};
        const int64_t clampedMass = std::max<int64_t>(250, massMilli);
        const Fixed mag = fxClamp(
            Fixed::fromRatio(int64_t(impulseScaleMilli) * 4, clampedMass),
            Fixed::fromRatio(1, 2), Fixed::fromInt(30));
        return dir * mag + Vec3{Fixed{}, Fixed::fromRatio(3, 2), Fixed{}};
    }

    static Vec3 computeAngularImpulse(Vec3 direction, Vec3 boneAxis) noexcept {
        const Vec3 dir = direction.lengthSq().raw > 0
            ? fxNormalize(direction)
            : Vec3{Fixed{}, Fixed{}, 1_fx};
        const Vec3 axis = fxNormalize(boneAxis);
        return Vec3{
            dir.y * axis.z - dir.z * axis.y,
            dir.z * axis.x - dir.x * axis.z,
            dir.x * axis.y - dir.y * axis.x
        } * Fixed::fromInt(6);
    }

    static void emitStumpForParent(AnatomyStepContext& ctx,
                                   const AnatomyZoneDef& detachedZone,
                                   const AnatomyHitInput& hit,
                                   uint64_t fractureSeed) {
        if (detachedZone.parentId == 0 || !ctx.isZoneAlive(detachedZone.parentId)) {
            return;
        }
        const Vec3 cutNorm = resolveCutNormal(detachedZone, hit);
        const int32_t capTag = resolveCapSurfaceTag(detachedZone);
        ctx.result().stumpCaps.push_back({
            detachedZone.parentId,
            detachedZone.id,
            detachedZone.stumpCapId,
            hit.localPoint,
            fxNormalize(detachedZone.localBoneAxis),
            hit.localPoint,
            cutNorm,
            fractureSeed,
            capTag
        });
    }

    static void executeCleanSever(AnatomyStepContext& ctx,
                                  const AnatomyZoneDef& rootZone,
                                  const AnatomyHitInput& hit) {
        const auto subtree = ctx.collectAliveSubtree(rootZone.id);
        if (subtree.empty()) {
            return;
        }

        int64_t totalMass = 0;
        for (int64_t id : subtree) {
            auto* zs = ctx.findZoneState(id);
            const auto* def = ctx.findZoneDef(id);
            if (!zs || !def) {
                continue;
            }
            zs->detached = true;
            ctx.removeWoundsForZone(id);
            totalMass += def->massMilli;
        }

        const int32_t clampedMass = static_cast<int32_t>(std::min<int64_t>(totalMass, 100000000));
        const uint64_t fragmentId = ctx.registerFragment(rootZone.id, false);
        const uint64_t fSeed = deriveFractureSeed(ctx, rootZone.id, fragmentId, hit);
        const Vec3 cutNorm = resolveCutNormal(rootZone, hit);
        const int32_t capTag = resolveCapSurfaceTag(rootZone);
        const AnatomyFractureStyle style = resolveFractureStyle(rootZone, false);

        emitStumpForParent(ctx, rootZone, hit, fSeed);

        ctx.result().severedFragments.push_back({
            fragmentId,
            rootZone.id,
            subtree,
            clampedMass,
            hit.localPoint,
            computeLinearImpulse(hit.direction, hit.impulseScaleMilli, clampedMass),
            computeAngularImpulse(hit.direction, rootZone.localBoneAxis),
            false,
            hit.localPoint,
            cutNorm,
            fSeed,
            style,
            capTag
        });
    }

    static void executeGib(AnatomyStepContext& ctx,
                           const AnatomyZoneDef& zoneDef,
                           AnatomyZoneState& zoneState,
                           const AnatomyHitInput& hit) {
        const auto aliveChildren = ctx.directAliveChildren(zoneDef.id);
        zoneState.detached = true;
        zoneState.gibbed = true;
        ctx.removeWoundsForZone(zoneDef.id);
        for (int32_t& val : zoneState.layerIntegrity) {
            val = 0;
        }

        const uint64_t stumpSeed = deriveFractureSeed(ctx, zoneDef.id, 0ull, hit);
        emitStumpForParent(ctx, zoneDef, hit, stumpSeed);

        const uint32_t rawGibCount = ctx.profile().damageConfig.maxGibChunksPerZone > 0
            ? ctx.profile().damageConfig.maxGibChunksPerZone
            : ctx.profile().maxGibsPerSever;
        const uint32_t gibCount = std::clamp<uint32_t>(
            rawGibCount, 1u, static_cast<uint32_t>(kAnatomyMaxGibsPerSever));
        const int32_t chunkMass = std::max<int32_t>(100, zoneDef.massMilli / static_cast<int32_t>(gibCount));
        const Vec3 baseDir = hit.direction.lengthSq().raw > 0
            ? fxNormalize(hit.direction)
            : Vec3{Fixed{}, 1_fx, Fixed{}};
        const Vec3 cutNorm = resolveCutNormal(zoneDef, hit);
        const int32_t capTag = resolveCapSurfaceTag(zoneDef);
        const AnatomyFractureStyle style = resolveFractureStyle(zoneDef, true);

        for (uint32_t i = 0; i < gibCount; ++i) {
            const Fixed jx = Fixed::fromRatio(int64_t(ctx.rng().below(2001)) - 1000, 1000);
            const Fixed jy = Fixed::fromRatio(int64_t(ctx.rng().below(1001)) + 200, 1000);
            const Fixed jz = Fixed::fromRatio(int64_t(ctx.rng().below(2001)) - 1000, 1000);
            const Vec3 scatterDir = fxNormalize(baseDir + Vec3{jx, jy, jz});
            const uint64_t fragId = ctx.registerFragment(zoneDef.id, true);
            const uint64_t fSeed = deriveFractureSeed(ctx, zoneDef.id, fragId, hit);
            ctx.result().severedFragments.push_back({
                fragId,
                zoneDef.id,
                {zoneDef.id},
                chunkMass,
                hit.localPoint,
                computeLinearImpulse(scatterDir, hit.impulseScaleMilli + 500, chunkMass),
                Vec3{jx * 8_fx, jy * 8_fx, jz * 8_fx},
                true,
                hit.localPoint,
                cutNorm,
                fSeed,
                style,
                capTag
            });
        }

        // Any still-intact child subtrees detach cleanly when their parent zone is obliterated.
        for (int64_t childId : aliveChildren) {
            const auto* childDef = ctx.findZoneDef(childId);
            if (childDef && ctx.isZoneAlive(childId)) {
                executeCleanSever(ctx, *childDef, hit);
            }
        }
    }
};

// Pass 4: evaluates vital-zone lethality, capability loss, and hidden-zone masks.
class VitalAndCapabilityPass final {
public:
    static void finalize(AnatomyStepContext& ctx,
                         const std::map<int32_t, int32_t>& previousSlots,
                         int32_t tickTraumaMilli,
                         const AnatomyTickImpactSummary& impactSummary = {}) {
        bool anyVitalLethal = false;
        ctx.result().hiddenZoneIds.clear();

        for (const auto& [zoneId, zoneDef] : ctx.profile().zones) {
            const auto* zs = ctx.findZoneState(zoneId);
            if (!zs) {
                continue;
            }
            if (!zs->isAlive()) {
                ctx.result().hiddenZoneIds.push_back(zoneId);
                if (zoneDef.vital) {
                    anyVitalLethal = true;
                }
            } else if (zoneDef.vital && ctx.remainingNonArmorIntegrity(zoneId) == 0) {
                anyVitalLethal = true;
            }
        }

        const bool fatal = anyVitalLethal ||
            (ctx.state().dead && ctx.result().repairedZones.empty());
        ctx.state().dead = fatal;
        ctx.result().fatal = fatal;

        AnatomyCapabilityReport report;
        report.slotsMilli = AnatomyStepContext::computeCapabilitySlots(ctx.profile(), ctx.state());
        report.fatal = fatal;

        const auto& rules = ctx.profile().rules;
        if (rules.crawlSlotId > 0) {
            const auto it = report.slotsMilli.find(rules.crawlSlotId);
            const int32_t val = it == report.slotsMilli.end() ? 0 : it->second;
            report.crawling = val <= rules.crawlThresholdMilli;
        }
        if (rules.knockdownSlotId > 0) {
            const auto prevIt = previousSlots.find(rules.knockdownSlotId);
            const auto currIt = report.slotsMilli.find(rules.knockdownSlotId);
            const int32_t prevVal = prevIt == previousSlots.end() ? 0 : prevIt->second;
            const int32_t currVal = currIt == report.slotsMilli.end() ? 0 : currIt->second;
            report.knockedDown = (prevVal - currVal) >= rules.knockdownDropMilli;
        }
        for (int32_t slotId : rules.disarmSlotIds) {
            const auto prevIt = previousSlots.find(slotId);
            const auto currIt = report.slotsMilli.find(slotId);
            const int32_t prevVal = prevIt == previousSlots.end() ? 0 : prevIt->second;
            const int32_t currVal = currIt == report.slotsMilli.end() ? 0 : currIt->second;
            if (prevVal > rules.disarmThresholdMilli && currVal <= rules.disarmThresholdMilli) {
                report.disarmedSlots.push_back(slotId);
            }
        }
        if (rules.staggerTraumaThresholdMilli > 0 &&
            tickTraumaMilli >= rules.staggerTraumaThresholdMilli) {
            report.staggered = true;
        }

        report.support = AnatomySupportEvaluator::evaluate(
            ctx.profile(), ctx.state(), report, impactSummary);

        ctx.result().capabilities = std::move(report);
    }
};

} // namespace aiverse::lib::mechanics
