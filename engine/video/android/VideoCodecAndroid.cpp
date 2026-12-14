// REEL platform backend for Android (docs/video.md, stage V3): H.264 / HEVC / AAC through the NDK AMediaCodec
// (libmediandk, API 21+). Compiled when AIVERSE_VIDEO_ANDROID is defined (CMake).
//
// Video: parameter sets go in csd-0 / csd-1 as Annex B (H.264: SPS in csd-0, PPS in csd-1; HEVC: VPS+SPS+PPS in
// csd-0), samples are rewritten from MP4 length prefixes to start codes. The codec works in ByteBuffer mode with
// COLOR_FormatYUV420Flexible requested; the output is read from the reported color format (NV12 / NV21 / I420),
// stride, slice height and crop rectangle. The codec has latency: frames come out several samples later, and
// VideoFrameReader keeps feeding until it has enough; flush() sends end of stream and drains the rest.
//
// Audio: "audio/mp4a-latm" with the AudioSpecificConfig in csd-0, 16-bit PCM output turned into float.
//
// No GPU twin: device / system codec I/O and plane copies, under the exemption video.platform_codecs (VideoCodecPlatform.h).
#include "../CodecConfig.h"
#include "../VideoCodecPlatform.h"

#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>

#include <algorithm>
#include <cstring>

namespace aiverse::video {
namespace {

constexpr int32_t kColorYuv420Planar = 19;          // I420
constexpr int32_t kColorYuv420SemiPlanar = 21;      // NV12
constexpr int32_t kColorYuv420PackedSemiPlanar = 39;
constexpr int32_t kColorYuv420Flexible = 0x7F420888;
constexpr int32_t kColorQcomSemiPlanar = 0x7FA30C00;   // NV12 with Qualcomm's buffer alignment
constexpr int64_t kInputTimeoutUs = 10000;
constexpr int64_t kDrainTimeoutUs = 20000;

int32_t getInt(AMediaFormat* f, const char* key, int32_t fallback) {
    int32_t v = 0;
    return AMediaFormat_getInt32(f, key, &v) ? v : fallback;
}

// Common input/output plumbing for one AMediaCodec.
class MediaCodecIo {
public:
    ~MediaCodecIo() {
        if (codec_) { AMediaCodec_stop(codec_); AMediaCodec_delete(codec_); }
    }
    bool start(const char* mime, AMediaFormat* format) {
        codec_ = AMediaCodec_createDecoderByType(mime);
        if (!codec_) return false;
        if (AMediaCodec_configure(codec_, format, nullptr, nullptr, 0) != AMEDIA_OK) return false;
        return AMediaCodec_start(codec_) == AMEDIA_OK;
    }
    // Queues one access unit; drains finished output (through `drain`) while waiting for a free input buffer.
    template <class Drain> bool queue(const uint8_t* data, size_t size, int64_t ptsUs, uint32_t flags, Drain&& drain) {
        for (int attempt = 0; attempt < 100; ++attempt) {
            const ssize_t idx = AMediaCodec_dequeueInputBuffer(codec_, kInputTimeoutUs);
            if (idx >= 0) {
                size_t cap = 0;
                uint8_t* buf = AMediaCodec_getInputBuffer(codec_, size_t(idx), &cap);
                if (!buf || cap < size) return false;
                if (size) std::memcpy(buf, data, size);
                return AMediaCodec_queueInputBuffer(codec_, size_t(idx), 0, size, uint64_t(std::max<int64_t>(ptsUs, 0)), flags) == AMEDIA_OK;
            }
            if (idx != AMEDIACODEC_INFO_TRY_AGAIN_LATER) return false;
            if (!drain(0)) return false;
        }
        return false;
    }
    void flush() { if (codec_) AMediaCodec_flush(codec_); }
    AMediaCodec* get() const { return codec_; }

private:
    AMediaCodec* codec_ = nullptr;
};

class AndroidVideoDecoder final : public VideoDecoder {
public:
    bool open(const Track& t) {
        hevc_ = t.codec == Codec::Hevc;
        if (!(hevc_ ? parseHvcC(t.codecConfig, ps_) : parseAvcC(t.codecConfig, ps_)) || ps_.empty()) return false;
        SpsInfo sps;
        if (hevc_ ? parseHevcSps(ps_.sps[0], sps) : parseH264Sps(ps_.sps[0], sps)) cs_ = colorSpaceFor(sps);
        width_ = t.width; height_ = t.height;
        AMediaFormat* f = AMediaFormat_new();
        const char* mime = hevc_ ? "video/hevc" : "video/avc";
        AMediaFormat_setString(f, AMEDIAFORMAT_KEY_MIME, mime);
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_WIDTH, t.width);
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_HEIGHT, t.height);
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_COLOR_FORMAT, kColorYuv420Flexible);
        if (hevc_) {
            const auto csd0 = annexBParameterSets(ps_);
            AMediaFormat_setBuffer(f, "csd-0", csd0.data(), csd0.size());
        } else {
            const auto csd0 = annexB(ps_.sps), csd1 = annexB(ps_.pps);
            AMediaFormat_setBuffer(f, "csd-0", csd0.data(), csd0.size());
            AMediaFormat_setBuffer(f, "csd-1", csd1.data(), csd1.size());
        }
        const bool ok = codec_.start(mime, f);
        AMediaFormat_delete(f);
        return ok;
    }

    std::string_view backend() const override { return "mediacodec"; }

    bool decode(std::span<const uint8_t> sample, int64_t ptsUs, int64_t, std::vector<VideoFrame>& out) override {
        annexB_.clear();
        if (!appendAnnexB(sample, ps_.nalLengthSize, annexB_)) return false;
        auto drain = [&](int64_t timeout) { return drainOutput(out, timeout); };
        if (!codec_.queue(annexB_.data(), annexB_.size(), ptsUs, 0, drain)) return false;
        return drainOutput(out, 0);
    }

    void flush(std::vector<VideoFrame>& out) override {
        auto drain = [&](int64_t timeout) { return drainOutput(out, timeout); };
        if (!codec_.queue(nullptr, 0, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM, drain)) return;
        for (int i = 0; i < 200 && !eos_; ++i) if (!drainOutput(out, kDrainTimeoutUs)) break;
    }

    void reset() override {
        codec_.flush();
        eos_ = false;
    }

