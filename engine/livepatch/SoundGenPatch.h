#pragma once
// LivePatch: generated sound and music edits on pause (Kind::Sound), the MARKUP way to change how a game sounds
// without a rebuild. The agent (or a person in Studio) sends a description or synth parameters; the device renders
// them with the built-in deterministic providers (engine/audio/gen) and publishes through the existing owners:
//
//   target sound-gen:NAME   header {"generate": "heavier explosion" | {...}}  or  {"synth": [layers]}
//                           -> audio::AudioEngine::replaceSoundClips (voices already playing keep their clip)
//   target music-gen:NAME   header {"generate": {"text": "calmer, 80 bpm", ...}}  or any audio.json music value
//                           -> audio::AudioEngine::replaceMusic (the playing playlist crossfades to the new one)
//
// Optional "preview": true plays the sound once right after publishing (the frozen MARKUP frame stays frozen; audio
// keeps running), so the person hears the edit while paused. Packets carry JSON only (LPSGEN1 framing, no body):
// no paths, URLs, files or native code. Rollback restores the previous clips / playlist through the same owner. The
// accepted value reaches the project's audio.json through the carry-over record (livepatch_record_project_patch);
// the packer tools/agent_bridge/pack_sound_gen.py writes both.
#include "AssetPatch.h"
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace aiverse::audio { struct Playlist; }

