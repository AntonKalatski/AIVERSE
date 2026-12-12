// Sound generation: the built-in deterministic providers and the audio.json "generate" key.
//
//   "sounds": { "boom": { "generate": "heavy distant explosion" },
//               "coin": { "generate": { "text": "retro coin pickup", "variations": 3, "seed": 7 } } }
//   "music":  { "battle": { "generate": { "text": "tense battle, 140 bpm, minor", "bars": 8 } } }
//
// A generated sound is an ordinary SoundDef with clips (variations are played at random); generated music is an
// adaptive "layers" playlist (pad, bass, melody, drums) with its bpm grid and seamless loop, so intensity, beat /
// bar transitions and synced stingers work unchanged. Runtime banks accept only providers with caps.runtime
// (the procedural ones); a model provider's output is baked into files by the editor (audio_generate_* operations).
#pragma once
#include "SoundProvider.h"
#include "MusicCompose.h"
#include "SoundDescribe.h"
#include <functional>
#include <memory>
#include <string>

namespace aiverse {
class Json;
}

namespace aiverse::audio::gen {

inline constexpr int kEffectSampleRate = 44100;
inline constexpr int kMusicSampleRate = 32000;
inline constexpr int kMaxVariations = 8;

class ProceduralEffectProvider final : public SoundProvider {
public:
    SoundProviderInfo info() const override;
    SoundResult generate(const SoundRequest& request, SoundProgress* progress = nullptr) const override;
};

// Renders music stems with the CPU reference; `render` may be replaced (e.g. by the GPU twin in an editor) as long
// as it returns renderScore's result for the score.
class ProceduralMusicProvider final : public SoundProvider {
public:
    using Renderer = std::function<std::vector<float>(const Score&)>;
    explicit ProceduralMusicProvider(Renderer render = {}) : render_(std::move(render)) {}
    SoundProviderInfo info() const override;
    SoundResult generate(const SoundRequest& request, SoundProgress* progress = nullptr) const override;
private:
    Renderer render_;
};

// Adds "sfx.procedural" and "music.procedural" to `registry` (default: the global one). Idempotent.
void registerBuiltinSoundProviders(SoundProviderRegistry* registry = nullptr);

// "generate" value -> request. A string is the text; an object may carry text, seed, variations, duration, bpm,
// bars, beatsPerBar, key, scale, sampleRate, provider. False with a reason for a malformed value.
bool soundRequestFromJson(const Json& spec, SoundKind kind, SoundRequest& out, std::string& provider, std::string& error);

// The request as a "generate" object (what editors write back to audio.json).
Json soundRequestToJson(const SoundRequest& r, const std::string& provider = {});

// Bank helpers: run the runtime provider for a "generate" value. `seed` defaults to the hash of `name` when the
// value has none, so a description gives the same sound in every build.
SoundResult generateForBank(const Json& spec, SoundKind kind, const std::string& name, std::string& error);

} // namespace aiverse::audio::gen
