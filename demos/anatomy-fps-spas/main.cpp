// Interactive 3D FPS demo showcasing AIVERSE::lib_anatomy_damage with a SPAS-12 shotgun
// against native VIVID 3D human figures (Soldier of Fortune / Dead Island 2 FLESH modes).
// All interactive controls route strictly through InputFlow; characters use vivid::generateHumanFigure.

#include "SpasInputController.h"
#include "SpasWeaponView.h"
#include "VividEnemyActor.h"
#include "engine/platform/EngineDir.h"
#include "engine/platform/Platform.h"
#include "engine/render/ImGuiLayer.h"
#include "engine/render/Renderer3D.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace aiverse;
using namespace aiverse::lib::mechanics;
using namespace aiverse::demo::anatomy_fps;

namespace {

class SpasAnatomyDemoApp final {
public:
    bool smokeMode = false;
    std::string presetsDir;

    bool initOk() const noexcept { return initOk_; }

    bool init(gfx::Device& device) {
        device_ = &device;
        if (!renderer_.init(device)) {
            std::cerr << "Failed to initialize Renderer3D\n";
            return false;
        }
        uiReady_ = ui_.init(device);

        try {
            sofProfile_ = AnatomyJsonReader::parseFile(presetsDir + "/humanoid_sof.json");
            fleshProfile_ = AnatomyJsonReader::parseFile(presetsDir + "/humanoid_flesh.json");
        } catch (const std::exception& ex) {
            std::cerr << "Failed to load anatomy presets: " << ex.what() << "\n";
            return false;
        }

        buildArenaGeometry(device);
        weapon_.init(device);
        spawnWave(device);

        if (!smokeMode) {
            input_.setGameplayActive(true);
        }
        initOk_ = true;
        return true;
    }

    void onEvent(const platform::Event& event) {
        const bool uiActive = uiReady_ && !input_.gameplayActive();
        const bool uiHandled = uiActive && ui_.handleEvent(event);
        const bool capturePointer = uiHandled || (uiActive && ui_.wantsMouse());
        const bool captureKeyboard = uiHandled || (uiActive && ui_.wantsKeyboard());
        input_.onPlatformEvent(event, capturePointer, captureKeyboard);
    }

    void frame(gfx::Device& device, double dtSec) {
        const float dt = std::clamp(static_cast<float>(dtSec), 0.001f, 0.05f);
        ++frameIndex_;

        if (smokeMode) {
            if (frameIndex_ == 2 && enemies_.size() >= 3) {
                // Aim directly at front-center enemy #2 head and fire SPAS-12 slug to verify dismemberment.
                const render::float3 target = enemies_[2]->worldPos() + render::float3{0.0f, 1.65f, 0.0f};
                const render::float3 eye{playerPos_.x, playerPos_.y + 1.62f, playerPos_.z};
                const render::float3 d = target - eye;
                playerYaw_ = std::atan2(-d.x, -d.z);
                playerPitch_ = std::atan2(d.y, std::hypot(d.x, d.z));
                if (weapon_.tryFire(true)) {
                    fireShotgun(true);
                }
            } else if (frameIndex_ == 3 && enemies_.size() >= 3) {
                useFleshMode_ = true;
                resetEnemiesOnly();
                const render::float3 target = enemies_[2]->worldPos() + render::float3{0.0f, 1.65f, 0.0f};
                const render::float3 eye{playerPos_.x, playerPos_.y + 1.62f, playerPos_.z};
                const render::float3 d = target - eye;
                playerYaw_ = std::atan2(-d.x, -d.z);
                playerPitch_ = std::atan2(d.y, std::hypot(d.x, d.z));
                weapon_.forceReadyForSmoke();
                if (weapon_.tryFire(false)) {
                    fireShotgun(false);
                }
            } else if (frameIndex_ >= 4) {
                std::cout << "[anatomy-fps-spas] smoke PASS: enemies=" << enemies_.size()
                          << " hits=" << smokeTotalHits_
                          << " severCount=" << smokeTotalSevered_
                          << " peakFragments=" << smokePeakFragments_
                          << " particles=" << particles_.size() << "\n";
                platform::requestQuit();
                return;
            }
        }

        const SpasInputFrame controls = input_.sample(dt);
        if (controls.togglePause) {
            input_.setGameplayActive(!input_.gameplayActive());
        }
        if (controls.toggleProfile) {
            useFleshMode_ = !useFleshMode_;
            resetEnemiesOnly();
            lastHitSummary_ = useFleshMode_
                ? "Switched to Dead Island 2 FLESH multi-layer profile"
                : "Switched to Soldier of Fortune single-layer profile";
        }
        if (controls.respawnWave) {
            resetEnemiesOnly();
            lastHitSummary_ = "Respawned wave of 5 VIVID enemies";
        }
        if (controls.reload) {
            weapon_.startReload();
        }

        updateCameraAndMovement(dt, controls);
        weapon_.update(dt, walkSpeedRatio_);

        if (controls.fireBuckshot && weapon_.tryFire(false)) {
            fireShotgun(false);
        } else if (controls.fireSlug && weapon_.tryFire(true)) {
            fireShotgun(true);
        }

        for (auto& enemy : enemies_) {
            enemy->update(dt, playerPos_);
        }
        updateFragmentsAndBlood(dt);

        renderScene(device, dt);
    }

