// agent-mech stage 3, tactics: weapons that suppress / kill crews / leave craters / rotate turrets, crush,
// ruins and infection on death (crews: Originals.cpp).
#include "Internal.h"
#include <algorithm>
#include "../core/FixedMath.h"

namespace aiverse::game {
using namespace detail;

namespace {
Real at(const std::vector<Real>& v, size_t i) { return i < v.size() ? v[i] : Real{}; }
// Rotate unit vector `from` towards `to` by at most `maxTurns` (fraction of a full turn).
Vec3 rotateTowards(Vec3 from, Vec3 to, Real maxTurns) {
    const Real a = fxAtan2Turns(from.z, from.x), b = fxAtan2Turns(to.z, to.x);
    Real d = b - a;
    if (d > Real::fromRatio(1, 2)) d -= kOne;
    if (d < -Real::fromRatio(1, 2)) d += kOne;
    if (fxAbs(d) <= maxTurns) return to;
    const Real na = a + (d > Real{} ? maxTurns : -maxTurns);
    return {fxCosTurns(na), Real{}, fxSinTurns(na)};
}
} // namespace

bool GameCore::mechOnFire(Simulation& sim, Entity e, size_t wi, Entity target) {
    World& w = sim.world();
    if (rules_->mech.battle() && !mechBattleFire(sim, e)) return false;
    if (rules_->mech.turns && !mechTurnFire(sim, e)) return false;   // stage 4: routing units don't fight; charges
    const MechType& mt = rules_->types[w.get<Unit>(e).type].mech;
    // turret must face the target (rotated in mechTickTactics)
    if (at(mt.turretRate, wi) > Real{} && w.alive(target)) {
        auto* tu = w.tryGet<Turret>(e);
        if (!tu) return false;
        Vec3 d = flat(w.get<Transform>(target).pos - w.get<Transform>(e).pos);
        Real len = d.length();
        if (len > Real{} && tu->dir[wi % 4].dot(d / len) < Real::fromRatio(985, 1000)) return false;   // ~10 degrees
    }
    if (rules_->mech.ammo && !mechUseAmmo(sim, e, wi)) return false;
    if (!w.alive(target) || !w.has<Unit>(target)) return true;
    const UnitType& tt = rules_->types[w.get<Unit>(target).type];
    // suppression builds up on the target
    const Real sup = at(mt.suppress, wi);
    if (sup > Real{} && rules_->mech.suppression && (!rules_->mech.supTags || (tt.tags & rules_->mech.supTags))) {
        if (auto* s = w.tryGet<Suppression>(target)) s->value = fxMin(Real::fromInt(100), s->value + sup);
    }
    // craters: the ground at the target becomes cover
    const Real cr = at(mt.crater, wi);
    if (cr > Real{} && !rules_->mech.coverLevels.empty()) {
        GameState& gs = state(sim);
        MapGrid& g = gs.grid;
        if (gs.mech.cover.size() != size_t(g.w) * size_t(g.h)) gs.mech.cover.assign(size_t(g.w) * size_t(g.h), 0);
        const Vec3 p = w.get<Transform>(target).pos;
        int cx, cy; g.cellXY(p, cx, cy);
        const int r = std::max(0, int(cr.floorInt()));
        for (int y = cy - r; y <= cy + r; ++y)
            for (int x = cx - r; x <= cx + r; ++x)
                if (g.inside(x, y)) { uint8_t& c = gs.mech.cover[size_t(g.index(x, y))]; if (c == 0) c = 1; }
    }
    return true;
}

void GameCore::mechTickTactics(Simulation& sim) {
    World& w = sim.world();
    const MechRules& M = rules_->mech;
    const Real dt = sim.dt();
    std::vector<Entity> addSup, addTurret;
    w.each<Unit, Transform>([&](Entity e, Unit& u, Transform& tr) {
        if (u.hp <= Real{}) return;
        const UnitType& t = rules_->types[u.type];
        if (M.suppression) {
            if (auto* s = w.tryGet<Suppression>(e)) s->value = fxMax(Real{}, s->value - M.supDecay * dt);
            else if (!t.structure && (!M.supTags || (t.tags & M.supTags))) addSup.push_back(e);
        }
        if (!t.mech.turretRate.empty()) {
            auto* tu = w.tryGet<Turret>(e);
            if (!tu) { addTurret.push_back(e); return; }
            if (!tu->init) { for (auto& d : tu->dir) d = u.facing; tu->init = true; }
            auto* c = w.tryGet<Combat>(e);
            if (!c || !w.alive(c->target)) return;
            Vec3 d = flat(w.get<Transform>(c->target).pos - tr.pos);
            Real len = d.length();
            if (len <= Real{}) return;
            d = d / len;
            for (size_t i = 0; i < t.mech.turretRate.size() && i < 4; ++i) {
                const Real rate = t.mech.turretRate[i];
                if (rate > Real{}) tu->dir[i] = rotateTowards(tu->dir[i], d, rate * dt / 360);
            }
        }
    });
    for (Entity e : addSup) w.add<Suppression>(e, Suppression{});
    for (Entity e : addTurret) w.add<Turret>(e, Turret{});
    // crush: moving crushers run over small enemies they touch
    if (M.combat3) {
        GameState& gs = state(sim);
        struct Hit { Entity v, by; Real dmg; uint8_t owner; };
        std::vector<Hit> hits;
        w.each<Unit, Mobile, Transform>([&](Entity e, Unit& u, Mobile& m, Transform& tr) {
            const MechType& mt = rules_->types[u.type].mech;
            if (mt.crushDamage <= Real{} || !m.moving || u.hp <= Real{}) return;
            const uint8_t owner = w.get<Owner>(e).player;
            const Real r = rules_->types[u.type].radius;
            gs.hash.query(tr.pos, r + kOne, [&](Entity v) {
                if (v == e || !w.has<Unit>(v) || !w.has<Mobile>(v)) return;
                const UnitType& vt = rules_->types[w.get<Unit>(v).type];
                if (mt.crushTags && !(vt.tags & mt.crushTags)) return;
                if (!hostile(sim, owner, w.get<Owner>(v).player)) return;
                if (dist2D(w.get<Transform>(v).pos, tr.pos) <= r + vt.radius + Real::fromRatio(1, 4)) hits.push_back({v, e, mt.crushDamage, owner});
            });
        });
        for (auto& h : hits) if (w.alive(h.v)) dealDamage(sim, h.v, h.dmg, kDamagePure, h.by, h.owner);
    }
}

void GameCore::mechTacticsDeath(Simulation& sim, Entity e) {
    World& w = sim.world();
    const Unit& u = w.get<Unit>(e);
    if (u.flags & kUnitSilent) return;
    const UnitType& t = rules_->types[u.type];
    const Vec3 p = w.get<Transform>(e).pos;
    if (t.mech.ruins != kNoType) {
        Entity r = spawn(sim, t.mech.ruins, 0, t.structure ? snapToFootprint(rules_->types[t.mech.ruins], p) : p);
        (void)r;
    }
    if (!rules_->mech.infection) return;
    auto* vv = w.tryGet<Veteran>(e);
    Entity killer = vv ? vv->lastHit : kNullEntity;
    if (!w.alive(killer) || !w.has<Unit>(killer)) return;
    const MechType& km = rules_->types[w.get<Unit>(killer).type].mech;
    uint16_t into = kNoType;
    for (uint16_t x : km.infect) if (x != kNoType) { into = x; break; }
    if (into == kNoType) return;
    const uint8_t owner = w.get<Owner>(killer).player;
    if (t.structure) {   // an overrun building spawns infected
        for (int k = 0; k < t.mech.infectCount; ++k)
            spawn(sim, t.mech.infectSpawn, owner, p + Vec3{Real::fromRatio(k % 3 - 1, 2), Real{}, Real::fromRatio(k / 3 - 1, 2)});
    } else {
        spawn(sim, into, owner, p);
    }
}

} // namespace aiverse::game
