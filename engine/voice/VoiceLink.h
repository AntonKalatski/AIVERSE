// AIVERSE VOICE · the transport a VoiceChat session talks through (no codec, no audio, no net dependency).
// Fillers: voiceLinkFor(NetClient&) (VoiceNetLink.h, match server), VoiceRelayClient::link() (VoiceRelayServer.h,
// standalone relay), or any send/recv pair (tests, custom backends).
#pragma once
#include <cstdint>
#include <functional>
#include <vector>

namespace aiverse::voice {

// Transport: send one encoded datagram, receive the next relayed one. control: optional relay control hook
// (local mute -> relay mute, pose for proximity, whisper target); VoiceNetLink.h fills all three from a NetClient.
struct VoiceLink {
    std::function<bool(const std::vector<uint8_t>&)> send;
    std::function<bool(std::vector<uint8_t>&)> recv;
    struct Control {
        std::function<void(uint32_t speaker, bool muted)> mute;
        std::function<void(uint32_t target, bool blocked)> block;
        std::function<void(uint32_t target)> whisper;               // 0 = none
        std::function<void(float x, float y, float z)> pose;        // listener pose for the Proximity channel
    } control;
};

} // namespace aiverse::voice
