// AIVERSE VOICE · client session: microphone -> transmitter -> network, network -> jitter buffers -> mixer voices.
//
//   VoiceChat chat(&audioEngine, voiceLinkFor(netClient));   // VoiceNetLink.h; any send/recv pair works
//   chat.startCapture();                                     // after the player agreed to use the microphone
//   each frame: VoiceChatInput::apply(flow, chat) (PTT / mute / channel actions), chat.setSpeakerPosition(...) for
//               speakers whose characters are visible, chat.setListenerPose(...) when proximity voice is used,
//               chat.update(dt, nowMs).
//
// Remote speakers are identified by the server's client id (the relay rewrites the speaker field). Team / All /
// Direct / custom channels play in 2D on the Voice bus; Proximity plays in 3D at the speaker's position (the game maps
// client ids to its entities and calls setSpeakerPosition), with the proximity distance curve. Game audio ducks
// while someone talks. Local mutes stop decoding that speaker; VoiceNetLink also tells the relay so the packets
// stop coming. Without an AudioEngine (headless, tests) decoded frames go to the frame sink.
//
// Presentation only: never touches the simulation, saves or replays. Settings persist through saveSettings()/
// loadSettings() in the player's user data, next to the audio settings.
#pragma once
#include "JitterBuffer.h"
#include "VoiceLink.h"
#include "VoiceTransmitter.h"
#include "engine/audio/Audio.h"
#include "engine/audio/AudioCapture.h"
#include "engine/audio/AudioFeed.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace aiverse::voice {

struct VoiceChatSettings {
    TalkMode mode = TalkMode::PushToTalk;
    uint8_t channel = uint8_t(VoiceChannel::Team);
    CaptureSettings capture;
    EncoderSettings encoder;
    std::string inputDevice;            // empty = system default
    float outputVolume = 1.f;           // all remote voices
    float duckGame = 0.3f;              // music lowered by this fraction while someone talks
    float proximityMin = 2.f, proximityMax = 30.f;   // world units: full volume / silent
    std::map<uint32_t, float> speakerVolume;         // per remote speaker, 0..2
    std::set<uint32_t> muted;                        // local mutes (kept across sessions only for stable ids)
};

struct SpeakerInfo {
    uint32_t id = 0;
    bool speaking = false;      // decoded audio in the last ~300 ms
    float levelDb = -120.f;
    uint8_t channel = 0;
    bool muted = false;
    float volume = 1.f;
    bool positional = false;
    JitterStats net;
};

class VoiceChat {
public:
    using FrameSink = std::function<void(uint32_t speaker, std::span<const float> frame)>;

    // engine may be null (headless). localId: this client's id as the server knows it (filters echoes, may be 0).
    VoiceChat(audio::AudioEngine* engine, VoiceLink link, VoiceChatSettings s = {}, uint32_t localId = 0);
    ~VoiceChat();
    VoiceChat(const VoiceChat&) = delete;
    VoiceChat& operator=(const VoiceChat&) = delete;

    // Microphone. startCapture opens the device (permission prompt on mobile/web); false with captureError().
    bool startCapture(bool nullBackend = false);
    void stopCapture();
    audio::AudioCapture& capture() { return capture_; }   // capture().openSource() + push() in tests
    const std::string& captureError() const { return capture_.error(); }

    void setTalkHeld(bool held) { tx_.setTalkHeld(held); }
    void setMode(TalkMode m);
    TalkMode mode() const { return settings_.mode; }
    void setChannel(uint8_t c);
    uint8_t channel() const { return settings_.channel; }
    void setWhisperTarget(uint32_t target);          // and switches to the Direct channel when target != 0
    void setLocalId(uint32_t id) { localId_ = id; }

    void setSpeakerPosition(uint32_t speaker, float x, float y, float z);
    void clearSpeakerPosition(uint32_t speaker);
    void setListenerPose(float x, float y, float z); // tells the relay (proximity) at most 5 times per second
    void setMuted(uint32_t speaker, bool muted);
    void setBlocked(uint32_t speaker, bool blocked);
    void setSpeakerVolume(uint32_t speaker, float v);
    void setOutputVolume(float v);
    void apply(const VoiceChatSettings& s);
    const VoiceChatSettings& settings() const { return settings_; }

    void update(double dt, uint64_t nowMs);
    void setPaused(bool paused);                     // app in the background: stop capture and playback

    bool talking() const { return tx_.talking(); }
    bool micSpeech() const { return tx_.speech(); }
    float micLevelDb() const { return tx_.levelDb(); }
    std::vector<SpeakerInfo> speakers() const;
    void setFrameSink(FrameSink sink) { sink_ = std::move(sink); }

    std::string saveSettings() const;
    bool loadSettings(const std::string& text);

    struct Stats { uint64_t framesCaptured = 0, packetsSent = 0, packetsReceived = 0, packetsDropped = 0; };
    const Stats& stats() const { return stats_; }

private:
    struct Speaker {
        explicit Speaker(uint32_t id) : id(id), feed(std::make_shared<audio::PcmFeed>(kVoiceSampleRate, 8192)) {}
        uint32_t id;
        JitterBuffer jitter;
        std::shared_ptr<audio::PcmFeed> feed;
        audio::VoiceId voice = audio::kNoVoice;
        bool positional = false, hasPos = false;
        float x = 0, y = 0, z = 0;
        uint8_t channel = 0;
        float levelDb = -120.f;
        double lastAudio = -1.0, lastPacket = -1.0;
    };
    Speaker& speaker(uint32_t id);
    void startVoice(Speaker& s);
    void stopVoice(Speaker& s);
    float gainOf(uint32_t id) const;

    audio::AudioEngine* engine_;
    VoiceLink link_;
    VoiceChatSettings settings_;
    uint32_t localId_;
    audio::AudioCapture capture_;
    VoiceTransmitter tx_;
    std::map<uint32_t, std::unique_ptr<Speaker>> speakers_;
    std::vector<float> pending_;           // captured samples not yet a whole frame
    std::vector<float> frame_;
    std::vector<std::vector<uint8_t>> out_;
    FrameSink sink_;
    Stats stats_;
    double time_ = 0, lastPose_ = -1;
    bool paused_ = false;
};

} // namespace aiverse::voice
