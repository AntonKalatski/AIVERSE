#include "VoiceTransmitter.h"

namespace aiverse::voice {

VoiceTransmitter::VoiceTransmitter(uint32_t speaker, TransmitterSettings s)
    : speaker_(speaker), settings_(s), chain_(s.capture), encoder_(s.encoder) {
    payload_.reserve(kVoiceMaxPayload);
}

void VoiceTransmitter::apply(const TransmitterSettings& s) {
    settings_ = s;
    chain_.apply(s.capture);
    encoder_.apply(s.encoder);
}

int VoiceTransmitter::process(std::span<float> frame, std::vector<std::vector<uint8_t>>& out) {
    if (frame.size() != size_t(kVoiceFrameSamples)) return 0;
    // The chain runs even when nothing is sent, so the noise floor and the mic meter stay current.
    speech_ = chain_.process(frame);
    bool send = false;
    switch (settings_.mode) {
    case TalkMode::OpenMic: send = speech_; break;
    case TalkMode::PushToTalk: send = talkHeld_; break;
    case TalkMode::Muted: send = false; break;
    }
    int added = 0;
    if (send) {
        const int n = encoder_.encode(frame, payload_);
        // 1-2 byte frames are DTX silence: skip them, the receiver conceals or stays quiet.
        if (n > 2) {
            VoicePacket p{speaker_, settings_.channel, seq_, uint8_t(settings_.encoder.fec ? VoiceFlagFec : 0), payload_};
            std::vector<uint8_t> bytes;
            if (encodeVoicePacket(p, bytes)) { out.push_back(std::move(bytes)); ++added; }
        }
        ++seq_;
    } else if (talking_) {
        VoicePacket end{speaker_, settings_.channel, seq_, VoiceFlagEndOfTalk, {}};
        std::vector<uint8_t> bytes;
        if (encodeVoicePacket(end, bytes)) { out.push_back(std::move(bytes)); ++added; }
        ++seq_;
    }
    talking_ = send;
    return added;
}

} // namespace aiverse::voice