namespace aiverse::livepatch {

inline constexpr std::string_view SoundGenPacketMagic = "LPSGEN1\n";

enum class SoundGenTarget : std::uint8_t { Sound, Music };
struct SoundGenAddress {
    SoundGenTarget kind = SoundGenTarget::Sound;
    std::string name;
};
inline std::optional<SoundGenAddress> parseSoundGenAddress(std::string_view s) {
    SoundGenAddress a;
    std::string_view rest;
    if (s.starts_with("sound-gen:")) { a.kind = SoundGenTarget::Sound; rest = s.substr(10); }
    else if (s.starts_with("music-gen:")) { a.kind = SoundGenTarget::Music; rest = s.substr(10); }
    else return {};
    if (rest.empty() || rest.size() > 128) return {};
    a.name = std::string(rest);
    return a;
}

// The JSON header of an LPSGEN1 packet; it must have exactly one of "generate" / "synth" for sounds, and for music
// "generate" or a whole audio.json music value under "music". Body must be empty.
inline std::optional<Json> parseSoundGenPacket(std::span<const std::uint8_t> bytes) {
    auto p = parseFramedPacket(bytes, SoundGenPacketMagic, 0);
    if (!p || !p->body.empty()) return {};
    const Json& h = p->header;
    int sources = (h.has("generate") ? 1 : 0) + (h.has("synth") ? 1 : 0) + (h.has("music") ? 1 : 0);
    if (sources != 1) return {};
    for (const auto& [k, unused] : h.members())
        if (k != "generate" && k != "synth" && k != "music" && k != "preview") return {};
    return p->header;
}

using MusicPlaylist = std::shared_ptr<const audio::Playlist>;
struct SoundGenHost {
    std::function<bool(const std::string& name)> soundExists;
    // Render the header ("generate" / "synth") into clips for sound NAME; empty + error on refusal.
    std::function<SoundClips(const std::string& name, const Json& header, std::string& error)> renderSound;
    std::function<SoundClips(const std::string& name)> currentSound;
    std::function<bool(const std::string& name, SoundClips clips)> replaceSound;
    std::function<void(const std::string& name)> preview;   // optional: play once
    std::function<bool(const std::string& name)> musicExists;
    // Build a playlist from the header ("generate" -> {"generate": ...}; "music" -> that value).
    std::function<MusicPlaylist(const std::string& name, const Json& header, std::string& error)> buildMusic;
    std::function<MusicPlaylist(const std::string& name)> currentMusic;
    std::function<bool(const std::string& name, MusicPlaylist playlist)> replaceMusic;
};

class PreparedSoundGenPatch final : public PreparedPatch {
public:
    PreparedSoundGenPatch(SoundGenHost host, std::string name, SoundClips clips, bool preview)
        : host_(std::move(host)), name_(std::move(name)), clips_(std::move(clips)), preview_(preview) {}
    Mutation publish() noexcept override {
        try {
            if (published_ || !host_.soundExists(name_)) return Mutation::Unchanged;
            previous_ = host_.currentSound(name_);
            if (previous_.empty() || !host_.replaceSound(name_, clips_)) return Mutation::Unchanged;
            published_ = true;
            if (preview_ && host_.preview) host_.preview(name_);
            return Mutation::Done;
        } catch (...) {
            return Mutation::Indeterminate;
        }
    }
    Mutation rollback() noexcept override {
        try {
            if (!published_ || host_.currentSound(name_) != clips_) return Mutation::Unchanged;   // bank reloaded meanwhile
            if (!host_.replaceSound(name_, previous_)) return Mutation::Indeterminate;
            published_ = false;
            return Mutation::Done;
        } catch (...) {
            return Mutation::Indeterminate;
        }
    }
private:
    SoundGenHost host_;
    std::string name_;
    SoundClips clips_, previous_;
    bool preview_ = false, published_ = false;
};

class PreparedMusicGenPatch final : public PreparedPatch {
public:
    PreparedMusicGenPatch(SoundGenHost host, std::string name, MusicPlaylist playlist)
        : host_(std::move(host)), name_(std::move(name)), playlist_(std::move(playlist)) {}
    Mutation publish() noexcept override {
        try {
            if (published_ || !host_.musicExists(name_)) return Mutation::Unchanged;
            previous_ = host_.currentMusic(name_);
            if (!previous_ || !host_.replaceMusic(name_, playlist_)) return Mutation::Unchanged;
            published_ = true;
            return Mutation::Done;
        } catch (...) {
            return Mutation::Indeterminate;
        }
    }
    Mutation rollback() noexcept override {
        try {
            if (!published_ || host_.currentMusic(name_) != playlist_) return Mutation::Unchanged;
            if (!host_.replaceMusic(name_, previous_)) return Mutation::Indeterminate;
            published_ = false;
            return Mutation::Done;
        } catch (...) {
            return Mutation::Indeterminate;
        }
    }
private:
    SoundGenHost host_;
    std::string name_;
    MusicPlaylist playlist_, previous_;
    bool published_ = false;
};

class SoundGenAdapter final : public Adapter {
public:
    explicit SoundGenAdapter(SoundGenHost host) : host_(std::move(host)) {}
    bool supports(Kind k, std::string_view target) const noexcept override {
        try { return k == Kind::Sound && parseSoundGenAddress(target).has_value(); } catch (...) { return false; }
    }
    // Rendering happens here (prepare), off the publish path: publish only swaps shared pointers.
    std::unique_ptr<PreparedPatch> prepare(const Envelope& e, std::span<const std::uint8_t> payload) override {
        const auto addr = parseSoundGenAddress(e.target);
        const auto header = parseSoundGenPacket(payload);
        if (!addr || !header) return nullptr;
        std::string why;
        if (addr->kind == SoundGenTarget::Sound) {
            if (header->has("music") || !host_.soundExists || !host_.renderSound || !host_.currentSound || !host_.replaceSound ||
                !host_.soundExists(addr->name))
                return nullptr;
            SoundClips clips = host_.renderSound(addr->name, *header, why);
            if (clips.empty()) return nullptr;
            return std::make_unique<PreparedSoundGenPatch>(host_, addr->name, std::move(clips), (*header)["preview"].boolean(false));
        }
        if (header->has("synth") || !host_.musicExists || !host_.buildMusic || !host_.currentMusic || !host_.replaceMusic ||
            !host_.musicExists(addr->name))
            return nullptr;
        MusicPlaylist pl = host_.buildMusic(addr->name, *header, why);
        if (!pl) return nullptr;
        return std::make_unique<PreparedMusicGenPatch>(host_, addr->name, std::move(pl));
    }
private:
    SoundGenHost host_;
};

} // namespace aiverse::livepatch
