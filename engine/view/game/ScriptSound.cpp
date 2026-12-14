#include "ScriptSound.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
extern "C" {
#include "lua.h"
#include "lauxlib.h"
}

namespace aiverse::game {

namespace {

ScriptSound* host(lua_State* L) {
    auto* const* h = static_cast<ScriptSound* const*>(lua_touserdata(L, lua_upvalueindex(1)));
    return h ? *h : nullptr;
}
float field(lua_State* L, int t, const char* k, float def) {
    if (!lua_istable(L, t)) return def;
    lua_getfield(L, t, k);
    const float v = lua_isnumber(L, -1) ? float(lua_tonumber(L, -1)) : def;
    lua_pop(L, 1);
    return std::isfinite(v) ? v : def;
}
uint32_t handle(lua_State* L, int i) { return lua_isinteger(L, i) ? uint32_t(lua_tointeger(L, i)) : 0u; }

bool positionFields(lua_State* L, ScriptSoundPlay& p) {
    if (!lua_istable(L, 2)) return false;
    lua_getfield(L, 2, "x");
    lua_getfield(L, 2, "y");
    lua_getfield(L, 2, "z");
    if (lua_isnil(L, -3) && lua_isnil(L, -2) && lua_isnil(L, -1)) { lua_pop(L, 3); return false; }
    p.x = float(luaL_checknumber(L, -3));
    p.y = float(luaL_optnumber(L, -2, 0));
    p.z = float(luaL_checknumber(L, -1));
    lua_pop(L, 3);
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
        luaL_error(L, "sound: position must be finite");
    return true;
}

// sound.play(name, {gain, pan, pitch, variant (1-based), at, loop}) -> handle | nil
int sPlay(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    ScriptSound* h = host(L);
    if (!h) { lua_pushnil(L); return 1; }
    ScriptSoundPlay p;
    p.positional = positionFields(L, p);
    p.gain = std::max(0.0f, field(L, 2, "gain", 1));
    p.pan = field(L, 2, "pan", 0);
    p.pitch = field(L, 2, "pitch", 1);
    p.at = std::max(0.0f, field(L, 2, "at", 0));
    p.variant = int(field(L, 2, "variant", 0)) - 1;
    if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "loop");
        if (lua_isboolean(L, -1)) p.loop = lua_toboolean(L, -1) ? 1 : 0;
        lua_pop(L, 1);
    }
    const uint32_t v = h->play(name, p);
    if (v) lua_pushinteger(L, lua_Integer(v)); else lua_pushnil(L);
    return 1;
}
// sound.set(handle, {gain, pan, pitch})
int sSet(lua_State* L) {
    ScriptSound* h = host(L);
    if (h && handle(L, 1)) {
        ScriptSoundPlay p;
        if (positionFields(L, p)) h->position(handle(L, 1), p.x, p.y, p.z);
        h->set(handle(L, 1), field(L, 2, "gain", NAN), field(L, 2, "pan", NAN), field(L, 2, "pitch", NAN));
    }
    return 0;
}
int sStop(lua_State* L) {
    ScriptSound* h = host(L);
    if (h && handle(L, 1)) h->stop(handle(L, 1), lua_isnumber(L, 2) ? float(lua_tonumber(L, 2)) : 0.02f);
    return 0;
}
int sPause(lua_State* L) {
    ScriptSound* h = host(L);
    if (h && handle(L, 1)) h->pause(handle(L, 1), lua_isnoneornil(L, 2) || lua_toboolean(L, 2));
    return 0;
}
int sSeek(lua_State* L) {
    ScriptSound* h = host(L);
    if (h && handle(L, 1) && lua_isnumber(L, 2)) h->seek(handle(L, 1), float(lua_tonumber(L, 2)));
    return 0;
}
// sound.state(handle) -> playing, time, paused
int sState(lua_State* L) {
    ScriptSound* h = host(L);
    float t = 0;
    bool paused = false;
    const bool playing = h && handle(L, 1) && h->state(handle(L, 1), t, paused);
    lua_pushboolean(L, playing);
    lua_pushnumber(L, playing ? t : 0);
    lua_pushboolean(L, playing && paused);
    return 3;
}
int sVariants(lua_State* L) {
    ScriptSound* h = host(L);
    lua_pushinteger(L, h ? h->variants(luaL_checkstring(L, 1)) : 0);
    return 1;
}
int sLength(lua_State* L) {
    ScriptSound* h = host(L);
    const char* name = luaL_checkstring(L, 1);
    lua_pushnumber(L, h ? h->length(name, int(luaL_optinteger(L, 2, 1)) - 1) : 0);
    return 1;
}
// sound.music(name | nil, fade = 1.5) -> started
int sMusic(lua_State* L) {
    ScriptSound* h = host(L);
    const char* name = lua_isstring(L, 1) ? lua_tostring(L, 1) : "";
    lua_pushboolean(L, h && h->music(name, lua_isnumber(L, 2) ? float(lua_tonumber(L, 2)) : 1.5f));
    return 1;
}
int sMusicGain(lua_State* L) {
    ScriptSound* h = host(L);
    if (h && lua_isnumber(L, 1)) h->musicGain(float(lua_tonumber(L, 1)));
    return 0;
}
int sCurrentMusic(lua_State* L) {
    ScriptSound* h = host(L);
    const std::string m = h ? h->currentMusic() : std::string();
    if (m.empty()) lua_pushnil(L); else lua_pushlstring(L, m.data(), m.size());
    return 1;
}
// sound.settings() -> {music, sfx, musicOn, sfxOn}
int sSettings(lua_State* L) {
    ScriptSound* h = host(L);
    const ScriptSoundSettings s = h ? h->settings() : ScriptSoundSettings{};
    lua_createtable(L, 0, 4);
    lua_pushnumber(L, s.music); lua_setfield(L, -2, "music");
    lua_pushnumber(L, s.sfx); lua_setfield(L, -2, "sfx");
    lua_pushboolean(L, s.musicOn); lua_setfield(L, -2, "musicOn");
    lua_pushboolean(L, s.sfxOn); lua_setfield(L, -2, "sfxOn");
    return 1;
}
// sound.say(text, {voice, seed, gain, pan, pitch, x, y, z}) -> handle | nil
int sSay(lua_State* L) {
    const char* text = luaL_checkstring(L, 1);
    ScriptSound* h = host(L);
    if (!h) { lua_pushnil(L); return 1; }
    ScriptSpeech s;
    s.play.positional = positionFields(L, s.play);
    s.play.gain = std::max(0.0f, field(L, 2, "gain", 1));
    s.play.pan = field(L, 2, "pan", 0);
    s.play.pitch = field(L, 2, "pitch", 1);
    if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "voice");
        if (lua_isstring(L, -1)) s.voice = lua_tostring(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 2, "seed");
        if (lua_isinteger(L, -1)) s.seed = uint32_t(lua_tointeger(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 2, "speaker");
        if (lua_isinteger(L, -1)) s.speaker = uint64_t(lua_tointeger(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 2, "label");
        if (lua_isstring(L, -1)) s.label = lua_tostring(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 2, "priority");
        if (lua_isinteger(L, -1)) s.priority = int(lua_tointeger(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 2, "interrupt");
        s.interrupt = lua_toboolean(L, -1);
        lua_pop(L, 1);
    }
    const uint32_t v = h->say(text, s);
    if (v) lua_pushinteger(L, lua_Integer(v)); else lua_pushnil(L);
    return 1;
}
// sound.speaking(handle) -> playing, time, word (1-based | nil), wordText | nil, {silence, aa, ee, oh, fv, mbp}
int sSpeaking(lua_State* L) {
    ScriptSound* h = host(L);
    ScriptSpeechState st;
    const bool known = h && handle(L, 1) && h->speaking(handle(L, 1), st);
    lua_pushboolean(L, known && st.playing);
    lua_pushnumber(L, known ? st.time : 0);
    if (known && st.word >= 0) lua_pushinteger(L, st.word + 1); else lua_pushnil(L);
    if (known && st.word >= 0) lua_pushlstring(L, st.wordText.data(), st.wordText.size()); else lua_pushnil(L);
    static const char* kNames[6] = {"silence", "aa", "ee", "oh", "fv", "mbp"};
    lua_createtable(L, 0, 6);
    for (int i = 0; i < 6; ++i) { lua_pushnumber(L, st.visemes[i]); lua_setfield(L, -2, kNames[i]); }
    return 5;
}
// sound.caption(handle) -> before, word, after | nil: the line split around the word being spoken (karaoke subtitles)
int sCaption(lua_State* L) {
    ScriptSound* h = host(L);
    ScriptSpeechState st;
    if (!h || !handle(L, 1) || !h->speaking(handle(L, 1), st)) { lua_pushnil(L); return 1; }
    const std::string& t = st.lineText;
    size_t b = std::min<size_t>(st.wordBegin, t.size()), e = std::min<size_t>(std::max(st.wordEnd, st.wordBegin), t.size());
    if (st.word < 0) b = e = t.size();
    lua_pushlstring(L, t.data(), b);
    lua_pushlstring(L, t.data() + b, e - b);
    lua_pushlstring(L, t.data() + e, t.size() - e);
    return 3;
}
// sound.speaker(id) -> handle | nil, queued: the line a speaking character says now (feed it to sound.speaking for lips)
int sSpeaker(lua_State* L) {
    ScriptSound* h = host(L);
    size_t queued = 0;
    const uint32_t v = h ? h->speakerVoice(uint64_t(luaL_checkinteger(L, 1)), &queued) : 0;
    if (v) lua_pushinteger(L, lua_Integer(v)); else lua_pushnil(L);
    lua_pushinteger(L, lua_Integer(queued));
    return 2;
}
// sound.prepare(text, {voice, seed, speaker}) -> ready: renders a neural line ahead (dialogue); true when it can play
// at once. Give the same voice / seed / speaker as the later sound.say.
int sPrepare(lua_State* L) {
    const char* text = luaL_checkstring(L, 1);
    ScriptSound* h = host(L);
    std::string voice;
    uint32_t seed = 0;
    if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "voice");
        if (lua_isstring(L, -1)) voice = lua_tostring(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 2, "seed");
        if (lua_isinteger(L, -1)) seed = uint32_t(lua_tointeger(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 2, "speaker");
        if (seed == 0 && lua_isinteger(L, -1)) { const uint64_t id = uint64_t(lua_tointeger(L, -1)); seed = uint32_t(id ^ (id >> 32)); }
        lua_pop(L, 1);
    }
    lua_pushboolean(L, h ? h->prepare(voice, text, seed) : 1);
    return 1;
}
// sound.silence(id [, fade]): the character stops talking and forgets its queue
int sSilence(lua_State* L) {
    ScriptSound* h = host(L);
    const uint64_t id = uint64_t(luaL_checkinteger(L, 1));
    if (h) h->silence(id, float(luaL_optnumber(L, 2, 0.1)));
    return 0;
}
// sound.captions() -> {{speaker, label, text, before, word, after, time, seconds}, ...} oldest first
int sCaptions(lua_State* L) {
    ScriptSound* h = host(L);
    const std::vector<ScriptCaption> caps = h ? h->captions() : std::vector<ScriptCaption>{};
    lua_createtable(L, int(caps.size()), 0);
    int i = 0;
    for (const ScriptCaption& c : caps) {
        lua_createtable(L, 0, 8);
        lua_pushinteger(L, lua_Integer(c.speaker)); lua_setfield(L, -2, "speaker");
        lua_pushlstring(L, c.label.data(), c.label.size()); lua_setfield(L, -2, "label");
        lua_pushlstring(L, c.text.data(), c.text.size()); lua_setfield(L, -2, "text");
        const size_t n = c.text.size();
        size_t b = std::min<size_t>(c.wordBegin, n), e = std::min<size_t>(std::max(c.wordEnd, c.wordBegin), n);
        if (c.word < 0) b = e = n;
        lua_pushlstring(L, c.text.data(), b); lua_setfield(L, -2, "before");
        lua_pushlstring(L, c.text.data() + b, e - b); lua_setfield(L, -2, "word");
        lua_pushlstring(L, c.text.data() + e, n - e); lua_setfield(L, -2, "after");
        lua_pushnumber(L, c.time); lua_setfield(L, -2, "time");
        lua_pushnumber(L, c.seconds); lua_setfield(L, -2, "seconds");
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}
int sAvailable(lua_State* L) {
    ScriptSound* h = host(L);
    lua_pushboolean(L, h && h->available());
    return 1;
}
// sound.trace(text): one line on stdout ("audio| text") when AIVERSE_AUDIO_LOG is set — for tools that
// compare what a game's sound logic decided; otherwise nothing.
int sTrace(lua_State* L) {
    static const bool on = [] { const char* e = std::getenv("AIVERSE_AUDIO_LOG"); return e && *e && *e != '0'; }();
    if (!on) return 0;
    size_t n = 0;
    const char* s = luaL_tolstring(L, 1, &n);
    std::fprintf(stdout, "audio| %.*s\n", int(n), s);
    std::fflush(stdout);
    lua_pop(L, 1);
    return 0;
}

} // namespace

void openScriptSound(lua_State* L, ScriptSound* const* h) {
    static const luaL_Reg fns[] = {{"play", sPlay}, {"set", sSet}, {"stop", sStop}, {"pause", sPause}, {"seek", sSeek},
                                   {"state", sState}, {"variants", sVariants}, {"length", sLength}, {"music", sMusic},
                                   {"music_gain", sMusicGain}, {"current_music", sCurrentMusic}, {"settings", sSettings},
                                   {"available", sAvailable}, {"trace", sTrace}, {"say", sSay}, {"speaking", sSpeaking}, {"caption", sCaption},
                                   {"speaker", sSpeaker}, {"silence", sSilence}, {"captions", sCaptions}, {"prepare", sPrepare},
                                   {nullptr, nullptr}};
    lua_createtable(L, 0, 20);
    for (const luaL_Reg* f = fns; f->name; ++f) {
        lua_pushlightuserdata(L, const_cast<ScriptSound**>(h));
        lua_pushcclosure(L, f->func, 1);
        lua_setfield(L, -2, f->name);
    }
    lua_setglobal(L, "sound");
}

} // namespace aiverse::game
