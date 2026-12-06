#pragma once
// Self-contained procedural 3D audio bank built on AIVERSE's canonical AudioEngine (miniaudio/WASAPI).
// Synthesizes 44.1 kHz PCM clips in memory (zero missing external WAV files when launched standalone)
// for SPAS-12 buckshot/slug blasts, pump rack, shell reload, flesh/armor impacts, bone fracture,
// limb dismemberment/gibbing, 3D severed-limb ground thuds, grenade explosions, and footsteps.

#include "engine/audio/Audio.h"
#include "engine/data/Json.h"
#include "engine/render/Math3D.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

class SpasAudioSystem final {
public:
    bool init(bool headlessSmoke) {
        audio::AudioConfig cfg;
        cfg.openDevice = !headlessSmoke;
        cfg.maxVoices = 32;
        cfg.reverb = true;
        engine_.init(cfg);

        // Register sound entries with spatial/reverb metadata via canonical AudioEngine::loadBank.
        static const char* kBankJson = R"({
          "spatial": {
            "minDistance": 2.5,
            "maxDistance": 42.0,
            "rolloff": 1.0,
            "reverb": {
              "size": 0.45,
              "damping": 0.52,
              "wet": 0.24,
              "near": 0.06,
              "far": 0.48
            }
          },
          "sounds": {
            "shot_buckshot": {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.95, "pitch": [0.95, 1.05], "maxInstances": 6},
            "shot_slug":     {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.98, "pitch": [0.96, 1.04], "maxInstances": 6},
            "pump_rack":     {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.65, "pitch": [0.96, 1.05], "maxInstances": 2},
            "reload_shell":  {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.60, "pitch": [0.94, 1.08], "maxInstances": 4},
            "dry_fire":      {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.55, "pitch": [0.95, 1.05], "maxInstances": 2},
            "flesh_hit":     {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.80, "pitch": [0.88, 1.14], "maxInstances": 8, "cooldown": 0.03},
            "armor_hit":     {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.85, "pitch": [0.90, 1.12], "maxInstances": 6, "cooldown": 0.03},
            "bone_crack":    {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.92, "pitch": [0.92, 1.10], "maxInstances": 4},
            "dismember":     {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.96, "pitch": [0.90, 1.10], "maxInstances": 6},
            "gib_splat":     {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 1.00, "pitch": [0.86, 1.12], "maxInstances": 6},
            "limb_thud":     {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.72, "pitch": [0.85, 1.18], "maxInstances": 8, "cooldown": 0.04},
            "ricochet":      {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.65, "pitch": [0.88, 1.16], "maxInstances": 8, "cooldown": 0.03},
            "blast_boom":    {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 1.00, "pitch": [0.94, 1.06], "maxInstances": 4},
            "footstep":      {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.34, "pitch": [0.90, 1.12], "maxInstances": 3}
          }
        })";

        std::string err;
        const Json bank = Json::parse(kBankJson);
        if (!engine_.loadBank(bank, {}, &err)) {
            return false;
        }

        // Replace placeholder synth clips with rich multi-layered 44.1 kHz PCM waveforms.
        installClip("shot_buckshot", synthShotgun(false, 101u));
        installClip("shot_slug",     synthShotgun(true,  202u));
        installClip("pump_rack",     synthPumpRack(303u));
        installClip("reload_shell",  synthReloadShell(404u));
        installClip("dry_fire",      synthDryFire(505u));
        installClip("flesh_hit",     synthFleshHit(606u));
        installClip("armor_hit",     synthMetalImpact(707u, true));
        installClip("bone_crack",    synthBoneCrack(808u));
        installClip("dismember",     synthDismember(909u, false));
        installClip("gib_splat",     synthDismember(1010u, true));
        installClip("limb_thud",     synthLimbThud(1111u));
        installClip("ricochet",      synthMetalImpact(1212u, false));
        installClip("blast_boom",    synthExplosion(1313u));
        installClip("footstep",      synthFootstep(1414u));

        engine_.setMasterVolume(masterVolume_);
        ready_ = true;
        return true;
    }

    void shutdown() {
        engine_.shutdown();
        ready_ = false;
    }

    void update(double dt,
                const render::float3& listenerPos,
                const render::float3& listenerForward,
                const render::float3& listenerUp) {
        if (!ready_) {
            return;
        }
        audio::ListenerPose pose;
        pose.pos[0] = listenerPos.x;
        pose.pos[1] = listenerPos.y;
        pose.pos[2] = listenerPos.z;
        pose.forward[0] = listenerForward.x;
        pose.forward[1] = listenerForward.y;
        pose.forward[2] = listenerForward.z;
        pose.up[0] = listenerUp.x;
        pose.up[1] = listenerUp.y;
        pose.up[2] = listenerUp.z;
        engine_.setListener(pose);
        engine_.update(dt);
    }

    void play2D(std::string_view name, float volume = 1.0f, float pitch = 1.0f) {
        if (!ready_) return;
        audio::PlayParams p;
        p.volume = volume;
        p.pitch = pitch;
        p.positional = false;
        (void)engine_.play(name, p);
    }

    void play3D(std::string_view name, const render::float3& pos, float volume = 1.0f, float pitch = 1.0f) {
        if (!ready_) return;
        audio::PlayParams p;
        p.volume = volume;
        p.pitch = pitch;
        p.positional = true;
        p.x = pos.x;
        p.y = pos.y;
        p.z = pos.z;
        (void)engine_.play(name, p);
    }

    void setMasterVolume(float v) {
        masterVolume_ = std::clamp(v, 0.0f, 1.0f);
        engine_.setMasterVolume(masterVolume_);
    }

    float masterVolume() const noexcept { return masterVolume_; }

    void setMuted(bool m) {
        muted_ = m;
        engine_.setMuted(m);
    }

    bool muted() const noexcept { return muted_; }
    bool deviceOpen() const noexcept { return engine_.deviceOpen(); }

