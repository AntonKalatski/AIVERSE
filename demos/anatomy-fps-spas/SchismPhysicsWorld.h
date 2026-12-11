#pragma once
// Unified Box3D rigid-body physics world for Schism (arena static colliders,
// articulated ragdolls, anchored destructible props, and pooled fractured mesh shards).
// Reuses box3d::box3d directly (presentation / demo physics only; never deterministic sim).

#include "SofArenaLevel.h"
#include "engine/geometry/fracture/MeshFractureTypes.h"
#include <box3d/box3d.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aiverse::demo::anatomy_fps {

enum SchismCollisionCategory : uint64_t {
    kCatArenaStatic = 1ull << 0,
    kCatRagdoll     = 1ull << 1,
    kCatHeavyDebris = 1ull << 2,
    kCatLightShards = 1ull << 3,
    kCatAllDynamic  = kCatRagdoll | kCatHeavyDebris | kCatLightShards,
    kCatAllRayQuery = kCatArenaStatic | kCatRagdoll | kCatHeavyDebris | kCatLightShards
};

enum class SchismPhysicsMaterial : uint8_t {
    Organic  = 0,
    Glass    = 1,
    Concrete = 2,
    Metal    = 3,
    Chitin   = 4
};

struct SchismMaterialProps {
    float density = 1000.0f;
    float friction = 0.72f;
    float restitution = 0.06f;
    float linearDamping = 0.40f;
    float angularDamping = 1.20f;
    bool lightShardCategory = false;
};

inline constexpr SchismMaterialProps schismMaterialProps(SchismPhysicsMaterial mat) noexcept {
    switch (mat) {
        case SchismPhysicsMaterial::Glass:
            return {2500.0f, 0.35f, 0.22f, 0.12f, 0.28f, true};
        case SchismPhysicsMaterial::Concrete:
            return {2300.0f, 0.80f, 0.05f, 0.24f, 0.65f, false};
        case SchismPhysicsMaterial::Metal:
            return {7800.0f, 0.55f, 0.15f, 0.18f, 0.45f, false};
        case SchismPhysicsMaterial::Chitin:
            return {1350.0f, 0.62f, 0.12f, 0.30f, 0.85f, false};
        case SchismPhysicsMaterial::Organic:
        default:
            return {1000.0f, 0.72f, 0.06f, 0.45f, 1.40f, false};
    }
}

struct SchismContactHit {
    render::float3 point{};
    render::float3 normal{0.0f, 1.0f, 0.0f};
    float approachSpeed = 0.0f;
    SchismPhysicsMaterial material = SchismPhysicsMaterial::Organic;
    uint32_t shardId = 0;
};

struct SchismShardRaycastHit {
    bool hit = false;
    float distance = 0.0f;
    render::float3 point{};
    render::float3 normal{0.0f, 1.0f, 0.0f};
    uint32_t shardId = 0;
    uint32_t userTag = 0;
    b3BodyId body{};
    SchismPhysicsMaterial material = SchismPhysicsMaterial::Organic;
};

struct DynamicShardDesc {
    render::float3 position{};
    render::quat rotation{};
    render::float3 halfExtents{0.05f, 0.05f, 0.05f};
    render::float3 linearVelocity{};
    render::float3 angularVelocity{};
    const render::float3* hullPoints = nullptr;
    int hullPointCount = 0;
    float capsuleLength = 0.0f;
    float capsuleRadius = 0.0f;
    float massOverrideKg = 0.0f;
    SchismPhysicsMaterial material = SchismPhysicsMaterial::Concrete;
    bool forceLightCategory = false;
    bool highSpeedBullet = false;
    uint32_t userTag = 0;
};

class SchismPhysicsWorld final {
public:
    static constexpr std::size_t kDefaultMaxDynamicShards = 128;
    static constexpr float kMinHalfExtent = 0.015f;

