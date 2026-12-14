// REEL codec registry and the built-in Motion-JPEG / PCM backend. See VideoCodec.h.
#include "VideoCodec.h"
#include "VideoCodecPlatform.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wcast-qual"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#endif
// Private (static) copies so this file links next to the other stb users of the engine.
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#include "../../third_party/stb/stb_image.h"
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "../../third_party/stb_image_write/stb_image_write.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace aiverse::video {

bool VideoFrame::makeRgba() {
    if (layout == PixelLayout::Rgba8) return rgba.size() >= size_t(width) * size_t(height);
    if (!yuv.valid()) return false;
    rgba.resize(size_t(yuv.width) * size_t(yuv.height));
    if (!yuvToRgba(yuv, rgba)) return false;
    width = yuv.width; height = yuv.height;
    layout = PixelLayout::Rgba8;
    yuv = YuvImage{};
    return true;
}

namespace {

// ---------------------------------------------------------------- built-in Motion-JPEG

class MjpegDecoder final : public VideoDecoder {
public:
    std::string_view backend() const override { return "builtin"; }
    bool decode(std::span<const uint8_t> sample, int64_t ptsUs, int64_t durationUs, std::vector<VideoFrame>& out) override {
        if (sample.empty() || sample.size() > size_t(std::numeric_limits<int>::max())) return false;
        int w = 0, h = 0, comp = 0;
        stbi_uc* px = stbi_load_from_memory(sample.data(), int(sample.size()), &w, &h, &comp, 4);
        if (!px) return false;
        VideoFrame f;
        f.ptsUs = ptsUs; f.durationUs = durationUs; f.width = w; f.height = h; f.layout = PixelLayout::Rgba8;
        f.rgba.resize(size_t(w) * size_t(h));
        std::memcpy(f.rgba.data(), px, f.rgba.size() * 4);
        stbi_image_free(px);
        out.push_back(std::move(f));
        return true;
    }
};

class MjpegEncoder final : public VideoEncoder {
    VideoEncoderConfig c_{};
    int64_t frame_ = 0;
public:
    std::string_view backend() const override { return "builtin"; }
    Codec codec() const override { return Codec::Mjpeg; }
    bool begin(const VideoEncoderConfig& c) override {
        if (c.width <= 0 || c.height <= 0 || c.width > 16384 || c.height > 16384 || c.fpsNum <= 0 || c.fpsDen <= 0) return false;
        c_ = c; frame_ = 0;
        return true;
    }
    bool encode(const VideoFrame& in, std::vector<EncodedSample>& out) override {
        VideoFrame f = in;
        if (!f.makeRgba() || f.width != c_.width || f.height != c_.height) return false;
        EncodedSample s;
        auto sink = [](void* ctx, void* data, int size) {
            auto* v = static_cast<std::vector<uint8_t>*>(ctx);
            v->insert(v->end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
        };
        if (!stbi_write_jpg_to_func(sink, &s.data, f.width, f.height, 4, f.rgba.data(), std::clamp(c_.quality, 1, 100))) return false;
        const int64_t fpsNum = c_.fpsNum, fpsDen = c_.fpsDen;
        s.ptsUs = s.dtsUs = in.ptsUs;
        s.durationUs = in.durationUs > 0 ? in.durationUs : (1000000 * fpsDen) / fpsNum;
        s.sync = true;
        ++frame_;
        out.push_back(std::move(s));
        return true;
    }
    bool finish(std::vector<EncodedSample>&) override { return true; }
};

// ---------------------------------------------------------------- built-in PCM

class PcmDecoder final : public AudioDecoder {
    Codec codec_;
    uint32_t rate_;
    uint16_t channels_;
public:
    PcmDecoder(Codec c, uint32_t rate, uint16_t ch) : codec_(c), rate_(rate), channels_(ch) {}
    std::string_view backend() const override { return "builtin"; }
    bool decode(std::span<const uint8_t> s, int64_t ptsUs, std::vector<AudioBlock>& out) override {
        AudioBlock b;
        b.ptsUs = ptsUs; b.sampleRate = rate_; b.channels = channels_;
        if (codec_ == Codec::PcmF32LE) {
            b.samples.resize(s.size() / 4);
            for (size_t i = 0; i < b.samples.size(); ++i) {
                const uint32_t v = uint32_t(s[i * 4]) | uint32_t(s[i * 4 + 1]) << 8 | uint32_t(s[i * 4 + 2]) << 16 | uint32_t(s[i * 4 + 3]) << 24;
                std::memcpy(&b.samples[i], &v, 4);
            }
        } else {
            const bool be = codec_ == Codec::PcmS16BE;
            b.samples.resize(s.size() / 2);
            for (size_t i = 0; i < b.samples.size(); ++i) {
                const uint16_t u = be ? uint16_t(s[i * 2] << 8 | s[i * 2 + 1]) : uint16_t(s[i * 2 + 1] << 8 | s[i * 2]);
                b.samples[i] = float(int16_t(u)) / 32768.0f;
            }
        }
        out.push_back(std::move(b));
        return true;
    }
};

class PcmEncoder final : public AudioEncoder {
    uint32_t rate_ = 0;
    uint16_t channels_ = 0;
    int64_t frames_ = 0;
public:
    std::string_view backend() const override { return "builtin"; }
    Codec codec() const override { return Codec::PcmS16LE; }
    bool begin(uint32_t rate, uint16_t ch) override {
        if (!rate || rate >= 65536 || !ch || ch > 8) return false;
        rate_ = rate; channels_ = ch; frames_ = 0;
        return true;
    }
    bool encode(std::span<const float> in, std::vector<EncodedSample>& out) override {
        if (!channels_ || in.size() % channels_) return false;
        if (in.empty()) return true;
        EncodedSample s;
        s.data.resize(in.size() * 2);
        for (size_t i = 0; i < in.size(); ++i) {
            const float v = std::isfinite(in[i]) ? std::clamp(in[i], -1.0f, 1.0f) : 0.0f;
            const int16_t q = int16_t(std::lround(v * 32767.0f));
            s.data[i * 2] = uint8_t(uint16_t(q) & 255u);
            s.data[i * 2 + 1] = uint8_t(uint16_t(q) >> 8);
        }
        const int64_t frames = int64_t(in.size() / channels_);
        s.dtsUs = s.ptsUs = frames_ * 1000000 / rate_;
        s.durationUs = frames * 1000000 / rate_;
        frames_ += frames;
        out.push_back(std::move(s));
        return true;
    }
    bool finish(std::vector<EncodedSample>&) override { return true; }
};

std::unique_ptr<VideoDecoder> builtinVideoDecoder(const Track& t) {
    if (t.codec == Codec::Mjpeg) return std::make_unique<MjpegDecoder>();
    return nullptr;
}
std::unique_ptr<AudioDecoder> builtinAudioDecoder(const Track& t) {
    if (isPcm(t.codec) && t.channels && t.sampleRate) return std::make_unique<PcmDecoder>(t.codec, t.sampleRate, t.channels);
    return nullptr;
}
std::unique_ptr<VideoEncoder> builtinVideoEncoder(Codec c) {
    if (c == Codec::Mjpeg || c == Codec::Unknown) return std::make_unique<MjpegEncoder>();
    return nullptr;
}
std::unique_ptr<AudioEncoder> builtinAudioEncoder(Codec c) {
    if (c == Codec::PcmS16LE || c == Codec::Unknown) return std::make_unique<PcmEncoder>();
    return nullptr;
}

// Platform backends first (one #if block per platform file, VideoCodecPlatform.h), the built-in one last.
constexpr CodecBackend kBackends[] = {
#if defined(__APPLE__) && defined(AIVERSE_VIDEO_APPLE)
    {"videotoolbox", &appleVideoDecoder, &appleAudioDecoder, &appleVideoEncoder, &appleAudioEncoder},
#endif
#if defined(__ANDROID__) && defined(AIVERSE_VIDEO_ANDROID)
    {"mediacodec", &androidVideoDecoder, &androidAudioDecoder, &androidVideoEncoder, &androidAudioEncoder},
#endif
#if defined(__EMSCRIPTEN__) && defined(AIVERSE_VIDEO_WEB)
    {"webcodecs", &webVideoDecoder, nullptr, &webVideoEncoder, &webAudioEncoder},
#endif
#if defined(_WIN32) && defined(AIVERSE_VIDEO_WINDOWS)
    {"mediafoundation", &windowsVideoDecoder, &windowsAudioDecoder, &windowsVideoEncoder, &windowsAudioEncoder},
#endif
    {"builtin", &builtinVideoDecoder, &builtinAudioDecoder, &builtinVideoEncoder, &builtinAudioEncoder},
};

} // namespace

std::span<const CodecBackend> codecBackends() { return kBackends; }

std::unique_ptr<VideoDecoder> createVideoDecoder(const Track& track, std::string* error) {
    for (const auto& b : codecBackends())
        if (b.videoDecoder) if (auto d = b.videoDecoder(track)) return d;
    if (error) *error = "no decoder for video codec " + std::string(codecName(track.codec)) + " (" + track.fourcc + ") in this build";
    return nullptr;
}
std::unique_ptr<AudioDecoder> createAudioDecoder(const Track& track, std::string* error) {
    for (const auto& b : codecBackends())
        if (b.audioDecoder) if (auto d = b.audioDecoder(track)) return d;
    if (error) *error = "no decoder for audio codec " + std::string(codecName(track.codec)) + " (" + track.fourcc + ") in this build";
    return nullptr;
}
std::unique_ptr<VideoEncoder> createVideoEncoder(Codec preferred, std::string* error) {
    for (const auto& b : codecBackends())
        if (b.videoEncoder) if (auto e = b.videoEncoder(preferred)) return e;
    if (error) *error = "no video encoder for " + std::string(codecName(preferred)) + " in this build";
    return nullptr;
}
std::unique_ptr<AudioEncoder> createAudioEncoder(Codec preferred, std::string* error) {
    for (const auto& b : codecBackends())
        if (b.audioEncoder) if (auto e = b.audioEncoder(preferred)) return e;
    if (error) *error = "no audio encoder for " + std::string(codecName(preferred)) + " in this build";
    return nullptr;
}

} // namespace aiverse::video
