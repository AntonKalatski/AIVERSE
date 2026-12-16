// Sound generation core (engine/audio/gen): words -> effect recipe (EN + RU), words -> music plan and stems, note
// renderer invariants, providers and registry, audio.json "generate" for sounds and music, offline playback.
#include "engine/audio/Audio.h"
#include "engine/audio/gen/NoteRenderMath.h"
#include "engine/audio/gen/ProceduralSound.h"
#include "engine/data/Json.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace aiverse;
using namespace aiverse::audio;
using namespace aiverse::audio::gen;

static int g_fail = 0;
#define CHECK(c, msg) do { if (!(c)) { std::printf("FAIL %s (%s:%d)\n", msg, __FILE__, __LINE__); ++g_fail; } } while (0)

static float rmsOf(const std::vector<int16_t>& p) {
    double s = 0;
    for (auto v : p) s += double(v) * double(v);
    return p.empty() ? 0.0f : float(std::sqrt(s / double(p.size())) / 32768.0);
}
static bool contains(const std::vector<std::string>& v, const std::string& w) {
    for (auto& x : v) if (x == w) return true;
    return false;
}

static void words() {
    auto w = describeWords("Тяжёлый ВЗРЫВ, far-away boom!");
    CHECK(w.size() == 5, "five words");
    CHECK(w[0] == "тяжелый", "cyrillic lower-cased, yo folded");
    CHECK(w[1] == "взрыв", "cyrillic upper folded");
    CHECK(w[2] == "far" && w[3] == "away" && w[4] == "boom", "ascii split on punctuation");
}

static void effects() {
    const auto names = effectArchetypes();
    CHECK(names.size() >= 30, "vocabulary has at least 30 archetypes");
    struct Case { const char* text; const char* archetype; };
    const Case cases[] = {
        {"heavy explosion", "explosion"}, {"тяжёлый взрыв", "explosion"}, {"laser shot", "laser+shot"}, {"retro coin pickup", "coin"},
        {"монетка", "coin"}, {"footsteps on gravel", "footstep"}, {"шаги по снегу", "footstep"}, {"wind", "wind"},
        {"костёр", "fire"}, {"campfire crackle", "fire"}, {"ошибка", "error"}, {"magic spell", "magic"}, {"church bell", "bell"},
        {"qwerty", "blip"}, {"", "blip"},
    };
    for (const auto& c : cases) {
        const EffectRecipe r = describeEffect(c.text, 1);
        if (r.archetype != c.archetype) std::printf("  '%s' -> %s (want %s)\n", c.text, r.archetype.c_str(), c.archetype);
        CHECK(r.archetype == c.archetype, "archetype from words");
        CHECK(!r.layers.empty(), "recipe has layers");
        const auto pcm = renderSynth(r.layers, 44100, 7);
        CHECK(!pcm.empty() && rmsOf(pcm) > 0.003f, "recipe renders audible audio");
    }
    {   // modifiers bend the sound
        const auto base = describeEffect("explosion", 3), heavy = describeEffect("heavy explosion", 3), far = describeEffect("distant explosion", 3);
        CHECK(heavy.layers.size() > base.layers.size(), "heavy adds a sub layer");
        CHECK(heavy.layers[1].freqStart < base.layers[1].freqStart, "heavy lowers pitch");
        bool capped = true;
        for (auto& l : far.layers) capped = capped && l.lowpass > 0 && l.lowpass <= 900;
        CHECK(capped, "distant caps every layer's low-pass");
        const auto retro = describeEffect("retro laser", 3);
        bool crushed = true;
        for (auto& l : retro.layers) crushed = crushed && l.crush == 6 && l.wave != Wave::Saw;
        CHECK(crushed, "retro crushes and squares");
        CHECK(contains(describeEffect("тяжёлый взрыв", 1).matched, "тяжелый"), "russian modifier matched");
        CHECK(contains(describeEffect("explosion banana", 1).ignored, "banana"), "unknown word reported");
    }
    {   // determinism and variations
        const auto a = describeEffect("sword slash", 5, 0), b = describeEffect("sword slash", 5, 0), c = describeEffect("sword slash", 5, 1);
        CHECK(renderSynth(a.layers, 44100, 1) == renderSynth(b.layers, 44100, 1), "same text+seed -> same samples");
        CHECK(renderSynth(a.layers, 44100, 1) != renderSynth(c.layers, 44100, 1), "variations differ");
        const auto d = describeEffect("sword slash", 5, 0, 2.0f);
        float len = 0;
        for (auto& l : d.layers) len = std::max(len, l.delay + l.duration);
        CHECK(std::fabs(len - 2.0f) < 0.01f, "duration stretches the recipe");
    }
    {   // synth JSON round trip
        const auto r = describeEffect("powerup", 2);
        std::vector<SynthLayer> back;
        std::string why;
        CHECK(parseSynth(synthToJson(r.layers), back, why), "synthToJson parses back");
        CHECK(back.size() == r.layers.size(), "same layer count after round trip");
        CHECK(back.size() == r.layers.size() && std::fabs(back[0].freqStart - r.layers[0].freqStart) < 0.02f, "frequency survives round trip");
    }
}

