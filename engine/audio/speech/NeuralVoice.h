// VOCE neural voices: Piper / VITS and Kokoro models (ONNX) running on the device through SYNAPSE (engine/neural).
//
//   speech::NeuralVoice nv;
//   nv.load(onnxBytes, configJsonText, error, &workerPool);     // <voice>.onnx + <voice>.onnx.json from Piper
//   speech::SpeechAudio a;
//   nv.speak("Здравствуй, путник.", voice, {}, 0, a, error);   // a.pcm at the model's rate, a.utterance, a.visemes
//
// The text goes through the VOCE front end (stress, numbers, markup, per-word language), the planned phones become
// espeak-style IPA symbols (speech::ipaTokens) and Piper phoneme ids ("^", "_" between ids, "$"), the model renders
// the waveform. Piper models compute a duration for every id (the Ceil tensor "w_ceil" that
// piper_tts.patch_voice_with_alignment exposes); the session reads it the same way, so the plan is retimed exactly to
// the audio: phones, words (subtitles, karaoke) and viseme keys (lips) follow the neural voice.
//
// Session: the id input is planned for a fixed capacity (`maxIds`, padded with zeros, the model masks by
// input_lengths); longer lines are split at sentence and comma boundaries and rendered piece by piece. The output
// length depends on the predicted durations, so SYNAPSE plans per line length (data-dependent shapes; about 0.3 s per
// new length on a desktop CPU) and keeps `maxPlans` plans. Each plan holds its own copy of the weights (Piper medium:
// 63 MB), so the default keeps one. Not thread-safe: one speak() at a time (NeuralSpeechBackend serialises).
//
// Kokoro (StyleTTS2 + iSTFTNet, 82M, 24 kHz; onnx-community/Kokoro-82M-v1.0-ONNX layout, also Russian fine-tunes
// with the same graph): config is the model's config.json ("vocab": one id per IPA code point) saved as
// <model>.onnx.json; a voice is a style pack (voices/<name>.bin, float32 [510, 256]) passed to speak(). Ids are
// "0 ids 0" without padding (the model has no mask: padding changes the durations), so the session is planned for
// the exact length of each piece (the model is shared, not copied, between plans). English symbols follow Kokoro's
// misaki set (oʊ -> O, eɪ -> A, aɪ -> I, aʊ -> W, ɔɪ -> Y, ɹ, ʧ, ʤ, no length marks); a merged pair's duration is
// split between its two phones. Per-id durations come from the Round -> Clip of the duration predictor.
//
// Presentation only: noise comes from SessionOptions::seed (same seed, same audio), nothing feeds the simulation.
// GPU-TWIN: exempt — the operators are SYNAPSE's (each has its GPU twin there); this file only maps symbols and times
// (catalog audio.speech_neural, reason in docs/compute-gpu.md).
#pragma once
#include "Speech.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aiverse { class WorkerPool; }
namespace aiverse::neural { class NeuralSession; struct NeuralModel; }

