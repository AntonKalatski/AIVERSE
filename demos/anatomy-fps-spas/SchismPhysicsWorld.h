#pragma once
// Unified Box3D rigid-body physics world for Schism (arena static colliders,
// articulated ragdolls, anchored destructible props, and pooled fractured shards).
// Dynamic shard pool, hull cooking, and raycasting live in SchismShardPhysicsPool.h.

#include "SchismShardPhysicsPool.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct SchismContactHit {
    render::float3 point{};
    render::float3 normal{0.0f, 1.0f, 0.0f};
    float approachSpeed = 0.0f;
    SchismPhysicsMaterial material = SchismPhysicsMaterial::Organic;
    uint32_t shardId = 0;
};

class SchismPhysicsWorld final {
public:
    static constexpr std::size_t kDefaultMaxDynamicShards = SchismShardPhysicsPool::kDefaultMaxDynamicShards;
    static constexpr float kMinHalfExtent = SchismPhysicsUtil::kMinHalfExtent;

    SchismPhysicsWorld() = default;
    ~SchismPhysicsWorld() { shutdown(); }
    SchismPhysicsWorld(const SchismPhysicsWorld&) = delete;
    SchismPhysicsWorld& operator=(const SchismPhysicsWorld&) = delete;

    static b3Vec3 toB3Vec(render::float3 v) noexcept { return SchismPhysicsUtil::toB3Vec(v); }
    static render::float3 fromB3Vec(b3Vec3 v) noexcept { return SchismPhysicsUtil::fromB3Vec(v); }
    static b3Quat toB3Quat(render::quat q) noexcept { return SchismPhysicsUtil::toB3Quat(q); }
    static render::quat fromB3Quat(b3Quat q) noexcept { return SchismPhysicsUtil::fromB3Quat(q); }
    static render::quat qconjugate(render::quat q) noexcept { return SchismPhysicsUtil::qconjugate(q); }

    void init(const SofArenaLevel& level,
              std::size_t maxDynamicShards = kDefaultMaxDynamicShards) {
        shutdown();
        shardPool_.reset(maxDynamicShards);

        b3WorldDef wdef = b3DefaultWorldDef();
        wdef.gravity = {0.0f, kGravityY, 0.0f};
        wdef.workerCount = 1u;
        wdef.hitEventThreshold = kHitEventThresholdMps;
        wdef.enableSleep = true;
        wdef.enableContinuous = true;
        world_ = b3CreateWorld(&wdef);
        if (!b3World_IsValid(world_)) {
            return;
        }

        // Static asphalt floor slab (top face strictly at y = 0.0) + arena solids.
        addArenaStaticBox({0.0f, -kFloorHalfThickness, 0.0f},
                          {kFloorHalfSpan, kFloorHalfThickness, kFloorHalfSpan});
        for (const auto& box : level.solids()) {
            const render::float3 c = (box.minPt + box.maxPt) * 0.5f;
            const render::float3 h = (box.maxPt - box.minPt) * 0.5f;
            if (h.x > kMinSolidExtent && h.y > kMinSolidExtent && h.z > kMinSolidExtent) {
                addArenaStaticBox(c, h);
            }
        }
        accumulator_ = 0.0f;
    }

    void shutdown() {
        shardPool_.reset(shardPool_.capacity());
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
        accumulator_ = std::min(accumulator_ + dt, kMaxAccumulatorSec);
        int sub = 0;
        while (accumulator_ >= kFixedStepSec && sub < kMaxStepsPerFrame) {
            b3World_Step(world_, kFixedStepSec, kSolverSubsteps);
            collectHitEvents();
            accumulator_ -= kFixedStepSec;
            ++sub;
        }
    }

    b3WorldId handle() const noexcept { return world_; }
    bool valid() const noexcept { return b3World_IsValid(world_); }
    int allocateActorGroup() noexcept { return ++nextActorGroup_; }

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
        sd.userData = SchismPhysicsUtil::packTag(SchismPhysicsUtil::kTagStaticProp, propId);

        const b3BoxHull hull = b3MakeBoxHull(
            std::max(kMinHalfExtent, halfExtents.x),
            std::max(kMinHalfExtent, halfExtents.y),
            std::max(kMinHalfExtent, halfExtents.z));
        (void)b3CreateHullShape(body, &sd, &hull.base);

        staticProps_.push_back({propId, body});
        return propId;
    }

    uint32_t addStaticFracturedShard(const geometry::fracture::ShardOutput& shard,
                                     const render::mat4& propWorld,
                                     SchismPhysicsMaterial material = SchismPhysicsMaterial::Concrete) {
        const auto frame = SchismPhysicsUtil::cookObbFrame(shard.props.obb, propWorld);
        return addStaticPropBox(frame.worldCenter, frame.scaledHalfExtents, frame.worldRotation, material);
    }

    bool removeStaticProp(uint32_t propId) {
        if (propId == 0u) return false;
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

    // Dynamic fractured shard pool delegates cleanly to SchismShardPhysicsPool.
    uint32_t spawnDynamicShard(const DynamicShardDesc& desc) {
        return shardPool_.spawnDynamic(world_, desc);
    }

    uint32_t spawnFracturedShard(const geometry::fracture::ShardOutput& shard,
                                 const render::mat4& propWorld,
                                 render::float3 linearVelocity,
                                 render::float3 angularVelocity,
                                 SchismPhysicsMaterial material,
                                 uint32_t userTag = 0u,
                                 bool highSpeedBullet = false) {
        return shardPool_.spawnFractured(world_, shard, propWorld, linearVelocity,
                                         angularVelocity, material, userTag, highSpeedBullet);
    }

    bool destroyDynamicShard(uint32_t shardId) { return shardPool_.destroy(shardId); }
    void clearDynamicShards() { shardPool_.clear(); }

    bool getShardTransform(uint32_t shardId,
                           render::float3& outPos,
                           render::quat& outRot,
                           bool* outAwake = nullptr) const {
        return shardPool_.getTransform(shardId, outPos, outRot, outAwake);
    }

    bool applyShardImpulse(uint32_t shardId,
                           render::float3 worldImpulse,
                           render::float3 worldPoint) {
        return shardPool_.applyImpulse(shardId, worldImpulse, worldPoint);
    }

    bool applyShardCenterImpulse(uint32_t shardId, render::float3 worldImpulse) {
        return shardPool_.applyCenterImpulse(shardId, worldImpulse);
    }

    std::size_t dynamicShardCount() const noexcept { return shardPool_.count(); }
    std::size_t maxDynamicShards() const noexcept { return shardPool_.capacity(); }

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

        const float reach = radius + def.falloff;
        shardPool_.wakeWithinRadius(center, reach * reach);
    }

    SchismShardRaycastHit raycastShards(render::float3 origin,
                                        render::float3 dir,
                                        float maxDistance,
                                        uint64_t maskBits = kCatHeavyDebris | kCatLightShards) const {
        return shardPool_.raycast(world_, origin, dir, maxDistance, maskBits);
    }

