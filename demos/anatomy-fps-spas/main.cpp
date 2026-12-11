// AIVERSE Schism Showcase Range — Multi-Archetype Anatomy Damage, Mesh Fracture & 5-Weapon Armory Demo.
// Orchestrates all Wave 1 + Wave 2 modular headers cleanly with strict canonical InputFlow control,
// startup pipeline prewarming, nonblocking GPU resource retirement, and hard-asserted smoke QA.

#include "DemoSceneRenderer.h"
#include "DemoSceneState.h"
#include "FractureMeshAdapter.h"
#include "RangeTargetSpawner.h"
#include "SchismPhysicsWorld.h"
#include "SofArenaLevel.h"
#include "SpasArmoryController.h"
#include "SpasAudioSystem.h"
#include "SpasBallistics.h"
#include "SpasDemoPaths.h"
#include "SpasInputController.h"
#include "SpasSmokeRunner.h"
#include "engine/platform/Platform.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

namespace {

using namespace aiverse;
using namespace aiverse::demo::anatomy_fps;

class SpasAnatomyDemoApp final {
public:
    DemoCliOptions cli;
    bool explicitWeaponModel = false;

    bool initOk() const noexcept { return initOk_; }
    const std::string& lastInitError() const noexcept { return initError_; }
    bool smokePassed() const noexcept { return smoke_.done() && smoke_.passed(); }
    const std::string& smokeFailureReason() const noexcept { return smoke_.failureReason(); }

    bool init(gfx::Device& device) {
        device_ = &device;
        if (!sceneRenderer_.init(device, cli.uiFontPath, initError_)) {
            return false;
        }

        RangeTargetSpawner::loadProfilesWithFallback(cli.presetsDir, profiles_);
        cfg_.gore.reactionMode = cli.initialReaction;
        cfg_.enemyBehavior = cli.initialBehavior;
        cfg_.spawnTargetKind = cli.initialTarget;
        cfg_.activeWeapon = cli.initialWeapon;
        RangeTargetSpawner::applyPresetDefaults(cli.initialPreset, cfg_.gore, profiles_);

        level_.init(device, cli.stylesDir);
        physWorld_.init(level_);
        world_.mocapLib.loadFromDir(cli.mocapDir);

        armory_.init(device, cli.weaponModelPath, explicitWeaponModel);
        armory_.selectWeapon(cfg_.activeWeapon);
        (void)audio_.init(cli.smokeMode);

        playerPos_ = RangeBayLayout::kPlayerStart;
        playerYaw_ = 3.14159265f;
        playerPitch_ = -0.04f;

        if (cli.initialShowcaseLineup) {
            RangeTargetSpawner::spawnShowcaseLineup(
                device, &sceneRenderer_.renderer(), sceneRenderer_.materialBank(),
                physWorld_, retirement_, level_, profiles_, cli, cfg_,
                playerPos_, world_, rng_, telemetry_);
        } else {
            RangeTargetSpawner::spawnTarget(
                cfg_.spawnTargetKind, device, sceneRenderer_.materialBank(),
                physWorld_, retirement_, level_, profiles_, cli, cfg_,
                playerPos_, world_, rng_, telemetry_, true);
        }

        sceneRenderer_.warmStartupPipelines(level_, armory_, world_);
        input_.setGameplayActive(false);
        initOk_ = true;
        return true;
    }

    void onEvent(const platform::Event& event) {
        if (event.type == platform::EventType::QuitRequested) {
            platform::requestQuit();
            return;
        }
        bool uiPointer = false;
        bool uiKeyboard = false;
        if (sceneRenderer_.uiReady() && !input_.gameplayActive()) {
            const bool insideMenu = menuRectValid_ &&
                event.x >= menuRectMin_.x && event.x <= menuRectMax_.x &&
                event.y >= menuRectMin_.y && event.y <= menuRectMax_.y;
            const bool wantsMouse = anyPopupOpen_ || insideMenu;
            sceneRenderer_.ui().handleEvent(event);
            uiPointer = wantsMouse;
            uiKeyboard = sceneRenderer_.ui().wantsKeyboard();
        }
        input_.onPlatformEvent(event, uiPointer, uiKeyboard);
    }

