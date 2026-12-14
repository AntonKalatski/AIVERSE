// REEL CameraCapture core (CameraCapture.h): frame slot, backend registry, mode choice, the file backend and the
// Motion-JPEG Huffman fix-up shared by webcam backends.
#include "CameraCapture.h"
#include "VideoFrameReader.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>

namespace aiverse::video {

#if defined(__APPLE__) && defined(AIVERSE_VIDEO_APPLE)
std::vector<CameraDevice> appleCameraList();
std::unique_ptr<CameraStream> appleCameraOpen(std::string_view, const CameraConfig&, CameraFrameSink&, std::string*);
#endif
#if defined(__ANDROID__) && defined(AIVERSE_VIDEO_ANDROID)
std::vector<CameraDevice> androidCameraList();
std::unique_ptr<CameraStream> androidCameraOpen(std::string_view, const CameraConfig&, CameraFrameSink&, std::string*);
#endif
#if defined(AIVERSE_CAMERA_V4L2)
std::vector<CameraDevice> v4l2CameraList();
std::unique_ptr<CameraStream> v4l2CameraOpen(std::string_view, const CameraConfig&, CameraFrameSink&, std::string*);
#endif
#if defined(__EMSCRIPTEN__)
std::vector<CameraDevice> webCameraList();
std::unique_ptr<CameraStream> webCameraOpen(std::string_view, const CameraConfig&, CameraFrameSink&, std::string*);
#endif

const char* cameraFacingName(CameraFacing f) {
    switch (f) {
    case CameraFacing::Front: return "front";
    case CameraFacing::Back: return "back";
    case CameraFacing::External: return "external";
    case CameraFacing::Unknown: break;
    }
    return "unknown";
}

// ---- frame slot

void CameraFrameSink::push(VideoFrame&& f) {
    std::lock_guard lock(m_);
    frame_ = std::move(f);
    ++seq_;
}
void CameraFrameSink::fail(std::string why) {
    std::lock_guard lock(m_);
    error_ = std::move(why);
}
bool CameraFrameSink::take(VideoFrame& out, uint64_t after, uint64_t& seq) {
    std::lock_guard lock(m_);
    if (seq_ <= after) return false;
    out = std::move(frame_);
    frame_ = {};
    seq = seq_;
    return true;
}
uint64_t CameraFrameSink::count() const {
    std::lock_guard lock(m_);
    return seq_;
}
std::string CameraFrameSink::error() const {
    std::lock_guard lock(m_);
    return error_;
}

// ---- file backend: a clip played in real time (wall clock), looping

namespace {

class FileCamera final : public CameraStream {
public:
    bool open(std::string_view path, const CameraConfig& cfg, CameraFrameSink& sink, std::string* error) {
        path_ = std::string(path);
        loop_ = cfg.loop;
        sink_ = &sink;
        if (!reader_.open(path_, error)) return false;
        w_ = reader_.width();
        h_ = reader_.height();
        const Track* t = reader_.videoTrack();
        if (t && t->samples.size() > 1 && reader_.durationUs() > 0)
            fps_ = int((int64_t(t->samples.size()) * 1000000 + reader_.durationUs() / 2) / reader_.durationUs());
        start_ = std::chrono::steady_clock::now();
        return true;
    }
    std::string_view backend() const override { return "file"; }
    int width() const override { return w_; }
    int height() const override { return h_; }
    int fps() const override { return fps_; }

