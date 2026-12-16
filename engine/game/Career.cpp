// Careers: ladders of ranks with perks (see Career.h, docs/careers.md).
#include "Career.h"
#include <algorithm>
#include <stdexcept>
#include "Systems.h"

namespace aiverse::game {

CareerRules parseCareers(const Json& j) {
    CareerRules r;
    if (!j.isObject()) return r;
    r.enabled = true;
    for (auto& [id, cj] : j.members()) {
        CareerType c;
        c.id = id;
        const std::string where = "careers." + id;
        if (!cj.isObject()) throw std::runtime_error(where + ": expected an object");
        c.name = cj.getStr("name", id);
        c.open = cj.getBool("open", false);
        c.office = cj.getStr("office");
        for (auto& rj : cj["ranks"].items()) {
            CareerRank rk;
            rk.name = rj.getStr("name");
            if (rk.name.empty()) throw std::runtime_error(where + ".ranks: every rank needs a name");
            rk.points = rj.getFx("points");
            if (rk.points < Real{}) throw std::runtime_error(where + ".ranks: points must not be negative");
            if (!c.ranks.empty() && rk.points <= c.ranks.back().points) throw std::runtime_error(where + ".ranks: points must grow from rank to rank");
            for (auto& p : rj["perks"].items()) rk.perks.push_back(p.str());
            c.ranks.push_back(std::move(rk));
        }
        if (c.ranks.empty() || c.ranks[0].points != Real{}) throw std::runtime_error(where + ".ranks: the first rank starts at 0 points");
        r.careers.push_back(std::move(c));
    }
    std::sort(r.careers.begin(), r.careers.end(), [](const CareerType& a, const CareerType& b) { return a.id < b.id; });
    if (r.careers.empty() || r.careers.size() > 250) throw std::runtime_error("careers: list between 1 and 250");
    return r;
}

namespace {
CareerProgress* progressMut(World& w, uint8_t player, int career) {
    const CareerRules* r = careerRules(w);
    if (!r || player == 0 || player >= sideCount<SideCareer>(w) || career < 0 || career >= int(r->careers.size())) return nullptr;
    return &sideOf<SideCareer>(w, player).careers[size_t(career)];
}
int rankOf(const CareerType& c, Real points) {
    int r = 0;
    for (size_t i = 1; i < c.ranks.size(); ++i) if (points >= c.ranks[i].points) r = int(i);
    return r;
}
} // namespace

const CareerRules* careerRules(const World& w) { return w.resourceConst<CareerRules>(); }

void setupCareers(Simulation& sim, const Json& rulesJson) {
    World& w = sim.world();
    CareerRules rules = parseCareers(rulesJson["careers"]);
    if (!rules.enabled) { w.eraseResource<CareerRules>(); w.eraseResource<CareerStore>(); return; }
    const size_t n = rules.careers.size();
    w.setResource<CareerRules>(std::move(rules));
    w.setResource<CareerStore>();
    assignSides<SideCareer>(w, SideCareer{std::vector<CareerProgress>(n)});
}

int careerIndex(const World& w, const std::string& id) {
    const CareerRules* r = careerRules(w);
    if (!r) return -1;
    for (size_t i = 0; i < r->careers.size(); ++i) if (r->careers[i].id == id) return int(i);
    return -1;
}

const CareerProgress* careerProgress(const World& w, uint8_t player, int career) {
    const CareerRules* r = careerRules(w);
    if (!r || player == 0 || player >= sideCount<SideCareer>(w) || career < 0 || career >= int(r->careers.size())) return nullptr;
    return &sideOf<SideCareer>(w, player).careers[size_t(career)];
}

int careerRank(const World& w, uint8_t player, int career) {
    const CareerProgress* p = careerProgress(w, player, career);
    return p && p->joined ? rankOf(careerRules(w)->careers[size_t(career)], p->points) : -1;
}

bool careerHasPerk(const World& w, uint8_t player, const std::string& perk) {
    const CareerRules* rules = careerRules(w);
    if (!rules) return false;
    for (size_t c = 0; c < rules->careers.size(); ++c) {
        const int r = careerRank(w, player, int(c));
        for (int i = 0; i <= r; ++i) {
            const auto& perks = rules->careers[c].ranks[size_t(i)].perks;
            if (std::find(perks.begin(), perks.end(), perk) != perks.end()) return true;
        }
    }
    return false;
}

bool careerJoin(World& w, uint8_t player, int career) {
    CareerProgress* p = progressMut(w, player, career);
    if (!p || p->joined) return false;
    p->joined = true;
    p->points = {};
    return true;
}

bool careerLeave(World& w, uint8_t player, int career) {
    CareerProgress* p = progressMut(w, player, career);
    if (!p || !p->joined) return false;
    *p = {};
    return true;
}

int careerAdd(World& w, uint8_t player, int career, Real points) {
    CareerProgress* p = progressMut(w, player, career);
    if (!p || !p->joined) return 0;
    const CareerType& c = careerRules(w)->careers[size_t(career)];
    const int before = rankOf(c, p->points);
    p->points = fxMax(p->points + points, Real{});
    return rankOf(c, p->points) - before;
}

Json careerSave(const World& w, uint8_t player) {
    Json out = Json::object();
    const CareerRules* r = careerRules(w);
    if (!r) return out;
    for (size_t c = 0; c < r->careers.size(); ++c)
        if (const CareerProgress* p = careerProgress(w, player, int(c)); p && p->joined) out.set(r->careers[c].id, Json::number(int64_t(q16(p->points))));
    return out;
}

void careerClear(World& w, uint8_t player) {
    const CareerRules* r = careerRules(w);
    if (r && player != 0 && player < sideCount<SideCareer>(w)) sideOf<SideCareer>(w, player).careers.assign(r->careers.size(), {});
}

void careerLoad(World& w, uint8_t player, const Json& data) {
    careerClear(w, player);
    const CareerRules* r = careerRules(w);
    if (!r || !data.isObject()) return;
    for (size_t c = 0; c < r->careers.size(); ++c) {
        if (!data.has(r->careers[c].id)) continue;
        CareerProgress* p = progressMut(w, player, int(c));
        if (!p) return;
        p->joined = true;
        p->points = fxMax(fromQ16(data.getInt(r->careers[c].id, 0)), Real{});
    }
}

bool careerCommand(Simulation& sim, const Command& cmd) {
    if (cmd.type != kCmdCareer) return false;
    World& w = sim.world();
    const CareerRules* r = careerRules(w);
    if (!r || cmd.param < 0) return true;
    const int career = int(cmd.param >> 8);
    if (career >= int(r->careers.size()) || !r->careers[size_t(career)].open) return true;   // by invitation only
    const CareerOp op = CareerOp(cmd.param & 0xFF);
    if (op == CareerOp::Join) careerJoin(w, cmd.player, career);
    else if (op == CareerOp::Leave) careerLeave(w, cmd.player, career);
    return true;
}

void hashCareers(Simulation& sim, Hasher& h) {
    const World& w = sim.world();
    if (!careerRules(w)) return;
    for (size_t s = 0; s < sideCount<SideCareer>(w); ++s)
        for (auto& p : sideOf<SideCareer>(w, s).careers) { h.u32(p.joined); h.fx(p.points); }
}

void ioCareers(Simulation& sim, Archive& a) {
    World& w = sim.world();
    const CareerRules* r = careerRules(w);
    if (!r) return;
    uint32_t np = uint32_t(sideCount<SideCareer>(w)), nc = uint32_t(r->careers.size());
    a(np, nc);
    if (!a.writing() && (np != sideCount<SideCareer>(w) || nc != r->careers.size())) { a.fail(); return; }   // other rules
    for (size_t s = 0; s < np; ++s)
        for (auto& p : sideOf<SideCareer>(w, s).careers) a(p.joined, p.points);
}

} // namespace aiverse::game
