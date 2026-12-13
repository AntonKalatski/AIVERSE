// AIVERSE VOICE · Opus codec wrapper (libopus, third_party/opus, BSD-3).
//
// Mono 48 kHz, 20 ms frames, OPUS_APPLICATION_VOIP. In-band FEC is sized from the loss the receivers report; DTX
// sends nothing during silence. Each encoder/decoder is single-threaded and allocates only in its constructor.
//
// GPU-TWIN: exempt — third-party bitstream codec with sequential range coding on 20 ms frames; the result must be
// the exact Opus bitstream and the work is latency-bound (one frame per speaker every 20 ms). Reason in
// docs/voice-chat.md.
#pragma once
#include "VoiceFormat.h"
#include <cstdint>
#include <span>
#include <vector>

struct OpusEncoder;
struct OpusDecoder;

namespace aiverse::voice {

struct EncoderSettings {
    int bitrate = 24000;       // bit/s; 16000..64000 is sensible for speech
    int complexity = 5;        // 0..10; 5 keeps phones cool
    int expectedLossPct = 10;  // drives in-band FEC
    bool fec = true;
    bool dtx = true;
};

class VoiceEncoder {
public:
    explicit VoiceEncoder(EncoderSettings s = {});
    ~VoiceEncoder();
    VoiceEncoder(const VoiceEncoder&) = delete;
    VoiceEncoder& operator=(const VoiceEncoder&) = delete;
    bool ok() const { return enc_ != nullptr; }
    // Encodes exactly kVoiceFrameSamples samples. Returns the payload size (0..kVoiceMaxPayload) written to out,
    // or -1 on error. A size of 1-2 bytes is a DTX frame and need not be sent.
    int encode(std::span<const float> frame, std::vector<uint8_t>& out);
    void apply(const EncoderSettings& s);
    const EncoderSettings& settings() const { return settings_; }
private:
    OpusEncoder* enc_ = nullptr;
    EncoderSettings settings_;
};

class VoiceDecoder {
public:
    VoiceDecoder();
    ~VoiceDecoder();
    VoiceDecoder(const VoiceDecoder&) = delete;
    VoiceDecoder& operator=(const VoiceDecoder&) = delete;
    bool ok() const { return dec_ != nullptr; }
    // Decodes one packet into kVoiceFrameSamples samples. Returns false on a corrupt packet (out is then silence).
    bool decode(std::span<const uint8_t> packet, std::span<float> out);
    // Recovers the frame BEFORE `next` from next's in-band FEC; falls back to concealment when it has none.
    bool decodeFec(std::span<const uint8_t> next, std::span<float> out);
    // Packet loss concealment for one missing frame.
    void conceal(std::span<float> out);
    void reset();
private:
    OpusDecoder* dec_ = nullptr;
};

} // namespace aiverse::voice
