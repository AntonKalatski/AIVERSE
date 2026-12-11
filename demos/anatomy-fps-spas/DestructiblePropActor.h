#pragma once
// Destructible Mesh-Split Prop IRangeTarget for Bay B showcase props:
//   - Tempered Glass Window Pane (framed steel rack + radial 2D Voronoi glass shatter + plane slice)
//   - Destructible Concrete Wall Slab (3D volumetric Voronoi rubble fracture + arbitrary plane slice)
// Uses engine/geometry/fracture/MeshFracture.h (lib_mesh_fracture), FractureMeshAdapter packed
// multi-node immutable render::Model with fenced SchismGpuRetirementManager retirement, and
// SchismPhysicsWorld static anchored colliders + dynamic Box3D shards (so bullets pass cleanly
// through punched holes and shards bounce/tumble on the yard!).

#include "ArchetypeRigBuilders.h"
#include "FractureMeshAdapter.h"
#include "IRangeTarget.h"
#include "SchismPhysicsWorld.h"
#include "engine/geometry/fracture/MeshFracture.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct PropRayHit {
    bool hit = false;
    std::size_t pieceIndex = 0;
    float distance = 0.0f;
    render::float3 pointWorld{};
    render::float3 normalWorld{0.0f, 0.0f, -1.0f};
};

struct PropImpactResult {
    bool hit = false;
    bool fractured = false;
    int newDynamicShards = 0;
    render::float3 impactWorld{};
    std::string summary;
};

class DestructiblePropActor final : public IRangeTarget {
public:
    bool init(gfx::Device& device,
              const SchismMaterialBank& bank,
              SchismPhysicsWorld* physWorld,
              SchismGpuRetirementManager* retireMgr,
              RangeTargetKind kind,
              render::float3 centerWorld,
              float yawRad,
              uint64_t seed,
              uint64_t id) {
        id_ = id;
        kind_ = (kind == RangeTargetKind::GlassPaneProp)
            ? RangeTargetKind::GlassPaneProp
            : RangeTargetKind::ConcreteWallProp;
        bank_ = &bank;
        physWorld_ = physWorld;
        retireMgr_ = retireMgr;
        originWorld_ = centerWorld;
        yawRad_ = yawRad;

        if (kind_ == RangeTargetKind::GlassPaneProp) {
            extMat_ = SchismMaterialId::GlassExterior;
            capMat_ = SchismMaterialId::GlassFrostedCap;
            physMat_ = SchismPhysicsMaterial::Glass;
            density_ = 2500.0f;
            frameModel_ = ArchetypeRigBuilders::buildGlassPaneFrameModel(device, bank);
        } else {
            extMat_ = SchismMaterialId::ConcreteExterior;
            capMat_ = SchismMaterialId::ConcreteRubbleCap;
            physMat_ = SchismPhysicsMaterial::Concrete;
            density_ = 2300.0f;
        }

        resetTarget(seed, &device);
        return packed_.model != nullptr;
    }

    RangeTargetKind targetKind() const noexcept override { return kind_; }
    uint64_t targetId() const noexcept override { return id_; }
    render::float3 worldPos() const noexcept override { return originWorld_; }

    render::mat4 bodyFrameMatrix() const noexcept override {
        return render::mat4::translate(originWorld_) * render::mat4::rotateY(yawRad_);
    }

    render::mat4 inverseBodyFrameMatrix() const noexcept override {
        return render::mat4::rotateY(-yawRad_) *
               render::mat4::translate({-originWorld_.x, -originWorld_.y, -originWorld_.z});
    }

    const lib::mechanics::AnatomyProfileDef* anatomyProfile() const noexcept override { return nullptr; }
    const lib::mechanics::AnatomyProfileDef* cachedPosedProfile() const noexcept override { return nullptr; }
    lib::mechanics::AnatomyBodyState* anatomyState() noexcept override { return nullptr; }
    const lib::mechanics::AnatomyBodyState* anatomyState() const noexcept override { return nullptr; }

