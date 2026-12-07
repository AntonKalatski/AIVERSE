// Interactive 3D FPS demo showcasing AIVERSE::lib_anatomy_damage with a SPAS-12 shotgun
// in a Soldier-of-Fortune style industrial tactical yard against native VIVID 3D digital humans.
// Modular demo subsystems:
//   - EmbeddedAnatomyPresets.h : verbatim JSON fallback matching humanoid_sof/flesh.json
//   - SofArenaLevel.h / SofArenaBuilder.h / SofArenaTextures.h : yard, buildings, trees, sky
//   - VividEnemyActor.h / VividActorLoader.h / VividEnemyPose.h / VividGoreSpawner.h : enemies & gore
//   - SpasBallistics.h / SpasDemoHud.h / SpasDemoPaths.h : weapons, grenades, HUD, paths

#include "EmbeddedAnatomyPresets.h"
#include "GoreAssetBuilder.h"
#include "SofArenaLevel.h"
#include "SpasAudioSystem.h"
#include "SpasBallistics.h"
#include "SpasDemoHud.h"
#include "SpasDemoPaths.h"
#include "SpasInputController.h"
#include "SpasWeaponView.h"
#include "VividEnemyActor.h"
#include "engine/platform/Platform.h"
#include "engine/render/ImGuiLayer.h"
#include "engine/render/Prisma.h"
#include "engine/render/Renderer3D.h"
#include "imgui.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

using namespace aiverse;
using namespace aiverse::lib::mechanics;
using namespace aiverse::demo::anatomy_fps;

namespace {

class SpasAnatomyDemoApp final {
public:
    bool smokeMode = false;
    std::string presetsDir;
    std::string stylesDir;
    std::string uiFontPath;
    std::string vividActorsDir;
    std::string customActorFile;
    std::string mocapDir;
    std::string weaponModelPath;
    EnemyBehaviorMode initialBehavior = EnemyBehaviorMode::StandTarget;

    bool initOk() const noexcept { return initOk_; }
    const std::string& lastInitError() const noexcept { return initError_; }

    bool init(gfx::Device& device) {
        device_ = &device;
        try {
            if (!renderer_.init(device)) {
                initError_ = "Failed to initialize Renderer3D on this GPU device.";
                std::cerr << initError_ << "\n";
                return false;
            }
            renderer_.setMaterialQuality(render::MaterialQuality::High);
            renderer_.setShadowQuality(render::ShadowQuality::High);

            prismaReady_ = prisma_.init(device);
            if (prismaReady_) {
                render::PrismaSettings ps;
                ps.enabled = true;
                ps.hdr = render::HdrMode::On;
                prisma_.setQuality(render::PrismaQuality::High);
                prisma_.setSettings(ps);
                prisma_.setEnabled(true);
            }

            uiReady_ = ui_.init(device, uiFontPath.empty() ? nullptr : uiFontPath.c_str(), 15.0f);
            loadProfilesWithFallback();

            level_.init(device, stylesDir);
            mocapLib_.loadFromDir(mocapDir);
            goreAssets_.init(device);
            buildGoreAndFxMeshes(device);
            weapon_.init(device, weaponModelPath);
            (void)audio_.init(smokeMode);
            enemyBehavior_ = initialBehavior;

            spawnOneEnemy(device, true);
            initOk_ = true;
            return true;
        } catch (const std::exception& ex) {
            initError_ = std::string("Demo init exception: ") + ex.what();
            std::cerr << "[anatomy-fps-spas] " << initError_ << "\n";
            return false;
        }
    }

    void setGameplayMode(bool active) {
        if (input_.gameplayActive() == active) {
            return;
        }
        input_.setGameplayActive(active);
        if (uiReady_) {
            for (int btn = 0; btn < 3; ++btn) {
                platform::Event up{};
                up.type = platform::EventType::MouseUp;
                up.button = btn;
                up.x = -10000.0f;
                up.y = -10000.0f;
                (void)ui_.handleEvent(up);
            }
            if (active) {
                platform::Event away{};
                away.type = platform::EventType::MouseMove;
                away.x = -10000.0f;
                away.y = -10000.0f;
                (void)ui_.handleEvent(away);
            }
        }
    }

    void onEvent(const platform::Event& event) {
        const bool uiActive = uiReady_ && !input_.gameplayActive();
        const bool isPointerEv =
            event.type == platform::EventType::MouseMove ||
            event.type == platform::EventType::MouseDown ||
            event.type == platform::EventType::MouseUp ||
            event.type == platform::EventType::MouseWheel;

        if (uiReady_ && !uiActive && event.type == platform::EventType::MouseUp) {
            (void)ui_.handleEvent(event);
        }
        const bool uiHandled = uiActive && ui_.handleEvent(event);
        const bool insideMenu =
            uiActive && isPointerEv &&
            (anyPopupOpen_ ||
             (menuRectValid_ &&
              event.x >= menuRectMin_.x - 4.0f && event.x <= menuRectMax_.x + 4.0f &&
              event.y >= menuRectMin_.y - 4.0f && event.y <= menuRectMax_.y + 4.0f));
        const bool capturePointer = uiHandled || insideMenu || (uiActive && ui_.wantsMouse());
        const bool captureKeyboard = uiHandled || (uiActive && ui_.wantsKeyboard());
        input_.onPlatformEvent(event, capturePointer, captureKeyboard);
    }

