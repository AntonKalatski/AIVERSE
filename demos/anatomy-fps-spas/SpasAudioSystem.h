#pragma once
// Self-contained procedural 3D audio bank built on AIVERSE's canonical AudioEngine (miniaudio/WASAPI).
// Synthesizes 44.1 kHz PCM clips in memory (zero missing external WAV files when launched standalone)
// for 5.56 Carbine, SPAS-12 buckshot/slug, Schism Plasma Slicer, M67 grenade, glass shatter, concrete
// fracture, mech hydraulic snap, spider chitin crunch, organic dismemberment/gibs, and footsteps.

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
            "shot_carbine":       {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.88, "pitch": [0.96, 1.05], "maxInstances": 8},
            "shot_buckshot":      {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.95, "pitch": [0.95, 1.05], "maxInstances": 6},
            "shot_slug":          {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.98, "pitch": [0.96, 1.04], "maxInstances": 6},
            "slicer_cut":         {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.82, "pitch": [0.95, 1.06], "maxInstances": 4},
            "slicer_rotate":      {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.48, "pitch": [0.96, 1.06], "maxInstances": 4},
            "pump_rack":          {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.65, "pitch": [0.96, 1.05], "maxInstances": 2},
            "reload_shell":       {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.60, "pitch": [0.94, 1.08], "maxInstances": 4},
            "mag_reload":         {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.72, "pitch": [0.96, 1.05], "maxInstances": 2},
            "pin_pull":           {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.62, "pitch": [0.95, 1.05], "maxInstances": 2},
            "dry_fire":           {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.55, "pitch": [0.95, 1.05], "maxInstances": 2},
            "flesh_hit":          {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.80, "pitch": [0.88, 1.14], "maxInstances": 8, "cooldown": 0.03},
            "armor_hit":          {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.85, "pitch": [0.90, 1.12], "maxInstances": 6, "cooldown": 0.03},
            "bone_crack":         {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.92, "pitch": [0.92, 1.10], "maxInstances": 4},
            "dismember":          {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.96, "pitch": [0.90, 1.10], "maxInstances": 6},
            "gib_splat":          {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 1.00, "pitch": [0.86, 1.12], "maxInstances": 6},
            "limb_thud":          {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.72, "pitch": [0.85, 1.18], "maxInstances": 8, "cooldown": 0.04},
            "ricochet":           {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.65, "pitch": [0.88, 1.16], "maxInstances": 8, "cooldown": 0.03},
            "glass_shatter":      {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.94, "pitch": [0.92, 1.10], "maxInstances": 6},
            "concrete_fracture":  {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.92, "pitch": [0.90, 1.10], "maxInstances": 6},
            "mech_hydraulic_snap":{"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.95, "pitch": [0.92, 1.08], "maxInstances": 6},
            "chitin_crack":       {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.88, "pitch": [0.88, 1.14], "maxInstances": 6},
            "blast_boom":         {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 1.00, "pitch": [0.94, 1.06], "maxInstances": 4},
            "footstep":           {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.34, "pitch": [0.90, 1.12], "maxInstances": 3}
          }
        })";

        std::string err;
        const Json bank = Json::parse(kBankJson);
        if (!engine_.loadBank(bank, {}, &err)) {
            return false;
        }

        // Replace placeholder synth clips with rich multi-layered 44.1 kHz PCM waveforms.
        installClip("shot_carbine",        synthCarbine(151u));
        installClip("shot_buckshot",       synthShotgun(false, 101u));
        installClip("shot_slug",           synthShotgun(true,  202u));
        installClip("slicer_cut",          synthSlicerCut(253u));
        installClip("slicer_rotate",       synthSlicerRotate(269u));
        installClip("pump_rack",           synthPumpRack(303u));
        installClip("reload_shell",        synthReloadShell(404u));
        installClip("mag_reload",          synthMagReload(457u));
        installClip("pin_pull",            synthPinPull(487u));
        installClip("dry_fire",            synthDryFire(505u));
        installClip("flesh_hit",           synthFleshHit(606u));
        installClip("armor_hit",           synthMetalImpact(707u, true));
        installClip("bone_crack",          synthBoneCrack(808u));
        installClip("dismember",           synthDismember(909u, false));
        installClip("gib_splat",           synthDismember(1010u, true));
        installClip("limb_thud",           synthLimbThud(1111u));
        installClip("ricochet",            synthMetalImpact(1212u, false));
        installClip("glass_shatter",       synthGlassShatter(1249u));
        installClip("concrete_fracture",   synthConcreteFracture(1277u));
        installClip("mech_hydraulic_snap", synthMechHydraulicSnap(1291u));
        installClip("chitin_crack",        synthChitinCrack(1301u));
        installClip("blast_boom",          synthExplosion(1313u));
        installClip("footstep",            synthFootstep(1414u));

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

    // Crisp supersonic 5.56mm NATO rifle crack + fast bolt snap (distinct from 12ga shotgun boom).
    static std::shared_ptr<audio::Clip> synthCarbine(uint32_t seed) {
        const float dur = 0.34f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        float lp = 0.0f;
        float hp = 0.0f;
        float phase = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float w = nextNoise(rng);
            lp += 0.32f * (w - lp);
            hp += 0.55f * (w - hp);
            const float bright = w - hp;
            const float crack = bright * std::exp(-t * 115.0f) * 1.15f;
            const float freq = 95.0f + 240.0f * std::exp(-t * 68.0f);
            phase += freq / float(kSampleRate);
            const float bark = std::sin(kTwoPi * phase) * std::exp(-t * 36.0f) * 0.65f;
            const float tail = lp * std::exp(-t * 14.5f) * 0.65f;
            const float bolt = (t > 0.014f && t < 0.048f)
                ? std::sin(kTwoPi * 3100.0f * t) * std::exp(-(t - 0.014f) * 130.0f) * 0.28f
                : 0.0f;
            buf[i] = crack + bark + tail + bolt;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthSlicerCut(uint32_t seed) {
        const float dur = 0.36f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        float phase1 = 0.0f;
        float phase2 = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float env = std::sin(std::min(1.0f, t / 0.03f) * 1.5707963f) * std::exp(-t * 9.5f);
            const float f1 = 420.0f + 1350.0f * std::exp(-t * 16.0f);
            const float f2 = 180.0f + 420.0f * std::exp(-t * 10.0f);
            phase1 += f1 / float(kSampleRate);
            phase2 += f2 / float(kSampleRate);
            const float arc = (std::sin(kTwoPi * phase1) * 0.55f + std::sin(kTwoPi * phase2) * 0.45f) * env;
            const float zap = nextNoise(rng) * std::exp(-t * 28.0f) * 0.55f;
            buf[i] = arc + zap;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthSlicerRotate(uint32_t seed) {
        const float dur = 0.075f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float tone = std::sin(kTwoPi * (1450.0f + 900.0f * t * 10.0f) * t) * std::exp(-t * 62.0f) * 0.52f;
            const float click = nextNoise(rng) * std::exp(-t * 150.0f) * 0.25f;
            buf[i] = tone + click;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthMagReload(uint32_t seed) {
        const float dur = 0.34f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float w = nextNoise(rng);
            const float seat = (t < 0.12f)
                ? std::exp(-t * 48.0f) * (std::sin(kTwoPi * 760.0f * t) * 0.50f + w * 0.35f)
                : 0.0f;
            const float boltSlap = (t >= 0.16f)
                ? std::exp(-(t - 0.16f) * 52.0f) * (std::sin(kTwoPi * 1950.0f * t) * 0.48f + w * 0.45f)
                : 0.0f;
            buf[i] = seat + boltSlap;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthPinPull(uint32_t seed) {
        const float dur = 0.16f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float ring = std::sin(kTwoPi * 4250.0f * t) * std::exp(-t * 34.0f) * 0.38f +
                               std::sin(kTwoPi * 6120.0f * t) * std::exp(-t * 42.0f) * 0.26f;
            const float scrape = nextNoise(rng) * std::exp(-t * 70.0f) * 0.32f;
            buf[i] = ring + scrape;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthGlassShatter(uint32_t seed) {
        const float dur = 0.62f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        static constexpr float kModes[7] = {2420.0f, 3190.0f, 4110.0f, 5280.0f, 6430.0f, 7610.0f, 8920.0f};
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float w = nextNoise(rng);
            float chime = 0.0f;
            for (int m = 0; m < 7; ++m) {
                const float delay = float(m) * 0.018f;
                if (t >= delay) {
                    const float lt = t - delay;
                    chime += std::sin(kTwoPi * kModes[m] * lt) * std::exp(-lt * (12.0f + float(m) * 2.2f)) * 0.24f;
                }
            }
            const float burst = w * std::exp(-t * 48.0f) * 0.72f;
            const float tinkle = (t > 0.08f) ? (w * std::sin(kTwoPi * 5800.0f * t) * std::exp(-(t - 0.08f) * 8.0f) * 0.22f) : 0.0f;
            buf[i] = burst + chime + tinkle;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthConcreteFracture(uint32_t seed) {
        const float dur = 0.55f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        float lp1 = 0.0f;
        float lp2 = 0.0f;
        float phase = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float w = nextNoise(rng);
            lp1 += 0.18f * (w - lp1);
            lp2 += 0.04f * (w - lp2);
            const float freq = 42.0f + 120.0f * std::exp(-t * 26.0f);
            phase += freq / float(kSampleRate);
            const float thump = std::sin(kTwoPi * phase) * std::exp(-t * 14.0f) * 0.85f;
            const float crunch = (lp1 - lp2) * std::exp(-t * 9.5f) * 1.15f;
            const float rubble = lp2 * std::exp(-t * 5.0f) * 0.75f;
            buf[i] = thump + crunch + rubble;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthMechHydraulicSnap(uint32_t seed) {
        const float dur = 0.48f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        float hp = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float w = nextNoise(rng);
            hp += 0.25f * (w - hp);
            const float clang = std::sin(kTwoPi * 460.0f * t) * std::exp(-t * 14.0f) * 0.65f +
                                std::sin(kTwoPi * 1190.0f * t) * std::exp(-t * 22.0f) * 0.42f;
            const float hiss = (w - hp) * std::exp(-t * 7.5f) * 0.65f;
            buf[i] = clang + hiss;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthChitinCrack(uint32_t seed) {
        const float dur = 0.24f;
        const std::size_t n = static_cast<std::size_t>(dur * float(kSampleRate));
        std::vector<float> buf(n, 0.0f);
        uint32_t rng = seed;
        float lp = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = float(i) / float(kSampleRate);
            const float w = nextNoise(rng);
            lp += 0.28f * (w - lp);
            const float snap = std::exp(-t * 75.0f) * (std::sin(kTwoPi * 1550.0f * t) * 0.55f + (w - lp) * 1.05f);
            const float pop = (t > 0.028f)
                ? std::exp(-(t - 0.028f) * 42.0f) * (std::sin(kTwoPi * 880.0f * t) * 0.42f + lp * 0.70f)
                : 0.0f;
            buf[i] = snap + pop;
        }
        return finalizeClip(buf);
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

            const float crackEnv = std::exp(-t * (isSlug ? 75.0f : 58.0f));
            const float f0 = isSlug ? 165.0f : 135.0f;
            const float f1 = 34.0f;
            const float freq = f1 + (f0 - f1) * std::exp(-t * 28.0f);
            phase += freq / float(kSampleRate);
            const float punch = std::sin(kTwoPi * phase) * std::exp(-t * 14.0f) * 0.95f;

            lp1 += 0.24f * (white - lp1);
            lp2 += 0.065f * (white - lp2);
            const float roar = lp1 * std::exp(-t * 9.5f) * 1.15f;
            const float tail = lp2 * std::exp(-t * 4.4f) * 0.45f;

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
