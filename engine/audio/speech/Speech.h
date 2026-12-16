// VOCE speech synthesis: text -> phonemes -> prosody -> control track -> PCM, with exact viseme keys for the face
// and per-word times for subtitles. Presentation only (never feeds authoritative ECS), float math, no network.
//
//   speech::Voice v; speech::voicePreset("female", v); v = speech::varied(v, npcSeed);
//   speech::SpeechAudio a = speech::synthesize("Привет! Как дела?", v);
//   // a.pcm (mono float, a.sampleRate), a.visemes -> vivid::Face::setViseme, a.words -> subtitles
//
// Languages: Russian and English, picked per word by script (Cyrillic / Latin), so mixed lines work. Inline markup:
//   "+" before a vowel marks stress ("молок+о"); *word* emphasises; [pause 300] inserts milliseconds of silence;
//   [rate 1.2] / [pitch 0.9] scale tempo / pitch from that point on. Digits are read as words.
//
// Renderer: harmonic + noise model in closed form. The control track holds per-frame (frameSamples) values: start
// phase and linear F0 of the frame, harmonic amplitudes (formant envelope already applied) and a band-pass FIR
// kernel for the noise source. Every output sample depends only on the track and its index, so the GPU twin
// (audio.speech_render, Stage S2) evaluates samples in parallel and is compared to renderSample by tolerance.
#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::audio::speech {

// Phoneme inventory shared by every language (SAMPA-like names in phonemeName).
enum class Ph : uint8_t {
    Sil,
    // vowels
    A, E, I, O, U, Y /* ы */, Ae /* cat */, Ah /* reduced / cup */, Er /* bird */, Ih /* bit */, Uh /* book */, Aw /* law */,
    // glides and liquids
    J, W, L, R /* EN approximant */, Rr /* RU trill */,
    // nasals
    M, N, Ng,
    // stops
    P, B, T, D, K, G,
    // fricatives
    F, V, S, Z, Sh, Zh, H /* EN h */, X /* RU х */, Th, Dh,
    // affricates
    Ch, Ts, Dj,
    Count
};
inline constexpr int kPhonemes = int(Ph::Count);
const char* phonemeName(Ph p);
bool isVowel(Ph p);

// Mouth shapes; order matches engine/character/vivid/Face.h Viseme and libraries LipSync LipViseme.
enum class Viseme : uint8_t { Silence, Aa, Ee, Oh, Fv, Mbp };
inline constexpr int kVisemes = 6;
Viseme phonemeViseme(Ph p);

enum class Lang : uint8_t { Auto, Ru, En };

struct Voice {
    float pitch = 115;          // Hz, mean F0
    float pitchRange = 1;       // intonation depth multiplier (0 = monotone)
    float formantScale = 1;     // vocal tract: 1 adult male, ~1.17 female, ~1.3 child, <1 giant
    float rate = 1;             // tempo multiplier
    float breathiness = 0.1f;   // 0..1 aspiration mixed into voiced sound
    float roughness = 0.1f;     // 0..1 jitter / shimmer
    float tilt = 1;             // spectral slope of the glottal source (higher = darker)
    float volume = 0.8f;        // peak-ish output level 0..1
    bool whisper = false;       // no voicing, noise through the formants
    bool robot = false;         // fixed pitch buzz
    uint32_t seed = 1;          // jitter / noise seed
};
// Presets: male, female, child, elder, robot, giant, whisper. False for an unknown name (v unchanged).
bool voicePreset(std::string_view name, Voice& v);
std::span<const std::string_view> voicePresetNames();
// Per-character variation of a voice: pitch +-8 %, formants +-4 %, rate +-6 %, own seed.
Voice varied(const Voice& v, uint32_t characterSeed);
// Empty string when valid, else the name of the bad field.
std::string validate(const Voice& v);

struct SpeakOptions {
    Lang lang = Lang::Auto;
    int sampleRate = 22050;
    int frameSamples = 64;      // control-track frame (2.9 ms at 22.05 kHz)
    int maxHarmonics = 80;
    int noiseTaps = 32;
};