static void noteRenderer() {
    Score s;
    s.sampleRate = 32000;
    s.frames = 32000;
    Instrument sine;
    sine.attack = 0; sine.decay = 0; sine.sustain = 1; sine.release = 0.01f;
    s.instruments = {sine};
    Note n; n.start = 1000; n.gate = 16000; n.freq = 440; n.velocity = 1; n.pan = 0;
    s.notes = {n};
    std::string why;
    CHECK(validateScore(s, why), "valid score");
    const auto out = renderScore(s);
    CHECK(out.size() == size_t(s.frames) * 2, "stereo output length");
    CHECK(out[0] == 0 && out[999 * 2] == 0, "silent before the note");
    // a centred pure sine at full sustain: sin(2*pi*440*t)
    float maxErr = 0;
    for (uint32_t f = 1000; f < 17000; ++f) {
        const float t = float(f - 1000) / 32000.0f;
        const float want = std::sin(6.2831853f * (440.0f * t - std::floor(440.0f * t)));
        maxErr = std::max(maxErr, std::fabs(out[f * 2] - want));
    }
    CHECK(maxErr < 1e-4f, "pure sine matches the closed form");
    CHECK(out[size_t(16000 + 1000 + 400) * 2] == 0, "silent after release");
    // per-frame body == batch renderer
    const auto blocks = bucketNotes(s);
    float l = 0, r = 0;
    renderFrame(s, blocks, 5000, l, r);
    CHECK(l == out[5000 * 2] && r == out[5000 * 2 + 1], "renderFrame == renderScore");
    // Non-integral pitch near the end of a long score. Compare directly
    // against double precision, independently of the packed increment.
    {
        const auto instrument = packInstrument(sine);
        const float hz = 2731.25f;
        const auto increment = math::phaseIncrement(hz, 48000);
        const double step = double(increment) / 4294967296.0;
        CHECK(std::abs(step * 48000.0 - hz) <= 48000.0 / 8589934592.0, "bounded pitch error");
        double worst = 0;
        for (uint32_t i = kMaxScoreFrames - 4096; i < kMaxScoreFrames; ++i) {
            const double expected = std::sin(6.283185307179586 * double(i) * hz / 48000.0);
            const float actual = math::voiceSample(instrument, i, kMaxScoreFrames, 0, hz, 1, 48000, increment);
            worst = std::max(worst, std::abs(double(actual) - expected));
        }
        CHECK(worst < 0.0062, "long note phase error bounded by half an increment per frame");
        CHECK(math::phaseIncrement(0, 48000) == 0 && math::phaseIncrement(48000, 48000) == 0, "whole turns wrap");
    }
    // pan law
    s.notes[0].pan = 1;
    const auto right = renderScore(s);
    CHECK(right[5013 * 2] == 0 && right[5013 * 2 + 1] != 0, "hard right pan");
    // noise is integer-hashed: exact values
    CHECK(math::hashNoise(1, 2) == math::hashNoise(1, 2) && math::hashNoise(1, 2) != math::hashNoise(1, 3), "hash noise");
    CHECK(math::hashNoise(7, 9) >= -1.0f && math::hashNoise(7, 9) < 1.0f, "hash noise range");
    // validation
    Score bad = s; bad.notes[0].instrument = 3;
    CHECK(!validateScore(bad, why), "missing instrument refused");
    bad = s; bad.frames = kMaxScoreFrames + 1;
    CHECK(!validateScore(bad, why), "too long refused");
    // WAV round trip through the engine decoder
    const auto pcm = toPcm16(out, 0.5f);
    Clip c;
    CHECK(decodeClip(encodeWav(pcm, 2, 32000), c, why) && c.channels == 2 && c.frames() == 32000, "encodeWav decodes");
}

