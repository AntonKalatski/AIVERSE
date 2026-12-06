#pragma once
// Native 3D enemy presentation wrapping AIVERSE's canonical VIVID digital human pipeline:
//   - vivid::generateHumanFigure (High PBR skin/eye/hair materials + High draped groom cards)
//   - vivid::FaceController + humanIdleFace (blinks, saccades, pain reactions) + HumanRigBinding::compose
//   - Leg-loss reaction: hop & grab stump for 0.55s -> collapse flat ONTO BACK (never spinning toward player)
//   - Visual distinction for FLESH vs SoF: destructible chest armor vest, exposed ribs on chest trauma,
//     protruding open-fracture bone shards on fractured limbs, and bloody bone stumps on severed joints
//   - Persistent 3D severed VIVID limbs + extra meat/bone burst chunks + shootable floor piece support.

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

enum class EnemyFallState : uint8_t {
    Standing = 0,
    HoppingGrabStump = 1,
    FallenOnBack = 2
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
    float hitRadius = 0.16f; // Used when player shoots pieces lying on the floor!
    float age = 0.0f;
    bool settled = false;
    bool playedImpactSound = false;
    bool spawnedPool = false;

    // 0 = real VIVID detached limb/head, 1 = meat+bone gib chunk, 2 = shattered FLESH armor plate
    int pieceKind = 0;
    render::float3 gibScale{0.11f, 0.08f, 0.13f};
    int gibVariant = 0;

    // Real VIVID model subset when pieceKind == 0:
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
    float size = 0.020f;
    float age = 0.0f;
    float maxAge = 0.55f;
};

struct BloodPool {
    render::float3 pos{};
    float currentRadius = 0.08f;
    float targetRadius = 0.34f;
    float yaw = 0.0f;
};

struct ActiveStump {
    int64_t parentZoneId = 0;
    int64_t detachedZoneId = 0;
    int anchorNodeIdx = -1;
    render::float3 fallbackLocalOffset{};
    float radius = 0.062f;
};

struct EnemyOverlayMeshes {
    const render::Mesh* stumpFlesh = nullptr;
    const render::Mesh* stumpBone = nullptr;
    const render::Mesh* armorVest = nullptr;
    const render::Mesh* exposedRibs = nullptr;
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
        {"Neutral Operative", "neutral", 1.78f, 0.56f, 0.54f, 0.18f, {0.14f, 0.09f, 0.06f},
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
        // Grounded facial proportions so procedural VIVID heads read sterner and less wide-eyed.
        dna.anatomy.eyeScale = 0.84f;
        dna.anatomy.cheekFullness = 0.34f;
        dna.anatomy.browHeight = 0.38f;
        dna.eyes.irisRadius = 0.68f;
        dna.eyes.pupil = 0.45f;
        dna.groom.lengthMeters = spec.hairLengthMeters;
        dna.groom.color = spec.hairColor;
        dna.groom.density = 0.84f;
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

        bundle->materials = bundle->asset.head->materials;
        bundle->fleshMaterialIndex = static_cast<int>(bundle->materials.size());
        Material fleshMat;
        fleshMat.name = "anatomy.flesh_exposed";
        fleshMat.baseColor = {0.26f, 0.012f, 0.014f, 1.0f};
        fleshMat.roughness = 0.24f;
        fleshMat.metallic = 0.0f;
        bundle->materials.push_back(fleshMat);

        bundle->boneMaterialIndex = static_cast<int>(bundle->materials.size());
        Material boneMat;
        boneMat.name = "anatomy.bone_exposed";
        boneMat.baseColor = {0.36f, 0.022f, 0.020f, 1.0f};
        boneMat.roughness = 0.30f;
        boneMat.metallic = 0.0f;
        bundle->materials.push_back(boneMat);

        bundle_ = bundle;
        bundleRegistry.push_back(std::move(bundle));

        WalkCycleSettings walkCfg;
        walkCfg.duration = 1.12f;
        walkClip_ = vivid::humanWalkPreviewClip(*bundle_->asset.head, walkCfg);
        idleClip_ = vivid::humanPreviewClip(*bundle_->asset.head, 0, true);
        bindPose(*bundle_->asset.head, pose_);

        // Cache key joint indices for procedural leg-loss grab-stump pose & chest armor/rib attachments.
        nodeUpperArmL_ = bundle_->asset.head->findNode("upperarm_l");
        nodeLowerArmL_ = bundle_->asset.head->findNode("lowerarm_l");
        nodeUpperArmR_ = bundle_->asset.head->findNode("upperarm_r");
        nodeLowerArmR_ = bundle_->asset.head->findNode("lowerarm_r");
        nodeChest_ = bundle_->asset.head->findNode("spine_03");
        nodePelvis_ = bundle_->asset.head->findNode("pelvis");

        nodeMaterials_.assign(bundle_->asset.head->nodes.size(), -1);
        buildNodeZoneMapping(profile);

        idleFaceCfg_.seed = dna.seed;
        idleFaceCfg_.saccades = true;
        idleFaceCfg_.expressions = true;
        idleFaceCfg_.microMotion = 0.85f;
        idleFaceCfg_.lidRest = 0.14f;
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
        fallState_ = EnemyFallState::Standing;
        hopTimer_ = 0.0f;
        hopSideSign_ = 1.0f;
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
        hadChestArmor_ = hasIntactChestArmor(profile);
        std::fill(nodeMaterials_.begin(), nodeMaterials_.end(), -1);
        evaluateLivePose(0.0f);
    }

