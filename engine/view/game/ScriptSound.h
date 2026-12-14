// Lua `sound` table for presentation scripts (view scripts and the client's UI Lua): voice handles with
// gain / pan / pitch every frame, pause, seek and state, named music with crossfades and a script music
// level, the player's sound settings. Presentation only: nothing here reaches the simulation.
// The host implements ScriptSound over its audio engine (engine/audio/AudioScriptSound.h); without
// one (headless, tests) the table exists and every call is a harmless no-op. docs/scripting.md § Sound.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct lua_State;

namespace aiverse::game {

struct ScriptSoundPlay {
    float gain = 1, pan = 0, pitch = 1, at = 0;   // at: seconds into the clip
    int variant = -1;                             // 0-based; -1 random
    int loop = -1;                                // -1 = the sound's own setting
    bool positional = false;
    float x = 0, y = 0, z = 0;
};

// sound.say: a speech line (VOCE, engine/audio/SpeechPlayer.h) in a named voice from audio.json "speech".
struct ScriptSpeech {
    std::string voice;      // "" = the default voice
    uint32_t seed = 0;      // per-character variation (e.g. the entity id)
    ScriptSoundPlay play;   // gain, pan, pitch, position
    uint64_t speaker = 0;   // a speaking character: one line at a time, the rest queued (0 = plays at once)
    std::string label;      // name in subtitles
    int priority = 0;       // goes before queued lines of lower priority
    bool interrupt = false; // cuts the speaker's current line and queue
};
// sound.captions: one playing speaker line.
struct ScriptCaption {
    uint64_t speaker = 0;
    uint32_t voice = 0;
    std::string label, text;
    int word = -1;
    uint32_t wordBegin = 0, wordEnd = 0;
    float time = 0, seconds = 0;
};
// sound.speaking: where a line is now, for lips and subtitles.
struct ScriptSpeechState {
    bool playing = false;
    float time = 0;
    int word = -1;          // 0-based word index, -1 between words
    std::string wordText;
    std::string lineText;   // the whole line as written
    uint32_t wordBegin = 0, wordEnd = 0;     // byte range of the current word in lineText
    float visemes[6] = {1, 0, 0, 0, 0, 0};   // silence, aa, ee, oh, fv, mbp
};

struct ScriptSoundSettings {
    float music = 1, sfx = 1;          // the player's volumes 0..1
    bool musicOn = true, sfxOn = true; // on / off switches (independent of the volumes)
};

class ScriptSound {
public:
    virtual ~ScriptSound() = default;
    virtual bool available() const = 0;                          // a mixer runs (else plays return no handle)
    virtual uint32_t play(const std::string& name, const ScriptSoundPlay& p) = 0;   // 0 = not started
    virtual void set(uint32_t voice, float gain, float pan, float pitch) = 0;      // NaN = unchanged
    virtual void position(uint32_t, float, float, float) {}
    virtual void stop(uint32_t voice, float fade) = 0;
    virtual void pause(uint32_t voice, bool paused) = 0;
    virtual void seek(uint32_t voice, float seconds) = 0;
    virtual bool state(uint32_t voice, float& time, bool& paused) const = 0;      // false = not playing
    virtual int variants(const std::string& name) const = 0;                      // 0 = unknown sound
    virtual float length(const std::string& name, int variant) const = 0;         // seconds, 0 unknown
    virtual bool music(const std::string& name, float fade) = 0;                   // "" stops
    virtual void musicGain(float gain) = 0;
    virtual std::string currentMusic() const = 0;
    virtual ScriptSoundSettings settings() const = 0;
    virtual uint32_t say(const std::string&, const ScriptSpeech&) { return 0; }                    // 0 = not started
    virtual bool speaking(uint32_t, ScriptSpeechState&) const { return false; }                   // false = unknown line
    virtual uint32_t speakerVoice(uint64_t, size_t* queued = nullptr) const { if (queued) *queued = 0; return 0; }
    virtual void silence(uint64_t, float) {}
    virtual std::vector<ScriptCaption> captions() const { return {}; }
    virtual bool prepare(const std::string&, const std::string&, uint32_t) { return true; }      // false = rendering
};

// Registers the global `sound` table. *host may change or be null later (read on every call).
void openScriptSound(lua_State* L, ScriptSound* const* host);

} // namespace aiverse::game
