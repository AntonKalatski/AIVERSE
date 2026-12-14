// ScriptSound (the Lua `sound` table, engine/view/game/ScriptSound.h) over the AudioEngine.
#pragma once
#include "Audio.h"
#include "SpeechPlayer.h"
#include "../view/game/ScriptSound.h"

namespace aiverse::game {

class AudioScriptSound final : public ScriptSound {
public:
    explicit AudioScriptSound(audio::AudioEngine& e) : e_(e), speech_(e) {}
    bool available() const override;
    uint32_t play(const std::string& name, const ScriptSoundPlay& p) override;
    void set(uint32_t voice, float gain, float pan, float pitch) override;
    void position(uint32_t voice, float x, float y, float z) override { e_.setVoicePosition(voice, x, y, z); }
    void stop(uint32_t voice, float fade) override;
    void pause(uint32_t voice, bool paused) override;
    void seek(uint32_t voice, float seconds) override;
    bool state(uint32_t voice, float& time, bool& paused) const override;
    int variants(const std::string& name) const override;
    float length(const std::string& name, int variant) const override;
    bool music(const std::string& name, float fade) override;
    void musicGain(float gain) override;
    std::string currentMusic() const override;
    ScriptSoundSettings settings() const override;
    uint32_t say(const std::string& text, const ScriptSpeech& s) override;
    bool speaking(uint32_t voice, ScriptSpeechState& out) const override;
    uint32_t speakerVoice(uint64_t speaker, size_t* queued) const override;
    void silence(uint64_t speaker, float fade) override;
    bool prepare(const std::string& voice, const std::string& text, uint32_t seed) override { return speech_.prepare(voice, text, seed); }
    std::vector<ScriptCaption> captions() const override;
    // Speech voices: load(bank) after AudioEngine::loadBank; update() once per frame.
    audio::SpeechPlayer& speech() { return speech_; }
private:
    audio::AudioEngine& e_;
    audio::SpeechPlayer speech_;
};

} // namespace aiverse::game