    void frame(gfx::Device& device, double dtSec) {
        const float rawDt = std::clamp(static_cast<float>(dtSec), 0.001f, 0.05f);
        const float simDt = rawDt * (slowMo_ ? 0.25f : 1.0f);
        elapsedSec_ += static_cast<double>(simDt);
        ++frameIndex_;

        if (smokeMode) {
            runSmokeSequence(device);
            if (smokeDone_) {
                return;
            }
        }

        const SpasInputFrame controls = input_.sample(rawDt);
        if (controls.togglePause) {
            setGameplayMode(!input_.gameplayActive());
        } else if (controls.engageViewport && !smokeMode) {
            setGameplayMode(true);
        }

        if (controls.toggleProfile) toggleAnatomyProfile(device);
        if (controls.spawnEnemy) spawnOneEnemy(device, false);
        if (controls.resetScene) resetToSingleEnemy(device);
        if (controls.clearGore) clearPiecesAndBlood();
        if (controls.toggleSlowMo) {
            slowMo_ = !slowMo_;
            lastHitSummary_ = slowMo_ ? "Slow-Motion enabled (0.25x)" : "Normal speed (1.0x)";
        }
        if (controls.toggleHitboxes) showHitboxes_ = !showHitboxes_;
        if (controls.reload && weapon_.startReload()) audio_.play2D("reload_shell", 0.9f);
        if (controls.throwGrenade) throwGrenade();

        updateCameraAndMovement(rawDt, controls);
        const WeaponAudioCues wCues = weapon_.update(simDt, walkSpeedRatio_);
        if (wCues.playPumpRack) audio_.play2D("pump_rack", 0.85f);
        if (wCues.playReloadShell) audio_.play2D("reload_shell", 0.78f);

        if (controls.fireBuckshot) {
            if (weapon_.tryFire(false, infiniteAmmo_)) fireShotgun(false);
            else if (!weapon_.reloading() && weapon_.shells() == 0) audio_.play2D("dry_fire", 0.9f);
        } else if (controls.fireSlug) {
            if (weapon_.tryFire(true, infiniteAmmo_)) fireShotgun(true);
            else if (!weapon_.reloading() && weapon_.shells() == 0) audio_.play2D("dry_fire", 0.9f);
        }

        auto slideFn = [&](render::float3 p, float rad) {
            return level_.clampAndSlideXZ(p, rad);
        };
        for (auto& enemy : enemies_) {
            enemy->update(simDt, playerPos_, enemyBehavior_, slideFn, bloodPools_, shotRng_);
        }

        SpasBallisticsWorld world = makeBallisticsWorld();
        SpasBallistics::updateGrenades(world, simDt);
        SpasBallistics::updatePiecesAndParticles(world, simDt);

        const render::float3 eyePos{playerPos_.x, playerPos_.y + 1.62f, playerPos_.z};
        const render::quat camRot = cameraRotation();
        audio_.update(rawDt, eyePos, camRot.rotate({0, 0, -1}), camRot.rotate({0, 1, 0}));

        renderScene(device, rawDt);
    }

    void shutdown() {
        input_.setGameplayActive(false);
        audio_.shutdown();
        if (!device_) {
            return;
        }
        (void)device_->waitForResourceIdle();
        enemies_.clear();
        pieces_.clear();
        bundleCache_.clear();
        for (auto& bundle : bundleRegistry_) {
            if (bundle) {
                bundle->releaseGpu(*device_);
            }
        }
        bundleRegistry_.clear();

        level_.shutdown(*device_);
        weapon_.shutdown(*device_);
        goreAssets_.shutdown(*device_);
        destroyMesh(armorVestMesh_);
        destroyMesh(armorShardMesh_);
        destroyMesh(bloodMesh_);
        destroyMesh(sparkMesh_);
        destroyMesh(grenadeMesh_);
        destroyMesh(blastMesh_);
        if (prismaReady_) {
            prisma_.shutdown();
            prismaReady_ = false;
        }
        if (uiReady_) {
            ui_.shutdown();
            uiReady_ = false;
        }
        renderer_.shutdown();
        device_ = nullptr;
    }

    int smokeTotalHits() const noexcept { return smokeTotalHits_; }
    int smokeTotalSevered() const noexcept { return smokeTotalSevered_; }
    int smokeFloorPieceHits() const noexcept { return smokeFloorPieceHits_; }
    bool smokeSkyEncoded() const noexcept { return smokeSkyEncoded_; }
    std::size_t smokePeakPieces() const noexcept { return smokePeakPieces_; }
    void setSmokeSettleFrames(uint32_t frames) noexcept { smokeExitFrame_ = frames; }

private:
    const AnatomyProfileDef& activeProfile() const noexcept {
        return useFleshMode_ ? fleshProfile_ : sofProfile_;
    }