    bool isObliterated() const noexcept override { return anchoredCount() == 0u; }
    bool isDead() const noexcept override { return isObliterated(); }
    bool isRagdollActive() const noexcept override { return dynamicCount() > 0u; }

    std::size_t totalPieceCount() const noexcept { return pieces_.size(); }
    std::size_t anchoredCount() const noexcept {
        std::size_t n = 0u;
        for (const auto& p : pieces_) if (p.anchored) ++n;
        return n;
    }
    std::size_t dynamicCount() const noexcept {
        std::size_t n = 0u;
        for (const auto& p : pieces_) if (!p.anchored) ++n;
        return n;
    }
    int fractureEvents() const noexcept { return fractureEvents_; }
    bool hasCapTriangles() const noexcept {
        for (const auto& p : pieces_) {
            for (uint8_t isCap : p.shard.mesh.triIsCap) {
                if (isCap != 0u) return true;
            }
        }
        return false;
    }

    RangeTargetHudStatus hudStatus() const override {
        RangeTargetHudStatus st;
        st.kind = kind_;
        st.displayName = (kind_ == RangeTargetKind::GlassPaneProp)
            ? "Tempered Glass Pane"
            : "Destructible Concrete Wall";
        st.stateTag = (fractureEvents_ == 0) ? "INTACT"
            : (anchoredCount() == 0u ? "SHATTERED" : "FRACTURED");
        st.woundOrShardCount = pieces_.size();
        st.isProp = true;
        st.isRagdoll = dynamicCount() > 0u;
        st.isDead = isObliterated();
        return st;
    }

    render::float3 animatedZoneCenterWorld(int64_t zoneId) const override {
        (void)zoneId;
        for (const auto& p : pieces_) {
            if (p.anchored) {
                const auto& c = p.shard.props.centroid;
                return bodyFrameMatrix().transformPoint({c[0], c[1], c[2]});
            }
        }
        return originWorld_;
    }

    void resetTarget(uint64_t seed, gfx::Device* device) override {
        seed_ = seed;
        fractureEvents_ = 0;
        clearPhysicsBodies();
        pieces_.clear();

        geometry::fracture::SplitMesh initial = (kind_ == RangeTargetKind::GlassPaneProp)
            ? ArchetypeRigBuilders::buildTemperedGlassPaneSplitMesh()
            : ArchetypeRigBuilders::buildDestructibleWallSplitMesh();

        geometry::fracture::ShardOutput root{};
        root.shardId = 1u;
        root.anchored = true;
        root.mesh = std::move(initial);
        geometry::fracture::populateShardProperties(root, density_, true, true);

        PropPiece piece;
        piece.shard = std::move(root);
        piece.anchored = true;
        piece.depth = 0u;
        if (physWorld_) {
            piece.staticPropId = physWorld_->addStaticFracturedShard(piece.shard, bodyFrameMatrix(), physMat_);
        }
        pieces_.push_back(std::move(piece));

        if (device && bank_) {
            rebuildPackedModel(*device, nullptr);
        }
    }

