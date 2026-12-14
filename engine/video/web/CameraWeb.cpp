// REEL CameraCapture backend for browsers (CameraCapture.h): getUserMedia into a hidden <video>, each new
// picture drawn to a canvas and read back as RGBA (requestVideoFrameCallback marks new pictures where the browser
// has it, otherwise the video time). Opening is asynchronous: open() starts the request (the browser shows its
// permission prompt; best called from a user gesture) and frames appear once the stream plays; a refusal shows
// up as error(). Secure contexts only (https or localhost). The device list fills after the first
// enumerateDevices answer (labels only after permission).
//
// No GPU twin: device / system codec I/O and plane copies, under the exemption video.camera_capture (CameraCapture.h).
#include "../CameraCapture.h"

#include <emscripten/emscripten.h>

#include <cstring>

EM_JS(int, aiverse_reel_camera_open, (int width, int height, int fps, const char* device, int deviceLen), {
    var R = Module.aiverseReelCameras || (Module.aiverseReelCameras = { next: 1, cams: {} });
    var id = R.next++;
    var cam = { video: null, stream: null, frames: 0, taken: -1, lastTime: -1, error: 0, canvas: null, ctx: null };
    R.cams[id] = cam;
    if (typeof navigator === 'undefined' || !navigator.mediaDevices || !navigator.mediaDevices.getUserMedia) { cam.error = 3; return id; }
    var dev = deviceLen > 0 ? new TextDecoder().decode(HEAPU8.slice(device, device + deviceLen)) : "";
    var video = { width: { ideal: width }, height: { ideal: height } };
    if (fps > 0) video.frameRate = { ideal: fps };
    if (dev) video.deviceId = { exact: dev }; else video.facingMode = 'user';
    navigator.mediaDevices.getUserMedia({ video: video, audio: false }).then(function (stream) {
        if (!R.cams[id]) { stream.getTracks().forEach(function (t) { t.stop(); }); return; }
        var v = document.createElement('video');
        v.muted = true; v.playsInline = true; v.autoplay = true; v.srcObject = stream;
        cam.video = v; cam.stream = stream;
        if ('requestVideoFrameCallback' in v) {
            var tick = function () { cam.frames++; if (R.cams[id]) v.requestVideoFrameCallback(tick); };
            v.requestVideoFrameCallback(tick);
        }
        var p = v.play(); if (p && p.catch) p.catch(function () {});
    }).catch(function (e) {
        var n = e && e.name;
        cam.error = n === 'NotAllowedError' || n === 'SecurityError' ? 1 : n === 'NotFoundError' || n === 'OverconstrainedError' ? 2 : 3;
    });
    return id;
});

// (width << 16) | height of the playing stream, 0 while it starts, -code on error.
EM_JS(int, aiverse_reel_camera_size, (int id), {
    var R = Module.aiverseReelCameras, cam = R && R.cams[id];
    if (!cam) return -3;
    if (cam.error) return -cam.error;
    var v = cam.video;
    if (!v || v.readyState < 2 || !v.videoWidth) return 0;
    return (v.videoWidth << 16) | v.videoHeight;
});

// Copies the newest picture (RGBA, width*height*4 bytes) to dst; 1 copied, 0 nothing new.
EM_JS(int, aiverse_reel_camera_grab, (int id, uint8_t* dst, int width, int height), {
    var R = Module.aiverseReelCameras, cam = R && R.cams[id];
    if (!cam || !cam.video) return 0;
    var v = cam.video;
    var fresh = ('requestVideoFrameCallback' in v) ? cam.frames !== cam.taken : v.currentTime !== cam.lastTime;
    if (!fresh) return 0;
    cam.taken = cam.frames; cam.lastTime = v.currentTime;
    if (!cam.canvas || cam.canvas.width !== width || cam.canvas.height !== height) {
        cam.canvas = typeof OffscreenCanvas !== 'undefined' ? new OffscreenCanvas(width, height) : document.createElement('canvas');
        cam.canvas.width = width; cam.canvas.height = height;
        cam.ctx = cam.canvas.getContext('2d', { willReadFrequently: true });
    }
    cam.ctx.drawImage(v, 0, 0, width, height);
    var data = cam.ctx.getImageData(0, 0, width, height).data;
    HEAPU8.set(data, dst);
    return 1;
});

EM_JS(void, aiverse_reel_camera_close, (int id), {
    var R = Module.aiverseReelCameras, cam = R && R.cams[id];
    if (!cam) return;
    if (cam.stream) cam.stream.getTracks().forEach(function (t) { t.stop(); });
    if (cam.video) cam.video.srcObject = null;
    delete R.cams[id];
});

