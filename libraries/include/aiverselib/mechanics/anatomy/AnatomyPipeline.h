#pragma once
// anatomy-damage: Archon-style Damage Pipeline (Strategy + Chain of Responsibility / Passes)
// and Repair Service. Deterministic, transactional (works on a copy, commits on success).

#include "AnatomyGeometry.h"
#include "AnatomyWoundAndSupport.h"
#include <algorithm>
#include <span>

namespace aiverse::lib::mechanics {

struct AnatomyHitOutcome {
    int64_t zoneId = 0;
    int32_t effectiveSeverEnergy = 0;
    int32_t overkillEnergy = 0;
    int32_t appliedLayerDamage = 0;
    int32_t structuralDamageApplied = 0;
    int32_t mitigatedTraumaMilli = 0;
    bool reachedStructuralLayer = false;
    bool hitApplied = false;
};

// Working execution context shared across pipeline passes (Archon BuildingExteriorContext pattern).
class AnatomyStepContext final {
public:
    AnatomyStepContext(const AnatomyProfileDef& profile,
                       AnatomyBodyState& state,
                       uint32_t tick,
                       AnatomyStepResult& result)
        : profile_(profile),
          state_(state),
          tick_(tick),
          result_(result) {
        rng_.restore(state_.rngState, state_.rngInc);
    }

    const AnatomyProfileDef& profile() const noexcept { return profile_; }
    AnatomyBodyState& state() noexcept { return state_; }
    const AnatomyBodyState& state() const noexcept { return state_; }
    uint32_t tick() const noexcept { return tick_; }
    AnatomyStepResult& result() noexcept { return result_; }
    Random& rng() noexcept { return rng_; }

    void flushRng() noexcept {
        state_.rngState = rng_.state();
        state_.rngInc = rng_.inc();
    }

    const AnatomyZoneDef* findZoneDef(int64_t zoneId) const noexcept {
        const auto it = profile_.zones.find(zoneId);
        return it == profile_.zones.end() ? nullptr : &it->second;
    }

    AnatomyZoneState* findZoneState(int64_t zoneId) noexcept {
        const auto it = state_.zones.find(zoneId);
        return it == state_.zones.end() ? nullptr : &it->second;
    }

    const AnatomyZoneState* findZoneState(int64_t zoneId) const noexcept {
        const auto it = state_.zones.find(zoneId);
        return it == state_.zones.end() ? nullptr : &it->second;
    }

    bool isZoneAlive(int64_t zoneId) const noexcept {
        const auto* zs = findZoneState(zoneId);
        return zs != nullptr && zs->isAlive();
    }

    // Collects rootZoneId and all currently alive descendants in canonical ascending ID order.
    std::vector<int64_t> collectAliveSubtree(int64_t rootZoneId) const {
        std::vector<int64_t> subtree;
        if (!isZoneAlive(rootZoneId)) {
            return subtree;
        }
        subtree.push_back(rootZoneId);
        bool added = true;
        while (added) {
            added = false;
            for (const auto& [zoneId, zoneDef] : profile_.zones) {
                if (!isZoneAlive(zoneId)) {
                    continue;
                }
                if (std::find(subtree.begin(), subtree.end(), zoneId) != subtree.end()) {
                    continue;
                }
                if (std::find(subtree.begin(), subtree.end(), zoneDef.parentId) != subtree.end()) {
                    subtree.push_back(zoneId);
                    added = true;
                }
            }
        }
        std::sort(subtree.begin(), subtree.end());
        return subtree;
    }

    std::vector<int64_t> directAliveChildren(int64_t parentZoneId) const {
        std::vector<int64_t> children;
        for (const auto& [zoneId, zoneDef] : profile_.zones) {
            if (zoneDef.parentId == parentZoneId && isZoneAlive(zoneId)) {
                children.push_back(zoneId);
            }
        }
        return children;
    }

    static bool isArmorOnlyZone(const AnatomyZoneDef& def) noexcept {
        for (const auto& layer : def.layers) {
            if (layer.kind != AnatomyLayerKind::Armor) {
                return false;
            }
        }
        return !def.layers.empty();
    }

