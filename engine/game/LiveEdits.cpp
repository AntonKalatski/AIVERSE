// LivePatch object edits for the built-in components of GameCore (engine/sim/LiveEdit.h, docs/livepatch.md
// Stage 31). Every writer validates first and leaves the World unchanged when it refuses. Only fields whose
// direct write keeps the module's derived state consistent are registered. Unit.type and Owner.player go through
// their gameplay owners (transformUnit / setUnitOwner, the paths of game.transform and game.set_owner).
#include "Internal.h"
#include "engine/sim/LiveEdit.h"
#include "LiveRules.h"
#include <charconv>
#include <map>

namespace aiverse::game {
namespace {
Vec3 vec(std::span<const int64_t> v) { return {fromQ16(v[0]), fromQ16(v[1]), fromQ16(v[2])}; }
} // namespace

void GameCore::registerLiveEdits(Simulation& sim) {
    registerLiveRules(sim);   // Stage 33: live data target "rules"
    // Transform.pos: mobile objects only. Structures own grid footprints (blocking, pathing); moving them needs the
    // construction owner, so they refuse. prevPos follows, so the paused frame shows the edit without a streak.
    sim.registerLiveEditField({"Transform", "pos", "Position", LiveEditValue::Vec3,
        [](Simulation& s, Entity e, std::span<const int64_t> v) {
            World& w = s.world();
            auto* t = w.tryGet<Transform>(e);
            if (!t || w.has<Footprint>(e)) return false;
            const Vec3 p = vec(v);
            t->pos = p; t->prevPos = p;
            return true;
        },
        [](const Simulation& s, Entity e, std::vector<int64_t>& out) {
            const auto* t = s.world().tryGetConst<Transform>(e);
            if (!t) return false;
            out = {q16(t->pos.x), q16(t->pos.y), q16(t->pos.z)};
            return true;
        }});
    sim.registerLiveEditField({"Transform", "yaw", "Yaw (turns)", LiveEditValue::Fixed,
        [](Simulation& s, Entity e, std::span<const int64_t> v) {
            auto* t = s.world().tryGet<Transform>(e);
            if (!t || v[0] < 0 || v[0] >= kQ16One) return false;
            t->yaw = fromQ16(v[0]);
            return true;
        },
        [](const Simulation& s, Entity e, std::vector<int64_t>& out) {
            const auto* t = s.world().tryGetConst<Transform>(e);
            if (!t) return false;
            out = {q16(t->yaw)};
            return true;
        }});
    // Unit.hp: (0, MaxHp stat]. Zero is a removal and goes through the Remove op (silent death owner).
    sim.registerLiveEditField({"Unit", "hp", "Health", LiveEditValue::Fixed,
        [this](Simulation& s, Entity e, std::span<const int64_t> v) {
            auto* u = s.world().tryGet<Unit>(e);
            if (!u || v[0] <= 0 || v[0] > q16(stat(s, e, Stat::MaxHp))) return false;
            u->hp = fromQ16(v[0]);
            return true;
        },
        [](const Simulation& s, Entity e, std::vector<int64_t>& out) {
            const auto* u = s.world().tryGetConst<Unit>(e);
            if (!u) return false;
            out = {q16(u->hp)};
            return true;
        }});
    sim.registerLiveEditField({"Unit", "energy", "Energy", LiveEditValue::Fixed,
        [this](Simulation& s, Entity e, std::span<const int64_t> v) {
            auto* u = s.world().tryGet<Unit>(e);
            if (!u || u->type >= rules_->types.size() || v[0] < 0 || v[0] > q16(rules_->types[u->type].maxEnergy))
                return false;
            u->energy = fromQ16(v[0]);
            return true;
        },
        [](const Simulation& s, Entity e, std::vector<int64_t>& out) {
            const auto* u = s.world().tryGetConst<Unit>(e);
            if (!u) return false;
            out = {q16(u->energy)};
            return true;
        }});
    sim.registerLiveEditField({"Unit", "facing", "Facing", LiveEditValue::Vec3,
        [](Simulation& s, Entity e, std::span<const int64_t> v) {
            auto* u = s.world().tryGet<Unit>(e);
            if (!u || (v[0] == 0 && v[1] == 0 && v[2] == 0)) return false;
            u->facing = vec(v);
            return true;
        },
        [](const Simulation& s, Entity e, std::vector<int64_t>& out) {
            const auto* u = s.world().tryGetConst<Unit>(e);
            if (!u) return false;
            out = {q16(u->facing.x), q16(u->facing.y), q16(u->facing.z)};
            return true;
        }});
    // Unit.type: rules type index through the type-change owner (stats, abilities, look); unit <-> structure refuses.
    sim.registerLiveEditField({"Unit", "type", "Type (rules index)", LiveEditValue::Integer,
        [this](Simulation& s, Entity e, std::span<const int64_t> v) {
            const auto* u = s.world().tryGetConst<Unit>(e);
            if (!u || v[0] < 0 || v[0] >= int64_t(rules_->types.size()) || u->hp <= Real{}) return false;
            if (v[0] == u->type) return true;
            return transformUnit(s, e, uint16_t(v[0]));
        },
        [](const Simulation& s, Entity e, std::vector<int64_t>& out) {
            const auto* u = s.world().tryGetConst<Unit>(e);
            if (!u) return false;
            out = {int64_t(u->type)};
            return true;
        }});
    // Owner.player: 0 = neutral .. last player slot, through the capture owner (counts, queues, orders, event).
    sim.registerLiveEditField({"Owner", "player", "Owner (player slot)", LiveEditValue::Integer,
        [this](Simulation& s, Entity e, std::span<const int64_t> v) {
            World& w = s.world();
            if (!w.has<Owner>(e) || !w.has<Unit>(e) || !w.has<Transform>(e) || w.get<Unit>(e).hp <= Real{}) return false;
            if (v[0] < 0 || v[0] >= int64_t(sideEconomySlots(w))) return false;
            setUnitOwner(s, e, uint8_t(v[0]));
            return true;
        },
        [](const Simulation& s, Entity e, std::vector<int64_t>& out) {
            const auto* o = s.world().tryGetConst<Owner>(e);
            if (!o) return false;
            out = {int64_t(o->player)};
            return true;
        }});
    // Spawn: the normal spawn owner (footprints, surface projection, starting stats) by rules type id.
    sim.registerLiveEditSpawn([this](Simulation& s, const std::string& type, uint8_t owner, Vec3 point) {
        const int index = rules_->findType(type);
        if (index < 0 || size_t(index) >= rules_->types.size()) return kNullEntity;
        return spawn(s, uint16_t(index), owner, point);
    });
    // Remove: a silent death (no death effects, rewards or kill credit) handled by the existing death owner at
    // the next tick, so cargo, garrisons, the kEvRemoved event and scripts see the normal removal path.
    sim.registerLiveEditRemove([](Simulation& s, Entity e) {
        auto* u = s.world().tryGet<Unit>(e);
        if (!u || u->hp <= Real{}) return false;
        u->hp = Real{};
        u->flags |= kUnitSilent;
        return true;
    });
}

// ---------------------------------------------------------------- Stage 33: rules tuning (LiveRules.h)
namespace {
using Overlay = std::map<std::string, std::map<std::string, int64_t>>;   // type -> field -> Fixed raw

bool bad(std::string* why, const std::string& reason) {
    if (why) *why = reason;
    return false;
}

std::vector<std::string> splitField(std::string_view f) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (true) {
        const auto dot = f.find('.', start);
        parts.emplace_back(f.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start));
        if (dot == std::string_view::npos) break;
        start = dot + 1;
    }
    return parts;
}