private:
    // Takes every finished output buffer; `timeoutUs` waits for the first one. False on a codec error.
    bool drainOutput(std::vector<VideoFrame>& out, int64_t timeoutUs) {
        for (;;) {
            AMediaCodecBufferInfo info{};
            const ssize_t idx = AMediaCodec_dequeueOutputBuffer(codec_.get(), &info, timeoutUs);
            timeoutUs = 0;
            if (idx == AMEDIACODEC_INFO_TRY_AGAIN_LATER) return true;
            if (idx == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) { readFormat(); continue; }
            if (idx == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) continue;
            if (idx < 0) return false;
            if (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) eos_ = true;
            size_t cap = 0;
            const uint8_t* buf = AMediaCodec_getOutputBuffer(codec_.get(), size_t(idx), &cap);
            if (buf && info.size > 0 && size_t(info.offset) + size_t(info.size) <= cap) {
                if (!copyFrame(buf + info.offset, size_t(info.size), info.presentationTimeUs, out)) {
                    AMediaCodec_releaseOutputBuffer(codec_.get(), size_t(idx), false);
                    return false;
                }
            }
            AMediaCodec_releaseOutputBuffer(codec_.get(), size_t(idx), false);
        }
    }

    void readFormat() {
        AMediaFormat* f = AMediaCodec_getOutputFormat(codec_.get());
        if (!f) return;
        width_ = getInt(f, AMEDIAFORMAT_KEY_WIDTH, width_);
        height_ = getInt(f, AMEDIAFORMAT_KEY_HEIGHT, height_);
        stride_ = getInt(f, "stride", width_);
        slice_ = getInt(f, "slice-height", height_);
        color_ = getInt(f, AMEDIAFORMAT_KEY_COLOR_FORMAT, kColorYuv420SemiPlanar);
        cropL_ = getInt(f, "crop-left", 0);
        cropT_ = getInt(f, "crop-top", 0);
        cropR_ = getInt(f, "crop-right", width_ - 1);
        cropB_ = getInt(f, "crop-bottom", height_ - 1);
        if (stride_ < width_) stride_ = width_;
        if (slice_ < height_) slice_ = height_;
        AMediaFormat_delete(f);
    }

    bool copyFrame(const uint8_t* base, size_t size, int64_t ptsUs, std::vector<VideoFrame>& out) {
        if (stride_ == 0) readFormat();
        const int w = cropR_ - cropL_ + 1, h = cropB_ - cropT_ + 1;
        if (w <= 0 || h <= 0 || cropL_ < 0 || cropT_ < 0) return false;
        const size_t ys = size_t(stride_), yPlane = ys * size_t(slice_);
        const size_t cl = size_t(cropL_ / 2), ct = size_t(cropT_ / 2);
        if (color_ == kColorYuv420Planar) {
            const size_t cs = ys / 2, cPlane = cs * size_t((slice_ + 1) / 2);
            if (yPlane + 2 * cPlane > size) return false;
            const uint8_t* y = base + size_t(cropT_) * ys + size_t(cropL_);
            const uint8_t* u = base + yPlane + ct * cs + cl;
            const uint8_t* v = base + yPlane + cPlane + ct * cs + cl;
            out.push_back(i420Frame(w, h, cs_, y, ys, u, cs, v, cs, ptsUs));
            return true;
        }
        if (color_ == kColorYuv420SemiPlanar || color_ == kColorYuv420PackedSemiPlanar || color_ == kColorQcomSemiPlanar ||
            color_ == kColorYuv420Flexible) {
            if (yPlane + ys * size_t((h + 1) / 2) > size) return false;
            const uint8_t* y = base + size_t(cropT_) * ys + size_t(cropL_);
            const uint8_t* uv = base + yPlane + ct * ys + 2 * cl;
            out.push_back(nv12Frame(w, h, cs_, y, ys, uv, ys, ptsUs));
            return true;
        }
        return false;   // vendor tiled layouts are not readable in ByteBuffer mode
    }

    MediaCodecIo codec_;
    bool hevc_ = false;
    bool eos_ = false;
    ParameterSets ps_;
    YuvColorSpace cs_{};
    std::vector<uint8_t> annexB_;
    int width_ = 0, height_ = 0, stride_ = 0, slice_ = 0, color_ = kColorYuv420SemiPlanar;
    int cropL_ = 0, cropT_ = 0, cropR_ = -1, cropB_ = -1;
};