    // Exact ray-triangle intersection against all currently anchored pieces (bullets pass through holes!).
    PropRayHit raycastAnchored(render::float3 originWorld,
                               render::float3 dirWorld,
                               float maxDist) const noexcept {
        using namespace render;
        PropRayHit best;
        best.distance = maxDist;
        const mat4 invBody = inverseBodyFrameMatrix();
        const float3 ro = invBody.transformPoint(originWorld);
        const float3 rd = normalize(invBody.transformDir(dirWorld));

        for (std::size_t pi = 0; pi < pieces_.size(); ++pi) {
            const auto& p = pieces_[pi];
            if (!p.anchored || p.shard.mesh.empty()) continue;
            const auto& sm = p.shard.mesh;
            const std::size_t tris = sm.triangleCount();
            for (std::size_t t = 0; t < tris; ++t) {
                const auto& va = sm.vertices[sm.indices[t * 3u + 0u]].pos;
                const auto& vb = sm.vertices[sm.indices[t * 3u + 1u]].pos;
                const auto& vc = sm.vertices[sm.indices[t * 3u + 2u]].pos;
                const float3 a{va[0], va[1], va[2]};
                const float3 b{vb[0], vb[1], vb[2]};
                const float3 c{vc[0], vc[1], vc[2]};
                const float3 e1 = b - a;
                const float3 e2 = c - a;
                const float3 h = cross(rd, e2);
                const float det = dot(e1, h);
                if (std::abs(det) < 1e-6f) continue;
                const float invDet = 1.0f / det;
                const float3 s = ro - a;
                const float u = invDet * dot(s, h);
                if (u < 0.0f || u > 1.0f) continue;
                const float3 q = cross(s, e1);
                const float v = invDet * dot(rd, q);
                if (v < 0.0f || u + v > 1.0f) continue;
                const float dist = invDet * dot(e2, q);
                if (dist > 0.02f && dist < best.distance) {
                    best.hit = true;
                    best.pieceIndex = pi;
                    best.distance = dist;
                    const float3 localPt = ro + rd * dist;
                    const float3 localN = normalize(cross(e1, e2));
                    best.pointWorld = bodyFrameMatrix().transformPoint(localPt);
                    best.normalWorld = normalize(bodyFrameMatrix().transformDir(
                        dot(localN, rd) > 0.0f ? (localN * -1.0f) : localN));
                }
            }
        }
        return best;
    }