    void frame(gfx::Device& device, double dtSec) {
        if (!initOk_) return;
        const float rawDt = static_cast<float>(std::clamp(dtSec, 0.001, 0.05));
        const float simDt = cfg_.slowMo ? (rawDt * 0.25f) : rawDt;
        elapsedSec_ += static_cast<double>(rawDt);
        ++telemetry_.frameIndex;
        ++telemetry_.simTick;

        const SpasInputFrame controls = input_.sample(rawDt);
        handleInput(device, controls, rawDt, simDt);

        if (cli.smokeMode) {
            SmokeHostHooks hooks{
                device, sceneRenderer_, level_, physWorld_, retirement_, profiles_,
                cli, cfg_, armory_, world_, rng_, telemetry_,
                playerPos_, playerYaw_, playerPitch_,
                [this](bool active) { input_.setGameplayActive(active); },
                [this, &device](ArmoryWeaponKind w) { executeWeaponFire(device, w); },
                [this](bool shortLob) { launchGrenade(shortLob); }
            };
            smoke_.step(hooks);
        }

        const render::float3 eyePos{playerPos_.x, playerPos_.y + 1.62f, playerPos_.z};
        const render::quat camRot = cameraRotation();

        const ArmoryAudioCues armoryCues = armory_.update(simDt, walkSpeedRatio_, eyePos, camRot);
        if (armoryCues.playPumpRack) audio_.play2D("pump_rack", 0.72f);
        if (armoryCues.playReloadShell) audio_.play2D("reload_shell", 0.58f);
        if (armoryCues.playMagReload) audio_.play2D("mag_reload", 0.65f);

        stepSimulation(simDt, eyePos, camRot);
        renderAndApplyHud(device, rawDt, camRot);
    }

    void shutdown() {
        if (!device_) return;
        device_->waitForResourceIdle();
        RangeTargetSpawner::clearAllTargets(
            *device_, &sceneRenderer_.renderer(), physWorld_, retirement_, world_);
        retirement_.drainOnShutdown(*device_);
        for (auto& b : world_.bundleRegistry) {
            if (b) {
                if (b->asset.head) render::releaseModel(*device_, *b->asset.head);
                if (b->asset.hair) render::releaseModel(*device_, *b->asset.hair);
            }
        }
        world_.bundleRegistry.clear();
        world_.bundleCache.clear();
        armory_.shutdown(*device_);
        level_.shutdown(*device_);
        physWorld_.shutdown();
        audio_.shutdown();
        sceneRenderer_.shutdown(*device_);
        device_ = nullptr;
    }

private:
    render::quat cameraRotation() const noexcept {
        return render::quat::axisAngle({0.0f, 1.0f, 0.0f}, playerYaw_) *
               render::quat::axisAngle({1.0f, 0.0f, 0.0f}, playerPitch_);
    }

    SpasBallisticsWorld makeBallisticsWorld(gfx::Device& device) {
        return SpasBallisticsWorld{
            device, &sceneRenderer_.renderer(), sceneRenderer_.materialBank(),
            retirement_, profiles_, cfg_.gore, physWorld_, level_, audio_,
            world_.splatters, world_.humanoids, world_.mechs, world_.spiders, world_.props,
            world_.pieces, world_.particles, world_.bloodPools, world_.sparks,
            world_.grenades, world_.blastFlashes, rng_, telemetry_
        };
    }

