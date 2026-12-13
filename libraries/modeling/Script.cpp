// Modeling library M5: Lua model scripts and LivePatch model packets.
//
// runModelingScript runs a sandboxed Lua 5.4 chunk that builds an ordinary model document (the same JSON the
// MCP operations edit), so a loop or a formula can place hundreds of nodes in a few lines. The state has only
// base/string/table/math/utf8, no load/dofile/require/os/io, a memory cap and an instruction budget. Floats are
// allowed: a model script is authoring, not simulation (the float guard of aiverse_luaconf.h stays off).
//
// livePatchModelPacket wraps an exported GLB in the LivePatch LPMDL1 frame (engine/livepatch/AssetPatch.h), so
// an agent can show a changed model on a paused game through livepatch_propose without rebuilding the game.
#include <aiverselib/modeling/Modeling.h>
#include <aiverselib/modeling/Generators.h>
#include <cstdio>
#include "engine/livepatch/AssetPatch.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}
namespace aiverse::modeling {
namespace {
constexpr size_t kMaxSource = 256 * 1024;
constexpr size_t kMaxMemory = 64u * 1024u * 1024u;
constexpr int kHookStep = 1000;
constexpr long kMaxSteps = 50000; // x kHookStep = 50M VM instructions
constexpr int kMaxDepth = 32;

struct State {
    size_t used = 0;
    long steps = 0;
    LuaCtx ctx{}; // noFloats = 0: authoring script
    Json document;
    Json parameters;
    Json log = Json::array();
    int autoId = 0;
    GeometryCache cache; // place() builds the document so far; node meshes are reused between calls
};
State *state(lua_State *L) {
    return static_cast<State *>(static_cast<LuaCtx *>(*static_cast<LuaCtx **>(lua_getextraspace(L)))->user);
}
void *allocate(void *ud, void *p, size_t old, size_t size) {
    auto *s = static_cast<State *>(ud);
    const size_t before = p ? old : 0;
    if (size == 0) {
        s->used -= before;
        std::free(p);
        return nullptr;
    }
    if (size > before && s->used - before + size > kMaxMemory) return nullptr;
    void *q = std::realloc(p, size);
    if (q) s->used = s->used - before + size;
    return q;
}
void hook(lua_State *L, lua_Debug *) {
    if (++state(L)->steps > kMaxSteps) luaL_error(L, "model script exceeded its instruction budget");
}

// ---- Lua <-> Json
Json toJson(lua_State *L, int index, int depth);
bool sequence(lua_State *L, int index, size_t &n) {
    n = lua_rawlen(L, index);
    size_t keys = 0;
    lua_pushnil(L);
    while (lua_next(L, index)) {
        lua_pop(L, 1);
        if (++keys > n) {
            lua_pop(L, 1);
            return false;
        }
    }
    return keys == n && n > 0;
}
Json toJson(lua_State *L, int index, int depth) {
    index = lua_absindex(L, index);
    switch (lua_type(L, index)) {
    case LUA_TNIL: return Json();
    case LUA_TBOOLEAN: return Json::fromBool(lua_toboolean(L, index) != 0);
    case LUA_TNUMBER:
        if (lua_isinteger(L, index)) return Json::number(int64_t(lua_tointeger(L, index)));
        {
            const double v = lua_tonumber(L, index);
            if (!std::isfinite(v)) luaL_error(L, "model values must be finite numbers");
            return Json::number(v, 6);
        }
    case LUA_TSTRING: {
        size_t n = 0;
        const char *s = lua_tolstring(L, index, &n);
        return Json::string(std::string(s, n));
    }
    case LUA_TTABLE: {
        if (depth > kMaxDepth) luaL_error(L, "model tables nest deeper than %d levels", kMaxDepth);
        luaL_checkstack(L, 4, "model table");
        size_t n = 0;
        if (sequence(L, index, n)) {
            auto a = Json::array();
            for (size_t i = 1; i <= n; ++i) {
                lua_rawgeti(L, index, lua_Integer(i));
                a.push(toJson(L, -1, depth + 1));
                lua_pop(L, 1);
            }
            return a;
        }
        // Object: keys must be strings; sorted so the document text does not depend on Lua's hash order.
        std::vector<std::string> keys;
        lua_pushnil(L);
        while (lua_next(L, index)) {
            lua_pop(L, 1);
            if (lua_type(L, -1) != LUA_TSTRING) luaL_error(L, "model table keys must be strings (or a 1..n list)");
            keys.emplace_back(lua_tostring(L, -1));
        }
        std::sort(keys.begin(), keys.end());
        auto o = Json::object();
        for (auto &k : keys) {
            lua_getfield(L, index, k.c_str());
            o.set(k, toJson(L, -1, depth + 1));
            lua_pop(L, 1);
        }
        return o;
    }
    default: luaL_error(L, "model values must be nil, booleans, numbers, strings or tables");
    }
    return Json();
}
void pushJson(lua_State *L, const Json &j, int depth = 0) {
    luaL_checkstack(L, 4, "model value");
    if (depth > kMaxDepth) {
        lua_pushnil(L);
        return;
    }
    switch (j.type()) {
    case Json::Type::Null: lua_pushnil(L); break;
    case Json::Type::Bool: lua_pushboolean(L, j.boolean()); break;
    case Json::Type::Number: {
        const double v = j.toDouble();
        if (std::floor(v) == v && std::abs(v) < 9e15) lua_pushinteger(L, lua_Integer(v));
        else lua_pushnumber(L, v);
        break;
    }
    case Json::Type::String: lua_pushstring(L, j.str().c_str()); break;
    case Json::Type::Array:
        lua_createtable(L, int(j.size()), 0);
        for (size_t i = 0; i < j.size(); ++i) {
            pushJson(L, j[i], depth + 1);
            lua_rawseti(L, -2, lua_Integer(i + 1));
        }
        break;
    case Json::Type::Object:
        lua_createtable(L, 0, int(j.size()));
        for (auto &[k, v] : j.members()) {
            pushJson(L, v, depth + 1);
            lua_setfield(L, -2, k.c_str());
        }
        break;
    }
}

// Rotation helpers (stage M10), quaternions {x, y, z, w} like node rotations; angles in degrees.
// euler(x, y, z): X first, then Y, then Z (same order as the transform modifier); axisAngle(axis, deg);
// qmul(a, b): a after b; lookAt(dir, up?): +Z toward dir, +Y toward up; qrotate(q, v).
const char *kRotationPrelude = R"LUA(
local rad = math.pi / 180
function axisAngle(a, deg)
  local l = math.sqrt(a[1] * a[1] + a[2] * a[2] + a[3] * a[3])
  if l < 1e-12 then return {0, 0, 0, 1} end
  local h = deg * rad * 0.5
  local s = math.sin(h) / l
  return {a[1] * s, a[2] * s, a[3] * s, math.cos(h)}
end
function qmul(a, b)
  return {a[4] * b[1] + a[1] * b[4] + a[2] * b[3] - a[3] * b[2],
          a[4] * b[2] - a[1] * b[3] + a[2] * b[4] + a[3] * b[1],
          a[4] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[4],
          a[4] * b[4] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3]}
end
function euler(x, y, z)
  return qmul(axisAngle({0, 0, 1}, z or 0), qmul(axisAngle({0, 1, 0}, y or 0), axisAngle({1, 0, 0}, x or 0)))
end
function qrotate(q, v)
  local u = {q[1], q[2], q[3]}
  local function cross(a, b) return {a[2] * b[3] - a[3] * b[2], a[3] * b[1] - a[1] * b[3], a[1] * b[2] - a[2] * b[1]} end
  local t = cross(u, v)
  t = {2 * t[1], 2 * t[2], 2 * t[3]}
  local c = cross(u, t)
  return {v[1] + q[4] * t[1] + c[1], v[2] + q[4] * t[2] + c[2], v[3] + q[4] * t[3] + c[3]}
end
function lookAt(dir, up)
  up = up or {0, 1, 0}
  local function norm(a) local l = math.sqrt(a[1] * a[1] + a[2] * a[2] + a[3] * a[3]); return {a[1] / l, a[2] / l, a[3] / l}, l end
  local function cross(a, b) return {a[2] * b[3] - a[3] * b[2], a[3] * b[1] - a[1] * b[3], a[1] * b[2] - a[2] * b[1]} end
  local z = norm(dir)
  local x, l = norm(cross(up, z))
  if l < 1e-6 then x = norm(cross(math.abs(z[2]) < 0.9 and {0, 1, 0} or {1, 0, 0}, z)) end
  local y = cross(z, x)
  local tr = x[1] + y[2] + z[3]
  local q
  if tr > 0 then
    local s = math.sqrt(tr + 1) * 2
    q = {(y[3] - z[2]) / s, (z[1] - x[3]) / s, (x[2] - y[1]) / s, s / 4}
  elseif x[1] > y[2] and x[1] > z[3] then
    local s = math.sqrt(1 + x[1] - y[2] - z[3]) * 2
    q = {s / 4, (y[1] + x[2]) / s, (z[1] + x[3]) / s, (y[3] - z[2]) / s}
  elseif y[2] > z[3] then
    local s = math.sqrt(1 + y[2] - x[1] - z[3]) * 2
    q = {(y[1] + x[2]) / s, s / 4, (z[2] + y[3]) / s, (z[1] - x[3]) / s}
  else
    local s = math.sqrt(1 + z[3] - x[1] - y[2]) * 2
    q = {(z[1] + x[3]) / s, (z[2] + y[3]) / s, s / 4, (x[2] - y[1]) / s}
  end
  return q
end
)LUA";

