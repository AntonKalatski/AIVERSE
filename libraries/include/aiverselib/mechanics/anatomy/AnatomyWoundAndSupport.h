#pragma once
// anatomy-damage: persistent local wound/hole emission and morphology-agnostic
// support/balance/impact telemetry for bipeds, quadrupeds, spiders, mechs, and vehicles.

#include "AnatomyGeometry.h"
#include <algorithm>
#include <vector>

namespace aiverse::lib::mechanics {

struct AnatomyTickImpactSummary {
    int64_t strongestZoneId = 0;
    Vec3 strongestLocalPoint{};
    Vec3 strongestDirection{};
    int32_t strongestImpulseMilli = 0;
};

class AnatomyWoundHelper final {
public:
    static Vec3 localShapeCenter(const AnatomyZoneDef& zoneDef) noexcept {
        if (!zoneDef.hasLocalShape) {
            return {};
        }
        const auto& s = zoneDef.localShape;
        if (s.kind == ShapeKind::Capsule) {
            return (s.a + s.b) * Fixed::fromRatio(1, 2);
        }
        return s.a;
    }

    static Fixed estimateThroughThickness(const AnatomyZoneDef& zoneDef, Vec3 dirN) noexcept {
        if (!zoneDef.hasLocalShape) {
            return policyMilli(140);
        }
        const auto& s = zoneDef.localShape;
        if (s.kind == ShapeKind::Sphere || s.kind == ShapeKind::Capsule) {
            return fxClamp(s.radius * 2_fx, policyMilli(60), policyMilli(360));
        }
        // Box thickness approximation along the normalized ray direction.
        const Fixed extent =
            fxAbs(dirN.x) * s.half.x * 2_fx +
            fxAbs(dirN.y) * s.half.y * 2_fx +
            fxAbs(dirN.z) * s.half.z * 2_fx;
        return fxClamp(extent, policyMilli(70), policyMilli(420));
    }