    void poll() override {
        const int64_t now = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start_).count();
        // Decode up to the clock; only the newest picture is handed over.
        bool got = false;
        for (int guard = 0; guard < 240; ++guard) {
            if (!have_) {
                if (!reader_.next(next_, false)) {
                    if (reader_.waiting()) break;   // asynchronous decoder: the picture comes on a later poll
                    if (!reader_.error().empty()) { sink_->fail(reader_.error()); break; }
                    if (!loop_ || reader_.durationUs() <= 0 || !reader_.seek(0)) break;   // end: hand over the last one
                    base_ += reader_.durationUs();
                    continue;
                }
                have_ = true;
            }
            if (base_ + next_.ptsUs > now) break;
            pending_ = std::move(next_);
            pending_.ptsUs += base_;
            have_ = false;
            got = true;
        }
        if (got) sink_->push(std::move(pending_));
    }

private:
    std::string path_;
    bool loop_ = true;
    CameraFrameSink* sink_ = nullptr;
    VideoFrameReader reader_;
    VideoFrame next_, pending_;
    bool have_ = false;
    int64_t base_ = 0;
    int w_ = 0, h_ = 0, fps_ = 0;
    std::chrono::steady_clock::time_point start_;
};

std::vector<CameraDevice> fileCameraList() { return {}; }
std::unique_ptr<CameraStream> fileCameraOpen(std::string_view path, const CameraConfig& cfg, CameraFrameSink& sink, std::string* error) {
    if (path.empty()) { if (error) *error = "file camera needs a path: file:<video>"; return nullptr; }
    auto cam = std::make_unique<FileCamera>();
    if (!cam->open(path, cfg, sink, error)) return nullptr;
    return cam;
}

constexpr CameraBackend kCameraBackends[] = {
#if defined(__APPLE__) && defined(AIVERSE_VIDEO_APPLE)
    {"avfoundation", &appleCameraList, &appleCameraOpen},
#endif
#if defined(__ANDROID__) && defined(AIVERSE_VIDEO_ANDROID)
    {"camera2", &androidCameraList, &androidCameraOpen},
#endif
#if defined(AIVERSE_CAMERA_V4L2)
    {"v4l2", &v4l2CameraList, &v4l2CameraOpen},
#endif
#if defined(__EMSCRIPTEN__)
    {"web", &webCameraList, &webCameraOpen},
#endif
    {"file", &fileCameraList, &fileCameraOpen},
};

// Standard JPEG Huffman tables (ITU-T T.81 Annex K.3: DC/AC luminance and chrominance), DHT payload.
constexpr uint8_t kStandardDht[] = {
    0x00, 0x00, 0x01, 0x05, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
    0x07, 0x08, 0x09, 0x0a, 0x0b, 0x01, 0x00, 0x03, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x10, 0x00, 0x02, 0x01, 0x03, 0x03, 0x02, 0x04, 0x03, 0x05, 0x05, 0x04, 0x04, 0x00,
    0x00, 0x01, 0x7d, 0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81,
    0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25,
    0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56,
    0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86,
    0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3,
    0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9,
    0xda, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0x11, 0x00, 0x02,
    0x01, 0x02, 0x04, 0x04, 0x03, 0x04, 0x07, 0x05, 0x04, 0x04, 0x00, 0x01, 0x02, 0x77, 0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06,
    0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15, 0x62,
    0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a,
    0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a,
    0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98,
    0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5,
    0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2,
    0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa,
};

} // namespace

std::span<const CameraBackend> cameraBackends() { return kCameraBackends; }

std::vector<CameraDevice> listCameras() {
    std::vector<CameraDevice> all;
    for (const auto& b : cameraBackends()) {
        auto list = b.list();
        all.insert(all.end(), std::make_move_iterator(list.begin()), std::make_move_iterator(list.end()));
    }
    return all;
}

const CameraMode* chooseCameraMode(std::span<const CameraMode> modes, int width, int height, int fps,
                                   std::span<const std::string_view> formatPreference) {
    const CameraMode* best = nullptr;
    int64_t bestScore = 0;
    for (const auto& m : modes) {
        // Size distance in pixels (area and aspect), then missing frame rate, then format order.
        const int64_t dw = std::abs(m.width - width), dh = std::abs(m.height - height);
        int64_t score = (dw + dh) * 1000;
        if (fps > 0 && m.fps > 0 && m.fps < fps) score += int64_t(fps - m.fps) * 400;
        int64_t rank = int64_t(formatPreference.size());
        for (size_t i = 0; i < formatPreference.size(); ++i) if (formatPreference[i] == m.format) rank = int64_t(i);
        score += rank;
        if (!best || score < bestScore) { best = &m; bestScore = score; }
    }
    return best;
}

