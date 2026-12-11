#pragma once
// anatomy-damage: deterministic Fixed-point hit-zone geometry resolver over CombatShape.
// Supports raycasts with through-penetration, radial blasts / shotgun cones, and
// cut-plane alignment against each zone's bone axis. Detached/gibbed zones are skipped.

#include "AnatomyBuilder.h"
#include <algorithm>
#include <tuple>

namespace aiverse::lib::mechanics {

struct AnatomyRayHitCandidate {
    int64_t zoneId = 0;
    Fixed fraction{};
    Vec3 worldPoint{};
    Vec3 localPoint{};
};

// Optional 3D orthonormal basis for 6-DOF tilted box hitboxes (ragdolls, toppled mechs,
// wall-climbing spiders). When enabled == false, AnatomyHitResolver falls back to the
// canonical CombatShape::yaw rotation around +Y (100% backward-compatible).
struct AnatomyOrientedBoxBasis {
    Vec3 right{1_fx, Fixed{}, Fixed{}};
    Vec3 up{Fixed{}, 1_fx, Fixed{}};
    Vec3 forward{Fixed{}, Fixed{}, 1_fx};
    bool enabled = false;

    bool isValid() const noexcept {
        if (!enabled) {
            return true;
        }
        return policyBounded(right) && policyBounded(up) && policyBounded(forward) &&
            right.lengthSq().raw > 0 && up.lengthSq().raw > 0 && forward.lengthSq().raw > 0;
    }

    AnatomyOrientedBoxBasis rotatedYaw(Fixed yaw) const noexcept {
        if (!enabled || yaw.raw == 0) {
            return *this;
        }
        AnatomyOrientedBoxBasis out;
        out.right = rotateYaw(right, yaw);
        out.up = rotateYaw(up, yaw);
        out.forward = rotateYaw(forward, yaw);
        out.enabled = true;
        return out;
    }
};

class AnatomyHitResolver final {
public:
    // Returns |dot(normalize(direction), normalize(boneAxis))| scaled to 0..1000.
    // 0 means strictly perpendicular (ideal cross-cut); 1000 means parallel glancing hit.
    static int32_t evaluateCutAlignmentMilli(Vec3 direction, Vec3 boneAxis) noexcept {
        if (direction.lengthSq().raw <= 0 || boneAxis.lengthSq().raw <= 0) {
            return kAnatomyMilliScale;
        }
        const Vec3 dirN = fxNormalize(direction);
        const Vec3 axisN = fxNormalize(boneAxis);
        const Fixed absDot = fxClamp(fxAbs(dirN.dot(axisN)), Fixed{}, 1_fx);
        return static_cast<int32_t>(
            std::clamp<int64_t>((absDot.raw * kAnatomyMilliScale) / Fixed::kOne, 0, kAnatomyMilliScale));
    }

    // Direct 6-DOF Fixed-point ray vs oriented box intersection helper.
    // Returns entry fraction t in [0, 1] along [origin, origin + delta], or nullopt on miss.
    static std::optional<Fixed> intersectRayOrientedBox(
        Vec3 origin,
        Vec3 delta,
        Vec3 center,
        Vec3 half,
        const AnatomyOrientedBoxBasis& basis) noexcept {
        if (!basis.isValid()) {
            return std::nullopt;
        }
        const Vec3 r = fxNormalize(basis.right);
        const Vec3 u = fxNormalize(basis.up);
        const Vec3 f = fxNormalize(basis.forward);
        const Vec3 rel = origin - center;
        const Vec3 localOrigin{rel.dot(r), rel.dot(u), rel.dot(f)};
        const Vec3 localDelta{delta.dot(r), delta.dot(u), delta.dot(f)};
        return intersectLocalAabb(localOrigin, localDelta, half);
    }

    static Fixed pointOrientedBoxCoreSq(
        Vec3 p,
        Vec3 center,
        Vec3 half,
        const AnatomyOrientedBoxBasis& basis) noexcept {
        if (!basis.enabled || !basis.isValid()) {
            const Vec3 local = p - center;
            const Vec3 clamped{
                fxClamp(local.x, -half.x, half.x),
                fxClamp(local.y, -half.y, half.y),
                fxClamp(local.z, -half.z, half.z)
            };
            return (local - clamped).lengthSq();
        }
        const Vec3 r = fxNormalize(basis.right);
        const Vec3 u = fxNormalize(basis.up);
        const Vec3 f = fxNormalize(basis.forward);
        const Vec3 rel = p - center;
        const Vec3 local{rel.dot(r), rel.dot(u), rel.dot(f)};
        const Vec3 clamped{
            fxClamp(local.x, -half.x, half.x),
            fxClamp(local.y, -half.y, half.y),
            fxClamp(local.z, -half.z, half.z)
        };
        return (local - clamped).lengthSq();
    }

