#include "AudioScriptSound.h"
#include <algorithm>
#include <cmath>

namespace aiverse::game {

bool AudioScriptSound::available() const { return e_.running(); }

uint32_t AudioScriptSound::play(const std::string& name, const ScriptSoundPlay& p) {
    audio::PlayParams pp;
    pp.volume = p.gain;
    pp.pan = std::clamp(p.pan, -1.0f, 1.0f);
    pp.pitch = std::clamp(p.pitch, 0.01f, 8.0f);
    pp.variant = p.variant;
    pp.startAt = p.at;
    pp.loop = p.loop;
    pp.positional = p.positional;
    pp.x = p.x; pp.y = p.y; pp.z = p.z;
    return e_.play(name, pp);
}
void AudioScriptSound::set(uint32_t v, float gain, float pan, float pitch) {
    audio::VoiceParams vp;
    vp.volume = gain;
    vp.pan = pan;
    vp.pitch = pitch;
    e_.setVoice(v, vp);
}
void AudioScriptSound::stop(uint32_t v, float fade) { e_.stop(v, std::max(0.002f, fade)); }
void AudioScriptSound::pause(uint32_t v, bool paused) { e_.pauseVoice(v, paused); }
void AudioScriptSound::seek(uint32_t v, float seconds) { e_.seekVoice(v, seconds); }
bool AudioScriptSound::state(uint32_t v, float& time, bool& paused) const {
    const audio::VoiceState s = e_.voiceState(v);
    time = s.time;
    paused = s.paused;
    return s.playing;
}
int AudioScriptSound::variants(const std::string& name) const {
    const audio::SoundDef* d = e_.sound(e_.find(name));
    return d ? int(d->clips.size()) : 0;
}
float AudioScriptSound::length(const std::string& name, int variant) const { return e_.clipSeconds(e_.find(name), variant); }
bool AudioScriptSound::music(const std::string& name, float fade) {
    if (name.empty()) { e_.stopMusic(std::max(0.0f, fade)); return true; }
    return e_.playMusic(name, std::max(0.0f, fade));
}
void AudioScriptSound::musicGain(float gain) { e_.setMusicGain(gain); }
std::string AudioScriptSound::currentMusic() const { return e_.currentMusic(); }
ScriptSoundSettings AudioScriptSound::settings() const {
    ScriptSoundSettings s;
    s.music = e_.volume(audio::Bus::Music);
    s.sfx = e_.volume(audio::Bus::Sfx);
    s.musicOn = e_.busEnabled(audio::Bus::Music);
    s.sfxOn = e_.busEnabled(audio::Bus::Sfx);
    return s;
}

uint32_t AudioScriptSound::say(const std::string& text, const ScriptSpeech& s) {
    audio::PlayParams pp;
    pp.volume = s.play.gain;
    pp.pan = std::clamp(s.play.pan, -1.0f, 1.0f);
    pp.pitch = std::clamp(s.play.pitch, 0.25f, 4.0f);
    pp.positional = s.play.positional;
    pp.x = s.play.x; pp.y = s.play.y; pp.z = s.play.z;
    speech_.update();
    if (s.speaker) {
        audio::SpeakOrder o;
        o.speaker = s.speaker; o.voice = s.voice; o.text = text; o.label = s.label;
        o.params = pp; o.seed = s.seed; o.priority = s.priority; o.interrupt = s.interrupt;
        return speech_.speak(std::move(o));
    }
    return speech_.say(s.voice, text, pp, s.seed);
}
uint32_t AudioScriptSound::speakerVoice(uint64_t speaker, size_t* queued) const {
    if (queued) *queued = speech_.queued(speaker);
    return speech_.speakerVoice(speaker);
}
void AudioScriptSound::silence(uint64_t speaker, float fade) { speech_.silence(speaker, std::max(0.0f, fade)); }
std::vector<ScriptCaption> AudioScriptSound::captions() const {
    std::vector<ScriptCaption> out;
    for (const audio::SpeechCaption& c : speech_.captions())
        out.push_back({c.speaker, c.voice, c.label, c.text, c.word, c.wordBegin, c.wordEnd, c.time, c.seconds});
    return out;
}
bool AudioScriptSound::speaking(uint32_t v, ScriptSpeechState& out) const {
    const audio::SpeechState st = speech_.state(v);
    if (!st.line) return false;
    out.playing = st.playing;
    out.time = st.time;
    out.word = st.word;
    out.wordText = st.word >= 0 ? st.line->utterance.words[size_t(st.word)].text : std::string();
    out.lineText = st.line->text;
    if (st.word >= 0) {
        out.wordBegin = st.line->utterance.words[size_t(st.word)].byteBegin;
        out.wordEnd = st.line->utterance.words[size_t(st.word)].byteEnd;
    }
    for (int i = 0; i < 6; ++i) out.visemes[i] = st.visemes[size_t(i)];
    return true;
}

} // namespace aiverse::game