namespace aiverse::audio::speech {

struct PiperConfig {
    bool kokoro = false;           // Kokoro config ("vocab"), else Piper ("phoneme_id_map")
    int sampleRate = 22050;
    int hop = 256;                 // audio samples per duration frame
    int speakers = 1;
    float noiseScale = 0.667f, lengthScale = 1.f, noiseW = 0.8f;
    std::string espeakVoice;       // "ru", "en-us", ... (informational: VOCE does its own front end)
    std::unordered_map<std::string, std::vector<int64_t>> ids;   // phoneme_id_map
};
// Reads a Piper voice config (<voice>.onnx.json) or a Kokoro config.json. False with a message when neither
// phoneme_id_map nor vocab is there.
bool parsePiperConfig(const std::string& json, PiperConfig& out, std::string& error);

// Piper id sequence for the symbols: "^" "_" then every known symbol followed by "_", then "$". `owner` gets the
// token index each id belongs to (the pad after a symbol belongs to it; -1 for "^", the first "_" and "$").
// Symbols the map lacks are skipped and listed in `missing` (once each).
std::vector<int64_t> piperIds(std::span<const IpaToken> tokens, const PiperConfig& cfg, std::vector<int>* owner = nullptr,
                              std::vector<std::string>* missing = nullptr);

// Kokoro id sequence: 0, one id per symbol (English pairs merged to Kokoro's single symbols), 0. `owner` gets the
// token of every id (-1 for the pads), `partner` the second token of a merged pair (-1 otherwise).
// Kokoro exports spell torch.angle as atan with two Where; makes im == +0 give +pi as in training. Returns nodes changed.
int kokoroAngleFix(neural::NeuralModel& m);

std::vector<int64_t> kokoroIds(std::span<const IpaToken> tokens, const Utterance& u, const PiperConfig& cfg,
                               std::vector<int>* owner = nullptr, std::vector<int>* partner = nullptr,
                               std::vector<std::string>* missing = nullptr);

// Retimes a plan from the audio span of every token ([begin, end) in samples, begin < 0 = not rendered) in a line of
// `totalSamples`: every phone spans its tokens, pauses fill the gaps between words, words span their phones, the
// viseme keys are not touched (call visemeKeys after). Tests use it directly.
void retimePlan(Utterance& u, std::span<const IpaToken> tokens, std::span<const double> begin, std::span<const double> end,
                double totalSamples, int sampleRate);

struct NeuralVoiceOptions {
    int maxIds = 256;            // id capacity of one model run (longer lines are split)
    uint32_t maxPlans = 1;       // SYNAPSE plans kept (each copies the weights)
    uint32_t seed = 1;           // noise of the model (SessionOptions::seed)
    WorkerPool* workers = nullptr;
};

class NeuralVoice {
public:
    NeuralVoice();
    ~NeuralVoice();
    NeuralVoice(const NeuralVoice&) = delete;
    NeuralVoice& operator=(const NeuralVoice&) = delete;

    bool load(std::span<const uint8_t> onnx, const std::string& configJson, std::string& error, const NeuralVoiceOptions& o = {});
    bool loaded() const;
    const PiperConfig& config() const { return cfg_; }
    bool aligned() const { return !durations_.empty(); }   // the model gives per-id durations

    // Renders a line. v.rate scales the tempo (length_scale / rate), v.volume is the output peak; the other formant
    // settings do not apply to a neural voice. `speaker` selects a voice of a multi-speaker model.
    // Kokoro: `style` is the voice's style pack (float32 rows of 256, row = symbol count - 1); required.
    bool speak(std::string_view text, const Voice& v, const SpeakOptions& o, int speaker, SpeechAudio& out, std::string& error,
               std::span<const float> style = {});
    // Symbols the last speak() could not map (the voice's phoneme_id_map lacks them).
    const std::vector<std::string>& missingSymbols() const { return missing_; }
    double lastRenderSeconds() const { return lastSeconds_; }   // wall time of the last speak()
    uint32_t plansMade() const;

private:
    PiperConfig cfg_;
    NeuralVoiceOptions opt_;
    std::unique_ptr<neural::NeuralSession> session_;
    std::shared_ptr<const neural::NeuralModel> model_;   // Kokoro: planned per piece length
    int64_t sessionLength_ = 0;                           // Kokoro: id count the session is planned for
    std::string durations_;
    bool hasSid_ = false;
    std::vector<std::string> missing_;
    double lastSeconds_ = 0;
    bool runIds(const std::vector<int64_t>& ids, float lengthScale, int speaker, std::vector<float>& pcm,
                std::vector<float>& widths, std::string& error);
    bool runKokoro(const std::vector<int64_t>& ids, std::span<const float> style, float speed, std::vector<float>& pcm,
                   std::vector<float>& widths, std::string& error);
};

} // namespace aiverse::audio::speech
