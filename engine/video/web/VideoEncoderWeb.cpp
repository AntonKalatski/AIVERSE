// REEL platform encoders for the web (docs/video.md, stage V4b): H.264 through the browser's WebCodecs VideoEncoder
// and AAC through AudioEncoder. Both are asynchronous (VideoEncoder / AudioEncoder ::inFlight / collect): encode()
// queues the picture or the sound and returns at once; finished chunks are collected between frames. Pictures go in
// as RGBA (the browser converts to YUV, BT.709 limited for H.264); chunks come out in their MP4 form (length-prefixed
// NAL units, the avcC from the first key chunk; raw AAC frames with the AudioSpecificConfig). Realtime latency mode,
// no frame reordering, so decode time = presentation time. Secure contexts only.
//
// No GPU twin: system codec I/O, under the exemption video.platform_codecs (VideoCodecPlatform.h).
#include "../CodecConfig.h"
#include "../VideoCodecPlatform.h"

#include <emscripten/emscripten.h>

// What the browser can encode, asked once when the module loads (isConfigSupported is asynchronous): 1 yes, 0 no,
// -1 not answered yet (then the encoder is tried and a refusal falls back to the built-in codec in ClipRecorder).
// Chromium builds without proprietary codecs have no AAC encoder; some have no H.264 encoder.
EM_JS(void, aiverse_reel_enc_probe, (), {
    if (Module.aiverseReelEncSupport) return;
    var s = Module.aiverseReelEncSupport = { video: -1, audio: -1 };
    if (typeof VideoEncoder === "undefined") s.video = 0;
    else VideoEncoder.isConfigSupported({ codec: "avc1.64001f", width: 1280, height: 720, bitrate: 8000000, framerate: 30,
                                          latencyMode: "realtime", avc: { format: "avc" } })
        .then(function (r) { s.video = r.supported ? 1 : 0; }, function () { s.video = 0; });
    if (typeof AudioEncoder === "undefined") s.audio = 0;
    else AudioEncoder.isConfigSupported({ codec: "mp4a.40.2", sampleRate: 48000, numberOfChannels: 2, bitrate: 160000 })
        .then(function (r) { s.audio = r.supported ? 1 : 0; }, function () { s.audio = 0; });
});
EM_JS(int, aiverse_reel_enc_supported, (int audio), {
    var s = Module.aiverseReelEncSupport;
    return s ? (audio ? s.audio : s.video) : -1;
});
namespace {
const int kReelEncoderProbe = (aiverse_reel_enc_probe(), 0);
}

EM_JS(int, aiverse_reel_venc_open, (const char* codec, int codecLen, int width, int height, int fps, int kbps), {
    if (typeof VideoEncoder === "undefined") return 0;
    var R = Module.aiverseReelEncoders || (Module.aiverseReelEncoders = { next: 1, encs: {} });
    var id = R.next++;
    var st = { enc: null, chunks: [], inFlight: 0, error: false, config: null, frames: 0 };
    try {
        st.enc = new VideoEncoder({
            output: function (chunk, meta) {
                var data = new Uint8Array(chunk.byteLength);
                chunk.copyTo(data);
                if (meta && meta.decoderConfig && meta.decoderConfig.description)
                    st.config = new Uint8Array(meta.decoderConfig.description.buffer ? meta.decoderConfig.description.buffer : meta.decoderConfig.description).slice();
                st.chunks.push({ data: data, ts: chunk.timestamp, dur: chunk.duration || 0, key: chunk.type === "key" });
                st.inFlight = Math.max(0, st.inFlight - 1);
            },
            error: function (e) { st.error = true; console.warn("AIVERSE REEL WebCodecs encoder: " + e); }
        });
        st.enc.configure({
            codec: new TextDecoder().decode(HEAPU8.slice(codec, codec + codecLen)),
            width: width, height: height, bitrate: kbps * 1000, framerate: fps,
            latencyMode: "realtime", avc: { format: "avc" }, hardwareAcceleration: "no-preference"
        });
    } catch (e) { console.warn("AIVERSE REEL WebCodecs encoder: " + e); return 0; }
    R.encs[id] = st;
    return id;
});