    // Resolves ordered ray intersections against all alive zones with local CombatShape.
    // Supports through-penetration (e.g. sniper round passing through forearm into chest).
    // Optional `zoneBoxBases` overrides yaw-only Box orientation per zoneId with a full 3D basis.
    static std::optional<std::vector<AnatomyHitInput>> resolveRayHits(
        const AnatomyProfileDef& profile,
        const AnatomyBodyState& state,
        const CombatPose& bodyPose,
        Vec3 rayOrigin,
        Vec3 rayEnd,
        AnatomyDamageType damageType,
        int32_t basePower,
        uint32_t maxPenetrations = 2,
        int32_t energyLossPerZoneMilli = 350,
        int32_t impulseScaleMilli = 1000,
        const std::map<int64_t, AnatomyOrientedBoxBasis>* zoneBoxBases = nullptr) {
        if (!AnatomyProfileValidator::validateState(profile, state) ||
            !valid(bodyPose) ||
            !policyBounded(rayOrigin) || !policyBounded(rayEnd) ||
            !isValidDamageType(damageType) ||
            basePower <= 0 || basePower > kAnatomyMaxLayerIntegrity ||
            maxPenetrations == 0 ||
            energyLossPerZoneMilli < 0 || energyLossPerZoneMilli > kAnatomyMilliScale ||
            impulseScaleMilli < 0 || impulseScaleMilli > 100000) {
            return std::nullopt;
        }
        if (zoneBoxBases) {
            for (const auto& [zid, basis] : *zoneBoxBases) {
                (void)zid;
                if (!basis.isValid()) {
                    return std::nullopt;
                }
            }
        }

        const Vec3 delta = rayEnd - rayOrigin;
        if (delta.lengthSq().raw <= 0) {
            return std::nullopt;
        }

        std::vector<AnatomyRayHitCandidate> candidates;
        for (const auto& [zoneId, zoneDef] : profile.zones) {
            if (!zoneDef.hasLocalShape) {
                continue;
            }
            const auto stateIt = state.zones.find(zoneId);
            if (stateIt == state.zones.end() || !stateIt->second.isAlive()) {
                continue;
            }
            const CombatShape worldShape = toWorld(zoneDef.localShape, bodyPose);
            const AnatomyOrientedBoxBasis* basisPtr = nullptr;
            AnatomyOrientedBoxBasis worldBasis{};
            if (zoneBoxBases && worldShape.kind == ShapeKind::Box) {
                const auto bIt = zoneBoxBases->find(zoneId);
                if (bIt != zoneBoxBases->end() && bIt->second.enabled) {
                    worldBasis = bIt->second.rotatedYaw(bodyPose.yaw);
                    basisPtr = &worldBasis;
                }
            }
            const auto hitFraction = intersectRayShape(rayOrigin, delta, worldShape, basisPtr);
            if (!hitFraction) {
                continue;
            }
            const Vec3 worldPoint = rayOrigin + delta * (*hitFraction);
            const Vec3 localPoint = rotateYaw(worldPoint - bodyPose.position, -bodyPose.yaw);
            candidates.push_back({zoneId, *hitFraction, worldPoint, localPoint});
        }

        std::sort(candidates.begin(), candidates.end(),
                  [](const AnatomyRayHitCandidate& a, const AnatomyRayHitCandidate& b) {
                      return std::tie(a.fraction.raw, a.zoneId) < std::tie(b.fraction.raw, b.zoneId);
                  });

        const Vec3 localDirection = fxNormalize(rotateYaw(delta, -bodyPose.yaw));
        std::vector<AnatomyHitInput> hits;
        int32_t remainingPower = basePower;

        for (std::size_t i = 0; i < candidates.size() && i < maxPenetrations; ++i) {
            if (remainingPower <= 0) {
                break;
            }
            AnatomyHitInput hit;
            hit.zoneId = candidates[i].zoneId;
            hit.damageType = damageType;
            hit.amount = remainingPower;
            hit.localPoint = candidates[i].localPoint;
            hit.direction = localDirection;
            hit.impulseScaleMilli = impulseScaleMilli;
            hit.traumaAmountMilli = std::min<int32_t>(remainingPower, 1000);
            hits.push_back(hit);

            remainingPower = static_cast<int32_t>(
                (int64_t(remainingPower) * (kAnatomyMilliScale - energyLossPerZoneMilli)) /
                kAnatomyMilliScale);
        }
        return hits;
    }