// Grammar check; positive: the value must be > 0 (otherwise >= 0).
bool tunableField(const std::string& field, bool& positive) {
    const auto p = splitField(field);
    positive = false;
    if (p.size() == 1) return p[0] == "sight";
    if (p.size() == 2) {
        if (p[0] == "health") { positive = p[1] == "max"; return p[1] == "max" || p[1] == "armor" || p[1] == "regen"; }
        if (p[0] == "move") { positive = true; return p[1] == "speed"; }
        if (p[0] == "cost") { positive = p[1] == "time"; return !p[1].empty(); }
        return false;
    }
    if (p.size() == 3 && p[0] == "weapons") {
        unsigned idx = 0;
        const auto r = std::from_chars(p[1].data(), p[1].data() + p[1].size(), idx);
        if (r.ec != std::errc{} || r.ptr != p[1].data() + p[1].size() || p[1].size() > 2 ||
            (p[1].size() > 1 && p[1][0] == '0'))
            return false;
        positive = p[2] == "range" || p[2] == "cooldown";
        return p[2] == "range" || p[2] == "minRange" || p[2] == "damage" || p[2] == "cooldown";
    }
    return false;
}

// The leaf's parent object in a rules JSON (nullptr: the game has no such block), and the leaf key.
const Json* leafParent(const Json& rules, const std::string& type, const std::string& field, std::string& key) {
    const Json& t = rules["types"][type];
    if (!t.isObject()) return nullptr;
    const auto p = splitField(field);
    key = p.back();
    if (p.size() == 1) return &t;
    if (p.size() == 2) {
        const Json& parent = t[p[0]];
        return parent.isObject() ? &parent : nullptr;
    }
    const Json& ws = t["weapons"];
    const std::size_t idx = std::size_t(std::stoul(p[1]));
    if (!ws.isArray() || idx >= ws.size() || !ws[idx].isObject()) return nullptr;
    return &ws[idx];
}

