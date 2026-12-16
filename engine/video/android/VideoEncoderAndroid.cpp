// REEL platform encoders for Android (docs/video.md, stage V4): H.264 and AAC through the NDK AMediaCodec
// (libmediandk, API 21+). Compiled when AIVERSE_VIDEO_ANDROID is defined (CMake).
//
// Video: "video/avc" in ByteBuffer mode with COLOR_FormatYUV420SemiPlanar (NV12) input, BT.709 limited range, no
// B-frames requested. The encoder sends SPS/PPS once as a CODEC_CONFIG buffer (Annex B); they become the avcC
// (makeAvcC). Access units come as Annex B and are rewritten to 4-byte length prefixes (lengthPrefixedFromAnnexB).
// Input buffer stride / slice height come from the input format when the device reports them (API 28+), else the
// picture is packed. The codec has latency: encode() drains what is ready, finish() sends end of stream and drains.
//
// Audio: "audio/mp4a-latm" AAC-LC with 16-bit PCM input. Its CODEC_CONFIG buffer is the AudioSpecificConfig
// (makeAudioSpecificConfig until it arrives). Every access unit is 1024 frames.
//
// No GPU twin: device / system codec I/O and plane copies, under the exemption video.platform_codecs (VideoCodecPlatform.h).
#include "../CodecConfig.h"
#include "../VideoCodecPlatform.h"

#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>

#include <dlfcn.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace aiverse::video {
namespace {

constexpr int32_t kColorYuv420SemiPlanar = 21;   // NV12
constexpr int64_t kInputTimeoutUs = 5000;
constexpr int64_t kDrainTimeoutUs = 20000;
constexpr int32_t kBufferFlagKeyFrame = 1;
constexpr int32_t kBufferFlagCodecConfig = 2;
constexpr int32_t kBufferFlagEndOfStream = 4;

// AMediaCodec_getInputFormat is API 28 while the template's minSdk is 26: a direct call does not link (the NDK
// declares it only for API 28+). Looked up at run time instead; absent on older devices -> the picture is packed.
void* mediaNdk() {
    // The app library's own dependency is not in the global lookup scope on Android: ask libmediandk directly
    // (already loaded, so dlopen only takes a reference).
    static void* const handle = [] {
        void* lib = dlopen("libmediandk.so", RTLD_NOW | RTLD_NOLOAD);
        return lib ? lib : dlopen("libmediandk.so", RTLD_NOW);
    }();
    return handle;
}

template<class Fn> Fn optionalMediaFunction(const char* name) {
    void* lib = mediaNdk();
    return lib ? reinterpret_cast<Fn>(dlsym(lib, name)) : nullptr;
}

AMediaFormat* inputFormatIfAvailable(AMediaCodec* codec) {
    using Fn = AMediaFormat* (*)(AMediaCodec*);
    static const Fn fn = optionalMediaFunction<Fn>("AMediaCodec_getInputFormat");
    return fn ? fn(codec) : nullptr;
}

int32_t formatInt(AMediaFormat* f, const char* key, int32_t fallback) {
    int32_t v = 0;
    return f && AMediaFormat_getInt32(f, key, &v) ? v : fallback;
}

// One encoder AMediaCodec: queue input (draining output while no input buffer is free), drain output.
class EncoderIo {
public:
    ~EncoderIo() { close(); }
    void close() {
        if (codec_) { AMediaCodec_stop(codec_); AMediaCodec_delete(codec_); codec_ = nullptr; }
    }
    bool start(const char* mime, AMediaFormat* format) {
        close();
        codec_ = AMediaCodec_createEncoderByType(mime);
        if (!codec_) return false;
        if (AMediaCodec_configure(codec_, format, nullptr, nullptr, AMEDIACODEC_CONFIGURE_FLAG_ENCODE) != AMEDIA_OK ||
            AMediaCodec_start(codec_) != AMEDIA_OK) { close(); return false; }
        return true;
    }
    AMediaCodec* get() const { return codec_; }