private:
    static constexpr int kSampleRate = 44100;
    static constexpr float kTwoPi = 6.28318530718f;

    static float nextNoise(uint32_t& rng) noexcept {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return static_cast<float>(rng & 0xFFFFu) / 32767.5f - 1.0f;
    }

    static std::shared_ptr<audio::Clip> finalizeClip(const std::vector<float>& buf) {
        auto clip = std::make_shared<audio::Clip>();
        clip->channels = 1;
        clip->sampleRate = kSampleRate;
        clip->pcm.resize(buf.size());
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float softClip = std::tanh(buf[i]);
            clip->pcm[i] = static_cast<int16_t>(std::clamp(softClip, -1.0f, 1.0f) * 32000.0f);
        }
        clip->rms = audio::measureRms(*clip);
        return clip;
    }

    void installClip(std::string_view name, std::shared_ptr<audio::Clip> clip) {
        const audio::SoundId id = engine_.find(name);
        if (id != audio::kNoSound && clip) {
            (void)engine_.replaceSoundClips(id, {std::move(clip)});
        }
    }

    static std::shared_ptr<audio::Clip> synthShotgun(bool isSlug, uint32_t seed) {
        const float dur = isSlug ? 0.56f : 0.62f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        float lp1 = 0.0f;
        float lp2 = 0.0f;
        float phase = 0.0f;

        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float white = nextNoise(rng);

            // Fast muzzle crack (0..22ms)
            const float crackEnv = std::exp(-t * (isSlug ? 75.0f : 58.0f));
            // Heavy chest-thumping 12-gauge sub-bass drop
            const float f0 = isSlug ? 165.0f : 135.0f;
            const float f1 = 34.0f;
            const float freq = f1 + (f0 - f1) * std::exp(-t * 28.0f);
            phase += freq / float(kSampleRate);
            const float punch = std::sin(kTwoPi * phase) * std::exp(-t * 14.0f) * 0.95f;

            // Powder roar + yard slapback echo tail
            lp1 += 0.24f * (white - lp1);
            lp2 += 0.065f * (white - lp2);
            const float roar = lp1 * std::exp(-t * 9.5f) * 1.15f;
            const float tail = lp2 * std::exp(-t * 4.4f) * 0.45f;

            // Subtle crisp mechanical bolt snap
            const float bolt = (t > 0.004f && t < 0.025f)
                ? std::sin(kTwoPi * 2400.0f * t) * std::exp(-(t - 0.004f) * 160.0f) * 0.18f
                : 0.0f;

            buf[i] = (white * crackEnv * 0.85f) + punch + roar + tail + bolt;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthPumpRack(uint32_t seed) {
        const float dur = 0.28f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        float hp = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float w = nextNoise(rng);
            hp += 0.35f * (w - hp);
            const float bright = w - hp;
            // Two distinct metallic slide clicks: "chk" at 0.01s, "chak" at 0.14s
            const float c1 = (t >= 0.005f && t < 0.095f)
                ? std::exp(-(t - 0.005f) * 42.0f) * (bright * 0.55f + std::sin(kTwoPi * 1650.0f * t) * 0.22f)
                : 0.0f;
            const float c2 = (t >= 0.135f && t < 0.255f)
                ? std::exp(-(t - 0.135f) * 38.0f) * (bright * 0.65f + std::sin(kTwoPi * 2150.0f * t) * 0.26f)
                : 0.0f;
            buf[i] = c1 + c2;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthReloadShell(uint32_t seed) {
        const float dur = 0.14f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        float lp = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float w = nextNoise(rng);
            lp += 0.22f * (w - lp);
            const float click = std::exp(-t * 48.0f) * (std::sin(kTwoPi * 1180.0f * t) * 0.35f + (w - lp) * 0.4f);
            const float latch = (t > 0.055f)
                ? std::exp(-(t - 0.055f) * 60.0f) * std::sin(kTwoPi * 2450.0f * t) * 0.35f
                : 0.0f;
            buf[i] = click + latch;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthDryFire(uint32_t seed) {
        const float dur = 0.06f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            buf[i] = std::exp(-t * 140.0f) *
                     (std::sin(kTwoPi * 2900.0f * t) * 0.45f + nextNoise(rng) * 0.35f);
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthFleshHit(uint32_t seed) {
        const float dur = 0.18f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        float lp = 0.0f;
        float phase = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float w = nextNoise(rng);
            lp += 0.12f * (w - lp);
            const float f = 65.0f + 140.0f * std::exp(-t * 42.0f);
            phase += f / float(kSampleRate);
            const float thump = std::sin(kTwoPi * phase) * std::exp(-t * 28.0f) * 0.72f;
            const float wet = lp * std::exp(-t * 22.0f) * 0.85f;
            buf[i] = thump + wet;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthMetalImpact(uint32_t seed, bool armor) {
        const float dur = armor ? 0.22f : 0.28f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        float phase = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float w = nextNoise(rng);
            const float f1 = armor ? 1280.0f : (2400.0f - 1100.0f * std::min(1.0f, t * 4.0f));
            phase += f1 / float(kSampleRate);
            const float ping = std::sin(kTwoPi * phase) * std::exp(-t * 16.0f) * 0.45f;
            const float ring = std::sin(kTwoPi * (f1 * 1.47f) * t) * std::exp(-t * 22.0f) * 0.28f;
            const float snap = w * std::exp(-t * 90.0f) * 0.45f;
            buf[i] = ping + ring + snap;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthBoneCrack(uint32_t seed) {
        const float dur = 0.20f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        float lp = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float w = nextNoise(rng);
            lp += 0.30f * (w - lp);
            const float bp = lp - 0.5f * w;
            // Sharp crisp double-snap of breaking bone
            const float snap1 = std::exp(-t * 68.0f) * (bp * 1.35f + std::sin(kTwoPi * 920.0f * t) * 0.3f);
            const float snap2 = (t > 0.032f)
                ? std::exp(-(t - 0.032f) * 55.0f) * (bp * 1.15f + std::sin(kTwoPi * 710.0f * t) * 0.25f)
                : 0.0f;
            buf[i] = snap1 + snap2;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthDismember(uint32_t seed, bool isGib) {
        const float dur = isGib ? 0.44f : 0.36f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        float lp = 0.0f;
        float lpSlow = 0.0f;
        float phase = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float w = nextNoise(rng);
            lp += 0.22f * (w - lp);
            lpSlow += 0.055f * (w - lpSlow);

            const float f = 55.0f + (isGib ? 175.0f : 120.0f) * std::exp(-t * 24.0f);
            phase += f / float(kSampleRate);
            const float burst = std::sin(kTwoPi * phase) * std::exp(-t * 14.0f) * (isGib ? 1.1f : 0.8f);
            const float tear = (lp - lpSlow) * std::exp(-t * 11.0f) * (1.0f + 0.5f * std::sin(kTwoPi * 42.0f * t));
            const float wetSpray = lpSlow * std::exp(-t * 7.0f) * (isGib ? 1.2f : 0.9f);
            buf[i] = burst + tear * 0.9f + wetSpray;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthLimbThud(uint32_t seed) {
        const float dur = 0.22f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        float lp = 0.0f;
        float phase = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float w = nextNoise(rng);
            lp += 0.09f * (w - lp);
            const float f = 48.0f + 95.0f * std::exp(-t * 34.0f);
            phase += f / float(kSampleRate);
            buf[i] = std::sin(kTwoPi * phase) * std::exp(-t * 20.0f) * 0.85f +
                     lp * std::exp(-t * 24.0f) * 0.55f;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthExplosion(uint32_t seed) {
        const float dur = 1.25f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        float lp1 = 0.0f;
        float lp2 = 0.0f;
        float phase = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float w = nextNoise(rng);
            lp1 += 0.14f * (w - lp1);
            lp2 += 0.035f * (w - lp2);
            const float freq = 28.0f + 95.0f * std::exp(-t * 10.0f);
            phase += freq / float(kSampleRate);
            const float boom = std::sin(kTwoPi * phase) * std::exp(-t * 4.5f) * 1.15f;
            const float blast = lp1 * std::exp(-t * 5.2f) * 1.10f;
            const float rumble = lp2 * std::exp(-t * 2.2f) * 0.90f;
            buf[i] = boom + blast + rumble;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthFootstep(uint32_t seed) {
        const float dur = 0.09f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        float lp = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float w = nextNoise(rng);
            lp += 0.10f * (w - lp);
            buf[i] = lp * std::exp(-t * 36.0f) * 0.95f +
                     std::sin(kTwoPi * 72.0f * t) * std::exp(-t * 45.0f) * 0.35f;
        }
        return finalizeClip(buf);
    }

    audio::AudioEngine engine_;
    bool ready_ = false;
    float masterVolume_ = 0.85f;
    bool muted_ = false;
};

} // namespace aiverse::demo::anatomy_fps