    void executeWeaponFire(gfx::Device& device, ArmoryWeaponKind weapon) {
        const render::float3 eyePos{playerPos_.x, playerPos_.y + 1.62f, playerPos_.z};
        const render::quat camRot = cameraRotation();
        if (!armory_.tryFire(weapon, cfg_.infiniteAmmo, eyePos, camRot)) {
            if (!armory_.reloading() && armory_.currentAmmo() == 0) {
                audio_.play2D("dry_fire", 0.65f);
            }
            return;
        }
        if (weapon == ArmoryWeaponKind::FragGrenade) {
            launchGrenade(false);
            return;
        }
        SpasBallisticsWorld bw = makeBallisticsWorld(device);
        if (weapon == ArmoryWeaponKind::SchismSlicer) {
            SpasBallistics::fireSlicer(bw, armory_.buildSlicerQuery(eyePos, camRot));
        } else {
            SpasBallistics::fireBallisticWeapon(bw, playerPos_, camRot, weapon);
        }
    }

    void launchGrenade(bool shortLob) {
        const render::float3 eyePos{playerPos_.x, playerPos_.y + 1.62f, playerPos_.z};
        const render::quat camRot = cameraRotation();
        const render::float3 fwd = render::normalize(camRot.rotate({0.0f, 0.0f, -1.0f}));
        const float speed = shortLob ? 6.4f : 11.8f;
        const float lift = shortLob ? 2.4f : 3.6f;
        world_.grenades.push_back({
            eyePos + fwd * 0.55f,
            fwd * speed + render::float3{0.0f, lift, 0.0f},
            shortLob ? 0.95f : 1.15f
        });
        audio_.play2D("pin_pull", 0.62f);
        telemetry_.lastHitSummary = shortLob ? "M67 Grenade short lobbed..." : "M67 Grenade thrown...";
    }