    SpasBallisticsWorld makeBallisticsWorld() noexcept {
        return {
            activeProfile(), level_, audio_, enemies_, pieces_, particles_, bloodPools_,
            sparks_, grenades_, blastFlashes_, shotRng_, simTick_,
            smokeTotalHits_, smokeTotalSevered_, smokeFloorPieceHits_, smokePeakPieces_,
            lastHitSummary_
        };
    }

    void fireShotgun(bool isSlug) {
        SpasBallisticsWorld world = makeBallisticsWorld();
        SpasBallistics::fireShotgun(world, playerPos_, cameraRotation(), isSlug, pointBlankBlast_);
    }

    void throwGrenade() {
        const render::float3 eyePos{playerPos_.x, playerPos_.y + 1.56f, playerPos_.z};
        const render::float3 fwd = cameraRotation().rotate({0, 0, -1});
        ThrownGrenade g;
        g.pos = eyePos + fwd * 0.5f;
        g.vel = fwd * 11.5f + render::float3{0.0f, 3.2f, 0.0f};
        g.fuseSec = 1.15f;
        grenades_.push_back(g);
        lastHitSummary_ = "Frag grenade thrown (tests radial resolveBlastHits)";
    }

    void loadProfilesWithFallback() {
        loadedExternalPresets_ = false;
        if (!presetsDir.empty()) {
            try {
                sofProfile_ = AnatomyJsonReader::parseFile(presetsDir + "/humanoid_sof.json");
                fleshProfile_ = AnatomyJsonReader::parseFile(presetsDir + "/humanoid_flesh.json");
                loadedExternalPresets_ = true;
                return;
            } catch (const std::exception& ex) {
                std::cerr << "[anatomy-fps-spas] Preset JSON fallback (" << ex.what() << ")\n";
            }
        }
        sofProfile_ = buildEmbeddedHumanoidProfile(false);
        fleshProfile_ = buildEmbeddedHumanoidProfile(true);
    }

    void destroyMesh(render::Mesh& m) {
        if (m.vb.valid()) device_->destroyBuffer(m.vb);
        if (m.ib.valid()) device_->destroyBuffer(m.ib);
        m = {};
    }

    void buildGoreAndFxMeshes(gfx::Device& device) {
        using namespace render;
        {
            MeshBuilder vest;
            const uint32_t plateDark = rgba(36, 40, 44);
            const uint32_t plateMid = rgba(52, 58, 64);
            const uint32_t trimTan = rgba(138, 122, 88);
            vest.color(plateDark).box({0.0f, 0.01f, 0.118f}, {0.255f, 0.295f, 0.036f});
            vest.color(plateDark).box({0.0f, 0.01f, -0.108f}, {0.255f, 0.295f, 0.036f});
            vest.color(plateMid).box({-0.145f, -0.045f, 0.005f}, {0.038f, 0.165f, 0.225f});
            vest.color(plateMid).box({0.145f, -0.045f, 0.005f}, {0.038f, 0.165f, 0.225f});
            vest.color(plateMid).box({-0.068f, -0.065f, 0.146f}, {0.072f, 0.095f, 0.032f});
            vest.color(plateMid).box({0.068f, -0.065f, 0.146f}, {0.072f, 0.095f, 0.032f});
            vest.color(plateMid).box({-0.098f, 0.172f, 0.005f}, {0.052f, 0.036f, 0.235f});
            vest.color(plateMid).box({0.098f, 0.172f, 0.005f}, {0.052f, 0.036f, 0.235f});
            vest.color(trimTan).box({0.0f, 0.090f, 0.140f}, {0.115f, 0.038f, 0.014f});
            armorVestMesh_ = vest.upload(device);
        }
        {
            MeshBuilder shard;
            shard.color(rgba(44, 48, 54)).box({0.0f, 0.0f, 0.0f}, {1.25f, 0.55f, 1.05f});
            shard.color(rgba(78, 82, 88)).box({0.35f, 0.12f, 0.25f}, {0.55f, 0.40f, 0.55f});
            armorShardMesh_ = shard.upload(device);
        }
        MeshBuilder blood;
        blood.color(rgba(255, 255, 255)).sphere({0, 0, 0}, 1.0f, 6, 8);
        bloodMesh_ = blood.upload(device);

        MeshBuilder spark;
        spark.color(rgba(255, 230, 120)).sphere({0, 0, 0}, 1.0f, 6, 8);
        sparkMesh_ = spark.upload(device);

        MeshBuilder gren;
        gren.color(rgba(52, 72, 46)).sphere({0, 0, 0}, 0.07f, 10, 12);
        gren.color(rgba(165, 165, 155)).box({0.0f, 0.075f, 0.0f}, {0.032f, 0.032f, 0.032f});
        grenadeMesh_ = gren.upload(device);

        MeshBuilder blast;
        blast.color(rgba(255, 168, 52)).sphere({0, 0, 0}, 1.0f, 10, 14);
        blastMesh_ = blast.upload(device);
    }