    void shutdown() {
        if (!device_) {
            return;
        }
        (void)device_->waitForResourceIdle();
        for (auto& enemy : enemies_) {
            enemy->shutdown(*device_);
        }
        enemies_.clear();
        weapon_.shutdown(*device_);
        destroyMesh(floorMesh_);
        destroyMesh(wallMesh_);
        destroyMesh(stumpMesh_);
        destroyMesh(limbMesh_);
        destroyMesh(headMesh_);
        destroyMesh(bloodMesh_);
        if (uiReady_) {
            ui_.shutdown();
        }
        renderer_.shutdown();
        device_ = nullptr;
    }

private:
    const AnatomyProfileDef& activeProfile() const noexcept {
        return useFleshMode_ ? fleshProfile_ : sofProfile_;
    }

    void destroyMesh(render::Mesh& m) {
        if (m.vb.valid()) device_->destroyBuffer(m.vb);
        if (m.ib.valid()) device_->destroyBuffer(m.ib);
        m = {};
    }

    void buildArenaGeometry(gfx::Device& device) {
        using namespace render;
        // Concrete shooting range floor + lane stripes.
        MeshBuilder floor;
        floor.color(rgba(74, 78, 84)).box({0.0f, -0.10f, 0.0f}, {28.0f, 0.20f, 34.0f});
        floor.color(rgba(185, 160, 75)).box({0.0f, 0.005f, 3.5f}, {14.0f, 0.01f, 0.12f});
        floor.color(rgba(185, 160, 75)).box({0.0f, 0.005f, 7.5f}, {14.0f, 0.01f, 0.12f});
        floorMesh_ = floor.upload(device);

        // Tactical warehouse walls & cover blocks.
        MeshBuilder walls;
        walls.color(rgba(58, 62, 68)).box({0.0f, 2.2f, -15.0f}, {28.0f, 4.4f, 0.6f});
        walls.color(rgba(58, 62, 68)).box({0.0f, 2.2f, 15.0f}, {28.0f, 4.4f, 0.6f});
        walls.color(rgba(66, 70, 76)).box({-13.5f, 2.2f, 0.0f}, {0.6f, 4.4f, 30.0f});
        walls.color(rgba(66, 70, 76)).box({13.5f, 2.2f, 0.0f}, {0.6f, 4.4f, 30.0f});
        walls.color(rgba(96, 84, 72)).box({-4.5f, 0.6f, 5.0f}, {1.6f, 1.2f, 0.8f});
        walls.color(rgba(96, 84, 72)).box({4.5f, 0.6f, 6.5f}, {1.6f, 1.2f, 0.8f});
        wallMesh_ = walls.upload(device);

        MeshBuilder stump;
        stump.color(rgba(255, 255, 255)).sphere({0, 0, 0}, 1.0f, 10, 12);
        stumpMesh_ = stump.upload(device);

        MeshBuilder limb;
        limb.color(rgba(255, 255, 255)).cylinder({0, -0.5f, 0}, 0.5f, 1.0f, 10, true);
        limbMesh_ = limb.upload(device);

        MeshBuilder head;
        head.color(rgba(255, 255, 255)).sphere({0, 0, 0}, 1.0f, 12, 16);
        headMesh_ = head.upload(device);

        MeshBuilder blood;
        blood.color(rgba(255, 255, 255)).sphere({0, 0, 0}, 1.0f, 6, 8);
        bloodMesh_ = blood.upload(device);
    }

