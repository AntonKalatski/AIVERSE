// Interactive 3D FPS demo showcasing AIVERSE::lib_anatomy_damage with a SPAS-12 shotgun
// in a Soldier-of-Fortune style industrial tactical yard against native VIVID 3D digital humans.
// Uses native AIVERSE subsystems: VIVID (High PBR + draped groom + FaceController),
// RuntimeBuildingGenerator + PBR surfaces, TerraWeaveArbor trees, Prisma PhysicalSky,
// AudioEngine 3D sound, and InputFlow.

#include "EmbeddedAnatomyPresets.h"
#include "SofArenaLevel.h"
#include "SpasAudioSystem.h"
#include "SpasInputController.h"
#include "SpasWeaponView.h"
#include "VividEnemyActor.h"
#include "engine/platform/EngineDir.h"
#include "engine/platform/Platform.h"
#include "engine/render/ImGuiLayer.h"
#include "engine/render/Prisma.h"
#include "engine/render/Renderer3D.h"
#include "imgui.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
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

struct ThrownGrenade {
    render::float3 pos{};
    render::float3 vel{};
    float fuseSec = 1.15f;
};

struct SparkParticle {
    render::float3 pos{};
    render::float3 vel{};
    float age = 0.0f;
    float maxAge = 0.28f;
};

struct BlastFlash {
    render::float3 pos{};
    float age = 0.0f;
    float maxAge = 0.32f;
};

class SpasAnatomyDemoApp final {
public:
    bool smokeMode = false;
    std::string presetsDir;
    std::string stylesDir;
    std::string uiFontPath;
    std::string vividActorsDir;
    std::string customActorFile;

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
            buildGoreAndFxMeshes(device);
            weapon_.init(device);
            (void)audio_.init(smokeMode);

            // Spawn a single VIVID enemy in the center of the yard (user can spawn more anytime).
            spawnOneEnemy(device, true);

            // Never auto-lock mouse cursor in init(): start with free cursor and clean menu.
            // Click 3D viewport or "Play (Lock Mouse)" button to enter FPS aim mode; Esc unlocks.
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
            // Release all mouse buttons in ImGui on mode switch so ImGui can never remain
            // stuck with MouseDown==true after clicking the 3D viewport or pressing Escape.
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

        // Even during FPS mode, forward MouseUp to ImGui so no button state is ever orphaned.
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

        if (controls.toggleProfile) {
            toggleAnatomyProfile(device);
        }
        if (controls.spawnEnemy) {
            spawnOneEnemy(device, false);
        }
        if (controls.resetScene) {
            resetToSingleEnemy(device);
        }
        if (controls.clearGore) {
            clearPiecesAndBlood();
        }
        if (controls.toggleSlowMo) {
            slowMo_ = !slowMo_;
            lastHitSummary_ = slowMo_ ? "Slow-Motion enabled (0.25x)" : "Normal speed (1.0x)";
        }
        if (controls.toggleHitboxes) {
            showHitboxes_ = !showHitboxes_;
        }
        if (controls.reload && weapon_.startReload()) {
            audio_.play2D("reload_shell", 0.9f);
        }
        if (controls.throwGrenade) {
            throwGrenade();
        }

        updateCameraAndMovement(rawDt, controls);
        const WeaponAudioCues wCues = weapon_.update(simDt, walkSpeedRatio_);
        if (wCues.playPumpRack) {
            audio_.play2D("pump_rack", 0.85f);
        }
        if (wCues.playReloadShell) {
            audio_.play2D("reload_shell", 0.78f);
        }

        if (controls.fireBuckshot) {
            if (weapon_.tryFire(false, infiniteAmmo_)) {
                fireShotgun(false);
            } else if (!weapon_.reloading() && weapon_.shells() == 0) {
                audio_.play2D("dry_fire", 0.9f);
            }
        } else if (controls.fireSlug) {
            if (weapon_.tryFire(true, infiniteAmmo_)) {
                fireShotgun(true);
            } else if (!weapon_.reloading() && weapon_.shells() == 0) {
                audio_.play2D("dry_fire", 0.9f);
            }
        }

        auto slideFn = [&](render::float3 p, float rad) {
            return level_.clampAndSlideXZ(p, rad);
        };
        for (auto& enemy : enemies_) {
            enemy->update(simDt, playerPos_, enemyBehavior_, slideFn, bloodPools_, shotRng_);
        }
        updateGrenades(simDt);
        updatePiecesAndParticles(simDt);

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
        destroyMesh(stumpFleshMesh_);
        destroyMesh(stumpBoneMesh_);
        destroyMesh(armorVestMesh_);
        destroyMesh(exposedRibsMesh_);
        destroyMesh(armorShardMesh_);
        for (auto& gm : gibMeshes_) {
            destroyMesh(gm);
        }
        destroyMesh(bloodMesh_);
        destroyMesh(bloodPoolMesh_);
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
        MeshBuilder sf;
        sf.color(rgba(255, 255, 255)).sphere({0, 0, 0}, 1.0f, 10, 12);
        stumpFleshMesh_ = sf.upload(device);

        MeshBuilder sb;
        sb.color(rgba(255, 255, 255)).cylinder({0, -0.5f, 0}, 0.5f, 1.0f, 10, true, 0.35f);
        stumpBoneMesh_ = sb.upload(device);

        // Tactical FLESH chest armor vest (charcoal ballistic front/back plates + shoulder straps + cummerbund).
        {
            MeshBuilder vest;
            const uint32_t plateDark = rgba(36, 40, 44);
            const uint32_t plateMid = rgba(52, 58, 64);
            const uint32_t trimTan = rgba(138, 122, 88);
            // Front & back ballistic plates
            vest.color(plateDark).box({0.0f, 0.02f, 0.135f}, {0.30f, 0.34f, 0.055f});
            vest.color(plateDark).box({0.0f, 0.02f, -0.135f}, {0.30f, 0.34f, 0.055f});
            // Side cummerbund + ammo pouches
            vest.color(plateMid).box({-0.175f, -0.04f, 0.0f}, {0.06f, 0.20f, 0.27f});
            vest.color(plateMid).box({0.175f, -0.04f, 0.0f}, {0.06f, 0.20f, 0.27f});
            vest.color(plateMid).box({-0.08f, -0.07f, 0.172f}, {0.085f, 0.11f, 0.045f});
            vest.color(plateMid).box({0.08f, -0.07f, 0.172f}, {0.085f, 0.11f, 0.045f});
            // Shoulder straps & chest insignia strip
            vest.color(plateMid).box({-0.115f, 0.20f, 0.0f}, {0.065f, 0.05f, 0.28f});
            vest.color(plateMid).box({0.115f, 0.20f, 0.0f}, {0.065f, 0.05f, 0.28f});
            vest.color(trimTan).box({0.0f, 0.105f, 0.168f}, {0.13f, 0.045f, 0.018f});
            armorVestMesh_ = vest.upload(device);
        }