    render::float3 chooseFreeSpawnPosition(bool preferCenter) const {
        static const std::array<render::float3, 9> kSpawnSpots = {{
            { 0.0f, 0.0f,  0.5f}, {-2.8f, 0.0f,  2.2f}, { 2.8f, 0.0f,  2.2f},
            {-1.6f, 0.0f,  5.2f}, { 1.8f, 0.0f,  5.0f}, {-4.6f, 0.0f,  4.2f},
            { 4.6f, 0.0f,  4.2f}, { 0.0f, 0.0f,  7.4f}, { 0.0f, 0.0f, -1.5f}
        }};
        if (preferCenter) {
            return kSpawnSpots[0];
        }
        for (std::size_t attempt = 0; attempt < kSpawnSpots.size(); ++attempt) {
            const auto& spot = kSpawnSpots[(nextSpawnSlot_ + attempt) % kSpawnSpots.size()];
            bool occupied = render::length(spot - playerPos_) < 2.2f;
            for (const auto& e : enemies_) {
                if (render::length(e->worldPos() - spot) < 1.5f) {
                    occupied = true;
                    break;
                }
            }
            if (!occupied) {
                return spot;
            }
        }
        return kSpawnSpots[nextSpawnSlot_ % kSpawnSpots.size()];
    }

    void spawnOneEnemy(gfx::Device& device, bool preferCenter) {
        if (enemies_.size() >= 10) {
            lastHitSummary_ = "Max 10 active VIVID enemies reached (reset or clear first).";
            return;
        }
        const render::float3 pos = chooseFreeSpawnPosition(preferCenter);
        ++nextSpawnSlot_;
        const int archetype = (selectedArchetype_ < 0)
            ? static_cast<int>(shotRng_.below(static_cast<uint32_t>(vividEnemyArchetypes().size())))
            : selectedArchetype_;
        const render::float3 toPlayer = playerPos_ - pos;
        const float faceYaw = std::atan2(toPlayer.x, toPlayer.z);

        auto enemy = std::make_unique<VividEnemyActor>();
        const uint64_t seed = 100u + static_cast<uint64_t>(spawnCounter_++) * 29u + simTick_;
        if (enemy->init(device, activeProfile(), archetype, pos, faceYaw, seed,
                        bundleRegistry_, bundleCache_, vividActorsDir, customActorFile, &mocapLib_)) {
            const std::string label = enemy->archetypeName();
            const std::string src = enemy->sourceLabel();
            enemies_.push_back(std::move(enemy));
            lastHitSummary_ = "Spawned " + src + " #" + std::to_string(enemies_.size()) + " (" + label + ")";
        }
    }

    void pruneUnusedBundles(gfx::Device& device) {
        std::vector<const VividModelBundle*> inUse;
        inUse.reserve(enemies_.size() + pieces_.size());
        for (const auto& e : enemies_) {
            if (e && e->modelBundle()) inUse.push_back(e->modelBundle());
        }
        for (const auto& p : pieces_) {
            if (p.bundle) inUse.push_back(p.bundle.get());
        }
        auto isUsed = [&](const VividModelBundle* ptr) {
            return std::find(inUse.begin(), inUse.end(), ptr) != inUse.end();
        };

        std::vector<std::shared_ptr<VividModelBundle>> toRelease;
        for (const auto& b : bundleRegistry_) {
            if (b && !isUsed(b.get())) toRelease.push_back(b);
        }
        if (toRelease.empty()) {
            return;
        }
        (void)device.waitForResourceIdle();
        for (auto it = bundleCache_.begin(); it != bundleCache_.end();) {
            if (it->second && !isUsed(it->second.get())) it = bundleCache_.erase(it);
            else ++it;
        }
        std::erase_if(bundleRegistry_, [&](const std::shared_ptr<VividModelBundle>& b) {
            return !b || !isUsed(b.get());
        });
        for (auto& b : toRelease) {
            b->releaseGpu(device);
        }
    }

    void resetToSingleEnemy(gfx::Device& device) {
        enemies_.clear();
        grenades_.clear();
        pruneUnusedBundles(device);
        spawnOneEnemy(device, true);
        lastHitSummary_ = "Scene reset: 1 fresh VIVID enemy ready (unused VRAM freed, pieces preserved)";
    }

    void clearPiecesAndBlood() {
        pieces_.clear();
        particles_.clear();
        bloodPools_.clear();
        sparks_.clear();
        if (device_) {
            pruneUnusedBundles(*device_);
        }
        lastHitSummary_ = "Cleared all severed limbs, gibs, blood pools, and unused VRAM";
    }

    void toggleAnatomyProfile(gfx::Device& device) {
        useFleshMode_ = !useFleshMode_;
        for (std::size_t i = 0; i < enemies_.size(); ++i) {
            enemies_[i]->resetAnatomy(activeProfile(), 500u + i * 37u + simTick_);
        }
        if (enemies_.empty()) {
            spawnOneEnemy(device, true);
        }
        lastHitSummary_ = useFleshMode_
            ? "Profile: Dead Island 2 FLESH (14-zone multi-layer tissue)"
            : "Profile: Soldier of Fortune (14-zone single-layer)";
    }