bool parseOverlay(const std::string& state, Overlay& out) {
    out.clear();
    if (state.empty()) return true;
    const Json j = Json::parse(state);
    if (!j.isObject()) return false;
    for (const auto& [type, fields] : j.members()) {
        if (!fields.isObject()) return false;
        for (const auto& [field, value] : fields.members()) {
            if (!value.isNumber()) return false;
            out[type][field] = q16(value.fx());
        }
    }
    return true;
}

std::string dumpOverlay(const Overlay& o) {
    Json j = Json::object();
    for (const auto& [type, fields] : o) {
        if (fields.empty()) continue;
        Json f = Json::object();
        for (const auto& [field, raw] : fields) f.set(field, Json::number(fromQ16(raw)));
        j.set(type, std::move(f));
    }
    return j.dump(-1);
}

bool sameStructure(const Rules& a, const Rules& b, std::string* why) {
    if (a.types.size() != b.types.size() || a.resources.size() != b.resources.size())
        return bad(why, "type or resource count changed");
    for (std::size_t i = 0; i < a.types.size(); ++i) {
        const UnitType& x = a.types[i];
        const UnitType& y = b.types[i];
        const std::string where = "type '" + x.id + "': ";
        if (x.id != y.id || x.structure != y.structure) return bad(why, where + "identity changed");
        if ((x.speed > Real{}) != (y.speed > Real{})) return bad(why, where + "mobility changed");
        if (x.weapons.size() != y.weapons.size()) return bad(why, where + "weapon count changed");
        for (std::size_t w = 0; w < x.weapons.size(); ++w)
            if (x.weapons[w].preciseCooldown != y.weapons[w].preciseCooldown) return bad(why, where + "weapon cadence mode changed");
        if (x.cost.size() != y.cost.size()) return bad(why, where + "cost resources changed");
        for (std::size_t k = 0; k < x.cost.size(); ++k)
            if (x.cost[k].res != y.cost[k].res) return bad(why, where + "cost resources changed");
    }
    return true;
}

