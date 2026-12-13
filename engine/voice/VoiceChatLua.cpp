#include "VoiceChatLua.h"

#include "VoiceChat.h"
#include "engine/platform/Microphone.h"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

#include <cstring>
#include <new>
#include <string>

namespace aiverse::voice {
namespace {
struct Ctx { std::function<VoiceChat*()> session; };

VoiceChat* chat(lua_State* L) {
    auto* c = static_cast<Ctx*>(lua_touserdata(L, lua_upvalueindex(1)));
    return c && c->session ? c->session() : nullptr;
}

const char* modeName(TalkMode m) {
    switch (m) {
    case TalkMode::OpenMic: return "open";
    case TalkMode::Muted: return "muted";
    default: return "ptt";
    }
}

void pushChannel(lua_State* L, uint8_t c) {
    switch (VoiceChannel(c)) {
    case VoiceChannel::All: lua_pushstring(L, "all"); return;
    case VoiceChannel::Team: lua_pushstring(L, "team"); return;
    case VoiceChannel::Proximity: lua_pushstring(L, "proximity"); return;
    case VoiceChannel::Direct: lua_pushstring(L, "direct"); return;
    }
    lua_pushinteger(L, c);
}

int available(lua_State* L) { lua_pushboolean(L, chat(L) != nullptr); return 1; }

int mode(lua_State* L) {
    auto* v = chat(L);
    if (!v) return 0;
    lua_pushstring(L, modeName(v->mode()));
    return 1;
}

int setMode(lua_State* L) {
    const std::string m = luaL_checkstring(L, 1);
    TalkMode t;
    if (m == "open") t = TalkMode::OpenMic;
    else if (m == "ptt") t = TalkMode::PushToTalk;
    else if (m == "muted") t = TalkMode::Muted;
    else return luaL_argerror(L, 1, "expected \"open\", \"ptt\" or \"muted\"");
    auto* v = chat(L);
    if (v) v->setMode(t);
    lua_pushboolean(L, v != nullptr);
    return 1;
}

int pushToTalk(lua_State* L) {
    if (auto* v = chat(L)) v->setTalkHeld(lua_toboolean(L, 1));
    return 0;
}

int channel(lua_State* L) {
    auto* v = chat(L);
    if (!v) return 0;
    pushChannel(L, v->channel());
    return 1;
}

int setChannel(lua_State* L) {
    int c = -1;
    if (lua_type(L, 1) == LUA_TNUMBER) {
        const lua_Integer n = luaL_checkinteger(L, 1);
        if (n >= kVoiceCustomChannel && n <= 255) c = int(n);
    } else {
        const std::string s = luaL_checkstring(L, 1);
        if (s == "all") c = int(VoiceChannel::All);
        else if (s == "team") c = int(VoiceChannel::Team);
        else if (s == "proximity") c = int(VoiceChannel::Proximity);
        else if (s == "direct") c = int(VoiceChannel::Direct);
    }
    if (c < 0) return luaL_argerror(L, 1, "expected \"all\", \"team\", \"proximity\", \"direct\" or a custom channel 16..255");
    auto* v = chat(L);
    if (v) v->setChannel(uint8_t(c));
    lua_pushboolean(L, v != nullptr);
    return 1;
}

int talking(lua_State* L) { auto* v = chat(L); lua_pushboolean(L, v && v->talking()); return 1; }
int micLevel(lua_State* L) { auto* v = chat(L); lua_pushnumber(L, v ? v->micLevelDb() : -120.0); return 1; }

int speakers(lua_State* L) {
    lua_newtable(L);
    auto* v = chat(L);
    if (!v) return 1;
    int i = 0;
    for (const auto& s : v->speakers()) {
        lua_newtable(L);
        lua_pushinteger(L, lua_Integer(s.id)); lua_setfield(L, -2, "id");
        lua_pushboolean(L, s.speaking); lua_setfield(L, -2, "speaking");
        lua_pushnumber(L, s.levelDb); lua_setfield(L, -2, "level");
        pushChannel(L, s.channel); lua_setfield(L, -2, "channel");
        lua_pushboolean(L, s.muted); lua_setfield(L, -2, "muted");
        lua_pushnumber(L, s.volume); lua_setfield(L, -2, "volume");
        lua_pushboolean(L, s.positional); lua_setfield(L, -2, "positional");
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}

uint32_t idArg(lua_State* L, int i) {
    const lua_Integer n = luaL_checkinteger(L, i);
    luaL_argcheck(L, n >= 0 && n <= lua_Integer(0xffffffffu), i, "speaker id");
    return uint32_t(n);
}

int mute(lua_State* L) { const uint32_t id = idArg(L, 1); if (auto* v = chat(L)) v->setMuted(id, lua_toboolean(L, 2)); return 0; }
int block(lua_State* L) { const uint32_t id = idArg(L, 1); if (auto* v = chat(L)) v->setBlocked(id, lua_toboolean(L, 2)); return 0; }
int whisper(lua_State* L) { const uint32_t id = idArg(L, 1); if (auto* v = chat(L)) v->setWhisperTarget(id); return 0; }
int setVolume(lua_State* L) {
    const uint32_t id = idArg(L, 1);
    const float vol = float(luaL_checknumber(L, 2));
    if (auto* v = chat(L)) v->setSpeakerVolume(id, vol);
    return 0;
}
int setOutputVolume(lua_State* L) { const float vol = float(luaL_checknumber(L, 1)); if (auto* v = chat(L)) v->setOutputVolume(vol); return 0; }

int permission(lua_State* L) {
    lua_pushstring(L, platform::microphone::permissionName(platform::microphone::permission()));
    return 1;
}
int requestPermission(lua_State* L) { platform::microphone::request(); return permission(L); }

int saveSettings(lua_State* L) {
    auto* v = chat(L);
    if (!v) return 0;
    const std::string s = v->saveSettings();
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int loadSettings(lua_State* L) {
    size_t n = 0;
    const char* text = luaL_checklstring(L, 1, &n);
    auto* v = chat(L);
    lua_pushboolean(L, v && v->loadSettings(std::string(text, n)));
    return 1;
}

int ctxGc(lua_State* L) { static_cast<Ctx*>(lua_touserdata(L, 1))->~Ctx(); return 0; }
} // namespace

void openVoiceLua(lua_State* L, std::function<VoiceChat*()> session) {
    if (!L) return;
    void* mem = lua_newuserdatauv(L, sizeof(Ctx), 0);
    new (mem) Ctx{std::move(session)};
    lua_newtable(L);
    lua_pushcfunction(L, ctxGc);
    lua_setfield(L, -2, "__gc");
    lua_setmetatable(L, -2);
    const int c = lua_gettop(L);
    static const luaL_Reg fns[] = {
        {"available", available}, {"mode", mode}, {"setMode", setMode}, {"pushToTalk", pushToTalk},
        {"channel", channel}, {"setChannel", setChannel}, {"talking", talking}, {"micLevel", micLevel},
        {"speakers", speakers}, {"mute", mute}, {"block", block}, {"whisper", whisper}, {"setVolume", setVolume},
        {"setOutputVolume", setOutputVolume}, {"permission", permission}, {"requestPermission", requestPermission},
        {"saveSettings", saveSettings}, {"loadSettings", loadSettings}};
    lua_newtable(L);
    for (const auto& f : fns) {
        lua_pushvalue(L, c);
        lua_pushcclosure(L, f.func, 1);
        lua_setfield(L, -2, f.name);
    }
    lua_setglobal(L, "voice");
    lua_pop(L, 1);
}

} // namespace aiverse::voice