    SchismPhysicsWorld() = default;
    ~SchismPhysicsWorld() { shutdown(); }
    SchismPhysicsWorld(const SchismPhysicsWorld&) = delete;
    SchismPhysicsWorld& operator=(const SchismPhysicsWorld&) = delete;

    static b3Vec3 toB3Vec(render::float3 v) noexcept {
        return {v.x, v.y, v.z};
    }

    static render::float3 fromB3Vec(b3Vec3 v) noexcept {
        return {v.x, v.y, v.z};
    }

    static b3Quat toB3Quat(render::quat q) noexcept {
        const render::quat n = render::qnormalize(q);
        return {{n.x, n.y, n.z}, n.w};
    }

    static render::quat fromB3Quat(b3Quat q) noexcept {
        return render::qnormalize({q.v.x, q.v.y, q.v.z, q.s});
    }

    static render::quat qconjugate(render::quat q) noexcept {
        return {-q.x, -q.y, -q.z, q.w};
    }

    void init(const SofArenaLevel& level,
              std::size_t maxDynamicShards = kDefaultMaxDynamicShards) {
        shutdown();
        maxDynamicShards_ = std::max<std::size_t>(16u, maxDynamicShards);

        b3WorldDef wdef = b3DefaultWorldDef();
        wdef.gravity = {0.0f, -9.81f, 0.0f};
        wdef.workerCount = 1u;
        wdef.hitEventThreshold = 2.0f;
        wdef.enableSleep = true;
        wdef.enableContinuous = true;
        world_ = b3CreateWorld(&wdef);
        if (!b3World_IsValid(world_)) {
            return;
        }

        // Static asphalt floor slab (top face strictly at y = 0.0).
        addArenaStaticBox({0.0f, -0.5f, 0.0f}, {45.0f, 0.5f, 45.0f});
        // Perimeter walls, tactical cover, pedestals, and spider climb block.
        for (const auto& box : level.solids()) {
            const render::float3 c = (box.minPt + box.maxPt) * 0.5f;
            const render::float3 h = (box.maxPt - box.minPt) * 0.5f;
            if (h.x > 0.01f && h.y > 0.01f && h.z > 0.01f) {
                addArenaStaticBox(c, h);
            }
        }
        accumulator_ = 0.0f;
    }

    void shutdown() {
        shards_.clear();
        staticProps_.clear();
        contactHits_.clear();
        if (b3World_IsValid(world_)) {
            b3DestroyWorld(world_);
            world_ = {};
        }
        accumulator_ = 0.0f;
    }

    void step(float dt) {
        if (!b3World_IsValid(world_) || !std::isfinite(dt) || dt <= 0.0f) {
            return;
        }
        constexpr float kFixedStep = 1.0f / 60.0f;
        accumulator_ = std::min(accumulator_ + dt, 0.1f);
        int sub = 0;
        while (accumulator_ >= kFixedStep && sub < 4) {
            b3World_Step(world_, kFixedStep, 4);
            collectHitEvents();
            accumulator_ -= kFixedStep;
            ++sub;
        }
    }

    b3WorldId handle() const noexcept { return world_; }
    bool valid() const noexcept { return b3World_IsValid(world_); }

    int allocateActorGroup() noexcept {
        return ++nextActorGroup_;
    }

    const std::vector<SchismContactHit>& contactHits() const noexcept { return contactHits_; }
    void clearContactHits() noexcept { contactHits_.clear(); }

