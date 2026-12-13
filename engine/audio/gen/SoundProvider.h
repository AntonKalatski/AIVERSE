#pragma once
// Sound generation: the extension point between a text description and the audio that matches it.
//
// A SoundProvider receives a SoundRequest (kind, description, duration, seed, musical hints) and returns clips:
// one or more variations for an effect / ambience, or synchronized stems for music (each stem carries the
// adaptive-music intensity at which it fades in, so the result plugs straight into audio.json "layers").
//
// Built-in providers (ProceduralSound.h) work offline on every platform and are deterministic:
//   "sfx.procedural"    effects and ambience from words (layered synth, SoundDescribe.h)
//   "music.procedural"  music from words (scale, chords, melody, bass, drums; MusicCompose.h)
// Learned text-to-audio models plug in as further providers (native, out-of-process or remote) without changes to
// the bank format, the editor or MARKUP; the editor's process provider (apps/editor/core/SoundGenOps.cpp) runs a
// configured command per request. Runtime banks only ever use deterministic providers: a model's output is baked
// into files by the editor first.
//
// Threading: generate() runs synchronously on the caller's thread; editors call it from a background job and use
// SoundProgress for progress and cancellation.
#include "../Audio.h"
#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace aiverse::audio::gen {

enum class SoundKind : uint8_t { Effect, Ambient, Music };
const char* soundKindName(SoundKind k);
bool soundKindFromName(std::string_view name, SoundKind& out);

struct SoundProviderCaps {
    bool effects = false, ambient = false, music = false;
    bool deterministic = false;   // same request + seed -> same samples on one machine
    bool remote = false;          // out of process / over the network (editor shows it as such)
    bool runtime = false;         // allowed in shipped banks ("generate" in audio.json)
};

struct SoundProviderInfo {
    std::string id, name, version;
    SoundProviderCaps caps;
};

struct SoundRequest {
    SoundKind kind = SoundKind::Effect;
    std::string text;             // the description, any of the supported languages
    uint32_t seed = 0;
    float duration = 0;           // seconds; 0 = the provider's choice (music: from bars)
    int variations = 1;           // effects: distinct takes (played at random by the bank)
    int sampleRate = 0;           // 0 = provider default (effects 44100, music 32000)
    // music hints; 0 / empty = from the text or the provider's choice
    float bpm = 0;
    int bars = 0;
    int beatsPerBar = 0;
    std::string key;              // "C", "F#", "Eb"
    std::string scale;            // "major", "minor", "dorian", ...
};

struct SoundStem {
    std::string name;             // "pad", "bass", "melody", "drums", ... or "take"
    float intensity = 0;          // adaptive music: fades in as the music intensity passes this
    std::shared_ptr<const Clip> clip;
};

struct SoundResult {
    bool ok = false, cancelled = false;
    std::string error;
    std::string provider;
    std::vector<SoundStem> stems;   // effect: one per variation; music: synchronized stems of equal length
    float bpm = 0;                  // music: beat grid (transitions, synced stingers)
    int beatsPerBar = 4;
    float loopSeconds = 0;          // music: the stems loop seamlessly over this length
    std::vector<std::string> matched;   // description words the provider understood
    std::vector<std::string> ignored;   // words it did not use
    std::string summary;            // one line, e.g. "D minor, 96 bpm, 8 bars: pad, bass, melody, drums"
};

class SoundProgress {
public:
    void cancel() { cancel_.store(true, std::memory_order_relaxed); }
    bool cancelled() const { return cancel_.load(std::memory_order_relaxed); }
    void set(float f) { fraction_.store(std::clamp(f, 0.f, 1.f), std::memory_order_relaxed); }
    float fraction() const { return fraction_.load(std::memory_order_relaxed); }
private:
    std::atomic<bool> cancel_{false};
    std::atomic<float> fraction_{0.f};
};

class SoundProvider {
public:
    virtual ~SoundProvider() = default;
    virtual SoundProviderInfo info() const = 0;
    virtual SoundResult generate(const SoundRequest& request, SoundProgress* progress = nullptr) const = 0;
};

// Providers by id. Thread-safe. Built-ins come from registerBuiltinSoundProviders() (ProceduralSound.h).
class SoundProviderRegistry {
public:
    bool add(std::shared_ptr<const SoundProvider> p) {
        if (!p) return false;
        const std::string id = p->info().id;
        if (id.empty()) return false;
        std::lock_guard lock(mutex_);
        return providers_.emplace(id, std::move(p)).second;
    }
    bool remove(const std::string& id) {
        std::lock_guard lock(mutex_);
        return providers_.erase(id) > 0;
    }
    std::shared_ptr<const SoundProvider> find(const std::string& id) const {
        std::lock_guard lock(mutex_);
        auto it = providers_.find(id);
        return it == providers_.end() ? nullptr : it->second;
    }
    std::vector<SoundProviderInfo> list() const {
        std::lock_guard lock(mutex_);
        std::vector<SoundProviderInfo> out;
        for (const auto& [id, p] : providers_) out.push_back(p->info());
        return out;
    }
    static SoundProviderRegistry& global() { static SoundProviderRegistry r; return r; }
private:
    mutable std::mutex mutex_;
    std::map<std::string, std::shared_ptr<const SoundProvider>> providers_;
};

// Runs `providerId` from `registry` (empty id: the built-in procedural provider for the request's kind).
SoundResult generateSound(const SoundRequest& request, const std::string& providerId = {},
                          SoundProgress* progress = nullptr, SoundProviderRegistry* registry = nullptr);

} // namespace aiverse::audio::gen
