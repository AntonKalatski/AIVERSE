// GameClient side of the gamepad (ClientGamepad.h): polling, snap targets, event injection, the cursor.
#include "GameClient.h"
#include "engine/view/game/GameView.h"
#include <cstdlib>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}
#include "imgui.h"
#include "engine/view/game/ScriptHud.h"

namespace aiverse::client {

void GameClient::updateGamepad(float dt) {
    padPanX_ = padPanY_ = 0;
    static bool configured = false;   // game.json is loaded once per process
    if (!configured) { gamepad_.configure(manifest_); configured = true; }
    int n = platform::pollGamepads();
    if (n == 0) return;
    int idx = 0;
    while (idx < platform::kMaxGamepads && !platform::gamepad(idx).connected) idx++;
    std::vector<ClientGamepad::Target> targets;
    const std::string& want = gamepad_.snapTargets();
    if (sim_ && screen_ == Screen::Playing && want != "none")
        for (const auto& o : scene_->objects) {
            if (o.type >= rules_.types.size() || !rules_.types[o.type].selectable) continue;
            bool structure = rules_.types[o.type].structure;
            if ((want == "structures" && !structure) || (want == "units" && structure)) continue;
            float2 sp;
            if (objectScreen(o, 0.5f, sp)) targets.push_back({sp.x, sp.y});
        }
    auto f = gamepad_.update(platform::gamepad(idx), dt, float(platform::windowWidth()), float(platform::windowHeight()), targets);
    padInjecting_ = true;
    for (const auto& e : f.events) event(e);
    padInjecting_ = false;
    if (sim_ && screen_ == Screen::Playing)
        for (const auto& a : f.actions) runPadAction(a);
    padAiming_ = f.aiming;
    padOriginX_ = f.originX;
    padOriginY_ = f.originY;
    padPanX_ = f.panX;
    padPanY_ = f.panY;
}

// Game actions of the pad layout (ClientGamepad.h): a game's "buttons" / "chords".
void GameClient::runPadAction(const ClientGamepad::Action& a) {
    World& w = sim_->world();
    auto mine = [&](Entity e) { return e.valid() && w.alive(e) && w.has<Owner>(e) && w.get<Owner>(e).player == human_; };
    auto arg = [&](size_t colon) { return a.what.size() > colon ? std::atoi(a.what.c_str() + colon) : 0; };
    if (a.what == "cancel") {
        platform::Event e; e.type = platform::EventType::KeyDown; e.key = platform::Key::Escape; e.x = a.x; e.y = a.y;
        padInjecting_ = true; event(e); e.type = platform::EventType::KeyUp; event(e); padInjecting_ = false;
    } else if (a.what.rfind("send:", 0) == 0) {
        // sets the send percent and sends from the origin (or the selection) to the target
        const int pct = std::clamp(arg(5), 1, 100);
        sendPercent_ = pct;
        Entity target = pick(a.x, a.y);
        if (!target.valid() || !w.has<Garrison>(target)) return;
        std::vector<Entity> src;
        Entity origin = pick(a.originX, a.originY);
        if (mine(origin) && origin != target && w.has<Garrison>(origin)) src.push_back(origin);
        else {
            cleanSelection();
            for (Entity e : selection_) if (e != target && mine(e) && w.has<Garrison>(e)) src.push_back(e);
        }
        if (src.empty()) return;
        Command c;
        c.type = kCmdSend; c.param = pct; c.units = src; c.target = target;
        issue(c);
    } else if (a.what.rfind("ability:", 0) == 0) {
        // the N-th skill card of the panel (owned, active, not automatic)
        const GameState& gs = mod().state(*sim_);
        if (human_ >= game::sideCount<game::SideAbilities>(w)) return;
        int left = arg(8);
        const auto& st = game::sideOf<game::SideAbilities>(w, human_).list;
        for (size_t i = 0; i < rules_.playerAbilities.size() && i < st.size(); ++i) {
            if (game::scriptHudAbility(manifest_, rules_.playerAbilities[i].id)) continue;
            const PlayerAbilityDef& d = rules_.advancedEffects ? mod().playerAbilityFor(*sim_, human_, int(i)) : rules_.playerAbilities[i];
            if (!st[i].owned || d.passive || d.autoEvery > Real{} || --left > 0) continue;
            if (!mod().canUsePlayerAbility(*sim_, human_, int(i))) return;
            if (d.target == TargetKind::None || d.target == TargetKind::Self || d.target == TargetKind::Player) {
                Command c; c.type = kCmdPlayerAbility; c.param = int64_t(i); issue(c);
            } else { mode_ = Mode::Skill; abilityIndex_ = int(i); pairFirst_ = false; }
            return;
        }
    } else if (a.what == "upgrade" || a.what.rfind("convert:", 0) == 0) {
        // next level / conversion of the structure under the cursor
        Entity e = pick(a.x, a.y);
        if (!mine(e)) { cleanSelection(); e = selection_.empty() ? Entity{} : selection_.front(); }
        if (!mine(e) || !w.has<Unit>(e)) return;
        const UnitType& t = rules_.types[w.get<Unit>(e).type];
        const uint64_t want = a.what == "upgrade" ? t.tags : rules_.tagMask(a.what.substr(8));
        if (want == 0 || (a.what != "upgrade" && (t.tags & want) != 0)) return;   // converting into its own kind: nothing
        for (uint16_t up : t.upgrades) {
            const uint64_t tags = rules_.types[up].tags;
            if (a.what == "upgrade" ? tags != want : (tags & want) == 0) continue;
            Command c; c.type = kCmdUpgrade; c.units = {e}; c.param = up; issue(c);
            return;
        }
    } else if (a.what.rfind("event:", 0) == 0) {
        Json args = Json::object();
        args.set("action", Json::string(a.what.substr(6)));
        viewScripts_.uiEvent(*sim_, "pad", args);
    }
}

void GameClient::drawGamepadCursor() {
    if (!gamepad_.active()) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 c(gamepad_.cursorX(), gamepad_.cursorY());
    dl->AddCircle(c, 14.f, IM_COL32(0, 0, 0, 160), 24, 5.f);
    dl->AddCircle(c, 14.f, IM_COL32(255, 230, 120, 255), 24, 2.5f);
    dl->AddCircleFilled(c, 3.f, IM_COL32(255, 230, 120, 255));
    if (padAiming_) {   // origin -> target arrow while the send modifier is held
        ImVec2 o(padOriginX_, padOriginY_);
        dl->AddLine(o, c, IM_COL32(0, 0, 0, 140), 7.f);
        dl->AddLine(o, c, IM_COL32(255, 230, 120, 230), 3.f);
        dl->AddCircle(o, 18.f, IM_COL32(255, 230, 120, 230), 24, 2.5f);
    }
}

} // namespace aiverse::client
