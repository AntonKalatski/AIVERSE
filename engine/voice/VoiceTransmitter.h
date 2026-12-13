// AIVERSE VOICE · sending side: capture chain -> talk gate -> Opus -> VoicePacket.
//
// The gate decides whether a frame is sent: OpenMic sends while the VAD is open, PushToTalk while the InputFlow
// action Voice.PushToTalk is held (the host sets setTalkHeld from the action, never from raw keys), Muted sends
// nothing. When a talk spurt ends the transmitter sends one empty end-of-talk packet so receivers stop at once.
#pragma once
#include "VoiceCodec.h"
#include "VoiceDsp.h"
#include "VoiceFormat.h"
#include <cstdint>
#include <span>
#include <vector>

namespace aiverse::voice {

enum class TalkMode : uint8_t { OpenMic, PushToTalk, Muted };

struct TransmitterSettings {
    TalkMode mode = TalkMode::PushToTalk;
    uint8_t channel = uint8_t(VoiceChannel::Team);
    CaptureSettings capture;
    EncoderSettings encoder;
};

class VoiceTransmitter {
public:
    explicit VoiceTransmitter(uint32_t speaker, TransmitterSettings s = {});
    // One 20 ms capture frame (modified in place by the DSP). Appends 0, 1 or 2 encoded datagrams to `out`
    // (a voice frame, an end-of-talk marker, or both). Returns the number appended.
    int process(std::span<float> frame, std::vector<std::vector<uint8_t>>& out);
    void setTalkHeld(bool held) { talkHeld_ = held; }
    void apply(const TransmitterSettings& s);
    const TransmitterSettings& settings() const { return settings_; }
    bool talking() const { return talking_; }   // a frame was sent this period
    bool speech() const { return speech_; }     // VAD verdict of the last frame (mic meter, open-mic hint)
    float levelDb() const { return chain_.levelDb(); }
    uint16_t nextSeq() const { return seq_; }
    void setChannel(uint8_t c) { settings_.channel = c; }
private:
    uint32_t speaker_;
    TransmitterSettings settings_;
    CaptureChain chain_;
    VoiceEncoder encoder_;
    std::vector<uint8_t> payload_;
    uint16_t seq_ = 0;
    bool talkHeld_ = false, talking_ = false, speech_ = false;
};

} // namespace aiverse::voice
