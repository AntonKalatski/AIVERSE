#pragma once
// Native 3D enemy presentation wrapping AIVERSE's canonical VIVID digital human pipeline:
//   - vivid::generateHumanFigure (High PBR skin/eye/hair materials + High draped groom cards)
//   - vivid::FaceController + humanIdleFace (blinks, saccades, pain reactions) + HumanRigBinding::compose
//   - Exact ray/blast transform into inclined/crawling/fallen body space (zero hitbox drift)
//   - Persistent 3D severed limb pieces rendered directly from the actual VIVID model nodes (+ hair & bone stubs)
//   - Persistent floor blood pools, bloody stump caps with exposed bone tracking live joints, and debug hitboxes.

#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include "engine/character/vivid/Face.h"
#include "engine/character/vivid/HumanDNA.h"
#include "engine/character/vivid/HumanIdleFace.h"
#include "engine/character/vivid/HumanPreview.h"
#include "engine/character/vivid/HumanPreviewAnimation.h"
#include "engine/character/vivid/HumanRig.h"
#include "engine/character/vivid/HumanWalkPreview.h"
#include "engine/render/Animation.h"
#include "engine/render/Renderer3D.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

enum class EnemyBehaviorMode : int {
    StandTarget = 0,
    PatrolYard = 1,
    AdvanceToPlayer = 2
};

// Shared GPU-resident VIVID model bundle so severed limbs persist on the floor even if
// the source enemy is later removed or replaced. Released cleanly at GPU idle on shutdown/clear.
struct VividModelBundle {
    vivid::HumanPreviewAsset asset;
    std::vector<render::Material> materials;
    int fleshMaterialIndex = -1;
    int boneMaterialIndex = -1;
    int headNodeIndex = -1;
    float modelScale = 1.0f;
    float modelFloorOffsetY = 0.0f;

    void releaseGpu(gfx::Device& device) {
        if (asset.head) {
            render::releaseModel(device, *asset.head);
        }
        if (asset.hair) {
            render::releaseModel(device, *asset.hair);
        }
        asset = {};
    }
};

struct SeveredLimbPiece {
    render::float3 pos{};
    render::float3 vel{};
    render::float3 rot{};
    render::float3 angVel{};
    float restRadius = 0.09f;
    float age = 0.0f;
    bool settled = false;
    bool playedImpactSound = false;
    bool spawnedPool = false;

    // True for overkill meat chunks; false for real VIVID detached limbs/head.
    bool isGib = false;
    render::float3 gibScale{0.11f, 0.08f, 0.13f};
    int gibVariant = 0;

    // Real VIVID model subset when !isGib:
    std::shared_ptr<VividModelBundle> bundle;
    std::vector<render::mat4> localNodeMatrices;
    std::vector<int> nodeMaterials;
    bool includeHair = false;
    render::mat4 hairLocalMatrix = render::mat4::identity();
    render::float3 cutCapLocalPos{};
    float cutCapRadius = 0.055f;
};

struct BloodParticle {
    render::float3 pos{};
    render::float3 vel{};
    float size = 0.035f;
    float age = 0.0f;
    float maxAge = 0.65f;
};

struct BloodPool {
    render::float3 pos{};
    float currentRadius = 0.08f;
    float targetRadius = 0.42f;
    float yaw = 0.0f;
};

struct ActiveStump {
    int64_t parentZoneId = 0;
    int64_t detachedZoneId = 0;
    int anchorNodeIdx = -1;
    render::float3 fallbackLocalOffset{};
    float radius = 0.062f;
};

struct VividArchetypeSpec {
    const char* label;
    const char* dnaPreset;
    float heightMeters;
    float shoulderWidth;
    float bodyBuild;
    float hairLengthMeters;
    std::array<float, 3> hairColor;
    vivid::HumanFigureOutfit outfit;
};

inline const std::array<VividArchetypeSpec, 6>& vividEnemyArchetypes() {
    static const std::array<VividArchetypeSpec, 6> kSpecs = {{
        {"Neutral Operative", "neutral", 1.78f, 0.56f, 0.54f, 0.17f, {0.14f, 0.09f, 0.06f},
         {{0.20f, 0.24f, 0.17f}, {0.09f, 0.10f, 0.09f}, {0.04f, 0.035f, 0.03f}, 0.80f, 0.86f, 0.45f}},
        {"Warm Mercenary", "warm", 1.81f, 0.62f, 0.62f, 0.19f, {0.22f, 0.13f, 0.06f},
         {{0.15f, 0.21f, 0.30f}, {0.08f, 0.09f, 0.11f}, {0.04f, 0.04f, 0.04f}, 0.78f, 0.85f, 0.42f}},
        {"Cool Specialist", "cool", 1.75f, 0.50f, 0.48f, 0.20f, {0.42f, 0.34f, 0.22f},
         {{0.26f, 0.27f, 0.29f}, {0.10f, 0.10f, 0.11f}, {0.05f, 0.045f, 0.04f}, 0.82f, 0.86f, 0.44f}},
        {"Heavy Bruiser", "warm", 1.87f, 0.82f, 0.84f, 0.17f, {0.28f, 0.13f, 0.06f},
         {{0.34f, 0.15f, 0.13f}, {0.11f, 0.10f, 0.10f}, {0.04f, 0.035f, 0.03f}, 0.80f, 0.86f, 0.45f}},
        {"Tactical Recon", "neutral", 1.73f, 0.44f, 0.38f, 0.24f, {0.09f, 0.08f, 0.07f},
         {{0.25f, 0.22f, 0.15f}, {0.10f, 0.09f, 0.08f}, {0.045f, 0.04f, 0.035f}, 0.82f, 0.86f, 0.45f}},
        {"Grey Veteran", "cool", 1.80f, 0.66f, 0.60f, 0.18f, {0.50f, 0.51f, 0.54f},
         {{0.14f, 0.18f, 0.16f}, {0.08f, 0.09f, 0.08f}, {0.04f, 0.038f, 0.035f}, 0.80f, 0.86f, 0.45f}}
    }};
    return kSpecs;
}