        // Organic exposed bloody chest cavity + jagged broken ribs recessed into the torso curve!
        {
            MeshBuilder ribs;
            const uint32_t cavityDeep = rgba(68, 6, 8);
            const uint32_t meatEdge = rgba(126, 14, 16);
            const uint32_t boneIvory = rgba(232, 220, 192);
            // Organic dark blood-soaked wound bed (overlapping rounded spheres, never a flat square)
            ribs.color(cavityDeep).sphere({0.0f, 0.01f, -0.005f}, 0.095f, 10, 12);
            ribs.color(meatEdge).sphere({-0.065f, 0.045f, 0.002f}, 0.055f, 8, 10);
            ribs.color(meatEdge).sphere({0.068f, -0.035f, 0.002f}, 0.052f, 8, 10);
            ribs.color(meatEdge).sphere({-0.052f, -0.055f, 0.001f}, 0.048f, 8, 10);
            ribs.color(meatEdge).sphere({0.055f, 0.058f, 0.001f}, 0.048f, 8, 10);
            // Jagged broken sternum + staggered curved white rib splinters protruding from the wound
            ribs.color(boneIvory).box({0.0f, 0.015f, 0.022f}, {0.024f, 0.145f, 0.016f});
            const float ribOffsetsL[4][4] = {
                {-0.052f,  0.072f, 0.024f, 0.088f},
                {-0.058f,  0.028f, 0.032f, 0.102f},
                {-0.046f, -0.018f, 0.028f, 0.078f},
                {-0.040f, -0.062f, 0.020f, 0.064f}
            };
            const float ribOffsetsR[4][4] = {
                { 0.050f,  0.068f, 0.024f, 0.082f},
                { 0.056f,  0.022f, 0.030f, 0.094f},
                { 0.052f, -0.024f, 0.034f, 0.090f},
                { 0.038f, -0.066f, 0.018f, 0.058f}
            };
            for (int r = 0; r < 4; ++r) {
                ribs.color(boneIvory).box({ribOffsetsL[r][0], ribOffsetsL[r][1], ribOffsetsL[r][2]},
                                          {ribOffsetsL[r][3], 0.013f, 0.016f});
                ribs.color(boneIvory).box({ribOffsetsR[r][0], ribOffsetsR[r][1], ribOffsetsR[r][2]},
                                          {ribOffsetsR[r][3], 0.013f, 0.016f});
            }
            exposedRibsMesh_ = ribs.upload(device);
        }

        // Shattered ceramic/Kevlar armor shard (pieceKind == 2).
        {
            MeshBuilder shard;
            shard.color(rgba(44, 48, 54)).box({0.0f, 0.0f, 0.0f}, {1.25f, 0.55f, 1.05f});
            shard.color(rgba(78, 82, 88)).box({0.35f, 0.12f, 0.25f}, {0.55f, 0.40f, 0.55f});
            armorShardMesh_ = shard.upload(device);
        }

        // 3 chunky asymmetric meat + protruding white bone-splinter gib meshes.
        for (int v = 0; v < 3; ++v) {
            MeshBuilder gb;
            const uint32_t meatDark = rgba(124, 14, 14);
            const uint32_t meatBright = rgba(168, 24, 22);
            const uint32_t boneCol = rgba(235, 222, 194);
            gb.color(meatDark).box({0.0f, 0.0f, 0.0f}, {1.20f, 0.80f, 1.38f});
            gb.color(meatBright).sphere({0.34f, 0.22f, 0.24f}, 0.56f, 8, 10);
            gb.color(meatDark).sphere({-0.36f, -0.08f, -0.30f}, 0.50f, 8, 10);
            if (v == 0) {
                gb.color(boneCol).cylinder({0.12f, -0.35f, 0.0f}, 0.20f, 1.85f, 8, true);
            } else if (v == 1) {
                gb.color(boneCol).box({-0.20f, 0.14f, 0.55f}, {0.34f, 0.28f, 1.35f});
            } else {
                gb.color(boneCol).cone({0.0f, -0.25f, 0.0f}, 0.28f, 1.55f, 8);
            }
            gibMeshes_[static_cast<std::size_t>(v)] = gb.upload(device);
        }

        MeshBuilder blood;
        blood.color(rgba(255, 255, 255)).sphere({0, 0, 0}, 1.0f, 6, 8);
        bloodMesh_ = blood.upload(device);

