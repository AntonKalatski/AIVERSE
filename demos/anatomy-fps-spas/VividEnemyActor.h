#pragma once
// Native 3D enemy presentation wrapping AIVERSE's canonical VIVID human figure
// (vivid::generateHumanFigure + MotionWeave walk clip) driven by AIVERSE::lib_anatomy_damage.
// Hides detached VIVID joint subtrees, applies FLESH layer damage materials, renders
// bloody stump caps, and spawns flying 3D severed limb/gib fragments & blood particles.

#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include "engine/character/vivid/HumanPreview.h"
#include "engine/character/vivid/HumanWalkPreview.h"
#include "engine/render/Animation.h"
#include "engine/render/Renderer3D.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct FlyingFragment {
    render::float3 pos{};
    render::float3 vel{};
    render::float3 rot{};
    render::float3 angVel{};
    render::float3 scale{0.12f, 0.24f, 0.12f};
    bool isGib = false;
    bool isHead = false;
    float age = 0.0f;
};

struct BloodParticle {
    render::float3 pos{};
    render::float3 vel{};
    float size = 0.045f;
    float age = 0.0f;
    float maxAge = 0.75f;
};

struct ActiveStump {
    int64_t parentZoneId = 0;
    int64_t detachedZoneId = 0;
    render::float3 localOffset{};
};

class VividEnemyActor final {
public:
    bool init(gfx::Device& device,
              const lib::mechanics::AnatomyProfileDef& profile,
              const vivid::HumanDNA& dna,
              const vivid::HumanFigureOutfit& outfit,
              render::float3 startPos,
              float startYawRad,
              uint64_t seed) {
        using namespace render;
        asset_ = vivid::generateHumanFigure(
            dna, vivid::GroomQuality::Low, vivid::HumanMaterialQuality::Medium, outfit);
        if (!asset_.head || !uploadModel(device, *asset_.head)) {
            shutdown(device);
            return false;
        }
        if (asset_.hair && !uploadModel(device, *asset_.hair)) {
            render::releaseModel(device, *asset_.hair);
            asset_.hair.reset();
        }

        const float modelH = std::max(0.1f, asset_.head->boundsMax.y - asset_.head->boundsMin.y);
        modelScale_ = 1.78f / modelH;
        modelFloorOffsetY_ = -asset_.head->boundsMin.y * modelScale_;

        WalkCycleSettings walkCfg;
        walkCfg.duration = 1.15f;
        walkClip_ = vivid::humanWalkPreviewClip(*asset_.head, walkCfg);
        bindPose(*asset_.head, pose_);

        // Prepare instance material palette: original materials + Flesh Exposed + Bone/Trauma.
        instanceMaterials_ = asset_.head->materials;
        fleshMaterialIndex_ = static_cast<int>(instanceMaterials_.size());
        Material fleshMat;
        fleshMat.name = "anatomy.flesh_exposed";
        fleshMat.baseColor = {0.58f, 0.04f, 0.04f, 1.0f};
        fleshMat.roughness = 0.35f;
        fleshMat.metallic = 0.0f;
        instanceMaterials_.push_back(fleshMat);

        boneMaterialIndex_ = static_cast<int>(instanceMaterials_.size());
        Material boneMat;
        boneMat.name = "anatomy.bone_exposed";
        boneMat.baseColor = {0.82f, 0.72f, 0.58f, 1.0f};
        boneMat.roughness = 0.55f;
        boneMat.metallic = 0.0f;
        instanceMaterials_.push_back(boneMat);

        nodeMaterials_.assign(asset_.head->nodes.size(), -1);
        buildNodeZoneMapping(profile);

        worldPos_ = startPos;
        yawRad_ = startYawRad;
        resetAnatomy(profile, seed);
        return true;
    }

    void shutdown(gfx::Device& device) {
        if (asset_.head) {
            render::releaseModel(device, *asset_.head);
        }
        if (asset_.hair) {
            render::releaseModel(device, *asset_.hair);
        }
        asset_ = {};
    }

    void resetForNewWave(const lib::mechanics::AnatomyProfileDef& profile,
                         render::float3 startPos,
                         float startYawRad,
                         uint64_t seed) {
        worldPos_ = startPos;
        yawRad_ = startYawRad;
        resetAnatomy(profile, seed);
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
        walkTime_ = float(seed % 100) * 0.03f;
        lastLocomotionMilli_ = 1000;
        lastGripLMilli_ = 1000;
        lastGripRMilli_ = 1000;
        std::fill(nodeMaterials_.begin(), nodeMaterials_.end(), -1);
    }