class VividEnemyActor final {
public:
    bool init(gfx::Device& device,
              const lib::mechanics::AnatomyProfileDef& profile,
              int archetypeIndex,
              render::float3 startPos,
              float startYawRad,
              uint64_t seed,
              std::vector<std::shared_ptr<VividModelBundle>>& bundleRegistry) {
        using namespace render;
        const auto& specs = vividEnemyArchetypes();
        archetypeIndex_ = std::clamp(archetypeIndex, 0, static_cast<int>(specs.size()) - 1);
        const auto& spec = specs[static_cast<std::size_t>(archetypeIndex_)];

        vivid::HumanDNA dna = vivid::HumanDNA::preset(spec.dnaPreset);
        dna.id = "enemy_" + std::to_string(seed);
        dna.displayName = spec.label;
        // Keep dna.seed small so HumanGroom's float golden-angle spiral keeps full 24-bit precision.
        dna.seed = static_cast<uint32_t>(101u + (seed % 2048u) * 7u);
        dna.anatomy.heightMeters = spec.heightMeters;
        dna.anatomy.shoulderWidth = spec.shoulderWidth;
        dna.anatomy.bodyBuild = spec.bodyBuild;
        dna.groom.lengthMeters = spec.hairLengthMeters;
        dna.groom.color = spec.hairColor;
        dna.groom.density = 0.82f;
        dna.groom.guideCount = 768;
        dna.groom.segments = 8;

        auto bundle = std::make_shared<VividModelBundle>();
        bundle->asset = vivid::generateHumanFigure(
            dna, vivid::GroomQuality::High, vivid::HumanMaterialQuality::High, spec.outfit);
        if (!bundle->asset.head) {
            return false;
        }

        const float modelH = std::max(0.1f, bundle->asset.head->boundsMax.y - bundle->asset.head->boundsMin.y);
        bundle->modelScale = dna.anatomy.heightMeters / modelH;
        bundle->modelFloorOffsetY = -bundle->asset.head->boundsMin.y * bundle->modelScale;
        bundle->headNodeIndex = bundle->asset.rig.head >= 0
            ? bundle->asset.rig.head
            : bundle->asset.head->findNode("head");

        // Rebuild draped VIVID groom cards in real-world head scale (canonical VividHumans.h path).
        vivid::GroomShape groomShape;
        groomShape.unitsPerMeter = 1.0f / bundle->modelScale;
        groomShape.drape = true;
        groomShape.cardHalfWidthMeters = 0.0105f;
        bundle->asset.groom.generate(dna, vivid::GroomQuality::High, groomShape);
        bundle->asset.hair = bundle->asset.groom.makeCardModel(dna, vivid::HumanMaterialQuality::High);

        if (!uploadModel(device, *bundle->asset.head)) {
            bundle->releaseGpu(device);
            return false;
        }
        if (bundle->asset.hair && !uploadModel(device, *bundle->asset.hair)) {
            render::releaseModel(device, *bundle->asset.hair);
            bundle->asset.hair.reset();
        }

        // Build per-instance material palette: native VIVID PBR materials + Flesh Exposed + Deep Trauma/Fracture.
        bundle->materials = bundle->asset.head->materials;
        bundle->fleshMaterialIndex = static_cast<int>(bundle->materials.size());
        Material fleshMat;
        fleshMat.name = "anatomy.flesh_exposed";
        fleshMat.baseColor = {0.46f, 0.025f, 0.025f, 1.0f};
        fleshMat.roughness = 0.26f;
        fleshMat.metallic = 0.0f;
        bundle->materials.push_back(fleshMat);

        bundle->boneMaterialIndex = static_cast<int>(bundle->materials.size());
        Material boneMat;
        boneMat.name = "anatomy.bone_exposed";
        boneMat.baseColor = {0.62f, 0.12f, 0.08f, 1.0f};
        boneMat.roughness = 0.34f;
        boneMat.metallic = 0.0f;
        bundle->materials.push_back(boneMat);

        bundle_ = bundle;
        bundleRegistry.push_back(std::move(bundle));

        WalkCycleSettings walkCfg;
        walkCfg.duration = 1.12f;
        walkClip_ = vivid::humanWalkPreviewClip(*bundle_->asset.head, walkCfg);
        idleClip_ = vivid::humanPreviewClip(*bundle_->asset.head, 0, true);
        bindPose(*bundle_->asset.head, pose_);

        nodeMaterials_.assign(bundle_->asset.head->nodes.size(), -1);
        buildNodeZoneMapping(profile);

        idleFaceCfg_.seed = dna.seed;
        idleFaceCfg_.saccades = true;
        idleFaceCfg_.expressions = true;
        idleFaceCfg_.microMotion = 0.85f;
        idleFaceCfg_.lidRest = 0.12f;
        idleFaceCfg_.subtle = true;

        homePos_ = startPos;
        worldPos_ = startPos;
        yawRad_ = startYawRad;
        resetAnatomy(profile, seed);
        evaluateLivePose(0.0f);
        return true;
    }

    void resetAnatomy(const lib::mechanics::AnatomyProfileDef& profile, uint64_t seed) {
        auto st = lib::mechanics::makeAnatomyBodyState(profile, seed);
        if (st) {
            anatomy_ = *st;
        }
        buildNodeZoneMapping(profile);
        stumps_.clear();
        crawling_ = false;
        dead_ = false;
        disarmed_ = false;
        fallProgress_ = 0.0f;
        staggerTimer_ = 0.0f;
        painTimer_ = 0.0f;
        bleedDripTimer_ = 0.0f;
        animTime_ = float(seed % 97) * 0.04f;
        walkTime_ = 0.0f;
        movingRatio_ = 0.0f;
        patrolPhase_ = float(seed % 31) * 0.2f;
        lastLocomotionMilli_ = 1000;
        lastGripLMilli_ = 1000;
        lastGripRMilli_ = 1000;
        std::fill(nodeMaterials_.begin(), nodeMaterials_.end(), -1);
        evaluateLivePose(0.0f);
    }