    void spawnWave(gfx::Device& device) {
        enemies_.clear();
        fragments_.clear();
        particles_.clear();

        struct SpawnSlot {
            render::float3 pos;
            vivid::HumanFigureOutfit outfit;
            float height;
        };
        const SpawnSlot slots[5] = {
            {{-3.4f, 0.0f, 4.2f}, {{0.22f, 0.25f, 0.18f}, {0.10f, 0.11f, 0.09f}, {0.05f, 0.04f, 0.03f}}, 1.74f},
            {{-1.3f, 0.0f, 5.8f}, {{0.16f, 0.20f, 0.28f}, {0.09f, 0.10f, 0.12f}, {0.04f, 0.04f, 0.04f}}, 1.78f},
            {{ 0.8f, 0.0f, 3.6f}, {{0.30f, 0.16f, 0.14f}, {0.11f, 0.10f, 0.10f}, {0.05f, 0.04f, 0.03f}}, 1.70f},
            {{ 2.9f, 0.0f, 6.4f}, {{0.18f, 0.24f, 0.26f}, {0.08f, 0.09f, 0.11f}, {0.04f, 0.04f, 0.04f}}, 1.82f},
            {{ 0.0f, 0.0f, 9.2f}, {{0.24f, 0.22f, 0.16f}, {0.10f, 0.09f, 0.08f}, {0.05f, 0.04f, 0.03f}}, 1.76f}
        };

        for (int i = 0; i < 5; ++i) {
            vivid::HumanDNA dna;
            dna.anatomy.heightMeters = slots[i].height;
            auto enemy = std::make_unique<VividEnemyActor>();
            if (enemy->init(device, activeProfile(), dna, slots[i].outfit,
                            slots[i].pos, 3.14159265f, 100 + static_cast<uint64_t>(i) * 17)) {
                enemies_.push_back(std::move(enemy));
            }
        }
    }

    void resetEnemiesOnly() {
        fragments_.clear();
        particles_.clear();
        const render::float3 positions[5] = {
            {-3.4f, 0.0f, 4.2f}, {-1.3f, 0.0f, 5.8f}, {0.8f, 0.0f, 3.6f},
            {2.9f, 0.0f, 6.4f}, {0.0f, 0.0f, 9.2f}
        };
        for (std::size_t i = 0; i < enemies_.size(); ++i) {
            enemies_[i]->resetForNewWave(
                activeProfile(), positions[i % 5], 3.14159265f, 200 + i * 31 + simTick_);
        }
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
            const float moveSpeed = 4.6f;
            playerPos_.x = std::clamp(playerPos_.x + wish.x * moveSpeed * dt, -12.0f, 12.0f);
            playerPos_.z = std::clamp(playerPos_.z + wish.z * moveSpeed * dt, -13.0f, 13.0f);
            walkSpeedRatio_ = 1.0f;
        } else {
            walkSpeedRatio_ = 0.0f;
        }
    }

    render::quat cameraRotation() const noexcept {
        return render::quat::axisAngle({0, 1, 0}, playerYaw_) *
               render::quat::axisAngle({1, 0, 0}, playerPitch_);
    }

