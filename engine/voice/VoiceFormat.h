// AIVERSE VOICE · wire format. One VoicePacket carries one 20 ms Opus frame of one speaker.
//
// Voice is presentation only: it never enters the simulation, replays or saves, and it uses wall-clock time and
// float freely. Packets travel as unreliable datagrams (Conn::sendDatagram) through the server's voice relay; the
// relay reads the header for routing and never decodes the payload.
//
// Layout, little-endian:
//   u8  magic 'V' (0x56)        u8  version (kVoiceWireVersion)
//   u32 speaker                 u8  channel (VoiceChannel or a custom id >= 16)
//   u16 seq (wraps)             u8  flags (VoiceFlag)
//   u16 payload size            payload (Opus frame, at most kVoiceMaxPayload bytes; 0 bytes = DTX / end marker)
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace aiverse::voice {

constexpr int kVoiceSampleRate = 48000;
constexpr int kVoiceFrameMs = 20;
constexpr int kVoiceFrameSamples = kVoiceSampleRate * kVoiceFrameMs / 1000; // 960, mono
constexpr uint8_t kVoiceMagic = 0x56;
constexpr uint8_t kVoiceWireVersion = 1;
constexpr size_t kVoiceHeaderSize = 12;
constexpr size_t kVoiceMaxPayload = 400; // a 20 ms frame at 64 kbit/s is 160 bytes; leaves room for FEC

// Built-in channels. Games declare more in data (custom ids start at kVoiceCustomChannel).
enum class VoiceChannel : uint8_t { All = 0, Team = 1, Proximity = 2, Direct = 3 };
constexpr uint8_t kVoiceCustomChannel = 16;

enum VoiceFlag : uint8_t {
    VoiceFlagEndOfTalk = 1 << 0, // last frame of a talk spurt (PTT released, VAD hangover over)
    VoiceFlagFec = 1 << 1,       // the payload carries in-band FEC for the previous frame
};

struct VoicePacket {
    uint32_t speaker = 0;
    uint8_t channel = 0;
    uint16_t seq = 0;
    uint8_t flags = 0;
    std::vector<uint8_t> payload;
};

// Appends the encoded packet to out. Returns false (out unchanged) when the payload is too large.
bool encodeVoicePacket(const VoicePacket& p, std::vector<uint8_t>& out);
// Parses one packet; nullopt for anything malformed (wrong magic/version, short buffer, trailing bytes, oversize).
std::optional<VoicePacket> decodeVoicePacket(const uint8_t* data, size_t n);
// Header-only peek for the relay: speaker, channel, flags and payload size without copying the payload.
struct VoicePacketHeader { uint32_t speaker = 0; uint8_t channel = 0; uint16_t seq = 0; uint8_t flags = 0; uint16_t size = 0; };
std::optional<VoicePacketHeader> peekVoicePacket(const uint8_t* data, size_t n);

// Signed distance between two wrapping sequence numbers (b - a), in [-32768, 32767].
inline int seqDelta(uint16_t a, uint16_t b) { return int16_t(uint16_t(b - a)); }

} // namespace aiverse::voice