Json candidateRules(const Json& base, const Overlay& o, std::string* why, bool& ok) {
    ok = false;
    Json cand = base;
    Json* types = cand.find("types");
    if (!types || !types->isObject()) { bad(why, "rules have no types block"); return cand; }
    for (const auto& [type, fields] : o) {
        Json* t = types->find(type);
        if (!t || !t->isObject()) { bad(why, "unknown type '" + type + "'"); return cand; }
        for (const auto& [field, raw] : fields) {
            const auto p = splitField(field);
            Json* parent = t;
            if (p.size() == 2) parent = t->find(p[0]);
            else if (p.size() == 3) {
                Json* ws = t->find("weapons");
                const std::size_t idx = std::size_t(std::stoul(p[1]));
                parent = ws && ws->isArray() && idx < ws->size() ? &ws->at(idx) : nullptr;
            }
            if (!parent || !parent->isObject()) { bad(why, "type '" + type + "' has no block for " + field); return cand; }
            if (const Json* leaf = parent->find(p.back()); leaf && !leaf->isNumber()) {
                bad(why, "type '" + type + "' " + field + " is not a number in the rules");
                return cand;
            }
            parent->set(p.back(), Json::number(fromQ16(raw)));
        }
    }
    ok = true;
    return cand;
}
} // namespace

bool rulesFromTuning(const Json& base, const Rules& live, const std::string& state, Rules& out, std::string* why) {
    Overlay o;
    try {
        if (!parseOverlay(state, o)) return bad(why, "tuning state");
        bool ok = false;
        const Json cand = candidateRules(base, o, why, ok);
        if (!ok) return false;
        out = loadRules(cand);
    } catch (const std::exception& e) {
        return bad(why, e.what());
    }
    return sameStructure(live, out, why);
}

bool foldRulesTuning(const Json& base, const Rules& live, const std::string& state, std::string_view payload,
                     std::string& next, std::string* why) {
    if (payload.empty() || payload.size() > kRulesTuningMaxBytes) return bad(why, "payload size");
    Overlay o;
    try {
        if (!parseOverlay(state, o)) return bad(why, "tuning state");
        const Json j = Json::parse(std::string(payload));
        if (!j.isObject() || j.size() != 1 || !j["set"].isArray()) return bad(why, "payload shape: {\"set\":[...]}");
        const Json& ops = j["set"];
        if (ops.size() == 0 || ops.size() > kRulesTuningMaxOps) return bad(why, "op count");
        for (const Json& op : ops.items()) {
            if (!op.isObject() || op.size() != 3 || !op["type"].isString() || !op["field"].isString() ||
                !op["value"].isNumber())
                return bad(why, "op shape: {\"type\",\"field\",\"value\"}");
            const std::string type = op.getStr("type"), field = op.getStr("field");
            bool positive = false;
            if (!tunableField(field, positive)) return bad(why, "field '" + field + "' is not tunable live");
            const Real v = op["value"].fx();
            if (v < Real{} || (positive && v == Real{})) return bad(why, type + " " + field + ": value out of range");
            const int ti = live.findType(type);
            if (ti < 0) return bad(why, "unknown type '" + type + "'");
            if (field == "move.speed" && (live.types[size_t(ti)].structure || live.types[size_t(ti)].speed <= Real{}))
                return bad(why, "type '" + type + "' is not mobile");
            std::string key;
            const Json* parent = leafParent(base, type, field, key);
            if (!parent) return bad(why, "type '" + type + "' has no block for " + field);
            const Json& baseLeaf = (*parent)[key];
            if (!baseLeaf.isNull() && !baseLeaf.isNumber()) return bad(why, type + " " + field + " is not a number in the rules");
            if (baseLeaf.isNumber() && baseLeaf.fx() == v) o[type].erase(field);   // back to the authored value
            else o[type][field] = q16(v);
        }
        bool ok = false;
        const Json cand = candidateRules(base, o, why, ok);
        if (!ok) return false;
        Rules parsed = loadRules(cand);
        if (!sameStructure(live, parsed, why)) return false;
    } catch (const std::exception& e) {
        return bad(why, e.what());
    }
    next = dumpOverlay(o);
    return true;
}