    void handleInput(gfx::Device& device, const SpasInputFrame& c, float rawDt, float simDt) {
        if (c.togglePause) {
            input_.setGameplayActive(!input_.gameplayActive());
        } else if (c.engageViewport && !input_.gameplayActive()) {
            input_.setGameplayActive(true);
        }

        if (c.selectWeapon >= 0 && c.selectWeapon < kArmoryWeaponCount) {
            cfg_.activeWeapon = static_cast<ArmoryWeaponKind>(c.selectWeapon);
            armory_.selectWeapon(cfg_.activeWeapon);
        }
        if (std::abs(c.wheelDelta) > 0.01f) {
            if (cfg_.activeWeapon == ArmoryWeaponKind::SchismSlicer) {
                armory_.rotateSlicerAngleDeg(c.wheelDelta * 15.0f);
                audio_.play2D("slicer_rotate", 0.45f);
            } else {
                armory_.cycleWeapon(c.wheelDelta > 0.0f ? -1 : 1);
                cfg_.activeWeapon = armory_.activeWeapon();
            }
        }
        if (cfg_.activeWeapon == ArmoryWeaponKind::SchismSlicer && std::abs(c.cutPlaneRotateAxis) > 0.01f) {
            armory_.rotateSlicerAngleDeg(c.cutPlaneRotateAxis * 90.0f * rawDt);
        }
        if (c.toggleSlowMo) cfg_.slowMo = !cfg_.slowMo;
        if (c.toggleHitboxes) cfg_.showHitboxes = !cfg_.showHitboxes;

        if (c.toggleProfile) {
            const auto next = (cfg_.gore.preset == DamageRealismPreset::RealisticTactical)
                ? DamageRealismPreset::DeepWoundsFlesh
                : ((cfg_.gore.preset == DamageRealismPreset::DeepWoundsFlesh)
                    ? DamageRealismPreset::ArcadeSof
                    : DamageRealismPreset::RealisticTactical);
            RangeTargetSpawner::applyPresetDefaults(next, cfg_.gore, profiles_);
            for (std::size_t i = 0; i < world_.humanoids.size(); ++i) {
                world_.humanoids[i]->resetAnatomy(profiles_.humanoidEffective, 500u + i * 37u + telemetry_.simTick, &device);
            }
            telemetry_.lastHitSummary = std::string("Preset switched -> ") + presetLabel(next);
        }
        if (c.cycleTargetType) {
            const int nextIdx = (static_cast<int>(cfg_.spawnTargetKind) + 1) % 5;
            cfg_.spawnTargetKind = static_cast<RangeTargetKind>(nextIdx);
            telemetry_.lastHitSummary = std::string("Spawn archetype -> ") +
                rangeTargetKindLabel(cfg_.spawnTargetKind) + " (press F5 to spawn)";
        }
        if (c.spawnEnemy) {
            RangeTargetSpawner::spawnTarget(
                cfg_.spawnTargetKind, device, sceneRenderer_.materialBank(),
                physWorld_, retirement_, level_, profiles_, cli, cfg_,
                playerPos_, world_, rng_, telemetry_, false);
        }
        if (c.spawnShowcaseLineup) {
            RangeTargetSpawner::spawnShowcaseLineup(
                device, &sceneRenderer_.renderer(), sceneRenderer_.materialBank(),
                physWorld_, retirement_, level_, profiles_, cli, cfg_,
                playerPos_, world_, rng_, telemetry_);
        }
        if (c.resetScene) {
            RangeTargetSpawner::clearAllTargets(
                device, &sceneRenderer_.renderer(), physWorld_, retirement_, world_);
            RangeTargetSpawner::spawnTarget(
                cfg_.spawnTargetKind, device, sceneRenderer_.materialBank(),
                physWorld_, retirement_, level_, profiles_, cli, cfg_,
                playerPos_, world_, rng_, telemetry_, true);
        }
        if (c.clearGore) {
            RangeTargetSpawner::clearDebrisAndBlood(
                device, &sceneRenderer_.renderer(), physWorld_, retirement_, world_, telemetry_);
        }
        if (c.reload && armory_.startReload()) {
            audio_.play2D(cfg_.activeWeapon == ArmoryWeaponKind::TacticalCarbine ? "mag_reload" : "reload_shell", 0.65f);
        }
        if (c.throwGrenade) {
            launchGrenade(false);
        }

        armory_.setAdsActive(input_.gameplayActive() && c.secondaryHeld);

        walkSpeedRatio_ = 0.0f;
        if (input_.gameplayActive()) {
            playerYaw_ -= c.lookDeltaX * 0.0023f;
            playerPitch_ = std::clamp(playerPitch_ - c.lookDeltaY * 0.0023f, -1.25f, 1.25f);
            const render::float3 fwd{-std::sin(playerYaw_), 0.0f, -std::cos(playerYaw_)};
            const render::float3 right{std::cos(playerYaw_), 0.0f, -std::sin(playerYaw_)};
            render::float3 wish = fwd * c.moveForward + right * c.moveRight;
            const float len = std::hypot(wish.x, wish.z);
            if (len > 0.01f) {
                wish.x /= len;
                wish.z /= len;
                const float speed = armory_.adsActive() ? 2.6f : 4.6f;
                playerPos_ = level_.clampAndSlideXZ(playerPos_ + wish * (speed * simDt), 0.42f);
                walkSpeedRatio_ = std::min(1.0f, len);
                footstepTimer_ -= rawDt;
                if (footstepTimer_ <= 0.0f) {
                    audio_.play2D("footstep", 0.30f);
                    footstepTimer_ = armory_.adsActive() ? 0.56f : 0.40f;
                }
            }
            if (c.primaryFire) {
                executeWeaponFire(device, cfg_.activeWeapon);
            } else if (c.secondaryAction) {
                if (cfg_.activeWeapon == ArmoryWeaponKind::SchismSlicer) {
                    armory_.snapSlicerAngle45();
                    audio_.play2D("slicer_rotate", 0.55f);
                } else if (cfg_.activeWeapon == ArmoryWeaponKind::FragGrenade) {
                    const render::float3 eyePos{playerPos_.x, playerPos_.y + 1.62f, playerPos_.z};
                    if (armory_.tryFire(ArmoryWeaponKind::FragGrenade, cfg_.infiniteAmmo, eyePos, cameraRotation())) {
                        launchGrenade(true);
                    }
                }
            }
        }
    }

