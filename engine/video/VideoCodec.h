// REEL codec interfaces and registry (docs/video.md).
//
// Compressed video goes through the platform's system codec (VideoToolbox, AMediaCodec, Media Foundation,
// WebCodecs; stages V3/V4). The built-in backend is Motion-JPEG + 16-bit PCM: license-free, portable, used on
// Linux, headless servers and in tests, and as the fallback everywhere.
//
// The registry is a constant, compile-time list (no static-init registration): platform backends are tried in
// order, then the built-in one.
//
// GPU-TWIN: exempt — the built-in Motion-JPEG/PCM codec is the portable reference and test path; production
// compression runs in the platform hardware codecs, so there is no engine algorithm to port. Color conversion,
// the bulk per-pixel work of the engine, has its twin in GpuVideoColor.h.
#pragma once
#include "Mp4.h"
#include "VideoColor.h"
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::video {

enum class PixelLayout : uint8_t { Rgba8, Nv12, I420 };

// One decoded picture. Rgba8 frames use `rgba` (one little-endian R,G,B,A word per pixel, rows top-down);
// Nv12 / I420 frames use `yuv`.
struct VideoFrame {
    int64_t ptsUs = 0;
    int64_t durationUs = 0;
    int width = 0, height = 0;
    PixelLayout layout = PixelLayout::Rgba8;
    std::vector<uint32_t> rgba;
    YuvImage yuv;

    // Converts to RGBA8 in place (CPU reference path; the renderer uses GpuVideoColor instead).
    bool makeRgba();
};

struct EncodedSample {
    std::vector<uint8_t> data;
    int64_t dtsUs = 0, ptsUs = 0, durationUs = 0;
    bool sync = true;
};

class VideoDecoder {
public:
    virtual ~VideoDecoder() = default;
    virtual std::string_view backend() const = 0;
    // Feeds one sample in decode order; appends any finished frames (presentation order not guaranteed).
    virtual bool decode(std::span<const uint8_t> sample, int64_t ptsUs, int64_t durationUs, std::vector<VideoFrame>& out) = 0;
    // End of stream: drains delayed frames.
    virtual void flush(std::vector<VideoFrame>&) {}
    // Drops decoder state after a seek; the next sample is a sync sample.
    virtual void reset() {}
    // Asynchronous decoders (WebCodecs on the web): decode() only queues the sample and returns no frames;
    // pictures finished since are picked up by collect(). inFlight() counts queued samples not yet returned
    // (flush() of such a decoder only starts the drain). Synchronous decoders keep the defaults.
    virtual size_t inFlight() const { return 0; }
    virtual void collect(std::vector<VideoFrame>&) {}
};

struct VideoEncoderConfig {
    int width = 0, height = 0;
    int fpsNum = 60, fpsDen = 1;
    int bitrateKbps = 12000;     // platform encoders
    int keyframeInterval = 60;   // frames
    int quality = 85;            // built-in Motion-JPEG, 1..100
};

class VideoEncoder {
public:
    virtual ~VideoEncoder() = default;
    virtual std::string_view backend() const = 0;
    virtual Codec codec() const = 0;
    virtual bool begin(const VideoEncoderConfig& c) = 0;
    // The picture layout encode() takes without converting (platform encoders: NV12). Any layout is accepted.
    virtual PixelLayout inputLayout() const { return PixelLayout::Rgba8; }
    // Asynchronous encoders (WebCodecs): encode() only queues the picture; finished samples come from collect()
    // (finish() of such an encoder only starts the drain: keep collecting until inFlight() is 0). inFlight() counts
    // queued pictures not yet returned. Synchronous encoders keep the defaults.
    virtual size_t inFlight() const { return 0; }
    virtual void collect(std::vector<EncodedSample>&) {}
    // avcC / hvcC for the muxer once known (after begin or the first encode); empty for Motion-JPEG.
    virtual std::vector<uint8_t> codecConfig() const { return {}; }
    virtual bool encode(const VideoFrame& frame, std::vector<EncodedSample>& out) = 0;
    virtual bool finish(std::vector<EncodedSample>& out) = 0;
};

// Interleaved float PCM in [-1, 1].
struct AudioBlock {
    int64_t ptsUs = 0;
    uint32_t sampleRate = 0;
    uint16_t channels = 0;
    std::vector<float> samples;   // frames * channels
    size_t frames() const { return channels ? samples.size() / channels : 0; }
};

class AudioDecoder {
public:
    virtual ~AudioDecoder() = default;
    virtual std::string_view backend() const = 0;
    virtual bool decode(std::span<const uint8_t> sample, int64_t ptsUs, std::vector<AudioBlock>& out) = 0;
    virtual void reset() {}
};

class AudioEncoder {
public:
    virtual ~AudioEncoder() = default;
    virtual std::string_view backend() const = 0;
    virtual Codec codec() const = 0;
    virtual bool begin(uint32_t sampleRate, uint16_t channels) = 0;
    virtual std::vector<uint8_t> codecConfig() const { return {}; }
    // Frames of encoder delay at the start of the output (AAC priming, e.g. 2112 with Apple's encoder); the muxer
    // hides them with an edit list so the sound starts with the picture. Valid after begin().
    virtual uint32_t primingFrames() const { return 0; }
    // Samples are interleaved; durations in output samples are in 1/sampleRate units.
    virtual bool encode(std::span<const float> interleaved, std::vector<EncodedSample>& out) = 0;
    virtual bool finish(std::vector<EncodedSample>& out) = 0;
    // Asynchronous encoders, as VideoEncoder.
    virtual size_t inFlight() const { return 0; }
    virtual void collect(std::vector<EncodedSample>&) {}
};

// Registry entry: one backend with optional factories (nullptr = not provided by this backend).
struct CodecBackend {
    std::string_view name;
    std::unique_ptr<VideoDecoder> (*videoDecoder)(const Track&);
    std::unique_ptr<AudioDecoder> (*audioDecoder)(const Track&);
    std::unique_ptr<VideoEncoder> (*videoEncoder)(Codec);
    std::unique_ptr<AudioEncoder> (*audioEncoder)(Codec);
};

// All backends in priority order (platform backends of this build first, the built-in one last).
std::span<const CodecBackend> codecBackends();

std::unique_ptr<VideoDecoder> createVideoDecoder(const Track& track, std::string* error = nullptr);
std::unique_ptr<AudioDecoder> createAudioDecoder(const Track& track, std::string* error = nullptr);
// Codec::Unknown = best available (H.264 from a platform backend, Motion-JPEG otherwise).
std::unique_ptr<VideoEncoder> createVideoEncoder(Codec preferred = Codec::Unknown, std::string* error = nullptr);
std::unique_ptr<AudioEncoder> createAudioEncoder(Codec preferred = Codec::Unknown, std::string* error = nullptr);

} // namespace aiverse::video
