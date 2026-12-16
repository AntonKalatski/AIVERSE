// File-backed protected calls only. Do not install hooks, reset instruction
// counters, read arguments, expand the stack or retain script/closure pointers.
#pragma once
#include "SourceScopes.h"
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lstate.h" // same vendored 5.4 VM as Script.cpp, for the free-slot guard
}

namespace aiverse::pulse {

inline bool luaSourceName(std::string_view path) noexcept {
    if (path.size() > 256 || !path.ends_with(".lua") || path.find_first_of("\\:") != path.npos) return false;
    for (const unsigned char c : path) if (c < 32 || c == 127) return false;
    while (true) {
        const auto slash = path.find('/');
        const auto part = path.substr(0, slash);
        if (part.empty() || part == "." || part == "..") return false;
        if (slash == path.npos) return true;
        path.remove_prefix(slash + 1);
    }
}

inline int sourcePcall(lua_State* state, int nargs, int results, SourceScopes::Kind vm) {
    auto* scopes = SourceScopes::active();
    if (scopes && scopes->admit() && state->top.p < state->ci->top.p &&
        lua_isfunction(state, -1 - nargs) && !lua_iscfunction(state, -1 - nargs)) {
        lua_Debug info{};
        lua_pushvalue(state, -1 - nargs);
        // >S consumes the copy. Source is the original chunk name, never
        // short_src (which Lua truncates and can fill with inline code).
        if (lua_getinfo(state, ">S", &info) && info.linedefined > 0 && info.source &&
            info.srclen > 1 && info.source[0] == '@') {
            const std::string_view path(info.source + 1, info.srclen - 1);
            if (luaSourceName(path)) {
                const auto source = fnv1a64(path);
                const auto start = SourceScopes::Clock::now();
                const int status = lua_pcall(state, nargs, results, 0);
                const auto elapsed = SourceScopes::Clock::now() - start;
                scopes->function(vm, source, info.linedefined,
                    std::chrono::duration<double, std::milli>(elapsed).count());
                return status;
            }
        }
    }
    return lua_pcall(state, nargs, results, 0);
}

// Only used by the non-yieldable UI event dispatcher during opt-in capture.
// Preserve the protected-call success flag, arbitrary results and error object.
inline int uiEventCall(lua_State* state) {
    const int args = lua_gettop(state) - 1;
    if (args < 0) return 0;
    const int status = sourcePcall(state, args, LUA_MULTRET, SourceScopes::Kind::UiLua);
    luaL_checkstack(state, 1, "event result");
    lua_pushboolean(state, status == LUA_OK);
    lua_insert(state, 1);
    return lua_gettop(state);
}

} // namespace aiverse::pulse