    void runSmokeSequence(gfx::Device& device) {
        if (frameIndex_ == 2 && !enemies_.empty()) {
            // Aim squarely at enemy #1 left calf (zone 12, +X) -> tests leg-loss hop & collapse!
            aimAtWorldPoint(enemies_[0]->animatedZoneCenterWorld(activeProfile(), 12));
            weapon_.forceReadyForSmoke();
            if (weapon_.tryFire(true, true)) fireShotgun(true);
        } else if (frameIndex_ == 3 && !enemies_.empty()) {
            // Aim at left forearm (zone 6, +X) -> clean detached VIVID arm + meat/bone chunks!
            aimAtWorldPoint(enemies_[0]->animatedZoneCenterWorld(activeProfile(), 6));
            weapon_.forceReadyForSmoke();
            if (weapon_.tryFire(true, true)) fireShotgun(true);
        } else if (frameIndex_ == 4) {
            useFleshMode_ = true;
            enemyBehavior_ = EnemyBehaviorMode::PatrolYard;
            spawnOneEnemy(device, false);
            if (enemies_.size() >= 2) {
                aimAtWorldPoint(enemies_[1]->animatedZoneCenterWorld(activeProfile(), 3));
                weapon_.forceReadyForSmoke();
                if (weapon_.tryFire(false, true)) fireShotgun(false);
            }
            playerYaw_ = 3.14159265f;
            playerPitch_ = -0.04f;
        } else if (frameIndex_ == 26 && !pieces_.empty()) {
            std::size_t targetPieceIdx = 0;
            for (std::size_t i = 0; i < pieces_.size(); ++i) {
                if (pieces_[i].pieceKind == 0) {
                    targetPieceIdx = i;
                    break;
                }
            }
            aimAtWorldPoint(pieces_[targetPieceIdx].pos);
            weapon_.forceReadyForSmoke();
            if (weapon_.tryFire(false, true)) fireShotgun(false);
            playerYaw_ = 3.14159265f;
            playerPitch_ = -0.08f;
        } else if (frameIndex_ >= smokeExitFrame_) {
            const bool anyRealVivid = std::any_of(enemies_.begin(), enemies_.end(),
                [](const auto& e) { return e->isSkinnedActor(); });
            const bool anyRealMocap = std::any_of(enemies_.begin(), enemies_.end(),
                [](const auto& e) { return e->hasMocapWalk(); });
            std::size_t texturedChunks = 0;
            for (const auto& pc : pieces_) {
                if (pc.pieceKind == 3) ++texturedChunks;
            }
            std::cout << "[anatomy-fps-spas] smoke PASS: enemies=" << enemies_.size()
                      << " hits=" << smokeTotalHits_
                      << " severCount=" << smokeTotalSevered_
                      << " floorHits=" << smokeFloorPieceHits_
                      << " persistentPieces=" << pieces_.size()
                      << " texturedChunks=" << texturedChunks
                      << " bloodPools=" << bloodPools_.size()
                      << " skyEncoded=" << (smokeSkyEncoded_ ? 1 : 0)
                      << " realVivid=" << (anyRealVivid ? 1 : 0)
                      << " realWeapon=" << (weapon_.hasRealModel() ? 1 : 0)
                      << " realMocap=" << (anyRealMocap ? 1 : 0)
                      << " externalPresets=" << (loadedExternalPresets_ ? 1 : 0) << "\n";
            smokeDone_ = true;
            platform::requestQuit();
        }
    }

    void aimAtWorldPoint(const render::float3& target) noexcept {
        const render::float3 eye{playerPos_.x, playerPos_.y + 1.62f, playerPos_.z};
        const render::float3 d = target - eye;
        playerYaw_ = std::atan2(-d.x, -d.z);
        playerPitch_ = std::atan2(d.y, std::hypot(d.x, d.z));
    }

    void updateCameraAndMovement(float dt, const SpasInputFrame& controls) {
        const float sensitivity = 0.0024f;
        playerYaw_ -= controls.lookDeltaX * sensitivity;
        playerPitch_ = std::clamp(playerPitch_ - controls.lookDeltaY * sensitivity, -1.35f, 1.35f);

        const render::float3 forward{-std::sin(playerYaw_), 0.0f, -std::cos(playerYaw_)};
        const render::float3 right{std::cos(playerYaw_), 0.0f, -std::sin(playerYaw_)};
        render::float3 wish = forward * controls.moveForward + right * controls.moveRight;
        const float wishLen = render::length(wish);
        if (wishLen > 0.001f) {
            wish = wish * (1.0f / wishLen);
            const float moveSpeed = 4.9f;
            playerPos_.x += wish.x * moveSpeed * dt;
            playerPos_.z += wish.z * moveSpeed * dt;
            playerPos_ = level_.clampAndSlideXZ(playerPos_, 0.48f);
            walkSpeedRatio_ = 1.0f;
            footstepTimer_ -= dt;
            if (footstepTimer_ <= 0.0f) {
                footstepTimer_ = 0.42f;
                audio_.play2D("footstep", 0.65f);
            }
        } else {
            walkSpeedRatio_ = 0.0f;
            footstepTimer_ = 0.12f;
        }
    }

    render::quat cameraRotation() const noexcept {
        return render::quat::axisAngle({0, 1, 0}, playerYaw_) *
               render::quat::axisAngle({1, 0, 0}, playerPitch_);
    }