static void music() {
    SoundRequest q;
    q.kind = SoundKind::Music;
    q.text = "напряжённая битва, 140 bpm, минор, 8 тактов";
    MusicPlan p = planMusic(q);
    CHECK(p.mood == "tense" || p.mood == "battle", "mood from russian words");
    CHECK(std::lround(p.bpm) == 140, "bpm from text");
    CHECK(p.bars == 8, "bars from text");
    CHECK(p.scaleName == "minor" || p.scaleName == "harmonic", "minor mode");
    q.text = "calm retro waltz in major";
    p = planMusic(q);
    CHECK(p.mood == "calm" && p.style == "retro" && p.beatsPerBar == 3 && p.scaleName == "major", "calm retro waltz");
    q.text = "epic orchestral boss theme";
    q.key = "D";
    p = planMusic(q);
    CHECK(p.mood == "epic" && p.style == "orchestral" && p.root == 2, "epic orchestral in D");

    q.key.clear();
    q.text = "happy adventure";
    q.bars = 4;
    q.seed = 11;
    SoundResult r = generateSound(q);
    CHECK(r.ok, "music.procedural generates");
    CHECK(r.stems.size() == 4, "pad, bass, melody, drums");
    if (r.stems.size() == 4) {
        CHECK(r.stems[0].name == "pad" && r.stems[3].name == "drums", "stem names");
        CHECK(r.stems[0].intensity == 0 && r.stems[3].intensity > r.stems[2].intensity, "stems fade in by intensity");
        const size_t frames = r.stems[0].clip->frames();
        bool same = true;
        for (auto& s : r.stems) same = same && s.clip->frames() == frames && s.clip->channels == 2;
        CHECK(same, "stems share length and are stereo");
        CHECK(std::fabs(float(frames) / float(r.stems[0].clip->sampleRate) - r.loopSeconds) < 0.01f, "loop length");
        const float expect = 4 * 4 * 60.0f / r.bpm;
        CHECK(std::fabs(r.loopSeconds - expect) < 0.01f, "loop = bars * beats * 60 / bpm");
        for (auto& s : r.stems) CHECK(rmsOf(s.clip->pcm) > 0.005f, "every stem is audible");
    }
    SoundResult again = generateSound(q);
    CHECK(again.ok && again.stems.size() == r.stems.size() && again.stems[2].clip->pcm == r.stems[2].clip->pcm, "music is deterministic");
    q.seed = 12;
    SoundResult other = generateSound(q);
    CHECK(other.ok && other.stems[2].clip->pcm != r.stems[2].clip->pcm, "another seed, another melody");
    q.text = "ambient space drone";
    SoundResult amb = generateSound(q);
    CHECK(amb.ok && amb.stems.size() == 3, "ambient has no drum stem");
    // seamless loop: folding keeps total energy of the tail
    std::vector<float> st = {1, 1, 2, 2, 3, 3, 4, 4, 5, 5};
    auto folded = foldLoop(st, 3);
    CHECK(folded.size() == 6 && folded[0] == 5 && folded[2] == 7 && folded[4] == 3, "foldLoop wraps the tail");
}