    float poseOffsetY() const noexcept {
        return crawling_ ? -0.42f : (dead_ ? -0.82f : 0.0f);
    }

    lib::mechanics::CombatPose combatPose() const noexcept {
        // CombatPose yaw is in turns around +Y; yaw 0 faces +Z.
        const Fixed yawTurns = Fixed::fromRatio(
            static_cast<int64_t>(std::round((yawRad_ / 6.28318530718f) * 10000.0f)), 10000);
        const float yShift = poseOffsetY();
        return {
            {Fixed::fromRatio(static_cast<int64_t>(worldPos_.x * 1000.0f), 1000),
             Fixed::fromRatio(static_cast<int64_t>((worldPos_.y + yShift) * 1000.0f), 1000),
             Fixed::fromRatio(static_cast<int64_t>(worldPos_.z * 1000.0f), 1000)},
            yawTurns
        };
    }

    void applyAnatomyOutcome(const lib::mechanics::AnatomyProfileDef& profile,
                             const lib::mechanics::AnatomyStepResult& result,
                             std::vector<FlyingFragment>& fragments,
                             std::vector<BloodParticle>& particles,
                             Random& visualRng) {
        using namespace lib::mechanics;
        using namespace render;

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
            staggerTimer_ = 0.35f;
        }
        if (result.fatal || anatomy_.dead) {
            dead_ = true;
        }

        // Update exposed FLESH / Bone damage materials per node.
        for (const auto& [zoneId, zs] : anatomy_.zones) {
            const auto nodesIt = zoneToNodes_.find(zoneId);
            if (nodesIt == zoneToNodes_.end()) {
                continue;
            }
            int matIdx = -1;
            if (zs.fractured) {
                matIdx = boneMaterialIndex_;
            } else if (zs.exposedLayerIndex > 0) {
                matIdx = fleshMaterialIndex_;
            }
            for (int nodeIdx : nodesIt->second) {
                if (nodeIdx >= 0 && static_cast<std::size_t>(nodeIdx) < nodeMaterials_.size()) {
                    nodeMaterials_[static_cast<std::size_t>(nodeIdx)] = matIdx;
                }
            }
        }

        const mat4 enemyRot = mat4::rotateY(yawRad_);
        const render::float3 shiftedOrigin{worldPos_.x, worldPos_.y + poseOffsetY(), worldPos_.z};
        const auto toWorldPt = [&](Vec3 localPt) -> float3 {
            const float3 lp{float(localPt.x.toDouble()), float(localPt.y.toDouble()),
                            float(localPt.z.toDouble())};
            return shiftedOrigin + enemyRot.transformDir(lp);
        };
        const auto toWorldVec = [&](Vec3 localVec) -> float3 {
            const float3 lv{float(localVec.x.toDouble()), float(localVec.y.toDouble()),
                            float(localVec.z.toDouble())};
            return enemyRot.transformDir(lv);
        };

        for (const auto& stump : result.stumpCaps) {
            stumps_.push_back({
                stump.parentZoneId,
                stump.detachedZoneId,
                {float(stump.localPoint.x.toDouble()),
                 float(stump.localPoint.y.toDouble()),
                 float(stump.localPoint.z.toDouble())}
            });
        }

        for (const auto& frag : result.severedFragments) {
            FlyingFragment ff;
            ff.pos = toWorldPt(frag.localOrigin);
            ff.pos.y = std::max(0.18f, ff.pos.y);
            ff.vel = toWorldVec(frag.linearImpulse);
            ff.angVel = toWorldVec(frag.angularImpulse);
            ff.isGib = frag.isGib;
            const auto zIt = profile.zones.find(frag.rootZoneId);
            const std::string zName = zIt != profile.zones.end() ? zIt->second.name : "";
            ff.isHead = (zName == "head");
            if (frag.isGib) {
                ff.scale = {0.065f, 0.065f, 0.065f};
            } else if (ff.isHead) {
                ff.scale = {0.13f, 0.16f, 0.14f};
            } else if (zName.find("thigh") != std::string::npos ||
                       zName.find("calf") != std::string::npos) {
                ff.scale = {0.095f, 0.36f, 0.095f};
            } else {
                ff.scale = {0.072f, 0.28f, 0.072f};
            }
            fragments.push_back(ff);
            if (fragments.size() > 96) {
                fragments.erase(fragments.begin());
            }

            // Extra blood burst on dismemberment / gibbing.
            spawnBloodBurst(ff.pos, normalize(ff.vel), frag.isGib ? 14 : 20, particles, visualRng);
        }