    void fireShotgun(bool isSlug) {
        ++simTick_;
        const render::float3 eyePos{playerPos_.x, playerPos_.y + 1.62f, playerPos_.z};
        const render::quat camRot = cameraRotation();
        const render::float3 forward = camRot.rotate({0, 0, -1});
        const render::float3 right = camRot.rotate({1, 0, 0});
        const render::float3 up = camRot.rotate({0, 1, 0});

        const int pelletCount = isSlug ? 1 : 9;
        const float spreadAngle = isSlug ? 0.0f : 0.062f;
        const int32_t pelletPower = isSlug ? 950 : 210;
        const uint32_t penetrations = 2u;

        int totalZonesHit = 0;
        int totalFractures = 0;
        int totalSevered = 0;
        int totalGibs = 0;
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

        for (auto& enemy : enemies_) {
            const CombatPose enemyPose = enemy->combatPose();
            std::vector<AnatomyHitInput> enemyHits;

            const auto toFixedVec = [](render::float3 v) -> Vec3 {
                return {
                    Fixed::fromRatio(static_cast<int64_t>(std::round(v.x * 1000.0f)), 1000),
                    Fixed::fromRatio(static_cast<int64_t>(std::round(v.y * 1000.0f)), 1000),
                    Fixed::fromRatio(static_cast<int64_t>(std::round(v.z * 1000.0f)), 1000)
                };
            };

            const Vec3 rayOrigin = toFixedVec(eyePos);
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
                const Vec3 rayEnd = toFixedVec(eyePos + dir * 24.0f);

                const auto resolved = AnatomyHitResolver::resolveRayHits(
                    activeProfile(), enemy->anatomyState(), enemyPose,
                    rayOrigin, rayEnd, AnatomyDamageType::Ballistic,
                    pelletPower, penetrations, 300, isSlug ? 1600 : 1100);
                if (resolved) {
                    for (const auto& h : *resolved) {
                        enemyHits.push_back(h);
                    }
                }
            }

            // Close-range SPAS-12 buckshot blast shockwave (< 3.8 m) for brutal SoF gibs!
            if (!isSlug && !enemyHits.empty()) {
                const float dist = render::length(enemy->worldPos() - playerPos_);
                if (dist < 3.8f) {
                    const auto blast = AnatomyHitResolver::resolveBlastHits(
                        activeProfile(), enemy->anatomyState(), enemyPose,
                        toFixedVec(eyePos + forward * (dist * 0.92f)),
                        policyMilli(480), AnatomyDamageType::Explosive, 900, 1800);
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
            enemy->applyAnatomyOutcome(activeProfile(), *res, fragments_, particles_, shotRng_);
            smokePeakFragments_ = std::max<std::size_t>(smokePeakFragments_, fragments_.size());

            totalZonesHit += static_cast<int>(enemyHits.size());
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

        if (totalZonesHit == 0) {
            lastHitSummary_ = isSlug ? "SPAS-12 Slug: miss" : "SPAS-12 Buckshot: miss";
        } else {
            smokeTotalHits_ += totalZonesHit;
            smokeTotalSevered_ += totalSevered + totalGibs;
            lastHitSummary_ = std::string(isSlug ? "Slug" : "Buckshot") +
                " | hits=" + std::to_string(totalZonesHit) +
                " [" + hitZoneNames + "]" +
                (exposedLayerLabel.empty() ? "" : (" | layer=" + exposedLayerLabel)) +
                " | frac=" + std::to_string(totalFractures) +
                " | sev=" + std::to_string(totalSevered) +
                " | gibs=" + std::to_string(totalGibs);
        }
    }

    void updateFragmentsAndBlood(float dt) {
        for (auto& frag : fragments_) {
            frag.age += dt;
            if (frag.pos.y > 0.08f || frag.vel.y > 0.0f) {
                frag.vel.y -= 14.5f * dt;
                frag.pos += frag.vel * dt;
                frag.rot += frag.angVel * dt;
                if (frag.pos.y < 0.08f) {
                    frag.pos.y = 0.08f;
                    frag.vel.y = -frag.vel.y * 0.28f;
                    frag.vel.x *= 0.62f;
                    frag.vel.z *= 0.62f;
                    frag.angVel = frag.angVel * 0.55f;
                    if (std::abs(frag.vel.y) < 0.25f) {
                        frag.vel = {};
                        frag.angVel = {};
                    }
                }
            }
        }

        for (auto& p : particles_) {
            p.age += dt;
            p.vel.y -= 11.0f * dt;
            p.pos += p.vel * dt;
            if (p.pos.y < 0.02f) {
                p.pos.y = 0.02f;
                p.vel = {};
            }
        }
        std::erase_if(particles_, [](const BloodParticle& p) { return p.age >= p.maxAge; });
    }

    void renderScene(gfx::Device& device, float dt) {
        using namespace render;
        Camera3D cam;
        cam.zNear = 0.08f;
        cam.zFar = 120.0f;
        cam.fovY = 1.15f;
        const float3 eyePos{playerPos_.x, playerPos_.y + 1.62f, playerPos_.z};
        const quat camRot = cameraRotation();
        cam.setPose(eyePos, camRot);

        renderer_.beginScene(cam, platform::framebufferWidth(), platform::framebufferHeight());
        renderer_.drawMesh(floorMesh_, mat4::identity(), {1, 1, 1, 1}, 0, 0.1f, 0.0f);
        renderer_.drawMesh(wallMesh_, mat4::identity(), {1, 1, 1, 1}, 0, 0.12f, 0.0f);

        for (auto& enemy : enemies_) {
            enemy->draw(renderer_, stumpMesh_);
        }

        for (const auto& frag : fragments_) {
            const mat4 xf = mat4::translate(frag.pos) *
                            mat4::rotateY(frag.rot.y) *
                            mat4::rotateX(frag.rot.x) *
                            mat4::scale(frag.scale);
            const float4 color = frag.isGib
                ? float4{0.58f, 0.03f, 0.03f, 1.0f}
                : (frag.isHead ? float4{0.76f, 0.58f, 0.48f, 1.0f}
                               : float4{0.48f, 0.14f, 0.12f, 1.0f});
            renderer_.drawMesh(frag.isHead ? headMesh_ : limbMesh_, xf, color, 0, 0.25f, 0.0f);
        }

        for (const auto& p : particles_) {
            const mat4 xf = mat4::translate(p.pos) * mat4::scale({p.size, p.size, p.size});
            renderer_.drawMesh(bloodMesh_, xf, {0.62f, 0.02f, 0.02f, 1.0f}, 0, 0.1f, 0.0f);
        }

        weapon_.draw(renderer_, eyePos, camRot);

        gfx::PassDesc pass;
        pass.clearColor[0] = 0.08f;
        pass.clearColor[1] = 0.10f;
        pass.clearColor[2] = 0.13f;
        renderer_.render(pass);

        if (uiReady_) {
            drawHud(dt);
        }
        device.endPass();
    }

    void drawHud(float dt) {
        ui_.newFrame(dt);

        const float w = platform::windowWidth();
        const float h = platform::windowHeight();
        auto* drawList = ImGui::GetForegroundDrawList();
        const ImVec2 center(w * 0.5f, h * 0.5f);
        const ImU32 reticleCol = IM_COL32(255, 220, 90, 220);
        const float gap = 10.0f;
        const float arm = 12.0f;
        drawList->AddCircle(center, 22.0f, IM_COL32(255, 200, 80, 120), 24, 1.5f);
        drawList->AddLine({center.x - gap - arm, center.y}, {center.x - gap, center.y}, reticleCol, 2.0f);
        drawList->AddLine({center.x + gap, center.y}, {center.x + gap + arm, center.y}, reticleCol, 2.0f);
        drawList->AddLine({center.x, center.y - gap - arm}, {center.x, center.y - gap}, reticleCol, 2.0f);
        drawList->AddLine({center.x, center.y + gap}, {center.x, center.y + gap + arm}, reticleCol, 2.0f);

        ImGui::SetNextWindowPos({16.0f, 16.0f}, ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.72f);
        if (ImGui::Begin("AIVERSE Anatomy FPS - SPAS-12", nullptr,
                         ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoResize)) {
            ImGui::Text("Profile: %s",
                        useFleshMode_ ? "Dead Island 2 FLESH (Multi-Layer)"
                                      : "Soldier of Fortune (Single-Layer)");
            ImGui::Text("SPAS-12 Shells: %d / %d %s",
                        weapon_.shells(), SpasWeaponView::kMagazineCapacity,
                        weapon_.reloading() ? "[RELOADING]" : "");
            ImGui::Separator();
            ImGui::Text("Last shot: %s", lastHitSummary_.c_str());
            ImGui::Separator();
            for (std::size_t i = 0; i < enemies_.size(); ++i) {
                const auto& e = enemies_[i];
                ImGui::Text("Enemy #%zu: %s%s | Move:%d%% | GripL:%d%% | GripR:%d%%",
                            i + 1,
                            e->isDead() ? "DEAD" : (e->isCrawling() ? "CRAWLING" : "ACTIVE"),
                            e->isDisarmed() ? " [DISARMED]" : "",
                            e->locomotionMilli() / 10,
                            e->gripLMilli() / 10,
                            e->gripRMilli() / 10);
            }
            ImGui::Separator();
            ImGui::Text("WASD Move | Mouse Look | LMB Buckshot | RMB Slug | R Reload");
            ImGui::Text("Tab Toggle SoF/FLESH | F5 Respawn Wave | Esc Pause/Cursor");
            if (!input_.gameplayActive()) {
                if (ImGui::Button("Resume Shooting (Lock Mouse)")) {
                    input_.setGameplayActive(true);
                }
            }
        }
        ImGui::End();
        ui_.render();
    }

    gfx::Device* device_ = nullptr;
    render::Renderer3D renderer_;
    render::ImGuiLayer ui_;
    bool uiReady_ = false;

    SpasInputController input_;
    SpasWeaponView weapon_;
    AnatomyProfileDef sofProfile_;
    AnatomyProfileDef fleshProfile_;
    bool useFleshMode_ = false; // Starts in Soldier of Fortune mode as requested.

    std::vector<std::unique_ptr<VividEnemyActor>> enemies_;
    std::vector<FlyingFragment> fragments_;
    std::vector<BloodParticle> particles_;

    render::Mesh floorMesh_{};
    render::Mesh wallMesh_{};
    render::Mesh stumpMesh_{};
    render::Mesh limbMesh_{};
    render::Mesh headMesh_{};
    render::Mesh bloodMesh_{};

    render::float3 playerPos_{0.0f, 0.0f, -1.5f};
    float playerYaw_ = 3.14159265f; // Facing +Z toward the 5 enemies.
    float playerPitch_ = -0.04f;
    float walkSpeedRatio_ = 0.0f;
    uint32_t simTick_ = 0;
    uint32_t frameIndex_ = 0;
    int smokeTotalHits_ = 0;
    int smokeTotalSevered_ = 0;
    std::size_t smokePeakFragments_ = 0;
    bool initOk_ = false;
    Random shotRng_{2026};
    std::string lastHitSummary_ = "Aim at limbs/head and fire (LMB Buckshot, RMB Slug)";

public:
    int smokeTotalHits() const noexcept { return smokeTotalHits_; }
    int smokeTotalSevered() const noexcept { return smokeTotalSevered_; }
};

std::string resolvePresetsDirectory(int argc, char** argv) {
    namespace fs = std::filesystem;
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string(argv[i]) == "--presets") {
            return argv[i + 1];
        }
    }
    const fs::path rel("examples/libraries/mechanics/anatomy");
    std::error_code ec;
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
    return rel.string();
}

} // namespace

int aiverseMain(int argc, char** argv) {
    SpasAnatomyDemoApp app;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--smoke") {
            app.smokeMode = true;
        }
    }
    app.presetsDir = resolvePresetsDirectory(argc, argv);

    platform::AppConfig cfg;
    cfg.title = "AIVERSE — Anatomy Dismemberment FPS Demo (SPAS-12 / VIVID)";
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
        return 1;
    }
    if (app.smokeMode && (app.smokeTotalHits() <= 0 || app.smokeTotalSevered() <= 0)) {
        std::cerr << "[anatomy-fps-spas] smoke FAIL: hits=" << app.smokeTotalHits()
                  << " severed=" << app.smokeTotalSevered() << "\n";
        return 2;
    }
    return rc;
}
