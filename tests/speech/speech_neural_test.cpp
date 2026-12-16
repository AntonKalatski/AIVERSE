// VOCE S6b: neural voices on the device. Phones -> espeak-style IPA (Piper phoneme_id_map), Piper id sequences,
// retiming the plan from per-symbol durations, SpeechPlayer's asynchronous "neural" voices with a fake backend.
// A real Piper voice (not in the repository, GPL data) runs when AIVERSE_PIPER_MODEL names its .onnx:
//   AIVERSE_PIPER_MODEL=$MODELS/ru-irinia-medium.onnx aiverse_speech_neural_tests
// A real Kokoro voice (config.json saved as <model>.onnx.json next to it) runs with its style pack:
//   AIVERSE_KOKORO_MODEL=$MODELS/kokoro-ru.onnx AIVERSE_KOKORO_STYLE=$MODELS/voices/sveta.bin
//   (optional AIVERSE_KOKORO_TEXT="...", AIVERSE_KOKORO_WAV=line.wav) aiverse_speech_neural_tests
#include "engine/audio/NeuralSpeechBackend.h"
#include "engine/audio/SpeechPlayer.h"
#include "engine/audio/speech/NeuralVoice.h"
#include "engine/data/Json.h"
#include "engine/neural/NeuralModel.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace aiverse;
using namespace aiverse::audio;

static int g_fail = 0, g_pass = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static std::string ipa(const char* text) {
    speech::Voice v;
    const auto u = speech::plan(text, v);
    return speech::ipaString(speech::ipaTokens(u, text));
}

static void ipaTests() {
    // Same symbols espeak-ng ("ru") gives for these words, which Piper voices were trained on.
    CHECK(ipa("Здравствуй, путник.") == "zdrˈɑstvuj, pˈutnʲik.");
    CHECK(ipa("Дорога на север закрыта.") == "dʌrˈoɡa nə sʲˈevʲir zʌkrˈyta.");
    CHECK(ipa("Мы ждём тебя у ворот, щит и меч готовы.").find("mˈy ʒdʲˈɵm tʲibʲˈɑ u") == 0);
    CHECK(ipa("щука, ёлка, яма, люди") == "ɕˈuka, jˈɵɭka, jˈama, ɭʲˈudʲɪ");
    CHECK(ipa("хорошо, молоко!") == "xʌrʌʃˈo, mʌɭʌkˈo!");
    CHECK(ipa("чай") == "tʃʲˈɑj");
    // English (espeak "en-us"): diphthongs, ɹ, ɚ.
    CHECK(ipa("Hello there, the gate is closed.") == "həlˈoʊ ðˈɛɹ, ðə ɡˈeɪt ɪz klˈoʊzt.");
    CHECK(ipa("traveller church") == "tɹˈævəlɚ tʃˈɜːtʃ");
    // Punctuation: dash -> comma, ellipsis -> full stop, repeats collapse; digits are read as words.
    CHECK(ipa("Стой — кто идёт…") .find("stˈoj, ") == 0);
    CHECK(ipa("Стой — кто идёт…").back() == '.');
    CHECK(ipa("Wait!!").back() == '!' && ipa("Wait!!").find("!!") == std::string::npos);
    CHECK(ipa("Мне 12 лет").find("dvʲinˈɑ") != std::string::npos);
    // Every symbol is one code point and points at a phone of the plan (or -1 for spaces / punctuation).
    speech::Voice v;
    const char* text = "Привет, мир. Hello world!";
    const auto u = speech::plan(text, v);
    const auto toks = speech::ipaTokens(u, text);
    bool ok = !toks.empty();
    for (const auto& t : toks) {
        const unsigned char c = (unsigned char)t.symbol[0];
        const size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
        ok &= t.symbol.size() == n;
        ok &= t.phone == -1 ? (t.symbol == " " || t.symbol == "," || t.symbol == "." || t.symbol == "!")
                            : (t.phone >= 0 && size_t(t.phone) < u.phones.size() && u.phones[size_t(t.phone)].ph != speech::Ph::Sil);
    }
    CHECK(ok);
}