    void renderScene(gfx::Device& device, float dt) {
        using namespace render;
        Camera3D cam;
        cam.zNear = 0.08f;
        cam.zFar = 160.0f;
        cam.fovY = 1.12f;
        const float3 eyePos{playerPos_.x, playerPos_.y + 1.62f, playerPos_.z};
        const quat camRot = cameraRotation();
        cam.setPose(eyePos, camRot);

        renderer_.beginScene(cam, platform::framebufferWidth(), platform::framebufferHeight());
        level_.applyLighting(
            renderer_,
            prismaReady_ ? &prisma_ : nullptr,
            atmosphere_,
            elapsedSec_,
            weapon_.worldMuzzlePosition(eyePos, camRot),
            weapon_.muzzleLightStrength());
        level_.draw(renderer_);

        if (goreAssets_.bloodPoolModel) {
            for (const auto& pool : bloodPools_) {
                ModelDraw poolDraw;
                poolDraw.model = goreAssets_.bloodPoolModel.get();
                poolDraw.world = mat4::translate({pool.pos.x, pool.pos.y, pool.pos.z}) *
                                 mat4::rotateY(pool.yaw) *
                                 mat4::scale({pool.currentRadius, 1.0f, pool.currentRadius * 0.90f});
                renderer_.drawModel(poolDraw);
            }
        }

        const EnemyOverlayMeshes overlays{
            goreAssets_.stumpFleshModel.get(),
            goreAssets_.stumpBoneModel.get(),
            goreAssets_.exposedRibsModel.get(),
            &armorVestMesh_
        };
        for (auto& enemy : enemies_) {
            enemy->draw(renderer_, activeProfile(), overlays);
            if (showHitboxes_) {
                enemy->drawHitboxes(renderer_, activeProfile());
            }
        }

        for (const auto& piece : pieces_) {
            const mat4 pieceWorld = mat4::translate(piece.pos) *
                                    mat4::rotateY(piece.rot.y) *
                                    mat4::rotateX(piece.rot.x) *
                                    mat4::rotateZ(piece.rot.z);
            if ((piece.pieceKind == 0 || piece.pieceKind == 3) && piece.bundle && piece.bundle->asset.head) {
                ModelDraw limbDraw;
                limbDraw.model = piece.bundle->asset.head.get();
                limbDraw.world = pieceWorld;
                limbDraw.nodeWorld = &piece.localNodeMatrices;
                limbDraw.materials = &piece.bundle->materials;
                limbDraw.nodeMaterial = &piece.nodeMaterials;
                if (!piece.nodeMask.empty()) limbDraw.nodeMask = &piece.nodeMask;
                if (!piece.frozenPose.empty()) limbDraw.pose = &piece.frozenPose;
                renderer_.drawModel(limbDraw);

                if (piece.includeHair && piece.bundle->asset.hair) {
                    ModelDraw hairDraw;
                    hairDraw.model = piece.bundle->asset.hair.get();
                    hairDraw.world = pieceWorld * piece.hairLocalMatrix;
                    renderer_.drawModel(hairDraw);
                }
                if (goreAssets_.stumpFleshModel) {
                    ModelDraw capDraw;
                    capDraw.model = goreAssets_.stumpFleshModel.get();
                    capDraw.world = pieceWorld * mat4::translate(piece.cutCapLocalPos) *
                                    mat4::scale({piece.cutCapRadius * 0.90f, piece.cutCapRadius * 0.78f, piece.cutCapRadius * 0.90f});
                    renderer_.drawModel(capDraw);
                }
                if (piece.pieceKind == 0 && goreAssets_.stumpBoneModel) {
                    ModelDraw boneDraw;
                    boneDraw.model = goreAssets_.stumpBoneModel.get();
                    boneDraw.world = pieceWorld * mat4::translate(piece.cutCapLocalPos) *
                                     mat4::scale({piece.cutCapRadius * 0.36f, piece.cutCapRadius * 1.40f, piece.cutCapRadius * 0.36f});
                    renderer_.drawModel(boneDraw);
                }
            } else if (piece.pieceKind == 2) {
                renderer_.drawMesh(armorShardMesh_, pieceWorld * mat4::scale(piece.gibScale),
                                   {1.0f, 1.0f, 1.0f, 1.0f}, 0, 0.48f, 0.0f);
            } else {
                const std::size_t variant = static_cast<std::size_t>(piece.gibVariant) % goreAssets_.gibModels.size();
                if (goreAssets_.gibModels[variant]) {
                    ModelDraw gibDraw;
                    gibDraw.model = goreAssets_.gibModels[variant].get();
                    gibDraw.world = pieceWorld * mat4::scale(piece.gibScale);
                    renderer_.drawModel(gibDraw);
                }
            }
        }

        for (const auto& p : particles_) {
            const mat4 xf = mat4::translate(p.pos) * mat4::scale({p.size, p.size * 0.85f, p.size * 1.35f});
            renderer_.drawMesh(bloodMesh_, xf, {0.42f, 0.010f, 0.010f, 1.0f}, 0, 0.14f, 0.0f);
        }
        for (const auto& s : sparks_) {
            const mat4 xf = mat4::translate(s.pos) * mat4::scale({0.022f, 0.022f, 0.022f});
            renderer_.drawMesh(sparkMesh_, xf, {1.0f, 0.82f, 0.35f, 1.0f}, 0, 0.0f, 3.0f);
        }
        for (const auto& g : grenades_) {
            renderer_.drawMesh(grenadeMesh_, mat4::translate(g.pos), {1, 1, 1, 1}, 0, 0.45f, 0.0f);
        }
        for (const auto& bf : blastFlashes_) {
            const float u = bf.age / bf.maxAge;
            const float rad = 0.4f + u * 2.4f;
            const float glow = (1.0f - u) * 3.5f;
            renderer_.drawMesh(blastMesh_,
                               mat4::translate(bf.pos) * mat4::scale({rad, rad, rad}),
                               {1.0f, 0.62f, 0.18f, 1.0f}, 0, 0.0f, glow);
        }

        weapon_.draw(renderer_, eyePos, camRot);

        gfx::PassDesc pass;
        pass.clearColor[0] = 0.25f;
        pass.clearColor[1] = 0.36f;
        pass.clearColor[2] = 0.52f;
        renderer_.render(pass, prismaReady_ ? static_cast<PostProcess*>(&prisma_) : nullptr);
        if (prismaReady_) {
            renderer_.resolvePrisma();
            if (prisma_.stats().physicalSkyEncoded) {
                smokeSkyEncoded_ = true;
            }
        }

        if (uiReady_) {
            SpasHudState hud;
            hud.gameplayActive = input_.gameplayActive();
            hud.useFleshMode = useFleshMode_;
            hud.infiniteAmmo = infiniteAmmo_;
            hud.showHitboxes = showHitboxes_;
            hud.slowMo = slowMo_;
            hud.pointBlankBlast = pointBlankBlast_;
            hud.selectedArchetype = selectedArchetype_;
            hud.enemyBehavior = enemyBehavior_;
            hud.atmosphere = atmosphere_;
            hud.shells = weapon_.shells();
            hud.reloading = weapon_.reloading();
            hud.realActorsActive = !enemies_.empty() && enemies_.front()->isSkinnedActor();
            hud.realMocapActive = !enemies_.empty() && enemies_.front()->hasMocapWalk();
            hud.realWeaponModel = weapon_.hasRealModel();
            hud.enemyCount = enemies_.size();
            hud.pieceCount = pieces_.size();
            hud.poolCount = bloodPools_.size();
            hud.lastHitSummary = &lastHitSummary_;
            hud.activeProfile = &activeProfile();
            hud.nearestEnemy = nearestEnemy();
            hud.audio = &audio_;

            const SpasHudOutput out = drawSpasDemoHud(ui_, dt, hud);
            infiniteAmmo_ = hud.infiniteAmmo;
            showHitboxes_ = hud.showHitboxes;
            slowMo_ = hud.slowMo;
            pointBlankBlast_ = hud.pointBlankBlast;
            selectedArchetype_ = hud.selectedArchetype;
            enemyBehavior_ = hud.enemyBehavior;
            atmosphere_ = hud.atmosphere;
            menuRectValid_ = out.menuRectValid;
            anyPopupOpen_ = out.anyPopupOpen;
            menuRectMin_ = out.menuRectMin;
            menuRectMax_ = out.menuRectMax;

            if (out.enterGameplay) setGameplayMode(true);
            if (out.toggleProfile) toggleAnatomyProfile(device);
            if (out.spawnEnemy) spawnOneEnemy(device, false);
            if (out.resetScene) resetToSingleEnemy(device);
            if (out.clearGore) clearPiecesAndBlood();
            if (out.throwGrenade) throwGrenade();
        }
        device.endPass();
    }