    // Exact rigid body frame used both for rendering AND for transforming incoming rays/blasts
    // into local anatomy coordinates so hitboxes align 1:1 even while staggering, crawling, or dead.
    render::mat4 bodyFrameMatrix() const noexcept {
        using namespace render;
        const float fallAngle = fallProgress_ * 1.48f; // ~85 deg collapse when dead, ~61 deg when crawling
        const float dropY = fallProgress_ * 0.14f;
        const float staggerPitch = staggerTimer_ > 0.0f ? -staggerTimer_ * 0.55f : 0.0f;
        return mat4::translate({worldPos_.x, worldPos_.y + dropY, worldPos_.z}) *
               mat4::rotateY(yawRad_) *
               mat4::rotateX(fallAngle + staggerPitch);
    }

    render::mat4 inverseBodyFrameMatrix() const noexcept {
        using namespace render;
        const float fallAngle = fallProgress_ * 1.48f;
        const float dropY = fallProgress_ * 0.14f;
        const float staggerPitch = staggerTimer_ > 0.0f ? -staggerTimer_ * 0.55f : 0.0f;
        return mat4::rotateX(-(fallAngle + staggerPitch)) *
               mat4::rotateY(-yawRad_) *
               mat4::translate({-worldPos_.x, -(worldPos_.y + dropY), -worldPos_.z});
    }

    render::mat4 modelWorldMatrix() const noexcept {
        using namespace render;
        return bodyFrameMatrix() *
               mat4::translate({0.0f, bundle_->modelFloorOffsetY, 0.0f}) *
               mat4::scale({bundle_->modelScale, bundle_->modelScale, bundle_->modelScale});
    }

    render::float3 worldPointFromBodyLocal(render::float3 localPt) const noexcept {
        return bodyFrameMatrix().transformPoint(localPt);
    }

    render::float3 worldDirFromBodyLocal(render::float3 localDir) const noexcept {
        return bodyFrameMatrix().transformDir(localDir);
    }

    render::float3 bodyLocalPointFromWorld(render::float3 worldPt) const noexcept {
        return inverseBodyFrameMatrix().transformPoint(worldPt);
    }

    struct OutcomeSummary {
        bool anyFracture = false;
        bool anyCleanSever = false;
        bool anyGib = false;
        bool hitArmorOnly = false;
        bool becameFatal = false;
        render::float3 mainImpactWorld{};
    };