void copyRulesTuning(const Rules& from, Rules& to) {
    const std::size_t n = std::min(from.types.size(), to.types.size());
    for (std::size_t i = 0; i < n; ++i) {
        const UnitType& a = from.types[i];
        UnitType& b = to.types[i];
        b.maxHp = a.maxHp; b.armor = a.armor; b.regen = a.regen;
        b.speed = a.speed; b.transitSpeed = a.transitSpeed; b.sight = a.sight;
        for (std::size_t w = 0; w < a.weapons.size() && w < b.weapons.size(); ++w) {
            b.weapons[w].range = a.weapons[w].range;
            b.weapons[w].minRange = a.weapons[w].minRange;
            b.weapons[w].damage = a.weapons[w].damage;
            b.weapons[w].cooldown = a.weapons[w].cooldown;
        }
        for (std::size_t k = 0; k < a.cost.size() && k < b.cost.size(); ++k)
            if (a.cost[k].res == b.cost[k].res) b.cost[k].value = a.cost[k].value;
        b.buildTime = a.buildTime;
    }
}

Json rulesTuningSchema(const Rules& rules) {
    Json types = Json::array();
    for (const UnitType& t : rules.types) {
        Json f = Json::object();
        f.set("health.max", Json::number(t.maxHp));
        f.set("health.armor", Json::number(t.armor));
        f.set("health.regen", Json::number(t.regen));
        if (!t.structure && t.speed > Real{}) f.set("move.speed", Json::number(t.speed));
        f.set("sight", Json::number(t.sight));
        f.set("cost.time", Json::number(t.buildTime));
        for (const Amount& a : t.cost)
            if (a.res < rules.resources.size()) f.set("cost." + rules.resources[a.res].id, Json::number(a.value));
        for (std::size_t w = 0; w < t.weapons.size(); ++w) {
            const std::string p = "weapons." + std::to_string(w) + ".";
            f.set(p + "range", Json::number(t.weapons[w].range));
            f.set(p + "minRange", Json::number(t.weapons[w].minRange));
            f.set(p + "damage", Json::number(t.weapons[w].damage));
            f.set(p + "cooldown", Json::number(t.weapons[w].cooldown));
        }
        Json row = Json::object();
        row.set("type", Json::string(t.id));
        row.set("fields", std::move(f));
        types.push(std::move(row));
    }
    Json out = Json::object();
    out.set("target", Json::string("rules"));
    out.set("types", std::move(types));
    return out;
}

void GameCore::registerLiveRules(Simulation& sim) {
    if (!liveRulesBase_) return;
    LiveDataOwner owner;
    owner.target = "rules";
    owner.title = "Rules tuning";
    owner.maxBytes = kRulesTuningMaxBytes;
    owner.save = [](const Simulation&) { return std::string("{}"); };   // base: no overlay
    owner.fold = [this](const Simulation&, const std::string& state, std::string_view payload, std::string& next,
                        std::string* why) {
        return foldRulesTuning(*liveRulesBase_, *rules_, state, payload, next, why);
    };
    // Same for a live reload and a restore: only rules values change, no object state is migrated.
    // In place: RulesConfig shares this object, and references into rules().types stay valid. A restore
    // reinstalls the saved tuning state, so snapshots need no copy of the rules.
    owner.install = [this](Simulation&, const std::string& state, bool) {
        Rules parsed;
        if (!rulesFromTuning(*liveRulesBase_, *rules_, state, parsed, nullptr)) return false;
        copyRulesTuning(parsed, *rules_);
        return true;
    };
    sim.registerLiveData(std::move(owner));
}

} // namespace aiverse::game