    const VividEnemyActor* nearestEnemy() const {
        const VividEnemyActor* best = nullptr;
        float bestDist = 1e9f;
        for (const auto& e : enemies_) {
            const float d = render::length(e->worldPos() - playerPos_);
            if (d < bestDist) {
                bestDist = d;
                best = e.get();
            }
        }
        return best;
    }

    gfx::Device* device_ = nullptr;
    render::Renderer3D renderer_;
    render::Prisma prisma_;
    bool prismaReady_ = false;
    render::ImGuiLayer ui_;
    bool uiReady_ = false;

    SpasInputController input_;
    SpasWeaponView weapon_;
    SofArenaLevel level_;
    SpasAudioSystem audio_;

    AnatomyProfileDef sofProfile_;
    AnatomyProfileDef fleshProfile_;
    bool useFleshMode_ = false;
    bool loadedExternalPresets_ = false;

    std::vector<std::shared_ptr<VividModelBundle>> bundleRegistry_;
    std::map<std::string, std::shared_ptr<VividModelBundle>> bundleCache_;
    VividMocapLibrary mocapLib_;
    GoreAssetSet goreAssets_;
    std::vector<std::unique_ptr<VividEnemyActor>> enemies_;
    std::vector<SeveredLimbPiece> pieces_;
    std::vector<BloodParticle> particles_;
    std::vector<BloodPool> bloodPools_;
    std::vector<SparkParticle> sparks_;
    std::vector<ThrownGrenade> grenades_;
    std::vector<BlastFlash> blastFlashes_;

