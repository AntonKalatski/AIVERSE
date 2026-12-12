#pragma once
// LivePatch: the SoundGenHost of an audio::AudioEngine (SoundGenPatch.h). Shared by the game client, Studio's native
// preview and tests so every host renders "generate" / "synth" the same way: the built-in deterministic providers
// only (engine/audio/gen/ProceduralSound.h), never a network model, never a file from the packet.
#include "SoundGenPatch.h"
#include "engine/audio/Audio.h"
#include "engine/audio/Synth.h"
#include "engine/audio/gen/ProceduralSound.h"

namespace aiverse::livepatch {

inline SoundGenHost makeSoundGenHost(audio::AudioEngine& engine) {
    SoundGenHost h;
    h.soundExists = [&engine](const std::string& n) { return engine.find(n) != audio::kNoSound; };
    h.renderSound = [&engine](const std::string& n, const Json& header, std::string& error) -> SoundClips {
        const audio::SoundDef* d = engine.sound(engine.find(n));
        if (!d) { error = "unknown sound"; return {}; }
        SoundClips out;
        if (header.has("synth")) {
            std::vector<audio::SynthLayer> layers;
            if (!audio::parseSynth(header["synth"], layers, error)) return {};
            auto clip = std::make_shared<audio::Clip>();
            clip->channels = 1;
            clip->sampleRate = audio::gen::kEffectSampleRate;
            clip->pcm = audio::renderSynth(layers, clip->sampleRate, 1);
            clip->rms = audio::measureRms(*clip);
            out.push_back(std::move(clip));
            return out;
        }
        const auto kind = d->bus == audio::Bus::Ambient || d->loop ? audio::gen::SoundKind::Ambient : audio::gen::SoundKind::Effect;
        const auto res = audio::gen::generateForBank(header["generate"], kind, n, error);
        if (!res.ok) return {};
        for (const auto& st : res.stems) out.push_back(st.clip);
        return out;
    };
    h.currentSound = [&engine](const std::string& n) -> SoundClips {
        const audio::SoundDef* d = engine.sound(engine.find(n));
        return d ? d->clips : SoundClips{};
    };
    h.replaceSound = [&engine](const std::string& n, SoundClips c) { return engine.replaceSoundClips(engine.find(n), std::move(c)); };
    h.preview = [&engine](const std::string& n) { engine.play(n); };
    h.musicExists = [&engine](const std::string& n) { return engine.hasMusic(n); };
    h.buildMusic = [&engine](const std::string& n, const Json& header, std::string& error) -> MusicPlaylist {
        // packets never name files: the reader refuses everything, so only "generate" can produce audio
        const audio::FileReader none = [](const std::string&, std::string&) { return false; };
        if (header.has("music")) return engine.buildMusic(n, header["music"], none, &error);
        Json def = Json::object();
        def.set("generate", header["generate"]);
        return engine.buildMusic(n, def, none, &error);
    };
    h.currentMusic = [&engine](const std::string& n) { return engine.musicPlaylist(n); };
    h.replaceMusic = [&engine](const std::string& n, MusicPlaylist p) { return engine.replaceMusic(n, std::move(p)); };
    return h;
}

} // namespace aiverse::livepatch
