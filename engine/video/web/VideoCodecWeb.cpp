// REEL platform backend for the web (docs/video.md, stage V3): H.264 / HEVC through the browser's WebCodecs
// VideoDecoder. Asynchronous (VideoDecoder::inFlight / collect): decode() queues an EncodedVideoChunk in its MP4
// form (the avcC / hvcC goes in as the decoder description) and returns at once; the browser finishes pictures
// between frames and collect() draws each one to a canvas and reads it back as RGBA. The colour conversion is the
// browser's (not bit-exact with VideoColor.h; tolerance only). Secure contexts only. AAC stays with the built-in
// path (web clips use PCM sound; AAC sound on the web is a later step).
//
// No GPU twin: device / system codec I/O and plane copies, under the exemption video.platform_codecs (VideoCodecPlatform.h).
#include "../CodecConfig.h"
#include "../VideoCodecPlatform.h"

#include <emscripten/emscripten.h>

EM_JS(int, aiverse_reel_vdec_open, (const char* codec, int codecLen, const uint8_t* desc, int descLen, int width, int height), {
    if (typeof VideoDecoder === "undefined") return 0;
    var R = Module.aiverseReelDecoders || (Module.aiverseReelDecoders = { next: 1, decs: {} });
    var config = {
        codec: new TextDecoder().decode(HEAPU8.slice(codec, codec + codecLen)),
        description: HEAPU8.slice(desc, desc + descLen),
        codedWidth: width, codedHeight: height, optimizeForLatency: true
    };
    var id = R.next++;
    var st = { dec: null, config: config, frames: [], inFlight: 0, error: false, canvas: null, ctx: null };
    try {
        st.dec = new VideoDecoder({
            output: function (frame) { st.frames.push(frame); st.inFlight = Math.max(0, st.inFlight - 1); },
            error: function (e) { st.error = true; console.warn("AIVERSE REEL WebCodecs: " + e); }
        });
        st.dec.configure(config);
    } catch (e) { return 0; }
    R.decs[id] = st;
    return id;
});

EM_JS(int, aiverse_reel_vdec_decode, (int id, const uint8_t* data, int len, double ptsUs, double durUs, int key), {
    var st = Module.aiverseReelDecoders.decs[id];
    if (!st || st.error || st.dec.state !== "configured") return 0;
    try {
        st.dec.decode(new EncodedVideoChunk({ type: key ? "key" : "delta", timestamp: ptsUs, duration: durUs, data: HEAPU8.slice(data, data + len) }));
        st.inFlight++;
    } catch (e) { st.error = true; return 0; }
    return 1;
});

EM_JS(void, aiverse_reel_vdec_flush, (int id), {
    var st = Module.aiverseReelDecoders.decs[id];
    if (!st || st.error) return;
    // flush() resolves once every queued picture was output; pictures that never come (dropped) stop counting.
    st.dec.flush().then(function () { st.inFlight = 0; }, function () { st.inFlight = 0; });
});

EM_JS(void, aiverse_reel_vdec_reset, (int id), {
    var st = Module.aiverseReelDecoders.decs[id];
    if (!st) return;
    st.frames.forEach(function (f) { f.close(); });
    st.frames = []; st.inFlight = 0;
    try { st.dec.reset(); st.dec.configure(st.config); st.error = false; } catch (e) { st.error = true; }
});

EM_JS(int, aiverse_reel_vdec_in_flight, (int id), {
    var st = Module.aiverseReelDecoders.decs[id];
    return st ? st.inFlight + st.frames.length : 0;
});

EM_JS(int, aiverse_reel_vdec_failed, (int id), {
    var st = Module.aiverseReelDecoders.decs[id];
    return !st || st.error ? 1 : 0;
});

// (width << 16) | height of the oldest finished picture, 0 when none.
EM_JS(int, aiverse_reel_vdec_peek, (int id), {
    var st = Module.aiverseReelDecoders.decs[id];
    if (!st || !st.frames.length) return 0;
    var f = st.frames[0];
    return (f.displayWidth << 16) | f.displayHeight;
});