// Device list: starts enumerateDevices and answers from the last result. Returns the count; entry i is written as
// "deviceId\tlabel\tfacing" into dst (at most cap bytes, 0-terminated) by aiverse_reel_camera_entry.
EM_JS(int, aiverse_reel_camera_count, (), {
    var R = Module.aiverseReelCameras || (Module.aiverseReelCameras = { next: 1, cams: {} });
    if (typeof navigator !== 'undefined' && navigator.mediaDevices && navigator.mediaDevices.enumerateDevices && !R.listing) {
        R.listing = true;
        navigator.mediaDevices.enumerateDevices().then(function (list) {
            R.devices = list.filter(function (d) { return d.kind === 'videoinput'; });
            R.listing = false;
        }).catch(function () { R.listing = false; });
    }
    return R.devices ? R.devices.length : 0;
});
EM_JS(int, aiverse_reel_camera_entry, (int i, char* dst, int cap), {
    var R = Module.aiverseReelCameras, d = R && R.devices && R.devices[i];
    if (!d || cap < 1) return 0;
    var facing = "";
    try { var c = d.getCapabilities && d.getCapabilities(); if (c && c.facingMode && c.facingMode.length) facing = c.facingMode[0]; } catch (e) {}
    var bytes = new TextEncoder().encode(d.deviceId + '\t' + (d.label || 'Camera ' + (i + 1)) + '\t' + facing);
    var n = Math.min(bytes.length, cap - 1);
    HEAPU8.set(bytes.subarray(0, n), dst);
    HEAPU8[dst + n] = 0;
    return n;
});

namespace aiverse::video {
namespace {

class WebCamera final : public CameraStream {
public:
    ~WebCamera() override { if (id_) aiverse_reel_camera_close(id_); }

    bool open(std::string_view device, const CameraConfig& cfg, CameraFrameSink& sink) {
        sink_ = &sink;
        id_ = aiverse_reel_camera_open(cfg.width, cfg.height, cfg.fps, device.data(), int(device.size()));
        fps_ = cfg.fps;
        return id_ > 0;
    }
    std::string_view backend() const override { return "web"; }
    int width() const override { return w_; }
    int height() const override { return h_; }
    int fps() const override { return fps_; }

    void poll() override {
        const int size = aiverse_reel_camera_size(id_);
        if (size < 0) {
            if (!failed_) sink_->fail(size == -1 ? "camera permission not granted" : size == -2 ? "no camera matches" : "camera unavailable");
            failed_ = true;
            return;
        }
        if (size == 0) return;
        w_ = size >> 16;
        h_ = size & 0xffff;
        VideoFrame f;
        f.width = w_; f.height = h_;
        f.layout = PixelLayout::Rgba8;
        f.rgba.resize(size_t(w_) * size_t(h_));
        if (!aiverse_reel_camera_grab(id_, reinterpret_cast<uint8_t*>(f.rgba.data()), w_, h_)) return;
        f.ptsUs = int64_t(emscripten_get_now() * 1000.0);
        sink_->push(std::move(f));
    }

private:
    CameraFrameSink* sink_ = nullptr;
    int id_ = 0, w_ = 0, h_ = 0, fps_ = 0;
    bool failed_ = false;
};

} // namespace

std::vector<CameraDevice> webCameraList() {
    std::vector<CameraDevice> out;
    const int n = aiverse_reel_camera_count();
    char buf[512];
    for (int i = 0; i < n; ++i) {
        if (aiverse_reel_camera_entry(i, buf, int(sizeof(buf))) <= 0) continue;
        const std::string e(buf);
        const size_t a = e.find('\t'), b = a == std::string::npos ? a : e.find('\t', a + 1);
        if (b == std::string::npos) continue;
        CameraDevice d;
        d.id = "web:" + e.substr(0, a);
        d.name = e.substr(a + 1, b - a - 1);
        const std::string facing = e.substr(b + 1);
        d.facing = facing == "user" ? CameraFacing::Front : facing == "environment" ? CameraFacing::Back : CameraFacing::Unknown;
        d.modes.push_back({1280, 720, 30, "rgba"});   // browsers negotiate the size on open
        out.push_back(std::move(d));
    }
    return out;
}

std::unique_ptr<CameraStream> webCameraOpen(std::string_view localId, const CameraConfig& cfg, CameraFrameSink& sink, std::string* error) {
    auto cam = std::make_unique<WebCamera>();
    if (!cam->open(localId, cfg, sink)) { if (error) *error = "getUserMedia unavailable"; return nullptr; }
    return cam;
}

} // namespace aiverse::video