    OutcomeSummary applyAnatomyOutcome(const lib::mechanics::AnatomyProfileDef& profile,
                                       const lib::mechanics::AnatomyStepResult& result,
                                       std::vector<SeveredLimbPiece>& pieces,
                                       std::vector<BloodParticle>& particles,
                                       std::vector<BloodPool>& bloodPools,
                                       Random& visualRng,
                                       std::size_t maxPiecesBudget = 180) {
        using namespace lib::mechanics;
        using namespace render;

        OutcomeSummary summary;
        summary.mainImpactWorld = worldPointFromBodyLocal({0.0f, 1.35f, 0.0f});

        // Snapshot current live VIVID world matrices BEFORE detaching joints so severed 3D pieces
        // start at the exact pixel-accurate world pose of the living limb/head!
        evaluateLivePose(0.0f);
        const mat4 bodyWorld = bodyFrameMatrix();
        const mat4 modelWorld = modelWorldMatrix();

        if (result.capabilities.slotsMilli.contains(1)) {
            lastLocomotionMilli_ = result.capabilities.slotsMilli.at(1);
        }
        if (result.capabilities.slotsMilli.contains(2)) {
            lastGripLMilli_ = result.capabilities.slotsMilli.at(2);
        }
        if (result.capabilities.slotsMilli.contains(3)) {
            lastGripRMilli_ = result.capabilities.slotsMilli.at(3);
        }

        if (result.capabilities.crawling) {
            crawling_ = true;
        }
        if (!result.capabilities.disarmedSlots.empty()) {
            disarmed_ = true;
        }
        if (result.capabilities.staggered || result.capabilities.knockedDown) {
            staggerTimer_ = 0.32f;
        }
        if (!result.surfaceCues.empty() || !result.fractures.empty() || !result.severedFragments.empty()) {
            painTimer_ = 0.65f;
        }
        if (result.fatal || anatomy_.dead) {
            if (!dead_) {
                summary.becameFatal = true;
                const float3 chestSpot = bodyWorld.transformPoint({0.0f, 1.15f, 0.0f});
                spawnBloodPool(bloodPools, {chestSpot.x, 0.018f, chestSpot.z}, 0.82f, visualRng);
            }
            dead_ = true;
        }

        // Update exposed FLESH / Bone damage materials per node on the living actor.
        for (const auto& [zoneId, zs] : anatomy_.zones) {
            const auto nodesIt = zoneToNodes_.find(zoneId);
            if (nodesIt == zoneToNodes_.end()) {
                continue;
            }
            int matIdx = -1;
            if (zs.fractured) {
                matIdx = bundle_->boneMaterialIndex;
            } else if (zs.exposedLayerIndex > 0) {
                matIdx = bundle_->fleshMaterialIndex;
            }
            for (int nodeIdx : nodesIt->second) {
                if (nodeIdx >= 0 && static_cast<std::size_t>(nodeIdx) < nodeMaterials_.size()) {
                    nodeMaterials_[static_cast<std::size_t>(nodeIdx)] = matIdx;
                }
            }
        }

        if (!result.fractures.empty()) {
            summary.anyFracture = true;
        }

        auto toWorldPt = [&](Vec3 localPt) -> float3 {
            return bodyWorld.transformPoint(
                {float(localPt.x.toDouble()), float(localPt.y.toDouble()), float(localPt.z.toDouble())});
        };
        auto toWorldVec = [&](Vec3 localVec) -> float3 {
            return bodyWorld.transformDir(
                {float(localVec.x.toDouble()), float(localVec.y.toDouble()), float(localVec.z.toDouble())});
        };

        // Attach bloody stump caps to the detached joint's actual animated node index.
        for (const auto& stump : result.stumpCaps) {
            int anchorNode = -1;
            if (const auto zIt = zoneToAnchorNode_.find(stump.detachedZoneId); zIt != zoneToAnchorNode_.end()) {
                anchorNode = zIt->second;
            }
            float stumpRad = 0.058f;
            if (const auto nIt = zoneToName_.find(stump.detachedZoneId); nIt != zoneToName_.end()) {
                if (nIt->second == "head") stumpRad = 0.068f;
                else if (nIt->second.find("thigh") != std::string::npos) stumpRad = 0.082f;
                else if (nIt->second.find("hand") != std::string::npos) stumpRad = 0.042f;
            }
            stumps_.push_back({
                stump.parentZoneId,
                stump.detachedZoneId,
                anchorNode,
                {float(stump.localPoint.x.toDouble()),
                 float(stump.localPoint.y.toDouble()),
                 float(stump.localPoint.z.toDouble())},
                stumpRad
            });
        }

        // Spawn persistent 3D severed limb pieces (real VIVID geometry) and chunky overkill gibs!
        for (const auto& frag : result.severedFragments) {
            const float3 hitWorld = toWorldPt(frag.localOrigin);
            summary.mainImpactWorld = hitWorld;

            // Clamp raw simulation impulse into physically readable yard speeds so pieces arc
            // visibly across the yard and come to rest on the asphalt instead of flying out of sight.
            float3 rawVel = toWorldVec(frag.linearImpulse);
            const float rawSpeed = length(rawVel);
            const float maxSpeed = frag.isGib ? 7.8f : 5.6f;
            const float minSpeed = frag.isGib ? 2.4f : 1.6f;
            if (rawSpeed > maxSpeed) {
                rawVel = rawVel * (maxSpeed / rawSpeed);
            } else if (rawSpeed > 1e-4f && rawSpeed < minSpeed) {
                rawVel = rawVel * (minSpeed / rawSpeed);
            }
            rawVel.y = std::clamp(rawVel.y + (frag.isGib ? 1.8f : 1.2f), 0.8f, 4.8f);

            if (!frag.isGib) {
                summary.anyCleanSever = true;
                SeveredLimbPiece piece;
                piece.isGib = false;
                piece.bundle = bundle_;
                piece.nodeMaterials = nodeMaterials_;

                // Collect all VIVID nodes belonging to the severed subtree.
                std::vector<int> detachedNodes;
                bool includesHead = false;
                for (int64_t zid : frag.includedZones) {
                    if (const auto nIt = zoneToName_.find(zid);
                        nIt != zoneToName_.end() && nIt->second == "head") {
                        includesHead = true;
                    }
                    if (const auto it = zoneToNodes_.find(zid); it != zoneToNodes_.end()) {
                        for (int idx : it->second) {
                            detachedNodes.push_back(idx);
                        }
                    }
                }
                std::sort(detachedNodes.begin(), detachedNodes.end());
                detachedNodes.erase(std::unique(detachedNodes.begin(), detachedNodes.end()), detachedNodes.end());

                // Compute world center of the severed VIVID subtree so rotation happens around its true CoM.
                float3 pivotWorld{0.0f, 0.0f, 0.0f};
                int pivotSamples = 0;
                for (int idx : detachedNodes) {
                    if (idx >= 0 && static_cast<std::size_t>(idx) < facePose_.size()) {
                        const mat4 nw = modelWorld * facePose_[static_cast<std::size_t>(idx)];
                        pivotWorld += nw.transformPoint({0.0f, 0.0f, 0.0f});
                        ++pivotSamples;
                    }
                }
                if (pivotSamples > 0) {
                    pivotWorld = pivotWorld * (1.0f / float(pivotSamples));
                } else {
                    pivotWorld = hitWorld;
                }
                pivotWorld.y = std::max(0.22f, pivotWorld.y);

                piece.pos = pivotWorld;
                piece.vel = rawVel;
                piece.angVel = {
                    (float(visualRng.below(2001)) - 1000.0f) * 0.0085f,
                    (float(visualRng.below(2001)) - 1000.0f) * 0.0065f,
                    (float(visualRng.below(2001)) - 1000.0f) * 0.0085f
                };
                piece.includeHair = includesHead && (bundle_->asset.hair != nullptr);
                piece.cutCapLocalPos = hitWorld - pivotWorld;
                piece.cutCapRadius = includesHead ? 0.068f : 0.055f;
                piece.restRadius = includesHead ? 0.125f : 0.082f;

                piece.localNodeMatrices.assign(facePose_.size(), mat4::scale({0.0f, 0.0f, 0.0f}));
                const mat4 recenter = mat4::translate(-pivotWorld) * modelWorld;
                for (int idx : detachedNodes) {
                    if (idx >= 0 && static_cast<std::size_t>(idx) < facePose_.size()) {
                        piece.localNodeMatrices[static_cast<std::size_t>(idx)] =
                            recenter * facePose_[static_cast<std::size_t>(idx)];
                    }
                }
                if (piece.includeHair && bundle_->headNodeIndex >= 0 &&
                    static_cast<std::size_t>(bundle_->headNodeIndex) < facePose_.size()) {
                    // Preserve bundle->modelScale by applying humanRigidMatrix ONLY to the bone-space head matrix!
                    piece.hairLocalMatrix =
                        recenter * vivid::humanRigidMatrix(facePose_[static_cast<std::size_t>(bundle_->headNodeIndex)]);
                }

                pieces.push_back(std::move(piece));
                if (pieces.size() > maxPiecesBudget) {
                    pieces.erase(pieces.begin());
                }
                spawnBloodBurst(hitWorld, normalize(rawVel), 26, particles, visualRng);
                spawnBloodPool(bloodPools, {hitWorld.x, 0.018f, hitWorld.z}, 0.65f, visualRng);
            } else {
                summary.anyGib = true;
                SeveredLimbPiece chunk;
                chunk.isGib = true;
                chunk.pos = hitWorld + float3{
                    (float(visualRng.below(201)) - 100.0f) * 0.001f,
                    (float(visualRng.below(151)) - 50.0f) * 0.001f,
                    (float(visualRng.below(201)) - 100.0f) * 0.001f
                };
                chunk.pos.y = std::max(0.20f, chunk.pos.y);
                chunk.vel = rawVel;
                chunk.angVel = {
                    (float(visualRng.below(2001)) - 1000.0f) * 0.012f,
                    (float(visualRng.below(2001)) - 1000.0f) * 0.012f,
                    (float(visualRng.below(2001)) - 1000.0f) * 0.012f
                };
                const float sx = 0.095f + float(visualRng.below(55)) * 0.001f;
                const float sy = 0.068f + float(visualRng.below(45)) * 0.001f;
                const float sz = 0.105f + float(visualRng.below(60)) * 0.001f;
                chunk.gibScale = {sx, sy, sz};
                chunk.restRadius = sy * 0.85f;
                chunk.gibVariant = static_cast<int>(visualRng.below(3));
                pieces.push_back(std::move(chunk));
                if (pieces.size() > maxPiecesBudget) {
                    pieces.erase(pieces.begin());
                }
                spawnBloodBurst(hitWorld, normalize(rawVel), 16, particles, visualRng);
                spawnBloodPool(bloodPools, {worldPos_.x, 0.012f, worldPos_.z}, 0.62f, visualRng);
            }
        }

        bool sawAnyCue = false;
        bool allArmor = true;
        for (const auto& cue : result.surfaceCues) {
            sawAnyCue = true;
            const float3 hitWorld = toWorldPt(cue.localPoint);
            const float3 hitNorm = toWorldVec(cue.normal);
            summary.mainImpactWorld = hitWorld;
            if (cue.exposedKind != AnatomyLayerKind::Armor) {
                allArmor = false;
                spawnBloodBurst(hitWorld, hitNorm, 8, particles, visualRng);
            }
        }
        summary.hitArmorOnly = sawAnyCue && allArmor && !summary.anyFracture &&
                               !summary.anyCleanSever && !summary.anyGib;
        return summary;
    }

