// VOCE Stage S3: speech lines through the audio engine (engine/audio/SpeechPlayer.h): audio.json "speech" voices,
// the built-in "speech" sound, generated clips via PlayParams::clip, cache, line state for lips and subtitles.
#include "engine/audio/SpeechPlayer.h"
#include "engine/data/Json.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace aiverse;
using namespace aiverse::audio;

static int g_fail = 0, g_pass = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static double renderRms(AudioEngine& a, float seconds) {
    std::vector<float> buf(size_t(48000 * seconds) * 2);
    a.render(buf.data(), int(buf.size() / 2));
    double e = 0;
    for (float x : buf) e += double(x) * x;
    return std::sqrt(e / double(buf.size()));
}

int main() {
    AudioEngine a;
    AudioConfig c;
    c.openDevice = false;
    c.sampleRate = 48000;
    a.init(c);
    CHECK(a.running());

    const Json bank = Json::parse(R"J({
        "sounds": {"beep": {"synth": {"wave": "sine", "freq": 440, "duration": 0.1}}},
        "speech": {"cache": 4, "voices": {
            "guard": {"preset": "male", "vary": true},
            "narrator": {"preset": "female", "rate": 0.9, "lang": "ru"},
            "radio": {"preset": "robot", "sound": "nope"}}}
    })J");
    std::string err;
    CHECK(a.loadBank(bank, nullptr, &err));
    CHECK(a.find("speech") != kNoSound);                       // built-in sound appears with a speech section
    CHECK(a.sound(a.find("speech"))->bus == Bus::Voice);
    CHECK(a.sound(a.find("speech"))->clips.empty());
    SpeechPlayer sp(a);
    CHECK(sp.load(bank, &err));
    CHECK(sp.voiceNames().size() == 3);
    CHECK(!sp.warnings().empty());                             // radio: unknown sound 'nope'
    CHECK(sp.voice("narrator") && sp.voice("narrator")->lang == speech::Lang::Ru);

    // malformed voices are readable errors
    {
        SpeechPlayer bad(a);
        CHECK(!bad.load(Json::parse(R"({"speech": {"voices": {"x": {"preset": "dragon"}}}})"), &err) && err.find("dragon") != std::string::npos);
        CHECK(!bad.load(Json::parse(R"({"speech": {"voices": {"x": {"pitch": 5}}}})"), &err) && err.find("pitch") != std::string::npos);
        CHECK(!bad.load(Json::parse(R"({"speech": {"voices": {"x": {"colour": 1}}}})"), &err) && err.find("colour") != std::string::npos);
    }
    // a bank without a speech section has no built-in sound (no change for existing games)
    {
        AudioEngine b;
        b.init(c);
        CHECK(b.loadBank(Json::parse(R"({"sounds": {}})"), nullptr, &err) && b.find("speech") == kNoSound);
    }

    // playback: a line plays on the voice bus, its state follows the mixer
    const VoiceId v = sp.say("guard", "Стой! Кто идёт?", {}, 42);
    CHECK(v != kNoVoice);
    const double loud = renderRms(a, 0.5f);
    CHECK(loud > 0.005);
    auto st = sp.state(v);
    CHECK(st.line && st.playing && st.time > 0.3f && st.time < 0.7f);
    float sum = 0;
    for (float w : st.visemes) sum += w;
    CHECK(std::abs(sum - 1) < 1e-3f);
    bool sawWord = false;
    for (int i = 0; i < 40 && sp.state(v).playing; ++i) { renderRms(a, 0.05f); sawWord |= sp.state(v).word >= 0; }
    CHECK(sawWord);
    renderRms(a, 2.0f);
    CHECK(!sp.state(v).playing);
    sp.update();
    CHECK(!sp.state(v).line);                                   // finished lines are forgotten

    // cache: same voice + seed + text reuses the line; another seed with "vary" is another voice
    auto l1 = sp.line("guard", "Привет", 1), l2 = sp.line("guard", "Привет", 1), l3 = sp.line("guard", "Привет", 2);
    CHECK(l1 == l2 && l1 != l3);
    CHECK(sp.cacheHits() >= 1);
    for (int i = 0; i < 6; ++i) sp.line("guard", "строка " + std::to_string(i));
    CHECK(sp.cached() == 4);
    // unknown voice falls back to the default voice; a voice with a missing sound plays nothing
    CHECK(sp.say("nobody", "Привет") != kNoVoice);
    CHECK(sp.say("radio", "Привет") == kNoVoice);
    CHECK(sp.say("guard", "") == kNoVoice);
    renderRms(a, 2.0f);

    // 3D: a line far away is quieter than one at the listener
    PlayParams near, far;
    near.positional = far.positional = true;
    far.x = 50;
    sp.say("narrator", "Тише", near);
    const double rn = renderRms(a, 0.6f);
    renderRms(a, 2.0f);
    sp.say("narrator", "Тише", far);
    const double rf = renderRms(a, 0.6f);
    std::printf("speech 3D: near %.4f, far %.4f\n", rn, rf);
    CHECK(rn > 2 * rf);

    // ordinary sounds still play their own files; PlayParams::clip overrides them
    renderRms(a, 2.0f);
    CHECK(a.play("beep") != kNoVoice);
    PlayParams withClip;
    withClip.clip = sp.line("guard", "А")->clip;
    CHECK(a.play("beep", withClip) != kNoVoice);

    std::printf("speech audio tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