    // Writes into a free input buffer through `fill(buf, capacity) -> bytes` (0 bytes + flags for end of stream).
    template <class Fill, class Drain> bool queue(int64_t ptsUs, uint32_t flags, Fill&& fill, Drain&& drain) {
        for (int attempt = 0; attempt < 200; ++attempt) {
            const ssize_t idx = AMediaCodec_dequeueInputBuffer(codec_, kInputTimeoutUs);
            if (idx >= 0) {
                size_t cap = 0;
                uint8_t* buf = AMediaCodec_getInputBuffer(codec_, size_t(idx), &cap);
                if (!buf) return false;
                const size_t n = fill(buf, cap);
                if (n == size_t(-1)) return false;
                return AMediaCodec_queueInputBuffer(codec_, size_t(idx), 0, n, uint64_t(std::max<int64_t>(ptsUs, 0)), flags) == AMEDIA_OK;
            }
            if (idx != AMEDIACODEC_INFO_TRY_AGAIN_LATER) return false;
            if (!drain(0)) return false;
        }
        return false;
    }

    // Takes finished output: `take(data, size, flags, ptsUs)`. Stops when nothing is ready within `timeoutUs`.
    template <class Take> bool drain(int64_t timeoutUs, Take&& take) {
        for (;;) {
            AMediaCodecBufferInfo info{};
            const ssize_t idx = AMediaCodec_dequeueOutputBuffer(codec_, &info, timeoutUs);
            if (idx == AMEDIACODEC_INFO_TRY_AGAIN_LATER) return true;
            if (idx == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED || idx == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) continue;
            if (idx < 0) return false;
            size_t cap = 0;
            const uint8_t* buf = AMediaCodec_getOutputBuffer(codec_, size_t(idx), &cap);
            if (buf && info.size > 0 && size_t(info.offset) + size_t(info.size) <= cap)
                take(buf + info.offset, size_t(info.size), uint32_t(info.flags), int64_t(info.presentationTimeUs));
            AMediaCodec_releaseOutputBuffer(codec_, size_t(idx), false);
            if (info.flags & kBufferFlagEndOfStream) { eos_ = true; return true; }
            timeoutUs = 0;
        }
    }
    bool eos() const { return eos_; }

private:
    AMediaCodec* codec_ = nullptr;
    bool eos_ = false;
};

class AndroidVideoEncoder final : public VideoEncoder {
public:
    std::string_view backend() const override { return "mediacodec"; }
    Codec codec() const override { return Codec::H264; }
    PixelLayout inputLayout() const override { return PixelLayout::Nv12; }

    bool begin(const VideoEncoderConfig& c) override {
        c_ = c;
        AMediaFormat* f = AMediaFormat_new();
        AMediaFormat_setString(f, AMEDIAFORMAT_KEY_MIME, "video/avc");
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_WIDTH, c.width);
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_HEIGHT, c.height);
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_COLOR_FORMAT, kColorYuv420SemiPlanar);
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_BIT_RATE, std::max(100, c.bitrateKbps) * 1000);
        const int fps = std::max(1, c.fpsNum / std::max(1, c.fpsDen));
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_FRAME_RATE, fps);
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_I_FRAME_INTERVAL, std::max(1, (c.keyframeInterval + fps / 2) / fps));
        AMediaFormat_setInt32(f, "color-standard", 1);    // COLOR_STANDARD_BT709
        AMediaFormat_setInt32(f, "color-range", 2);       // COLOR_RANGE_LIMITED
        AMediaFormat_setInt32(f, "color-transfer", 3);    // COLOR_TRANSFER_SDR_VIDEO
        AMediaFormat_setInt32(f, "max-bframes", 0);
        AMediaFormat_setInt32(f, "priority", 0);          // real time
        const bool ok = io_.start("video/avc", f);
        AMediaFormat_delete(f);
        if (!ok) return false;
        if (AMediaFormat* in = inputFormatIfAvailable(io_.get())) {   // API 28+; absent: packed
            stride_ = std::max(c.width, formatInt(in, "stride", c.width));
            slice_ = std::max(c.height, formatInt(in, "slice-height", c.height));
            AMediaFormat_delete(in);
        } else {
            stride_ = c.width; slice_ = c.height;
        }
        return true;
    }

    std::vector<uint8_t> codecConfig() const override { return ps_.empty() ? std::vector<uint8_t>{} : makeAvcC(ps_); }

    bool encode(const VideoFrame& frame, std::vector<EncodedSample>& out) override {
        if (frame.layout != PixelLayout::Nv12 || frame.width != c_.width || frame.height != c_.height) {
            VideoFrame copy = frame;
            if (copy.layout != PixelLayout::Rgba8 && !copy.makeRgba()) return false;
            YuvImage y;
            y.colorSpace = {YuvMatrix::Bt709, YuvRange::Limited};
            if (copy.width != c_.width || copy.height != c_.height || !rgbaToNv12(copy.rgba, copy.width, copy.height, y)) return false;
            copy.yuv = std::move(y);
            copy.layout = PixelLayout::Nv12;
            return encode(copy, out);
        }
        const YuvImage& yuv = frame.yuv;
        const int w = c_.width, h = c_.height;
        auto fill = [&](uint8_t* buf, size_t cap) -> size_t {
            const size_t need = size_t(stride_) * size_t(slice_) + size_t(stride_) * size_t(h / 2);
            if (cap < need) return size_t(-1);
            for (int y = 0; y < h; ++y) std::memcpy(buf + size_t(y) * size_t(stride_), &yuv.y[size_t(y) * size_t(yuv.strideY)], size_t(w));
            uint8_t* uv = buf + size_t(stride_) * size_t(slice_);
            for (int y = 0; y < h / 2; ++y) std::memcpy(uv + size_t(y) * size_t(stride_), &yuv.u[size_t(y) * size_t(yuv.strideC)], size_t(w));
            return need;
        };
        auto drain = [&](int64_t t) { return drainOut(out, t); };
        if (!io_.queue(frame.ptsUs, 0, fill, drain)) return false;
        return drainOut(out, 0);
    }

    bool finish(std::vector<EncodedSample>& out) override {
        auto drain = [&](int64_t t) { return drainOut(out, t); };
        if (!io_.queue(0, kBufferFlagEndOfStream, [](uint8_t*, size_t) -> size_t { return 0; }, drain)) return false;
        for (int i = 0; i < 250 && !io_.eos(); ++i) if (!drainOut(out, kDrainTimeoutUs)) return false;
        return io_.eos();
    }