// ---- prelude functions
// node{...} / material{...} / part{...} / clip{...} / skin{...}: append one entry to a collection, return its id.
int append(lua_State *L, const char *collection, const char *prefix) {
    luaL_checktype(L, 1, LUA_TTABLE);
    auto *s = state(L);
    Json entry = toJson(L, 1, 0);
    if (!entry.has("id")) entry.set("id", Json::string(std::string(prefix) + std::to_string(++s->autoId)));
    if (!entry["id"].isString()) luaL_error(L, "%s id must be a string", collection);
    auto &list = s->document.member(collection);
    if (!list.isArray()) list = Json::array();
    for (auto &e : list.items())
        if (e.getStr("id") == entry.getStr("id")) luaL_error(L, "duplicate %s id '%s'", collection, entry.getStr("id").c_str());
    if (list.size() >= 4096) luaL_error(L, "too many %s", collection);
    const std::string id = entry.getStr("id");
    list.push(std::move(entry));
    lua_pushstring(L, id.c_str());
    return 1;
}
int luaNode(lua_State *L) { return append(L, "nodes", "node"); }
int luaMaterial(lua_State *L) { return append(L, "materials", "material"); }
int luaPart(lua_State *L) { return append(L, "parts", "part"); }
int luaClip(lua_State *L) { return append(L, "clips", "clip"); }
int luaSkin(lua_State *L) { return append(L, "skins", "skin"); }
// instance(id, part, parameters?, extra?) -> node{id=id, instance={part=part, parameters=...}, ...extra}
int luaInstance(lua_State *L) {
    const char *id = luaL_checkstring(L, 1);
    const char *part = luaL_checkstring(L, 2);
    auto node = Json::object();
    if (lua_istable(L, 4)) node = toJson(L, 4, 0);
    if (!node.isObject()) luaL_error(L, "instance extra must be a table of node keys");
    node.set("id", Json::string(id));
    auto instance = node["instance"].isObject() ? node["instance"] : Json::object();
    instance.set("part", Json::string(part));
    if (lua_istable(L, 3)) instance.set("parameters", toJson(L, 3, 0));
    node.set("instance", instance);
    lua_settop(L, 0);
    pushJson(L, node);
    return luaNode(L);
}
// generator{id=, kind=, seed=, parameters=, materials=, path=, vary=, ...node keys} -> a node that expands into the
// generator's nodes at build time (Generators.h). generate(kind, parameters?, seed?, options?) -> the generated
// document as a table (inspect it, or copy nodes out of it).
int luaGenerator(lua_State *L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    Json spec = toJson(L, 1, 0);
    auto node = Json::object();
    auto g = Json::object();
    for (auto &[k, v] : spec.members()) {
        if (k == "kind" || k == "seed" || k == "parameters" || k == "materials" || k == "path" || k == "vary") g.set(k, v);
        else node.set(k, v);
    }
    if (!g["kind"].isString()) luaL_error(L, "generator needs kind");
    node.set("generator", g);
    lua_settop(L, 0);
    pushJson(L, node);
    return luaNode(L);
}
int luaGenerate(lua_State *L) {
    const std::string kind = luaL_checkstring(L, 1);
    Json params = lua_istable(L, 2) ? toJson(L, 2, 0) : Json::object();
    const lua_Integer seed = luaL_optinteger(L, 3, 1);
    Json options = lua_istable(L, 4) ? toJson(L, 4, 0) : Json();
    Json doc;
    std::string error;
    try {
        if (seed < 0 || seed > 2147483647) throw std::runtime_error("generator seed must be 0..2147483647");
        doc = generateDocument(kind, params.isObject() ? params : Json::object(), uint64_t(seed), options);
    } catch (const std::exception &e) {
        error = e.what();
    }
    if (!error.empty()) luaL_error(L, "%s", error.c_str());
    pushJson(L, doc);
    return 1;
}
// parameter(name, default) -> value from the caller's parameters, else default; recorded in document.parameters
// so the document stays parametric ({"param":name} references keep working after the script ran).
int luaParameter(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    auto *s = state(L);
    Json value = s->parameters.has(name) ? s->parameters[name] : toJson(L, 2, 0);
    if (!value.isNumber()) luaL_error(L, "parameter '%s' needs a numeric value or default", name);
    s->document.member("parameters").set(name, value);
    pushJson(L, value);
    return 1;
}
// set(key, value): a document-level key such as lod, graph or inspector.
int luaSet(lua_State *L) {
    const std::string key = luaL_checkstring(L, 1);
    for (const char *k : {"nodes", "materials", "parts", "clips", "skins", "version"})
        if (key == k) luaL_error(L, "use node/material/part/clip/skin to add to '%s'", k);
    state(L)->document.set(key, toJson(L, 2, 0));
    return 0;
}
// curve(spec, dims) -> list of points ({x, y} or {x, y, z}) and the curve length: the same sampling sweep, loft
// and lathe use (sampleCurve), so details can be placed exactly on a curve-driven surface.
int luaCurve(lua_State *L) {
    const Json spec = toJson(L, 1, 0);
    const lua_Integer dims = luaL_optinteger(L, 2, 3);
    std::string error;
    Json points = Json::array();
    double total = 0;
    try {
        require(dims == 2 || dims == 3, "curve dimensions must be 2 or 3");
        const auto c = sampleCurve(spec, int(dims), lua_toboolean(L, 3) != 0);
        for (auto q : c.points) {
            Json p = Json::array();
            p.push(Json::number(double(q.x), 6));
            p.push(Json::number(double(q.y), 6));
            if (dims == 3) p.push(Json::number(double(q.z), 6));
            points.push(p);
        }
        total = c.length.back();
    } catch (const std::exception &e) {
        error = e.what();
    }
    if (!error.empty()) {
        char message[256];   // luaL_error does not return: release the C++ objects first
        std::snprintf(message, sizeof message, "curve: %s", error.c_str());
        points = Json();
        error.clear();
        error.shrink_to_fit();
        return luaL_error(L, "%s", message);
    }
    pushJson(L, points);
    lua_pushnumber(L, total);
    return 2;
}
// Run a document edit; on failure release the C++ objects before luaL_error (which does not return).
template <class F> int editDocument(lua_State *L, const char *what, F &&f) {
    std::string error;
    try {
        auto *s = state(L);
        s->document = f(s->document, s);
    } catch (const std::exception &e) {
        error = e.what();
    }
    if (!error.empty()) {
        char message[256];
        std::snprintf(message, sizeof message, "%s: %s", what, error.c_str());
        error.clear();
        error.shrink_to_fit();
        return luaL_error(L, "%s", message);
    }
    return 0;
}
// mirror(id, newId, axis) (stage M10): reflected copy of a node across its parent's plane (mirrorNode).
int luaMirror(lua_State *L) {
    const std::string id = luaL_checkstring(L, 1), newId = luaL_checkstring(L, 2), axis = luaL_optstring(L, 3, "x");
    editDocument(L, "mirror", [&](const Json &doc, State *) { return mirrorNode(doc, id, newId, axis); });
    lua_pushstring(L, newId.c_str());
    return 1;
}
// place(id, onto, {origin, direction, offset, align, spin, forward}) (stage M10): put a node on another node's
// surface (placeOnSurface); returns the position and the surface normal.
int luaPlace(lua_State *L) {
    const std::string id = luaL_checkstring(L, 1), onto = luaL_checkstring(L, 2);
    const Json options = lua_istable(L, 3) ? toJson(L, 3, 0) : Json::object();
    editDocument(L, "place", [&](const Json &doc, State *s) { return placeOnSurface(doc, id, onto, options, &s->cache); });
    Json translation;
    for (auto &n : state(L)->document["nodes"].items())
        if (n.getStr("id") == id) translation = n["translation"];
    pushJson(L, translation);
    return 1;
}
int luaPrint(lua_State *L) {
    auto *s = state(L);
    std::string line;
    for (int i = 1, n = lua_gettop(L); i <= n; ++i) {
        if (i > 1) line += '\t';
        line += luaL_tolstring(L, i, nullptr);
        lua_pop(L, 1);
    }
    if (s->log.size() < 64) s->log.push(Json::string(line.substr(0, 512)));
    return 0;
}
} // namespace