    // Resolves radial blast / close-range explosive damage across all alive zones in range.
    static std::optional<std::vector<AnatomyHitInput>> resolveBlastHits(
        const AnatomyProfileDef& profile,
        const AnatomyBodyState& state,
        const CombatPose& bodyPose,
        Vec3 blastCenter,
        Fixed radius,
        AnatomyDamageType damageType,
        int32_t maxPower,
        int32_t maxImpulseScaleMilli = 1500,
        const std::map<int64_t, AnatomyOrientedBoxBasis>* zoneBoxBases = nullptr) {
        if (!AnatomyProfileValidator::validateState(profile, state) ||
            !valid(bodyPose) || !policyBounded(blastCenter) ||
            radius.raw <= 0 || radius > kCombatSizeLimit ||
            !isValidDamageType(damageType) ||
            maxPower <= 0 || maxPower > kAnatomyMaxLayerIntegrity ||
            maxImpulseScaleMilli < 0 || maxImpulseScaleMilli > 100000) {
            return std::nullopt;
        }
        if (zoneBoxBases) {
            for (const auto& [zid, basis] : *zoneBoxBases) {
                (void)zid;
                if (!basis.isValid()) {
                    return std::nullopt;
                }
            }
        }

        struct BlastTarget {
            int64_t zoneId = 0;
            Fixed distSq{};
            Fixed effectiveRadius{};
            Vec3 worldCenter{};
        };

        std::vector<BlastTarget> targets;
        for (const auto& [zoneId, zoneDef] : profile.zones) {
            if (!zoneDef.hasLocalShape) {
                continue;
            }
            const auto stateIt = state.zones.find(zoneId);
            if (stateIt == state.zones.end() || !stateIt->second.isAlive()) {
                continue;
            }
            const CombatShape worldShape = toWorld(zoneDef.localShape, bodyPose);
            const AnatomyOrientedBoxBasis* basisPtr = nullptr;
            AnatomyOrientedBoxBasis worldBasis{};
            if (zoneBoxBases && worldShape.kind == ShapeKind::Box) {
                const auto bIt = zoneBoxBases->find(zoneId);
                if (bIt != zoneBoxBases->end() && bIt->second.enabled) {
                    worldBasis = bIt->second.rotatedYaw(bodyPose.yaw);
                    basisPtr = &worldBasis;
                }
            }
            const Fixed coreDistSq = pointShapeCoreSq(blastCenter, worldShape, basisPtr);
            const Fixed reach = radius + worldShape.radius;
            if (coreDistSq > reach * reach) {
                continue;
            }
            const Vec3 center = shapeCenter(worldShape);
            targets.push_back({zoneId, coreDistSq, reach, center});
        }

        std::sort(targets.begin(), targets.end(),
                  [](const BlastTarget& a, const BlastTarget& b) {
                      return std::tie(a.distSq.raw, a.zoneId) < std::tie(b.distSq.raw, b.zoneId);
                  });

        std::vector<AnatomyHitInput> hits;
        for (const auto& target : targets) {
            const Fixed dist = fxSqrt(target.distSq);
            const Fixed falloff = fxClamp(
                1_fx - (dist / target.effectiveRadius), Fixed::fromRatio(1, 10), 1_fx);
            const int32_t scaledPower = static_cast<int32_t>(
                std::max<int64_t>(1, (int64_t(maxPower) * falloff.raw) / Fixed::kOne));
            const int32_t scaledImpulse = static_cast<int32_t>(
                (int64_t(maxImpulseScaleMilli) * falloff.raw) / Fixed::kOne);

            Vec3 worldDir = target.worldCenter - blastCenter;
            if (worldDir.lengthSq().raw <= 0) {
                worldDir = Vec3{Fixed{}, 1_fx, Fixed{}};
            } else {
                worldDir = fxNormalize(worldDir);
            }

            AnatomyHitInput hit;
            hit.zoneId = target.zoneId;
            hit.damageType = damageType;
            hit.amount = scaledPower;
            hit.localPoint = rotateYaw(target.worldCenter - bodyPose.position, -bodyPose.yaw);
            hit.direction = rotateYaw(worldDir, -bodyPose.yaw);
            hit.impulseScaleMilli = scaledImpulse;
            hit.traumaAmountMilli = std::min<int32_t>(scaledPower, 1000);
            hits.push_back(hit);
        }
        return hits;
    }

private:
    static Vec3 shapeCenter(const CombatShape& s) noexcept {
        if (s.kind == ShapeKind::Capsule) {
            return (s.a + s.b) * Fixed::fromRatio(1, 2);
        }
        return s.a;
    }

    static Fixed pointSegmentDistSq(Vec3 p, Vec3 a, Vec3 b) noexcept {
        const Vec3 ab = b - a;
        const Fixed lenSq = ab.lengthSq();
        if (lenSq.raw <= 0) {
            return (p - a).lengthSq();
        }
        const Fixed t = fxClamp((p - a).dot(ab) / lenSq, Fixed{}, 1_fx);
        return (p - (a + ab * t)).lengthSq();
    }