static const char* kConfig = R"J({
  "audio": {"sample_rate": 16000}, "espeak": {"voice": "ru"}, "num_speakers": 1,
  "inference": {"noise_scale": 0.5, "length_scale": 1.1, "noise_w": 0.7},
  "phoneme_id_map": {"_": [0], "^": [1], "$": [2], " ": [3], ",": [8], ".": [10], "a": [14], "d": [17], "k": [23],
                     "m": [25], "n": [26], "p": [28], "r": [30], "s": [31], "t": [32], "u": [33], "v": [34], "z": [38],
                     "ɑ": [51], "ʲ": [119], "ˈ": [120], "i": [21], "j": [22]}
})J";

static void configTests() {
    speech::PiperConfig cfg;
    std::string err;
    CHECK(speech::parsePiperConfig(kConfig, cfg, err));
    CHECK(cfg.sampleRate == 16000 && cfg.hop == 256 && cfg.speakers == 1);
    CHECK(std::fabs(cfg.noiseScale - 0.5f) < 1e-6f && std::fabs(cfg.lengthScale - 1.1f) < 1e-6f && std::fabs(cfg.noiseW - 0.7f) < 1e-6f);
    CHECK(cfg.espeakVoice == "ru" && cfg.ids.at("ˈ")[0] == 120);
    CHECK(!speech::parsePiperConfig(R"({"audio": {}})", cfg, err) && err.find("phoneme_id_map") != std::string::npos);
    CHECK(!speech::parsePiperConfig("{nope", cfg, err));

    speech::parsePiperConfig(kConfig, cfg, err);
    speech::Voice v;
    const char* text = "Здравствуй, путник.";
    const auto u = speech::plan(text, v);
    const auto toks = speech::ipaTokens(u, text);
    std::vector<int> owner;
    std::vector<std::string> missing;
    const auto ids = speech::piperIds(toks, cfg, &owner, &missing);
    // ^ _ then (id _)* then $: "zdrˈɑstvuj, pˈutnʲik." has 22 symbols, all in this map.
    CHECK(missing.empty());
    CHECK(ids.size() == 3 + 2 * toks.size());
    CHECK(ids[0] == 1 && ids[1] == 0 && ids.back() == 2);
    CHECK(ids[2] == 38 && ids[3] == 0);                       // z, pad
    CHECK(owner.size() == ids.size() && owner[0] == -1 && owner[1] == -1 && owner[2] == 0 && owner[3] == 0 && owner.back() == -1);
    // A symbol the voice lacks is skipped and listed once.
    cfg.ids.erase("ʲ");
    missing.clear();
    const auto ids2 = speech::piperIds(toks, cfg, &owner, &missing);
    CHECK(missing.size() == 1 && missing[0] == "ʲ" && ids2.size() == ids.size() - 2);
}

static void retimeTests() {
    speech::Voice v;
    const char* text = "Стой, путник";
    auto u = speech::plan(text, v);
    const auto toks = speech::ipaTokens(u, text);
    // Every symbol 1000 samples, the comma 8000 (a long pause in the audio).
    std::vector<double> b(toks.size()), e(toks.size());
    double at = 500;
    for (size_t i = 0; i < toks.size(); ++i) {
        const double len = toks[i].symbol == "," ? 8000 : 1000;
        b[i] = at; e[i] = at + len; at += len;
    }
    const double total = at + 700;
    speech::retimePlan(u, toks, b, e, total, 16000);
    CHECK(std::fabs(u.seconds - float(total / 16000)) < 1e-5f);
    CHECK(u.words.size() == 2);
    // "Стой" = s t ˈ o j: 5 symbols from 500 samples.
    CHECK(std::fabs(u.words[0].start - 500.f / 16000) < 1e-4f && std::fabs(u.words[0].end - 5500.f / 16000) < 1e-4f);
    // The second word starts after the comma (8000) and the space (1000).
    CHECK(std::fabs(u.words[1].start - 14500.f / 16000) < 1e-4f);
    bool mono = true, covers = true;
    for (size_t i = 1; i < u.phones.size(); ++i) mono &= u.phones[i].start >= u.phones[i - 1].start - 1e-6f;
    for (size_t i = 1; i < u.phones.size(); ++i) covers &= std::fabs(u.phones[i].start - (u.phones[i - 1].start + u.phones[i - 1].duration)) < 1e-4f;
    CHECK(mono && covers);
    // The pause between the words holds the comma's time.
    float pause = 0;
    for (const auto& p : u.phones) if (p.ph == speech::Ph::Sil && p.start > u.words[0].end - 1e-4f && p.start < u.words[1].start) pause += p.duration;
    CHECK(pause > 8000.f / 16000 - 1e-3f);
    const auto keys = speech::visemeKeys(u);
    CHECK(!keys.empty() && std::fabs(keys.back().time - u.seconds) < 0.05f);
}