// RGBA pixels -> one queued picture; key = 1 asks for a key frame.
EM_JS(int, aiverse_reel_venc_encode, (int id, const uint8_t* rgba, int width, int height, double ptsUs, double durUs, int key), {
    var st = Module.aiverseReelEncoders.encs[id];
    if (!st || st.error || st.enc.state !== "configured") return 0;
    try {
        var frame = new VideoFrame(HEAPU8.subarray(rgba, rgba + width * height * 4), {
            format: "RGBA", codedWidth: width, codedHeight: height, timestamp: ptsUs, duration: durUs,
            colorSpace: { primaries: "bt709", transfer: "bt709", matrix: "bt709", fullRange: false }
        });
        st.enc.encode(frame, { keyFrame: key !== 0 });
        frame.close();
        st.inFlight++;
    } catch (e) { st.error = true; console.warn("AIVERSE REEL WebCodecs encoder: " + e); return 0; }
    return 1;
});

EM_JS(void, aiverse_reel_venc_flush, (int id), {
    var st = Module.aiverseReelEncoders.encs[id];
    if (!st || st.error) return;
    st.enc.flush().then(function () { st.inFlight = 0; }, function () { st.inFlight = 0; st.error = true; });
});

EM_JS(int, aiverse_reel_venc_in_flight, (int id), {
    var st = Module.aiverseReelEncoders.encs[id];
    return st && !st.error ? st.inFlight : 0;
});

EM_JS(int, aiverse_reel_venc_failed, (int id), {
    var st = Module.aiverseReelEncoders.encs[id];
    return !st || st.error ? 1 : 0;
});

// Size of the oldest finished chunk (0 when none).
EM_JS(int, aiverse_reel_venc_peek, (int id), {
    var st = Module.aiverseReelEncoders.encs[id];
    return st && st.chunks.length ? st.chunks[0].data.length : 0;
});

// Copies the oldest chunk into dst; info gets [ptsUs, durationUs, key].
EM_JS(void, aiverse_reel_venc_take, (int id, uint8_t* dst, double* info), {
    var st = Module.aiverseReelEncoders.encs[id];
    var c = st.chunks.shift();
    HEAPU8.set(c.data, dst);
    HEAPF64[info >> 3] = c.ts; HEAPF64[(info >> 3) + 1] = c.dur; HEAPF64[(info >> 3) + 2] = c.key ? 1 : 0;
});

EM_JS(int, aiverse_reel_venc_config_size, (int id), {
    var st = Module.aiverseReelEncoders.encs[id];
    return st && st.config ? st.config.length : 0;
});

EM_JS(void, aiverse_reel_venc_config, (int id, uint8_t* dst), {
    HEAPU8.set(Module.aiverseReelEncoders.encs[id].config, dst);
});

EM_JS(void, aiverse_reel_venc_close, (int id), {
    var R = Module.aiverseReelEncoders, st = R && R.encs[id];
    if (!st) return;
    try { st.enc.close(); } catch (e) {}
    delete R.encs[id];
});

// ---------------------------------------------------------------- AAC

EM_JS(int, aiverse_reel_aenc_open, (int sampleRate, int channels, int kbps), {
    if (typeof AudioEncoder === "undefined") return 0;
    var R = Module.aiverseReelEncoders || (Module.aiverseReelEncoders = { next: 1, encs: {} });
    var id = R.next++;
    var st = { enc: null, chunks: [], inFlight: 0, error: false, config: null, frames: 0, rate: sampleRate, channels: channels };
    try {
        st.enc = new AudioEncoder({
            output: function (chunk, meta) {
                var data = new Uint8Array(chunk.byteLength);
                chunk.copyTo(data);
                if (meta && meta.decoderConfig && meta.decoderConfig.description)
                    st.config = new Uint8Array(meta.decoderConfig.description.buffer ? meta.decoderConfig.description.buffer : meta.decoderConfig.description).slice();
                st.chunks.push({ data: data, ts: chunk.timestamp, dur: chunk.duration || 0, key: true });
                st.inFlight = 0;
            },
            error: function (e) { st.error = true; console.warn("AIVERSE REEL WebCodecs audio encoder: " + e); }
        });
        st.enc.configure({ codec: "mp4a.40.2", sampleRate: sampleRate, numberOfChannels: channels, bitrate: kbps * 1000 });
    } catch (e) { console.warn("AIVERSE REEL WebCodecs audio encoder: " + e); return 0; }
    R.encs[id] = st;
    return id;
});

