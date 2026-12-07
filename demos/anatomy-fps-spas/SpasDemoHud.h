#pragma once
// ImGui HUD, tactical shotgun reticle, pause-only Demo Control Menu, and
// 14-zone Anatomy Integrity Inspector for the SPAS-12 FPS demo.

#include "SofArenaLevel.h"
#include "SpasAudioSystem.h"
#include "SpasWeaponView.h"
#include "VividEnemyActor.h"
#include "engine/platform/Platform.h"
#include "engine/render/ImGuiLayer.h"
#include "imgui.h"
#include <cstddef>
#include <string>

namespace aiverse::demo::anatomy_fps {

struct SpasHudState {
    bool gameplayActive = false;
    bool useFleshMode = false;
    bool infiniteAmmo = false;
    bool showHitboxes = false;
    bool slowMo = false;
    bool pointBlankBlast = false;
    int selectedArchetype = -1;
    EnemyBehaviorMode enemyBehavior = EnemyBehaviorMode::StandTarget;
    YardAtmosphere atmosphere = YardAtmosphere::Daylight;
    int shells = 0;
    bool reloading = false;
    bool realActorsActive = false;
    bool realMocapActive = false;
    bool realWeaponModel = false;
    std::size_t enemyCount = 0;
    std::size_t pieceCount = 0;
    std::size_t poolCount = 0;
    const std::string* lastHitSummary = nullptr;
    const lib::mechanics::AnatomyProfileDef* activeProfile = nullptr;
    const VividEnemyActor* nearestEnemy = nullptr;
    SpasAudioSystem* audio = nullptr;
};

struct SpasHudOutput {
    bool enterGameplay = false;
    bool toggleProfile = false;
    bool spawnEnemy = false;
    bool resetScene = false;
    bool clearGore = false;
    bool throwGrenade = false;
    bool menuRectValid = false;
    bool anyPopupOpen = false;
    ImVec2 menuRectMin{0.0f, 0.0f};
    ImVec2 menuRectMax{0.0f, 0.0f};
};

inline SpasHudOutput drawSpasDemoHud(render::ImGuiLayer& ui,
                                     float dt,
                                     SpasHudState& state) {
    using namespace lib::mechanics;
    SpasHudOutput out;
    ui.newFrame(dt);

    const float w = platform::windowWidth();
    const float h = platform::windowHeight();
    auto* drawList = ImGui::GetForegroundDrawList();
    const ImVec2 center(w * 0.5f, h * 0.5f);

    // Tactical shotgun reticle in screen center.
    const ImU32 reticleCol = state.gameplayActive
        ? IM_COL32(255, 224, 96, 230)
        : IM_COL32(200, 210, 220, 110);
    const float gap = 9.0f;
    const float arm = 12.0f;
    drawList->AddCircle(center, 20.0f, IM_COL32(255, 210, 90, state.gameplayActive ? 130 : 60), 24, 1.5f);
    drawList->AddLine({center.x - gap - arm, center.y}, {center.x - gap, center.y}, reticleCol, 2.0f);
    drawList->AddLine({center.x + gap, center.y}, {center.x + gap + arm, center.y}, reticleCol, 2.0f);
    drawList->AddLine({center.x, center.y - gap - arm}, {center.x, center.y - gap}, reticleCol, 2.0f);
    drawList->AddLine({center.x, center.y + gap}, {center.x, center.y + gap + arm}, reticleCol, 2.0f);

    // Top-left compact telemetry HUD (always visible, non-blocking).
    ImGui::SetNextWindowPos({14.0f, 14.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.72f);
    if (ImGui::Begin("SPAS-12 Telemetry", nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::Text("AIVERSE Anatomy FPS | %s%s",
                    state.useFleshMode ? "FLESH (Multi-Layer)" : "Soldier of Fortune (Single-Layer)",
                    state.slowMo ? " [SLOW-MO 0.25x]" : "");
        if (state.infiniteAmmo) {
            ImGui::Text("SPAS-12: INF shells | Enemies: %zu | Pieces on ground: %zu | Pools: %zu",
                        state.enemyCount, state.pieceCount, state.poolCount);
        } else {
            ImGui::Text("SPAS-12: %d / %d %s | Enemies: %zu | Pieces on ground: %zu",
                        state.shells, SpasWeaponView::kMagazineCapacity,
                        state.reloading ? "[RELOADING]" : "",
                        state.enemyCount, state.pieceCount);
        }
        if (state.lastHitSummary) {
            ImGui::TextColored({1.0f, 0.86f, 0.45f, 1.0f}, "%s", state.lastHitSummary->c_str());
        }
        ImGui::TextDisabled("LMB Buckshot | RMB Slug | G Grenade | R Reload | F5 +Enemy | Tab SoF/FLESH | Esc Menu");
    }
    ImGui::End();

    // Hide the right-side Demo Control Menu while actively aiming in FPS mode so the
    // right quarter of the viewport stays unobstructed; press Esc to open the full menu.
    out.menuRectValid = false;
    out.anyPopupOpen = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    if (state.gameplayActive) {
        ImGui::SetNextWindowPos({w - 194.0f, 14.0f}, ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.55f);
        if (ImGui::Begin("FPS Menu Hint", nullptr,
                         ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
                         ImGuiWindowFlags_NoInputs)) {
            ImGui::TextColored({0.55f, 0.95f, 0.62f, 1.0f}, "ESC: Pause / Menu");
        }
        ImGui::End();
        ui.render();
        return out;
    }

    // Compact right-side Demo Control Menu (shown only when cursor is free / paused).
    ImGui::SetNextWindowPos({w - 322.0f, 14.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({308.0f, 0.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.88f);
    const bool menuOpen = ImGui::Begin("Demo Control Menu (Esc)", nullptr,
                                       ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    {
        const ImVec2 winPos = ImGui::GetWindowPos();
        const ImVec2 winSize = ImGui::GetWindowSize();
        out.menuRectMin = winPos;
        out.menuRectMax = {winPos.x + winSize.x, winPos.y + winSize.y};
        out.menuRectValid = true;
    }
    if (menuOpen) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.52f, 0.24f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.65f, 0.32f, 1.0f));
        if (ImGui::Button("PLAY / LOCK MOUSE (or Click 3D View)", {-1.0f, 34.0f})) {
            out.enterGameplay = true;
        }
        ImGui::PopStyleColor(2);
        ImGui::TextColored({1.0f, 0.86f, 0.42f, 1.0f}, "Cursor FREE - Click any menu control");
        ImGui::Separator();

        if (ImGui::RadioButton("Soldier of Fortune (1L)", !state.useFleshMode)) {
            if (state.useFleshMode) out.toggleProfile = true;
        }
        ImGui::SameLine();
        if (ImGui::RadioButton("FLESH (Multi)", state.useFleshMode)) {
            if (!state.useFleshMode) out.toggleProfile = true;
        }
        if (state.useFleshMode) {
            ImGui::TextWrapped("FLESH: 4 layers (Chest Vest -> Skin -> Flesh -> Open-Fracture Bone -> Exposed Ribs -> Sever)");
        } else {
            ImGui::TextWrapped("SoF: 1-layer instant arcade dismemberment & point-blank gibs (no armor vest)");
        }

        ImGui::Separator();
        ImGui::Text("VIVID: %s | Anim: %s",
                    state.realActorsActive ? "VividActors" : "Procedural",
                    state.realMocapActive ? "CMU BVH" : "Procedural");
        ImGui::TextDisabled("Weapon: %s", state.realWeaponModel ? "SPAS-12 PBR GLB" : "SPAS-12 Procedural");

        static const char* kArchetypeLabels[] = {
            "Random VIVID Actor", "Luca (Operative)", "Omar (Mercenary)",
            "Kofi (Bruiser)", "Mateo (Veteran)", "Iris (Specialist)", "Ama (Recon)"
        };
        int comboIdx = state.selectedArchetype + 1;
        if (ImGui::Combo("Character", &comboIdx, kArchetypeLabels, 7)) {
            state.selectedArchetype = comboIdx - 1;
        }
        if (ImGui::Button("+ Spawn 1 Enemy (F5)", {142.0f, 0.0f})) out.spawnEnemy = true;
        ImGui::SameLine();
        if (ImGui::Button("Reset to 1 (F6)", {134.0f, 0.0f})) out.resetScene = true;
        if (ImGui::Button("Clear Pieces & Blood (F7)", {-1.0f, 0.0f})) out.clearGore = true;

        static const char* kBehaviors[] = {"Stand Still (Test)", "Patrol Yard", "Advance on Player"};
        int behIdx = static_cast<int>(state.enemyBehavior);
        if (ImGui::Combo("AI Behavior", &behIdx, kBehaviors, 3)) {
            state.enemyBehavior = static_cast<EnemyBehaviorMode>(behIdx);
        }

        ImGui::Separator();
        ImGui::Text("Weapon, Test & Atmosphere");
        ImGui::Checkbox("Infinite Ammo", &state.infiniteAmmo);
        ImGui::SameLine();
        ImGui::Checkbox("Hitboxes (H)", &state.showHitboxes);
        ImGui::Checkbox("Slow-Mo 0.25x (T)", &state.slowMo);
        ImGui::SameLine();
        if (ImGui::Button("Throw Grenade (G)")) out.throwGrenade = true;
        ImGui::Checkbox("Point-Blank Shock Blast (<3.5m)", &state.pointBlankBlast);

        static const char* kAtmospheres[] = {"Daylight Yard (SoF)", "Golden Dusk", "Night Floodlights"};
        int atmIdx = static_cast<int>(state.atmosphere);
        if (ImGui::Combo("Sky & Light", &atmIdx, kAtmospheres, 3)) {
            state.atmosphere = static_cast<YardAtmosphere>(atmIdx);
        }

        if (state.audio) {
            float vol = state.audio->masterVolume();
            if (ImGui::SliderFloat("Sound Vol", &vol, 0.0f, 1.0f, "%.2f")) {
                state.audio->setMasterVolume(vol);
            }
            bool muted = state.audio->muted();
            if (ImGui::Checkbox("Mute Audio", &muted)) {
                state.audio->setMuted(muted);
            }
        }

        if (state.nearestEnemy && state.activeProfile) {
            const VividEnemyActor* target = state.nearestEnemy;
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
                const auto& st = target->anatomyState();
                for (const auto& [zid, zdef] : state.activeProfile->zones) {
                    const auto it = st.zones.find(zid);
                    if (it == st.zones.end()) continue;
                    const auto& zs = it->second;
                    const char* status = "OK";
                    ImVec4 col{0.45f, 0.92f, 0.50f, 1.0f};
                    if (zs.gibbed) { status = "GIBBED"; col = {0.95f, 0.22f, 0.22f, 1.0f}; }
                    else if (zs.detached) { status = "SEVERED"; col = {0.95f, 0.42f, 0.22f, 1.0f}; }
                    else if (zs.fractured) { status = "FRACTURED"; col = {1.0f, 0.78f, 0.25f, 1.0f}; }
                    else if (zs.exposedLayerIndex > 0) { status = "EXPOSED"; col = {1.0f, 0.88f, 0.45f, 1.0f}; }
                    const char* layerTag = "";
                    if (state.useFleshMode && zs.isAlive() && zs.exposedLayerIndex < zdef.layers.size()) {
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

    ui.render();
    return out;
}

} // namespace aiverse::demo::anatomy_fps