    template <typename SlideFn>
    void update(float dt,
                const render::float3& playerPos,
                EnemyBehaviorMode behavior,
                SlideFn&& slideOnYard,
                std::vector<BloodPool>& bloodPools,
                Random& visualRng) {
        animTime_ += dt;
        staggerTimer_ = std::max(0.0f, staggerTimer_ - dt);
        painTimer_ = std::max(0.0f, painTimer_ - dt);

        if (dead_ || crawling_) {
            const float targetFall = dead_ ? 1.0f : 0.72f;
            fallProgress_ = std::min(targetFall, fallProgress_ + dt * 3.6f);
        }

        movingRatio_ = 0.0f;
        if (!dead_) {
            if (behavior == EnemyBehaviorMode::StandTarget) {
                // Keep facing the player smoothly so every zone is easy to inspect and test.
                const render::float3 toPlayer = playerPos - worldPos_;
                const float dist = std::hypot(toPlayer.x, toPlayer.z);
                if (dist > 0.05f) {
                    yawRad_ = std::atan2(toPlayer.x, toPlayer.z);
                }
            } else if (behavior == EnemyBehaviorMode::PatrolYard && staggerTimer_ <= 0.0f) {
                const float speedFactor = static_cast<float>(lastLocomotionMilli_) / 1000.0f;
                const float moveSpeed = crawling_ ? 0.25f : (0.95f * std::max(0.25f, speedFactor));
                patrolPhase_ += dt * (crawling_ ? 0.25f : 0.65f);
                const render::float3 target{
                    homePos_.x + std::sin(patrolPhase_) * 3.4f,
                    0.0f,
                    homePos_.z + std::cos(patrolPhase_ * 0.7f) * 1.8f
                };
                const render::float3 delta = target - worldPos_;
                const float d = std::hypot(delta.x, delta.z);
                if (d > 0.08f) {
                    yawRad_ = std::atan2(delta.x, delta.z);
                    worldPos_.x += (delta.x / d) * moveSpeed * dt;
                    worldPos_.z += (delta.z / d) * moveSpeed * dt;
                    worldPos_ = slideOnYard(worldPos_, 0.45f);
                    walkTime_ += dt * (crawling_ ? 0.45f : std::max(0.4f, speedFactor));
                    movingRatio_ = 1.0f;
                }
            } else if (behavior == EnemyBehaviorMode::AdvanceToPlayer) {
                const render::float3 toPlayer = playerPos - worldPos_;
                const float dist = std::hypot(toPlayer.x, toPlayer.z);
                if (dist > 0.05f) {
                    yawRad_ = std::atan2(toPlayer.x, toPlayer.z);
                }
                if (dist > 2.4f && staggerTimer_ <= 0.0f) {
                    const float speedFactor = static_cast<float>(lastLocomotionMilli_) / 1000.0f;
                    const float moveSpeed = crawling_ ? 0.30f : (1.15f * std::max(0.25f, speedFactor));
                    worldPos_.x += (toPlayer.x / dist) * moveSpeed * dt;
                    worldPos_.z += (toPlayer.z / dist) * moveSpeed * dt;
                    worldPos_ = slideOnYard(worldPos_, 0.45f);
                    walkTime_ += dt * (crawling_ ? 0.50f : std::max(0.45f, speedFactor));
                    movingRatio_ = 1.0f;
                }
            }
        }

        // Crawling / bleeding enemies leave a blood trail on the asphalt.
        if (crawling_ && !dead_ && movingRatio_ > 0.1f) {
            bleedDripTimer_ += dt;
            if (bleedDripTimer_ >= 0.45f) {
                bleedDripTimer_ = 0.0f;
                spawnBloodPool(bloodPools, {worldPos_.x, 0.011f, worldPos_.z}, 0.28f, visualRng);
            }
        }

        evaluateLivePose(dt);
    }