private:
    static constexpr float kGravityY = -9.81f;
    static constexpr float kFixedStepSec = 1.0f / 60.0f;
    static constexpr float kMaxAccumulatorSec = 0.1f;
    static constexpr int kMaxStepsPerFrame = 4;
    static constexpr int kSolverSubsteps = 4;
    static constexpr float kHitEventThresholdMps = 2.0f;
    static constexpr float kMinReportedApproachMps = 1.8f;
    static constexpr float kFloorHalfSpan = 45.0f;
    static constexpr float kFloorHalfThickness = 0.5f;
    static constexpr float kMinSolidExtent = 0.01f;
    static constexpr float kArenaFriction = 0.74f;
    static constexpr float kArenaRestitution = 0.06f;
    static constexpr std::size_t kMaxBufferedHits = 32u;

    struct StaticPropEntry {
        uint32_t id = 0;
        b3BodyId body{};
    };

    void addArenaStaticBox(render::float3 center, render::float3 half) {
        b3BodyDef bd = b3DefaultBodyDef();
        bd.type = b3_staticBody;
        bd.position = toB3Vec(center);
        const b3BodyId body = b3CreateBody(world_, &bd);
        if (!b3Body_IsValid(body)) {
            return;
        }
        b3ShapeDef sd = b3DefaultShapeDef();
        sd.baseMaterial.friction = kArenaFriction;
        sd.baseMaterial.restitution = kArenaRestitution;
        sd.baseMaterial.userMaterialId = static_cast<uint64_t>(SchismPhysicsMaterial::Concrete);
        sd.filter.categoryBits = kCatArenaStatic;
        sd.filter.maskBits = kCatAllDynamic;
        const b3BoxHull hull = b3MakeBoxHull(
            std::max(kMinHalfExtent, half.x),
            std::max(kMinHalfExtent, half.y),
            std::max(kMinHalfExtent, half.z));
        (void)b3CreateHullShape(body, &sd, &hull.base);
    }

    static SchismContactHit buildContactHit(const b3ContactHitEvent& h) noexcept {
        uint32_t shardId = 0u;
        uint64_t matId = h.userMaterialIdA;
        if (b3Shape_IsValid(h.shapeIdA) &&
            SchismPhysicsUtil::unpackKind(b3Shape_GetUserData(h.shapeIdA)) == SchismPhysicsUtil::kTagDynamicShard) {
            shardId = SchismPhysicsUtil::unpackId(b3Shape_GetUserData(h.shapeIdA));
            matId = h.userMaterialIdA;
        } else if (b3Shape_IsValid(h.shapeIdB) &&
                   SchismPhysicsUtil::unpackKind(b3Shape_GetUserData(h.shapeIdB)) == SchismPhysicsUtil::kTagDynamicShard) {
            shardId = SchismPhysicsUtil::unpackId(b3Shape_GetUserData(h.shapeIdB));
            matId = h.userMaterialIdB;
        } else if (h.userMaterialIdB != static_cast<uint64_t>(SchismPhysicsMaterial::Concrete)) {
            matId = h.userMaterialIdB;
        }

        SchismContactHit hit;
        hit.point = fromB3Vec(h.point);
        hit.normal = fromB3Vec(h.normal);
        hit.approachSpeed = h.approachSpeed;
        hit.material = (matId <= static_cast<uint64_t>(SchismPhysicsMaterial::Chitin))
            ? static_cast<SchismPhysicsMaterial>(matId)
            : SchismPhysicsMaterial::Organic;
        hit.shardId = shardId;
        return hit;
    }

    void collectHitEvents() {
        if (contactHits_.size() >= kMaxBufferedHits) {
            return;
        }
        const b3ContactEvents ev = b3World_GetContactEvents(world_);
        for (int i = 0; i < ev.hitCount && contactHits_.size() < kMaxBufferedHits; ++i) {
            if (ev.hitEvents[i].approachSpeed >= kMinReportedApproachMps) {
                contactHits_.push_back(buildContactHit(ev.hitEvents[i]));
            }
        }
    }

    b3WorldId world_{};
    float accumulator_ = 0.0f;
    int nextActorGroup_ = 10;
    uint32_t nextStaticPropId_ = 0u;
    std::vector<StaticPropEntry> staticProps_;
    SchismShardPhysicsPool shardPool_;
    std::vector<SchismContactHit> contactHits_;
};

} // namespace aiverse::demo::anatomy_fps
