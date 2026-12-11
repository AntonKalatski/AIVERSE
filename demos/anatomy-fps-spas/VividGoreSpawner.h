#pragma once
// Persistent floor gore, blood pools, arterial spray, armor shards, severed limbs,
// character-matched textured sub-chunks, data-driven TargetVisualStyle (Humanoid/Mech/Spider),
// and projected exit-wound wall/crate/floor splatter decals reusing engine/render/ImpactMarks.h.

#include "OrganicGoreMeshes.h"
#include "SofArenaLevel.h"
#include "VividEnemyTypes.h"
#include "engine/render/ImpactMarks.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

enum class TargetVisualStyle : uint8_t {
    OrganicBlood = 0,
    MechOilSparks = 1,
    SpiderIchor = 2,
    StructuralDust = 3
};

// Bounded projected splatter decal buffer reusing AIVERSE's canonical render::ImpactMarkBuffer.
// Supports parent IDs (0 = static arena walls/crates/floor; >0 = breakable props cleared on shatter),
// face-edge clamping (zero corner overhang), grazing elongation, and serial depth bias (zero Z-fighting).
class ProjectedSplatterBuffer final {
public:
    explicit ProjectedSplatterBuffer(std::size_t capacity = 256u)
        : marks_(capacity) {}

    void clear() {
        marks_.clear();
        metaBySerial_.clear();
    }

    void clearParent(uint32_t parentId) {
        marks_.clearParent(parentId);
        // Compact metadata map by remaining serials.
        std::map<uint64_t, EntryMeta> kept;
        for (const auto& m : marks_.marks()) {
            if (const auto it = metaBySerial_.find(m.serial); it != metaBySerial_.end()) {
                kept[m.serial] = it->second;
            }
        }
        metaBySerial_ = std::move(kept);
    }

