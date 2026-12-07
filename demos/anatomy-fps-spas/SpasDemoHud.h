#pragma once
// ImGui HUD, tactical reticle, pause-only Demo Control Menu (with realism presets,
// weapons, gore/cutout tuning, 4 reaction/physics modes), and 14-zone Anatomy Inspector.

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
    bool infiniteAmmo = false;
    bool showHitboxes = false;
    bool slowMo = false;
    DemoGoreSettings gore{};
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
    bool presetChanged = false;
    bool goreConfigChanged = false;
    bool armorToggleChanged = false;
    bool spawnEnemy = false;
    bool resetScene = false;
    bool clearGore = false;
    bool throwGrenade = false;
    bool menuRectValid = false;
    bool anyPopupOpen = false;
    ImVec2 menuRectMin{0.0f, 0.0f};
    ImVec2 menuRectMax{0.0f, 0.0f};
};

inline const char* presetLabel(DamageRealismPreset p) noexcept {
    switch (p) {
        case DamageRealismPreset::RealisticTactical: return "Realistic Tactical (TLOU2/RE2)";
        case DamageRealismPreset::DeepWoundsFlesh:   return "Deep Wounds / FLESH (L4D2/DI2)";
        case DamageRealismPreset::ArcadeSof:         return "Arcade Brutal (SoF)";
    }
    return "Realistic Tactical";
}

inline const char* weaponLabel(DemoWeaponKind w) noexcept {
    switch (w) {
        case DemoWeaponKind::TacticalCarbine: return "[1] 5.56 Carbine (Neat Holes)";
        case DemoWeaponKind::SpasBuckshot:    return "[2] SPAS-12 Buckshot";
        case DemoWeaponKind::SpasSlug:        return "[3] SPAS-12 Heavy Slug";
        case DemoWeaponKind::FragGrenade:     return "[4] Frag Grenade";
    }
    return "SPAS-12";
}