    int32_t remainingNonArmorIntegrity(int64_t zoneId) const noexcept {
        const auto* def = findZoneDef(zoneId);
        const auto* zs = findZoneState(zoneId);
        if (!def || !zs) {
            return 0;
        }
        const bool armorOnly = isArmorOnlyZone(*def);
        int64_t sum = 0;
        for (std::size_t i = 0; i < def->layers.size(); ++i) {
            if (armorOnly || def->layers[i].kind != AnatomyLayerKind::Armor) {
                sum += zs->layerIntegrity[i];
            }
        }
        return static_cast<int32_t>(std::min<int64_t>(sum, kAnatomyMaxLayerIntegrity));
    }

    int32_t maxNonArmorIntegrity(int64_t zoneId) const noexcept {
        const auto* def = findZoneDef(zoneId);
        if (!def) {
            return 0;
        }
        const bool armorOnly = isArmorOnlyZone(*def);
        int64_t sum = 0;
        for (const auto& layer : def->layers) {
            if (armorOnly || layer.kind != AnatomyLayerKind::Armor) {
                sum += layer.maxIntegrity;
            }
        }
        return static_cast<int32_t>(std::min<int64_t>(sum, kAnatomyMaxLayerIntegrity));
    }

    // Registers a new fragment in the bounded active budget, retiring oldest entries FIFO.
    uint64_t registerFragment(int64_t rootZoneId, bool isGib) {
        const uint64_t id = state_.nextFragmentId++;
        state_.activeFragments.push_back({id, rootZoneId, tick_, isGib});
        while (state_.activeFragments.size() > profile_.maxActiveFragments) {
            const auto oldest = state_.activeFragments.front();
            state_.activeFragments.erase(state_.activeFragments.begin());
            result_.retiredFragments.push_back({oldest.fragmentId, oldest.rootZoneId});
        }
        return id;
    }

    uint64_t registerWound(AnatomyWoundRecord wound) {
        if (profile_.maxPersistentWounds > 0) {
            wound.woundId = state_.nextWoundId++;
            state_.wounds.push_back(wound);
            while (state_.wounds.size() > profile_.maxPersistentWounds) {
                const uint64_t oldestId = state_.wounds.front().woundId;
                state_.wounds.erase(state_.wounds.begin());
                result_.retiredWoundIds.push_back(oldestId);
            }
        } else {
            wound.woundId = ++transientWoundCounter_;
        }
        result_.wounds.push_back(wound);
        return wound.woundId;
    }

    void removeWoundsForZone(int64_t zoneId) {
        if (state_.wounds.empty()) {
            return;
        }
        for (const auto& w : state_.wounds) {
            if (w.zoneId == zoneId) {
                result_.retiredWoundIds.push_back(w.woundId);
            }
        }
        std::erase_if(state_.wounds, [zoneId](const AnatomyWoundRecord& w) {
            return w.zoneId == zoneId;
        });
    }