class AndroidAudioDecoder final : public AudioDecoder {
public:
    bool open(const Track& t) {
        AacConfig aac;
        if (!parseAudioSpecificConfig(t.codecConfig, aac)) return false;
        rate_ = uint32_t(aac.sampleRate);
        channels_ = uint16_t(aac.channels > 0 ? aac.channels : t.channels);
        if (!rate_ || !channels_) return false;
        AMediaFormat* f = AMediaFormat_new();
        AMediaFormat_setString(f, AMEDIAFORMAT_KEY_MIME, "audio/mp4a-latm");
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_SAMPLE_RATE, int32_t(rate_));
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_CHANNEL_COUNT, channels_);
        AMediaFormat_setInt32(f, "is-adts", 0);
        AMediaFormat_setBuffer(f, "csd-0", t.codecConfig.data(), t.codecConfig.size());
        const bool ok = codec_.start("audio/mp4a-latm", f);
        AMediaFormat_delete(f);
        return ok;
    }

    std::string_view backend() const override { return "mediacodec"; }

    bool decode(std::span<const uint8_t> sample, int64_t ptsUs, std::vector<AudioBlock>& out) override {
        auto drain = [&](int64_t timeout) { return drainOutput(out, timeout); };
        if (!codec_.queue(sample.data(), sample.size(), ptsUs, 0, drain)) return false;
        return drainOutput(out, 0);
    }

    void reset() override { codec_.flush(); }

private:
    bool drainOutput(std::vector<AudioBlock>& out, int64_t timeoutUs) {
        for (;;) {
            AMediaCodecBufferInfo info{};
            const ssize_t idx = AMediaCodec_dequeueOutputBuffer(codec_.get(), &info, timeoutUs);
            timeoutUs = 0;
            if (idx == AMEDIACODEC_INFO_TRY_AGAIN_LATER) return true;
            if (idx == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
                if (AMediaFormat* f = AMediaCodec_getOutputFormat(codec_.get())) {
                    rate_ = uint32_t(getInt(f, AMEDIAFORMAT_KEY_SAMPLE_RATE, int32_t(rate_)));
                    channels_ = uint16_t(getInt(f, AMEDIAFORMAT_KEY_CHANNEL_COUNT, channels_));
                    AMediaFormat_delete(f);
                }
                continue;
            }
            if (idx == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) continue;
            if (idx < 0) return false;
            size_t cap = 0;
            const uint8_t* buf = AMediaCodec_getOutputBuffer(codec_.get(), size_t(idx), &cap);
            if (buf && info.size > 0 && size_t(info.offset) + size_t(info.size) <= cap && channels_) {
                AudioBlock b;
                b.ptsUs = info.presentationTimeUs;
                b.sampleRate = rate_;
                b.channels = channels_;
                const size_t n = size_t(info.size) / 2 / channels_ * channels_;
                b.samples.resize(n);
                const uint8_t* p = buf + info.offset;
                for (size_t i = 0; i < n; ++i) {
                    int16_t s;
                    std::memcpy(&s, p + 2 * i, 2);
                    b.samples[i] = float(s) / 32768.0f;
                }
                out.push_back(std::move(b));
            }
            AMediaCodec_releaseOutputBuffer(codec_.get(), size_t(idx), false);
        }
    }

    MediaCodecIo codec_;
    uint32_t rate_ = 0;
    uint16_t channels_ = 0;
};

} // namespace

std::unique_ptr<VideoDecoder> androidVideoDecoder(const Track& track) {
    if (track.codec != Codec::H264 && track.codec != Codec::Hevc) return nullptr;
    auto d = std::make_unique<AndroidVideoDecoder>();
    if (!d->open(track)) return nullptr;
    return d;
}

std::unique_ptr<AudioDecoder> androidAudioDecoder(const Track& track) {
    if (track.codec != Codec::Aac) return nullptr;
    auto d = std::make_unique<AndroidAudioDecoder>();
    if (!d->open(track)) return nullptr;
    return d;
}

} // namespace aiverse::video