    // Squared distance from a point to a CombatShape core using only public CombatActions APIs.
    static Fixed pointShapeCoreSq(Vec3 p,
                                  const CombatShape& s,
                                  const AnatomyOrientedBoxBasis* boxBasis = nullptr) noexcept {
        if (s.kind == ShapeKind::Sphere) {
            return (p - s.a).lengthSq();
        }
        if (s.kind == ShapeKind::Capsule) {
            return pointSegmentDistSq(p, s.a, s.b);
        }
        if (boxBasis && boxBasis->enabled) {
            return pointOrientedBoxCoreSq(p, s.a, s.half, *boxBasis);
        }
        const Vec3 local = rotateYaw(p - s.a, -s.yaw);
        const Vec3 clamped{
            fxClamp(local.x, -s.half.x, s.half.x),
            fxClamp(local.y, -s.half.y, s.half.y),
            fxClamp(local.z, -s.half.z, s.half.z)
        };
        return (local - clamped).lengthSq();
    }

    // Deterministic Fixed-point ray [origin, origin + delta] vs CombatShape entry fraction in [0, 1].
    static std::optional<Fixed> intersectRayShape(
        Vec3 origin,
        Vec3 delta,
        const CombatShape& shape,
        const AnatomyOrientedBoxBasis* boxBasis = nullptr) noexcept {
        if (shape.kind == ShapeKind::Box) {
            return intersectRayBox(origin, delta, shape, boxBasis);
        }

        // For Sphere and Capsule, distance^2(ray(t), shapeCore) is convex in t in [0, 1].
        const Fixed radiusSq = shape.radius * shape.radius;
        auto distSqAt = [&](int64_t tRaw) -> Fixed {
            const Vec3 p = origin + delta * Fixed::fromRaw(tRaw);
            return pointShapeCoreSq(p, shape, nullptr);
        };

        if (distSqAt(0) <= radiusSq) {
            return Fixed{};
        }

        // Ternary search finds the closest point along the segment.
        int64_t lo = 0;
        int64_t hi = Fixed::kOne;
        while (hi - lo > 3) {
            const int64_t m1 = lo + (hi - lo) / 3;
            const int64_t m2 = hi - (hi - lo) / 3;
            if (distSqAt(m1) <= distSqAt(m2)) {
                hi = m2;
            } else {
                lo = m1;
            }
        }
        int64_t bestT = lo;
        Fixed bestDistSq = distSqAt(lo);
        for (int64_t t = lo + 1; t <= hi; ++t) {
            const Fixed d = distSqAt(t);
            if (d < bestDistSq) {
                bestDistSq = d;
                bestT = t;
            }
        }
        if (bestDistSq > radiusSq) {
            return std::nullopt;
        }

        // Binary search on [0, bestT] to locate the exact first entry fraction.
        int64_t left = 0;
        int64_t right = bestT;
        while (right - left > 1) {
            const int64_t mid = left + (right - left) / 2;
            if (distSqAt(mid) <= radiusSq) {
                right = mid;
            } else {
                left = mid;
            }
        }
        return Fixed::fromRaw(right);
    }

    static std::optional<Fixed> intersectLocalAabb(Vec3 localOrigin,
                                                   Vec3 localDelta,
                                                   Vec3 half) noexcept {
        Fixed tMin{};
        Fixed tMax = 1_fx;
        const Fixed o[3] = {localOrigin.x, localOrigin.y, localOrigin.z};
        const Fixed d[3] = {localDelta.x, localDelta.y, localDelta.z};
        const Fixed h[3] = {half.x, half.y, half.z};

        for (int32_t axis = 0; axis < 3; ++axis) {
            if (d[axis].raw == 0) {
                if (o[axis] < -h[axis] || o[axis] > h[axis]) {
                    return std::nullopt;
                }
                continue;
            }
            Fixed t0 = (-h[axis] - o[axis]) / d[axis];
            Fixed t1 = (h[axis] - o[axis]) / d[axis];
            if (t0 > t1) {
                std::swap(t0, t1);
            }
            tMin = fxMax(tMin, t0);
            tMax = fxMin(tMax, t1);
            if (tMin > tMax) {
                return std::nullopt;
            }
        }
        return tMin;
    }

    static std::optional<Fixed> intersectRayBox(
        Vec3 origin,
        Vec3 delta,
        const CombatShape& box,
        const AnatomyOrientedBoxBasis* boxBasis = nullptr) noexcept {
        if (boxBasis && boxBasis->enabled) {
            return intersectRayOrientedBox(origin, delta, box.a, box.half, *boxBasis);
        }
        const Vec3 localOrigin = rotateYaw(origin - box.a, -box.yaw);
        const Vec3 localDelta = rotateYaw(delta, -box.yaw);
        return intersectLocalAabb(localOrigin, localDelta, box.half);
    }
};

} // namespace aiverse::lib::mechanics