private:
    bool drainOut(std::vector<EncodedSample>& out, int64_t timeoutUs) {
        return io_.drain(timeoutUs, [&](const uint8_t* data, size_t size, uint32_t flags, int64_t ptsUs) {
            if (flags & kBufferFlagCodecConfig) {
                ParameterSets ps;
                lengthPrefixedFromAnnexB({data, size}, &ps);
                if (!ps.empty()) ps_ = std::move(ps);
                return;
            }
            EncodedSample s;
            s.data = lengthPrefixedFromAnnexB({data, size}, ps_.empty() ? &ps_ : nullptr);
            if (s.data.empty()) return;
            s.ptsUs = s.dtsUs = ptsUs;   // no B-frames requested: decode order is presentation order
            s.durationUs = 1000000LL * std::max(1, c_.fpsDen) / std::max(1, c_.fpsNum);
            s.sync = (flags & kBufferFlagKeyFrame) != 0;
            out.push_back(std::move(s));
        });
    }

    EncoderIo io_;
    VideoEncoderConfig c_{};
    ParameterSets ps_;
    int stride_ = 0, slice_ = 0;
};

// The MP4 writer asks for priming when it opens the tracks. A device-provided
// value (including zero) wins. API 28 introduced the codec name queries.
uint32_t aacPrimingFrames(AMediaCodec* codec) {
    AMediaFormat* format = AMediaCodec_getOutputFormat(codec);
    const int32_t delay = formatInt(format, "encoder-delay", -1);
    if (format) AMediaFormat_delete(format);
    if (delay >= 0) return uint32_t(delay);

    static const auto getName = optionalMediaFunction<media_status_t (*)(AMediaCodec*, char**)>("AMediaCodec_getName");
    static const auto releaseName = optionalMediaFunction<void (*)(AMediaCodec*, char*)>("AMediaCodec_releaseName");
    char* name = nullptr;
    if (!getName || !releaseName || getName(codec, &name) != AMEDIA_OK || !name) return 0;
    // The Android software AAC-LC encoder prepends two 1024-frame access units
    // without an encoder-delay key. Do not assume the same for vendor codecs.
    const bool androidAac = std::strcmp(name, "c2.android.aac.encoder") == 0;
    releaseName(codec, name);
    return androidAac ? 2048u : 0u;
}

class AndroidAudioEncoder final : public AudioEncoder {
public:
    std::string_view backend() const override { return "mediacodec"; }
    Codec codec() const override { return Codec::Aac; }