// Draws the oldest picture into dst as RGBA, closes it and returns its timestamp (microseconds).
EM_JS(double, aiverse_reel_vdec_take, (int id, uint8_t* dst), {
    var st = Module.aiverseReelDecoders.decs[id];
    var f = st.frames.shift();
    var w = f.displayWidth, h = f.displayHeight;
    if (!st.canvas || st.canvas.width !== w || st.canvas.height !== h) {
        st.canvas = typeof OffscreenCanvas !== "undefined" ? new OffscreenCanvas(w, h) : document.createElement("canvas");
        st.canvas.width = w; st.canvas.height = h;
        st.ctx = st.canvas.getContext("2d", { willReadFrequently: true });
    }
    st.ctx.drawImage(f, 0, 0, w, h);
    HEAPU8.set(st.ctx.getImageData(0, 0, w, h).data, dst);
    var t = f.timestamp, d = f.duration || 0;
    f.close();
    st.lastDuration = d;
    return t;
});

EM_JS(double, aiverse_reel_vdec_last_duration, (int id), {
    var st = Module.aiverseReelDecoders.decs[id];
    return st && st.lastDuration ? st.lastDuration : 0;
});

EM_JS(void, aiverse_reel_vdec_close, (int id), {
    var R = Module.aiverseReelDecoders, st = R && R.decs[id];
    if (!st) return;
    st.frames.forEach(function (f) { f.close(); });
    try { st.dec.close(); } catch (e) {}
    delete R.decs[id];
});

namespace aiverse::video {
namespace {

class WebVideoDecoder final : public VideoDecoder {
public:
    ~WebVideoDecoder() override { if (id_) aiverse_reel_vdec_close(id_); }

    bool open(const Track& t) {
        hevc_ = t.codec == Codec::Hevc;
        if (!(hevc_ ? parseHvcC(t.codecConfig, ps_) : parseAvcC(t.codecConfig, ps_)) || ps_.empty()) return false;
        const std::string codec = codecString(t.codec, t.codecConfig);
        if (codec.empty()) return false;
        id_ = aiverse_reel_vdec_open(codec.data(), int(codec.size()), t.codecConfig.data(), int(t.codecConfig.size()), t.width, t.height);
        return id_ > 0;
    }

    std::string_view backend() const override { return "webcodecs"; }

    bool decode(std::span<const uint8_t> sample, int64_t ptsUs, int64_t durationUs, std::vector<VideoFrame>& out) override {
        collect(out);
        const bool key = isKeyframeSample(sample, ps_.nalLengthSize, hevc_);
        return aiverse_reel_vdec_decode(id_, sample.data(), int(sample.size()), double(ptsUs), double(durationUs), key ? 1 : 0) != 0;
    }

    void flush(std::vector<VideoFrame>& out) override {
        collect(out);
        aiverse_reel_vdec_flush(id_);
    }

    void reset() override { aiverse_reel_vdec_reset(id_); }

    size_t inFlight() const override {
        if (aiverse_reel_vdec_failed(id_)) return 0;   // a failed decoder never finishes: report nothing pending
        return size_t(aiverse_reel_vdec_in_flight(id_));
    }

    void collect(std::vector<VideoFrame>& out) override {
        for (int size; (size = aiverse_reel_vdec_peek(id_)) != 0;) {
            VideoFrame f;
            f.width = size >> 16;
            f.height = size & 0xffff;
            f.layout = PixelLayout::Rgba8;
            f.rgba.resize(size_t(f.width) * size_t(f.height));
            f.ptsUs = int64_t(aiverse_reel_vdec_take(id_, reinterpret_cast<uint8_t*>(f.rgba.data())));
            f.durationUs = int64_t(aiverse_reel_vdec_last_duration(id_));
            out.push_back(std::move(f));
        }
    }

private:
    int id_ = 0;
    bool hevc_ = false;
    ParameterSets ps_;
};

} // namespace

std::unique_ptr<VideoDecoder> webVideoDecoder(const Track& track) {
    if (track.codec != Codec::H264 && track.codec != Codec::Hevc) return nullptr;
    auto d = std::make_unique<WebVideoDecoder>();
    if (!d->open(track)) return nullptr;
    return d;
}

} // namespace aiverse::video