// Backend that answers after `delay` take() calls; formant audio stands in for the model.
class FakeBackend final : public SpeechNeuralBackend {
public:
    int delay = 2;
    bool fail = false;
    size_t submits = 0, renders = 0;
    uint64_t submit(NeuralLineRequest r) override {
        ++submits;
        jobs.push_back({++next, std::move(r), delay});
        return next;
    }
    bool take(uint64_t ticket, speech::SpeechAudio& out, std::string& error) override {
        for (auto it = jobs.begin(); it != jobs.end(); ++it) {
            if (it->ticket != ticket) continue;
            if (it->wait-- > 0) return false;
            if (fail) error = "model broken";
            else make(it->r, out);
            jobs.erase(it);
            return true;
        }
        return false;
    }
    bool render(const NeuralLineRequest& r, speech::SpeechAudio& out, std::string& error) override {
        ++renders;
        if (fail) { error = "model broken"; return false; }
        make(r, out);
        return true;
    }

private:
    struct Job { uint64_t ticket; NeuralLineRequest r; int wait; };
    std::deque<Job> jobs;
    uint64_t next = 0;
    static void make(const NeuralLineRequest& r, speech::SpeechAudio& out) {
        speech::Voice v = r.voice;
        v.pitch = 300;   // recognisably not the formant fallback's pitch
        out = speech::synthesize(r.text, v);
    }
};