    bool begin(uint32_t rate, uint16_t ch) override {
        rate_ = rate; channels_ = ch;
        AMediaFormat* f = AMediaFormat_new();
        AMediaFormat_setString(f, AMEDIAFORMAT_KEY_MIME, "audio/mp4a-latm");
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_SAMPLE_RATE, int32_t(rate));
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_CHANNEL_COUNT, ch);
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_AAC_PROFILE, 2);   // AAC-LC
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_BIT_RATE, ch > 1 ? 160000 : 96000);
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_MAX_INPUT_SIZE, 1024 * 2 * ch * 4);
        const bool ok = io_.start("audio/mp4a-latm", f);
        AMediaFormat_delete(f);
        priming_ = ok ? aacPrimingFrames(io_.get()) : 0;
        return ok;
    }

    uint32_t primingFrames() const override { return priming_; }

    std::vector<uint8_t> codecConfig() const override {
        return asc_.empty() ? makeAudioSpecificConfig(2, int(rate_), int(channels_)) : asc_;
    }

    bool encode(std::span<const float> in, std::vector<EncodedSample>& out) override {
        if (!channels_ || in.size() % channels_) return false;
        pcm_.reserve(pcm_.size() + in.size());
        for (float v : in) pcm_.push_back(int16_t(std::lround(std::clamp(v, -1.f, 1.f) * 32767.f)));
        size_t at = 0;
        auto drain = [&](int64_t t) { return drainOut(out, t); };
        while (pcm_.size() - at >= size_t(1024) * channels_) {
            size_t taken = 0;
            auto fill = [&](uint8_t* buf, size_t cap) -> size_t {
                const size_t frames = std::min((pcm_.size() - at) / channels_, cap / (2 * size_t(channels_)));
                taken = frames * channels_;
                std::memcpy(buf, pcm_.data() + at, taken * 2);
                return taken * 2;
            };
            if (!io_.queue(int64_t(framesIn_) * 1000000 / int64_t(rate_), 0, fill, drain) || !taken) return false;
            at += taken;
            framesIn_ += taken / channels_;
        }
        pcm_.erase(pcm_.begin(), pcm_.begin() + ptrdiff_t(at));
        return drainOut(out, 0);
    }

    bool finish(std::vector<EncodedSample>& out) override {
        auto drain = [&](int64_t t) { return drainOut(out, t); };
        const int64_t pts = int64_t(framesIn_) * 1000000 / int64_t(rate_ ? rate_ : 1);
        auto fill = [&](uint8_t* buf, size_t cap) -> size_t {
            const size_t n = std::min(pcm_.size(), cap / 2);
            std::memcpy(buf, pcm_.data(), n * 2);
            return n * 2;
        };
        if (!io_.queue(pts, kBufferFlagEndOfStream, fill, drain)) return false;
        pcm_.clear();
        for (int i = 0; i < 250 && !io_.eos(); ++i) if (!drainOut(out, kDrainTimeoutUs)) return false;
        return io_.eos();
    }

private:
    bool drainOut(std::vector<EncodedSample>& out, int64_t timeoutUs) {
        return io_.drain(timeoutUs, [&](const uint8_t* data, size_t size, uint32_t flags, int64_t ptsUs) {
            if (flags & kBufferFlagCodecConfig) { asc_.assign(data, data + size); return; }
            EncodedSample s;
            s.data.assign(data, data + size);
            s.ptsUs = s.dtsUs = ptsUs;
            s.durationUs = 1024 * 1000000LL / int64_t(rate_);
            out.push_back(std::move(s));
        });
    }

    EncoderIo io_;
    uint32_t rate_ = 0, priming_ = 0;
    uint16_t channels_ = 0;
    std::vector<int16_t> pcm_;
    uint64_t framesIn_ = 0;
    std::vector<uint8_t> asc_;
};

} // namespace

std::unique_ptr<VideoEncoder> androidVideoEncoder(Codec c) {
    if (c != Codec::H264 && c != Codec::Unknown) return nullptr;
    return std::make_unique<AndroidVideoEncoder>();
}

std::unique_ptr<AudioEncoder> androidAudioEncoder(Codec c) {
    if (c != Codec::Aac && c != Codec::Unknown) return nullptr;
    return std::make_unique<AndroidAudioEncoder>();
}

} // namespace aiverse::video