    void draw(render::Renderer3D& renderer,
              const render::Mesh& stumpFleshMesh,
              const render::Mesh& stumpBoneMesh) {
        using namespace render;
        if (!bundle_ || !bundle_->asset.head) {
            return;
        }

        // Keep an un-hidden copy of matrices so stumps track their exact joint transforms.
        drawNodeWorld_ = facePose_;
        bool headDetached = false;
        for (const auto& [zoneId, zs] : anatomy_.zones) {
            if (zs.isAlive()) {
                continue;
            }
            const auto zIt = zoneToName_.find(zoneId);
            if (zIt != zoneToName_.end() && zIt->second == "head") {
                headDetached = true;
            }
            const auto nodesIt = zoneToNodes_.find(zoneId);
            if (nodesIt == zoneToNodes_.end()) {
                continue;
            }
            for (int nodeIdx : nodesIt->second) {
                if (nodeIdx >= 0 && static_cast<std::size_t>(nodeIdx) < drawNodeWorld_.size()) {
                    drawNodeWorld_[static_cast<std::size_t>(nodeIdx)] = mat4::scale({0.0f, 0.0f, 0.0f});
                }
            }
        }

        const mat4 worldTransform = modelWorldMatrix();

        ModelDraw bodyDraw;
        bodyDraw.model = bundle_->asset.head.get();
        bodyDraw.world = worldTransform;
        bodyDraw.nodeWorld = &drawNodeWorld_;
        bodyDraw.materials = &bundle_->materials;
        bodyDraw.nodeMaterial = &nodeMaterials_;
        renderer.drawModel(bodyDraw);

        // Canonical VIVID hair attachment: rigidly follows the animated head bone!
        if (bundle_->asset.hair && !headDetached &&
            bundle_->headNodeIndex >= 0 &&
            static_cast<std::size_t>(bundle_->headNodeIndex) < facePose_.size()) {
            ModelDraw hairDraw;
            hairDraw.model = bundle_->asset.hair.get();
            hairDraw.world = worldTransform *
                             vivid::humanRigidMatrix(facePose_[static_cast<std::size_t>(bundle_->headNodeIndex)]);
            renderer.drawModel(hairDraw);
        }

        // Render bloody flesh stump + protruding white bone tip at each severed joint.
        const mat4 bodyFrame = bodyFrameMatrix();
        for (const auto& stump : stumps_) {
            const auto parentIt = anatomy_.zones.find(stump.parentZoneId);
            if (parentIt == anatomy_.zones.end() || !parentIt->second.isAlive()) {
                continue;
            }
            float3 stumpWorldPos;
            if (stump.anchorNodeIdx >= 0 &&
                static_cast<std::size_t>(stump.anchorNodeIdx) < facePose_.size()) {
                stumpWorldPos = (worldTransform * facePose_[static_cast<std::size_t>(stump.anchorNodeIdx)])
                                    .transformPoint({0.0f, 0.0f, 0.0f});
            } else {
                stumpWorldPos = bodyFrame.transformPoint(stump.fallbackLocalOffset);
            }
            const mat4 fleshXf = mat4::translate(stumpWorldPos) *
                                 mat4::scale({stump.radius, stump.radius * 0.9f, stump.radius});
            renderer.drawMesh(stumpFleshMesh, fleshXf, {0.46f, 0.02f, 0.02f, 1.0f}, 0, 0.22f, 0.0f);

            const mat4 boneXf = mat4::translate(stumpWorldPos) *
                                mat4::rotateY(yawRad_) *
                                mat4::scale({stump.radius * 0.28f, stump.radius * 0.72f, stump.radius * 0.28f});
            renderer.drawMesh(stumpBoneMesh, boneXf, {0.86f, 0.80f, 0.68f, 1.0f}, 0, 0.45f, 0.0f);
        }
    }