static void providers() {
    SoundProviderRegistry reg;
    registerBuiltinSoundProviders(&reg);
    registerBuiltinSoundProviders(&reg);
    CHECK(reg.list().size() == 2, "two built-in providers, registration idempotent");
    auto fx = reg.find("sfx.procedural");
    CHECK(fx && fx->info().caps.runtime && fx->info().caps.deterministic && fx->info().caps.effects, "sfx caps");
    SoundRequest q;
    q.text = "coin";
    q.variations = 3;
    SoundResult r = generateSound(q, "", nullptr, &reg);
    CHECK(r.ok && r.stems.size() == 3, "three takes");
    CHECK(r.ok && r.stems[0].clip->pcm != r.stems[1].clip->pcm, "takes differ");
    q.kind = SoundKind::Music;
    CHECK(!generateSound(q, "sfx.procedural", nullptr, &reg).ok, "sfx provider refuses music");
    CHECK(!generateSound(q, "nope", nullptr, &reg).ok, "unknown provider");
    // cancellation
    SoundProgress prog;
    prog.cancel();
    q.kind = SoundKind::Effect;
    SoundResult c = generateSound(q, "", &prog, &reg);
    CHECK(!c.ok && c.cancelled, "cancelled before the first take");
    // a custom provider plugs in
    struct Fake final : SoundProvider {
        SoundProviderInfo info() const override { SoundProviderInfo i; i.id = "test.fake"; i.caps.effects = true; i.caps.remote = true; return i; }
        SoundResult generate(const SoundRequest&, SoundProgress*) const override {
            SoundResult r; r.ok = true; r.provider = "test.fake";
            auto clip = std::make_shared<Clip>(); clip->pcm.assign(100, 1000); r.stems.push_back({"take1", 0, clip}); return r;
        }
    };
    CHECK(reg.add(std::make_shared<Fake>()), "custom provider added");
    CHECK(generateSound(q, "test.fake", nullptr, &reg).provider == "test.fake", "custom provider runs");
    // request JSON round trip
    SoundRequest in;
    in.kind = SoundKind::Music; in.text = "tense"; in.seed = 9; in.bpm = 120; in.bars = 4; in.key = "F#";
    SoundRequest out;
    std::string prov, why;
    CHECK(soundRequestFromJson(soundRequestToJson(in, "music.procedural"), SoundKind::Music, out, prov, why), "request json parses");
    CHECK(out.text == in.text && out.seed == 9 && out.bars == 4 && out.key == "F#" && prov == "music.procedural", "request survives round trip");
    CHECK(!soundRequestFromJson(Json::parse(R"({"text":"x","bogus":1})"), SoundKind::Effect, out, prov, why), "unknown key refused");
    CHECK(!soundRequestFromJson(Json::parse(R"({"text":""})"), SoundKind::Effect, out, prov, why), "empty text refused");
}