// One phoneme of the planned utterance.
struct Phone {
    Ph ph = Ph::Sil;
    float start = 0, duration = 0;  // seconds
    float pitch = 1;                // F0 multiplier at the phone centre (prosody)
    float amp = 1;                  // loudness multiplier
    bool stressed = false, soft = false;   // soft: palatalised (Russian)
    int word = -1;                  // index into Utterance::words, -1 for pauses
};
struct Word {
    std::string text;
    uint32_t byteBegin = 0, byteEnd = 0;   // range in the source text
    float start = 0, end = 0;              // seconds
    Lang lang = Lang::En;
};
struct Utterance {
    std::vector<Phone> phones;
    std::vector<Word> words;
    float seconds = 0;
};

// Text front end only: phoneme string of one word (stress applied), for tests and the Studio stress editor.
// Space-separated phoneme names, stressed vowels prefixed with '\''.
std::string transcribe(std::string_view word, Lang lang);
// Reads digits as words ("12" -> "двенадцать" / "twelve").
std::string numberToWords(uint64_t n, Lang lang);
// Text -> phones with durations and prosody.
Utterance plan(std::string_view text, const Voice& v, const SpeakOptions& o = {});

// Control track for the closed-form renderer (also the GPU twin's input buffers).
struct ControlTrack {
    int sampleRate = 22050, frameSamples = 64, harmonics = 80, taps = 32;
    uint32_t seed = 1;
    size_t samples = 0;
    std::vector<float> phase0;   // per frame: fundamental phase at the frame start, wrapped to [0, 2pi)
    std::vector<float> f0a, f0b; // per frame: F0 (Hz) at the start / end (linear inside the frame)
    std::vector<float> harm;     // per frame * harmonics: amplitude of harmonic k+1 (0 above Nyquist)
    std::vector<float> noise;    // per frame * taps: band-pass FIR kernel already scaled by the noise level
    std::vector<float> noiseMod; // per frame: pitch-synchronous modulation depth of the noise (voiced fricatives)
    size_t frames() const { return f0a.size(); }
};
ControlTrack controls(const Utterance& u, const Voice& v, const SpeakOptions& o = {});
// CPU reference of one output sample (independent of every other sample).
float renderSample(const ControlTrack& t, size_t i);
// Renders samples [begin, begin + out.size()).
void render(const ControlTrack& t, std::span<float> out, size_t begin = 0);

// Neural voices (Piper / VITS through SYNAPSE, engine/audio/speech/NeuralVoice.h): the planned phones as espeak-style
// IPA symbols, one Unicode code point per token, in the order a Piper phoneme_id_map expects them ("ˈ" before a
// stressed vowel, "ʲ" after a palatalised consonant, " " between words, the text's punctuation after a word).
// `phone` is the index in u.phones the symbol belongs to (-1 for spaces and punctuation), so the model's per-symbol
// durations can retime the plan for lips and subtitles.
struct IpaToken {
    std::string symbol;   // UTF-8, one code point
    int phone = -1;
};
std::vector<IpaToken> ipaTokens(const Utterance& u, std::string_view text);
// The symbols joined (tests, Studio).
std::string ipaString(std::span<const IpaToken> tokens);

struct VisemeKey { float time = 0; Viseme viseme = Viseme::Silence; float weight = 0; };
// Keys at every phone start (same layout as libraries LipSync VisemeKey); closes with Silence at the end.
std::vector<VisemeKey> visemeKeys(const Utterance& u);
// Blend weights at `time`: a key holds, then blends into the next over its last 60 ms (same rule as LipSync).
std::array<float, kVisemes> sampleVisemes(std::span<const VisemeKey> keys, float time);

struct SpeechAudio {
    std::vector<float> pcm;   // mono
    int sampleRate = 22050;
    Utterance utterance;
    std::vector<VisemeKey> visemes;
    float seconds() const { return sampleRate > 0 ? float(pcm.size()) / float(sampleRate) : 0.f; }
};
SpeechAudio synthesize(std::string_view text, const Voice& v, const SpeakOptions& o = {});
// 16-bit PCM for audio::Clip.
std::vector<int16_t> toPcm16(std::span<const float> pcm);

} // namespace aiverse::audio::speech