static void playerTests() {
    AudioEngine a;
    AudioConfig c;
    c.openDevice = false;
    c.sampleRate = 48000;
    a.init(c);
    const Json bank = Json::parse(R"J({"speech": {"voices": {
        "irina": {"neural": "voices/irina.onnx", "rate": 1.1, "lang": "ru"},
        "multi": {"neural": "voices/multi.onnx", "speaker": 3},
        "plain": {"preset": "male"}}}})J");
    std::string err;
    CHECK(a.loadBank(bank, nullptr, &err));
    {
        SpeechPlayer bad(a);
        CHECK(!bad.load(Json::parse(R"({"speech": {"voices": {"x": {"neural": "a"}}}})"), &err) && err.find("neural") != std::string::npos);
    }
    // No backend: formant synthesis with one warning.
    {
        SpeechPlayer sp(a);
        CHECK(sp.load(bank, &err));
        CHECK(sp.usesNeural() && !sp.hasNeural());
        CHECK(sp.voice("multi")->speaker == 3 && sp.voice("irina")->neural == "voices/irina.onnx");
        CHECK(sp.say("irina", "Привет") != kNoVoice);
        CHECK(sp.say("irina", "Ещё раз") != kNoVoice);
        size_t n = 0;
        for (const auto& w : sp.warnings()) n += w.find("no neural backend") != std::string::npos;
        CHECK(n == 1);
    }
    auto fake = std::make_shared<FakeBackend>();
    SpeechPlayer sp(a);
    CHECK(sp.load(bank, &err));
    sp.setNeural(fake);
    // Anonymous line: nothing plays until the audio is ready, then update() starts it.
    CHECK(sp.say("irina", "Здравствуй, путник.") == kNoVoice);
    CHECK(sp.rendering() == 1 && fake->submits == 1);
    sp.update();
    sp.update();
    CHECK(sp.rendering() == 1);
    sp.update();
    CHECK(sp.rendering() == 0 && sp.cached() == 1);
    // Ready now: plays at once, from the cache.
    const VoiceId again = sp.say("irina", "Здравствуй, путник.");
    CHECK(again != kNoVoice && fake->submits == 1);
    CHECK(sp.state(again).line && sp.state(again).line->clip->sampleRate == 22050);
    // A plain voice never waits.
    CHECK(sp.say("plain", "Стой") != kNoVoice);

    // Speaker: the first line waits for its audio (counted as queued), the second renders while the first plays.
    SpeakOrder o;
    o.speaker = 7; o.voice = "irina"; o.text = "Первая реплика."; o.label = "Ирина";
    CHECK(sp.speak(o) == kNoVoice);
    CHECK(sp.queued(7) == 1 && sp.speakerVoice(7) == kNoVoice);
    o.text = "Вторая реплика.";
    CHECK(sp.speak(o) == kNoVoice && sp.queued(7) == 2);
    for (int i = 0; i < 4 && sp.speakerVoice(7) == kNoVoice; ++i) sp.update();
    const VoiceId first = sp.speakerVoice(7);
    CHECK(first != kNoVoice);
    CHECK(sp.state(first).line && sp.state(first).line->text == "Первая реплика.");
    CHECK(fake->submits == 3);                                 // the queued line was sent while the first plays
    const auto caps = sp.captions();
    CHECK(caps.size() == 1 && caps[0].label == "Ирина");
    // Interrupt drops the waiting line too.
    o.text = "Срочно!"; o.interrupt = true;
    sp.speak(o);
    CHECK(sp.queued(7) == 1 && sp.speakerVoice(7) == kNoVoice);
    sp.silence(7);
    CHECK(sp.queued(7) == 0);
    // prepare(): render ahead for dialogue.
    CHECK(!sp.prepare("irina", "Позже."));
    CHECK(!sp.prepare("irina", "Позже.") && fake->submits == 5);   // once per line
    CHECK(sp.prepare("plain", "Позже."));
    // line() blocks on the backend (Studio preview).
    const auto ln = sp.line("multi", "Hello");
    CHECK(ln && fake->renders == 1 && !ln->utterance.words.empty());

    // A failing model falls back to formant synthesis with one warning, and the line still plays.
    auto broken = std::make_shared<FakeBackend>();
    broken->fail = true;
    broken->delay = 0;
    SpeechPlayer sb(a);
    CHECK(sb.load(bank, &err));
    sb.setNeural(broken);
    CHECK(sb.say("irina", "Раз") == kNoVoice);
    sb.update();
    CHECK(sb.rendering() == 0 && sb.cached() == 1);
    size_t warned = 0;
    for (const auto& w : sb.warnings()) warned += w.find("model broken") != std::string::npos;
    CHECK(warned == 1);
    CHECK(sb.say("irina", "Два") != kNoVoice);                // voice marked broken: formant at once, no new submit
    CHECK(broken->submits == 1);
}

