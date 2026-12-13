// Speech lines through the audio engine (VOCE, engine/audio/speech): named voices from audio.json, a cache of
// synthesized lines, playback through a bank sound (bus, 3D, limits, ducking) and the line state for lips and
// subtitles. Presentation only: the simulation never waits for or reads speech.
//
//   audio.json:
//   "speech": {
//     "sound": "speech",                    // bank sound the lines play through (built-in "speech": voice bus,
//                                           // 8 at once, ducks music by 40 %); a voice may name its own
//     "cache": 64,                          // synthesized lines kept for replays
//     "voices": {
//       "narrator": {"preset": "female", "rate": 0.95},
//       "guard":    {"preset": "male", "pitch": 98, "seed": 7, "vary": true},   // vary: per-character offsets
//       "drone":    {"preset": "robot", "sound": "radio"}
//     }
//   }
//
// Voice keys: preset, pitch, pitchRange, formantScale, rate, breathiness, roughness, tilt, volume, whisper, robot,
// seed, vary, sound, lang ("ru" | "en" | "auto").
#pragma once
#include "Audio.h"
#include "speech/Speech.h"

#include <array>
#include <list>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aiverse {
class Json;
}

namespace aiverse::audio {

struct SpeechVoiceDef {
    std::string name;
    speech::Voice voice;
    speech::Lang lang = speech::Lang::Auto;
    bool vary = false;            // offset pitch / formants / rate per character seed
    std::string sound;            // bank sound used for playback ("" = the speech section's sound)
};

// One synthesized line, shared by the cache and every voice that plays it.
struct SpeechLine {
    std::shared_ptr<const Clip> clip;
    speech::Utterance utterance;
    std::vector<speech::VisemeKey> visemes;
    std::string text;
    float seconds() const { return utterance.seconds; }
};

// What a playing line is doing now (one audio period behind, like voiceState).
struct SpeechState {
    bool playing = false;
    float time = 0;               // seconds into the line
    int word = -1;                // index into line->utterance.words, -1 between words
    std::array<float, speech::kVisemes> visemes{};   // mouth blend weights (vivid::Viseme order)
    std::shared_ptr<const SpeechLine> line;
};

// A line for a speaking character (dialogue, barks, LLM replies): one line at a time per speaker, the rest queued.
struct SpeakOrder {
    uint64_t speaker = 0;        // any stable id (entity, NPC id); 0 = anonymous (never queued, plays at once)
    std::string voice, text;
    std::string label;           // name shown in subtitles ("" = none)
    PlayParams params;           // position, gain (clip is ignored)
    uint32_t seed = 0;           // character seed for "vary" voices (0 = speaker id)
    int priority = 0;            // a higher-priority order goes before queued lower ones
    bool interrupt = false;      // stop the speaker's current line and drop its queue
};
// One subtitle line: a speaker's line that is playing now.
struct SpeechCaption {
    uint64_t speaker = 0;
    VoiceId voice = kNoVoice;
    std::string label, text;
    int word = -1;                       // index of the word being spoken, -1 between words
    uint32_t wordBegin = 0, wordEnd = 0; // its byte range in text
    float time = 0, seconds = 0;
};

class SpeechPlayer {
public:
    explicit SpeechPlayer(AudioEngine& engine) : engine_(engine) {}
    // Reads the bank's "speech" section (absent = no named voices; "default" still works). False with a readable
    // message on malformed data.
    bool load(const Json& bank, std::string* error = nullptr);
    void clear();
    // Adds or replaces a voice (Studio, scripts).
    void defineVoice(SpeechVoiceDef def);
    const SpeechVoiceDef* voice(std::string_view name) const;
    std::vector<std::string> voiceNames() const;

    // Synthesized line (cached by voice, character seed and text). Unknown voice: the "default" male voice.
    std::shared_ptr<const SpeechLine> line(std::string_view voice, std::string_view text, uint32_t characterSeed = 0);
    // Plays a line; p.clip is ignored. kNoVoice when nothing plays (no mixer, no playback sound, empty text).
    VoiceId say(std::string_view voice, std::string_view text, const PlayParams& p = {}, uint32_t characterSeed = 0);
    SpeechState state(VoiceId v) const;
    void stop(VoiceId v, float fade = 0.05f) { engine_.stop(v, fade); }
    // Forget finished lines and start the next queued line of every speaker whose line ended (once per frame).
    void update();

    // Speaking characters: queue a line (starts now when the speaker is silent). Returns the voice when it started now.
    VoiceId speak(SpeakOrder order);
    VoiceId speakerVoice(uint64_t speaker) const;          // the line playing for a speaker (lips), kNoVoice when silent
    size_t queued(uint64_t speaker) const;
    void moveSpeaker(uint64_t speaker, float x, float y, float z);   // follows a moving character (current and queued lines)
    void silence(uint64_t speaker, float fade = 0.1f);     // stops the line and drops the queue
    std::vector<SpeechCaption> captions() const;           // playing speaker lines, oldest first

    size_t cached() const { return lru_.size(); }
    size_t cacheHits() const { return hits_; }
    size_t cacheMisses() const { return misses_; }
    const std::vector<std::string>& warnings() const { return warnings_; }

private:
    AudioEngine& engine_;
    std::map<std::string, SpeechVoiceDef, std::less<>> voices_;
    std::string sound_ = "speech";
    size_t cacheMax_ = 64, hits_ = 0, misses_ = 0;
    std::list<std::pair<uint64_t, std::shared_ptr<const SpeechLine>>> lru_;
    std::unordered_map<uint64_t, decltype(lru_)::iterator> byKey_;
    std::unordered_map<VoiceId, std::shared_ptr<const SpeechLine>> playing_;
    struct Speaker { VoiceId current = kNoVoice; std::string label; uint64_t started = 0; std::vector<SpeakOrder> queue; };
    std::map<uint64_t, Speaker> speakers_;
    uint64_t starts_ = 0;
    VoiceId start(Speaker& s, SpeakOrder& o);
    std::vector<std::string> warnings_;
};

// Parses one voice object (keys above) on top of `out`. Empty string when valid, else the error.
std::string parseSpeechVoice(const Json& j, SpeechVoiceDef& out);

} // namespace aiverse::audio
