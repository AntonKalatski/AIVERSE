#include "VoiceFormat.h"

namespace aiverse::voice {

bool encodeVoicePacket(const VoicePacket& p, std::vector<uint8_t>& out) {
    if (p.payload.size() > kVoiceMaxPayload) return false;
    const auto put16 = [&](uint16_t v) { out.push_back(uint8_t(v)); out.push_back(uint8_t(v >> 8)); };
    out.reserve(out.size() + kVoiceHeaderSize + p.payload.size());
    out.push_back(kVoiceMagic);
    out.push_back(kVoiceWireVersion);
    for (int i = 0; i < 4; ++i) out.push_back(uint8_t(p.speaker >> (8 * i)));
    out.push_back(p.channel);
    put16(p.seq);
    out.push_back(p.flags);
    put16(uint16_t(p.payload.size()));
    out.insert(out.end(), p.payload.begin(), p.payload.end());
    return true;
}

std::optional<VoicePacketHeader> peekVoicePacket(const uint8_t* d, size_t n) {
    if (!d || n < kVoiceHeaderSize || d[0] != kVoiceMagic || d[1] != kVoiceWireVersion) return std::nullopt;
    VoicePacketHeader h;
    h.speaker = uint32_t(d[2]) | uint32_t(d[3]) << 8 | uint32_t(d[4]) << 16 | uint32_t(d[5]) << 24;
    h.channel = d[6];
    h.seq = uint16_t(d[7] | d[8] << 8);
    h.flags = d[9];
    h.size = uint16_t(d[10] | d[11] << 8);
    if (h.size > kVoiceMaxPayload || n != kVoiceHeaderSize + size_t(h.size)) return std::nullopt;
    return h;
}

std::optional<VoicePacket> decodeVoicePacket(const uint8_t* d, size_t n) {
    const auto h = peekVoicePacket(d, n);
    if (!h) return std::nullopt;
    VoicePacket p;
    p.speaker = h->speaker;
    p.channel = h->channel;
    p.seq = h->seq;
    p.flags = h->flags;
    p.payload.assign(d + kVoiceHeaderSize, d + n);
    return p;
}

} // namespace aiverse::voice
