#include "VoiceCodec.h"

#include <opus.h>

#include <algorithm>

namespace aiverse::voice {

VoiceEncoder::VoiceEncoder(EncoderSettings s) {
    int err = 0;
    enc_ = opus_encoder_create(kVoiceSampleRate, 1, OPUS_APPLICATION_VOIP, &err);
    if (err != OPUS_OK) { if (enc_) opus_encoder_destroy(enc_); enc_ = nullptr; return; }
    opus_encoder_ctl(enc_, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
    apply(s);
}

VoiceEncoder::~VoiceEncoder() { if (enc_) opus_encoder_destroy(enc_); }

void VoiceEncoder::apply(const EncoderSettings& s) {
    settings_ = s;
    if (!enc_) return;
    opus_encoder_ctl(enc_, OPUS_SET_BITRATE(std::clamp(s.bitrate, 6000, 64000)));
    opus_encoder_ctl(enc_, OPUS_SET_COMPLEXITY(std::clamp(s.complexity, 0, 10)));
    opus_encoder_ctl(enc_, OPUS_SET_INBAND_FEC(s.fec ? 1 : 0));
    opus_encoder_ctl(enc_, OPUS_SET_PACKET_LOSS_PERC(std::clamp(s.expectedLossPct, 0, 50)));
    opus_encoder_ctl(enc_, OPUS_SET_DTX(s.dtx ? 1 : 0));
}

int VoiceEncoder::encode(std::span<const float> frame, std::vector<uint8_t>& out) {
    if (!enc_ || frame.size() != size_t(kVoiceFrameSamples)) return -1;
    out.resize(kVoiceMaxPayload);
    const int n = opus_encode_float(enc_, frame.data(), kVoiceFrameSamples, out.data(), opus_int32(out.size()));
    if (n < 0) { out.clear(); return -1; }
    out.resize(size_t(n));
    return n;
}

VoiceDecoder::VoiceDecoder() {
    int err = 0;
    dec_ = opus_decoder_create(kVoiceSampleRate, 1, &err);
    if (err != OPUS_OK) { if (dec_) opus_decoder_destroy(dec_); dec_ = nullptr; }
}

VoiceDecoder::~VoiceDecoder() { if (dec_) opus_decoder_destroy(dec_); }

void VoiceDecoder::reset() { if (dec_) opus_decoder_ctl(dec_, OPUS_RESET_STATE); }

bool VoiceDecoder::decode(std::span<const uint8_t> packet, std::span<float> out) {
    if (!dec_ || out.size() != size_t(kVoiceFrameSamples)) return false;
    const int n = opus_decode_float(dec_, packet.data(), opus_int32(packet.size()), out.data(), kVoiceFrameSamples, 0);
    if (n != kVoiceFrameSamples) { std::fill(out.begin(), out.end(), 0.f); return false; }
    return true;
}

bool VoiceDecoder::decodeFec(std::span<const uint8_t> next, std::span<float> out) {
    if (!dec_ || out.size() != size_t(kVoiceFrameSamples)) return false;
    const int n = opus_decode_float(dec_, next.data(), opus_int32(next.size()), out.data(), kVoiceFrameSamples, 1);
    if (n != kVoiceFrameSamples) { conceal(out); return false; }
    return true;
}

void VoiceDecoder::conceal(std::span<float> out) {
    if (!dec_ || out.size() != size_t(kVoiceFrameSamples)) return;
    if (opus_decode_float(dec_, nullptr, 0, out.data(), kVoiceFrameSamples, 0) != kVoiceFrameSamples)
        std::fill(out.begin(), out.end(), 0.f);
}

} // namespace aiverse::voice