    // Visual debug wireframe overlay of every alive anatomy hit-zone so users can verify 1:1 alignment.
    void drawHitboxes(render::Renderer3D& renderer,
                      const lib::mechanics::AnatomyProfileDef& profile) const {
        using namespace render;
        using namespace lib::mechanics;
        const mat4 bodyWorld = bodyFrameMatrix();

        auto drawCircle = [&](float3 center, float3 uAxis, float3 vAxis, float radius, uint32_t col) {
            constexpr int kSegs = 16;
            for (int i = 0; i < kSegs; ++i) {
                const float a0 = float(i) * 6.2831853f / float(kSegs);
                const float a1 = float(i + 1) * 6.2831853f / float(kSegs);
                const float3 p0 = center + uAxis * (std::cos(a0) * radius) + vAxis * (std::sin(a0) * radius);
                const float3 p1 = center + uAxis * (std::cos(a1) * radius) + vAxis * (std::sin(a1) * radius);
                renderer.line(bodyWorld.transformPoint(p0), bodyWorld.transformPoint(p1), col);
            }
        };

        for (const auto& [zoneId, def] : profile.zones) {
            if (!def.hasLocalShape) {
                continue;
            }
            const auto stIt = anatomy_.zones.find(zoneId);
            if (stIt == anatomy_.zones.end() || !stIt->second.isAlive()) {
                continue;
            }
            const auto& zs = stIt->second;
            uint32_t col = rgba(70, 235, 110, 220);
            if (zs.fractured) col = rgba(255, 80, 50, 235);
            else if (zs.exposedLayerIndex > 0) col = rgba(255, 200, 50, 230);

            const auto& s = def.localShape;
            const float3 a{float(s.a.x.toDouble()), float(s.a.y.toDouble()), float(s.a.z.toDouble())};
            const float3 b{float(s.b.x.toDouble()), float(s.b.y.toDouble()), float(s.b.z.toDouble())};
            const float r = float(s.radius.toDouble());

            if (s.kind == ShapeKind::Sphere) {
                drawCircle(a, {1, 0, 0}, {0, 1, 0}, r, col);
                drawCircle(a, {0, 0, 1}, {0, 1, 0}, r, col);
                drawCircle(a, {1, 0, 0}, {0, 0, 1}, r, col);
            } else if (s.kind == ShapeKind::Capsule) {
                drawCircle(a, {1, 0, 0}, {0, 0, 1}, r, col);
                drawCircle(b, {1, 0, 0}, {0, 0, 1}, r, col);
                const float3 offsets[4] = {{r, 0, 0}, {-r, 0, 0}, {0, 0, r}, {0, 0, -r}};
                for (const auto& o : offsets) {
                    renderer.line(bodyWorld.transformPoint(a + o), bodyWorld.transformPoint(b + o), col);
                }
            } else {
                const float3 h{float(s.half.x.toDouble()), float(s.half.y.toDouble()), float(s.half.z.toDouble())};
                float3 corners[8];
                for (int k = 0; k < 8; ++k) {
                    corners[k] = bodyWorld.transformPoint(
                        a + float3{(k & 1) ? h.x : -h.x, (k & 2) ? h.y : -h.y, (k & 4) ? h.z : -h.z});
                }
                const int edges[12][2] = {
                    {0,1},{2,3},{4,5},{6,7},
                    {0,2},{1,3},{4,6},{5,7},
                    {0,4},{1,5},{2,6},{3,7}
                };
                for (const auto& e : edges) {
                    renderer.line(corners[e[0]], corners[e[1]], col);
                }
            }
        }
    }

    static void spawnBloodPool(std::vector<BloodPool>& pools,
                               render::float3 pos,
                               float targetRadius,
                               Random& rng) {
        BloodPool bp;
        bp.pos = pos;
        bp.pos.y = 0.018f + float(pools.size() % 7) * 0.0006f;
        bp.currentRadius = 0.14f;
        bp.targetRadius = targetRadius * (0.85f + float(rng.below(350)) * 0.001f);
        bp.yaw = float(rng.below(628)) * 0.01f;
        pools.push_back(bp);
        if (pools.size() > 120) {
            pools.erase(pools.begin());
        }
    }

    static void spawnBloodBurst(render::float3 origin,
                                render::float3 dir,
                                int count,
                                std::vector<BloodParticle>& particles,
                                Random& rng) {
        for (int i = 0; i < count; ++i) {
            const float jx = (float(rng.below(2001)) - 1000.0f) * 0.0024f;
            const float jy = (float(rng.below(1501)) + 250.0f) * 0.0024f;
            const float jz = (float(rng.below(2001)) - 1000.0f) * 0.0024f;
            BloodParticle p;
            p.pos = origin;
            p.vel = dir * 2.4f + render::float3{jx, jy, jz};
            p.size = 0.013f + float(rng.below(18)) * 0.001f;
            p.maxAge = 0.42f + float(rng.below(40)) * 0.01f;
            particles.push_back(p);
            if (particles.size() > 480) {
                particles.erase(particles.begin());
            }
        }
    }

    lib::mechanics::AnatomyBodyState& anatomyState() noexcept { return anatomy_; }
    const lib::mechanics::AnatomyBodyState& anatomyState() const noexcept { return anatomy_; }
    bool isDead() const noexcept { return dead_; }
    bool isCrawling() const noexcept { return crawling_; }
    bool isDisarmed() const noexcept { return disarmed_; }
    int32_t locomotionMilli() const noexcept { return lastLocomotionMilli_; }
    int32_t gripLMilli() const noexcept { return lastGripLMilli_; }
    int32_t gripRMilli() const noexcept { return lastGripRMilli_; }
    render::float3 worldPos() const noexcept { return worldPos_; }
    const char* archetypeName() const noexcept {
        return vividEnemyArchetypes()[static_cast<std::size_t>(archetypeIndex_)].label;
    }

private:
    void evaluateLivePose(float dt) {
        if (!bundle_ || !bundle_->asset.head) {
            return;
        }
        const auto& model = *bundle_->asset.head;
        render::bindPose(model, pose_);
        if (!dead_) {
            if (idleClip_.duration > 0.0f) {
                render::sampleClip(idleClip_, std::fmod(animTime_, idleClip_.duration), pose_);
            }
            if (movingRatio_ > 0.05f && walkClip_.duration > 0.0f) {
                render::sampleClip(walkClip_, std::fmod(walkTime_, walkClip_.duration), pose_, movingRatio_);
            }
        }
        render::worldMatrices(model, pose_, nodeWorld_);

        // Drive VIVID facial controller: idle saccades/blinks + pain grimace on hits.
        (void)vivid::humanIdleFace(face_, animTime_, idleFaceCfg_);
        if (painTimer_ > 0.0f && !dead_) {
            const float k = std::clamp(painTimer_ / 0.65f, 0.0f, 1.0f);
            face_.setEmotion(vivid::Emotion::Surprise, 0.9f * k);
            face_.set(vivid::Layer::Tracking, vivid::Channel::JawOpen, 0.75f * k);
        } else if (dead_) {
            face_.set(vivid::Layer::Tracking, vivid::Channel::EyeBlinkLeft, 1.0f);
            face_.set(vivid::Layer::Tracking, vivid::Channel::EyeBlinkRight, 1.0f);
            face_.set(vivid::Layer::Tracking, vivid::Channel::JawOpen, 0.18f);
        }
        if (dt <= 0.0f || dt > 0.5f) {
            face_.snap();
        } else {
            face_.advance(dt);
        }

        facePose_.resize(nodeWorld_.size());
        if (!bundle_->asset.rig.compose(nodeWorld_, facePose_, face_.frame())) {
            facePose_ = nodeWorld_;
        }
    }

