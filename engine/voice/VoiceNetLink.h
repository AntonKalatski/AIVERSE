// AIVERSE VOICE · VoiceLink over the engine's NetClient (lobby/match server with ServerConfig::voice on).
// Header-only so engine/voice does not depend on engine/net; include it where both are linked.
#pragma once
#include "VoiceChat.h"
#include "engine/net/NetClient.h"

namespace aiverse::voice {

inline VoiceLink voiceLinkFor(net::NetClient& client) {
    VoiceLink l;
    l.send = [&client](const std::vector<uint8_t>& b) { return client.sendVoice(b); };
    l.recv = [&client](std::vector<uint8_t>& b) { return client.recvVoice(b); };
    l.control.mute = [&client](uint32_t speaker, bool muted) {
        net::VoiceControlMsg m; m.op = net::VoiceOp::Mute; m.target = speaker; m.on = muted ? 1 : 0; client.voiceControl(m);
    };
    l.control.block = [&client](uint32_t target, bool blocked) {
        net::VoiceControlMsg m; m.op = net::VoiceOp::Block; m.target = target; m.on = blocked ? 1 : 0; client.voiceControl(m);
    };
    l.control.whisper = [&client](uint32_t target) {
        net::VoiceControlMsg m; m.op = net::VoiceOp::Whisper; m.target = target; m.on = target ? 1 : 0; client.voiceControl(m);
    };
    l.control.pose = [&client](float x, float y, float z) {
        net::VoiceControlMsg m; m.op = net::VoiceOp::Pose;
        m.xCm = int32_t(x * 100.f); m.yCm = int32_t(y * 100.f); m.zCm = int32_t(z * 100.f);
        client.voiceControl(m);
    };
    return l;
}

} // namespace aiverse::voice
