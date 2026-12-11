#pragma once
// Single-source-of-truth per-frame cached animated hitbox sync across heterogeneous
// Schism archetypes (Humanoid VIVID, Combat Mech, 6/8-Legged Spider, Destructible Props).
// Eliminates per-pellet/per-draw AnatomyProfileDef deep copies, supports live bone-pair
// IK capsules, and supplies 6-DOF AnatomyOrientedBoxBasis for tilted/toppled/wall boxes.
// Quantizes presentation float transforms -> mm Q47.16 Fixed strictly at the sim boundary.

#include "engine/render/Animation.h"
#include "engine/render/Renderer3D.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct ZoneHitboxBinding {
    int64_t zoneId = 0;
    int anchorNode = -1;
    int endNode = -1;            // >= 0: bind Capsule endpoints directly to (anchorNode, endNode)
    float extraCapsuleRadius = 0.0f;
};

class ActorHitboxSync final {
public:
    static Vec3 toFixedMillimeters(render::float3 v) noexcept {
        return {
            Fixed::fromRatio(static_cast<int64_t>(std::llround(static_cast<double>(v.x) * 1000.0)), 1000),
            Fixed::fromRatio(static_cast<int64_t>(std::llround(static_cast<double>(v.y) * 1000.0)), 1000),
            Fixed::fromRatio(static_cast<int64_t>(std::llround(static_cast<double>(v.z) * 1000.0)), 1000)
        };
    }

    static render::float3 fromFixedVec(Vec3 v) noexcept {
        return {
            static_cast<float>(v.x.toDouble()),
            static_cast<float>(v.y.toDouble()),
            static_cast<float>(v.z.toDouble())
        };
    }

    // Configures cached bindings once at actor init (or model reload). Zero per-frame map allocs.
    void bind(const lib::mechanics::AnatomyProfileDef& baseProfile,
              const render::Model& model,
              const std::map<int64_t, int>& zoneToAnchorNode,
              const std::vector<ZoneHitboxBinding>& overrides = {}) {
        baseProfile_ = baseProfile;
        posedProfile_ = baseProfile;
        zoneBoxBases_.clear();
        bindings_.clear();
        synced_ = false;

        std::map<int64_t, ZoneHitboxBinding> byZone;
        for (const auto& [zid, anchor] : zoneToAnchorNode) {
            ZoneHitboxBinding b;
            b.zoneId = zid;
            b.anchorNode = anchor;
            byZone[zid] = b;
        }
        for (const auto& ov : overrides) {
            if (ov.zoneId > 0) {
                byZone[ov.zoneId] = ov;
            }
        }

        for (const auto& [zid, def] : baseProfile_.zones) {
            if (!def.hasLocalShape) {
                continue;
            }
            CachedZoneEntry entry;
            entry.zoneId = zid;
            entry.baseShape = def.localShape;
            if (const auto bIt = byZone.find(zid); bIt != byZone.end()) {
                entry.anchorNode = bIt->second.anchorNode;
                entry.endNode = bIt->second.endNode;
                entry.extraCapsuleRadius = bIt->second.extraCapsuleRadius;
            }
            if (entry.anchorNode >= 0 &&
                static_cast<std::size_t>(entry.anchorNode) < model.bindWorld.size()) {
                entry.bindWorldInv = model.bindWorld[static_cast<std::size_t>(entry.anchorNode)].inverse();
                entry.hasBindInv = true;
            }
            if (def.localShape.kind == lib::mechanics::ShapeKind::Box) {
                lib::mechanics::AnatomyOrientedBoxBasis basis{};
                basis.enabled = true;
                zoneBoxBases_[zid] = basis;
            }
            bindings_.push_back(entry);
        }
    }

    // Refreshes damageConfig / zone metadata if realism preset toggles without redoing node setup.
    void updateBaseProfile(const lib::mechanics::AnatomyProfileDef& baseProfile,
                           const render::Model& model,
                           const std::map<int64_t, int>& zoneToAnchorNode,
                           const std::vector<ZoneHitboxBinding>& overrides = {}) {
        bind(baseProfile, model, zoneToAnchorNode, overrides);
    }