    // Ballistic impact -> 2D radial Voronoi glass shatter or 3D volumetric concrete fracture!
    PropImpactResult applyBallisticImpact(const PropRayHit& hit,
                                          render::float3 shotDirWorld,
                                          float impulseSpeed,
                                          gfx::Device& device,
                                          render::Renderer3D* renderer,
                                          Random& rng) {
        using namespace geometry::fracture;
        PropImpactResult out;
        if (!hit.hit || hit.pieceIndex >= pieces_.size() || !bank_) {
            return out;
        }
        out.hit = true;
        out.impactWorld = hit.pointWorld;

        PropPiece target = std::move(pieces_[hit.pieceIndex]);
        if (target.depth >= 3u) {
            pieces_[hit.pieceIndex] = std::move(target);
            return out;
        }
        if (physWorld_ && target.staticPropId != 0u) {
            (void)physWorld_->removeStaticProp(target.staticPropId);
            target.staticPropId = 0u;
        }
        pieces_.erase(pieces_.begin() + static_cast<std::ptrdiff_t>(hit.pieceIndex));

        const render::float3 hitLocal = bodyLocalPointFromWorld(hit.pointWorld);
        const render::float3 dirN = render::normalize(shotDirWorld);

        VoronoiFractureParams vp;
        vp.seed = seed_ + static_cast<uint64_t>(++fractureEvents_) * 131u + rng.below(10000);
        vp.hasImpactFocus = true;
        vp.impactPoint = {hitLocal.x, hitLocal.y, hitLocal.z};
        vp.density = density_;
        vp.computeConvexHulls = true;
        vp.keepBorderAnchored = true;
        vp.capPolicy.generateCaps = true;
        vp.capPolicy.uvScale = 1.4f;

        if (kind_ == RangeTargetKind::GlassPaneProp) {
            vp.style = FractureStyle::RadialGlass;
            vp.radialRings = 3u;
            vp.radialSpokes = 8u;
            vp.radialJitter = 0.22f;
            vp.paneThinAxis = 2; // thin Z axis
            vp.anchorBorderMargin = 0.06f;
        } else {
            vp.style = FractureStyle::Voronoi3D;
            vp.cellCount = (target.depth == 0u) ? 12u : 6u;
            vp.impactConcentration = 0.72f;
            vp.impactRadius = 0.48f;
            vp.anchorBorderMargin = 0.12f;
        }

        const VoronoiFractureResult vr = fractureMeshVoronoi(target.shard.mesh, vp);
        if (!vr.succeeded || vr.shards.empty()) {
            // Fallback: detach the struck piece cleanly as a dynamic shard.
            promotePieceToDynamic(std::move(target), dirN * impulseSpeed, rng);
            out.fractured = true;
            out.newDynamicShards = 1;
        } else {
            const float blowRadius = (kind_ == RangeTargetKind::GlassPaneProp) ? 0.85f : 0.72f;
            int dynAdded = 0;
            for (const auto& sh : vr.shards) {
                const render::float3 c{sh.props.centroid[0], sh.props.centroid[1], sh.props.centroid[2]};
                const float d = render::length(c - hitLocal);
                // Keep outer frame/base border shards anchored unless impact was right on them.
                const bool keepStatic = sh.anchored && (d > blowRadius * 0.52f) &&
                                        (kind_ == RangeTargetKind::ConcreteWallProp ? (sh.props.aabbMin[1] < -0.65f || d > blowRadius) : (d > blowRadius * 0.65f));
                PropPiece np;
                np.shard = sh;
                np.anchored = keepStatic;
                np.depth = static_cast<uint8_t>(target.depth + 1u);
                if (keepStatic) {
                    if (physWorld_) {
                        np.staticPropId = physWorld_->addStaticFracturedShard(np.shard, bodyFrameMatrix(), physMat_);
                    }
                    pieces_.push_back(std::move(np));
                } else {
                    const float falloff = std::clamp(1.25f - d / (blowRadius * 1.6f), 0.35f, 1.35f);
                    const render::float3 vel = dirN * (impulseSpeed * falloff) + render::float3{
                        (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0018f,
                        0.45f + static_cast<float>(rng.below(900)) * 0.0012f,
                        (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0018f
                    };
                    promotePieceToDynamic(std::move(np), vel, rng);
                    ++dynAdded;
                }
            }
            out.fractured = true;
            out.newDynamicShards = dynAdded;
        }

        rebuildPackedModel(device, renderer);
        out.summary = std::string(kind_ == RangeTargetKind::GlassPaneProp ? "Glass Radial Shatter" : "Concrete Voronoi Fracture") +
                      " | dynamicShards=" + std::to_string(out.newDynamicShards) +
                      " | totalPieces=" + std::to_string(pieces_.size());
        return out;
    }

    // Arbitrary-plane Schism Slicer [5] cut through anchored Glass or Concrete Wall!
    RangePlaneSliceResult applyPlaneSlice(const SlicerPlaneQuery& query,
                                          gfx::Device& device,
                                          Random& visualRng) override {
        return applyPlaneSliceWithRenderer(query, device, nullptr, visualRng);
    }

    RangePlaneSliceResult applyPlaneSliceWithRenderer(const SlicerPlaneQuery& query,
                                                      gfx::Device& device,
                                                      render::Renderer3D* renderer,
                                                      Random& visualRng) {
        using namespace geometry::fracture;
        RangePlaneSliceResult out;
        if (!bank_) return out;

        const PropRayHit hit = raycastAnchored(query.origin, query.aimDir, query.maxRangeMeters);
        if (!hit.hit || hit.pieceIndex >= pieces_.size()) {
            return out;
        }
        out.hit = true;
        out.impactWorld = hit.pointWorld;

        PropPiece target = std::move(pieces_[hit.pieceIndex]);
        if (target.depth >= 4u) {
            pieces_[hit.pieceIndex] = std::move(target);
            return out;
        }
        if (physWorld_ && target.staticPropId != 0u) {
            (void)physWorld_->removeStaticProp(target.staticPropId);
            target.staticPropId = 0u;
        }
        pieces_.erase(pieces_.begin() + static_cast<std::ptrdiff_t>(hit.pieceIndex));

        const render::mat4 invBody = inverseBodyFrameMatrix();
        const render::float3 ptLocal = invBody.transformPoint(hit.pointWorld);
        const render::float3 nrmLocal = render::normalize(invBody.transformDir(query.planeNormal));

        CutPlane plane;
        plane.point = {ptLocal.x, ptLocal.y, ptLocal.z};
        plane.normal = {nrmLocal.x, nrmLocal.y, nrmLocal.z};

        CapPolicy cap;
        cap.generateCaps = true;
        cap.capMaterialSlot = 1u;
        cap.uvScale = 1.6f;
        cap.splitDisconnectedIslands = true;

        PlaneSplitResult split = sliceMeshByPlane(target.shard.mesh, plane, cap);
        if (!split.didSplit) {
            // Reinsert untouched if grazing cut missed.
            if (physWorld_) {
                target.staticPropId = physWorld_->addStaticFracturedShard(target.shard, bodyFrameMatrix(), physMat_);
            }
            pieces_.push_back(std::move(target));
            return out;
        }

        ++fractureEvents_;
        std::vector<ShardOutput> allHalves;
        for (auto& s : split.positiveShards) allHalves.push_back(std::move(s));
        for (auto& s : split.negativeShards) allHalves.push_back(std::move(s));

        // Find lowest shard (resting on plinth) to stay anchored; upper/cut-off shard(s) tumble via Box3D!
        float minBottomY = std::numeric_limits<float>::max();
        std::size_t lowestIdx = 0u;
        for (std::size_t i = 0; i < allHalves.size(); ++i) {
            populateShardProperties(allHalves[i], density_, true, true);
            if (allHalves[i].props.aabbMin[1] < minBottomY) {
                minBottomY = allHalves[i].props.aabbMin[1];
                lowestIdx = i;
            }
        }

        int dynCreated = 0;
        for (std::size_t i = 0; i < allHalves.size(); ++i) {
            PropPiece np;
            np.shard = std::move(allHalves[i]);
            np.depth = static_cast<uint8_t>(target.depth + 1u);
            const bool keepAnchored = (i == lowestIdx && allHalves.size() > 1u &&
                                       kind_ == RangeTargetKind::ConcreteWallProp);
            np.anchored = keepAnchored;
            if (keepAnchored) {
                if (physWorld_) {
                    np.staticPropId = physWorld_->addStaticFracturedShard(np.shard, bodyFrameMatrix(), physMat_);
                }
                pieces_.push_back(std::move(np));
            } else {
                const float sideSign = np.shard.positiveSide ? 1.0f : -1.0f;
                const render::float3 kick =
                    query.planeNormal * (sideSign * query.impulseScale * 0.55f) +
                    query.aimDir * (query.impulseScale * 0.75f) +
                    render::float3{0.0f, 0.45f, 0.0f};
                promotePieceToDynamic(std::move(np), kick, visualRng);
                ++dynCreated;
            }
        }

        rebuildPackedModel(device, renderer);
        out.sliced = true;
        out.shardsCreated = static_cast<int>(allHalves.size());
        out.summary = std::string("Schism Slicer Plane-Cut (") +
                      (kind_ == RangeTargetKind::GlassPaneProp ? "Glass" : "Concrete Wall") +
                      ") | pieces=" + std::to_string(allHalves.size()) +
                      " | dynamic=" + std::to_string(dynCreated);
        return out;
    }

    // Radial grenade detonation near the prop shatters anchored pieces within blastRadius!
    int applyBlastImpact(render::float3 blastCenterWorld,
                         float blastRadius,
                         gfx::Device& device,
                         render::Renderer3D* renderer,
                         Random& rng) {
        if (render::length(originWorld_ - blastCenterWorld) > blastRadius + 1.5f) {
            return 0;
        }
        int totalNew = 0;
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            if (!pieces_[i].anchored) continue;
            const auto& c = pieces_[i].shard.props.centroid;
            const render::float3 pW = bodyFrameMatrix().transformPoint({c[0], c[1], c[2]});
            const render::float3 d = pW - blastCenterWorld;
            const float dist = render::length(d);
            if (dist <= blastRadius) {
                PropRayHit fakeHit;
                fakeHit.hit = true;
                fakeHit.pieceIndex = i;
                fakeHit.pointWorld = pW;
                fakeHit.normalWorld = (dist > 1e-4f) ? (d * (1.0f / dist)) : render::float3{0, 1, 0};
                const auto res = applyBallisticImpact(fakeHit, fakeHit.normalWorld, 5.2f, device, renderer, rng);
                totalNew += res.newDynamicShards;
                break; // One Voronoi shatter per blast keeps shard count bounded and crisp.
            }
        }
        return totalNew;
    }

    void update() {
        const render::mat4 invBody = inverseBodyFrameMatrix();
        drawNodeWorld_.resize(pieces_.size(), render::mat4::identity());
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            const auto& p = pieces_[i];
            if (p.anchored) {
                const render::float3 c = (i < packed_.shardBindCentroids.size())
                    ? packed_.shardBindCentroids[i]
                    : render::float3{};
                drawNodeWorld_[i] = render::mat4::translate(c);
            } else if (physWorld_ && p.dynamicShardId != 0u) {
                render::float3 pos{};
                render::quat rot{};
                if (physWorld_->getShardTransform(p.dynamicShardId, pos, rot)) {
                    drawNodeWorld_[i] = invBody * (render::mat4::translate(pos) * render::mat4::rotate(rot) * p.meshAlignXf);
                }
            }
        }
    }