    // Checks whether spine_03 (id=3) currently has an intact Armor layer (FLESH chest vest!).
    bool hasIntactChestArmor(const lib::mechanics::AnatomyProfileDef& profile) const noexcept {
        const auto defIt = profile.zones.find(3);
        const auto stIt = anatomy_.zones.find(3);
        if (defIt == profile.zones.end() || stIt == anatomy_.zones.end() || !stIt->second.isAlive()) {
            return false;
        }
        for (std::size_t i = 0; i < defIt->second.layers.size() && i < stIt->second.layerIntegrity.size(); ++i) {
            if (defIt->second.layers[i].kind == lib::mechanics::AnatomyLayerKind::Armor &&
                stIt->second.layerIntegrity[i] > 0) {
                return true;
            }
        }
        return false;
    }

    // Exact rigid body frame used BOTH for rendering AND for transforming incoming rays/blasts.
    // Fallen enemies lie FLAT ON THEIR BACK (negative pitch around X, face up, y = 0.14m),
    // never hovering at an awkward 61 deg nose-dive!
    render::mat4 bodyFrameMatrix() const noexcept {
        using namespace render;
        float pitchAngle = 0.0f;
        float rollAngle = 0.0f;
        float offsetY = 0.0f;

        if (fallState_ == EnemyFallState::HoppingGrabStump) {
            // Brief 0.55s one-leg hop & stumble toward the missing leg before toppling backward.
            const float u = std::clamp(hopTimer_ / 0.55f, 0.0f, 1.0f);
            offsetY = std::abs(std::sin(u * 6.2831853f * 1.5f)) * 0.13f * (1.0f - u * 0.5f);
            pitchAngle = -0.18f * u + 0.14f * std::sin(u * 9.0f);
            rollAngle = hopSideSign_ * (0.28f * u + 0.10f * std::sin(u * 11.0f));
        } else if (fallState_ == EnemyFallState::FallenOnBack) {
            // Collapse cleanly flat onto back (rotateX -87 deg -> head lies toward -Z local, face up).
            pitchAngle = -fallProgress_ * 1.52f;
            offsetY = fallProgress_ * 0.15f;
        }
        if (staggerTimer_ > 0.0f && fallState_ == EnemyFallState::Standing) {
            pitchAngle -= staggerTimer_ * 0.45f;
        }

        return mat4::translate({worldPos_.x, worldPos_.y + offsetY, worldPos_.z}) *
               mat4::rotateY(yawRad_) *
               mat4::rotateX(pitchAngle) *
               mat4::rotateZ(rollAngle);
    }