static void bank() {
    AudioEngine a;
    AudioConfig cfg;
    cfg.openDevice = false;
    cfg.sampleRate = 48000;
    a.init(cfg);
    const Json bank = Json::parse(R"({
        "sounds": {
            "boom": { "generate": "heavy distant explosion" },
            "coin": { "generate": { "text": "retro coin pickup", "variations": 3, "seed": 4 }, "bus": "ui" },
            "rain": { "generate": "дождь", "bus": "ambient", "loop": true }
        },
        "music": { "fight": { "generate": { "text": "battle, 150 bpm", "bars": 4 } } }
    })");
    std::string err;
    CHECK(a.loadBank(bank, nullptr, &err), "bank with generate loads");
    if (!err.empty()) std::printf("  %s\n", err.c_str());
    CHECK(a.warnings().empty(), "no warnings");
    const SoundDef* coin = a.sound(a.find("coin"));
    CHECK(coin && coin->clips.size() == 3, "variations become clips");
    const SoundDef* boom = a.sound(a.find("boom"));
    CHECK(boom && boom->clips.size() == 1 && boom->clips[0]->seconds() > 0.5f, "explosion clip");
    CHECK(a.hasMusic("fight") && a.musicHasLayers("fight"), "generated music is an adaptive layer playlist");
    // the same bank twice gives the same samples (seed from the sound name)
    AudioEngine b;
    b.init(cfg);
    CHECK(b.loadBank(bank, nullptr, &err), "second load");
    CHECK(b.sound(b.find("boom"))->clips[0]->pcm == boom->clips[0]->pcm, "bank generation is deterministic");
    // play it offline: audible, not clipped
    a.playMusic("fight", 0.01f);
    a.setMusicIntensity(1.0f);
    a.play("boom");
    std::vector<float> buf(48000 * 2 * 2);
    for (int i = 0; i < 20; ++i) { a.update(0.1); }
    a.render(buf.data(), 48000 * 2);
    float peak = 0; double e = 0;
    for (float v : buf) { peak = std::max(peak, std::fabs(v)); e += double(v) * v; }
    CHECK(peak > 0.05f && peak <= 1.0f, "offline mix audible and within full scale");
    CHECK(e > 1.0, "mix has energy");
    // malformed
    CHECK(!a.loadBank(Json::parse(R"({"sounds":{"x":{"generate":{"text":""}}}})"), nullptr, &err), "empty generate text fails");
    CHECK(!a.loadBank(Json::parse(R"({"sounds":{"x":{"generate":"boom","synth":{"wave":"sine"}}}})"), nullptr, &err), "two sources fail");
    CHECK(!a.loadBank(Json::parse(R"({"sounds":{"x":{"generate":{"text":"boom","provider":"cloud.model"}}}})"), nullptr, &err) &&
          err.find("bake") != std::string::npos, "non-runtime provider refused in a bank with a hint");
    CHECK(!a.loadBank(Json::parse(R"({"music":{"m":{"generate":"calm","files":["a.ogg"]}}})"), nullptr, &err), "generate with files fails");
}


// onset (first frame above 20 % of the channel's peak) of channel ch in interleaved stereo
static int onset(const std::vector<float>& b, int ch) {
    float pk = 0;
    for (size_t i = size_t(ch); i < b.size(); i += 2) pk = std::max(pk, std::fabs(b[i]));
    for (size_t i = size_t(ch); i < b.size(); i += 2) if (std::fabs(b[i]) > 0.2f * pk) return int(i / 2);
    return -1;
}
static double zeroCrossRate(const std::vector<float>& b, int ch, int rate) {
    int z = 0;
    for (size_t i = size_t(ch) + 2; i < b.size(); i += 2) if ((b[i - 2] < 0) != (b[i] < 0)) ++z;
    return double(z) / 2.0 / (double(b.size() / 2) / double(rate));
}