    void stepSimulation(float simDt, const render::float3& eyePos, const render::quat& camRot) {
        physWorld_.step(simDt);
        auto slideFn = [this](const render::float3& p, float r) { return level_.clampAndSlideXZ(p, r); };
        for (auto& h : world_.humanoids) {
            if (h) {
                h->update(simDt, playerPos_, cfg_.enemyBehavior, cfg_.gore.reactionMode,
                          &physWorld_, slideFn, world_.bloodPools, rng_);
            }
        }
        for (auto& m : world_.mechs) {
            if (m) m->update(simDt, playerPos_, cfg_.enemyBehavior, &physWorld_, slideFn);
        }
        for (auto& s : world_.spiders) {
            if (s) s->update(simDt, playerPos_, cfg_.enemyBehavior, &physWorld_, slideFn);
        }
        for (auto& p : world_.props) {
            if (p) p->update();
        }
        SpasBallisticsWorld bw = makeBallisticsWorld(*device_);
        SpasBallistics::updateGrenades(bw, simDt);
        SpasBallistics::updatePiecesAndParticles(bw, simDt);
        audio_.update(simDt, eyePos,
                      render::normalize(camRot.rotate({0.0f, 0.0f, -1.0f})),
                      render::normalize(camRot.rotate({0.0f, 1.0f, 0.0f})));
    }

    void renderAndApplyHud(gfx::Device& device, float rawDt, const render::quat& camRot) {
        SpasHudState hud;
        hud.infiniteAmmo = cfg_.infiniteAmmo;
        hud.showHitboxes = cfg_.showHitboxes;
        hud.slowMo = cfg_.slowMo;
        hud.gore = cfg_.gore;
        hud.selectedArchetype = cfg_.selectedVividArchetype;
        hud.enemyBehavior = cfg_.enemyBehavior;
        hud.atmosphere = cfg_.atmosphere;
        hud.activeWeapon = cfg_.activeWeapon;
        hud.spawnTargetKind = cfg_.spawnTargetKind;

        const SpasHudOutput out = sceneRenderer_.renderFrame(
            device, rawDt, elapsedSec_, playerPos_, camRot, level_, armory_,
            profiles_, cfg_, input_.gameplayActive(), physWorld_, retirement_,
            world_, audio_, telemetry_, hud);

        cfg_.infiniteAmmo = hud.infiniteAmmo;
        cfg_.showHitboxes = hud.showHitboxes;
        cfg_.slowMo = hud.slowMo;
        cfg_.gore = hud.gore;
        cfg_.selectedVividArchetype = hud.selectedArchetype;
        cfg_.enemyBehavior = hud.enemyBehavior;
        cfg_.atmosphere = hud.atmosphere;
        cfg_.spawnTargetKind = hud.spawnTargetKind;
        menuRectValid_ = out.menuRectValid;
        anyPopupOpen_ = out.anyPopupOpen;
        menuRectMin_ = out.menuRectMin;
        menuRectMax_ = out.menuRectMax;

        if (out.enterGameplay) input_.setGameplayActive(true);
        if (out.weaponChanged) {
            cfg_.activeWeapon = hud.activeWeapon;
            armory_.selectWeapon(cfg_.activeWeapon);
        }
        if (out.presetChanged) {
            RangeTargetSpawner::applyPresetDefaults(cfg_.gore.preset, cfg_.gore, profiles_);
            for (std::size_t i = 0; i < world_.humanoids.size(); ++i) {
                world_.humanoids[i]->resetAnatomy(profiles_.humanoidEffective, 500u + i * 37u + telemetry_.simTick, &device);
            }
        } else if (out.armorToggleChanged) {
            RangeTargetSpawner::rebuildEffectiveHumanoidProfile(cfg_.gore, profiles_);
            for (std::size_t i = 0; i < world_.humanoids.size(); ++i) {
                world_.humanoids[i]->resetAnatomy(profiles_.humanoidEffective, 500u + i * 37u + telemetry_.simTick, &device);
            }
        } else if (out.goreConfigChanged) {
            RangeTargetSpawner::rebuildEffectiveHumanoidProfile(cfg_.gore, profiles_);
        }
        if (out.spawnEnemy) {
            RangeTargetSpawner::spawnTarget(
                cfg_.spawnTargetKind, device, sceneRenderer_.materialBank(),
                physWorld_, retirement_, level_, profiles_, cli, cfg_,
                playerPos_, world_, rng_, telemetry_, false);
        }
        if (out.spawnShowcaseLineup) {
            RangeTargetSpawner::spawnShowcaseLineup(
                device, &sceneRenderer_.renderer(), sceneRenderer_.materialBank(),
                physWorld_, retirement_, level_, profiles_, cli, cfg_,
                playerPos_, world_, rng_, telemetry_);
        }
        if (out.resetScene) {
            RangeTargetSpawner::clearAllTargets(
                device, &sceneRenderer_.renderer(), physWorld_, retirement_, world_);
            RangeTargetSpawner::spawnTarget(
                cfg_.spawnTargetKind, device, sceneRenderer_.materialBank(),
                physWorld_, retirement_, level_, profiles_, cli, cfg_,
                playerPos_, world_, rng_, telemetry_, true);
        }
        if (out.clearGore) {
            RangeTargetSpawner::clearDebrisAndBlood(
                device, &sceneRenderer_.renderer(), physWorld_, retirement_, world_, telemetry_);
        }
        if (out.throwGrenade) launchGrenade(false);
    }