Json runModelingScript(const std::string &source, const Json &parameters, Json *log) {
    require(!source.empty() && source.size() <= kMaxSource, "model script must be 1..256 KiB");
    require(parameters.isNull() || parameters.isObject(), "script parameters must be an object");
    State s;
    s.ctx.user = &s;
    s.document = emptyDocument();
    s.parameters = parameters.isObject() ? parameters : Json::object();
    lua_State *L = lua_newstate(allocate, &s);
    require(L != nullptr, "could not allocate a Lua state");
    *static_cast<LuaCtx **>(lua_getextraspace(L)) = &s.ctx;
    std::string error;
    {
        const luaL_Reg libs[] = {{LUA_GNAME, luaopen_base},    {LUA_STRLIBNAME, luaopen_string},
                                 {LUA_TABLIBNAME, luaopen_table}, {LUA_MATHLIBNAME, luaopen_math},
                                 {LUA_UTF8LIBNAME, luaopen_utf8}};
        for (const auto &lib : libs) {
            luaL_requiref(L, lib.name, lib.func, 1);
            lua_pop(L, 1);
        }
        for (const char *k : {"dofile", "loadfile", "load", "collectgarbage", "require", "rawset", "rawget"}) {
            lua_pushnil(L);
            lua_setglobal(L, k);
        }
        lua_getglobal(L, "string");
        lua_pushnil(L);
        lua_setfield(L, -2, "dump");
        lua_pop(L, 1);
        const luaL_Reg functions[] = {{"node", luaNode},       {"material", luaMaterial}, {"part", luaPart},
                                      {"clip", luaClip},       {"skin", luaSkin},         {"instance", luaInstance},
                                      {"parameter", luaParameter}, {"set", luaSet},       {"print", luaPrint},
                                      {"generator", luaGenerator}, {"generate", luaGenerate},
                                      {"curve", luaCurve},     {"mirror", luaMirror},     {"place", luaPlace}};
        for (const auto &f : functions) {
            lua_pushcfunction(L, f.func);
            lua_setglobal(L, f.name);
        }
        // Read-only views: the built-in part library and the material presets.
        pushJson(L, builtinParts());
        lua_setglobal(L, "parts");
        lua_sethook(L, hook, LUA_MASKCOUNT, kHookStep);
        int rc = luaL_loadbufferx(L, kRotationPrelude, std::strlen(kRotationPrelude), "=prelude", "t");
        if (rc == LUA_OK) rc = lua_pcall(L, 0, 0, 0);
        if (rc == LUA_OK) rc = luaL_loadbufferx(L, source.data(), source.size(), "=model", "t");
        if (rc == LUA_OK) rc = lua_pcall(L, 0, 1, 0);
        if (rc != LUA_OK) {
            error = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "model script failed";
            if (rc == LUA_ERRMEM) error = "model script exceeded its 64 MiB memory budget";
        } else if (lua_istable(L, -1)) {
            // A script may also return a whole document (or a partial one merged over the empty document).
            struct Ctx { Json *out; } c{&s.document};
            lua_pushlightuserdata(L, &c);
            lua_pushcclosure(
                L,
                [](lua_State *L) -> int {
                    auto *c = static_cast<Ctx *>(lua_touserdata(L, lua_upvalueindex(1)));
                    Json returned = toJson(L, 1, 0);
                    if (!returned.isObject()) luaL_error(L, "a model script returns a document table");
                    for (auto &[k, v] : returned.members()) c->out->set(k, v);
                    return 0;
                },
                1);
            lua_insert(L, -2);
            if (lua_pcall(L, 1, 0, 0) != LUA_OK) error = lua_tostring(L, -1);
        }
    }
    lua_close(L);
    require(error.empty(), "model script: " + error);
    if (log) *log = s.log;
    evaluateDocument(expandParts(s.document)); // validates parameters, ids and references (no geometry build)
    return s.document;
}

std::string livePatchModelPacket(const std::string &glb) {
    require(glb.size() >= 12 && std::memcmp(glb.data(), "glTF", 4) == 0, "live patch body must be a GLB");
    require(glb.size() <= livepatch::MaxModelBytes, "model exceeds the live patch size limit (16 MiB)");
    auto header = Json::object();
    header.set("format", Json::string("glb"));
    header.set("bytes", Json::number(int64_t(glb.size())));
    const std::string h = header.dump(-1);
    std::string out(livepatch::ModelPacketMagic);
    const uint32_t n = uint32_t(h.size());
    for (int k = 0; k < 4; ++k) out.push_back(char((n >> (8 * k)) & 0xff));
    out += h;
    out += glb;
    return out;
}
bool liveModelTarget(const std::string &target) { return livepatch::parseModelAddress(target).has_value(); }
} // namespace aiverse::modeling