static void spatial() {
    AudioConfig cfg;
    cfg.openDevice = false;
    cfg.sampleRate = 48000;
    cfg.reverb = false;
    auto make = [&](const char* json) {
        auto a = std::make_unique<AudioEngine>();
        a->init(cfg);
        std::string err;
        CHECK(a->loadBank(Json::parse(json), nullptr, &err), "spatial bank loads");
        ListenerPose l;
        a->setListener(l);
        return a;
    };
    const char* bankOff = R"({"spatial":{"reverb":false,"airAbsorption":false,"minDistance":20,"maxDistance":200},
        "sounds":{"tick":{"synth":{"wave":"noise","freq":20000,"duration":0.05,"attack":0,"release":0.01}}}})";
    const char* bankOn = R"({"spatial":{"reverb":false,"airAbsorption":false,"minDistance":20,"maxDistance":200,"binaural":true},
        "sounds":{"tick":{"synth":{"wave":"noise","freq":20000,"duration":0.05,"attack":0,"release":0.01}}}})";
    PlayParams right;
    right.positional = true; right.x = 10; right.y = 0; right.z = 0;
    std::vector<float> buf(4800 * 2);
    {
        auto a = make(bankOff);
        a->play("tick", right);
        a->render(buf.data(), 4800);
        CHECK(onset(buf, 0) == onset(buf, 1), "speakers: no interaural delay");
    }
    {
        auto a = make(bankOn);
        a->play("tick", right);
        a->render(buf.data(), 4800);
        const int lag = onset(buf, 0) - onset(buf, 1);
        std::printf("  binaural lag %d frames (expect ~32)\n", lag);
        CHECK(lag >= 28 && lag <= 48, "binaural: the far (left) ear hears a right source ~0.66 ms later");
        double el = 0, er = 0;
        for (size_t i = 0; i < buf.size(); i += 2) { el += double(buf[i]) * buf[i]; er += double(buf[i + 1]) * buf[i + 1]; }
        CHECK(er > el * 2, "binaural: head shadow + level keep the near ear louder");
        // headphones override: speakers again
        a->setHeadphones(0);
        CHECK(a->headphones() == 0, "headphones override stored");
        CHECK(a->saveSettings().find("headphones 0") != std::string::npos, "headphones saved in settings");
        a->play("tick", right);
        std::vector<float> b2(4800 * 2);
        a->render(b2.data(), 4800);
        CHECK(onset(b2, 0) == onset(b2, 1), "headphones 0 switches binaural off");
        AudioEngine fresh;
        fresh.init(cfg);
        fresh.loadSettings("headphones 1\n");
        CHECK(fresh.headphones() == 1, "headphones loaded from settings");
    }
    {   // source in front vs behind vs below: below gets duller (less high-frequency energy)
        auto a = make(bankOn);
        PlayParams below; below.positional = true; below.x = 0; below.y = -10; below.z = -0.01f;
        PlayParams front; front.positional = true; front.x = 0; front.y = 0; front.z = -10;
        auto hf = [&](const PlayParams& p) {
            a->play("tick", p);
            std::vector<float> b(4800 * 2);
            a->render(b.data(), 4800);
            double e = 0;
            for (size_t i = 2; i < b.size(); i += 2) { const double d = double(b[i]) - b[i - 2]; e += d * d; }
            return e;
        };
        const double f = hf(front), d = hf(below);
        CHECK(d < f * 0.8, "binaural: a source below is duller than one in front");
    }
    {   // Doppler: an approaching tone sounds higher, a receding one lower
        const char* bank = R"({"spatial":{"reverb":false,"airAbsorption":false,"minDistance":5,"maxDistance":2000,"rolloff":0,"doppler":1,"speedOfSound":343},
            "sounds":{"tone":{"synth":{"wave":"sine","freq":1000,"duration":5,"attack":0,"release":0},"loop":true}}})";
        auto run = [&](float speed) {
            auto a = make(bank);
            PlayParams p; p.positional = true; p.x = 0; p.y = 0; p.z = speed > 0.01f ? -150.0f : -100.0f;   // speed of sound delays the start by < 0.5 s
            const VoiceId v = a->play("tone", p);
            std::vector<float> chunk(800 * 2), tail;
            float z = p.z;
            for (int k = 0; k < 90; ++k) {   // 60 position updates per second, like game frames
                z += speed / 60.0f;
                a->setVoicePosition(v, 0, 0, z);
                a->render(chunk.data(), 800);
                if (k >= 40) tail.insert(tail.end(), chunk.begin(), chunk.end());
            }
            return zeroCrossRate(tail, 1, 48000);
        };
        const double still = run(0.0001f), toward = run(60), away = run(-60);
        std::printf("  doppler: still %.0f Hz, approaching %.0f Hz, receding %.0f Hz\n", still, toward, away);
        CHECK(std::fabs(still - 1000) < 15, "no motion: no shift");
        CHECK(toward > 1150 && toward < 1260, "approaching at 60 u/s: ~343/283 = 1.21x");
        CHECK(away < 880 && away > 800, "receding at 60 u/s: ~343/403 = 0.85x");
    }
}

int main() {
    words();
    effects();
    noteRenderer();
    music();
    providers();
    bank();
    spatial();
    if (g_fail) { std::printf("sound_gen_core: %d FAILED\n", g_fail); return 1; }
    std::printf("sound_gen_core: PASS\n");
    return 0;
}