    void buildNodeZoneMapping(const lib::mechanics::AnatomyProfileDef& profile) {
        zoneToNodes_.clear();
        zoneToName_.clear();
        zoneToAnchorNode_.clear();
        if (!bundle_ || !bundle_->asset.head) {
            return;
        }
        const auto& nodes = bundle_->asset.head->nodes;

        std::map<std::string, int64_t> nameToZone;
        for (const auto& [zoneId, def] : profile.zones) {
            zoneToName_[zoneId] = def.name;
            if (!def.name.empty()) {
                nameToZone[def.name] = zoneId;
            }
        }

        auto findZone = [&](const char* semantic) -> int64_t {
            const auto it = nameToZone.find(semantic);
            return it == nameToZone.end() ? 0 : it->second;
        };

        auto matchZoneForNode = [&](const std::string& nodeName) -> int64_t {
            if (const auto it = nameToZone.find(nodeName); it != nameToZone.end()) {
                return it->second;
            }
            if (nodeName == "head" || nodeName == "jaw" || nodeName == "nose" ||
                nodeName == "neck" || nodeName == "teeth" || nodeName == "tongue" ||
                nodeName.find("cheek") != std::string::npos ||
                nodeName.find("ear") != std::string::npos ||
                nodeName.find("Lip") != std::string::npos ||
                nodeName.find("eye") != std::string::npos ||
                nodeName.find("Eye") != std::string::npos ||
                nodeName.find("iris") != std::string::npos ||
                nodeName.find("cornea") != std::string::npos ||
                nodeName.find("lid") != std::string::npos ||
                nodeName.find("brow") != std::string::npos) {
                return findZone("head");
            }
            if (nodeName == "body.deltoid.L" || nodeName == "body.upperarm.L") return findZone("upperarm_l");
            if (nodeName == "body.forearm.L") return findZone("lowerarm_l");
            if (nodeName == "body.hand.L") return findZone("hand_l") ? findZone("hand_l") : findZone("lowerarm_l");
            if (nodeName == "body.deltoid.R" || nodeName == "body.upperarm.R") return findZone("upperarm_r");
            if (nodeName == "body.forearm.R") return findZone("lowerarm_r");
            if (nodeName == "body.hand.R") return findZone("hand_r") ? findZone("hand_r") : findZone("lowerarm_r");
            if (nodeName == "body.thigh.L") return findZone("thigh_l");
            if (nodeName == "body.shin.L" || nodeName == "body.shoe.L") return findZone("calf_l");
            if (nodeName == "body.thigh.R") return findZone("thigh_r");
            if (nodeName == "body.shin.R" || nodeName == "body.shoe.R") return findZone("calf_r");
            if (nodeName == "body.chest" || nodeName == "body.yoke") return findZone("spine_03");
            if (nodeName == "body.belly") return findZone("spine_01") ? findZone("spine_01") : findZone("spine_03");
            if (nodeName == "body.hips") return findZone("pelvis");
            return 0;
        };

        for (std::size_t i = 0; i < nodes.size(); ++i) {
            const std::string& nName = nodes[i].name;
            if (const auto exact = nameToZone.find(nName); exact != nameToZone.end()) {
                zoneToAnchorNode_[exact->second] = static_cast<int>(i);
            }
            int64_t zoneId = matchZoneForNode(nName);
            int cursor = nodes[i].parent;
            while (zoneId == 0 && cursor >= 0 && static_cast<std::size_t>(cursor) < nodes.size()) {
                zoneId = matchZoneForNode(nodes[static_cast<std::size_t>(cursor)].name);
                cursor = nodes[static_cast<std::size_t>(cursor)].parent;
            }
            if (zoneId > 0) {
                zoneToNodes_[zoneId].push_back(static_cast<int>(i));
            }
        }
    }

    std::shared_ptr<VividModelBundle> bundle_;
    render::AnimClip walkClip_;
    render::AnimClip idleClip_;
    render::Pose pose_;
    std::vector<render::mat4> nodeWorld_;
    std::vector<render::mat4> facePose_;
    std::vector<render::mat4> drawNodeWorld_;
    std::vector<int> nodeMaterials_;

    vivid::FaceController face_{0.05f};
    vivid::HumanIdleFaceSettings idleFaceCfg_{};

    std::map<int64_t, std::vector<int>> zoneToNodes_;
    std::map<int64_t, std::string> zoneToName_;
    std::map<int64_t, int> zoneToAnchorNode_;
    lib::mechanics::AnatomyBodyState anatomy_;
    std::vector<ActiveStump> stumps_;

    int archetypeIndex_ = 0;
    render::float3 homePos_{};
    render::float3 worldPos_{};
    float yawRad_ = 0.0f;
    float animTime_ = 0.0f;
    float walkTime_ = 0.0f;
    float movingRatio_ = 0.0f;
    float patrolPhase_ = 0.0f;
    float fallProgress_ = 0.0f;
    float staggerTimer_ = 0.0f;
    float painTimer_ = 0.0f;
    float bleedDripTimer_ = 0.0f;
    bool crawling_ = false;
    bool dead_ = false;
    bool disarmed_ = false;
    int32_t lastLocomotionMilli_ = 1000;
    int32_t lastGripLMilli_ = 1000;
    int32_t lastGripRMilli_ = 1000;
};

} // namespace aiverse::demo::anatomy_fps