    static AnatomyWoundRecord buildWoundRecord(const AnatomyProfileDef& profile,
                                               const AnatomyZoneDef& zoneDef,
                                               const AnatomyZoneState& zoneState,
                                               const AnatomyHitInput& hit,
                                               int32_t appliedLayerDamage,
                                               int32_t overkillEnergy,
                                               bool reachedStructuralLayer,
                                               uint32_t tick) noexcept {
        const auto& cfg = profile.damageConfig;
        AnatomyWoundRecord rec;
        rec.zoneId = zoneDef.id;
        rec.spawnTick = tick;
        rec.damageType = hit.damageType;
        rec.localPoint = hit.localPoint;

        const Vec3 dirN = hit.direction.lengthSq().raw > 0
            ? fxNormalize(hit.direction)
            : Vec3{Fixed{}, Fixed{}, 1_fx};
        rec.localNormal = Vec3{-dirN.x, -dirN.y, -dirN.z};

        const std::size_t expIdx = zoneDef.layers.empty()
            ? 0u
            : std::min<std::size_t>(zoneState.exposedLayerIndex, zoneDef.layers.size() - 1u);
        rec.exposedKind = zoneDef.layers.empty()
            ? AnatomyLayerKind::Flesh
            : zoneDef.layers[expIdx].kind;

        const bool isHardSurface =
            rec.exposedKind == AnatomyLayerKind::Armor ||
            rec.exposedKind == AnatomyLayerKind::Mechanical ||
            rec.exposedKind == AnatomyLayerKind::Shell;

        if (isHardSurface && !reachedStructuralLayer) {
            rec.kind = AnatomyWoundKind::ArmorBreach;
        } else if (hit.damageType == AnatomyDamageType::Thermal) {
            rec.kind = AnatomyWoundKind::Burn;
        } else if (hit.damageType == AnatomyDamageType::Acid) {
            rec.kind = AnatomyWoundKind::Acid;
        } else if (hit.damageType == AnatomyDamageType::Slash) {
            rec.kind = AnatomyWoundKind::Laceration;
        } else if (zoneState.fractured && reachedStructuralLayer &&
                   (hit.amount >= 260 || hit.caliberRadiusMilli >= 16)) {
            rec.kind = AnatomyWoundKind::FractureOpening;
        } else if (cfg.allowCavityWounds && reachedStructuralLayer &&
                   (hit.damageType == AnatomyDamageType::Explosive ||
                    hit.caliberRadiusMilli >= 20 ||
                    hit.amount >= 420)) {
            rec.kind = AnatomyWoundKind::Cavity;
        } else {
            rec.kind = AnatomyWoundKind::BulletHole;
        }

        int32_t baseRadiusMm = hit.caliberRadiusMilli;
        if (baseRadiusMm <= 0) {
            switch (hit.damageType) {
                case AnatomyDamageType::Ballistic:
                    baseRadiusMm = hit.amount <= 170 ? 10
                        : (hit.amount <= 340 ? 14 : (hit.amount <= 650 ? 22 : 30));
                    break;
                case AnatomyDamageType::Pierce:
                    baseRadiusMm = 11;
                    break;
                case AnatomyDamageType::Slash:
                    baseRadiusMm = 24;
                    break;
                case AnatomyDamageType::Explosive:
                    baseRadiusMm = 52;
                    break;
                case AnatomyDamageType::Thermal:
                case AnatomyDamageType::Acid:
                    baseRadiusMm = 28;
                    break;
                default:
                    baseRadiusMm = 18;
                    break;
            }
        }
        if (rec.kind == AnatomyWoundKind::Cavity) {
            baseRadiusMm = std::max<int32_t>(baseRadiusMm, 34);
        } else if (rec.kind == AnatomyWoundKind::FractureOpening) {
            baseRadiusMm = std::max<int32_t>(baseRadiusMm, 26);
        }

        const int64_t scaledRadius =
            (int64_t(baseRadiusMm) * cfg.woundRadiusScaleMilli) / kAnatomyMilliScale;
        rec.radiusMilli = static_cast<int32_t>(std::clamp<int64_t>(scaledRadius, 6, 140));

        const int64_t rawDepth = 12 + int64_t(appliedLayerDamage + overkillEnergy) / 14;
        rec.depthMilli = static_cast<int32_t>(std::clamp<int64_t>(rawDepth, 8, 95));

        const int64_t rawSeverity = (int64_t(appliedLayerDamage + overkillEnergy) * 1000) / 500;
        rec.severityMilli = static_cast<int32_t>(std::clamp<int64_t>(rawSeverity, 120, kAnatomyMilliScale));

        const bool ballisticOrPierce =
            hit.damageType == AnatomyDamageType::Ballistic ||
            hit.damageType == AnatomyDamageType::Pierce;
        if (cfg.allowExitWounds && ballisticOrPierce && reachedStructuralLayer &&
            zoneDef.hasLocalShape && (hit.amount >= 140 || overkillEnergy > 0)) {
            const Fixed thickness = estimateThroughThickness(zoneDef, dirN);
            const Vec3 candidateExit = hit.localPoint + dirN * thickness;
            if (policyBounded(candidateExit)) {
                rec.hasExit = true;
                rec.exitLocalPoint = candidateExit;
            }
        }
        return rec;
    }
};

class AnatomySupportEvaluator final {
public:
    static AnatomySupportReport evaluate(const AnatomyProfileDef& profile,
                                         const AnatomyBodyState& state,
                                         const AnatomyCapabilityReport& caps,
                                         const AnatomyTickImpactSummary& impact) {
        AnatomySupportReport rep;
        rep.lastImpactZoneId = impact.strongestZoneId;
        rep.lastImpactLocalPoint = impact.strongestLocalPoint;
        rep.lastImpactDirection = impact.strongestDirection;
        rep.lastImpactImpulseMilli = impact.strongestImpulseMilli;

        // 1) Collect locomotion/support zones (explicit supportRole, or fallback to crawl/knockdown slot contributors).
        bool anyExplicitSupport = false;
        for (const auto& [zoneId, zoneDef] : profile.zones) {
            (void)zoneId;
            if (isLocomotionSupportRole(zoneDef.supportRole)) {
                anyExplicitSupport = true;
                break;
            }
        }

        std::vector<int64_t> supportZones;
        for (const auto& [zoneId, zoneDef] : profile.zones) {
            bool isSupport = isLocomotionSupportRole(zoneDef.supportRole);
            if (!anyExplicitSupport) {
                for (const auto& c : zoneDef.capabilities) {
                    if ((profile.rules.crawlSlotId > 0 && c.slotId == profile.rules.crawlSlotId) ||
                        (profile.rules.knockdownSlotId > 0 && c.slotId == profile.rules.knockdownSlotId)) {
                        isSupport = true;
                        break;
                    }
                }
            }
            if (isSupport) {
                supportZones.push_back(zoneId);
            }
        }

        rep.totalSupportZones = static_cast<uint32_t>(supportZones.size());
        if (!supportZones.empty()) {
            Vec3 meanCenter{};
            for (int64_t zid : supportZones) {
                meanCenter = meanCenter + AnatomyWoundHelper::localShapeCenter(profile.zones.at(zid));
            }
            const Fixed invN = Fixed::fromRatio(1, static_cast<int64_t>(supportZones.size()));
            meanCenter = meanCenter * invN;

            Vec3 shiftSum{};
            for (int64_t zid : supportZones) {
                const auto stIt = state.zones.find(zid);
                if (stIt == state.zones.end()) {
                    continue;
                }
                const auto& zs = stIt->second;
                const Vec3 rel = AnatomyWoundHelper::localShapeCenter(profile.zones.at(zid)) - meanCenter;
                if (!zs.isAlive()) {
                    ++rep.severedSupportZones;
                    rep.disabledSupportZoneIds.push_back(zid);
                    shiftSum = shiftSum + rel;
                } else if (zs.fractured) {
                    ++rep.fracturedSupportZones;
                    shiftSum = shiftSum + (rel * Fixed::fromRatio(1, 2));
                } else {
                    ++rep.intactSupportZones;
                }
            }

            if (shiftSum.lengthSq().raw > 0) {
                const Vec3 shiftN = fxNormalize(shiftSum);
                rep.balanceShiftMilli = shiftN * Fixed::fromInt(kAnatomyMilliScale);
            }

            if (rep.severedSupportZones > 0 || rep.fracturedSupportZones > 0) {
                const int64_t score =
                    int64_t(rep.severedSupportZones) * 1000 +
                    int64_t(rep.fracturedSupportZones) * 550;
                const int64_t scaled = score / static_cast<int64_t>(rep.totalSupportZones);
                rep.limpFactorMilli = static_cast<int32_t>(
                    std::clamp<int64_t>(scaled, 250, kAnatomyMilliScale));
            }
        }

        if (caps.fatal) {
            rep.collapseReason = AnatomyCollapseReason::VitalFailure;
        } else if (caps.crawling ||
                   (rep.totalSupportZones > 0 &&
                    rep.intactSupportZones == 0 && rep.fracturedSupportZones == 0)) {
            rep.collapseReason = AnatomyCollapseReason::SupportLost;
        } else if (caps.knockedDown) {
            rep.collapseReason = AnatomyCollapseReason::KnockdownImpulse;
        } else {
            rep.collapseReason = AnatomyCollapseReason::None;
        }
        return rep;
    }
};

} // namespace aiverse::lib::mechanics