    // Updates cached posed shapes & 6-DOF box bases ONCE per frame from live nodeWorld_.
    void syncFromLivePose(const render::mat4& modelToBody,
                          const std::vector<render::mat4>& liveNodeWorld) {
        using namespace render;
        using namespace lib::mechanics;

        if (bindings_.empty() || liveNodeWorld.empty()) {
            return;
        }
        const mat4 bodyToModel = modelToBody.inverse();

        for (const auto& entry : bindings_) {
            auto zIt = posedProfile_.zones.find(entry.zoneId);
            if (zIt == posedProfile_.zones.end() || !zIt->second.hasLocalShape) {
                continue;
            }
            CombatShape& dst = zIt->second.localShape;
            dst = entry.baseShape;

            // Mode A: Direct bone-pair endpoint capsule tracking (e.g. 2-bone IK Spider legs).
            if (dst.kind == ShapeKind::Capsule &&
                entry.anchorNode >= 0 && entry.endNode >= 0 &&
                static_cast<std::size_t>(entry.anchorNode) < liveNodeWorld.size() &&
                static_cast<std::size_t>(entry.endNode) < liveNodeWorld.size()) {
                const mat4 mA = modelToBody * liveNodeWorld[static_cast<std::size_t>(entry.anchorNode)];
                const mat4 mB = modelToBody * liveNodeWorld[static_cast<std::size_t>(entry.endNode)];
                const float3 pA{mA.m[12], mA.m[13], mA.m[14]};
                const float3 pB{mB.m[12], mB.m[13], mB.m[14]};
                dst.a = toFixedMillimeters(pA);
                dst.b = toFixedMillimeters(pB);
                if (entry.extraCapsuleRadius > 0.0f) {
                    const float baseR = static_cast<float>(entry.baseShape.radius.toDouble());
                    dst.radius = Fixed::fromRatio(
                        static_cast<int64_t>(std::llround(static_cast<double>(baseR + entry.extraCapsuleRadius) * 1000.0)),
                        1000);
                }
                continue;
            }

            // Mode B: Rigid anchor bone delta transform (exact 6-DOF for Sphere, Capsule, and OBB Box).
            if (!entry.hasBindInv || entry.anchorNode < 0 ||
                static_cast<std::size_t>(entry.anchorNode) >= liveNodeWorld.size()) {
                continue;
            }

            const mat4 deltaBody =
                modelToBody * liveNodeWorld[static_cast<std::size_t>(entry.anchorNode)] *
                entry.bindWorldInv * bodyToModel;

            auto xformPt = [&](Vec3 p) -> Vec3 {
                return toFixedMillimeters(deltaBody.transformPoint(fromFixedVec(p)));
            };

            if (dst.kind == ShapeKind::Sphere) {
                dst.a = xformPt(entry.baseShape.a);
            } else if (dst.kind == ShapeKind::Capsule) {
                dst.a = xformPt(entry.baseShape.a);
                dst.b = xformPt(entry.baseShape.b);
            } else if (dst.kind == ShapeKind::Box) {
                dst.a = xformPt(entry.baseShape.a);

                // Extract full 3D orthonormal basis for 6-DOF OBB ray & blast resolution.
                const float yawRad = static_cast<float>(entry.baseShape.yaw.toDouble()) * 6.28318530718f;
                const float cy = std::cos(yawRad);
                const float sy = std::sin(yawRad);
                const float3 baseRight{cy, 0.0f, -sy};
                const float3 baseUp{0.0f, 1.0f, 0.0f};
                const float3 baseFwd{sy, 0.0f, cy};

                float3 r = deltaBody.transformDir(baseRight);
                float3 u = deltaBody.transformDir(baseUp);
                float3 f = deltaBody.transformDir(baseFwd);
                const float rLen = length(r);
                const float uLen = length(u);
                const float fLen = length(f);

                if (rLen > 1e-4f && uLen > 1e-4f && fLen > 1e-4f) {
                    r = r * (1.0f / rLen);
                    f = normalize(cross(r, u));
                    u = normalize(cross(f, r));

                    AnatomyOrientedBoxBasis basis;
                    basis.right   = toFixedMillimeters(r);
                    basis.up      = toFixedMillimeters(u);
                    basis.forward = toFixedMillimeters(f);
                    basis.enabled = true;
                    zoneBoxBases_[entry.zoneId] = basis;

                    // Keep yaw updated too for upright compatibility / legacy callers.
                    if (std::hypot(f.x, f.z) > 1e-4f) {
                        const float turns = std::atan2(f.x, f.z) / 6.28318530718f;
                        dst.yaw = wrapTurns(Fixed::fromRatio(
                            static_cast<int64_t>(std::llround(static_cast<double>(turns) * 1000.0)), 1000));
                    }
                }
            }
        }
        synced_ = true;
    }