inline const char* reactionLabel(EnemyReactionMode r) noexcept {
    switch (r) {
        case EnemyReactionMode::HybridIkRagdoll:  return "Hybrid: IK -> Box3D Ragdoll";
        case EnemyReactionMode::BiomechanicalIK:  return "Biomechanical IK + Limp";
        case EnemyReactionMode::FullBox3DRagdoll: return "Full Box3D Ragdoll";
        case EnemyReactionMode::ClipsOnly:        return "Clips / Stagger Only";
    }
    return "Hybrid";
}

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

    // Weapon-aware tactical reticle (tight dot for Carbine/Slug, spread ring for Buckshot).
    const ImU32 reticleCol = state.gameplayActive
        ? IM_COL32(255, 224, 96, 230)
        : IM_COL32(200, 210, 220, 110);
    const bool tightReticle = (state.gore.weapon == DemoWeaponKind::TacticalCarbine ||
                               state.gore.weapon == DemoWeaponKind::SpasSlug);
    const float gap = tightReticle ? 5.0f : 10.0f;
    const float arm = tightReticle ? 9.0f : 12.0f;
    if (!tightReticle) {
        drawList->AddCircle(center, 22.0f, IM_COL32(255, 210, 90, state.gameplayActive ? 130 : 60), 24, 1.4f);
    } else {
        drawList->AddCircleFilled(center, 2.0f, reticleCol, 12);
    }
    drawList->AddLine({center.x - gap - arm, center.y}, {center.x - gap, center.y}, reticleCol, 1.8f);
    drawList->AddLine({center.x + gap, center.y}, {center.x + gap + arm, center.y}, reticleCol, 1.8f);
    drawList->AddLine({center.x, center.y - gap - arm}, {center.x, center.y - gap}, reticleCol, 1.8f);
    drawList->AddLine({center.x, center.y + gap}, {center.x, center.y + gap + arm}, reticleCol, 1.8f);

    // Top-left compact telemetry HUD.
    ImGui::SetNextWindowPos({14.0f, 14.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.74f);
    if (ImGui::Begin("Anatomy Telemetry", nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::Text("AIVERSE Anatomy | %s%s",
                    presetLabel(state.gore.preset),
                    state.slowMo ? " [SLOW-MO 0.25x]" : "");
        ImGui::Text("Weapon: %s | Physics: %s",
                    weaponLabel(state.gore.weapon),
                    reactionLabel(state.gore.reactionMode));
        if (state.infiniteAmmo) {
            ImGui::Text("Ammo: INF | Enemies: %zu | Pieces: %zu | Pools: %zu",
                        state.enemyCount, state.pieceCount, state.poolCount);
        } else {
            ImGui::Text("Mag: %d/%d %s | Enemies: %zu | Pieces: %zu",
                        state.shells, SpasWeaponView::kMagazineCapacity,
                        state.reloading ? "[RELOADING]" : "",
                        state.enemyCount, state.pieceCount);
        }
        if (state.lastHitSummary) {
            ImGui::TextColored({1.0f, 0.86f, 0.45f, 1.0f}, "%s", state.lastHitSummary->c_str());
        }
        ImGui::TextDisabled("1-4 Weapons | LMB Fire | RMB Slug | G Grenade | R Reload | Tab Preset | Esc Menu");
    }
    ImGui::End();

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

    // Right-side Demo Control Menu (shown only when cursor is free / paused).
    ImGui::SetNextWindowPos({w - 336.0f, 14.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({322.0f, 0.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.90f);
    const bool menuOpen = ImGui::Begin("Anatomy & Physics Menu (Esc)", nullptr,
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
        if (ImGui::Button("PLAY / LOCK MOUSE (or Click 3D View)", {-1.0f, 32.0f})) {
            out.enterGameplay = true;
        }
        ImGui::PopStyleColor(2);
        ImGui::Separator();

        // 1) Damage Realism Preset selector
        static const char* kPresets[] = {
            "Realistic Tactical (TLOU2/RE2)",
            "Deep Wounds / FLESH (L4D2/DI2)",
            "Arcade Brutal (SoF)"
        };
        int presetIdx = static_cast<int>(state.gore.preset);
        if (ImGui::Combo("Damage Preset", &presetIdx, kPresets, 3)) {
            state.gore.preset = static_cast<DamageRealismPreset>(presetIdx);
            out.presetChanged = true;
        }

        // 2) Reaction / Ragdoll Physics Mode selector (all 4 engine strategies!)
        static const char* kReactions[] = {
            "Hybrid: IK -> Box3D Ragdoll",
            "Biomechanical IK + Limp",
            "Full Box3D Ragdoll",
            "Clips / Stagger Only"
        };
        int reactIdx = static_cast<int>(state.gore.reactionMode);
        if (ImGui::Combo("Reaction Mode", &reactIdx, kReactions, 4)) {
            state.gore.reactionMode = static_cast<EnemyReactionMode>(reactIdx);
        }

        // 3) Weapon selector (keys 1-4)
        static const char* kWeapons[] = {
            "1: 5.56 Carbine (Neat Holes)",
            "2: SPAS-12 Buckshot",
            "3: SPAS-12 Heavy Slug",
            "4: Frag Grenade (LMB throws)"
        };
        int weapIdx = static_cast<int>(state.gore.weapon);
        if (ImGui::Combo("Weapon (1-4)", &weapIdx, kWeapons, 4)) {
            state.gore.weapon = static_cast<DemoWeaponKind>(weapIdx);
        }

        // 4) Granular Anatomy & Gore Tuning
        if (ImGui::SliderFloat("Chunks / Gore", &state.gore.goreChunkIntensity, 0.0f, 1.0f, "%.2f")) {
            out.goreConfigChanged = true;
        }
        if (ImGui::Checkbox("Mesh Cutout Holes", &state.gore.meshCutoutHoles)) out.goreConfigChanged = true;
        ImGui::SameLine();
        if (ImGui::Checkbox("Exit Wounds", &state.gore.exitWounds)) out.goreConfigChanged = true;
        if (ImGui::Checkbox("Dismemberment", &state.gore.allowDismemberment)) out.goreConfigChanged = true;
        ImGui::SameLine();
        if (ImGui::Checkbox("Overkill Gibs", &state.gore.allowGibbing)) out.goreConfigChanged = true;
        if (ImGui::Checkbox("Chest Armor Vest", &state.gore.chestArmorVest)) out.armorToggleChanged = true;
        ImGui::SameLine();
        ImGui::Checkbox("Point-Blank Blast", &state.gore.pointBlankBlast);

        ImGui::Separator();
        ImGui::TextDisabled("VIVID: %s | Anim: %s | Gun: %s",
                            state.realActorsActive ? "Skinned" : "Proc",
                            state.realMocapActive ? "CMU BVH" : "Proc",
                            state.realWeaponModel ? "GLB" : "Proc");

        static const char* kArchetypeLabels[] = {
            "Random VIVID Actor", "Luca (Operative)", "Omar (Mercenary)",
            "Kofi (Bruiser)", "Mateo (Veteran)", "Iris (Specialist)", "Ama (Recon)"
        };
        int comboIdx = state.selectedArchetype + 1;
        if (ImGui::Combo("Character", &comboIdx, kArchetypeLabels, 7)) {
            state.selectedArchetype = comboIdx - 1;
        }
        if (ImGui::Button("+ Spawn (F5)", {148.0f, 0.0f})) out.spawnEnemy = true;
        ImGui::SameLine();
        if (ImGui::Button("Reset 1 (F6)", {148.0f, 0.0f})) out.resetScene = true;
        if (ImGui::Button("Clear Pieces & Blood (F7)", {-1.0f, 0.0f})) out.clearGore = true;

        static const char* kBehaviors[] = {"Stand Still (Test)", "Patrol Yard", "Advance on Player"};
        int behIdx = static_cast<int>(state.enemyBehavior);
        if (ImGui::Combo("AI Behavior", &behIdx, kBehaviors, 3)) {
            state.enemyBehavior = static_cast<EnemyBehaviorMode>(behIdx);
        }

        ImGui::Checkbox("Infinite Ammo", &state.infiniteAmmo);
        ImGui::SameLine();
        ImGui::Checkbox("Hitboxes (H)", &state.showHitboxes);
        ImGui::Checkbox("Slow-Mo 0.25x (T)", &state.slowMo);
        ImGui::SameLine();
        if (ImGui::Button("Throw Grenade (G)")) out.throwGrenade = true;

        static const char* kAtmospheres[] = {"Daylight Yard", "Golden Dusk", "Night Floodlights"};
        int atmIdx = static_cast<int>(state.atmosphere);
        if (ImGui::Combo("Sky & Light", &atmIdx, kAtmospheres, 3)) {
            state.atmosphere = static_cast<YardAtmosphere>(atmIdx);
        }

        if (state.audio) {
            float vol = state.audio->masterVolume();
            if (ImGui::SliderFloat("Sound Vol", &vol, 0.0f, 1.0f, "%.2f")) {
                state.audio->setMasterVolume(vol);
            }
        }

        if (state.nearestEnemy && state.activeProfile) {
            const VividEnemyActor* target = state.nearestEnemy;
            ImGui::Separator();
            const char* stateTag = target->isObliterated() ? "OBLITERATED"
                : (target->isDead() ? (target->isRagdollActive() ? "DEAD/RAGDOLL" : "DEAD")
                    : (target->isRagdollActive() ? "RAGDOLL"
                        : (target->isFallen() ? "DOWNED"
                            : (target->isCrawling() ? "CRAWL" : "ALIVE"))));
            ImGui::Text("Target: %s [%s]", target->archetypeName(), stateTag);
            ImGui::Text("Wounds: %zu | Move:%d%% | Grip:%d%%/%d%%",
                        target->woundPatchCount(),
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
                    int32_t curHp = 0;
                    for (int32_t v : zs.layerIntegrity) curHp += v;
                    ImGui::TextColored(col, "%-11s : %-9s (%d)", zdef.name.c_str(), status, curHp);
                }
            }
        }
    }
    ImGui::End();

    ui.render();
    return out;
}

} // namespace aiverse::demo::anatomy_fps