    void draw(render::Renderer3D& renderer) const {
        const render::mat4 bodyW = bodyFrameMatrix();
        if (frameModel_) {
            render::ModelDraw fd;
            fd.model = frameModel_.get();
            fd.world = bodyW;
            renderer.drawModel(fd);
        }
        if (packed_.model && drawNodeWorld_.size() == packed_.model->nodes.size()) {
            FractureMeshAdapter::drawPackedModel(renderer, packed_, drawNodeWorld_, bodyW);
        }
    }

    void drawHitboxes(render::Renderer3D& renderer) const override {
        using namespace render;
        const mat4 bodyW = bodyFrameMatrix();
        const uint32_t col = (kind_ == RangeTargetKind::GlassPaneProp)
            ? rgba(90, 235, 255, 220)
            : rgba(255, 196, 82, 220);
        for (const auto& p : pieces_) {
            if (!p.anchored) continue;
            const auto& mn = p.shard.props.aabbMin;
            const auto& mx = p.shard.props.aabbMax;
            float3 c[8];
            for (int k = 0; k < 8; ++k) {
                c[k] = bodyW.transformPoint({
                    (k & 1) ? mx[0] : mn[0],
                    (k & 2) ? mx[1] : mn[1],
                    (k & 4) ? mx[2] : mn[2]
                });
            }
            const int edges[12][2] = {
                {0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7}
            };
            for (const auto& e : edges) {
                renderer.line(c[e[0]], c[e[1]], col);
            }
        }
    }