static std::string slurp(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

// Kokoro ids from a small vocab: pads, one id per code point, English pairs merged (misaki), substitutions.
// torch.angle as Kokoro exports it: Where(re < 0, Where(im > 0, atan + pi, atan - pi), atan). The loader turns the
// inner Greater into GreaterOrEqual, so an exact +0 imaginary part (DC / Nyquist) gives +pi as in training.
static void kokoroAngleTest() {
    using neural::Node;
    neural::NeuralModel m;
    auto node = [&](const char* op, std::vector<std::string> in, const char* out) {
        Node n;
        n.opType = op;
        n.inputs = std::move(in);
        n.outputs = {out};
        m.nodes.push_back(n);
    };
    node("Div", {"im", "re"}, "q");
    node("Atan", {"q"}, "a");
    node("Greater", {"im", "zero"}, "gt");
    node("Less", {"re", "zero"}, "lt");
    node("Add", {"a", "pi"}, "ap");
    node("Sub", {"a", "pi"}, "am");
    node("Where", {"gt", "ap", "am"}, "w");
    node("Where", {"lt", "w", "a"}, "phase");
    node("Greater", {"re", "zero"}, "other");   // not part of the pattern: stays
    CHECK(speech::kokoroAngleFix(m) == 1);
    CHECK(m.nodes[2].opType == "GreaterOrEqual" && m.nodes[8].opType == "Greater");
}

static void kokoroIdTests() {
    const char* cfgText = R"({"vocab":{" ":16,",":3,".":4,"ˈ":156,"O":31,"A":24,"ʧ":133,"ə":83,"ɹ":123,"l":54,"h":50,
        "k":53,"z":68,"ɡ":92,"t":62,"ð":81,"ɛ":86,"ɪ":102,"s":61,"o":57,"a":43,"p":58,"u":63,"ʲ":146,"n":56,"i":51,
        "d":46,"r":60,"v":64,"ʌ":138,"j":52,"ɑ":69,"e":47,"y":67,"m":55}})";
    speech::PiperConfig cfg;
    std::string err;
    CHECK(speech::parsePiperConfig(cfgText, cfg, err) && cfg.kokoro && cfg.sampleRate == 24000 && cfg.hop == 600);
    speech::Voice v;
    const char* en = "Hello, the gate is closed.";
    auto u = speech::plan(en, v);
    auto toks = speech::ipaTokens(u, en);
    std::vector<int> owner, partner;
    std::vector<std::string> missing;
    const auto ids = speech::kokoroIds(toks, u, cfg, &owner, &partner, &missing);
    CHECK(ids.size() >= 3 && ids.front() == 0 && ids.back() == 0 && owner.front() == -1 && owner.back() == -1);
    // "oʊ" in hello -> O (31) with its two tokens, "eɪ" in gate -> A (24).
    int merged = 0;
    bool hasO = false, hasA = false;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (partner[i] >= 0) { ++merged; CHECK(partner[i] == owner[i] + 1); }
        hasO |= ids[i] == 31;
        hasA |= ids[i] == 24;
    }
    CHECK(merged >= 3 && hasO && hasA);
    // Russian: ɵ / ɭ fall back to o / l when the vocab lacks them; nothing is reported missing.
    const char* ru = "Идём, ёлка.";
    u = speech::plan(ru, v);
    toks = speech::ipaTokens(u, ru);
    missing.clear();
    const auto rids = speech::kokoroIds(toks, u, cfg, &owner, &partner, &missing);
    CHECK(missing.empty());
    CHECK(std::count(rids.begin(), rids.end(), 57) >= 2 && std::count(rids.begin(), rids.end(), 54) >= 1);
}

static void writeWav(const char* path, const std::vector<float>& pcm, int rate) {
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t x) { f.write(reinterpret_cast<const char*>(&x), 4); };
    auto u16 = [&](uint16_t x) { f.write(reinterpret_cast<const char*>(&x), 2); };
    f.write("RIFF", 4); u32(uint32_t(36 + pcm.size() * 2)); f.write("WAVEfmt ", 8); u32(16); u16(1); u16(1);
    u32(uint32_t(rate)); u32(uint32_t(rate * 2)); u16(2); u16(16); f.write("data", 4); u32(uint32_t(pcm.size() * 2));
    for (float x : pcm) u16(uint16_t(int16_t(std::lround(std::clamp(x, -1.f, 1.f) * 32767.f))));
}