// Interleaved float samples (frames * channels) at the running sample count.
EM_JS(int, aiverse_reel_aenc_encode, (int id, const float* pcm, int frames), {
    var st = Module.aiverseReelEncoders.encs[id];
    if (!st || st.error || st.enc.state !== "configured") return 0;
    try {
        var n = frames * st.channels;
        var data = new AudioData({
            format: "f32", sampleRate: st.rate, numberOfFrames: frames, numberOfChannels: st.channels,
            timestamp: Math.round(st.frames * 1e6 / st.rate), data: HEAPF32.slice(pcm >> 2, (pcm >> 2) + n)
        });
        st.enc.encode(data);
        data.close();
        st.frames += frames;
        st.inFlight = 1;
    } catch (e) { st.error = true; console.warn("AIVERSE REEL WebCodecs audio encoder: " + e); return 0; }
    return 1;
});

EM_JS(void, aiverse_reel_aenc_flush, (int id), {
    var st = Module.aiverseReelEncoders.encs[id];
    if (!st || st.error) return;
    st.inFlight = 1;
    st.enc.flush().then(function () { st.inFlight = 0; }, function () { st.inFlight = 0; st.error = true; });
});

namespace aiverse::video {
namespace {

// H.264 profile/level for the size: High, level 3.1 up to 1280x720@30, 4.0 up to 1920x1080@30, 5.1 above.
std::string avcCodecFor(int w, int h, int fps) {
    const int64_t mbs = int64_t((w + 15) / 16) * int64_t((h + 15) / 16) * std::max(1, fps);
    const char* level = mbs <= 108000 ? "1f" : mbs <= 245760 ? "28" : "33";
    return std::string("avc1.6400") + level;
}

class WebVideoEncoder final : public VideoEncoder {
public:
    ~WebVideoEncoder() override { if (id_) aiverse_reel_venc_close(id_); }
    std::string_view backend() const override { return "webcodecs"; }
    Codec codec() const override { return Codec::H264; }
    bool begin(const VideoEncoderConfig& c) override {
        if (id_) aiverse_reel_venc_close(id_);
        c_ = c; frame_ = 0; lastKeyUs_ = INT64_MIN;
        const std::string codec = avcCodecFor(c.width, c.height, c.fpsNum / std::max(1, c.fpsDen));
        id_ = aiverse_reel_venc_open(codec.data(), int(codec.size()), c.width, c.height, std::max(1, c.fpsNum / std::max(1, c.fpsDen)),
                                     std::max(100, c.bitrateKbps));
        return id_ > 0;
    }
    std::vector<uint8_t> codecConfig() const override {
        std::vector<uint8_t> cfg(size_t(aiverse_reel_venc_config_size(id_)));
        if (!cfg.empty()) aiverse_reel_venc_config(id_, cfg.data());
        return cfg;
    }
    bool encode(const VideoFrame& in, std::vector<EncodedSample>& out) override {
        collect(out);
        VideoFrame f = in;
        if (!f.makeRgba() || f.width != c_.width || f.height != c_.height) return false;
        // A key picture every keyframeInterval pictures or every keyframeInterval / fps seconds, whichever comes
        // first: a slow game (fewer frames than fps) still gets one in time (instant replay cuts at them).
        const int64_t keyUs = int64_t(std::max(1, c_.keyframeInterval)) * 1000000 * std::max(1, c_.fpsDen) / std::max(1, c_.fpsNum);
        const bool key = frame_ % std::max(1, c_.keyframeInterval) == 0 || lastKeyUs_ == INT64_MIN || in.ptsUs - lastKeyUs_ >= keyUs;
        if (key) { lastKeyUs_ = in.ptsUs; frame_ = 0; }
        ++frame_;
        return aiverse_reel_venc_encode(id_, reinterpret_cast<const uint8_t*>(f.rgba.data()), f.width, f.height, double(in.ptsUs),
                                        double(in.durationUs), key ? 1 : 0) != 0;
    }
    bool finish(std::vector<EncodedSample>& out) override {
        collect(out);
        aiverse_reel_venc_flush(id_);
        return !aiverse_reel_venc_failed(id_);
    }
    size_t inFlight() const override { return size_t(aiverse_reel_venc_in_flight(id_)); }
    void collect(std::vector<EncodedSample>& out) override {
        for (int n; (n = aiverse_reel_venc_peek(id_)) != 0;) {
            EncodedSample s;
            s.data.resize(size_t(n));
            double info[3] = {0, 0, 0};
            aiverse_reel_venc_take(id_, s.data.data(), info);
            s.ptsUs = s.dtsUs = int64_t(info[0]);
            s.durationUs = int64_t(info[1]);
            s.sync = info[2] != 0;
            out.push_back(std::move(s));
        }
    }
private:
    int id_ = 0;
    VideoEncoderConfig c_{};
    int64_t frame_ = 0;
    int64_t lastKeyUs_ = INT64_MIN;
};

class WebAudioEncoder final : public AudioEncoder {
public:
    ~WebAudioEncoder() override { if (id_) aiverse_reel_venc_close(id_); }
    std::string_view backend() const override { return "webcodecs"; }
    Codec codec() const override { return Codec::Aac; }
    bool begin(uint32_t rate, uint16_t ch) override {
        if (id_) aiverse_reel_venc_close(id_);
        rate_ = rate; channels_ = ch;
        id_ = aiverse_reel_aenc_open(int(rate), int(ch), ch > 1 ? 160 : 96);
        return id_ > 0;
    }
    // Known before the first output: AAC-LC at this rate and channel count (the browser's own replaces it).
    std::vector<uint8_t> codecConfig() const override {
        std::vector<uint8_t> cfg(size_t(aiverse_reel_venc_config_size(id_)));
        if (!cfg.empty()) aiverse_reel_venc_config(id_, cfg.data());
        else cfg = makeAudioSpecificConfig(2, int(rate_), int(channels_));
        return cfg;
    }
    bool encode(std::span<const float> in, std::vector<EncodedSample>& out) override {
        collect(out);
        if (!channels_ || in.size() % channels_ || aiverse_reel_venc_failed(id_)) return false;
        if (in.empty()) return true;
        return aiverse_reel_aenc_encode(id_, in.data(), int(in.size() / channels_)) != 0;
    }
    bool finish(std::vector<EncodedSample>& out) override {
        collect(out);
        aiverse_reel_aenc_flush(id_);
        return !aiverse_reel_venc_failed(id_);
    }
    size_t inFlight() const override { return size_t(aiverse_reel_venc_in_flight(id_)); }
    void collect(std::vector<EncodedSample>& out) override {
        for (int n; (n = aiverse_reel_venc_peek(id_)) != 0;) {
            EncodedSample s;
            s.data.resize(size_t(n));
            double info[3] = {0, 0, 0};
            aiverse_reel_venc_take(id_, s.data.data(), info);
            s.ptsUs = s.dtsUs = int64_t(info[0]);
            s.durationUs = int64_t(info[1]);
            out.push_back(std::move(s));
        }
    }
private:
    int id_ = 0;
    uint32_t rate_ = 0;
    uint16_t channels_ = 0;
};

} // namespace

std::unique_ptr<VideoEncoder> webVideoEncoder(Codec c) {
    if (c != Codec::H264 && c != Codec::Unknown) return nullptr;
    (void)kReelEncoderProbe;
    aiverse_reel_enc_probe();
    if (aiverse_reel_enc_supported(0) == 0) return nullptr;
    return std::make_unique<WebVideoEncoder>();
}

std::unique_ptr<AudioEncoder> webAudioEncoder(Codec c) {
    if (c != Codec::Aac && c != Codec::Unknown) return nullptr;
    aiverse_reel_enc_probe();
    if (aiverse_reel_enc_supported(1) == 0) return nullptr;
    return std::make_unique<WebAudioEncoder>();
}

} // namespace aiverse::video
