// aiverse_speech_say: renders one line with a VOCE neural voice (Piper / VITS or Kokoro through SYNAPSE) into a WAV,
// the same path the game uses for "neural" voices (front end, stress, numbers, markup). Editor-time tool: a provider
// for tools/speech/bake_lines.py, so baked lines sound exactly like the on-device voice.
//
//   aiverse_speech_say --model voices/kokoro-ru.onnx [--style voices/sveta.bin] [--preset female] [--lang ru|en|auto]
//                      [--rate 1] [--speaker 0] --out line.wav [text]       (text from stdin when not given)
//
// The model's config sits next to it as <model>.json. Prints seconds of speech and render time.
#include "engine/audio/NeuralSpeechBackend.h"
#include "engine/audio/SpeechPlayer.h"
#include "engine/audio/speech/NeuralVoice.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>

using namespace aiverse::audio;

static bool slurp(const std::string& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

static bool writeWav(const std::string& path, const std::vector<float>& pcm, int rate) {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    auto u32 = [&](uint32_t x) { f.write(reinterpret_cast<const char*>(&x), 4); };
    auto u16 = [&](uint16_t x) { f.write(reinterpret_cast<const char*>(&x), 2); };
    f.write("RIFF", 4); u32(uint32_t(36 + pcm.size() * 2)); f.write("WAVEfmt ", 8); u32(16); u16(1); u16(1);
    u32(uint32_t(rate)); u32(uint32_t(rate * 2)); u16(2); u16(16); f.write("data", 4); u32(uint32_t(pcm.size() * 2));
    for (float x : pcm) u16(uint16_t(int16_t(std::lround(std::clamp(x, -1.f, 1.f) * 32767.f))));
    return bool(f);
}

int main(int argc, char** argv) {
    NeuralLineRequest r;
    std::string out, preset = "female", lang = "auto";
    float rate = 1.f;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : std::string(); };
        if (a == "--model") r.model = next();
        else if (a == "--style") r.style = next();
        else if (a == "--preset") preset = next();
        else if (a == "--lang") lang = next();
        else if (a == "--rate") rate = std::stof(next());
        else if (a == "--speaker") r.speaker = std::stoi(next());
        else if (a == "--out") out = next();
        else if (a == "--help" || a == "-h") {
            std::printf("usage: aiverse_speech_say --model M.onnx [--style S.bin] [--preset P] [--lang ru|en|auto] [--rate R] "
                        "[--speaker N] --out OUT.wav [text]\n");
            return 0;
        } else r.text += (r.text.empty() ? "" : " ") + a;
    }
    if (r.text.empty()) {
        std::ostringstream s;
        s << std::cin.rdbuf();
        r.text = s.str();
    }
    if (r.model.empty() || out.empty() || r.text.empty()) {
        std::fprintf(stderr, "aiverse_speech_say: --model, --out and a text are required (--help)\n");
        return 2;
    }
    if (!speech::voicePreset(preset, r.voice)) { std::fprintf(stderr, "unknown preset %s\n", preset.c_str()); return 2; }
    r.voice.rate = rate;
    r.lang = lang == "ru" ? speech::Lang::Ru : lang == "en" ? speech::Lang::En : speech::Lang::Auto;
    auto backend = makeNeuralSpeechBackend([](const std::string& p, std::string& o) { return slurp(p, o); });
    speech::SpeechAudio a;
    std::string err;
    const auto t0 = std::chrono::steady_clock::now();
    if (!backend->render(r, a, err)) { std::fprintf(stderr, "aiverse_speech_say: %s\n", err.c_str()); return 1; }
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (!writeWav(out, a.pcm, a.sampleRate)) { std::fprintf(stderr, "aiverse_speech_say: cannot write the WAV\n"); return 1; }
    std::printf("%.2f s of speech, rendered in %.2f s\n", a.seconds(), secs);
    return 0;
}
