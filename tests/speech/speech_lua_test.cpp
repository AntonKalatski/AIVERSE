// VOCE: the Lua `sound` table speech calls (sound.say / sound.speaking / sound.caption) over AudioScriptSound.
#include "engine/audio/AudioScriptSound.h"
#include "engine/view/game/ScriptSound.h"
#include "engine/data/Json.h"
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}
#include <cstdio>
#include <string>
#include <vector>

using namespace aiverse;

static int g_fail = 0, g_pass = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static bool run(lua_State* L, const char* code) {
    if (luaL_dostring(L, code) != LUA_OK) { std::printf("lua: %s\n", lua_tostring(L, -1)); lua_pop(L, 1); return false; }
    return true;
}

int main() {
    audio::AudioEngine a;
    audio::AudioConfig c;
    c.openDevice = false;
    c.sampleRate = 48000;
    a.init(c);
    const Json bank = Json::parse(R"({"speech": {"voices": {"guard": {"preset": "male", "vary": true}}}})");
    std::string err;
    CHECK(a.loadBank(bank, nullptr, &err));
    game::AudioScriptSound host(a);
    CHECK(host.speech().load(bank, &err));
    game::ScriptSound* hp = &host;

    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
    game::openScriptSound(L, &hp);
    CHECK(run(L, R"(
        line = sound.say("Привет, мир! Как дела?", {voice = "guard", seed = 3, x = 1, z = 2})
        assert(line, "say returned nil")
        assert(sound.say("", {}) == nil, "empty line started")
    )"));
    std::vector<float> buf(48000 / 2 * 2);
    a.render(buf.data(), int(buf.size() / 2));   // 0.5 s
    CHECK(run(L, R"(
        local playing, t, word, text, mouth = sound.speaking(line)
        assert(playing, "not playing")
        assert(t > 0.3 and t < 0.7, "time " .. tostring(t))
        local sum = mouth.silence + mouth.aa + mouth.ee + mouth.oh + mouth.fv + mouth.mbp
        assert(math.abs(sum - 1) < 1e-3, "mouth weights sum " .. sum)
        local before, w, after = sound.caption(line)
        assert(before .. w .. after == "Привет, мир! Как дела?", "caption parts")
        if word then assert(w == text, "caption word " .. w .. " vs " .. text) end
        -- unknown handles
        local p2 = sound.speaking(123456)
        assert(p2 == false)
        assert(sound.caption(123456) == nil)
    )"));
    for (int i = 0; i < 8; ++i) a.render(buf.data(), int(buf.size() / 2));   // 4 s more: the line ends
    CHECK(run(L, R"(
        local playing = sound.speaking(line)
        assert(not playing, "still playing after the end")
    )"));
    // speakers: queued lines, current line handle for lips, captions with speaker labels
    CHECK(run(L, R"(
        local a = sound.say("Стой.", {voice = "guard", speaker = 11, label = "Страж"})
        assert(a, "speaker line did not start")
        assert(sound.say("Ещё одно.", {voice = "guard", speaker = 11}) == nil, "second line not queued")
        local cur, q = sound.speaker(11)
        assert(cur == a and q == 1, "speaker " .. tostring(cur) .. " queued " .. q)
        local caps = sound.captions()
        assert(#caps == 1 and caps[1].speaker == 11 and caps[1].label == "Страж", "captions")
        assert(caps[1].before .. caps[1].word .. caps[1].after == "Стой.", "caption text")
        assert(sound.speaker(99) == nil)
    )"));
    {
        const uint32_t first = host.speakerVoice(11, nullptr);
        std::vector<float> step(48000 / 20 * 2);
        for (int i = 0; i < 60; ++i) {   // until the first line ends and the queued one starts (at most 3 s)
            a.render(step.data(), int(step.size() / 2));
            host.speech().update();
            const uint32_t now = host.speakerVoice(11, nullptr);
            if (now && now != first) break;
        }
    }
    CHECK(run(L, R"(
        local cur, q = sound.speaker(11)
        assert(cur and q == 0, "queued line did not start")
        sound.silence(11)
        assert(sound.speaker(11) == nil and #sound.captions() == 0, "silence")
        assert(sound.prepare("Дальше.", {voice = "guard", speaker = 11}) == true, "formant voices are always ready")
    )"));
    lua_close(L);
    std::printf("speech lua tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