    // Adds a removable static collider for an intact or still-anchored destructible prop.
    uint32_t addStaticPropBox(render::float3 center,
                              render::float3 halfExtents,
                              render::quat rotation = {},
                              SchismPhysicsMaterial material = SchismPhysicsMaterial::Concrete) {
        if (!b3World_IsValid(world_)) {
            return 0u;
        }
        const float hx = std::max(kMinHalfExtent, halfExtents.x);
        const float hy = std::max(kMinHalfExtent, halfExtents.y);
        const float hz = std::max(kMinHalfExtent, halfExtents.z);

        b3BodyDef bd = b3DefaultBodyDef();
        bd.type = b3_staticBody;
        bd.position = toB3Vec(center);
        bd.rotation = toB3Quat(rotation);
        const b3BodyId body = b3CreateBody(world_, &bd);
        if (!b3Body_IsValid(body)) {
            return 0u;
        }

        const uint32_t propId = ++nextStaticPropId_;
        const SchismMaterialProps mp = schismMaterialProps(material);
        b3ShapeDef sd = b3DefaultShapeDef();
        sd.baseMaterial.friction = mp.friction;
        sd.baseMaterial.restitution = mp.restitution;
        sd.baseMaterial.userMaterialId = static_cast<uint64_t>(material);
        sd.filter.categoryBits = kCatArenaStatic;
        sd.filter.maskBits = kCatAllDynamic;
        sd.userData = packTag(kTagStaticProp, propId);

        const b3BoxHull hull = b3MakeBoxHull(hx, hy, hz);
        (void)b3CreateHullShape(body, &sd, &hull.base);

        staticProps_.push_back({propId, body});
        return propId;
    }

    bool removeStaticProp(uint32_t propId) {
        if (propId == 0u) {
            return false;
        }
        for (auto it = staticProps_.begin(); it != staticProps_.end(); ++it) {
            if (it->id == propId) {
                if (b3Body_IsValid(it->body)) {
                    b3DestroyBody(it->body);
                }
                staticProps_.erase(it);
                return true;
            }
        }
        return false;
    }

    void clearStaticProps() {
        for (const auto& sp : staticProps_) {
            if (b3Body_IsValid(sp.body)) {
                b3DestroyBody(sp.body);
            }
        }
        staticProps_.clear();
    }

    // Spawns a pooled dynamic Box3D body for a fractured mesh shard or detached heavy limb.
    uint32_t spawnDynamicShard(const DynamicShardDesc& desc) {
        if (!b3World_IsValid(world_)) {
            return 0u;
        }
        evictShardIfFull();

        const SchismMaterialProps mp = schismMaterialProps(desc.material);
        const bool isLight = desc.forceLightCategory || mp.lightShardCategory;
        const float hx = std::max(kMinHalfExtent, std::abs(desc.halfExtents.x));
        const float hy = std::max(kMinHalfExtent, std::abs(desc.halfExtents.y));
        const float hz = std::max(kMinHalfExtent, std::abs(desc.halfExtents.z));

        render::float3 safePos = desc.position;
        const float minY = std::max(kMinHalfExtent, std::min({hx, hy, hz})) + 0.005f;
        if (safePos.y < minY) {
            safePos.y = minY;
        }

        b3BodyDef bd = b3DefaultBodyDef();
        bd.type = b3_dynamicBody;
        bd.position = toB3Vec(safePos);
        bd.rotation = toB3Quat(desc.rotation);
        bd.linearVelocity = toB3Vec(desc.linearVelocity);
        bd.angularVelocity = toB3Vec(desc.angularVelocity);
        bd.linearDamping = mp.linearDamping;
        bd.angularDamping = mp.angularDamping;
        bd.enableSleep = true;
        bd.isAwake = true;
        bd.isBullet = desc.highSpeedBullet;

        const b3BodyId body = b3CreateBody(world_, &bd);
        if (!b3Body_IsValid(body)) {
            return 0u;
        }

        const uint32_t shardId = ++nextShardId_;
        b3ShapeDef sd = b3DefaultShapeDef();
        sd.density = mp.density;
        sd.baseMaterial.friction = mp.friction;
        sd.baseMaterial.restitution = mp.restitution;
        sd.baseMaterial.userMaterialId = static_cast<uint64_t>(desc.material);
        sd.enableHitEvents = true;
        sd.userData = packTag(kTagDynamicShard, shardId);
        if (isLight) {
            sd.filter.categoryBits = kCatLightShards;
            sd.filter.maskBits = kCatArenaStatic;
        } else {
            sd.filter.categoryBits = kCatHeavyDebris;
            sd.filter.maskBits = kCatArenaStatic | kCatRagdoll | kCatHeavyDebris;
        }

        bool shapeCreated = false;
        if (desc.hullPoints != nullptr && desc.hullPointCount >= 4) {
            const int maxSamples = std::min(desc.hullPointCount, 64);
            std::vector<b3Vec3> pts;
            pts.reserve(static_cast<std::size_t>(maxSamples));
            const int stride = std::max(1, desc.hullPointCount / maxSamples);
            for (int i = 0; i < desc.hullPointCount && static_cast<int>(pts.size()) < maxSamples; i += stride) {
                const render::float3 p = desc.hullPoints[i];
                if (std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z)) {
                    pts.push_back(toB3Vec(p));
                }
            }
            if (pts.size() >= 4u) {
                b3HullData* hull = b3CreateHull(pts.data(), static_cast<int>(pts.size()), 24);
                if (hull != nullptr) {
                    const b3ShapeId sh = b3CreateHullShape(body, &sd, hull);
                    b3DestroyHull(hull);
                    shapeCreated = b3Shape_IsValid(sh);
                }
            }
        } else if (desc.capsuleRadius > 0.0f) {
            const float rad = std::max(kMinHalfExtent, desc.capsuleRadius);
            const float halfSeg = std::max(0.01f, desc.capsuleLength * 0.5f);
            b3Capsule cap{};
            cap.center1 = {0.0f, -halfSeg, 0.0f};
            cap.center2 = {0.0f,  halfSeg, 0.0f};
            cap.radius = rad;
            const b3ShapeId sh = b3CreateCapsuleShape(body, &sd, &cap);
            shapeCreated = b3Shape_IsValid(sh);
        }