static void kokoroModelTest(const char* path, const char* stylePath) {
    std::printf("kokoro voice: %s\n", path);
    auto backend = makeNeuralSpeechBackend([](const std::string& p, std::string& out) {
        out = slurp(p);
        return !out.empty();
    });
    NeuralLineRequest r;
    r.model = path;
    r.style = stylePath;
    const char* text = std::getenv("AIVERSE_KOKORO_TEXT");
    r.text = text && *text ? text : "Здравствуй, путник. Дорога на север закрыта.";
    speech::voicePreset("female", r.voice);
    speech::SpeechAudio out;
    std::string err;
    const auto t0 = std::chrono::steady_clock::now();
    CHECK(backend->render(r, out, err));
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (!err.empty()) std::printf("  error: %s\n", err.c_str());
    CHECK(out.sampleRate == 24000 && out.seconds() > 1.0f && out.seconds() < 12.0f);
    float peak = 0;
    for (float x : out.pcm) peak = std::max(peak, std::fabs(x));
    CHECK(std::fabs(peak - r.voice.volume) < 1e-3f);
    bool inc = !out.utterance.words.empty();
    for (size_t i = 1; i < out.utterance.words.size(); ++i) inc &= out.utterance.words[i].start >= out.utterance.words[i - 1].end - 1e-4f;
    CHECK(inc && out.utterance.words.back().end <= out.seconds() + 1e-3f);
    CHECK(!out.visemes.empty());
    std::printf("  %.2f s of speech rendered in %.2f s\n", out.seconds(), secs);
    for (const auto& w : out.utterance.words) std::printf("  %s %.2f-%.2f\n", w.text.c_str(), w.start, w.end);
    if (const char* wav = std::getenv("AIVERSE_KOKORO_WAV"); wav && *wav) writeWav(wav, out.pcm, out.sampleRate);
}

static void realModelTest(const char* path) {
    std::printf("real voice: %s\n", path);
    auto backend = makeNeuralSpeechBackend([](const std::string& p, std::string& out) {
        out = slurp(p);
        return !out.empty();
    });
    NeuralLineRequest r;
    r.model = path;
    r.text = "Здравствуй, путник. Дорога на север закрыта.";
    speech::voicePreset("female", r.voice);
    speech::SpeechAudio out;
    std::string err;
    CHECK(backend->render(r, out, err));
    if (!err.empty()) std::printf("  error: %s\n", err.c_str());
    CHECK(out.sampleRate == 22050 && out.seconds() > 2.0f && out.seconds() < 6.0f);
    float peak = 0;
    for (float x : out.pcm) peak = std::max(peak, std::fabs(x));
    CHECK(std::fabs(peak - r.voice.volume) < 1e-3f);
    CHECK(out.utterance.words.size() == 6);
    bool inc = true;
    for (size_t i = 1; i < out.utterance.words.size(); ++i) inc &= out.utterance.words[i].start >= out.utterance.words[i - 1].end - 1e-4f;
    CHECK(inc && out.utterance.words.back().end <= out.seconds() + 1e-3f);
    // The sentence pause after "путник." is audible: the gap between the words is longer than 0.2 s.
    CHECK(out.utterance.words[2].start - out.utterance.words[1].end > 0.2f);
    // Asynchronous path gives the same audio (same seed, same plan).
    const uint64_t t = backend->submit(r);
    speech::SpeechAudio async;
    for (int i = 0; i < 6000 && !backend->take(t, async, err); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(async.pcm.size() == out.pcm.size());
    for (const auto& w : out.utterance.words) std::printf("  %s %.2f-%.2f\n", w.text.c_str(), w.start, w.end);
}

int main() {
    ipaTests();
    configTests();
    retimeTests();
    playerTests();
    kokoroIdTests();
    kokoroAngleTest();
    if (const char* m = std::getenv("AIVERSE_KOKORO_MODEL"); m && *m) {
        const char* st = std::getenv("AIVERSE_KOKORO_STYLE");
        kokoroModelTest(m, st ? st : "");
    } else std::printf("kokoro voice: skipped (set AIVERSE_KOKORO_MODEL and AIVERSE_KOKORO_STYLE)\n");
    if (const char* m = std::getenv("AIVERSE_PIPER_MODEL"); m && *m) realModelTest(m);
    else std::printf("real voice: skipped (set AIVERSE_PIPER_MODEL to a Piper .onnx)\n");
    std::printf("speech_neural: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
