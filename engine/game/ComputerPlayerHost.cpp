// Stable controller host and archive; independent of the built-in AI policy.
#include "ComputerPlayer.h"
#include "ComputerPlayerTerrain.h"
#include "../core/Archive.h"

namespace aiverse::game {
bool applyAIPreset(AIConfig& c, const std::string& p) {
    if (p == "easy") { c.thinkTicks = 30; c.workersPerBase = 10; c.firstAttackArmy = 12; c.aggression = Fixed::fromRatio(3, 4); }
    else if (p == "hard") { c.thinkTicks = 5; c.workersPerBase = 18; c.firstAttackArmy = 6; c.maxAttackArmy = 24; }
    else if (p == "rush") { c.thinkTicks = 6; c.firstAttackArmy = 4; c.armyGrowth = 2; c.aggression = Fixed::fromRatio(3, 2); }
    else if (p == "defender") { c.firstAttackArmy = 14; c.maxAttackArmy = 24; c.towers = 3; c.aggression = Fixed::fromRatio(3, 4); }
    else if (p == "economist") { c.workersPerBase = 22; c.firstAttackArmy = 16; c.maxAttackArmy = 28; }
    else if (p != "normal") return false;
    return true;
}

void ComputerPlayer::update(Simulation& sim) {
    auto* m = dynamic_cast<GameCore*>(&sim.module());
    if (!m || m->systems() || m->rules().scriptedAI) return;   // host systems (actor, voxel): no grid state to play
    if (const AIControllerKind* k = m->aiKind()) {   // a registered controller keeps its own clock (every tick)
        if (!ctl_.p) { ctl_.p = k->create(player_, rng_.state()); ctlKind_ = k->name; }
        ctl_.p->update(sim);
        return;
    }
    updateBuiltin(sim, *m);
}

// ---------------------------------------------------------------- save states
std::string ComputerPlayer::saveState() const {
    std::string out;
    Archive a(&out);
    ComputerPlayer& b = const_cast<ComputerPlayer&>(*this);   // io() takes references; writing does not modify
    b.stateIo(a);
    return out;
}

bool ComputerPlayer::loadState(const std::string& bytes) {
    Archive a(bytes);
    stateIo(a);
    return a.ok();
}

void ComputerPlayer::stateIo(Archive& a) {
    uint32_t version = 4;
    io(a, version);
    if (version < 1 || version > 4) { a.fail(); return; }
    uint64_t rs = rng_.state(), ri = rng_.inc();
    io(a, rs); io(a, ri);
    if (!a.writing()) rng_.restore(rs, ri);
    io(a, player_); io(a, next_); io(a, wave_); io(a, lastBuildTick_); io(a, lastTechTick_); io(a, saveForWorkers_);
    io(a, lastDungeonTick_); io(a, lastSkillTick_); io(a, savingFor_); io(a, savingUntil_); io(a, lastSettlersTick_);
    io(a, lastMechTick_); io(a, turnActed_);
    io(a, rallyTick_); io(a, lastSiteTick_); io(a, allInTick_); io(a, spotRetryTick_); io(a, expandTick_); io(a, rebalanceTick_); io(a, raided_); io(a, hadStructure_);
    io(a, home_); io(a, enemyHome_); io(a, hasHome_); io(a, hasEnemy_); io(a, homeCell_); io(a, enemyCell_);
    io(a, mainRoute_); io(a, altRoute_); io(a, routeTick_); io(a, routeEnemyCell_); io(a, rally_); io(a, hasRally_);
    io(a, chokeCell_); io(a, watchCell_); io(a, wave_units_); io(a, scouts_); io(a, waypoints_);
    uint64_t wp = wp_; io(a, wp); wp_ = size_t(wp);
    io(a, wpTick_); io(a, waveTick_); io(a, holdUntil_); io(a, waveStart_); io(a, waveEnemyStructs_); io(a, waveTarget_);
    io(a, escalation_); io(a, failedWaves_); io(a, lastKillTick_); io(a, lastEscalateTick_); io(a, scoutTick_); io(a, enemyStructsSeen_);
    uint32_t n = a.count(buildWatch_.size(), 8);
    if (!a.writing()) buildWatch_.assign(n, StuckBuild{});
    for (uint32_t i = 0; i < n && a.ok(); ++i) { io(a, buildWatch_[i].entity); io(a, buildWatch_[i].since); io(a, buildWatch_[i].point); io(a, buildWatch_[i].progress); }
    io(a, waveCentre_); io(a, waveMoveTick_);
    io(a, badSpots_); io(a, invaders_); io(a, invadeBody_); io(a, invasions_); io(a, invadeTick_); io(a, enemyOffBody_);
    if (version >= 2) {   // the terrain analysis' walkable mask from match start (neutral blockers may be gone by now)
        // A freshly restored bot may be saved again before its terrain cache is rebuilt.
        std::vector<uint8_t> pass = a.writing() ? (terr_ ? terr_->pass : savedPass_) : std::vector<uint8_t>{};
        io(a, pass);
        if (!a.writing()) { savedPass_ = std::move(pass); terr_.reset(); }
    }
    if (version >= 3) io(a, noSpot_);
    if (version >= 4) {   // controller of a registered kind (rules ai.controller)
        bool has = ctl_.p != nullptr;
        io(a, has);
        if (has) {
            std::string kind = a.writing() ? ctlKind_ : std::string();
            io(a, kind);   // the controller kind's name: a save restores into the same kind
            if (!a.writing()) {
                const AIControllerKind* k = findAIController(kind);
                if (!k || !k->create) { a.fail(); return; }
                ctl_.p = k->create(player_, 0);
                ctlKind_ = kind;
            }
            ctl_.p->stateIo(a);
        } else if (!a.writing()) ctl_.p.reset();
    }
}


} // namespace aiverse::game