    gfx::Device* device_ = nullptr;
    DemoWorldConfig cfg_{};
    DemoRuntimeTelemetry telemetry_{};
    SchismProfileSet profiles_{};
    DemoSceneRenderer sceneRenderer_;
    SpasInputController input_;
    SpasArmoryController armory_;
    SofArenaLevel level_;
    SchismPhysicsWorld physWorld_;
    SchismGpuRetirementManager retirement_;
    SpasAudioSystem audio_;
    RangeWorldEntities world_;
    SpasSmokeRunner smoke_;
    Random rng_{2026};

    render::float3 playerPos_{RangeBayLayout::kPlayerStart};
    float playerYaw_ = 3.14159265f;
    float playerPitch_ = -0.04f;
    float walkSpeedRatio_ = 0.0f;
    float footstepTimer_ = 0.0f;
    double elapsedSec_ = 0.0;
    bool initOk_ = false;
    bool menuRectValid_ = false;
    bool anyPopupOpen_ = false;
    ImVec2 menuRectMin_{0.0f, 0.0f};
    ImVec2 menuRectMax_{0.0f, 0.0f};
    std::string initError_;
};

} // namespace

int aiverseMain(int argc, char** argv) {
    SpasAnatomyDemoApp app;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--smoke") {
            app.cli.smokeMode = true;
        } else if (arg == "--smoke-settle") {
            app.cli.smokeMode = true;
            app.cli.smokeExitFrame = 48u;
        } else if (arg == "--smoke-scenario" && i + 1 < argc) {
            app.cli.smokeMode = true;
            app.cli.smokeScenario = argv[++i];
            app.cli.smokeExitFrame = SpasSmokeRunner::defaultExitFrameForScenario(app.cli.smokeScenario);
        } else if (arg == "--preset" && i + 1 < argc) {
            const std::string p = argv[++i];
            if (p == "flesh") app.cli.initialPreset = DamageRealismPreset::DeepWoundsFlesh;
            else if (p == "sof") app.cli.initialPreset = DamageRealismPreset::ArcadeSof;
            else app.cli.initialPreset = DamageRealismPreset::RealisticTactical;
        } else if (arg == "--reaction" && i + 1 < argc) {
            const std::string r = argv[++i];
            if (r == "ik") app.cli.initialReaction = EnemyReactionMode::BiomechanicalIK;
            else if (r == "ragdoll") app.cli.initialReaction = EnemyReactionMode::FullBox3DRagdoll;
            else if (r == "clips") app.cli.initialReaction = EnemyReactionMode::ClipsOnly;
            else app.cli.initialReaction = EnemyReactionMode::HybridIkRagdoll;
        } else if (arg == "--vivid-actor" && i + 1 < argc) {
            app.cli.customActorFile = argv[++i];
        } else if (arg == "--behavior" && i + 1 < argc) {
            const std::string b = argv[++i];
            if (b == "patrol") app.cli.initialBehavior = EnemyBehaviorMode::PatrolYard;
            else if (b == "advance") app.cli.initialBehavior = EnemyBehaviorMode::AdvanceToPlayer;
            else app.cli.initialBehavior = EnemyBehaviorMode::StandTarget;
        } else if (arg == "--target" && i + 1 < argc) {
            const std::string t = argv[++i];
            if (t == "mech") app.cli.initialTarget = RangeTargetKind::CombatMech;
            else if (t == "spider") app.cli.initialTarget = RangeTargetKind::SpiderArachnid;
            else if (t == "glass") app.cli.initialTarget = RangeTargetKind::GlassPaneProp;
            else if (t == "wall") app.cli.initialTarget = RangeTargetKind::ConcreteWallProp;
            else if (t == "showcase") app.cli.initialShowcaseLineup = true;
            else app.cli.initialTarget = RangeTargetKind::HumanoidVivid;
        } else if (arg == "--weapon" && i + 1 < argc) {
            const std::string w = argv[++i];
            if (w == "carbine") app.cli.initialWeapon = ArmoryWeaponKind::TacticalCarbine;
            else if (w == "slug") app.cli.initialWeapon = ArmoryWeaponKind::SpasSlug;
            else if (w == "grenade") app.cli.initialWeapon = ArmoryWeaponKind::FragGrenade;
            else if (w == "slicer") app.cli.initialWeapon = ArmoryWeaponKind::SchismSlicer;
            else app.cli.initialWeapon = ArmoryWeaponKind::SpasBuckshot;
        } else if (arg == "--weapon-model" && i + 1 < argc) {
            app.explicitWeaponModel = true;
            ++i;
        }
    }
    app.cli.presetsDir = resolveRelativeDir(argc, argv, "--presets", "presets", "examples/libraries/mechanics/anatomy");
    app.cli.stylesDir = resolveRelativeDir(argc, argv, "--styles", "styles", "engine/assets/building-styles");
    app.cli.vividActorsDir = resolveRelativeDir(argc, argv, "--vivid-actors", "VividActors", "VividActors");
    app.cli.mocapDir = resolveRelativeDir(argc, argv, "--mocap-dir", "mocap", "mocap");
    app.cli.weaponModelPath = resolveRelativeFile(argc, argv, "--weapon-model", "models/spas12.glb", "models/spas12.glb");
    app.cli.uiFontPath = resolveUiFont(argc, argv);

    platform::AppConfig cfg;
    cfg.title = "AIVERSE — Schism Showcase Range (5-Weapon Armory, Multi-Archetype Anatomy & Mesh Fracture)";
    cfg.width = 1280;
    cfg.height = 720;

    platform::AppCallbacks cb;
    cb.init = [&](gfx::Device& dev) {
        if (!app.init(dev)) platform::requestQuit();
    };
    cb.event = [&](const platform::Event& e) { app.onEvent(e); };
    cb.frame = [&](gfx::Device& dev, double dt) { app.frame(dev, dt); };
    cb.shutdown = [&]() { app.shutdown(); };

    const int rc = platform::run(cfg, cb);
    if (!app.initOk()) {
#if defined(_WIN32)
        if (!app.cli.smokeMode) {
            const std::string msg = app.lastInitError().empty()
                ? "Failed to initialize AIVERSE Schism Showcase Range."
                : app.lastInitError();
            MessageBoxA(nullptr, msg.c_str(), "AIVERSE Schism Showcase Range — Startup Error", MB_OK | MB_ICONERROR);
        }
#endif
        return 1;
    }
    if (app.cli.smokeMode && !app.smokePassed()) {
        std::cerr << "[anatomy-fps-spas] smoke FAIL: " << app.smokeFailureReason() << "\n";
        return 2;
    }
    return rc;
}