    void shutdownGpu(gfx::Device& device) override {
        clearPhysicsBodies();
        if (packed_.model) {
            if (retireMgr_) retireMgr_->untrackLiveFracture(packed_.gpuBytes);
            render::releaseModel(device, *packed_.model);
            packed_.model.reset();
        }
        if (frameModel_) {
            render::releaseModel(device, *frameModel_);
            frameModel_.reset();
        }
    }

    const render::Model* warmupModel() const noexcept { return packed_.model.get(); }
    const render::Model* warmupFrameModel() const noexcept { return frameModel_.get(); }

private:
    struct PropPiece {
        geometry::fracture::ShardOutput shard{};
        bool anchored = true;
        uint8_t depth = 0;
        uint32_t staticPropId = 0;
        uint32_t dynamicShardId = 0;
        render::mat4 meshAlignXf = render::mat4::identity();
    };

    void clearPhysicsBodies() {
        if (!physWorld_) return;
        for (auto& p : pieces_) {
            if (p.staticPropId != 0u) {
                (void)physWorld_->removeStaticProp(p.staticPropId);
                p.staticPropId = 0u;
            }
            if (p.dynamicShardId != 0u) {
                (void)physWorld_->destroyDynamicShard(p.dynamicShardId);
                p.dynamicShardId = 0u;
            }
        }
    }