    render::mat4 inverseBodyFrameMatrix() const noexcept {
        using namespace render;
        float pitchAngle = 0.0f;
        float rollAngle = 0.0f;
        float offsetY = 0.0f;

        if (fallState_ == EnemyFallState::HoppingGrabStump) {
            const float u = std::clamp(hopTimer_ / 0.55f, 0.0f, 1.0f);
            offsetY = std::abs(std::sin(u * 6.2831853f * 1.5f)) * 0.13f * (1.0f - u * 0.5f);
            pitchAngle = -0.18f * u + 0.14f * std::sin(u * 9.0f);
            rollAngle = hopSideSign_ * (0.28f * u + 0.10f * std::sin(u * 11.0f));
        } else if (fallState_ == EnemyFallState::FallenOnBack) {
            pitchAngle = -fallProgress_ * 1.52f;
            offsetY = fallProgress_ * 0.15f;
        }
        if (staggerTimer_ > 0.0f && fallState_ == EnemyFallState::Standing) {
            pitchAngle -= staggerTimer_ * 0.45f;
        }

        return mat4::rotateZ(-rollAngle) *
               mat4::rotateX(-pitchAngle) *
               mat4::rotateY(-yawRad_) *
               mat4::translate({-worldPos_.x, -(worldPos_.y + offsetY), -worldPos_.z});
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

    render::float3 bodyLocalPointFromWorld(render::float3 worldPt) const noexcept {
        return inverseBodyFrameMatrix().transformPoint(worldPt);
    }

    struct OutcomeSummary {
        bool anyFracture = false;
        bool anyCleanSever = false;
        bool anyGib = false;
        bool hitArmorOnly = false;
        bool armorShattered = false;
        bool becameFatal = false;
        render::float3 mainImpactWorld{};
    };

    OutcomeSummary applyAnatomyOutcome(const lib::mechanics::AnatomyProfileDef& profile,
                                       const lib::mechanics::AnatomyStepResult& result,
                                       std::vector<SeveredLimbPiece>& pieces,
                                       std::vector<BloodParticle>& particles,
                                       std::vector<BloodPool>& bloodPools,
                                       Random& visualRng,
                                       std::size_t maxPiecesBudget = 260) {
        using namespace lib::mechanics;
        using namespace render;

        OutcomeSummary summary;
        summary.mainImpactWorld = worldPointFromBodyLocal({0.0f, 1.35f, 0.0f});

        evaluateLivePose(0.0f);
        const mat4 bodyWorld = bodyFrameMatrix();
        const mat4 modelWorld = modelWorldMatrix();

        // Detect FLESH chest armor shattering -> spawn flying dark Kevlar/ceramic armor plate shards!
        const bool armorStillIntact = hasIntactChestArmor(profile);
        if (hadChestArmor_ && !armorStillIntact) {
            hadChestArmor_ = false;
            summary.armorShattered = true;
            const float3 chestW = bodyWorld.transformPoint({0.0f, 1.36f, 0.14f});
            for (int k = 0; k < 5; ++k) {
                SeveredLimbPiece shard;
                shard.pieceKind = 2; // Armor plate shard
                shard.pos = chestW + float3{
                    (float(visualRng.below(201)) - 100.0f) * 0.0014f,
                    (float(visualRng.below(201)) - 100.0f) * 0.0014f,
                    0.05f
                };
                shard.vel = bodyWorld.transformDir({
                    (float(visualRng.below(2001)) - 1000.0f) * 0.0032f,
                    1.2f + float(visualRng.below(1500)) * 0.0014f,
                    2.2f + float(visualRng.below(1800)) * 0.0014f
                });
                shard.angVel = {
                    (float(visualRng.below(2001)) - 1000.0f) * 0.012f,
                    (float(visualRng.below(2001)) - 1000.0f) * 0.012f,
                    (float(visualRng.below(2001)) - 1000.0f) * 0.012f
                };
                shard.gibScale = {0.10f, 0.025f, 0.09f};
                shard.restRadius = 0.028f;
                shard.hitRadius = 0.10f;
                shard.gibVariant = k % 3;
                pieces.push_back(std::move(shard));
            }
        }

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
            painTimer_ = 0.85f;
        }

        // Check leg loss: losing ANY leg triggers hop-and-grab reaction -> collapse flat onto back!
        const bool lostLeftLeg =
            (anatomy_.zones.contains(11) && !anatomy_.zones.at(11).isAlive()) ||
            (anatomy_.zones.contains(12) && !anatomy_.zones.at(12).isAlive());
        const bool lostRightLeg =
            (anatomy_.zones.contains(13) && !anatomy_.zones.at(13).isAlive()) ||
            (anatomy_.zones.contains(14) && !anatomy_.zones.at(14).isAlive());

        if (result.fatal || anatomy_.dead) {
            if (!dead_) {
                summary.becameFatal = true;
                fallState_ = EnemyFallState::FallenOnBack;
                const float3 torsoSpot = bodyWorld.transformPoint({0.0f, 1.0f, -0.5f});
                spawnBloodPool(bloodPools, {torsoSpot.x, 0.018f, torsoSpot.z}, 0.48f, visualRng);
            }
            dead_ = true;
        } else if (lostLeftLeg && lostRightLeg) {
            // Both legs gone -> immediate fall onto back.
            fallState_ = EnemyFallState::FallenOnBack;
            crawling_ = true;
        } else if ((lostLeftLeg || lostRightLeg) && fallState_ == EnemyFallState::Standing) {
            // One leg blown off -> dramatic 0.55s one-leg hop & grab stump, then collapse onto back!
            fallState_ = EnemyFallState::HoppingGrabStump;
            hopTimer_ = 0.0f;
            hopSideSign_ = lostLeftLeg ? 1.0f : -1.0f;
            crawling_ = true;
        }

        // Update exposed FLESH / Bone damage materials per node on the living actor.
        for (const auto& [zoneId, zs] : anatomy_.zones) {
            const auto nodesIt = zoneToNodes_.find(zoneId);
            if (nodesIt == zoneToNodes_.end()) {
                continue;
            }
            int matIdx = -1;
            const auto defIt = profile.zones.find(zoneId);
            const bool hasArmorFirst = defIt != profile.zones.end() &&
                                       !defIt->second.layers.empty() &&
                                       defIt->second.layers[0].kind == AnatomyLayerKind::Armor;
            const uint8_t fleshStartIdx = hasArmorFirst ? 2u : 1u;
            if (zs.fractured) {
                matIdx = bundle_->boneMaterialIndex;
            } else if (zs.exposedLayerIndex >= fleshStartIdx) {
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

        for (const auto& stump : result.stumpCaps) {
            int anchorNode = -1;
            if (const auto zIt = zoneToAnchorNode_.find(stump.detachedZoneId); zIt != zoneToAnchorNode_.end()) {
                anchorNode = zIt->second;
            }
            float stumpRad = 0.064f;
            if (const auto nIt = zoneToName_.find(stump.detachedZoneId); nIt != zoneToName_.end()) {
                if (nIt->second == "head") stumpRad = 0.072f;
                else if (nIt->second.find("thigh") != std::string::npos) stumpRad = 0.088f;
                else if (nIt->second.find("hand") != std::string::npos) stumpRad = 0.044f;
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

        auto pushPiece = [&](SeveredLimbPiece&& p) {
            pieces.push_back(std::move(p));
            if (pieces.size() > maxPiecesBudget) {
                pieces.erase(pieces.begin());
            }
        };

        for (const auto& frag : result.severedFragments) {
            const float3 hitWorld = toWorldPt(frag.localOrigin);
            summary.mainImpactWorld = hitWorld;

            float3 rawVel = toWorldVec(frag.linearImpulse);
            const float rawSpeed = length(rawVel);
            const float maxSpeed = frag.isGib ? 7.4f : 5.2f;
            const float minSpeed = frag.isGib ? 2.2f : 1.5f;
            if (rawSpeed > maxSpeed) {
                rawVel = rawVel * (maxSpeed / rawSpeed);
            } else if (rawSpeed > 1e-4f && rawSpeed < minSpeed) {
                rawVel = rawVel * (minSpeed / rawSpeed);
            }
            rawVel.y = std::clamp(rawVel.y + (frag.isGib ? 1.8f : 1.1f), 0.7f, 4.4f);

            if (!frag.isGib) {
                summary.anyCleanSever = true;
                SeveredLimbPiece piece;
                piece.pieceKind = 0;
                piece.bundle = bundle_;
                piece.nodeMaterials = nodeMaterials_;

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
                pivotWorld.y = std::max(0.20f, pivotWorld.y);

                piece.pos = pivotWorld;
                piece.vel = rawVel;
                piece.angVel = {
                    (float(visualRng.below(2001)) - 1000.0f) * 0.0085f,
                    (float(visualRng.below(2001)) - 1000.0f) * 0.0065f,
                    (float(visualRng.below(2001)) - 1000.0f) * 0.0085f
                };
                piece.includeHair = includesHead && (bundle_->asset.hair != nullptr);
                piece.cutCapLocalPos = hitWorld - pivotWorld;
                piece.cutCapRadius = includesHead ? 0.068f : 0.056f;
                piece.restRadius = includesHead ? 0.125f : 0.085f;
                piece.hitRadius = includesHead ? 0.22f : 0.24f;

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
                    piece.hairLocalMatrix =
                        recenter * vivid::humanRigidMatrix(facePose_[static_cast<std::size_t>(bundle_->headNodeIndex)]);
                }

                pushPiece(std::move(piece));

                // Spawn 4 extra meat + bone-splinter chunks right from the tear seam for richer gore!
                spawnExtraMeatChunks(hitWorld, rawVel, 4, pieces, visualRng, maxPiecesBudget);
                spawnBloodBurst(hitWorld, normalize(rawVel), 26, particles, visualRng);
                spawnBloodPool(bloodPools, {hitWorld.x, 0.018f, hitWorld.z}, 0.38f, visualRng);
            } else {
                summary.anyGib = true;
                const bool isTorsoZone = frag.rootZoneId >= 1 && frag.rootZoneId <= 3;
                spawnExtraMeatChunks(hitWorld, rawVel, isTorsoZone ? 5 : 2, pieces, visualRng, maxPiecesBudget);
                spawnBloodBurst(hitWorld, normalize(rawVel), isTorsoZone ? 28 : 16, particles, visualRng);
                spawnBloodPool(bloodPools, {hitWorld.x, 0.018f, hitWorld.z}, isTorsoZone ? 0.52f : 0.42f, visualRng);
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
                               !summary.anyCleanSever && !summary.anyGib && !summary.armorShattered;
        return summary;
    }

    static void spawnExtraMeatChunks(render::float3 origin,
                                     render::float3 baseVel,
                                     int count,
                                     std::vector<SeveredLimbPiece>& pieces,
                                     Random& rng,
                                     std::size_t maxPiecesBudget = 260) {
        for (int i = 0; i < count; ++i) {
            SeveredLimbPiece chunk;
            chunk.pieceKind = 1; // Meat + protruding bone shard
            chunk.pos = origin + render::float3{
                (float(rng.below(241)) - 120.0f) * 0.001f,
                (float(rng.below(181)) - 60.0f) * 0.001f,
                (float(rng.below(241)) - 120.0f) * 0.001f
            };
            chunk.pos.y = std::max(0.14f, chunk.pos.y);
            chunk.vel = baseVel * (0.55f + float(rng.below(600)) * 0.001f) + render::float3{
                (float(rng.below(2001)) - 1000.0f) * 0.0024f,
                0.8f + float(rng.below(1800)) * 0.0012f,
                (float(rng.below(2001)) - 1000.0f) * 0.0024f
            };
            chunk.angVel = {
                (float(rng.below(2001)) - 1000.0f) * 0.013f,
                (float(rng.below(2001)) - 1000.0f) * 0.013f,
                (float(rng.below(2001)) - 1000.0f) * 0.013f
            };
            const float sx = 0.070f + float(rng.below(52)) * 0.001f;
            const float sy = 0.052f + float(rng.below(40)) * 0.001f;
            const float sz = 0.078f + float(rng.below(58)) * 0.001f;
            chunk.gibScale = {sx, sy, sz};
            chunk.restRadius = sy * 0.82f;
            chunk.hitRadius = std::max({sx, sy, sz}) * 1.35f;
            chunk.gibVariant = static_cast<int>(rng.below(3));
            pieces.push_back(std::move(chunk));
            if (pieces.size() > maxPiecesBudget) {
                pieces.erase(pieces.begin());
            }
        }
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

        if (fallState_ == EnemyFallState::HoppingGrabStump) {
            hopTimer_ += dt;
            // Stumble sideways slightly toward the blown-off leg, then collapse flat onto back!
            const render::float3 sideDir{std::cos(yawRad_), 0.0f, -std::sin(yawRad_)};
            worldPos_ += sideDir * (hopSideSign_ * 0.45f * dt);
            worldPos_ = slideOnYard(worldPos_, 0.45f);
            if (hopTimer_ >= 0.55f) {
                fallState_ = EnemyFallState::FallenOnBack;
                spawnBloodPool(bloodPools, {worldPos_.x, 0.018f, worldPos_.z}, 0.42f, visualRng);
            }
        } else if (fallState_ == EnemyFallState::FallenOnBack) {
            fallProgress_ = std::min(1.0f, fallProgress_ + dt * 4.2f);
        }

        movingRatio_ = 0.0f;
        // ONLY standing enemies rotate/walk; hopping or fallen-on-back enemies NEVER spin toward player!
        if (!dead_ && fallState_ == EnemyFallState::Standing) {
            if (behavior == EnemyBehaviorMode::StandTarget) {
                const render::float3 toPlayer = playerPos - worldPos_;
                const float dist = std::hypot(toPlayer.x, toPlayer.z);
                if (dist > 0.05f) {
                    yawRad_ = std::atan2(toPlayer.x, toPlayer.z);
                }
            } else if (behavior == EnemyBehaviorMode::PatrolYard && staggerTimer_ <= 0.0f) {
                const float speedFactor = static_cast<float>(lastLocomotionMilli_) / 1000.0f;
                const float moveSpeed = 0.95f * std::max(0.25f, speedFactor);
                patrolPhase_ += dt * 0.65f;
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
                    walkTime_ += dt * std::max(0.4f, speedFactor);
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
                    const float moveSpeed = 1.15f * std::max(0.25f, speedFactor);
                    worldPos_.x += (toPlayer.x / dist) * moveSpeed * dt;
                    worldPos_.z += (toPlayer.z / dist) * moveSpeed * dt;
                    worldPos_ = slideOnYard(worldPos_, 0.45f);
                    walkTime_ += dt * std::max(0.45f, speedFactor);
                    movingRatio_ = 1.0f;
                }
            }
        }

        // Slow blood seepage while alive on the floor with an open leg stump.
        if (!dead_ && fallState_ == EnemyFallState::FallenOnBack) {
            bleedDripTimer_ += dt;
            if (bleedDripTimer_ >= 1.6f) {
                bleedDripTimer_ = 0.0f;
                const render::float3 hipW = worldPointFromBodyLocal({0.0f, 0.85f, 0.0f});
                spawnBloodPool(bloodPools, {hipW.x, 0.018f, hipW.z}, 0.34f, visualRng);
            }
        }

        evaluateLivePose(dt);
    }

    void draw(render::Renderer3D& renderer,
              const lib::mechanics::AnatomyProfileDef& profile,
              const EnemyOverlayMeshes& overlays) {
        using namespace render;
        if (!bundle_ || !bundle_->asset.head || isObliterated()) {
            return;
        }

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

        if (bundle_->asset.hair && !headDetached &&
            bundle_->headNodeIndex >= 0 &&
            static_cast<std::size_t>(bundle_->headNodeIndex) < facePose_.size()) {
            ModelDraw hairDraw;
            hairDraw.model = bundle_->asset.hair.get();
            hairDraw.world = worldTransform *
                             vivid::humanRigidMatrix(facePose_[static_cast<std::size_t>(bundle_->headNodeIndex)]);
            renderer.drawModel(hairDraw);
        }

        const mat4 bodyFrame = bodyFrameMatrix();

        // 1) FLESH destructible tactical chest armor vest (makes FLESH immediately distinct from SoF!).
        if (overlays.armorVest && hasIntactChestArmor(profile)) {
            const mat4 vestXf = bodyFrame * mat4::translate({0.0f, 1.33f, 0.0f});
            renderer.drawMesh(*overlays.armorVest, vestXf, {1.0f, 1.0f, 1.0f, 1.0f}, 0, 0.48f, 0.0f);
        }

        // 2) Exposed bloody ribs on chest when FLESH armor & flesh are stripped or torso fractured!
        if (overlays.exposedRibs) {
            const auto stChest = anatomy_.zones.find(3);
            if (stChest != anatomy_.zones.end() && stChest->second.isAlive()) {
                const bool chestExposed = stChest->second.fractured ||
                                          (!hasIntactChestArmor(profile) && stChest->second.exposedLayerIndex >= 2);
                if (chestExposed) {
                    const mat4 ribXf = bodyFrame * mat4::translate({0.0f, 1.35f, 0.095f});
                    renderer.drawMesh(*overlays.exposedRibs, ribXf, {1.0f, 1.0f, 1.0f, 1.0f}, 0, 0.35f, 0.0f);
                }
            }
        }

        // 3) Protruding open-fracture white bone shards on living fractured limbs!
        if (overlays.stumpFlesh && overlays.stumpBone) {
            for (const auto& [zoneId, zs] : anatomy_.zones) {
                if (!zs.isAlive() || !zs.fractured || zoneId <= 3) {
                    continue;
                }
                const auto defIt = profile.zones.find(zoneId);
                if (defIt == profile.zones.end() || !defIt->second.hasLocalShape) {
                    continue;
                }
                const auto& sh = defIt->second.localShape;
                const float3 midLocal = (sh.kind == lib::mechanics::ShapeKind::Capsule)
                    ? float3{float((sh.a.x + sh.b.x).toDouble()) * 0.5f,
                             float((sh.a.y + sh.b.y).toDouble()) * 0.5f,
                             float((sh.a.z + sh.b.z).toDouble()) * 0.5f}
                    : float3{float(sh.a.x.toDouble()), float(sh.a.y.toDouble()), float(sh.a.z.toDouble())};
                const float3 wPos = bodyFrame.transformPoint(midLocal + float3{0.0f, 0.0f, 0.06f});
                const mat4 woundXf = mat4::translate(wPos) * mat4::scale({0.055f, 0.055f, 0.055f});
                renderer.drawMesh(*overlays.stumpFlesh, woundXf, {0.42f, 0.015f, 0.015f, 1.0f}, 0, 0.2f, 0.0f);
                const mat4 shardXf = mat4::translate(wPos) *
                                     mat4::rotateY(yawRad_) *
                                     mat4::rotateX(0.95f) *
                                     mat4::scale({0.024f, 0.12f, 0.024f});
                renderer.drawMesh(*overlays.stumpBone, shardXf, {0.92f, 0.87f, 0.76f, 1.0f}, 0, 0.45f, 0.0f);
            }

            // 4) Bloody stump + prominent protruding bone at every severed joint!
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
                                     mat4::scale({stump.radius, stump.radius * 0.90f, stump.radius});
                renderer.drawMesh(*overlays.stumpFlesh, fleshXf, {0.44f, 0.018f, 0.018f, 1.0f}, 0, 0.22f, 0.0f);

                const mat4 boneXf = mat4::translate(stumpWorldPos) *
                                    mat4::rotateY(yawRad_) *
                                    mat4::rotateX(fallState_ == EnemyFallState::FallenOnBack ? -1.45f : 0.0f) *
                                    mat4::scale({stump.radius * 0.34f, stump.radius * 1.45f, stump.radius * 0.34f});
                renderer.drawMesh(*overlays.stumpBone, boneXf, {0.92f, 0.87f, 0.76f, 1.0f}, 0, 0.45f, 0.0f);
            }
        }
    }

    void drawHitboxes(render::Renderer3D& renderer,
                      const lib::mechanics::AnatomyProfileDef& profile) const {
        using namespace render;
        using namespace lib::mechanics;
        if (isObliterated()) {
            return;
        }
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
        bp.pos.y = 0.016f + float(pools.size() % 9) * 0.0004f;
        bp.currentRadius = 0.09f;
        bp.targetRadius = std::clamp(targetRadius * (0.78f + float(rng.below(380)) * 0.001f), 0.18f, 0.56f);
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
            p.size = 0.012f + float(rng.below(16)) * 0.001f;
            p.maxAge = 0.40f + float(rng.below(38)) * 0.01f;
            particles.push_back(p);
            if (particles.size() > 520) {
                particles.erase(particles.begin());
            }
        }
    }

    lib::mechanics::AnatomyBodyState& anatomyState() noexcept { return anatomy_; }
    const lib::mechanics::AnatomyBodyState& anatomyState() const noexcept { return anatomy_; }
    bool isDead() const noexcept { return dead_; }
    bool isObliterated() const noexcept {
        if (anatomy_.zones.empty()) {
            return false;
        }
        for (const auto& [zid, zs] : anatomy_.zones) {
            (void)zid;
            if (zs.isAlive()) {
                return false;
            }
        }
        return true;
    }
    bool isCrawling() const noexcept { return crawling_; }
    bool isFallen() const noexcept { return fallState_ != EnemyFallState::Standing; }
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
        using namespace render;
        if (!bundle_ || !bundle_->asset.head) {
            return;
        }
        const auto& model = *bundle_->asset.head;
        bindPose(model, pose_);

        if (!dead_ && fallState_ == EnemyFallState::Standing) {
            if (idleClip_.duration > 0.0f) {
                sampleClip(idleClip_, std::fmod(animTime_, idleClip_.duration), pose_);
            }
            if (movingRatio_ > 0.05f && walkClip_.duration > 0.0f) {
                sampleClip(walkClip_, std::fmod(walkTime_, walkClip_.duration), pose_, movingRatio_);
            }
        } else if (!dead_ && (fallState_ == EnemyFallState::HoppingGrabStump ||
                              fallState_ == EnemyFallState::FallenOnBack)) {
            // Procedural pain/grab pose: intact arms reach down & inward toward the severed leg stump!
            const float twitch = 0.08f * std::sin(animTime_ * 7.5f);
            if (nodeUpperArmL_ >= 0 && static_cast<std::size_t>(nodeUpperArmL_) < pose_.size()) {
                pose_[static_cast<std::size_t>(nodeUpperArmL_)].r =
                    quat::axisAngle({1, 0, 0}, -0.55f + twitch) * quat::axisAngle({0, 0, 1}, -0.35f);
            }
            if (nodeLowerArmL_ >= 0 && static_cast<std::size_t>(nodeLowerArmL_) < pose_.size()) {
                pose_[static_cast<std::size_t>(nodeLowerArmL_)].r =
                    quat::axisAngle({1, 0, 0}, -0.65f);
            }
            if (nodeUpperArmR_ >= 0 && static_cast<std::size_t>(nodeUpperArmR_) < pose_.size()) {
                pose_[static_cast<std::size_t>(nodeUpperArmR_)].r =
                    quat::axisAngle({1, 0, 0}, -0.55f - twitch) * quat::axisAngle({0, 0, 1}, 0.35f);
            }
            if (nodeLowerArmR_ >= 0 && static_cast<std::size_t>(nodeLowerArmR_) < pose_.size()) {
                pose_[static_cast<std::size_t>(nodeLowerArmR_)].r =
                    quat::axisAngle({1, 0, 0}, -0.65f);
            }
        } else if (dead_) {
            // Limp arms splayed naturally outward on the floor when dead.
            if (nodeUpperArmL_ >= 0 && static_cast<std::size_t>(nodeUpperArmL_) < pose_.size()) {
                pose_[static_cast<std::size_t>(nodeUpperArmL_)].r = quat::axisAngle({0, 0, 1}, 0.42f);
            }
            if (nodeUpperArmR_ >= 0 && static_cast<std::size_t>(nodeUpperArmR_) < pose_.size()) {
                pose_[static_cast<std::size_t>(nodeUpperArmR_)].r = quat::axisAngle({0, 0, 1}, -0.42f);
            }
        }

        worldMatrices(model, pose_, nodeWorld_);

        (void)vivid::humanIdleFace(face_, animTime_, idleFaceCfg_);
        if ((painTimer_ > 0.0f || fallState_ != EnemyFallState::Standing) && !dead_) {
            const float k = fallState_ == EnemyFallState::HoppingGrabStump
                ? 1.0f
                : std::clamp(std::max(painTimer_ / 0.85f, 0.45f), 0.0f, 1.0f);
            face_.setEmotion(vivid::Emotion::Surprise, 0.85f * k);
            face_.set(vivid::Layer::Tracking, vivid::Channel::JawOpen, 0.72f * k);
        } else if (dead_) {
            face_.set(vivid::Layer::Tracking, vivid::Channel::EyeBlinkLeft, 1.0f);
            face_.set(vivid::Layer::Tracking, vivid::Channel::EyeBlinkRight, 1.0f);
            face_.set(vivid::Layer::Tracking, vivid::Channel::JawOpen, 0.16f);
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

    int nodeUpperArmL_ = -1;
    int nodeLowerArmL_ = -1;
    int nodeUpperArmR_ = -1;
    int nodeLowerArmR_ = -1;
    int nodeChest_ = -1;
    int nodePelvis_ = -1;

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
    EnemyFallState fallState_ = EnemyFallState::Standing;
    float hopTimer_ = 0.0f;
    float hopSideSign_ = 1.0f;
    float fallProgress_ = 0.0f;
    float staggerTimer_ = 0.0f;
    float painTimer_ = 0.0f;
    float bleedDripTimer_ = 0.0f;
    bool hadChestArmor_ = false;
    bool crawling_ = false;
    bool dead_ = false;
    bool disarmed_ = false;
    int32_t lastLocomotionMilli_ = 1000;
    int32_t lastGripLMilli_ = 1000;
    int32_t lastGripRMilli_ = 1000;
};

} // namespace aiverse::demo::anatomy_fps