    // Raycast against cached posed hitboxes with full 6-DOF OBB basis support.
    std::optional<std::vector<lib::mechanics::AnatomyHitInput>> resolveRayHits(
        const lib::mechanics::AnatomyBodyState& state,
        const render::mat4& inverseBodyFrame,
        render::float3 worldOrigin,
        render::float3 worldEnd,
        lib::mechanics::AnatomyDamageType damageType,
        int32_t basePower,
        uint32_t maxPenetrations = 1u,
        int32_t energyLossPerZoneMilli = 300,
        int32_t impulseScaleMilli = 1000) const {
        using namespace lib::mechanics;
        const CombatPose identityPose{{Fixed{}, Fixed{}, Fixed{}}, Fixed{}};
        const render::float3 localOrigin = inverseBodyFrame.transformPoint(worldOrigin);
        const render::float3 localEnd = inverseBodyFrame.transformPoint(worldEnd);
        return AnatomyHitResolver::resolveRayHits(
            posedProfile_, state, identityPose,
            toFixedMillimeters(localOrigin), toFixedMillimeters(localEnd),
            damageType, basePower, maxPenetrations, energyLossPerZoneMilli, impulseScaleMilli,
            zoneBoxBases_.empty() ? nullptr : &zoneBoxBases_);
    }

    // Radial blast against cached posed hitboxes with full 6-DOF OBB basis support.
    std::optional<std::vector<lib::mechanics::AnatomyHitInput>> resolveBlastHits(
        const lib::mechanics::AnatomyBodyState& state,
        const render::mat4& inverseBodyFrame,
        render::float3 blastWorldCenter,
        Fixed radius,
        lib::mechanics::AnatomyDamageType damageType,
        int32_t maxPower,
        int32_t maxImpulseScaleMilli = 1500) const {
        using namespace lib::mechanics;
        const CombatPose identityPose{{Fixed{}, Fixed{}, Fixed{}}, Fixed{}};
        const render::float3 localCenter = inverseBodyFrame.transformPoint(blastWorldCenter);
        return AnatomyHitResolver::resolveBlastHits(
            posedProfile_, state, identityPose,
            toFixedMillimeters(localCenter), radius,
            damageType, maxPower, maxImpulseScaleMilli,
            zoneBoxBases_.empty() ? nullptr : &zoneBoxBases_);
    }

    render::float3 zoneCenterWorld(int64_t zoneId,
                                   const render::mat4& bodyWorld,
                                   render::float3 fallbackLocal = {0.0f, 1.2f, 0.0f}) const noexcept {
        const auto it = posedProfile_.zones.find(zoneId);
        if (it == posedProfile_.zones.end() || !it->second.hasLocalShape) {
            return bodyWorld.transformPoint(fallbackLocal);
        }
        const auto& s = it->second.localShape;
        render::float3 localCenter = fromFixedVec(s.a);
        if (s.kind == lib::mechanics::ShapeKind::Capsule) {
            localCenter = (localCenter + fromFixedVec(s.b)) * 0.5f;
        }
        return bodyWorld.transformPoint(localCenter);
    }