    void promotePieceToDynamic(PropPiece piece, render::float3 vel, Random& rng) {
        piece.anchored = false;
        if (physWorld_) {
            const render::float3 angVel{
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.007f,
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.007f,
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.007f
            };
            piece.dynamicShardId = physWorld_->spawnFracturedShard(
                piece.shard, bodyFrameMatrix(), vel, angVel, physMat_,
                static_cast<uint32_t>(id_ & 0xFFFFFFFFu));
            render::float3 initPos{};
            render::quat initRot{};
            if (piece.dynamicShardId != 0u && physWorld_->getShardTransform(piece.dynamicShardId, initPos, initRot)) {
                piece.meshAlignXf =
                    render::mat4::rotate(SchismPhysicsWorld::qconjugate(initRot)) *
                    render::mat4::rotateY(yawRad_);
            }
        }
        pieces_.push_back(std::move(piece));
    }

    void rebuildPackedModel(gfx::Device& device, render::Renderer3D* renderer) {
        if (packed_.model) {
            if (retireMgr_) {
                retireMgr_->untrackLiveFracture(packed_.gpuBytes);
                retireMgr_->retireModel(device, renderer, std::move(packed_.model), packed_.gpuBytes);
            } else {
                if (renderer) renderer->invalidateModelCachesFor(packed_.model.get());
                render::releaseModel(device, *packed_.model);
                packed_.model.reset();
            }
        }
        std::vector<geometry::fracture::ShardOutput> shards;
        shards.reserve(pieces_.size());
        for (const auto& p : pieces_) {
            shards.push_back(p.shard);
        }
        packed_ = FractureMeshAdapter::uploadPackedShards(
            device, *bank_, shards, extMat_, capMat_,
            (kind_ == RangeTargetKind::GlassPaneProp) ? "prop/glass_pane_shards" : "prop/concrete_wall_shards",
            ++generation_, true);
        if (packed_.model && retireMgr_) {
            retireMgr_->trackLiveFracture(packed_.gpuBytes);
        }
        update();
    }

    uint64_t id_ = 0;
    RangeTargetKind kind_ = RangeTargetKind::GlassPaneProp;
    const SchismMaterialBank* bank_ = nullptr;
    SchismPhysicsWorld* physWorld_ = nullptr;
    SchismGpuRetirementManager* retireMgr_ = nullptr;
    SchismMaterialId extMat_ = SchismMaterialId::GlassExterior;
    SchismMaterialId capMat_ = SchismMaterialId::GlassFrostedCap;
    SchismPhysicsMaterial physMat_ = SchismPhysicsMaterial::Glass;
    float density_ = 2500.0f;

    render::float3 originWorld_{};
    float yawRad_ = 0.0f;
    uint64_t seed_ = 1u;
    uint64_t generation_ = 0u;
    int fractureEvents_ = 0;

    std::unique_ptr<render::Model> frameModel_;
    PackedFractureModel packed_;
    std::vector<PropPiece> pieces_;
    std::vector<render::mat4> drawNodeWorld_;
};

} // namespace aiverse::demo::anatomy_fps