        // Organic irregular multi-lobe blood puddle (instead of a single flat geometric circle).
        {
            MeshBuilder pool;
            pool.color(rgba(255, 255, 255)).cylinder({0.0f, 0.0f, 0.0f}, 0.72f, 0.005f, 16, true);
            pool.color(rgba(245, 245, 245)).cylinder({0.46f, 0.0005f, 0.22f}, 0.48f, 0.005f, 14, true);
            pool.color(rgba(240, 240, 240)).cylinder({-0.44f, 0.0004f, -0.18f}, 0.42f, 0.005f, 14, true);
            pool.color(rgba(235, 235, 235)).cylinder({0.12f, 0.0003f, -0.50f}, 0.34f, 0.005f, 12, true);
            pool.color(rgba(250, 250, 250)).cylinder({-0.25f, 0.0006f, 0.44f}, 0.26f, 0.005f, 10, true);
            bloodPoolMesh_ = pool.upload(device);
        }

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
            { 0.0f, 0.0f,  0.5f},
            {-2.8f, 0.0f,  2.2f},
            { 2.8f, 0.0f,  2.2f},
            {-1.6f, 0.0f,  5.2f},
            { 1.8f, 0.0f,  5.0f},
            {-4.6f, 0.0f,  4.2f},
            { 4.6f, 0.0f,  4.2f},
            { 0.0f, 0.0f,  7.4f},
            { 0.0f, 0.0f, -1.5f}
        }};
        if (preferCenter) {
            return kSpawnSpots[0];
        }
        // Pick first slot with >= 1.5m clearance from existing enemies and player.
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
                        bundleRegistry_, bundleCache_, vividActorsDir, customActorFile)) {
            const std::string label = enemy->archetypeName();
            const std::string src = enemy->sourceLabel();
            enemies_.push_back(std::move(enemy));
            lastHitSummary_ = "Spawned " + src + " #" + std::to_string(enemies_.size()) + " (" + label + ")";
        }
    }

    void resetToSingleEnemy(gfx::Device& device) {
        enemies_.clear();
        grenades_.clear();
        spawnOneEnemy(device, true);
        lastHitSummary_ = "Scene reset: 1 fresh VIVID enemy ready (severed pieces preserved)";
    }

    void clearPiecesAndBlood() {
        pieces_.clear();
        particles_.clear();
        bloodPools_.clear();
        sparks_.clear();
        lastHitSummary_ = "Cleared all severed limbs, gibs, and blood pools";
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
            // Aim squarely at enemy #1 left calf -> tests leg-loss hop & collapse flat onto back!
            const render::float3 target = enemies_[0]->worldPointFromBodyLocal({-0.11f, 0.30f, 0.0f});
            aimAtWorldPoint(target);
            weapon_.forceReadyForSmoke();
            if (weapon_.tryFire(true, true)) {
                fireShotgun(true);
            }
        } else if (frameIndex_ == 3 && !enemies_.empty()) {
            // Aim at left forearm -> clean detached VIVID arm + 4 extra meat/bone chunks!
            const render::float3 target = enemies_[0]->worldPointFromBodyLocal({0.26f, 0.99f, 0.0f});
            aimAtWorldPoint(target);
            weapon_.forceReadyForSmoke();
            if (weapon_.tryFire(true, true)) {
                fireShotgun(true);
            }
        } else if (frameIndex_ == 4) {
            // Spawn a second enemy in FLESH mode (wearing destructible tactical chest vest!).
            useFleshMode_ = true;
            spawnOneEnemy(device, false);
            if (enemies_.size() >= 2) {
                const render::float3 target = enemies_[1]->worldPointFromBodyLocal({0.0f, 1.36f, 0.0f});
                aimAtWorldPoint(target);
                weapon_.forceReadyForSmoke();
                if (weapon_.tryFire(false, true)) {
                    fireShotgun(false);
                }
            }
            // Also look back at the center yard so smoke screenshots frame both enemies & skybox!
            playerYaw_ = 3.14159265f;
            playerPitch_ = -0.02f;
        } else if (frameIndex_ == 26 && !pieces_.empty()) {
            // Once severed pieces settle on the floor, aim directly at a detached piece and shoot it!
            const render::float3 target = pieces_.front().pos;
            aimAtWorldPoint(target);
            weapon_.forceReadyForSmoke();
            if (weapon_.tryFire(false, true)) {
                fireShotgun(false);
            }
            // Reframe back to yard + skybox + fallen enemy for clear capture.
            playerYaw_ = 3.14159265f;
            playerPitch_ = -0.03f;
        } else if (frameIndex_ >= smokeExitFrame_) {
            const bool anyRealVivid = std::any_of(enemies_.begin(), enemies_.end(),
                [](const auto& e) { return e->isSkinnedActor(); });
            std::cout << "[anatomy-fps-spas] smoke PASS: enemies=" << enemies_.size()
                      << " hits=" << smokeTotalHits_
                      << " severCount=" << smokeTotalSevered_
                      << " floorHits=" << smokeFloorPieceHits_
                      << " persistentPieces=" << pieces_.size()
                      << " bloodPools=" << bloodPools_.size()
                      << " skyEncoded=" << (smokeSkyEncoded_ ? 1 : 0)
                      << " realVivid=" << (anyRealVivid ? 1 : 0)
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

    static Vec3 toFixedVec(render::float3 v) noexcept {
        return {
            Fixed::fromRatio(static_cast<int64_t>(std::round(v.x * 1000.0f)), 1000),
            Fixed::fromRatio(static_cast<int64_t>(std::round(v.y * 1000.0f)), 1000),
            Fixed::fromRatio(static_cast<int64_t>(std::round(v.z * 1000.0f)), 1000)
        };
    }

    static bool raySphereHit(render::float3 ro,
                             render::float3 rd,
                             float maxT,
                             render::float3 center,
                             float radius,
                             float& outT) noexcept {
        const render::float3 oc = ro - center;
        const float b = render::dot(oc, rd);
        const float c = render::dot(oc, oc) - radius * radius;
        const float disc = b * b - c;
        if (disc < 0.0f) {
            return false;
        }
        const float sq = std::sqrt(disc);
        float t = -b - sq;
        if (t < 0.0f) {
            t = -b + sq;
        }
        if (t < 0.0f || t > maxT) {
            return false;
        }
        outT = t;
        return true;
    }

    void spawnSparks(const render::float3& pos, const render::float3& normal, int count) {
        for (int i = 0; i < count; ++i) {
            SparkParticle s;
            s.pos = pos + normal * 0.02f;
            s.vel = normal * 2.5f + render::float3{
                (float(shotRng_.below(2001)) - 1000.0f) * 0.0025f,
                (float(shotRng_.below(1501)) + 200.0f) * 0.0025f,
                (float(shotRng_.below(2001)) - 1000.0f) * 0.0025f
            };
            s.maxAge = 0.18f + float(shotRng_.below(18)) * 0.01f;
            sparks_.push_back(s);
            if (sparks_.size() > 160) {
                sparks_.erase(sparks_.begin());
            }
        }
    }

    void fireShotgun(bool isSlug) {
        ++simTick_;
        audio_.play2D(isSlug ? "shot_slug" : "shot_buckshot", 1.0f);

        const render::float3 eyePos{playerPos_.x, playerPos_.y + 1.62f, playerPos_.z};
        const render::quat camRot = cameraRotation();
        const render::float3 forward = camRot.rotate({0, 0, -1});
        const render::float3 right = camRot.rotate({1, 0, 0});
        const render::float3 up = camRot.rotate({0, 1, 0});

        const int pelletCount = isSlug ? 1 : 9;
        const float spreadAngle = isSlug ? 0.0f : 0.056f;
        const int32_t pelletPower = isSlug ? 980 : 220;
        const uint32_t penetrations = 2u;

        // Precompute pellet rays clipped against solid cover/walls/floor.
        struct PelletRay {
            render::float3 dir;
            float maxDist;
            RaySolidHit solidHit;
        };
        std::vector<PelletRay> pellets;
        pellets.reserve(static_cast<std::size_t>(pelletCount));
        for (int p = 0; p < pelletCount; ++p) {
            float sx = 0.0f;
            float sy = 0.0f;
            if (!isSlug && p > 0) {
                const float ringAngle = float(p - 1) * (6.2831853f / float(pelletCount - 1));
                const float jitter = 0.65f + float(shotRng_.below(350)) * 0.001f;
                sx = std::cos(ringAngle) * spreadAngle * jitter;
                sy = std::sin(ringAngle) * spreadAngle * jitter;
            }
            const render::float3 dir = render::normalize(forward + right * sx + up * sy);
            const RaySolidHit sh = level_.raycastSolids(eyePos, dir, 36.0f);
            pellets.push_back({dir, sh.hit ? sh.distance : 36.0f, sh});
        }

        int totalZonesHit = 0;
        int totalFractures = 0;
        int totalSevered = 0;
        int totalGibs = 0;
        bool anyArmorShattered = false;
        std::string hitZoneNames;
        std::string exposedLayerLabel;

        auto layerKindName = [](AnatomyLayerKind k) -> const char* {
            switch (k) {
                case AnatomyLayerKind::Armor: return "Armor";
                case AnatomyLayerKind::Skin: return "Skin";
                case AnatomyLayerKind::Flesh: return "Flesh";
                case AnatomyLayerKind::Bone: return "Bone";
                case AnatomyLayerKind::Internal: return "Internal";
                case AnatomyLayerKind::Shell: return "Shell";
                case AnatomyLayerKind::Mechanical: return "Mech";
            }
            return "Tissue";
        };

        const CombatPose identityPose{{Fixed{}, Fixed{}, Fixed{}}, Fixed{}};
        for (auto& enemy : enemies_) {
            if (enemy->isObliterated()) {
                continue;
            }
            std::vector<AnatomyHitInput> rawPelletHits;
            for (const auto& pr : pellets) {
                const render::float3 localOrigin = enemy->bodyLocalPointFromWorld(eyePos);
                const render::float3 localEnd = enemy->bodyLocalPointFromWorld(eyePos + pr.dir * pr.maxDist);
                const auto resolved = AnatomyHitResolver::resolveRayHits(
                    activeProfile(), enemy->anatomyState(), identityPose,
                    toFixedVec(localOrigin), toFixedVec(localEnd),
                    AnatomyDamageType::Ballistic,
                    pelletPower, penetrations, 300, isSlug ? 1450 : 1050);
                if (resolved) {
                    for (const auto& h : *resolved) {
                        rawPelletHits.push_back(h);
                    }
                }
            }

            // Combine simultaneous buckshot pellets striking the SAME zone on the same tick
            // into one unified ballistic shock impact so 0-HP torsos/limbs obliterate cleanly!
            std::vector<AnatomyHitInput> enemyHits;
            for (const auto& h : rawPelletHits) {
                auto it = std::find_if(enemyHits.begin(), enemyHits.end(),
                    [&](const AnatomyHitInput& existing) {
                        return existing.zoneId == h.zoneId && existing.damageType == h.damageType;
                    });
                if (it == enemyHits.end()) {
                    enemyHits.push_back(h);
                } else {
                    it->amount = static_cast<int32_t>(std::min<int64_t>(
                        int64_t(it->amount) + int64_t(h.amount), kAnatomyMaxLayerIntegrity));
                    it->impulseScaleMilli = static_cast<int32_t>(std::min<int64_t>(
                        int64_t(it->impulseScaleMilli) + int64_t(h.impulseScaleMilli) / 2, 4000));
                    it->traumaAmountMilli = static_cast<int32_t>(std::min<int64_t>(
                        int64_t(it->traumaAmountMilli) + int64_t(h.traumaAmountMilli) / 2, 1000));
                }
            }

            // Close-range SPAS-12 buckshot blast wave (< 3.5 m) for brutal SoF point-blank gibs!
            if (!isSlug && !enemyHits.empty()) {
                const float dist = render::length(enemy->worldPos() - playerPos_);
                if (dist < 3.5f) {
                    const render::float3 blastWorld = eyePos + forward * (dist * 0.92f);
                    const render::float3 blastLocal = enemy->bodyLocalPointFromWorld(blastWorld);
                    const auto blast = AnatomyHitResolver::resolveBlastHits(
                        activeProfile(), enemy->anatomyState(), identityPose,
                        toFixedVec(blastLocal), policyMilli(450),
                        AnatomyDamageType::Explosive, 980, 1550);
                    if (blast) {
                        for (const auto& bh : *blast) {
                            enemyHits.push_back(bh);
                        }
                    }
                }
            }

            if (enemyHits.empty()) {
                continue;
            }
            const auto res = stepAnatomy(activeProfile(), enemy->anatomyState(), simTick_, enemyHits);
            if (!res) {
                continue;
            }
            const auto outcome = enemy->applyAnatomyOutcome(
                activeProfile(), *res, pieces_, particles_, bloodPools_, shotRng_);
            smokePeakPieces_ = std::max<std::size_t>(smokePeakPieces_, pieces_.size());

            // Spatialized 3D audio feedback for impact / fracture / dismember / gib / armor shatter!
            if (outcome.armorShattered) {
                anyArmorShattered = true;
                audio_.play3D("armor_hit", outcome.mainImpactWorld, 1.0f);
                spawnSparks(outcome.mainImpactWorld, forward * -1.0f, 14);
            }
            if (outcome.anyGib) {
                audio_.play3D("gib_splat", outcome.mainImpactWorld, 1.0f);
            } else if (outcome.anyCleanSever) {
                audio_.play3D("dismember", outcome.mainImpactWorld, 1.0f);
            } else if (outcome.anyFracture) {
                audio_.play3D("bone_crack", outcome.mainImpactWorld, 0.95f);
            } else if (outcome.hitArmorOnly) {
                audio_.play3D("armor_hit", outcome.mainImpactWorld, 0.90f);
                spawnSparks(outcome.mainImpactWorld, forward * -1.0f, 7);
            } else if (!outcome.armorShattered) {
                audio_.play3D("flesh_hit", outcome.mainImpactWorld, 0.85f);
            }

            totalZonesHit += static_cast<int>(rawPelletHits.size());
            totalFractures += static_cast<int>(res->fractures.size());
            if (!res->surfaceCues.empty()) {
                exposedLayerLabel = layerKindName(res->surfaceCues.back().exposedKind);
            }
            for (const auto& f : res->severedFragments) {
                if (f.isGib) ++totalGibs;
                else ++totalSevered;
            }
            for (const auto& h : enemyHits) {
                if (const auto zIt = activeProfile().zones.find(h.zoneId);
                    zIt != activeProfile().zones.end() && hitZoneNames.size() < 48) {
                    if (!hitZoneNames.empty()) hitZoneNames += ", ";
                    hitZoneNames += zIt->second.name;
                }
            }
        }

        // Shoot severed limbs & chunks lying on the floor:
        // Whole detached limbs (pieceKind==0) burst into 5 meat+bone chunks; gibs/shards get blasted!
        int floorLimbsShredded = 0;
        int floorChunksKicked = 0;
        if (!pieces_.empty()) {
            std::vector<bool> shredLimb(pieces_.size(), false);
            std::vector<render::float3> shredDir(pieces_.size(), forward);
            for (const auto& pr : pellets) {
                float bestT = pr.maxDist;
                int bestIdx = -1;
                for (std::size_t idx = 0; idx < pieces_.size(); ++idx) {
                    if (shredLimb[idx]) {
                        continue;
                    }
                    float hitT = 0.0f;
                    if (raySphereHit(eyePos, pr.dir, bestT, pieces_[idx].pos, pieces_[idx].hitRadius, hitT)) {
                        bestT = hitT;
                        bestIdx = static_cast<int>(idx);
                    }
                }
                if (bestIdx < 0) {
                    continue;
                }
                auto& pc = pieces_[static_cast<std::size_t>(bestIdx)];
                if (pc.pieceKind == 0) {
                    shredLimb[static_cast<std::size_t>(bestIdx)] = true;
                    shredDir[static_cast<std::size_t>(bestIdx)] = pr.dir;
                    ++floorLimbsShredded;
                } else {
                    const float impulse = isSlug ? 6.4f : 3.6f;
                    pc.vel += pr.dir * impulse + render::float3{
                        (float(shotRng_.below(2001)) - 1000.0f) * 0.0016f,
                        1.7f + float(shotRng_.below(1400)) * 0.0012f,
                        (float(shotRng_.below(2001)) - 1000.0f) * 0.0016f
                    };
                    pc.angVel = {
                        (float(shotRng_.below(2001)) - 1000.0f) * 0.015f,
                        (float(shotRng_.below(2001)) - 1000.0f) * 0.015f,
                        (float(shotRng_.below(2001)) - 1000.0f) * 0.015f
                    };
                    pc.settled = false;
                    ++floorChunksKicked;
                    if (pc.pieceKind == 2) {
                        spawnSparks(pc.pos, {0, 1, 0}, 5);
                        audio_.play3D("ricochet", pc.pos, 0.7f);
                    } else {
                        VividEnemyActor::spawnBloodBurst(pc.pos, pr.dir * -0.5f + render::float3{0, 0.7f, 0}, 10, particles_, shotRng_);
                        audio_.play3D("flesh_hit", pc.pos, 0.75f);
                    }
                }
            }
            if (floorLimbsShredded > 0) {
                struct ShredJob { render::float3 pos; render::float3 dir; };
                std::vector<ShredJob> jobs;
                std::vector<SeveredLimbPiece> remaining;
                remaining.reserve(pieces_.size());
                for (std::size_t idx = 0; idx < pieces_.size(); ++idx) {
                    if (shredLimb[idx]) {
                        jobs.push_back({pieces_[idx].pos, shredDir[idx]});
                    } else {
                        remaining.push_back(std::move(pieces_[idx]));
                    }
                }
                pieces_ = std::move(remaining);
                for (const auto& job : jobs) {
                    VividEnemyActor::spawnExtraMeatChunks(
                        job.pos + render::float3{0.0f, 0.06f, 0.0f},
                        job.dir * 3.4f + render::float3{0.0f, 2.0f, 0.0f},
                        5, pieces_, shotRng_);
                    VividEnemyActor::spawnBloodBurst(job.pos, {0.0f, 1.0f, 0.0f}, 24, particles_, shotRng_);
                    VividEnemyActor::spawnBloodPool(bloodPools_, {job.pos.x, 0.018f, job.pos.z}, 0.40f, shotRng_);
                    audio_.play3D("gib_splat", job.pos, 0.95f);
                }
            }
            smokeFloorPieceHits_ += floorLimbsShredded + floorChunksKicked;
            smokePeakPieces_ = std::max<std::size_t>(smokePeakPieces_, pieces_.size());
        }

        // Spawn wall/cover ricochet sparks when pellets strike cover instead of flesh or floor gore.
        if (totalZonesHit == 0 && floorLimbsShredded == 0 && floorChunksKicked == 0) {
            bool playedRicochet = false;
            for (const auto& pr : pellets) {
                if (pr.solidHit.hit) {
                    spawnSparks(pr.solidHit.point, pr.solidHit.normal, isSlug ? 8 : 3);
                    if (!playedRicochet) {
                        audio_.play3D("ricochet", pr.solidHit.point, pr.solidHit.metallic ? 0.85f : 0.45f);
                        playedRicochet = true;
                    }
                }
            }
            lastHitSummary_ = isSlug ? "SPAS-12 Slug: cover/miss" : "SPAS-12 Buckshot: cover/miss";
        } else if (totalZonesHit == 0) {
            lastHitSummary_ = std::string(isSlug ? "Slug" : "Buckshot") +
                " | Floor gore: shredded " + std::to_string(floorLimbsShredded) +
                " limb(s) into chunks, blasted " + std::to_string(floorChunksKicked) + " piece(s)";
        } else {
            smokeTotalHits_ += totalZonesHit;
            smokeTotalSevered_ += totalSevered + totalGibs;
            lastHitSummary_ = std::string(isSlug ? "Slug" : "Buckshot") +
                " | hits=" + std::to_string(totalZonesHit) +
                " [" + hitZoneNames + "]" +
                (exposedLayerLabel.empty() ? "" : (" | layer=" + exposedLayerLabel)) +
                (anyArmorShattered ? " [ARMOR SHATTERED]" : "") +
                " | frac=" + std::to_string(totalFractures) +
                " | sev=" + std::to_string(totalSevered) +
                " | gibs=" + std::to_string(totalGibs);
        }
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

    void detonateGrenade(const render::float3& center) {
        ++simTick_;
        audio_.play3D("blast_boom", center, 1.0f);
        blastFlashes_.push_back({center, 0.0f, 0.34f});
        spawnSparks(center + render::float3{0, 0.2f, 0}, {0, 1, 0}, 24);

        const CombatPose identityPose{{Fixed{}, Fixed{}, Fixed{}}, Fixed{}};
        int totalSev = 0;
        int totalGib = 0;
        for (auto& enemy : enemies_) {
            const float dist = render::length(enemy->worldPos() - center);
            if (dist > 5.0f) {
                continue;
            }
            const render::float3 blastLocal = enemy->bodyLocalPointFromWorld(center);
            const auto hits = AnatomyHitResolver::resolveBlastHits(
                activeProfile(), enemy->anatomyState(), identityPose,
                toFixedVec(blastLocal), policyMilli(4200),
                AnatomyDamageType::Explosive, 1650, 1800);
            if (!hits || hits->empty()) {
                continue;
            }
            const auto res = stepAnatomy(activeProfile(), enemy->anatomyState(), simTick_, *hits);
            if (!res) {
                continue;
            }
            const auto outcome = enemy->applyAnatomyOutcome(
                activeProfile(), *res, pieces_, particles_, bloodPools_, shotRng_);
            if (outcome.anyGib) {
                audio_.play3D("gib_splat", outcome.mainImpactWorld, 1.0f);
            } else if (outcome.anyCleanSever) {
                audio_.play3D("dismember", outcome.mainImpactWorld, 0.95f);
            }
            for (const auto& f : res->severedFragments) {
                if (f.isGib) ++totalGib;
                else ++totalSev;
            }
        }
        // Grenade shockwave also shreds intact floor limbs into chunks & launches nearby gore!
        if (!pieces_.empty()) {
            std::vector<render::float3> blastShredPos;
            std::vector<SeveredLimbPiece> kept;
            kept.reserve(pieces_.size());
            for (auto& pc : pieces_) {
                const render::float3 delta = pc.pos - center;
                const float d = render::length(delta);
                if (d < 4.5f) {
                    if (pc.pieceKind == 0) {
                        blastShredPos.push_back(pc.pos);
                        continue;
                    }
                    const render::float3 dir = d > 0.05f ? (delta * (1.0f / d)) : render::float3{0, 1, 0};
                    const float falloff = 1.0f - (d / 4.5f);
                    pc.vel += dir * (6.5f * falloff) + render::float3{0.0f, 3.8f * falloff + 1.0f, 0.0f};
                    pc.settled = false;
                }
                kept.push_back(std::move(pc));
            }
            pieces_ = std::move(kept);
            for (const auto& sp : blastShredPos) {
                const render::float3 dir = render::normalize(sp - center + render::float3{0.0f, 0.6f, 0.0f});
                VividEnemyActor::spawnExtraMeatChunks(sp, dir * 5.2f, 4, pieces_, shotRng_);
                VividEnemyActor::spawnBloodBurst(sp, dir, 18, particles_, shotRng_);
                ++totalGib;
            }
        }
        lastHitSummary_ = "Frag Grenade Blast | severed=" + std::to_string(totalSev) +
                          " | gibs=" + std::to_string(totalGib);
    }

    void updateGrenades(float dt) {
        for (auto it = grenades_.begin(); it != grenades_.end();) {
            it->fuseSec -= dt;
            it->vel.y -= 14.5f * dt;
            it->pos += it->vel * dt;
            bool bounced = false;
            level_.collideFragment(it->pos, it->vel, 0.08f, bounced);
            if (it->pos.y < 0.08f) {
                it->pos.y = 0.08f;
                it->vel.y = -it->vel.y * 0.42f;
                it->vel.x *= 0.72f;
                it->vel.z *= 0.72f;
                bounced = true;
            }
            if (bounced && render::length(it->vel) > 0.8f) {
                audio_.play3D("ricochet", it->pos, 0.45f, 0.8f);
            }
            if (it->fuseSec <= 0.0f) {
                const render::float3 c = it->pos;
                it = grenades_.erase(it);
                detonateGrenade(c);
            } else {
                ++it;
            }
        }
        for (auto& bf : blastFlashes_) {
            bf.age += dt;
        }
        std::erase_if(blastFlashes_, [](const BlastFlash& b) { return b.age >= b.maxAge; });
    }

    void updatePiecesAndParticles(float dt) {
        for (auto& piece : pieces_) {
            piece.age += dt;
            if (!piece.settled) {
                piece.vel.y -= 14.5f * dt;
                piece.pos += piece.vel * dt;
                piece.rot += piece.angVel * dt;

                bool wallBounce = false;
                level_.collideFragment(piece.pos, piece.vel, piece.restRadius, wallBounce);
                if (wallBounce && render::length(piece.vel) > 0.9f) {
                    audio_.play3D("limb_thud", piece.pos, 0.65f);
                }

                if (piece.pos.y <= piece.restRadius) {
                    piece.pos.y = piece.restRadius;
                    const float impactSpeed = std::abs(piece.vel.y);
                    if (!piece.playedImpactSound && impactSpeed > 0.6f) {
                        piece.playedImpactSound = true;
                        audio_.play3D("limb_thud", piece.pos, std::clamp(impactSpeed * 0.22f, 0.35f, 1.0f));
                    }
                    if (!piece.spawnedPool) {
                        piece.spawnedPool = true;
                        if (piece.pieceKind != 2) {
                            VividEnemyActor::spawnBloodPool(
                                bloodPools_, {piece.pos.x, 0.018f, piece.pos.z},
                                piece.pieceKind == 1 ? 0.28f : 0.42f, shotRng_);
                        }
                    }
                    piece.vel.y = -piece.vel.y * 0.26f;
                    piece.vel.x *= 0.58f;
                    piece.vel.z *= 0.58f;
                    piece.angVel = piece.angVel * 0.52f;
                    if (std::abs(piece.vel.y) < 0.28f &&
                        std::hypot(piece.vel.x, piece.vel.z) < 0.25f) {
                        piece.vel = {};
                        piece.angVel = {};
                        piece.settled = true;
                    }
                }
            }
        }

        // Blood pools slowly spread on the asphalt after impact.
        for (auto& pool : bloodPools_) {
            if (pool.currentRadius < pool.targetRadius) {
                pool.currentRadius = std::min(pool.targetRadius, pool.currentRadius + dt * 0.38f);
            }
        }

        for (auto& p : particles_) {
            p.age += dt;
            p.vel.y -= 11.5f * dt;
            p.pos += p.vel * dt;
            if (p.pos.y < 0.015f) {
                p.pos.y = 0.015f;
                p.vel = {};
            }
        }
        std::erase_if(particles_, [](const BloodParticle& p) { return p.age >= p.maxAge; });

        for (auto& s : sparks_) {
            s.age += dt;
            s.vel.y -= 9.5f * dt;
            s.pos += s.vel * dt;
        }
        std::erase_if(sparks_, [](const SparkParticle& s) { return s.age >= s.maxAge; });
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

        // Persistent spreading organic dark venous blood pools on the yard asphalt.
        for (const auto& pool : bloodPools_) {
            const mat4 xf = mat4::translate({pool.pos.x, pool.pos.y, pool.pos.z}) *
                            mat4::rotateY(pool.yaw) *
                            mat4::scale({pool.currentRadius, 1.0f, pool.currentRadius * 0.88f});
            renderer_.drawMesh(bloodPoolMesh_, xf, {0.16f, 0.005f, 0.006f, 1.0f}, 0, 0.14f, 0.0f);
        }

        // VIVID enemies (High PBR + draped hair + FaceController + FLESH vest / exposed ribs / bones).
        const EnemyOverlayMeshes overlays{
            &stumpFleshMesh_, &stumpBoneMesh_, &armorVestMesh_, &exposedRibsMesh_};
        for (auto& enemy : enemies_) {
            enemy->draw(renderer_, activeProfile(), overlays);
            if (showHitboxes_) {
                enemy->drawHitboxes(renderer_, activeProfile());
            }
        }

        // Persistent shootable severed 3D VIVID limbs, meat+bone gib chunks, and shattered FLESH armor plates!
        for (const auto& piece : pieces_) {
            const mat4 pieceWorld = mat4::translate(piece.pos) *
                                    mat4::rotateY(piece.rot.y) *
                                    mat4::rotateX(piece.rot.x) *
                                    mat4::rotateZ(piece.rot.z);
            if (piece.pieceKind == 0 && piece.bundle && piece.bundle->asset.head) {
                ModelDraw limbDraw;
                limbDraw.model = piece.bundle->asset.head.get();
                limbDraw.world = pieceWorld;
                limbDraw.nodeWorld = &piece.localNodeMatrices;
                limbDraw.materials = &piece.bundle->materials;
                limbDraw.nodeMaterial = &piece.nodeMaterials;
                if (!piece.nodeMask.empty()) {
                    limbDraw.nodeMask = &piece.nodeMask;
                }
                if (!piece.frozenPose.empty()) {
                    limbDraw.pose = &piece.frozenPose;
                }
                renderer_.drawModel(limbDraw);

                if (piece.includeHair && piece.bundle->asset.hair) {
                    ModelDraw hairDraw;
                    hairDraw.model = piece.bundle->asset.hair.get();
                    hairDraw.world = pieceWorld * piece.hairLocalMatrix;
                    renderer_.drawModel(hairDraw);
                }

                // Bloody flesh + clearly protruding white bone shaft on the severed end of the detached limb.
                const mat4 capXf = pieceWorld * mat4::translate(piece.cutCapLocalPos) *
                                   mat4::scale({piece.cutCapRadius * 0.88f, piece.cutCapRadius * 0.78f, piece.cutCapRadius * 0.88f});
                renderer_.drawMesh(stumpFleshMesh_, capXf, {0.42f, 0.015f, 0.015f, 1.0f}, 0, 0.22f, 0.0f);
                const mat4 boneXf = pieceWorld * mat4::translate(piece.cutCapLocalPos) *
                                    mat4::scale({piece.cutCapRadius * 0.34f, piece.cutCapRadius * 1.40f, piece.cutCapRadius * 0.34f});
                renderer_.drawMesh(stumpBoneMesh_, boneXf, {0.92f, 0.87f, 0.76f, 1.0f}, 0, 0.45f, 0.0f);
            } else if (piece.pieceKind == 2) {
                const mat4 shardXf = pieceWorld * mat4::scale(piece.gibScale);
                renderer_.drawMesh(armorShardMesh_, shardXf, {1.0f, 1.0f, 1.0f, 1.0f}, 0, 0.48f, 0.0f);
            } else {
                const mat4 gibXf = pieceWorld * mat4::scale(piece.gibScale);
                const std::size_t variant = static_cast<std::size_t>(piece.gibVariant) % gibMeshes_.size();
                renderer_.drawMesh(gibMeshes_[variant], gibXf, {1.0f, 1.0f, 1.0f, 1.0f}, 0, 0.28f, 0.0f);
            }
        }

        // Flying blood spray & cover ricochet sparks & grenades.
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
            drawHud(device, dt);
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

    void drawHud(gfx::Device& device, float dt) {
        ui_.newFrame(dt);

        const float w = platform::windowWidth();
        const float h = platform::windowHeight();
        auto* drawList = ImGui::GetForegroundDrawList();
        const ImVec2 center(w * 0.5f, h * 0.5f);

        // Tactical shotgun reticle in screen center
        const ImU32 reticleCol = input_.gameplayActive()
            ? IM_COL32(255, 224, 96, 230)
            : IM_COL32(200, 210, 220, 110);
        const float gap = 9.0f;
        const float arm = 12.0f;
        drawList->AddCircle(center, 20.0f, IM_COL32(255, 210, 90, input_.gameplayActive() ? 130 : 60), 24, 1.5f);
        drawList->AddLine({center.x - gap - arm, center.y}, {center.x - gap, center.y}, reticleCol, 2.0f);
        drawList->AddLine({center.x + gap, center.y}, {center.x + gap + arm, center.y}, reticleCol, 2.0f);
        drawList->AddLine({center.x, center.y - gap - arm}, {center.x, center.y - gap}, reticleCol, 2.0f);
        drawList->AddLine({center.x, center.y + gap}, {center.x, center.y + gap + arm}, reticleCol, 2.0f);

        // Top-left compact telemetry HUD (always visible, non-blocking)
        ImGui::SetNextWindowPos({14.0f, 14.0f}, ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.72f);
        if (ImGui::Begin("SPAS-12 Telemetry", nullptr,
                         ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar)) {
            ImGui::Text("AIVERSE Anatomy FPS | %s%s",
                        useFleshMode_ ? "FLESH (Multi-Layer)" : "Soldier of Fortune (Single-Layer)",
                        slowMo_ ? " [SLOW-MO 0.25x]" : "");
            if (infiniteAmmo_) {
                ImGui::Text("SPAS-12: INF shells | Enemies: %zu | Pieces on ground: %zu | Pools: %zu",
                            enemies_.size(), pieces_.size(), bloodPools_.size());
            } else {
                ImGui::Text("SPAS-12: %d / %d %s | Enemies: %zu | Pieces on ground: %zu",
                            weapon_.shells(), SpasWeaponView::kMagazineCapacity,
                            weapon_.reloading() ? "[RELOADING]" : "",
                            enemies_.size(), pieces_.size());
            }
            ImGui::TextColored({1.0f, 0.86f, 0.45f, 1.0f}, "%s", lastHitSummary_.c_str());
            ImGui::TextDisabled("LMB Buckshot | RMB Slug | G Grenade | R Reload | F5 +Enemy | Tab SoF/FLESH | Esc Menu");
        }
        ImGui::End();

        // Compact right-side Demo Control Menu (interactive when cursor is unlocked, collapsible anytime).
        ImGui::SetNextWindowPos({w - 322.0f, 14.0f}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({308.0f, 0.0f}, ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(input_.gameplayActive() ? 0.50f : 0.88f);
        menuRectValid_ = false;
        anyPopupOpen_ = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
        const bool menuOpen = ImGui::Begin("Demo Control Menu (Esc)", nullptr,
                                           ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
        {
            const ImVec2 winPos = ImGui::GetWindowPos();
            const ImVec2 winSize = ImGui::GetWindowSize();
            menuRectMin_ = winPos;
            menuRectMax_ = {winPos.x + winSize.x, winPos.y + winSize.y};
            menuRectValid_ = true;
        }
        if (menuOpen) {

            if (!input_.gameplayActive()) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.52f, 0.24f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.65f, 0.32f, 1.0f));
                if (ImGui::Button("PLAY / LOCK MOUSE (or Click 3D View)", {-1.0f, 34.0f})) {
                    setGameplayMode(true);
                }
                ImGui::PopStyleColor(2);
                ImGui::TextColored({1.0f, 0.86f, 0.42f, 1.0f}, "Cursor FREE - Click any menu control");
                ImGui::Separator();
            } else {
                ImGui::TextColored({0.55f, 0.95f, 0.62f, 1.0f}, "FPS Active - Press ESC for Cursor/Menu");
                ImGui::Separator();
            }

            // Anatomy profile toggle with clear visual difference description
            if (ImGui::RadioButton("Soldier of Fortune (1L)", !useFleshMode_)) {
                if (useFleshMode_) toggleAnatomyProfile(device);
            }
            ImGui::SameLine();
            if (ImGui::RadioButton("FLESH (Multi)", useFleshMode_)) {
                if (!useFleshMode_) toggleAnatomyProfile(device);
            }
            if (useFleshMode_) {
                ImGui::TextWrapped("FLESH: 4 layers (Chest Vest -> Skin -> Flesh -> Open-Fracture Bone -> Exposed Ribs -> Sever)");
            } else {
                ImGui::TextWrapped("SoF: 1-layer instant arcade dismemberment & point-blank gibs (no armor vest)");
            }

            ImGui::Separator();
            const bool realActorsActive = !enemies_.empty() && enemies_.front()->isSkinnedActor();
            ImGui::Text("VIVID Spawner (%s)", realActorsActive ? "VividActors CC0" : "Procedural");
            static const char* kArchetypeLabels[] = {
                "Random VIVID Actor", "Luca (Operative)", "Omar (Mercenary)",
                "Kofi (Bruiser)", "Mateo (Veteran)", "Iris (Specialist)", "Ama (Recon)"
            };
            int comboIdx = selectedArchetype_ + 1;
            if (ImGui::Combo("Character", &comboIdx, kArchetypeLabels, 7)) {
                selectedArchetype_ = comboIdx - 1;
            }
            if (ImGui::Button("+ Spawn 1 Enemy (F5)", {142.0f, 0.0f})) {
                spawnOneEnemy(device, false);
            }
            ImGui::SameLine();
            if (ImGui::Button("Reset to 1 (F6)", {134.0f, 0.0f})) {
                resetToSingleEnemy(device);
            }
            if (ImGui::Button("Clear Pieces & Blood (F7)", {-1.0f, 0.0f})) {
                clearPiecesAndBlood();
            }

            static const char* kBehaviors[] = {"Stand Still (Test)", "Patrol Yard", "Advance on Player"};
            int behIdx = static_cast<int>(enemyBehavior_);
            if (ImGui::Combo("AI Behavior", &behIdx, kBehaviors, 3)) {
                enemyBehavior_ = static_cast<EnemyBehaviorMode>(behIdx);
            }

            ImGui::Separator();
            ImGui::Text("Weapon, Test & Atmosphere");
            ImGui::Checkbox("Infinite Ammo", &infiniteAmmo_);
            ImGui::SameLine();
            ImGui::Checkbox("Hitboxes (H)", &showHitboxes_);
            ImGui::Checkbox("Slow-Mo 0.25x (T)", &slowMo_);
            ImGui::SameLine();
            if (ImGui::Button("Throw Grenade (G)")) {
                throwGrenade();
            }

            static const char* kAtmospheres[] = {"Daylight Yard (SoF)", "Golden Dusk", "Night Floodlights"};
            int atmIdx = static_cast<int>(atmosphere_);
            if (ImGui::Combo("Sky & Light", &atmIdx, kAtmospheres, 3)) {
                atmosphere_ = static_cast<YardAtmosphere>(atmIdx);
            }

            float vol = audio_.masterVolume();
            if (ImGui::SliderFloat("Sound Vol", &vol, 0.0f, 1.0f, "%.2f")) {
                audio_.setMasterVolume(vol);
            }
            bool muted = audio_.muted();
            if (ImGui::Checkbox("Mute Audio", &muted)) {
                audio_.setMuted(muted);
            }

            // Live zone damage inspector for the nearest VIVID enemy
            if (const VividEnemyActor* target = nearestEnemy()) {
                ImGui::Separator();
                ImGui::Text("Target: %s [%s%s]",
                            target->archetypeName(),
                            target->isObliterated() ? "OBLITERATED"
                                : (target->isDead() ? "DEAD" : (target->isCrawling() ? "CRAWL" : "ALIVE")),
                            (!target->isObliterated() && target->isDisarmed()) ? " DISARMED" : "");
                ImGui::Text("Move:%d%% | GripL:%d%% | GripR:%d%%",
                            target->locomotionMilli() / 10,
                            target->gripLMilli() / 10,
                            target->gripRMilli() / 10);
                if (ImGui::CollapsingHeader("Zone Integrity Inspector")) {
                    const auto& prof = activeProfile();
                    const auto& st = target->anatomyState();
                    for (const auto& [zid, zdef] : prof.zones) {
                        const auto it = st.zones.find(zid);
                        if (it == st.zones.end()) continue;
                        const auto& zs = it->second;
                        const char* status = "OK";
                        ImVec4 col{0.45f, 0.92f, 0.50f, 1.0f};
                        if (zs.gibbed) {
                            status = "GIBBED";
                            col = {0.95f, 0.22f, 0.22f, 1.0f};
                        } else if (zs.detached) {
                            status = "SEVERED";
                            col = {0.95f, 0.42f, 0.22f, 1.0f};
                        } else if (zs.fractured) {
                            status = "FRACTURED";
                            col = {1.0f, 0.78f, 0.25f, 1.0f};
                        } else if (zs.exposedLayerIndex > 0) {
                            status = "EXPOSED";
                            col = {1.0f, 0.88f, 0.45f, 1.0f};
                        }
                        const char* layerTag = "";
                        if (useFleshMode_ && zs.isAlive() && zs.exposedLayerIndex < zdef.layers.size()) {
                            switch (zdef.layers[zs.exposedLayerIndex].kind) {
                                case AnatomyLayerKind::Armor: layerTag = "ARMOR"; break;
                                case AnatomyLayerKind::Skin: layerTag = "SKIN"; break;
                                case AnatomyLayerKind::Flesh: layerTag = "FLESH"; break;
                                case AnatomyLayerKind::Bone: layerTag = "BONE"; break;
                                case AnatomyLayerKind::Internal: layerTag = "ORGAN"; break;
                                default: layerTag = "LAYER"; break;
                            }
                        }
                        int32_t curHp = 0;
                        for (int32_t v : zs.layerIntegrity) curHp += v;
                        if (layerTag[0] != '\0') {
                            ImGui::TextColored(col, "%-11s:%-8s [%-5s] (%d)", zdef.name.c_str(), status, layerTag, curHp);
                        } else {
                            ImGui::TextColored(col, "%-11s : %-9s (%d)", zdef.name.c_str(), status, curHp);
                        }
                    }
                }
            }
        }
        ImGui::End();

        ui_.render();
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
    std::vector<std::unique_ptr<VividEnemyActor>> enemies_;
    std::vector<SeveredLimbPiece> pieces_;
    std::vector<BloodParticle> particles_;
    std::vector<BloodPool> bloodPools_;
    std::vector<SparkParticle> sparks_;
    std::vector<ThrownGrenade> grenades_;
    std::vector<BlastFlash> blastFlashes_;

    render::Mesh stumpFleshMesh_{};
    render::Mesh stumpBoneMesh_{};
    render::Mesh armorVestMesh_{};
    render::Mesh exposedRibsMesh_{};
    render::Mesh armorShardMesh_{};
    std::array<render::Mesh, 3> gibMeshes_{};
    render::Mesh bloodMesh_{};
    render::Mesh bloodPoolMesh_{};
    render::Mesh sparkMesh_{};
    render::Mesh grenadeMesh_{};
    render::Mesh blastMesh_{};

    render::float3 playerPos_{0.0f, 0.0f, -6.4f};
    float playerYaw_ = 3.14159265f; // Facing +Z toward center yard & enemy #1
    float playerPitch_ = -0.02f;
    float walkSpeedRatio_ = 0.0f;
    float footstepTimer_ = 0.15f;
    double elapsedSec_ = 0.0;

    EnemyBehaviorMode enemyBehavior_ = EnemyBehaviorMode::StandTarget;
    YardAtmosphere atmosphere_ = YardAtmosphere::Daylight;
    int selectedArchetype_ = -1; // -1 = random VIVID DNA preset
    bool infiniteAmmo_ = false;
    bool showHitboxes_ = false;
    bool slowMo_ = false;

    uint32_t simTick_ = 0;
    uint32_t frameIndex_ = 0;
    uint32_t smokeExitFrame_ = 6;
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

std::string resolveRelativeDir(int argc,
                               char** argv,
                               const char* cliFlag,
                               const char* exeAdjacentSubdir,
                               const char* repoRelativeSubdir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (cliFlag) {
        for (int i = 1; i + 1 < argc; ++i) {
            if (std::string(argv[i]) == cliFlag && fs::is_directory(argv[i + 1], ec)) {
                return argv[i + 1];
            }
        }
    }
    const fs::path exeDir = platform::hostExecutablePath(argc > 0 ? argv[0] : "").parent_path();
    if (!exeDir.empty() && exeAdjacentSubdir) {
        const fs::path nextToExe = exeDir / exeAdjacentSubdir;
        if (fs::is_directory(nextToExe, ec)) {
            return nextToExe.string();
        }
    }
    const fs::path rel(repoRelativeSubdir);
    if (fs::is_directory(rel, ec)) {
        return rel.string();
    }
    const std::string engineDir = platform::resolveEngineDir("", argc > 0 ? argv[0] : "");
    if (!engineDir.empty()) {
        const fs::path candidate = fs::path(engineDir) / rel;
        if (fs::is_directory(candidate, ec)) {
            return candidate.string();
        }
    }
    return {};
}

std::string resolveUiFont(int argc, char** argv) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path exeDir = platform::hostExecutablePath(argc > 0 ? argv[0] : "").parent_path();
    if (!exeDir.empty() && fs::is_regular_file(exeDir / "ui.ttf", ec)) {
        return (exeDir / "ui.ttf").string();
    }
    const fs::path rel("engine/assets/fonts/ui.ttf");
    if (fs::is_regular_file(rel, ec)) {
        return rel.string();
    }
    const std::string engineDir = platform::resolveEngineDir("", argc > 0 ? argv[0] : "");
    if (!engineDir.empty() && fs::is_regular_file(fs::path(engineDir) / rel, ec)) {
        return (fs::path(engineDir) / rel).string();
    }
    return {};
}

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
        }
    }
    app.presetsDir = resolveRelativeDir(argc, argv, "--presets", "presets", "examples/libraries/mechanics/anatomy");
    app.stylesDir = resolveRelativeDir(argc, argv, "--styles", "styles", "engine/assets/building-styles");
    app.vividActorsDir = resolveRelativeDir(argc, argv, "--vivid-actors", "VividActors", "VividActors");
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