        if (!shapeCreated) {
            // Stack-allocated b3BoxHull: NEVER pass to b3DestroyHull.
            const b3BoxHull box = b3MakeBoxHull(hx, hy, hz);
            const b3ShapeId sh = b3CreateHullShape(body, &sd, &box.base);
            shapeCreated = b3Shape_IsValid(sh);
        }

        if (!shapeCreated) {
            b3DestroyBody(body);
            return 0u;
        }

        if (desc.massOverrideKg > 0.0f && std::isfinite(desc.massOverrideKg)) {
            b3MassData md = b3Body_GetMassData(body);
            if (md.mass > 1e-5f) {
                const float ratio = desc.massOverrideKg / md.mass;
                md.mass = desc.massOverrideKg;
                md.inertia.cx = {md.inertia.cx.x * ratio, md.inertia.cx.y * ratio, md.inertia.cx.z * ratio};
                md.inertia.cy = {md.inertia.cy.x * ratio, md.inertia.cy.y * ratio, md.inertia.cy.z * ratio};
                md.inertia.cz = {md.inertia.cz.x * ratio, md.inertia.cz.y * ratio, md.inertia.cz.z * ratio};
                b3Body_SetMassData(body, md);
            }
        }

        shards_.push_back({shardId, desc.userTag, body, desc.material});
        return shardId;
    }

    // Convenience adapter directly consuming core-sim's engine-agnostic ShardOutput
    // (convex hull + OBB axes + centroid + mass) for glass panes, concrete walls, and props.
    uint32_t spawnFracturedShard(const geometry::fracture::ShardOutput& shard,
                                 const render::mat4& propWorld,
                                 render::float3 linearVelocity,
                                 render::float3 angularVelocity,
                                 SchismPhysicsMaterial material,
                                 uint32_t userTag = 0u,
                                 bool highSpeedBullet = false) {
        using namespace render;
        const auto& obb = shard.props.obb;
        const float3 localCenter{obb.center[0], obb.center[1], obb.center[2]};
        const float3 localCentroid{
            shard.props.centroid[0], shard.props.centroid[1], shard.props.centroid[2]};

        const float scaleX = std::max(1e-4f, length(propWorld.transformDir({1.0f, 0.0f, 0.0f})));
        const float scaleY = std::max(1e-4f, length(propWorld.transformDir({0.0f, 1.0f, 0.0f})));
        const float scaleZ = std::max(1e-4f, length(propWorld.transformDir({0.0f, 0.0f, 1.0f})));
        const float uniformScale = (scaleX + scaleY + scaleZ) * (1.0f / 3.0f);

        // Enforce a right-handed orthonormal local OBB basis.
        float3 baseR{obb.axes[0][0], obb.axes[0][1], obb.axes[0][2]};
        float3 baseU{obb.axes[1][0], obb.axes[1][1], obb.axes[1][2]};
        if (length(baseR) < 1e-4f) baseR = {1.0f, 0.0f, 0.0f};
        else baseR = normalize(baseR);
        if (length(baseU) < 1e-4f || std::abs(dot(baseR, normalize(baseU))) > 0.99f) {
            baseU = (std::abs(baseR.y) < 0.9f) ? float3{0.0f, 1.0f, 0.0f} : float3{1.0f, 0.0f, 0.0f};
        }
        const float3 baseF = normalize(cross(baseR, baseU));
        baseU = normalize(cross(baseF, baseR));

        const float3 ax0 = normalize(propWorld.transformDir(baseR));
        const float3 ax1 = normalize(propWorld.transformDir(baseU));
        const float3 ax2 = normalize(cross(ax0, ax1));
        const float3 ortho1 = normalize(cross(ax2, ax0));

        mat4 rotM = mat4::identity();
        rotM.m[0] = ax0.x;    rotM.m[1] = ax0.y;    rotM.m[2] = ax0.z;
        rotM.m[4] = ortho1.x; rotM.m[5] = ortho1.y; rotM.m[6] = ortho1.z;
        rotM.m[8] = ax2.x;    rotM.m[9] = ax2.y;    rotM.m[10] = ax2.z;
        const quat worldRot = qnormalize(rotationOf(rotM));

        DynamicShardDesc desc;
        desc.position = propWorld.transformPoint(localCenter);
        desc.rotation = worldRot;
        desc.halfExtents = {
            std::max(kMinHalfExtent, obb.halfExtents[0] * uniformScale),
            std::max(kMinHalfExtent, obb.halfExtents[1] * uniformScale),
            std::max(kMinHalfExtent, obb.halfExtents[2] * uniformScale)
        };
        desc.linearVelocity = linearVelocity;
        desc.angularVelocity = angularVelocity;
        desc.material = material;
        desc.highSpeedBullet = highSpeedBullet;
        desc.userTag = (userTag != 0u) ? userTag : shard.shardId;
        if (shard.props.mass > 1e-4f && std::isfinite(shard.props.mass)) {
            desc.massOverrideKg = std::clamp(shard.props.mass, 0.05f, 2500.0f);
        }

        // Convert shard convex hull vertices into the matching right-handed OBB-local frame.
        std::vector<float3> localHull;
        if (shard.convexHull.valid()) {
            localHull.reserve(shard.convexHull.vertices.size());
            for (const auto& v : shard.convexHull.vertices) {
                const float3 d{v[0] - localCentroid.x, v[1] - localCentroid.y, v[2] - localCentroid.z};
                localHull.push_back({
                    dot(d, baseR) * uniformScale,
                    dot(d, baseU) * uniformScale,
                    dot(d, baseF) * uniformScale
                });
            }
            desc.position = propWorld.transformPoint(localCentroid);
            desc.hullPoints = localHull.data();
            desc.hullPointCount = static_cast<int>(localHull.size());
        }
        return spawnDynamicShard(desc);
    }

    uint32_t addStaticFracturedShard(const geometry::fracture::ShardOutput& shard,
                                     const render::mat4& propWorld,
                                     SchismPhysicsMaterial material = SchismPhysicsMaterial::Concrete) {
        using namespace render;
        const auto& obb = shard.props.obb;
        const float scaleX = std::max(1e-4f, length(propWorld.transformDir({1.0f, 0.0f, 0.0f})));
        const float scaleY = std::max(1e-4f, length(propWorld.transformDir({0.0f, 1.0f, 0.0f})));
        const float scaleZ = std::max(1e-4f, length(propWorld.transformDir({0.0f, 0.0f, 1.0f})));
        const float uniformScale = (scaleX + scaleY + scaleZ) * (1.0f / 3.0f);

        const float3 worldCenter = propWorld.transformPoint({obb.center[0], obb.center[1], obb.center[2]});
        float3 ax0 = propWorld.transformDir({obb.axes[0][0], obb.axes[0][1], obb.axes[0][2]});
        float3 ax1 = propWorld.transformDir({obb.axes[1][0], obb.axes[1][1], obb.axes[1][2]});
        ax0 = (length(ax0) > 1e-4f) ? normalize(ax0) : float3{1.0f, 0.0f, 0.0f};
        ax1 = (length(ax1) > 1e-4f) ? normalize(ax1) : float3{0.0f, 1.0f, 0.0f};
        const float3 ax2 = normalize(cross(ax0, ax1));
        const float3 ortho1 = normalize(cross(ax2, ax0));
        mat4 rotM = mat4::identity();
        rotM.m[0] = ax0.x;    rotM.m[1] = ax0.y;    rotM.m[2] = ax0.z;
        rotM.m[4] = ortho1.x; rotM.m[5] = ortho1.y; rotM.m[6] = ortho1.z;
        rotM.m[8] = ax2.x;    rotM.m[9] = ax2.y;    rotM.m[10] = ax2.z;
        return addStaticPropBox(
            worldCenter,
            {obb.halfExtents[0] * uniformScale,
             obb.halfExtents[1] * uniformScale,
             obb.halfExtents[2] * uniformScale},
            qnormalize(rotationOf(rotM)),
            material);
    }

    bool destroyDynamicShard(uint32_t shardId) {
        if (shardId == 0u) {
            return false;
        }
        for (auto it = shards_.begin(); it != shards_.end(); ++it) {
            if (it->id == shardId) {
                if (b3Body_IsValid(it->body)) {
                    b3DestroyBody(it->body);
                }
                shards_.erase(it);
                return true;
            }
        }
        return false;
    }

    void clearDynamicShards() {
        for (const auto& s : shards_) {
            if (b3Body_IsValid(s.body)) {
                b3DestroyBody(s.body);
            }
        }
        shards_.clear();
    }

    bool getShardTransform(uint32_t shardId,
                           render::float3& outPos,
                           render::quat& outRot,
                           bool* outAwake = nullptr) const {
        const DynamicShardEntry* e = findShard(shardId);
        if (!e || !b3Body_IsValid(e->body)) {
            return false;
        }
        const b3WorldTransform xf = b3Body_GetTransform(e->body);
        outPos = fromB3Vec(xf.p);
        outRot = fromB3Quat(xf.q);
        if (outAwake) {
            *outAwake = b3Body_IsAwake(e->body);
        }
        return true;
    }

    bool applyShardImpulse(uint32_t shardId,
                           render::float3 worldImpulse,
                           render::float3 worldPoint) {
        const DynamicShardEntry* e = findShard(shardId);
        if (!e || !b3Body_IsValid(e->body)) {
            return false;
        }
        b3Body_ApplyLinearImpulse(e->body, toB3Vec(worldImpulse), toB3Vec(worldPoint), true);
        return true;
    }

    bool applyShardCenterImpulse(uint32_t shardId, render::float3 worldImpulse) {
        const DynamicShardEntry* e = findShard(shardId);
        if (!e || !b3Body_IsValid(e->body)) {
            return false;
        }
        b3Body_ApplyLinearImpulseToCenter(e->body, toB3Vec(worldImpulse), true);
        return true;
    }

    std::size_t dynamicShardCount() const noexcept { return shards_.size(); }
    std::size_t maxDynamicShards() const noexcept { return maxDynamicShards_; }

    // Applies a native Box3D radial explosion to ragdolls and fractured debris.
    void applyExplosion(render::float3 center,
                        float radius,
                        float falloff,
                        float impulsePerArea,
                        uint64_t maskBits = kCatAllDynamic) {
        if (!b3World_IsValid(world_) || radius <= 0.0f) {
            return;
        }
        b3ExplosionDef def = b3DefaultExplosionDef();
        def.maskBits = maskBits;
        def.position = toB3Vec(center);
        def.radius = radius;
        def.falloff = std::max(0.1f, falloff);
        def.impulsePerArea = impulsePerArea;
        b3World_Explode(world_, &def);

        const float reachSq = (radius + def.falloff) * (radius + def.falloff);
        for (const auto& s : shards_) {
            if (!b3Body_IsValid(s.body)) continue;
            const render::float3 p = fromB3Vec(b3Body_GetPosition(s.body));
            const render::float3 d = p - center;
            if (render::dot(d, d) <= reachSq) {
                b3Body_SetAwake(s.body, true);
            }
        }
    }

    // Raycasts dynamic fractured shards / fallen rigid limbs using Box3D's broadphase.
    SchismShardRaycastHit raycastShards(render::float3 origin,
                                        render::float3 dir,
                                        float maxDistance,
                                        uint64_t maskBits = kCatHeavyDebris | kCatLightShards) const {
        SchismShardRaycastHit out;
        if (!b3World_IsValid(world_) || maxDistance <= 0.0f) {
            return out;
        }
        const float dLen = render::length(dir);
        if (dLen < 1e-6f) {
            return out;
        }
        const render::float3 dirN = dir * (1.0f / dLen);
        b3QueryFilter qf = b3DefaultQueryFilter();
        qf.maskBits = maskBits;

        const b3RayResult res = b3World_CastRayClosest(
            world_, toB3Vec(origin), toB3Vec(dirN * maxDistance), qf);
        if (!res.hit || !b3Shape_IsValid(res.shapeId)) {
            return out;
        }
        const uint32_t kind = unpackKind(b3Shape_GetUserData(res.shapeId));
        const uint32_t id = unpackId(b3Shape_GetUserData(res.shapeId));
        if (kind != kTagDynamicShard || id == 0u) {
            return out;
        }
        const DynamicShardEntry* entry = findShard(id);
        out.hit = true;
        out.distance = res.fraction * maxDistance;
        out.point = fromB3Vec(res.point);
        out.normal = fromB3Vec(res.normal);
        out.shardId = id;
        out.userTag = entry ? entry->userTag : 0u;
        out.body = b3Shape_GetBody(res.shapeId);
        out.material = entry ? entry->material
                             : static_cast<SchismPhysicsMaterial>(res.userMaterialId);
        return out;
    }