    void projectExitSplatter(const SofArenaLevel& level,
                             render::float3 exitOrigin,
                             render::float3 outgoingDir,
                             TargetVisualStyle style,
                             Random& rng,
                             int rayCount = 2,
                             uint32_t parentId = 0u) {
        using namespace render;
        if (style == TargetVisualStyle::StructuralDust) return;
        const float dirLen = length(outgoingDir);
        if (dirLen < 1e-4f) return;
        const float3 baseDir = outgoingDir * (1.0f / dirLen);
        const float3 upRef = std::abs(baseDir.y) < 0.9f ? float3{0.0f, 1.0f, 0.0f} : float3{1.0f, 0.0f, 0.0f};
        const float3 sideU = normalize(cross(upRef, baseDir));
        const float3 sideV = cross(baseDir, sideU);

        const int clampedCount = std::clamp(rayCount, 1, 3);
        for (int r = 0; r < clampedCount; ++r) {
            float3 rayDir = baseDir;
            if (r > 0) {
                const float jx = (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.00018f;
                const float jy = (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.00018f - 0.05f;
                rayDir = normalize(baseDir + sideU * jx + sideV * jy);
            }
            const RaySolidHit hit = level.raycastSolids(exitOrigin, rayDir, 4.2f);
            if (!hit.hit) continue;

            const float distT = std::clamp(hit.distance / 3.2f, 0.0f, 1.0f);
            float radius = (0.14f + distT * 0.24f) * (0.85f + static_cast<float>(rng.below(300)) * 0.001f);
            radius = clampRadiusToSolidFace(level, hit.point, hit.normal, radius);
            if (radius < 0.045f) continue;

            const float cosInc = std::abs(dot(rayDir, hit.normal));
            const bool elongated = (cosInc < 0.72f);
            float spin = static_cast<float>(rng.below(6283)) * 0.001f;
            if (elongated) {
                // Align streak axis along the projected shot vector on the struck plane.
                const float3 y = hit.normal;
                const float3 helper = std::abs(y.y) < 0.95f ? float3{0.0f, 1.0f, 0.0f} : float3{1.0f, 0.0f, 0.0f};
                const float3 x = normalize(cross(helper, y));
                const float3 z = cross(x, y);
                const float3 proj = rayDir - y * dot(rayDir, y);
                if (length(proj) > 1e-4f) {
                    spin = std::atan2(dot(proj, x), dot(proj, z));
                }
            }

            const uint64_t serial = marks_.add(parentId, hit.point, hit.normal, radius, spin);
            metaBySerial_[serial] = {style, elongated};
            // Bound auxiliary map cleanly when ring wraps.
            if (metaBySerial_.size() > marks_.capacity() + 16u) {
                const uint64_t oldestKeep = serial > marks_.capacity() ? (serial - marks_.capacity()) : 0u;
                std::erase_if(metaBySerial_, [oldestKeep](const auto& kv) { return kv.first < oldestKeep; });
            }
        }
    }

    void draw(render::Renderer3D& renderer, const OrganicGoreMeshSet& assets) const {
        using namespace render;
        for (const auto& m : marks_.marks()) {
            const auto it = metaBySerial_.find(m.serial);
            const EntryMeta meta = (it != metaBySerial_.end()) ? it->second : EntryMeta{};
            const Model* decalModel = nullptr;
            if (meta.style == TargetVisualStyle::MechOilSparks) {
                decalModel = assets.mechOilSplatModel.get();
            } else if (meta.style == TargetVisualStyle::SpiderIchor) {
                decalModel = assets.spiderIchorSplatModel.get();
            } else {
                decalModel = meta.elongated
                    ? (assets.wallBloodStreakModel ? assets.wallBloodStreakModel.get() : assets.wallBloodBurstModel.get())
                    : assets.wallBloodBurstModel.get();
            }
            if (!decalModel) continue;

            // Serial-indexed normal lift prevents Z-fighting across overlapping wall/crate splatters.
            const float lift = 0.0045f + static_cast<float>(m.serial % 16u) * 0.00045f;
            ModelDraw draw;
            draw.model = decalModel;
            draw.world = ImpactMarkBuffer::markMatrix(m, lift);
            renderer.drawModel(draw);
        }
    }

    std::size_t count() const noexcept { return marks_.marks().size(); }

private:
    struct EntryMeta {
        TargetVisualStyle style = TargetVisualStyle::OrganicBlood;
        bool elongated = false;
    };

    // Clamps decal radius to the nearest edge of the struck SolidBox face so splatters never float
    // off crate corners or narrow concrete barrier edges.
    static float clampRadiusToSolidFace(const SofArenaLevel& level,
                                        render::float3 pt,
                                        render::float3 nrm,
                                        float desiredRadius) noexcept {
        if (nrm.y > 0.9f && pt.y < 0.05f) {
            return desiredRadius; // Open asphalt floor
        }
        constexpr float kEps = 0.03f;
        for (const auto& box : level.solids()) {
            if (pt.x < box.minPt.x - kEps || pt.x > box.maxPt.x + kEps ||
                pt.y < box.minPt.y - kEps || pt.y > box.maxPt.y + kEps ||
                pt.z < box.minPt.z - kEps || pt.z > box.maxPt.z + kEps) {
                continue;
            }
            float marginU = desiredRadius;
            float marginV = desiredRadius;
            if (std::abs(nrm.x) > 0.5f) {
                marginU = std::min(pt.y - box.minPt.y, box.maxPt.y - pt.y);
                marginV = std::min(pt.z - box.minPt.z, box.maxPt.z - pt.z);
            } else if (std::abs(nrm.z) > 0.5f) {
                marginU = std::min(pt.x - box.minPt.x, box.maxPt.x - pt.x);
                marginV = std::min(pt.y - box.minPt.y, box.maxPt.y - pt.y);
            } else {
                marginU = std::min(pt.x - box.minPt.x, box.maxPt.x - pt.x);
                marginV = std::min(pt.z - box.minPt.z, box.maxPt.z - pt.z);
            }
            return std::min(desiredRadius, std::max(0.0f, std::min(marginU, marginV) * 0.90f));
        }
        return desiredRadius;
    }

    render::ImpactMarkBuffer marks_;
    std::map<uint64_t, EntryMeta> metaBySerial_;
};

struct VividGoreSpawner final {
    // Explicit guard preventing phantom armor shards/sparks when a target has no visible vest equipped.
    static bool shouldEmitArmorShards(bool visibleArmorEquipped, bool armorLayerShattered) noexcept {
        return visibleArmorEquipped && armorLayerShattered;
    }

    static void pushPiece(std::vector<SeveredLimbPiece>& pieces,
                          SeveredLimbPiece&& piece,
                          std::size_t maxPiecesBudget) {
        pieces.push_back(std::move(piece));
        if (pieces.size() > maxPiecesBudget) {
            pieces.erase(pieces.begin());
        }
    }

    static void spawnBloodPool(std::vector<BloodPool>& pools,
                               render::float3 pos,
                               float targetRadius,
                               Random& rng) {
        BloodPool bp;
        bp.pos = pos;
        bp.pos.y = 0.014f + static_cast<float>(pools.size() % 11) * 0.0005f;
        bp.currentRadius = 0.11f;
        bp.targetRadius = std::clamp(targetRadius * (0.82f + static_cast<float>(rng.below(420)) * 0.001f), 0.22f, 0.68f);
        bp.yaw = static_cast<float>(rng.below(6283)) * 0.001f;
        pools.push_back(bp);
        if (pools.size() > 160) {
            pools.erase(pools.begin());
        }
    }

    static void spawnBloodBurst(render::float3 origin,
                                render::float3 dir,
                                int count,
                                std::vector<BloodParticle>& particles,
                                Random& rng) {
        for (int i = 0; i < count; ++i) {
            BloodParticle p;
            p.pos = origin;
            p.vel = dir * (1.6f + static_cast<float>(rng.below(2400)) * 0.001f) + render::float3{
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0015f,
                0.35f + static_cast<float>(rng.below(1500)) * 0.0009f,
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0015f
            };
            p.size = 0.0045f + static_cast<float>(rng.below(60)) * 0.0001f;
            p.maxAge = 0.22f + static_cast<float>(rng.below(240)) * 0.001f;
            particles.push_back(p);
        }
        if (particles.size() > 480) {
            particles.erase(particles.begin(), particles.begin() + static_cast<std::ptrdiff_t>(particles.size() - 480));
        }
    }

    static void spawnArmorShards(const render::mat4& bodyWorld,
                                 std::vector<SeveredLimbPiece>& pieces,
                                 Random& rng,
                                 std::size_t maxPiecesBudget = 280) {
        using namespace render;
        const float3 chestW = bodyWorld.transformPoint({0.0f, 1.32f, 0.14f});
        for (int k = 0; k < 4; ++k) {
            SeveredLimbPiece shard;
            shard.pieceKind = 2;
            shard.pos = chestW + float3{
                (static_cast<float>(rng.below(201)) - 100.0f) * 0.0012f,
                (static_cast<float>(rng.below(181)) - 120.0f) * 0.0012f,
                0.04f
            };
            shard.vel = bodyWorld.transformDir({
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0028f,
                0.25f + static_cast<float>(rng.below(750)) * 0.0010f,
                1.6f + static_cast<float>(rng.below(1200)) * 0.0012f
            });
            shard.angVel = {
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.011f,
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.011f,
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.011f
            };
            shard.gibScale = {0.052f, 0.016f, 0.048f};
            shard.restRadius = 0.018f;
            shard.hitRadius = 0.07f;
            shard.gibVariant = k % 3;
            pushPiece(pieces, std::move(shard), maxPiecesBudget);
        }
    }

    static void spawnExtraMeatChunks(render::float3 origin,
                                     render::float3 baseVel,
                                     int count,
                                     std::vector<SeveredLimbPiece>& pieces,
                                     Random& rng,
                                     std::size_t maxPiecesBudget = 280) {
        for (int i = 0; i < count; ++i) {
            SeveredLimbPiece chunk;
            chunk.pieceKind = 1;
            chunk.pos = origin + render::float3{
                (static_cast<float>(rng.below(241)) - 120.0f) * 0.001f,
                (static_cast<float>(rng.below(181)) - 60.0f) * 0.001f,
                (static_cast<float>(rng.below(241)) - 120.0f) * 0.001f
            };
            chunk.pos.y = std::max(0.14f, chunk.pos.y);
            chunk.vel = baseVel * (0.55f + static_cast<float>(rng.below(600)) * 0.001f) + render::float3{
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0024f,
                0.8f + static_cast<float>(rng.below(1800)) * 0.0012f,
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0024f
            };
            chunk.angVel = {
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.013f,
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.013f,
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.013f
            };
            const float sx = 0.068f + static_cast<float>(rng.below(46)) * 0.001f;
            const float sy = 0.055f + static_cast<float>(rng.below(38)) * 0.001f;
            const float sz = 0.074f + static_cast<float>(rng.below(52)) * 0.001f;
            chunk.gibScale = {sx, sy, sz};
            chunk.restRadius = sy * 0.72f;
            chunk.hitRadius = std::max({sx, sy, sz}) * 1.40f;
            chunk.gibVariant = static_cast<int>(rng.below(3));
            pushPiece(pieces, std::move(chunk), maxPiecesBudget);
        }
    }

    // Spawns a whole detached VIVID limb/head (`pieceKind == 0`) with frozen bone pose.
    static void spawnDetachedLimbPiece(const std::shared_ptr<VividModelBundle>& bundle,
                                       const lib::mechanics::AnatomySeveredFragmentEvent& frag,
                                       const std::map<int64_t, std::vector<int>>& zoneToNodes,
                                       const std::map<int64_t, std::string>& zoneToName,
                                       const std::map<int64_t, int>& zoneToAnchorNode,
                                       const std::vector<render::mat4>& facePose,
                                       const std::vector<int>& nodeMaterials,
                                       const render::Pose& pose,
                                       const render::mat4& modelWorld,
                                       render::float3 hitWorld,
                                       render::float3 rawVel,
                                       std::vector<SeveredLimbPiece>& pieces,
                                       Random& rng,
                                       std::size_t maxPiecesBudget) {
        using namespace render;
        SeveredLimbPiece piece;
        piece.pieceKind = 0;
        piece.bundle = bundle;
        piece.includedZones = frag.includedZones;
        piece.zoneAnchorNodes = zoneToAnchorNode;
        piece.nodeMaterials = nodeMaterials;

        std::vector<int> detachedNodes;
        bool includesHead = false;
        for (int64_t zid : frag.includedZones) {
            if (const auto nIt = zoneToName.find(zid);
                nIt != zoneToName.end() && nIt->second == "head") {
                includesHead = true;
            }
            if (bundle->isSkinnedActor) {
                if (const auto rIt = bundle->zoneRenderNodes.find(zid); rIt != bundle->zoneRenderNodes.end()) {
                    for (int idx : rIt->second) detachedNodes.push_back(idx);
                }
            } else if (const auto it = zoneToNodes.find(zid); it != zoneToNodes.end()) {
                for (int idx : it->second) detachedNodes.push_back(idx);
            }
        }
        std::sort(detachedNodes.begin(), detachedNodes.end());
        detachedNodes.erase(std::unique(detachedNodes.begin(), detachedNodes.end()), detachedNodes.end());

        float3 pivotWorld{0.0f, 0.0f, 0.0f};
        int pivotSamples = 0;
        if (bundle->isSkinnedActor) {
            for (int64_t zid : frag.includedZones) {
                if (const auto aIt = zoneToAnchorNode.find(zid);
                    aIt != zoneToAnchorNode.end() &&
                    aIt->second >= 0 && static_cast<std::size_t>(aIt->second) < facePose.size()) {
                    const mat4 nw = modelWorld * facePose[static_cast<std::size_t>(aIt->second)];
                    pivotWorld += nw.transformPoint({0.0f, 0.0f, 0.0f});
                    ++pivotSamples;
                }
            }
        } else {
            for (int idx : detachedNodes) {
                if (idx >= 0 && static_cast<std::size_t>(idx) < facePose.size()) {
                    const mat4 nw = modelWorld * facePose[static_cast<std::size_t>(idx)];
                    pivotWorld += nw.transformPoint({0.0f, 0.0f, 0.0f});
                    ++pivotSamples;
                }
            }
        }
        pivotWorld = (pivotSamples > 0) ? (pivotWorld * (1.0f / static_cast<float>(pivotSamples))) : hitWorld;
        pivotWorld.y = std::max(0.20f, pivotWorld.y);

        piece.pos = pivotWorld;
        piece.vel = rawVel;
        piece.angVel = {
            (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0085f,
            (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0065f,
            (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0085f
        };
        piece.includeHair = !bundle->isSkinnedActor && includesHead && (bundle->asset.hair != nullptr);
        piece.cutCapLocalPos = hitWorld - pivotWorld;
        piece.cutCapRadius = includesHead ? 0.068f : 0.056f;
        piece.restRadius = includesHead ? 0.125f : 0.085f;
        piece.hitRadius = includesHead ? 0.22f : 0.24f;

        const mat4 recenter = mat4::translate(-pivotWorld) * modelWorld;
        if (bundle->isSkinnedActor) {
            piece.localNodeMatrices.resize(facePose.size());
            for (std::size_t i = 0; i < facePose.size(); ++i) {
                piece.localNodeMatrices[i] = recenter * facePose[i];
            }
            piece.nodeMask.assign(facePose.size(), 0u);
            for (int idx : detachedNodes) {
                if (idx >= 0 && static_cast<std::size_t>(idx) < piece.nodeMask.size()) {
                    piece.nodeMask[static_cast<std::size_t>(idx)] = 1u;
                }
            }
            piece.frozenPose = pose;
        } else {
            piece.localNodeMatrices.assign(facePose.size(), mat4::scale({0.0f, 0.0f, 0.0f}));
            for (int idx : detachedNodes) {
                if (idx >= 0 && static_cast<std::size_t>(idx) < facePose.size()) {
                    piece.localNodeMatrices[static_cast<std::size_t>(idx)] =
                        recenter * facePose[static_cast<std::size_t>(idx)];
                }
            }
            if (piece.includeHair && bundle->headNodeIndex >= 0 &&
                static_cast<std::size_t>(bundle->headNodeIndex) < facePose.size()) {
                piece.hairLocalMatrix =
                    recenter * vivid::humanRigidMatrix(facePose[static_cast<std::size_t>(bundle->headNodeIndex)]);
            }
        }
        pushPiece(pieces, std::move(piece), maxPiecesBudget);
    }

    // Spawns character-matched textured sub-chunks (`pieceKind == 3`) when a zone is gibbed.
    static void spawnTexturedGibSubChunks(const std::shared_ptr<VividModelBundle>& bundle,
                                          const lib::mechanics::AnatomySeveredFragmentEvent& frag,
                                          const std::map<int64_t, int>& zoneToAnchorNode,
                                          const std::vector<render::mat4>& facePose,
                                          const render::Pose& pose,
                                          const render::mat4& modelWorld,
                                          render::float3 hitWorld,
                                          render::float3 rawVel,
                                          int maxSubChunks,
                                          std::vector<SeveredLimbPiece>& pieces,
                                          Random& rng,
                                          std::size_t maxPiecesBudget) {
        using namespace render;
        if (!bundle || !bundle->isSkinnedActor || !bundle->asset.head) return;
        const auto& mdl = *bundle->asset.head;
        int spawnedTextured = 0;
        for (int64_t zid : frag.includedZones) {
            if (spawnedTextured >= maxSubChunks) break;
            const auto scIt = bundle->zoneSubChunkNodes.find(zid);
            const auto cenIt = bundle->zoneSubChunkBindCenter.find(zid);
            if (scIt == bundle->zoneSubChunkNodes.end() || cenIt == bundle->zoneSubChunkBindCenter.end()) continue;
            int anchor = -1;
            if (const auto aIt = zoneToAnchorNode.find(zid); aIt != zoneToAnchorNode.end()) anchor = aIt->second;
            for (int sc = 0; sc < 3; ++sc) {
                const auto& nodes = scIt->second[static_cast<std::size_t>(sc)];
                if (nodes.empty()) continue;
                float3 subWorld = hitWorld;
                if (anchor >= 0 && static_cast<std::size_t>(anchor) < facePose.size() &&
                    static_cast<std::size_t>(anchor) < mdl.bindWorld.size()) {
                    const mat4 skinXf = modelWorld * facePose[static_cast<std::size_t>(anchor)] *
                                        mdl.bindWorld[static_cast<std::size_t>(anchor)].inverse();
                    subWorld = skinXf.transformPoint(cenIt->second[static_cast<std::size_t>(sc)]);
                }
                subWorld.y = std::max(0.18f, subWorld.y);

                SeveredLimbPiece sub;
                sub.pieceKind = 3;
                sub.bundle = bundle;
                sub.nodeMaterials.assign(mdl.nodes.size(), -1);
                sub.pos = subWorld;
                sub.vel = rawVel * (0.65f + static_cast<float>(rng.below(500)) * 0.001f) + float3{
                    (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0026f,
                    1.0f + static_cast<float>(rng.below(1800)) * 0.0012f,
                    (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0026f
                };
                sub.angVel = {
                    (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.012f,
                    (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.012f,
                    (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.012f
                };
                sub.restRadius = 0.068f;
                sub.hitRadius = 0.14f;
                sub.cutCapLocalPos = {0.0f, 0.0f, 0.0f};
                sub.cutCapRadius = 0.040f;
                const mat4 recenter = mat4::translate(-subWorld) * modelWorld;
                sub.localNodeMatrices.resize(facePose.size());
                for (std::size_t i = 0; i < facePose.size(); ++i) sub.localNodeMatrices[i] = recenter * facePose[i];
                sub.nodeMask.assign(facePose.size(), 0u);
                for (int idx : nodes) {
                    if (idx >= 0 && static_cast<std::size_t>(idx) < sub.nodeMask.size()) {
                        sub.nodeMask[static_cast<std::size_t>(idx)] = 1u;
                    }
                }
                sub.frozenPose = pose;
                pushPiece(pieces, std::move(sub), maxPiecesBudget);
                ++spawnedTextured;
            }
        }
    }

    // Shreds a whole detached VividActors limb (`pieceKind == 0`) lying on the floor into
    // 3 character-matched textured sub-chunks (`pieceKind == 3`) + sculpted PBR meat/bone chunks.
    static void shredWholeFloorLimb(const SeveredLimbPiece& limb,
                                    render::float3 blastDir,
                                    std::vector<SeveredLimbPiece>& pieces,
                                    Random& rng,
                                    std::size_t maxPiecesBudget = 280) {
        using namespace render;
        int texturedCount = 0;
        if (limb.bundle && limb.bundle->isSkinnedActor && limb.bundle->asset.head && !limb.includedZones.empty()) {
            const auto& mdl = *limb.bundle->asset.head;
            const mat4 limbWorld = mat4::translate(limb.pos) *
                                   mat4::rotateY(limb.rot.y) *
                                   mat4::rotateX(limb.rot.x) *
                                   mat4::rotateZ(limb.rot.z);
            for (int64_t zid : limb.includedZones) {
                if (texturedCount >= 3) break;
                const auto scIt = limb.bundle->zoneSubChunkNodes.find(zid);
                const auto cenIt = limb.bundle->zoneSubChunkBindCenter.find(zid);
                if (scIt == limb.bundle->zoneSubChunkNodes.end() || cenIt == limb.bundle->zoneSubChunkBindCenter.end()) continue;
                int anchor = -1;
                if (const auto aIt = limb.zoneAnchorNodes.find(zid); aIt != limb.zoneAnchorNodes.end()) anchor = aIt->second;
                for (int sc = 0; sc < 3; ++sc) {
                    const auto& nodes = scIt->second[static_cast<std::size_t>(sc)];
                    if (nodes.empty()) continue;
                    float3 subWorld = limb.pos;
                    if (anchor >= 0 && static_cast<std::size_t>(anchor) < limb.localNodeMatrices.size() &&
                        static_cast<std::size_t>(anchor) < mdl.bindWorld.size()) {
                        const mat4 toPiece = limb.localNodeMatrices[static_cast<std::size_t>(anchor)] *
                                             mdl.bindWorld[static_cast<std::size_t>(anchor)].inverse();
                        subWorld = limbWorld.transformPoint(toPiece.transformPoint(cenIt->second[static_cast<std::size_t>(sc)]));
                    }
                    subWorld.y = std::max(0.10f, subWorld.y);

                    SeveredLimbPiece sub;
                    sub.pieceKind = 3;
                    sub.bundle = limb.bundle;
                    sub.nodeMaterials.assign(mdl.nodes.size(), -1);
                    sub.pos = subWorld;
                    sub.vel = blastDir * (2.6f + static_cast<float>(rng.below(1800)) * 0.001f) + float3{
                        (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0024f,
                        1.5f + static_cast<float>(rng.below(1800)) * 0.0013f,
                        (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0024f
                    };
                    sub.angVel = {
                        (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.014f,
                        (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.014f,
                        (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.014f
                    };
                    sub.restRadius = 0.062f;
                    sub.hitRadius = 0.13f;
                    sub.cutCapLocalPos = {0.0f, 0.0f, 0.0f};
                    sub.cutCapRadius = 0.036f;

                    const mat4 recenter = mat4::translate(-subWorld) * limbWorld;
                    sub.localNodeMatrices.resize(limb.localNodeMatrices.size());
                    for (std::size_t i = 0; i < limb.localNodeMatrices.size(); ++i) {
                        sub.localNodeMatrices[i] = recenter * limb.localNodeMatrices[i];
                    }
                    sub.nodeMask.assign(limb.localNodeMatrices.size(), 0u);
                    for (int idx : nodes) {
                        if (idx >= 0 && static_cast<std::size_t>(idx) < sub.nodeMask.size()) {
                            sub.nodeMask[static_cast<std::size_t>(idx)] = 1u;
                        }
                    }
                    sub.frozenPose = limb.frozenPose;
                    pushPiece(pieces, std::move(sub), maxPiecesBudget);
                    ++texturedCount;
                }
            }
        }
        spawnExtraMeatChunks(
            limb.pos + float3{0.0f, 0.06f, 0.0f},
            blastDir * 3.4f + float3{0.0f, 1.9f, 0.0f},
            texturedCount > 0 ? 3 : 5,
            pieces, rng, maxPiecesBudget);
    }
};

} // namespace aiverse::demo::anatomy_fps
