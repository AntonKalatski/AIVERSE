// LivePatch Stage 39: Lua twin of a native module (see NativeLua.h).
#include "NativeLua.h"
#include "GameCore.h"
#include "Script.h"
#include "ScriptInternal.h"
#include <array>
#include <iostream>
#include <set>

namespace aiverse::game {
namespace {
using namespace script;

constexpr const char* kValuesMeta = "aiverse.twin.values";
constexpr const char* kArraysMeta = "aiverse.twin.arrays";
constexpr std::size_t kTwinMemory = 64u * 1024u * 1024u;
constexpr std::size_t kMaxKey = 128;
constexpr std::size_t kMaxArray = std::size_t(1) << 20;

struct TwinCtx {
    NativeState* state = nullptr;
    bool readOnly = false;
};
TwinCtx& twinOf(Vm& vm) { return *static_cast<TwinCtx*>(vm.owner); }

bool keyArg(lua_State* L, Vm& vm, std::string& key, const char* what) {
    if (lua_type(L, 2) != LUA_TSTRING) { vm.err = std::string(what) + ": key must be a string"; return false; }
    std::size_t n = 0;
    const char* s = lua_tolstring(L, 2, &n);
    if (n == 0 || n > kMaxKey) { vm.err = std::string(what) + ": key must have 1..128 characters"; return false; }
    key.assign(s, n);
    return true;
}
NativeState* stateFor(Vm& vm, bool write, const char* what) {
    TwinCtx& c = twinOf(vm);
    if (!c.state) { vm.err = std::string(what) + ": module state is only available inside a hook"; return nullptr; }
    if (write && c.readOnly) { vm.err = std::string(what) + ": module state is read-only in this hook"; return nullptr; }
    return c.state;
}
int valuesIndex(lua_State* L, Vm& vm) {
    std::string key;
    NativeState* st = stateFor(vm, false, "s.v");
    if (!st || !keyArg(L, vm, key, "s.v")) return -1;
    const auto it = st->values.find(key);
    if (it == st->values.end()) lua_pushnil(L);
    else lua_pushinteger(L, lua_Integer(it->second));
    return 1;
}
int valuesNewIndex(lua_State* L, Vm& vm) {
    std::string key;
    NativeState* st = stateFor(vm, true, "s.v");
    if (!st || !keyArg(L, vm, key, "s.v")) return -1;
    if (lua_isnil(L, 3)) st->values.erase(key);
    else if (lua_isinteger(L, 3)) st->values[key] = int64_t(lua_tointeger(L, 3));
    else return fail(vm, "s.v." + key + ": integer expected (store fx values raw: fx.rawof(x))");
    return 0;
}
int arraysIndex(lua_State* L, Vm& vm) {
    std::string key;
    NativeState* st = stateFor(vm, false, "s.a");
    if (!st || !keyArg(L, vm, key, "s.a")) return -1;
    const auto it = st->arrays.find(key);
    if (it == st->arrays.end()) { lua_pushnil(L); return 1; }
    lua_createtable(L, int(it->second.size()), 0);
    for (std::size_t i = 0; i < it->second.size(); ++i) {
        lua_pushinteger(L, lua_Integer(it->second[i]));
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    return 1;
}
int arraysNewIndex(lua_State* L, Vm& vm) {
    std::string key;
    NativeState* st = stateFor(vm, true, "s.a");
    if (!st || !keyArg(L, vm, key, "s.a")) return -1;
    if (lua_isnil(L, 3)) { st->arrays.erase(key); return 0; }
    if (lua_type(L, 3) != LUA_TTABLE) return fail(vm, "s.a." + key + ": table of integers expected");
    const std::size_t n = lua_rawlen(L, 3);
    if (n > kMaxArray) return fail(vm, "s.a." + key + ": more than 1048576 values");
    std::vector<int64_t> values;
    values.reserve(n);
    for (std::size_t i = 1; i <= n; ++i) {
        lua_rawgeti(L, 3, lua_Integer(i));
        const bool ok = lua_isinteger(L, -1);
        const int64_t v = ok ? int64_t(lua_tointeger(L, -1)) : 0;
        lua_pop(L, 1);
        if (!ok) return fail(vm, "s.a." + key + "[" + std::to_string(i) + "]: integer expected (fx values raw: fx.rawof(x))");
        values.push_back(v);
    }
    st->arrays[key] = std::move(values);
    return 0;
}
// twin.resource_name(i) / twin.type_name(i): names for the rules indices C++ modules keep in NativeState (the game
// table takes names). nil for an index out of range. Pure queries.
int twinResourceName(lua_State* L, Vm& vm) {
    int64_t i;
    if (!argInt(L, vm, 1, i, "twin.resource_name")) return -1;
    if (!vm.module) return fail(vm, "twin.resource_name: only inside a hook");
    const auto& list = vm.module->rules().resources;
    if (i < 0 || i >= int64_t(list.size())) lua_pushnil(L);
    else lua_pushlstring(L, list[std::size_t(i)].id.data(), list[std::size_t(i)].id.size());
    return 1;
}
int twinTypeName(lua_State* L, Vm& vm) {
    int64_t i;
    if (!argInt(L, vm, 1, i, "twin.type_name")) return -1;
    if (!vm.module) return fail(vm, "twin.type_name: only inside a hook");
    const auto& list = vm.module->rules().types;
    if (i < 0 || i >= int64_t(list.size())) lua_pushnil(L);
    else lua_pushlstring(L, list[std::size_t(i)].id.data(), list[std::size_t(i)].id.size());
    return 1;
}
int frozenGlobal(lua_State* L, Vm& vm) {
    const char* name = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "?";
    return fail(vm, std::string("global '") + name + "': a Lua twin keeps no state of its own, store it in s.v / s.a");
}

// Hook functions in the order of Fn.
enum Fn : int { kTick, kCommand, kScriptCommand, kFilterCommand, kUnitSpeed, kAllowSend, kDamage, kUnitDied, kAssault,
                kAllowDefeat, kGarrison, kUpgrade, kFnCount };
struct FnInfo { const char* name; uint32_t hook; };   // hook 0: always called by the engine
constexpr std::array<FnInfo, kFnCount> kFns{{
    {"tick", 0}, {"command", 0}, {"script_command", 0}, {"filter_command", kNativeHookCommand},
    {"unit_speed", kHookSpeed}, {"allow_send", kHookSend}, {"damage", kHookDamage}, {"unit_died", kHookDeath},
    {"assault", kHookAssault}, {"allow_defeat", kHookDefeat}, {"garrison_growth", kNativeHookGarrison},
    {"upgrade_order", kNativeHookUpgrade}}};

void pushCommand(lua_State* L, const Command& c) {
    lua_createtable(L, 0, 12);
    auto field = [&](const char* k, int64_t v) { lua_pushinteger(L, lua_Integer(v)); lua_setfield(L, -2, k); };
    field("type", c.type);
    field("player", c.player);
    field("param", c.param);
    field("flags", c.flags);
    field("tick", c.tick);
    field("seq", c.seq);
    field("target", int64_t(c.target.packed()));
    pushFx(L, c.point.x); lua_setfield(L, -2, "x");
    pushFx(L, c.point.y); lua_setfield(L, -2, "y");
    pushFx(L, c.point.z); lua_setfield(L, -2, "z");
    lua_createtable(L, int(c.units.size()), 0);
    for (std::size_t i = 0; i < c.units.size(); ++i) {
        lua_pushinteger(L, lua_Integer(c.units[i].packed()));
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    lua_setfield(L, -2, "units");
    lua_createtable(L, int(c.args.size()), 0);
    for (std::size_t i = 0; i < c.args.size(); ++i) {
        lua_pushinteger(L, lua_Integer(c.args[i]));
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    lua_setfield(L, -2, "args");
}
// Fixed result: fx or integer; false when the value is neither.
bool readFx(lua_State* L, int idx, Real& out) {
    if (Real* f = testFx(L, idx)) { out = *f; return true; }
    if (lua_isinteger(L, idx)) { out = Real::fromInt(int64_t(lua_tointeger(L, idx))); return true; }
    return false;
}
bool truthy(lua_State* L, int idx, bool nilDefault) { return lua_isnil(L, idx) ? nilDefault : lua_toboolean(L, idx) != 0; }

class LuaTwin final : public NativeModule {
public:
    LuaTwin(std::shared_ptr<NativeModule> base, std::string id) : base_(std::move(base)), id_(std::move(id)) {
        tickAccess_ = base_->tickAccess();   // the twin implements the same module: held to the same declared access
    }

    bool load(const std::string& source, std::string* why) {
        auto fail = [&](const std::string& r) { if (why) *why = "lua:" + id_ + ": " + r; return false; };
        vm_.owner = &ctx_;
        vm_.log = [this](bool error, const std::string& text) {
            std::cerr << "[lua:" << id_ << "]" << (error ? " error: " : " ") << text << '\n';
        };
        if (!vm_.open(Mode::Sim, kTwinMemory)) return fail("cannot create the Lua state");
        lua_State* L = vm_.L;
        openGameApi(vm_);
        luaL_newmetatable(L, kValuesMeta);
        lua_pushcfunction(L, bind<valuesIndex>); lua_setfield(L, -2, "__index");
        lua_pushcfunction(L, bind<valuesNewIndex>); lua_setfield(L, -2, "__newindex");
        lua_pop(L, 1);
        luaL_newmetatable(L, kArraysMeta);
        lua_pushcfunction(L, bind<arraysIndex>); lua_setfield(L, -2, "__index");
        lua_pushcfunction(L, bind<arraysNewIndex>); lua_setfield(L, -2, "__newindex");
        lua_pop(L, 1);
        lua_createtable(L, 0, 3);                          // s
        lua_newuserdatauv(L, 1, 0); luaL_setmetatable(L, kValuesMeta); lua_setfield(L, -2, "v");
        lua_newuserdatauv(L, 1, 0); luaL_setmetatable(L, kArraysMeta); lua_setfield(L, -2, "a");
        lua_pushlstring(L, id_.data(), id_.size()); lua_setfield(L, -2, "id");
        stateRef_ = luaL_ref(L, LUA_REGISTRYINDEX);
        static const luaL_Reg twinApi[] = {{"resource_name", bindQ<twinResourceName>}, {"type_name", bindQ<twinTypeName>},
                                           {nullptr, nullptr}};
        luaL_newlib(L, twinApi);
        lua_setglobal(L, "twin");

        std::string error;
        if (!loadChunk(vm_, id_ + ".twin.lua", source, error)) return fail(error);
        // The top level runs while the reload is validated (no world bound): it may only define functions and
        // constants, so the world API is hidden until it returns.
        static const char* const kWorldApi[] = {"game", "field", "raid", "progression", "encounters"};
        for (const char* name : kWorldApi) {
            lua_getglobal(L, name);
            lua_setfield(L, LUA_REGISTRYINDEX, (std::string("aiverse.twin.hidden.") + name).c_str());
            lua_pushnil(L);
            lua_setglobal(L, name);
        }
        lua_getglobal(L, "math");
        lua_getfield(L, -1, "random");
        lua_setfield(L, LUA_REGISTRYINDEX, "aiverse.twin.hidden.random");
        lua_pushnil(L);
        lua_setfield(L, -2, "random");
        lua_pop(L, 1);
        vm_.used = 0;
        vm_.exceeded = false;
        const bool ran = protectedCall(vm_, 0, 0, &error);
        for (const char* name : kWorldApi) {
            lua_getfield(L, LUA_REGISTRYINDEX, (std::string("aiverse.twin.hidden.") + name).c_str());
            lua_setglobal(L, name);
        }
        lua_getglobal(L, "math");
        lua_getfield(L, LUA_REGISTRYINDEX, "aiverse.twin.hidden.random");
        lua_setfield(L, -2, "random");
        lua_pop(L, 1);
        if (!ran) return fail("top level: " + error);
        const uint32_t declared = base_->hooks();
        for (int i = 0; i < kFnCount; ++i) {
            lua_getglobal(L, kFns[std::size_t(i)].name);
            const int type = lua_type(L, -1);
            if (type == LUA_TFUNCTION) {
                if (kFns[std::size_t(i)].hook && !(declared & kFns[std::size_t(i)].hook)) {
                    lua_pop(L, 1);
                    return fail(std::string(kFns[std::size_t(i)].name) +
                                ": the C++ module does not declare this hook in hooks(), the engine never calls it");
                }
                refs_[std::size_t(i)] = luaL_ref(L, LUA_REGISTRYINDEX);
            } else {
                lua_pop(L, 1);
                if (type != LUA_TNIL) return fail(std::string(kFns[std::size_t(i)].name) + ": must be a function");
            }
        }
        // Freeze globals: hooks cannot hide state from snapshots, replays and checksums.
        lua_pushglobaltable(L);
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, bind<frozenGlobal>); lua_setfield(L, -2, "__newindex");
        lua_setmetatable(L, -2);
        lua_pop(L, 1);
        return true;
    }

    const NativeModule& base() const { return *base_; }
    LuaTwinStatus status() const { return {true, errors_, lastError_}; }

    // ---- delegated to the C++ module: configuration, edit fields, inspection, presentation
    void setup(GameCore& g, Simulation& s, NativeState& st, const Json& config) const override { base_->setup(g, s, st, config); }
    void inspectComponents(World& w, Entity e, Json& c, Json& sc) const override { base_->inspectComponents(w, e, c, sc); }
    bool inspectWriteback(const std::string& c, const std::string& f, const Json& v, const Json& cur, Json& out) const override {
        return base_->inspectWriteback(c, f, v, cur, out);
    }
    void liveEditFields(std::vector<LiveEditDecl>& out) const override { base_->liveEditFields(out); }
    bool liveEditWrite(GameCore& g, Simulation& s, NativeState& st, Entity e, const std::string& c, const std::string& f,
                       std::span<const int64_t> v) const override {
        return base_->liveEditWrite(g, s, st, e, c, f, v);
    }
    bool liveEditRead(const Simulation& s, const NativeState& st, Entity e, const std::string& c, const std::string& f,
                      std::vector<int64_t>& out) const override {
        return base_->liveEditRead(s, st, e, c, f, out);
    }
    bool liveConfigSupported() const override { return base_->liveConfigSupported(); }
    bool liveConfig(GameCore& g, Simulation& s, NativeState& st, const Json& prev, const Json& next, bool migrate) const override {
        return base_->liveConfig(g, s, st, prev, next, migrate);
    }
    bool adoptState(GameCore& g, Simulation& s, NativeState& st) const override { return base_->adoptState(g, s, st); }
    uint32_t hooks() const override { return base_->hooks(); }
    void sceneBodies(GameCore& g, Simulation& s, const NativeState& st, std::vector<Body>& out) const override {
        base_->sceneBodies(g, s, st, out);
    }
    Json viewSnapshot(GameCore& g, Simulation& s, uint8_t viewer) const override { return base_->viewSnapshot(g, s, viewer); }

    // ---- logic: the twin's function when defined, otherwise the C++ hook
    void tick(GameCore& g, Simulation& s, NativeState& st) const override {
        if (!defined(kTick)) return base_->tick(g, s, st);
        Scope c(*this, g, s, &st, false, kTick);
        c.run(1, 0);
    }
    void command(GameCore& g, Simulation& s, NativeState& st, const Command& cmd) const override {
        if (!defined(kCommand)) return base_->command(g, s, st, cmd);
        Scope c(*this, g, s, &st, false, kCommand);
        pushCommand(vm_.L, cmd);
        c.run(2, 0);
    }
    bool scriptCommand(GameCore& g, Simulation& s, NativeState& st, const ScriptCommandDef& def, const Command& cmd) const override {
        if (!defined(kScriptCommand)) return base_->scriptCommand(g, s, st, def, cmd);
        Scope c(*this, g, s, &st, false, kScriptCommand);
        lua_pushlstring(vm_.L, def.id.data(), def.id.size());
        pushCommand(vm_.L, cmd);
        return c.run(3, 1) && truthy(vm_.L, -1, false);
    }
    bool filterCommand(GameCore& g, Simulation& s, NativeState& st, Command& cmd) const override {
        if (!defined(kFilterCommand)) return base_->filterCommand(g, s, st, cmd);
        Scope c(*this, g, s, &st, false, kFilterCommand);
        pushCommand(vm_.L, cmd);
        return !c.run(2, 1) || truthy(vm_.L, -1, true);
    }
    void unitSpeed(GameCore& g, Simulation& s, const NativeState& st, Entity e, Real& add, Real& mul) const override {
        if (!defined(kUnitSpeed)) return base_->unitSpeed(g, s, st, e, add, mul);
        Scope c(*this, g, s, const_cast<NativeState*>(&st), true, kUnitSpeed);
        pushEntity(vm_.L, e);
        pushFx(vm_.L, add);
        pushFx(vm_.L, mul);
        if (!c.run(4, 2)) return;
        Real a = add, m = mul;
        if (!readFx(vm_.L, -2, a) || !readFx(vm_.L, -1, m)) return c.error("must return add, mul (fx or integers)");
        add = a;
        mul = m;
    }
    bool allowSend(GameCore& g, Simulation& s, const NativeState& st, Entity from, Entity to) const override {
        if (!defined(kAllowSend)) return base_->allowSend(g, s, st, from, to);
        Scope c(*this, g, s, const_cast<NativeState*>(&st), true, kAllowSend);
        pushEntity(vm_.L, from);
        pushEntity(vm_.L, to);
        return !c.run(3, 1) || truthy(vm_.L, -1, true);
    }
    bool damage(GameCore& g, Simulation& s, NativeState& st, Entity target, Entity source, Real& dmg) const override {
        if (!defined(kDamage)) return base_->damage(g, s, st, target, source, dmg);
        Scope c(*this, g, s, &st, false, kDamage);
        pushEntity(vm_.L, target);
        pushEntity(vm_.L, source);
        pushFx(vm_.L, dmg);
        if (!c.run(4, 2)) return false;
        if (!lua_isnil(vm_.L, -1)) {
            Real d;
            if (!readFx(vm_.L, -1, d)) { c.error("second result must be the damage (fx or integer)"); return false; }
            dmg = d;
        }
        return truthy(vm_.L, -2, false);
    }
    void unitDied(GameCore& g, Simulation& s, NativeState& st, Entity e, uint8_t owner, Vec3 pos, bool silent) const override {
        if (!defined(kUnitDied)) return base_->unitDied(g, s, st, e, owner, pos, silent);
        Scope c(*this, g, s, &st, false, kUnitDied);
        pushEntity(vm_.L, e);
        lua_pushinteger(vm_.L, owner);
        pushFx(vm_.L, pos.x);
        pushFx(vm_.L, pos.y);
        pushFx(vm_.L, pos.z);
        lua_pushboolean(vm_.L, silent);
        c.run(7, 0);
    }
    void assault(GameCore& g, Simulation& s, NativeState& st, Entity structure, uint8_t attacker, uint8_t defender,
                 int attackerLost, int defenderLost) const override {
        if (!defined(kAssault)) return base_->assault(g, s, st, structure, attacker, defender, attackerLost, defenderLost);
        Scope c(*this, g, s, &st, false, kAssault);
        pushEntity(vm_.L, structure);
        lua_pushinteger(vm_.L, attacker);
        lua_pushinteger(vm_.L, defender);
        lua_pushinteger(vm_.L, attackerLost);
        lua_pushinteger(vm_.L, defenderLost);
        c.run(6, 0);
    }
    bool allowDefeat(GameCore& g, Simulation& s, const NativeState& st, uint8_t player) const override {
        if (!defined(kAllowDefeat)) return base_->allowDefeat(g, s, st, player);
        Scope c(*this, g, s, const_cast<NativeState*>(&st), true, kAllowDefeat);
        lua_pushinteger(vm_.L, player);
        return !c.run(2, 1) || truthy(vm_.L, -1, true);
    }
    void garrisonGrowth(GameCore& g, Simulation& s, NativeState& st, Entity e, uint8_t owner, Real& rate, int& cap) const override {
        if (!defined(kGarrison)) return base_->garrisonGrowth(g, s, st, e, owner, rate, cap);
        Scope c(*this, g, s, &st, false, kGarrison);
        pushEntity(vm_.L, e);
        lua_pushinteger(vm_.L, owner);
        pushFx(vm_.L, rate);
        lua_pushinteger(vm_.L, cap);
        if (!c.run(5, 2)) return;
        Real r;
        if (!readFx(vm_.L, -2, r) || !lua_isinteger(vm_.L, -1)) return c.error("must return rate (fx), cap (integer)");
        rate = r;
        cap = int(lua_tointeger(vm_.L, -1));
    }
    bool upgradeOrder(GameCore& g, Simulation& s, NativeState& st, Entity e, uint8_t player, uint16_t& type, Real& cost,
                      Real& time) const override {
        if (!defined(kUpgrade)) return base_->upgradeOrder(g, s, st, e, player, type, cost, time);
        Scope c(*this, g, s, &st, false, kUpgrade);
        pushEntity(vm_.L, e);
        lua_pushinteger(vm_.L, player);
        lua_pushinteger(vm_.L, type);
        pushFx(vm_.L, cost);
        pushFx(vm_.L, time);
        if (!c.run(6, 4)) return true;
        if (!lua_isnil(vm_.L, -3)) {
            if (!lua_isinteger(vm_.L, -3) || lua_tointeger(vm_.L, -3) < 0 || lua_tointeger(vm_.L, -3) > 65535) {
                c.error("type must be an integer type index");
                return true;
            }
            type = uint16_t(lua_tointeger(vm_.L, -3));
        }
        Real v;
        if (!lua_isnil(vm_.L, -2)) { if (!readFx(vm_.L, -2, v)) { c.error("cost must be fx"); return true; } cost = v; }
        if (!lua_isnil(vm_.L, -1)) { if (!readFx(vm_.L, -1, v)) { c.error("time must be fx"); return true; } time = v; }
        return truthy(vm_.L, -4, true);
    }

private:
    // One call into the twin: binds world and state, pushes the function and `s`, restores the stack on exit.
    class Scope {
    public:
        Scope(const LuaTwin& t, GameCore& g, Simulation& s, NativeState* st, bool readOnly, Fn fn)
            : t_(t), fn_(fn), top_(lua_gettop(t.vm_.L)) {
            Vm& vm = t_.vm_;
            vm.module = &g;
            vm.sim = &s;
            vm.spatialOk = false;
            vm.used = 0;
            vm.exceeded = false;
            t_.ctx_.state = st;
            t_.ctx_.readOnly = readOnly;
            lua_rawgeti(vm.L, LUA_REGISTRYINDEX, t_.refs_[std::size_t(fn)]);
            lua_rawgeti(vm.L, LUA_REGISTRYINDEX, t_.stateRef_);
        }
        ~Scope() {
            lua_settop(t_.vm_.L, top_);
            t_.ctx_.state = nullptr;
            t_.ctx_.readOnly = false;
            t_.vm_.sim = nullptr;
            t_.vm_.module = nullptr;
            t_.vm_.spatialOk = false;
        }
        bool run(int nargs, int nresults) {
            std::string err;
            if (protectedCall(t_.vm_, nargs, nresults, &err)) return true;
            error(err);
            lua_settop(t_.vm_.L, top_);
            for (int i = 0; i < nresults; ++i) lua_pushnil(t_.vm_.L);   // callers read defaults from nil
            return false;
        }
        void error(const std::string& what) const { t_.report(kFns[std::size_t(fn_)].name, what); }
    private:
        const LuaTwin& t_;
        Fn fn_;
        int top_;
    };

    bool defined(Fn fn) const { return refs_[std::size_t(fn)] != LUA_NOREF; }
    void report(const char* hook, const std::string& what) const {
        ++errors_;
        lastError_ = std::string(hook) + ": " + what;
        if (logged_.size() < 64 && logged_.insert(lastError_).second)
            std::cerr << "[lua:" << id_ << "] " << lastError_ << '\n';
    }

    std::shared_ptr<NativeModule> base_;
    std::string id_;
    mutable Vm vm_;
    mutable TwinCtx ctx_;
    int stateRef_ = LUA_NOREF;
    std::array<int, kFnCount> refs_ = [] { std::array<int, kFnCount> r{}; r.fill(LUA_NOREF); return r; }();
    mutable uint64_t errors_ = 0;
    mutable std::string lastError_;
    mutable std::set<std::string> logged_;
};
} // namespace

std::shared_ptr<NativeModule> makeLuaTwin(std::shared_ptr<NativeModule> base, const std::string& id,
                                          const std::string& source, std::string* why) {
    if (!base) { if (why) *why = "lua:" + id + ": no C++ module to shadow"; return nullptr; }
    if (const auto* twin = dynamic_cast<const LuaTwin*>(base.get())) {
        (void)twin;
        if (why) *why = "lua:" + id + ": a twin cannot shadow another twin";
        return nullptr;
    }
    auto twin = std::make_shared<LuaTwin>(std::move(base), id);
    if (!twin->load(source, why)) return nullptr;
    return twin;
}
LuaTwinStatus luaTwinStatus(const NativeModule& instance) {
    if (const auto* t = dynamic_cast<const LuaTwin*>(&instance)) return t->status();
    return {};
}
const NativeModule& luaTwinBase(const NativeModule& instance) {
    if (const auto* t = dynamic_cast<const LuaTwin*>(&instance)) return t->base();
    return instance;
}
} // namespace aiverse::game