        for (const auto& cue : result.surfaceCues) {
            const float3 hitWorld = toWorldPt(cue.localPoint);
            const float3 hitNorm = toWorldVec(cue.normal);
            spawnBloodBurst(hitWorld, hitNorm, 6, particles, visualRng);
        }
    }

    void update(float dt, const render::float3& playerPos) {
        staggerTimer_ = std::max(0.0f, staggerTimer_ - dt);

        if (dead_ || crawling_) {
            const float targetFall = dead_ ? 1.0f : 0.72f;
            fallProgress_ = std::min(targetFall, fallProgress_ + dt * 3.8f);
        }

        // Face player slowly and advance when alive & able to walk.
        if (!dead_) {
            const render::float3 toPlayer = playerPos - worldPos_;
            const float dist = std::hypot(toPlayer.x, toPlayer.z);
            if (dist > 0.01f) {
                yawRad_ = std::atan2(toPlayer.x, toPlayer.z);
            }
            if (dist > 2.3f && staggerTimer_ <= 0.0f) {
                const float speedFactor = static_cast<float>(lastLocomotionMilli_) / 1000.0f;
                const float moveSpeed = crawling_ ? 0.28f : (0.75f * std::max(0.25f, speedFactor));
                worldPos_.x += (toPlayer.x / dist) * moveSpeed * dt;
                worldPos_.z += (toPlayer.z / dist) * moveSpeed * dt;
                walkTime_ += dt * (crawling_ ? 0.45f : std::max(0.35f, speedFactor));
            }
        }
    }

    void draw(render::Renderer3D& renderer,
              const render::Mesh& stumpMesh) {
        using namespace render;
        if (!asset_.head) {
            return;
        }

        bindPose(*asset_.head, pose_);
        if (!dead_ && walkClip_.duration > 0.0f) {
            sampleClip(walkClip_, std::fmod(walkTime_, walkClip_.duration), pose_);
        }
        worldMatrices(*asset_.head, pose_, nodeWorld_);

        // Hide detached / gibbed VIVID joints and their attached body parts.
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
                if (nodeIdx >= 0 && static_cast<std::size_t>(nodeIdx) < nodeWorld_.size()) {
                    nodeWorld_[static_cast<std::size_t>(nodeIdx)] = mat4::scale({0, 0, 0});
                }
            }
        }

        const float fallAngle = fallProgress_ * 1.48f; // ~85 deg collapse
        const float dropY = fallProgress_ * 0.16f;
        const float staggerPitch = staggerTimer_ > 0.0f ? -staggerTimer_ * 0.65f : 0.0f;

        const mat4 worldTransform =
            mat4::translate({worldPos_.x, worldPos_.y + dropY, worldPos_.z}) *
            mat4::rotateY(yawRad_) *
            mat4::rotateX(fallAngle + staggerPitch) *
            mat4::translate({0.0f, modelFloorOffsetY_, 0.0f}) *
            mat4::scale({modelScale_, modelScale_, modelScale_});

        ModelDraw bodyDraw;
        bodyDraw.model = asset_.head.get();
        bodyDraw.world = worldTransform;
        bodyDraw.nodeWorld = &nodeWorld_;
        bodyDraw.materials = &instanceMaterials_;
        bodyDraw.nodeMaterial = &nodeMaterials_;
        renderer.drawModel(bodyDraw);

        if (asset_.hair && !headDetached) {
            ModelDraw hairDraw;
            hairDraw.model = asset_.hair.get();
            hairDraw.world = worldTransform;
            renderer.drawModel(hairDraw);
        }

        // Render dark-red stump caps on parent joints where limbs were torn off.
        const mat4 stumpBasis =
            mat4::translate({worldPos_.x, worldPos_.y + dropY, worldPos_.z}) *
            mat4::rotateY(yawRad_) *
            mat4::rotateX(fallAngle + staggerPitch);
        for (const auto& stump : stumps_) {
            const auto parentIt = anatomy_.zones.find(stump.parentZoneId);
            if (parentIt == anatomy_.zones.end() || !parentIt->second.isAlive()) {
                continue;
            }
            const mat4 capXf = stumpBasis * mat4::translate(stump.localOffset) *
                               mat4::scale({0.075f, 0.075f, 0.075f});
            renderer.drawMesh(stumpMesh, capXf, {0.42f, 0.02f, 0.02f, 1.0f}, 0, 0.2f, 0.0f);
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

private:
    void buildNodeZoneMapping(const lib::mechanics::AnatomyProfileDef& profile) {
        zoneToNodes_.clear();
        zoneToName_.clear();
        if (!asset_.head) {
            return;
        }
        const auto& nodes = asset_.head->nodes;

        // Map semantic joint names and VIVID figure part names to zone IDs.
        std::map<std::string, int64_t> nameToZone;
        for (const auto& [zoneId, def] : profile.zones) {
            zoneToName_[zoneId] = def.name;
            if (!def.name.empty()) {
                nameToZone[def.name] = zoneId;
            }
        }

        auto matchZoneForNode = [&](const std::string& nodeName) -> int64_t {
            if (const auto it = nameToZone.find(nodeName); it != nameToZone.end()) {
                return it->second;
            }
            // Match VIVID HumanPreview.cpp part names to their semantic zone.
            auto findZone = [&](const char* semantic) -> int64_t {
                const auto it = nameToZone.find(semantic);
                return it == nameToZone.end() ? 0 : it->second;
            };
            if (nodeName == "head" || nodeName == "jaw" || nodeName == "nose" ||
                nodeName == "neck" || nodeName == "teeth" || nodeName == "tongue" ||
                nodeName.find("cheek") != std::string::npos ||
                nodeName.find("ear") != std::string::npos ||
                nodeName.find("Lip") != std::string::npos ||
                nodeName.find("eye") != std::string::npos ||
                nodeName.find("Eye") != std::string::npos ||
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
            int64_t zoneId = matchZoneForNode(nodes[i].name);
            // Fall back to walking parent joint names if this node is a child mesh.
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

    static void spawnBloodBurst(render::float3 origin,
                                render::float3 dir,
                                int count,
                                std::vector<BloodParticle>& particles,
                                Random& rng) {
        for (int i = 0; i < count; ++i) {
            const float jx = (float(rng.below(2001)) - 1000.0f) * 0.0022f;
            const float jy = (float(rng.below(1501)) + 200.0f) * 0.0024f;
            const float jz = (float(rng.below(2001)) - 1000.0f) * 0.0022f;
            BloodParticle p;
            p.pos = origin;
            p.vel = dir * 2.8f + render::float3{jx, jy, jz};
            p.size = 0.025f + float(rng.below(40)) * 0.001f;
            p.maxAge = 0.45f + float(rng.below(50)) * 0.01f;
            particles.push_back(p);
            if (particles.size() > 420) {
                particles.erase(particles.begin());
            }
        }
    }

    vivid::HumanPreviewAsset asset_;
    render::AnimClip walkClip_;
    render::Pose pose_;
    std::vector<render::mat4> nodeWorld_;
    std::vector<render::Material> instanceMaterials_;
    std::vector<int> nodeMaterials_;
    int fleshMaterialIndex_ = -1;
    int boneMaterialIndex_ = -1;

    std::map<int64_t, std::vector<int>> zoneToNodes_;
    std::map<int64_t, std::string> zoneToName_;
    lib::mechanics::AnatomyBodyState anatomy_;
    std::vector<ActiveStump> stumps_;

    render::float3 worldPos_{};
    float yawRad_ = 0.0f;
    float modelScale_ = 1.0f;
    float modelFloorOffsetY_ = 0.0f;
    float walkTime_ = 0.0f;
    float fallProgress_ = 0.0f;
    float staggerTimer_ = 0.0f;
    bool crawling_ = false;
    bool dead_ = false;
    bool disarmed_ = false;
    int32_t lastLocomotionMilli_ = 1000;
    int32_t lastGripLMilli_ = 1000;
    int32_t lastGripRMilli_ = 1000;
};

} // namespace aiverse::demo::anatomy_fps