std::vector<uint8_t> mjpegWithHuffmanTables(std::span<const uint8_t> jpeg) {
    std::vector<uint8_t> out(jpeg.begin(), jpeg.end());
    if (jpeg.size() < 4 || jpeg[0] != 0xff || jpeg[1] != 0xd8) return out;
    size_t i = 2;
    while (i + 4 <= jpeg.size()) {
        if (jpeg[i] != 0xff) return out;   // not a marker: leave the frame as it is
        const uint8_t marker = jpeg[i + 1];
        if (marker == 0xff) { ++i; continue; }   // fill byte
        if (marker == 0xc4) return out;          // has its own tables
        if (marker == 0xda) {                     // first scan without tables: insert the standard ones
            const size_t len = sizeof(kStandardDht) + 2;
            const uint8_t seg[4] = {0xff, 0xc4, uint8_t(len >> 8), uint8_t(len)};
            out.insert(out.begin() + std::ptrdiff_t(i), std::begin(kStandardDht), std::end(kStandardDht));
            out.insert(out.begin() + std::ptrdiff_t(i), std::begin(seg), std::end(seg));
            return out;
        }
        if (marker == 0xd9) return out;
        if (marker >= 0xd0 && marker <= 0xd7) { i += 2; continue; }
        const size_t segLen = size_t(jpeg[i + 2]) << 8 | jpeg[i + 3];
        if (segLen < 2) return out;
        i += 2 + segLen;
    }
    return out;
}

// ---- CameraCapture

CameraCapture::CameraCapture() : sink_(std::make_unique<CameraFrameSink>()) {}
CameraCapture::~CameraCapture() { close(); }

bool CameraCapture::open(const CameraConfig& cfg, std::string* error) {
    close();
    sink_ = std::make_unique<CameraFrameSink>();
    seen_ = 0;
    std::string err;
    auto tryBackend = [&](const CameraBackend& b, std::string_view localId) {
        stream_ = b.open(localId, cfg, *sink_, &err);
        if (stream_) device_ = std::string(b.name) + ":" + std::string(localId);
        return stream_ != nullptr;
    };
    if (!cfg.device.empty()) {
        const size_t colon = cfg.device.find(':');
        const std::string_view name = std::string_view(cfg.device).substr(0, colon);
        const std::string_view local = colon == std::string::npos ? std::string_view{} : std::string_view(cfg.device).substr(colon + 1);
        for (const auto& b : cameraBackends())
            if (b.name == name) { if (tryBackend(b, local)) return true; break; }
        if (err.empty()) err = "no camera backend '" + std::string(name) + "' in this build";
    } else {
        for (const auto& b : cameraBackends()) {
            if (b.name == "file") continue;
            const auto devices = b.list();
            // Browsers list devices only after an asynchronous answer: the web backend opens its default camera.
            if (devices.empty() && b.name != "web") continue;
            const std::string id = devices.empty() ? std::string{} : devices.front().id;
            const size_t colon = id.find(':');
            if (tryBackend(b, colon == std::string::npos ? std::string_view{} : std::string_view(id).substr(colon + 1))) return true;
        }
        if (err.empty()) err = "no camera found";
    }
    if (error) *error = err;
    return false;
}

void CameraCapture::close() {
    stream_.reset();   // backends stop their threads / sessions before the sink goes
    device_.clear();
}

bool CameraCapture::latest(VideoFrame& out) {
    if (!stream_) return false;
    stream_->poll();
    uint64_t seq = 0;
    if (!sink_->take(out, seen_, seq)) return false;
    seen_ = seq;
    return true;
}

uint64_t CameraCapture::framesDelivered() const { return sink_ ? sink_->count() : 0; }
std::string CameraCapture::error() const { return sink_ ? sink_->error() : std::string{}; }

} // namespace aiverse::video