private:
    static constexpr uint32_t kTagStaticProp   = 1u;
    static constexpr uint32_t kTagDynamicShard = 2u;

    struct StaticPropEntry {
        uint32_t id = 0;
        b3BodyId body{};
    };

    struct DynamicShardEntry {
        uint32_t id = 0;
        uint32_t userTag = 0;
        b3BodyId body{};
        SchismPhysicsMaterial material = SchismPhysicsMaterial::Concrete;
    };

    static void* packTag(uint32_t kind, uint32_t id) noexcept {
        const uintptr_t packed = (static_cast<uintptr_t>(kind & 0xFu) << 28u) |
                                 static_cast<uintptr_t>(id & 0x0FFFFFFFu);
        return reinterpret_cast<void*>(packed);
    }

    static uint32_t unpackKind(void* p) noexcept {
        return static_cast<uint32_t>((reinterpret_cast<uintptr_t>(p) >> 28u) & 0xFu);
    }

    static uint32_t unpackId(void* p) noexcept {
        return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p) & 0x0FFFFFFFu);
    }

    void addArenaStaticBox(render::float3 center, render::float3 half) {
        b3BodyDef bd = b3DefaultBodyDef();
        bd.type = b3_staticBody;
        bd.position = toB3Vec(center);
        const b3BodyId body = b3CreateBody(world_, &bd);
        if (!b3Body_IsValid(body)) {
            return;
        }
        b3ShapeDef sd = b3DefaultShapeDef();
        sd.baseMaterial.friction = 0.74f;
        sd.baseMaterial.restitution = 0.06f;
        sd.baseMaterial.userMaterialId = static_cast<uint64_t>(SchismPhysicsMaterial::Concrete);
        sd.filter.categoryBits = kCatArenaStatic;
        sd.filter.maskBits = kCatAllDynamic;
        const b3BoxHull hull = b3MakeBoxHull(
            std::max(kMinHalfExtent, half.x),
            std::max(kMinHalfExtent, half.y),
            std::max(kMinHalfExtent, half.z));
        (void)b3CreateHullShape(body, &sd, &hull.base);
    }

    void evictShardIfFull() {
        while (shards_.size() >= maxDynamicShards_ && !shards_.empty()) {
            auto victim = shards_.begin();
            for (auto it = shards_.begin(); it != shards_.end(); ++it) {
                if (!b3Body_IsValid(it->body) || !b3Body_IsAwake(it->body)) {
                    victim = it;
                    break;
                }
            }
            if (b3Body_IsValid(victim->body)) {
                b3DestroyBody(victim->body);
            }
            shards_.erase(victim);
        }
    }

    const DynamicShardEntry* findShard(uint32_t shardId) const noexcept {
        for (const auto& s : shards_) {
            if (s.id == shardId) {
                return &s;
            }
        }
        return nullptr;
    }

    void collectHitEvents() {
        constexpr std::size_t kMaxBufferedHits = 32u;
        if (contactHits_.size() >= kMaxBufferedHits) {
            return;
        }
        const b3ContactEvents ev = b3World_GetContactEvents(world_);
        for (int i = 0; i < ev.hitCount && contactHits_.size() < kMaxBufferedHits; ++i) {
            const b3ContactHitEvent& h = ev.hitEvents[i];
            if (h.approachSpeed < 1.8f) {
                continue;
            }
            uint32_t shardId = 0u;
            uint64_t matId = h.userMaterialIdA;
            if (b3Shape_IsValid(h.shapeIdA) && unpackKind(b3Shape_GetUserData(h.shapeIdA)) == kTagDynamicShard) {
                shardId = unpackId(b3Shape_GetUserData(h.shapeIdA));
                matId = h.userMaterialIdA;
            } else if (b3Shape_IsValid(h.shapeIdB) && unpackKind(b3Shape_GetUserData(h.shapeIdB)) == kTagDynamicShard) {
                shardId = unpackId(b3Shape_GetUserData(h.shapeIdB));
                matId = h.userMaterialIdB;
            } else if (h.userMaterialIdB != static_cast<uint64_t>(SchismPhysicsMaterial::Concrete)) {
                matId = h.userMaterialIdB;
            }
            SchismContactHit hit;
            hit.point = fromB3Vec(h.point);
            hit.normal = fromB3Vec(h.normal);
            hit.approachSpeed = h.approachSpeed;
            hit.material = matId <= static_cast<uint64_t>(SchismPhysicsMaterial::Chitin)
                ? static_cast<SchismPhysicsMaterial>(matId)
                : SchismPhysicsMaterial::Organic;
            hit.shardId = shardId;
            contactHits_.push_back(hit);
        }
    }

    b3WorldId world_{};
    float accumulator_ = 0.0f;
    int nextActorGroup_ = 10;
    uint32_t nextStaticPropId_ = 0;
    uint32_t nextShardId_ = 0;
    std::size_t maxDynamicShards_ = kDefaultMaxDynamicShards;
    std::vector<StaticPropEntry> staticProps_;
    std::vector<DynamicShardEntry> shards_;
    std::vector<SchismContactHit> contactHits_;
};

} // namespace aiverse::demo::anatomy_fps