    render::Mesh armorVestMesh_{};
    render::Mesh armorShardMesh_{};
    render::Mesh bloodMesh_{};
    render::Mesh sparkMesh_{};
    render::Mesh grenadeMesh_{};
    render::Mesh blastMesh_{};

    render::float3 playerPos_{0.0f, 0.0f, -4.4f};
    float playerYaw_ = 3.14159265f;
    float playerPitch_ = -0.04f;
    float walkSpeedRatio_ = 0.0f;
    float footstepTimer_ = 0.0f;

    EnemyBehaviorMode enemyBehavior_ = EnemyBehaviorMode::StandTarget;
    YardAtmosphere atmosphere_ = YardAtmosphere::Daylight;
    int selectedArchetype_ = -1;
    bool infiniteAmmo_ = false;
    bool showHitboxes_ = false;
    bool slowMo_ = false;
    bool pointBlankBlast_ = false;

    double elapsedSec_ = 0.0;
    uint32_t frameIndex_ = 0;
    uint32_t smokeExitFrame_ = 16;
    uint32_t simTick_ = 0;
    std::size_t nextSpawnSlot_ = 0;
    int spawnCounter_ = 0;
    int smokeTotalHits_ = 0;
    int smokeTotalSevered_ = 0;
    int smokeFloorPieceHits_ = 0;
    bool smokeSkyEncoded_ = false;
    std::size_t smokePeakPieces_ = 0;
    bool smokeDone_ = false;
    bool initOk_ = false;
    bool menuRectValid_ = false;
    bool anyPopupOpen_ = false;
    ImVec2 menuRectMin_{0.0f, 0.0f};
    ImVec2 menuRectMax_{0.0f, 0.0f};
    std::string initError_;
    Random shotRng_{2026};
    std::string lastHitSummary_ = "Click 3D viewport or Play button to shoot (1 VIVID target ready)";
};

} // namespace

int aiverseMain(int argc, char** argv) {
    SpasAnatomyDemoApp app;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--smoke") {
            app.smokeMode = true;
        } else if (std::string(argv[i]) == "--smoke-settle") {
            app.smokeMode = true;
            app.setSmokeSettleFrames(48u);
        } else if (std::string(argv[i]) == "--vivid-actor" && i + 1 < argc) {
            app.customActorFile = argv[++i];
        } else if (std::string(argv[i]) == "--behavior" && i + 1 < argc) {
            const std::string b = argv[++i];
            if (b == "patrol") app.initialBehavior = EnemyBehaviorMode::PatrolYard;
            else if (b == "advance") app.initialBehavior = EnemyBehaviorMode::AdvanceToPlayer;
            else app.initialBehavior = EnemyBehaviorMode::StandTarget;
        }
    }
    app.presetsDir = resolveRelativeDir(argc, argv, "--presets", "presets", "examples/libraries/mechanics/anatomy");
    app.stylesDir = resolveRelativeDir(argc, argv, "--styles", "styles", "engine/assets/building-styles");
    app.vividActorsDir = resolveRelativeDir(argc, argv, "--vivid-actors", "VividActors", "VividActors");
    app.mocapDir = resolveRelativeDir(argc, argv, "--mocap-dir", "mocap", "mocap");
    app.weaponModelPath = resolveRelativeFile(argc, argv, "--weapon-model", "models/spas12.glb", "models/spas12.glb");
    app.uiFontPath = resolveUiFont(argc, argv);

    platform::AppConfig cfg;
    cfg.title = "AIVERSE — SPAS-12 Anatomy Dismemberment FPS (VIVID / SoF / FLESH)";
    cfg.width = 1280;
    cfg.height = 720;

    platform::AppCallbacks cb;
    cb.init = [&](gfx::Device& dev) {
        if (!app.init(dev)) {
            platform::requestQuit();
        }
    };
    cb.event = [&](const platform::Event& e) { app.onEvent(e); };
    cb.frame = [&](gfx::Device& dev, double dt) { app.frame(dev, dt); };
    cb.shutdown = [&]() { app.shutdown(); };

    const int rc = platform::run(cfg, cb);
    if (!app.initOk()) {
#if defined(_WIN32)
        if (!app.smokeMode) {
            const std::string msg = app.lastInitError().empty()
                ? "Failed to initialize AIVERSE Anatomy FPS Demo."
                : app.lastInitError();
            MessageBoxA(nullptr, msg.c_str(), "AIVERSE Anatomy FPS Demo — Startup Error", MB_OK | MB_ICONERROR);
        }
#endif
        return 1;
    }
    if (app.smokeMode && (app.smokeTotalHits() <= 0 || app.smokeTotalSevered() <= 0 || app.smokePeakPieces() == 0)) {
        std::cerr << "[anatomy-fps-spas] smoke FAIL: hits=" << app.smokeTotalHits()
                  << " severed=" << app.smokeTotalSevered()
                  << " peakPieces=" << app.smokePeakPieces() << "\n";
        return 2;
    }
    return rc;
}