    static std::map<int32_t, int32_t> computeCapabilitySlots(const AnatomyProfileDef& profile,
                                                             const AnatomyBodyState& state) {
        std::map<int32_t, int32_t> slots;
        for (const auto& [zoneId, zoneDef] : profile.zones) {
            const auto it = state.zones.find(zoneId);
            if (it == state.zones.end()) {
                continue;
            }
            const auto& zs = it->second;
            for (const auto& cap : zoneDef.capabilities) {
                int32_t contrib = cap.intactMilli;
                if (!zs.isAlive()) {
                    contrib = cap.severedMilli;
                } else if (zs.fractured) {
                    contrib = cap.fracturedMilli;
                }
                slots[cap.slotId] = std::clamp<int32_t>(
                    slots[cap.slotId] + contrib, 0, kAnatomyMilliScale);
            }
        }
        return slots;
    }

private:
    const AnatomyProfileDef& profile_;
    AnatomyBodyState& state_;
    uint32_t tick_ = 0;
    AnatomyStepResult& result_;
    Random rng_{1};
    uint64_t transientWoundCounter_ = 0;
};

// Strategy interface (C# equivalent: interface IAnatomyLayerDamagePolicy).
class IAnatomyLayerDamagePolicy {
public:
    virtual ~IAnatomyLayerDamagePolicy() = default;
    virtual AnatomyHitOutcome applyToLayers(AnatomyStepContext& ctx,
                                            const AnatomyZoneDef& zoneDef,
                                            AnatomyZoneState& zoneState,
                                            const AnatomyHitInput& hit) const = 0;
};

// Pipeline stage interface (C# equivalent: interface IAnatomyOutcomePass).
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
            // Realistic / hardened dismemberment mode: reaching 0 HP fractures/disables the zone
            // without ripping it off until effective overkill energy exceeds the scaled threshold.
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
                                   Vec3 localPoint) {
        if (detachedZone.parentId == 0 || !ctx.isZoneAlive(detachedZone.parentId)) {
            return;
        }
        ctx.result().stumpCaps.push_back({
            detachedZone.parentId,
            detachedZone.id,
            detachedZone.stumpCapId,
            localPoint,
            fxNormalize(detachedZone.localBoneAxis)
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

        emitStumpForParent(ctx, rootZone, hit.localPoint);

        const int32_t clampedMass = static_cast<int32_t>(std::min<int64_t>(totalMass, 100000000));
        const uint64_t fragmentId = ctx.registerFragment(rootZone.id, false);
        ctx.result().severedFragments.push_back({
            fragmentId,
            rootZone.id,
            subtree,
            clampedMass,
            hit.localPoint,
            computeLinearImpulse(hit.direction, hit.impulseScaleMilli, clampedMass),
            computeAngularImpulse(hit.direction, rootZone.localBoneAxis),
            false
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
        emitStumpForParent(ctx, zoneDef, hit.localPoint);

        const uint32_t rawGibCount = ctx.profile().damageConfig.maxGibChunksPerZone > 0
            ? ctx.profile().damageConfig.maxGibChunksPerZone
            : ctx.profile().maxGibsPerSever;
        const uint32_t gibCount = std::clamp<uint32_t>(
            rawGibCount, 1u, static_cast<uint32_t>(kAnatomyMaxGibsPerSever));
        const int32_t chunkMass = std::max<int32_t>(100, zoneDef.massMilli / static_cast<int32_t>(gibCount));
        const Vec3 baseDir = hit.direction.lengthSq().raw > 0
            ? fxNormalize(hit.direction)
            : Vec3{Fixed{}, 1_fx, Fixed{}};

        for (uint32_t i = 0; i < gibCount; ++i) {
            const Fixed jx = Fixed::fromRatio(int64_t(ctx.rng().below(2001)) - 1000, 1000);
            const Fixed jy = Fixed::fromRatio(int64_t(ctx.rng().below(1001)) + 200, 1000);
            const Fixed jz = Fixed::fromRatio(int64_t(ctx.rng().below(2001)) - 1000, 1000);
            const Vec3 scatterDir = fxNormalize(baseDir + Vec3{jx, jy, jz});
            const uint64_t fragId = ctx.registerFragment(zoneDef.id, true);
            ctx.result().severedFragments.push_back({
                fragId,
                zoneDef.id,
                {zoneDef.id},
                chunkMass,
                hit.localPoint,
                computeLinearImpulse(scatterDir, hit.impulseScaleMilli + 500, chunkMass),
                Vec3{jx * 8_fx, jy * 8_fx, jz * 8_fx},
                true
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
        // Post-mortem hits remain permitted when dead == true (corpse dismemberment/gibbing).
        // If repairs/reattach restore every vital zone to alive & >0 structural integrity, clear dead.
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

// Focused service for zone healing, armour repair, and regrowable reattachment/prosthetics.
class AnatomyRepairService final {
public:
    static bool apply(AnatomyStepContext& ctx, const AnatomyRepairCommand& cmd) {
        const auto* zoneDef = ctx.findZoneDef(cmd.zoneId);
        auto* zoneState = ctx.findZoneState(cmd.zoneId);
        if (!zoneDef || !zoneState || cmd.amount < 0 || cmd.amount > kAnatomyMaxLayerIntegrity) {
            return false;
        }

        switch (cmd.kind) {
            case AnatomyRepairKind::ReattachZone:
                return applyReattach(ctx, *zoneDef, *zoneState);
            case AnatomyRepairKind::HealLayer:
                return applyLayerRestore(*zoneDef, *zoneState, cmd.layerIndex, cmd.amount, false);
            case AnatomyRepairKind::RepairArmor:
                return applyLayerRestore(*zoneDef, *zoneState, cmd.layerIndex, cmd.amount, true);
        }
        return false;
    }

private:
    static bool applyReattach(AnatomyStepContext& ctx,
                              const AnatomyZoneDef& zoneDef,
                              AnatomyZoneState& zoneState) {
        if (!zoneDef.regrowable || zoneState.isAlive()) {
            return false;
        }
        // Cannot reattach a child zone while its parent zone is still detached.
        if (zoneDef.parentId != 0 && !ctx.isZoneAlive(zoneDef.parentId)) {
            return false;
        }
        zoneState.detached = false;
        zoneState.gibbed = false;
        zoneState.fractured = false;
        zoneState.exposedLayerIndex = 0;
        zoneState.accumulatedTraumaMilli = 0;
        for (std::size_t i = 0; i < zoneDef.layers.size(); ++i) {
            zoneState.layerIntegrity[i] = zoneDef.layers[i].maxIntegrity;
        }
        ctx.removeWoundsForZone(zoneDef.id);
        return true;
    }

    static bool applyLayerRestore(const AnatomyZoneDef& zoneDef,
                                  AnatomyZoneState& zoneState,
                                  int32_t layerIndex,
                                  int32_t amount,
                                  bool armorOnly) {
        if (!zoneState.isAlive() || amount <= 0) {
            return false;
        }
        if (layerIndex >= 0 && static_cast<std::size_t>(layerIndex) >= zoneDef.layers.size()) {
            return false;
        }

        bool restoredAny = false;
        for (std::size_t i = 0; i < zoneDef.layers.size(); ++i) {
            if (layerIndex >= 0 && static_cast<int32_t>(i) != layerIndex) {
                continue;
            }
            const auto& layerDef = zoneDef.layers[i];
            if (!layerDef.repairable) {
                continue;
            }
            if (armorOnly && layerDef.kind != AnatomyLayerKind::Armor) {
                continue;
            }
            if (!armorOnly && layerDef.kind == AnatomyLayerKind::Armor) {
                continue;
            }
            const int32_t before = zoneState.layerIntegrity[i];
            const int64_t restored = std::min<int64_t>(
                layerDef.maxIntegrity, int64_t(before) + int64_t(amount));
            zoneState.layerIntegrity[i] = static_cast<int32_t>(restored);
            if (zoneState.layerIntegrity[i] > before) {
                restoredAny = true;
            }
        }

        if (!restoredAny) {
            return false;
        }

        // Update exposed layer index and clear bone fracture once structural integrity recovers.
        zoneState.exposedLayerIndex = static_cast<uint8_t>(zoneDef.layers.size());
        bool boneStillBroken = false;
        for (std::size_t i = 0; i < zoneDef.layers.size(); ++i) {
            if (zoneState.layerIntegrity[i] > 0 &&
                zoneState.exposedLayerIndex == zoneDef.layers.size()) {
                zoneState.exposedLayerIndex = static_cast<uint8_t>(i);
            }
            if (isStructuralLayer(zoneDef.layers[i].kind)) {
                const int64_t curScaled = int64_t(zoneState.layerIntegrity[i]) * kAnatomyMilliScale;
                const int64_t threshold =
                    int64_t(zoneDef.layers[i].maxIntegrity) * zoneDef.fractureBoneRatioMilli;
                if (curScaled <= threshold) {
                    boneStillBroken = true;
                }
            }
        }
        if (!boneStillBroken) {
            zoneState.fractured = false;
        }
        return true;
    }
};

// Top-level transactional facade running the ordered passes over a state copy.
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
