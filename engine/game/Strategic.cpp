#include "Strategic.h"
#include <algorithm>
#include <memory>
#include <stdexcept>
#include "engine/core/Random.h"
#include "engine/sim/Simulation.h"
#include "engine/game/GameCore.h"

namespace aiverse::strategic {

namespace {
[[noreturn]] void fail(const std::string& where, const std::string& what) { throw std::runtime_error("strategic " + where + ": " + what); }
Json str(const std::string& s) { return Json::string(s); }
Json fx(Real v) { return Json::number(v); }
Json raw(Real v) { return Json::number(int64_t(q16(v))); }
Real fromRaw(const Json& j) { return fromQ16(j.integer(0)); }
void setErr(std::string* err, const std::string& s) { if (err) *err = s; }
Json stacksJson(const std::vector<Stack>& v) {
    Json o = Json::object();
    for (auto& s : v) if (s.count > 0) o.set(s.type, Json::number(int64_t(s.count)));
    return o;
}
std::vector<Stack> stacksOf(const Json& j) {
    std::vector<Stack> v;
    for (auto& [t, n] : j.members()) if (n.integer(0) > 0) v.push_back({t, int(n.integer(0))});
    return v;
}
} // namespace

int StrategicGame::findProvince(const std::string& id) const {
    for (size_t i = 0; i < provinces_.size(); ++i) if (provinces_[i].id == id) return int(i);
    return -1;
}

int StrategicGame::typeIndex(const std::string& id) const {
    int i = 0;
    for (auto& [k, v] : rules_["types"].members()) { if (k == id) return i; ++i; }
    return -1;
}

Real StrategicGame::treasury(int player, int res) const {
    if (player <= 0 || size_t(player) >= treasury_.size() || res < 0 || size_t(res) >= treasury_[size_t(player)].size()) return Real{};
    return treasury_[size_t(player)][size_t(res)];
}

StrategicGame StrategicGame::create(const Json& def, const Json& rules, uint64_t seed) {
    StrategicGame g;
    g.rules_ = rules;
    g.seed_ = def.has("seed") ? uint64_t(def.getInt("seed")) : seed;
    for (auto& [id, r] : rules["resources"].members()) { (void)r; g.resources_.push_back(id); }
    auto resIndex = [&](const std::string& where, const std::string& id) {
        for (size_t i = 0; i < g.resources_.size(); ++i) if (g.resources_[i] == id) return int(i);
        fail(where, "unknown resource '" + id + "'");
    };
    // players
    const Json& ps = def["players"];
    if (!ps.isArray() || ps.size() < 2) fail("players", "needs at least two players");
    g.playerNames_.push_back("");
    for (auto& p : ps.items()) g.playerNames_.push_back(p.getStr("name", "Player " + std::to_string(g.playerNames_.size())));
    const size_t np = g.playerNames_.size();
    g.treasury_.assign(np, std::vector<Real>(g.resources_.size(), Real{}));
    for (size_t pi = 1; pi < np; ++pi) {
        const Json& p = ps[pi - 1];
        for (auto& [res, n] : def["start"].members()) g.treasury_[pi][size_t(resIndex("start", res))] = n.fx();
        for (auto& [res, n] : p["resources"].members()) g.treasury_[pi][size_t(resIndex("players.resources", res))] = n.fx();
    }
    if (def.has("treasuryRaw"))
        for (size_t pi = 1; pi < np && pi - 1 < def["treasuryRaw"].size(); ++pi)
            for (size_t r = 0; r < g.resources_.size() && r < def["treasuryRaw"][pi - 1].size(); ++r) g.treasury_[pi][r] = fromRaw(def["treasuryRaw"][pi - 1][r]);
    // provinces
    for (auto& pj : def["provinces"].items()) {
        Province p;
        p.id = pj.getStr("id");
        if (p.id.empty()) fail("provinces", "every province needs an id");
        if (g.findProvince(p.id) >= 0) fail("provinces", "duplicate id '" + p.id + "'");
        p.name = pj.getStr("name", p.id);
        p.owner = int(pj.getInt("owner", 0));
        if (p.owner < 0 || size_t(p.owner) >= np) fail("province '" + p.id + "'", "owner must be 0.." + std::to_string(np - 1));
        for (auto& [res, n] : pj["income"].members()) p.income.push_back({resIndex("province '" + p.id + "' income", res), n.fx()});
        p.terrain = pj["terrain"];
        if (pj["pos"].isArray()) { p.x = pj["pos"][size_t(0)].fx(); p.y = pj["pos"][size_t(1)].fx(); }
        g.provinces_.push_back(p);
    }
    if (g.provinces_.empty()) fail("provinces", "no provinces");
    size_t pi = 0;
    for (auto& pj : def["provinces"].items()) {
        for (auto& a : pj["adj"].items()) {
            const int j = g.findProvince(a.str());
            if (j < 0) fail("province '" + g.provinces_[pi].id + "' adj", "unknown province '" + a.str() + "'");
            auto add = [&](size_t x, int y) { auto& v = g.provinces_[x].adj; if (std::find(v.begin(), v.end(), y) == v.end()) v.push_back(y); };
            add(pi, j);
            add(size_t(j), int(pi));
        }
        ++pi;
    }
    for (auto& p : g.provinces_) std::sort(p.adj.begin(), p.adj.end());
    // recruitable types and their cost (default: the type's cost in rules.json)
    auto costOf = [&](const std::string& t, const Json& c) {
        std::vector<std::pair<int, Real>> v;
        for (auto& [res, n] : c.members()) {
            if (res == "time" || res == "supply") continue;
            v.push_back({resIndex("recruit '" + t + "'", res), n.fx()});
        }
        return v;
    };
    if (def["recruit"].isObject()) {
        for (auto& [t, c] : def["recruit"].members()) {
            if (g.typeIndex(t) < 0) fail("recruit", "unknown type '" + t + "'");
            g.recruitCost_.push_back({t, costOf(t, c.isObject() && c.size() > 0 ? c : rules["types"][t]["cost"])});
        }
    }
    g.movesPerTurn_ = int(def.getInt("movesPerTurn", 1));
    // armies
    for (auto& aj : def["armies"].items()) {
        Army a;
        a.id = int(aj.getInt("id", 0));
        if (a.id == 0) a.id = g.nextArmy_;
        g.nextArmy_ = std::max(g.nextArmy_, a.id + 1);
        a.owner = int(aj.getInt("owner", 0));
        if (a.owner <= 0 || size_t(a.owner) >= np) fail("armies", "owner must be 1.." + std::to_string(np - 1));
        a.at = g.findProvince(aj.getStr("at"));
        if (a.at < 0) fail("armies", "unknown province '" + aj.getStr("at") + "'");
        a.units = stacksOf(aj["units"]);
        for (auto& s : a.units) if (g.typeIndex(s.type) < 0) fail("armies", "unknown type '" + s.type + "'");
        a.movesLeft = int(aj.getInt("movesLeft", g.movesPerTurn_));
        g.armies_.push_back(a);
    }
    if (const Json& b = def["battle"]; b.isObject()) {
        g.battleMode = b.getStr("mode", g.battleMode);
        if (g.battleMode != "auto" && g.battleMode != "simulate") fail("battle.mode", "expected auto or simulate");
        g.battleSeconds = int(b.getInt("seconds", g.battleSeconds));
        if (b["size"].isArray()) { g.battleW = int(b["size"][size_t(0)].integer(48)); g.battleH = int(b["size"][size_t(1)].integer(32)); }
    }
    g.turn_ = int(def.getInt("turn", 1));
    g.current_ = int(def.getInt("current", 1));
    g.winner_ = int(def.getInt("winner", 0));
    g.nextArmy_ = std::max(g.nextArmy_, int(def.getInt("nextArmy", 1)));
    if(def.has("diplomacy")){
        g.diplomacy_=CampaignDiplomacy::read(def["diplomacy"],int(np)-1,g.turn_);
        if(!g.diplomacy_->validResources(g.resources_))fail("diplomacy","unknown payment resource");
        for(const auto& [res,amount]:g.diplomacy_->tradeIncome){
            (void)amount;(void)resIndex("diplomacy.tradeIncome",res);
        }
    }
    for (auto& bj : def["battles"].items()) {
        BattleReport r;
        r.turn = int(bj.getInt("turn")); r.province = g.findProvince(bj.getStr("province"));
        r.attacker = int(bj.getInt("attacker")); r.defender = int(bj.getInt("defender")); r.winner = int(bj.getInt("winner"));
        r.simulated = bj.getBool("simulated");
        r.attackerBefore = stacksOf(bj["attackerBefore"]); r.defenderBefore = stacksOf(bj["defenderBefore"]);
        r.attackerAfter = stacksOf(bj["attackerAfter"]); r.defenderAfter = stacksOf(bj["defenderAfter"]);
        g.battles_.push_back(r);
    }
    return g;
}

StrategicGame StrategicGame::fromJson(const Json& state, const Json& rules) { return create(state, rules); }

Json StrategicGame::toJson() const {
    Json j = Json::object();
    j.set("seed", Json::number(int64_t(seed_)));
    j.set("turn", Json::number(int64_t(turn_)));
    j.set("current", Json::number(int64_t(current_)));
    j.set("winner", Json::number(int64_t(winner_)));
    j.set("nextArmy", Json::number(int64_t(nextArmy_)));
    j.set("movesPerTurn", Json::number(int64_t(movesPerTurn_)));
    Json ps = Json::array(), tr = Json::array();
    for (size_t p = 1; p < playerNames_.size(); ++p) {
        Json pj = Json::object();
        pj.set("name", str(playerNames_[p]));
        Json res = Json::object();
        Json rawRow = Json::array();
        for (size_t r = 0; r < resources_.size(); ++r) { res.set(resources_[r], fx(treasury_[p][r])); rawRow.push(raw(treasury_[p][r])); }
        pj.set("resources", res);
        ps.push(pj);
        tr.push(rawRow);
    }
    j.set("players", ps);
    j.set("treasuryRaw", tr);
    Json pv = Json::array();
    for (auto& p : provinces_) {
        Json pj = Json::object();
        pj.set("id", str(p.id));
        if (p.name != p.id) pj.set("name", str(p.name));
        pj.set("owner", Json::number(int64_t(p.owner)));
        Json adj = Json::array();
        for (int a : p.adj) adj.push(str(provinces_[size_t(a)].id));
        pj.set("adj", adj);
        if (!p.income.empty()) {
            Json inc = Json::object();
            for (auto& [r, n] : p.income) inc.set(resources_[size_t(r)], fx(n));
            pj.set("income", inc);
        }
        if (q16(p.x) || q16(p.y)) { Json pos = Json::array(); pos.push(fx(p.x)); pos.push(fx(p.y)); pj.set("pos", pos); }
        if (!p.terrain.isNull()) pj.set("terrain", p.terrain);
        pv.push(pj);
    }
    j.set("provinces", pv);
    Json ar = Json::array();
    for (auto& a : armies_) {
        Json aj = Json::object();
        aj.set("id", Json::number(int64_t(a.id)));
        aj.set("owner", Json::number(int64_t(a.owner)));
        aj.set("at", str(provinces_[size_t(a.at)].id));
        aj.set("movesLeft", Json::number(int64_t(a.movesLeft)));
        aj.set("units", stacksJson(a.units));
        aj.set("strength", fx(strength(a)));
        ar.push(aj);
    }
    j.set("armies", ar);
    if (!recruitCost_.empty()) {
        Json rc = Json::object();
        for (auto& [t, c] : recruitCost_) {
            Json cj = Json::object();
            for (auto& [r, n] : c) cj.set(resources_[size_t(r)], fx(n));
            rc.set(t, cj);
        }
        j.set("recruit", rc);
    }
    Json b = Json::object();
    b.set("mode", str(battleMode));
    b.set("seconds", Json::number(int64_t(battleSeconds)));
    Json sz = Json::array(); sz.push(Json::number(int64_t(battleW))); sz.push(Json::number(int64_t(battleH)));
    b.set("size", sz);
    j.set("battle", b);
    Json bl = Json::array();
    for (auto& r : battles_) {
        Json rj = Json::object();
        rj.set("turn", Json::number(int64_t(r.turn)));
        rj.set("province", str(r.province >= 0 ? provinces_[size_t(r.province)].id : ""));
        rj.set("attacker", Json::number(int64_t(r.attacker)));
        rj.set("defender", Json::number(int64_t(r.defender)));
        rj.set("winner", Json::number(int64_t(r.winner)));
        rj.set("simulated", Json::fromBool(r.simulated));
        rj.set("attackerBefore", stacksJson(r.attackerBefore)); rj.set("defenderBefore", stacksJson(r.defenderBefore));
        rj.set("attackerAfter", stacksJson(r.attackerAfter)); rj.set("defenderAfter", stacksJson(r.defenderAfter));
        bl.push(rj);
    }
    j.set("battles", bl);
    if(diplomacy_)j.set("diplomacy",diplomacy_->json());
    return j;
}

uint64_t StrategicGame::checksum() const {
    const std::string s = toJson().dump(0);
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}

// ---------------------------------------------------------------- strength and battles

Real StrategicGame::strength(const Army& a) const {
    Real s{};
    for (auto& st : a.units) {
        const Json& t = rules_["types"][st.type];
        const Real hp = t["health"].getFx("max", Real::fromInt(100));
        Real dps{};
        for (auto& wpn : t["weapons"].items()) {
            const Real cd = wpn.getFx("cooldown", Real::fromInt(1));
            dps += wpn.getFx("damage", Real::fromInt(10)) / (cd > Real{} ? cd : Real::fromInt(1));
        }
        s += hp * fxMax(dps, Real::fromRatio(1, 10)) * st.count / 100;
    }
    return s;
}

int StrategicGame::armyIndexAt(int province, int ownerNot) const {
    for (size_t i = 0; i < armies_.size(); ++i)
        if (armies_[i].at == province && armies_[i].owner != ownerNot && armies_[i].total() > 0) return int(i);
    return -1;
}

void StrategicGame::autoResolve(Army& a, Army& d, BattleReport& r) {
    // Lanchester square law: the stronger side wins with sqrt(1 - (weak/strong)^2) of its army
    const Real sa = strength(a), sd = strength(d);
    Army& win = sa > sd ? a : d;
    Army& lose = sa > sd ? d : a;
    const Real sw = fxMax(strength(win), Real::fromRatio(1, 100));
    const Real ratio = fxMin(Real::fromInt(1), strength(lose) / sw);
    const Real keep = fxSqrt(fxMax(Real{}, Real::fromInt(1) - ratio * ratio));
    int left = 0;
    for (auto& s : win.units) { s.count = int((Real::fromInt(s.count) * keep).floorInt()); left += s.count; }
    if (left == 0 && !win.units.empty()) win.units[0].count = 1;
    for (auto& s : lose.units) s.count = 0;
    r.winner = win.owner;
}

Json StrategicGame::battleMap(const Army& att, const Army& def, int province) const {
    const int w = battleW, h = battleH;
    Json m = Json::object();
    Json size = Json::array(); size.push(Json::number(int64_t(w))); size.push(Json::number(int64_t(h)));
    m.set("size", size);
    Json players = Json::array();
    Json p1 = Json::object(); p1.set("name", str(playerNames_[size_t(att.owner)])); p1.set("team", Json::number(int64_t(1))); players.push(p1);
    Json p2 = Json::object(); p2.set("name", str(playerNames_[size_t(def.owner)])); p2.set("team", Json::number(int64_t(2))); players.push(p2);
    m.set("players", players);
    const Province& pr = provinces_[size_t(province)];
    if (pr.terrain.isObject()) m.set("terrain", pr.terrain);
    else {
        Json rows = Json::array();
        for (int y = 0; y < h; ++y) rows.push(str(std::string(size_t(w), '.')));
        Json t = Json::object(); t.set("rows", rows);
        m.set("terrain", t);
    }
    Json ents = Json::array();
    auto place = [&](const Army& a, int slot, bool left) {
        int k = 0;
        const int perCol = std::max(1, (h - 4) * 2 / 3);
        for (auto& s : a.units)
            for (int i = 0; i < s.count; ++i, ++k) {
                const int col = k / perCol, row = k % perCol;
                const Real x = Real::fromInt(left ? 4 + col * 2 : w - 5 - col * 2) + Real::fromRatio(1, 2);
                const Real y = Real::fromInt(2) + Real::fromRatio(3, 2) * row;
                Json e = Json::object();
                e.set("type", str(s.type));
                e.set("owner", Json::number(int64_t(slot)));
                Json pos = Json::array(); pos.push(fx(x)); pos.push(fx(y));
                e.set("pos", pos);
                ents.push(e);
            }
    };
    place(att, 1, true);
    place(def, 2, false);
    m.set("entities", ents);
    return m;
}

void StrategicGame::simulate(Army& a, Army& d, BattleReport& r) {
    Json rules = rules_;
    Json v = Json::object();
    v.set("mode", str("score")); v.set("seconds", Json::number(int64_t(100000))); v.set("keyLoses", Json::fromBool(false));
    rules.set("victory", v);
    const Json map = battleMap(a, d, r.province);
    SimConfig cfg;
    cfg.seed = seed_ ^ (uint64_t(turn_) * 1000003ull) ^ (uint64_t(r.province) * 7919ull);
    Simulation sim(cfg, std::make_unique<game::GameCore>());
    sim.setup(rules, map);
    auto& mod = static_cast<game::GameCore&>(sim.module());
    World& w = sim.world();
    auto alive = [&](uint8_t side) {
        int n = 0;
        w.each<game::Unit, Owner>([&](Entity, game::Unit& u, Owner& o) { if (o.player == side && u.hp > Real{}) ++n; });
        return n;
    };
    const int ticks = battleSeconds * int(sim.tickRate());
    for (int i = 0; i < ticks && alive(1) > 0 && alive(2) > 0; ++i) {
        if (i % int(sim.tickRate()) == 0) {   // every second: idle fighters attack-move to the nearest enemy
            for (uint8_t side = 1; side <= 2; ++side) {
                std::vector<Vec3> foes;
                w.each<game::Unit, Owner, Transform>([&](Entity, game::Unit& u, Owner& o, Transform& t) { if (o.player != side && o.player != 0 && u.hp > Real{}) foes.push_back(t.pos); });
                if (foes.empty()) continue;
                w.each<game::Unit, Owner, Transform>([&](Entity e, game::Unit& u, Owner& o, Transform& t) {
                    if (o.player != side || u.hp <= Real{}) return;
                    auto* ord = w.tryGet<game::Orders>(e);
                    auto* c = w.tryGet<game::Combat>(e);
                    if ((ord && !ord->queue.empty()) || (c && w.alive(c->target))) return;
                    Vec3 best = foes[0];
                    for (auto& f : foes) if ((f - t.pos).xz().lengthSq() < (best - t.pos).xz().lengthSq()) best = f;
                    Command cmd; cmd.player = side; cmd.type = game::kCmdAttack; cmd.units = {e}; cmd.point = best;
                    sim.submit(cmd);
                });
            }
        }
        sim.step();
    }
    (void)mod;
    auto survivors = [&](uint8_t side, Army& army) {
        for (auto& s : army.units) s.count = 0;
        w.each<game::Unit, Owner>([&](Entity, game::Unit& u, Owner& o) {
            if (o.player != side || u.hp <= Real{}) return;
            const std::string& id = mod.rules().types[u.type].id;
            for (auto& s : army.units) if (s.type == id) { ++s.count; return; }
            army.units.push_back({id, 1});
        });
    };
    survivors(1, a);
    survivors(2, d);
    const int na = a.total(), nd = d.total();
    r.winner = na > 0 && nd == 0 ? a.owner : nd > 0 && na == 0 ? d.owner : (strength(a) > strength(d) ? a.owner : d.owner);
    // both sides standing at the time limit: the weaker one retreats beaten (loses its army)
    if (na > 0 && nd > 0) { Army& lose = r.winner == a.owner ? d : a; for (auto& s : lose.units) s.count = 0; }
    r.simulated = true;
}

void StrategicGame::fight(int ai, int di) {
    Army a = armies_[size_t(ai)], d = armies_[size_t(di)];
    BattleReport r;
    r.turn = turn_; r.province = d.at; r.attacker = a.owner; r.defender = d.owner;
    r.attackerBefore = a.units; r.defenderBefore = d.units;
    if (battleMode == "simulate") simulate(a, d, r); else autoResolve(a, d, r);
    r.attackerAfter = a.units; r.defenderAfter = d.units;
    armies_[size_t(ai)].units = a.units;
    armies_[size_t(di)].units = d.units;
    battles_.push_back(r);
}

// ---------------------------------------------------------------- orders

StrategicGame::Entry StrategicGame::provinceEntry(int player,int province) const {
    if(player<=0||size_t(player)>=playerNames_.size()||province<0||size_t(province)>=provinces_.size())return Entry::Denied;
    if(!diplomacy_)return Entry::Conquer;
    const auto host=provinces_[size_t(province)].owner;
    const bool foreign=host>0&&host!=player;
    bool transit=foreign&&diplomacy_->passage(player,host);
    if(foreign&&!transit&&diplomacy_->protects(player,host,turn_))return Entry::Denied;
    bool friendlyGuest=false,hostileGuest=false;
    for(const auto& a:armies_){
        if(a.at!=province||a.total()<=0||a.owner==player)continue;
        if(diplomacy_->passage(player,a.owner))friendlyGuest=true;
        else if(diplomacy_->protects(player,a.owner,turn_))return Entry::Denied;
        else hostileGuest=true;
    }
    // Never use passage to attack a third party or claim a protected border.
    if(transit)return hostileGuest?Entry::Denied:Entry::Transit;
    if(friendlyGuest)return host==player&&!hostileGuest?Entry::Transit:Entry::Denied;
    return Entry::Conquer;
}
bool StrategicGame::mayEnterProvince(int player,int province) const {
    return provinceEntry(player,province)!=Entry::Denied;
}
bool StrategicGame::mayConquerProvince(int player,int province) const {
    return provinceEntry(player,province)==Entry::Conquer;
}
bool StrategicGame::canBotPlay(int player) const {
    return !diplomacy_||diplomacy_->autonomous.contains(player);
}
CampaignDiplomacy::Facts StrategicGame::diplomacyFacts() const {
    CampaignDiplomacy::Facts facts;
    for(size_t p=1;p<playerNames_.size();++p){
        int64_t units=0,land=0,economy=0;
        for(const auto& a:armies_)if(a.owner==int(p))
            for(const auto& stack:a.units)units=std::min<int64_t>(1000000,units+std::max(0,stack.count));
        for(const auto& province:provinces_)if(province.owner==int(p))++land;
        for(const auto& stock:treasury_[p])economy=std::min<int64_t>(1000000,economy+std::clamp<int64_t>(stock.floorInt(),0,1000000));
        facts.emplace(int64_t(p),dip::FactionFacts{int64_t(p),units,economy,land,
            (land>0||units>0)&&diplomacy_&&diplomacy_->autonomous.contains(int64_t(p))});
    }
    return facts;
}
std::set<CampaignDiplomacy::Pair> StrategicGame::tradeRoutes() const {
    std::set<CampaignDiplomacy::Pair> routes;
    for(const auto& p:provinces_)if(p.owner>0)
        for(auto neighbor:p.adj){
            const auto b=provinces_[size_t(neighbor)].owner;
            if(b>0&&b!=p.owner)routes.insert(dip::pairKey(p.owner,b));
        }
    return routes;
}
Json StrategicGame::diplomacyView() const {
    auto out=Json::object();out.set("enabled",Json::fromBool(bool(diplomacy_)));
    if(!diplomacy_)return out;
    const auto facts=diplomacyFacts();const auto routes=tradeRoutes();
    const dip::DiplomacyConfig config;
    auto pairs=Json::array(),factions=Json::array(),resources=Json::array();
    for(const auto& name:resources_)resources.push(Json::string(name));
    for(const auto& [id,f]:facts){
        auto row=Json::object();
        row.set("id",Json::number(id));row.set("name",Json::string(playerNames_[size_t(id)]));
        row.set("active",Json::fromBool(CampaignDiplomacy::active(facts,id)));
        row.set("ai",Json::fromBool(f.ai));row.set("military",Json::number(f.military));
        row.set("territory",Json::number(f.territory));row.set("economy",Json::number(f.economy));
        factions.push(std::move(row));
    }
    for(const auto& [a,fa]:facts)for(const auto& [b,fb]:facts){
        (void)fa;(void)fb;if(a>=b)continue;
        auto row=Json::object(),treaties=Json::array();
        row.set("a",Json::number(a));row.set("b",Json::number(b));
        row.set("relation",Json::number(dip::relation(diplomacy_->state,config,a,b)));
        row.set("route",Json::fromBool(routes.contains(dip::pairKey(a,b))));
        row.set("protected",Json::fromBool(diplomacy_->protects(int(a),int(b),turn_)));
        row.set("passage",Json::fromBool(diplomacy_->passage(int(a),int(b))));
        row.set("canWar",Json::fromBool(diplomacy_->canWar(a,b,uint32_t(turn_))));
        if(const auto it=diplomacy_->state.pairs.find(dip::pairKey(a,b));it!=diplomacy_->state.pairs.end()){
            row.set("truceUntil",Json::number(int64_t(it->second.truceUntil)));
            for(const auto& [t,round]:it->second.treaties){
                auto term=Json::object();term.set("kind",Json::string(CampaignDiplomacy::treatyName(t)));
                term.set("since",Json::number(int64_t(round)));
                term.set("canBreak",Json::fromBool(diplomacy_->canBreak(a,b,t,uint32_t(turn_))));
                treaties.push(std::move(term));
            }
        }
        row.set("treaties",std::move(treaties));pairs.push(std::move(row));
    }
    out.set("factions",std::move(factions));out.set("resources",std::move(resources));
    out.set("pairs",std::move(pairs));out.set("terms",diplomacy_->json());return out;
}
bool StrategicGame::diplomaticOrder(int player,const Json& order,std::string* err){
    if(winner_||player!=current_||!diplomacy_){
        setErr(err,"diplomacy requires the current seat of an active diplomatic campaign");return false;
    }
    if(!diplomacy_->request(player,order,uint32_t(turn_),diplomacyFacts(),tradeRoutes(),resources_,treasury_)){
        setErr(err,"diplomatic request not permitted, expired, or conflicts with current terms");return false;
    }
    return true;
}
bool StrategicGame::advanceDiplomacy(int round){
    if(!diplomacy_)return true;
    const auto facts=diplomacyFacts();const auto routes=tradeRoutes();
    auto next=*diplomacy_;
    auto money=treasury_;
    if(!next.advance(uint32_t(round),facts,routes,resources_,money))return false;
    // Symmetric, authored commerce income once per connected pact per round;
    // not a payment taken from the other faction's wallet. No route, no income.
    for(const auto& pair:routes){
        if(!next.has(pair.first,pair.second,dip::Treaty::TradePact)||next.has(pair.first,pair.second,dip::Treaty::War))continue;
        for(const auto& [res,amount]:next.tradeIncome){
            const auto found=std::find(resources_.begin(),resources_.end(),res);
            if(found==resources_.end())return false;
            const size_t index=size_t(found-resources_.begin());
            const auto credit=Real::fromInt(amount);
            for(auto p:{pair.first,pair.second}){
                auto& stock=money[size_t(p)][index];
                if(q16(stock)>INT64_MAX-q16(credit))return false;
                stock+=credit;
            }
        }
    }
    // Commit the policy and income together, before the next player's ordinary
    // income stage; a failed policy or overflow cannot pay one party alone.
    *diplomacy_=std::move(next);treasury_=std::move(money);return true;
}

bool StrategicGame::move(int player, int army, int to, std::string* err) {
    if (winner_) { setErr(err, "the campaign is over"); return false; }
    if (player != current_) { setErr(err, "not your turn"); return false; }
    int ai = -1;
    for (size_t i = 0; i < armies_.size(); ++i) if (armies_[i].id == army) ai = int(i);
    if (ai < 0 || armies_[size_t(ai)].owner != player) { setErr(err, "no such army of yours"); return false; }
    if (to < 0 || size_t(to) >= provinces_.size()) { setErr(err, "unknown province"); return false; }
    Army& a = armies_[size_t(ai)];
    const auto& adj = provinces_[size_t(a.at)].adj;
    if (std::find(adj.begin(), adj.end(), to) == adj.end()) { setErr(err, "not adjacent"); return false; }
    if (a.movesLeft <= 0) { setErr(err, "no moves left this turn"); return false; }
    const auto entry=provinceEntry(player,to);
    if(entry==Entry::Denied){setErr(err,"province or army protected by diplomacy");return false;}
    a.movesLeft--;
    const int di = entry==Entry::Transit?-1:armyIndexAt(to, player);
    if(entry==Entry::Transit){
        a.at=to; // no battle and no owner change for peaceful passage
    }else if (di >= 0) {
        fight(ai, di);
        Army& att = armies_[size_t(ai)];
        if (att.total() > 0 && armies_[size_t(di)].total() == 0 &&
            (!diplomacy_||armyIndexAt(to,player)<0)) { att.at = to; provinces_[size_t(to)].owner = player; }
    } else {
        a.at = to;
        provinces_[size_t(to)].owner = player;
    }
    // merge own armies standing together, drop empty ones
    armies_.erase(std::remove_if(armies_.begin(), armies_.end(), [](const Army& x) { return x.total() == 0; }), armies_.end());
    for (size_t i = 0; i < armies_.size(); ++i)
        for (size_t j = i + 1; j < armies_.size();) {
            if (armies_[j].owner == armies_[i].owner && armies_[j].at == armies_[i].at) {
                for (auto& s : armies_[j].units) {
                    bool found = false;
                    for (auto& t : armies_[i].units) if (t.type == s.type) { t.count += s.count; found = true; }
                    if (!found) armies_[i].units.push_back(s);
                }
                armies_[i].movesLeft = std::min(armies_[i].movesLeft, armies_[j].movesLeft);
                armies_.erase(armies_.begin() + std::ptrdiff_t(j));
            } else ++j;
        }
    checkWinner();
    return true;
}

bool StrategicGame::recruit(int player, int province, const std::string& type, int count, std::string* err) {
    if (winner_) { setErr(err, "the campaign is over"); return false; }
    if (player != current_) { setErr(err, "not your turn"); return false; }
    if (province < 0 || size_t(province) >= provinces_.size() || provinces_[size_t(province)].owner != player) { setErr(err, "not your province"); return false; }
    if (count <= 0) { setErr(err, "count must be > 0"); return false; }
    const std::vector<std::pair<int, Real>>* cost = nullptr;
    for (auto& [t, c] : recruitCost_) if (t == type) cost = &c;
    if (!cost) { setErr(err, "'" + type + "' can't be recruited (campaign \"recruit\")"); return false; }
    for (auto& [r, n] : *cost) if (treasury_[size_t(player)][size_t(r)] < n * count) { setErr(err, "not enough " + resources_[size_t(r)]); return false; }
    for (auto& [r, n] : *cost) treasury_[size_t(player)][size_t(r)] -= n * count;
    for (auto& a : armies_)
        if (a.owner == player && a.at == province) {
            for (auto& s : a.units) if (s.type == type) { s.count += count; return true; }
            a.units.push_back({type, count});
            return true;
        }
    Army a;
    a.id = nextArmy_++; a.owner = player; a.at = province; a.movesLeft = 0;
    a.units.push_back({type, count});
    armies_.push_back(a);
    return true;
}

void StrategicGame::checkWinner() {
    std::vector<int> standing;
    for (size_t p = 1; p < playerNames_.size(); ++p) {
        bool has = false;
        for (auto& pr : provinces_) if (pr.owner == int(p)) has = true;
        for (auto& a : armies_) if (a.owner == int(p) && a.total() > 0) has = true;
        if (has) standing.push_back(int(p));
    }
    if (standing.size() == 1) winner_ = standing[0];
}

bool StrategicGame::endTurn(int player, std::string* err) {
    if (winner_) { setErr(err, "the campaign is over"); return false; }
    if (player != current_) { setErr(err, "not your turn"); return false; }
    const int np = int(playerNames_.size()) - 1;
    for (int k = 1; k <= np; ++k) {
        const int next = (current_ - 1 + k) % np + 1;
        bool has = false;
        for (auto& pr : provinces_) if (pr.owner == next) has = true;
        for (auto& a : armies_) if (a.owner == next) has = true;
        if (!has) continue;
        if (next <= current_) {
            if(turn_==INT32_MAX||!advanceDiplomacy(turn_+1)){setErr(err,"diplomacy round refused");return false;}
            ++turn_;
        }
        current_ = next;
        break;
    }
    for (auto& pr : provinces_)
        if (pr.owner == current_) for (auto& [r, n] : pr.income) treasury_[size_t(current_)][size_t(r)] += n;
    for (auto& a : armies_) if (a.owner == current_) a.movesLeft = movesPerTurn_;
    checkWinner();
    return true;
}

// ---------------------------------------------------------------- strategic AI

void StrategicGame::botTurn(int player) {
    if (winner_ || player != current_ || !canBotPlay(player)) return;
    // recruit: the cheapest unit, as many as affordable (up to 10), in an owned province next to an enemy
    if (!recruitCost_.empty()) {
        int where = -1;
        for (size_t i = 0; i < provinces_.size() && where < 0; ++i) {
            if (provinces_[i].owner != player) continue;
            for (int a : provinces_[i].adj) if (provinces_[size_t(a)].owner != player&&mayConquerProvince(player,a)) { where = int(i); break; }
        }
        for (size_t i = 0; i < provinces_.size() && where < 0; ++i) if (provinces_[i].owner == player) where = int(i);
        if (where >= 0) {
            size_t best = 0; Real bestCost{};
            for (size_t k = 0; k < recruitCost_.size(); ++k) {
                Real c{};
                for (auto& [r, n] : recruitCost_[k].second) c += n;
                if (k == 0 || c < bestCost) { best = k; bestCost = c; }
            }
            int n = 10;
            for (auto& [r, c] : recruitCost_[best].second)
                if (c > Real{}) n = std::min(n, int((treasury_[size_t(player)][size_t(r)] / c).floorInt()));
            if (n > 0) recruit(player, where, recruitCost_[best].first, n);
        }
    }
    // armies: attack a weaker neighbour army, else take an undefended neighbour, else step towards the enemy
    std::vector<int> ids;
    for (auto& a : armies_) if (a.owner == player) ids.push_back(a.id);
    for (int id : ids) {
        for (int guard = 0; guard < 4; ++guard) {
            int ai = -1;
            for (size_t i = 0; i < armies_.size(); ++i) if (armies_[i].id == id) ai = int(i);
            if (ai < 0 || armies_[size_t(ai)].movesLeft <= 0 || winner_) break;
            const Army& a = armies_[size_t(ai)];
            const Real mine = strength(a);
            int target = -1;
            Real weakest{};
            for (int p : provinces_[size_t(a.at)].adj) {
                if(!mayConquerProvince(player,p))continue;
                const int di = armyIndexAt(p, player);
                if (di < 0) continue;
                const Real s = strength(armies_[size_t(di)]);
                if (s * 13 / 10 < mine && (target < 0 || s < weakest)) { target = p; weakest = s; }
            }
            if (target < 0)
                for (int p : provinces_[size_t(a.at)].adj)
                    if (mayConquerProvince(player,p)&&provinces_[size_t(p)].owner != player && armyIndexAt(p, player) < 0) { target = p; break; }
            if (target < 0) {
                // breadth-first towards the nearest province we don't own
                std::vector<int> from(provinces_.size(), -2);
                std::vector<int> q{a.at};
                from[size_t(a.at)] = -1;
                int found = -1;
                for (size_t qi = 0; qi < q.size() && found < 0; ++qi)
                    for (int nb : provinces_[size_t(q[qi])].adj) {
                        if (from[size_t(nb)] != -2||!mayEnterProvince(player,nb)) continue;
                        from[size_t(nb)] = q[qi];
                        if (provinces_[size_t(nb)].owner != player&&mayConquerProvince(player,nb)) { found = nb; break; }
                        q.push_back(nb);
                    }
                if (found >= 0) {
                    int step = found;
                    while (from[size_t(step)] != a.at && from[size_t(step)] >= 0) step = from[size_t(step)];
                    const int di = mayConquerProvince(player,step)?armyIndexAt(step, player):-1;
                    if (di < 0 || strength(armies_[size_t(di)]) * 13 / 10 < mine) target = step;
                }
            }
            if (target < 0 || !move(player, id, target)) break;
        }
    }
    endTurn(player);
}

} // namespace aiverse::strategic