    // Draws true 6-DOF oriented boxes, properly aligned capsules, and spheres from cached shapes.
    void drawDebugHitboxes(render::Renderer3D& renderer,
                           const lib::mechanics::AnatomyBodyState& state,
                           const render::mat4& bodyWorld) const {
        using namespace render;
        using namespace lib::mechanics;

        auto drawCircle = [&](float3 center, float3 uAxis, float3 vAxis, float radius, uint32_t col) {
            constexpr int kSegs = 16;
            for (int i = 0; i < kSegs; ++i) {
                const float a0 = static_cast<float>(i) * 6.2831853f / static_cast<float>(kSegs);
                const float a1 = static_cast<float>(i + 1) * 6.2831853f / static_cast<float>(kSegs);
                const float3 p0 = center + uAxis * (std::cos(a0) * radius) + vAxis * (std::sin(a0) * radius);
                const float3 p1 = center + uAxis * (std::cos(a1) * radius) + vAxis * (std::sin(a1) * radius);
                renderer.line(bodyWorld.transformPoint(p0), bodyWorld.transformPoint(p1), col);
            }
        };

        for (const auto& [zoneId, def] : posedProfile_.zones) {
            if (!def.hasLocalShape) continue;
            const auto stIt = state.zones.find(zoneId);
            if (stIt == state.zones.end() || !stIt->second.isAlive()) continue;
            const auto& zs = stIt->second;

            uint32_t col = rgba(70, 235, 110, 220);
            if (zs.fractured) col = rgba(255, 80, 50, 235);
            else if (zs.exposedLayerIndex > 0) col = rgba(255, 200, 50, 230);

            const auto& s = def.localShape;
            const float3 a = fromFixedVec(s.a);
            const float3 b = fromFixedVec(s.b);
            const float r = static_cast<float>(s.radius.toDouble());

            if (s.kind == ShapeKind::Sphere) {
                drawCircle(a, {1, 0, 0}, {0, 1, 0}, r, col);
                drawCircle(a, {0, 0, 1}, {0, 1, 0}, r, col);
                drawCircle(a, {1, 0, 0}, {0, 0, 1}, r, col);
            } else if (s.kind == ShapeKind::Capsule) {
                const float3 seg = b - a;
                const float3 axis = (length(seg) > 1e-4f) ? normalize(seg) : float3{0, 1, 0};
                const float3 ref = (std::abs(axis.y) < 0.9f) ? float3{0, 1, 0} : float3{1, 0, 0};
                const float3 u = normalize(cross(axis, ref));
                const float3 v = cross(axis, u);
                drawCircle(a, u, v, r, col);
                drawCircle(b, u, v, r, col);
                const float3 offsets[4] = {u * r, u * -r, v * r, v * -r};
                for (const auto& o : offsets) {
                    renderer.line(bodyWorld.transformPoint(a + o), bodyWorld.transformPoint(b + o), col);
                }
            } else {
                const float3 h = fromFixedVec(s.half);
                float3 rAxis{1, 0, 0}, uAxis{0, 1, 0}, fAxis{0, 0, 1};
                if (const auto bIt = zoneBoxBases_.find(zoneId);
                    bIt != zoneBoxBases_.end() && bIt->second.enabled) {
                    rAxis = normalize(fromFixedVec(bIt->second.right));
                    uAxis = normalize(fromFixedVec(bIt->second.up));
                    fAxis = normalize(fromFixedVec(bIt->second.forward));
                }
                float3 corners[8];
                for (int k = 0; k < 8; ++k) {
                    const float sx = (k & 1) ? h.x : -h.x;
                    const float sy = (k & 2) ? h.y : -h.y;
                    const float sz = (k & 4) ? h.z : -h.z;
                    corners[k] = bodyWorld.transformPoint(a + rAxis * sx + uAxis * sy + fAxis * sz);
                }
                const int edges[12][2] = {
                    {0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7}
                };
                for (const auto& e : edges) {
                    renderer.line(corners[e[0]], corners[e[1]], col);
                }
            }
        }
    }

    const lib::mechanics::AnatomyProfileDef& posedProfile() const noexcept { return posedProfile_; }
    const std::map<int64_t, lib::mechanics::AnatomyOrientedBoxBasis>& boxBases() const noexcept { return zoneBoxBases_; }
    bool synced() const noexcept { return synced_; }

private:
    struct CachedZoneEntry {
        int64_t zoneId = 0;
        int anchorNode = -1;
        int endNode = -1;
        float extraCapsuleRadius = 0.0f;
        bool hasBindInv = false;
        render::mat4 bindWorldInv = render::mat4::identity();
        lib::mechanics::CombatShape baseShape{};
    };

    lib::mechanics::AnatomyProfileDef baseProfile_;
    lib::mechanics::AnatomyProfileDef posedProfile_;
    std::map<int64_t, lib::mechanics::AnatomyOrientedBoxBasis> zoneBoxBases_;
    std::vector<CachedZoneEntry> bindings_;
    bool synced_ = false;
};

} // namespace aiverse::demo::anatomy_fps
