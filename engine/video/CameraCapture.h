// REEL CameraCapture (docs/video.md, stage V3): live frames from a webcam or phone camera, one API on every
// platform. Backends, tried in order:
//   avfoundation  macOS / iOS (AVCaptureSession, NV12)            engine/video/apple/CameraApple.mm
//   camera2       Android (NDK ACameraManager + AImageReader)     engine/video/android/CameraAndroid.cpp
//   v4l2          Linux desktop (/dev/video*, NV12/YUYV/MJPEG)    engine/video/linux/CameraV4l2.cpp
//   web           browsers (getUserMedia, RGBA)                   engine/video/web/CameraWeb.cpp
//   file          any build: a video file played in real time as a camera ("file:<path>"; tests, headless agents)
// Device ids carry their backend: "v4l2:/dev/video0", "avfoundation:<uniqueID>", "file:videos/clip.mov".
//
//   CameraCapture cam;
//   if (platform::camera::permission() == Granted && cam.open({.device = "", .width = 1280, .height = 720}))
//       ... each frame: VideoFrame f; if (cam.latest(f)) { f.makeRgba(); use(f); }
//
// latest() never blocks: it returns the newest frame not returned before (older ones are dropped). Frames are
// NV12 (native cameras) or RGBA (web, MJPEG); VideoFrame::makeRgba / GpuVideoColor convert. Camera permission
// is asked through engine/platform/CameraPermission.h before open(); a refusal shows as an open() error.
// Presentation-side input: camera frames never enter the deterministic simulation directly.
//
// GPU-TWIN: exempt — device I/O and plane copies; colour conversion runs in VideoColor.h / GpuVideoColor.h.
#pragma once
#include "VideoCodec.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::video {

enum class CameraFacing : uint8_t { Unknown, Front, Back, External };
const char* cameraFacingName(CameraFacing f);

struct CameraMode {
    int width = 0, height = 0;
    int fps = 0;          // highest frame rate at this size, 0 = unknown
    std::string format;   // "nv12", "yuyv", "mjpeg", "rgba", "file"
};

struct CameraDevice {
    std::string id;       // "<backend>:<local id>"
    std::string name;
    CameraFacing facing = CameraFacing::Unknown;
    std::vector<CameraMode> modes;
};

struct CameraConfig {
    std::string device;   // empty = the first camera found (front camera first on phones); "file:<path>" for a clip
    int width = 1280, height = 720, fps = 30;   // wish: the closest mode the device has is used
    bool loop = true;     // file backend: start again at the end
};

// Where a backend puts its frames (any thread). Keeps only the newest frame.
class CameraFrameSink {
public:
    void push(VideoFrame&& f);
    void fail(std::string why);
    // Newest frame with a sequence number above `after`; false when none.
    bool take(VideoFrame& out, uint64_t after, uint64_t& seq);
    uint64_t count() const;
    std::string error() const;

private:
    mutable std::mutex m_;
    VideoFrame frame_;
    uint64_t seq_ = 0;
    std::string error_;
};

class CameraStream {
public:
    virtual ~CameraStream() = default;
    virtual std::string_view backend() const = 0;
    virtual int width() const = 0;
    virtual int height() const = 0;
    virtual int fps() const { return 0; }
    // Called from CameraCapture::latest on the caller's thread (backends without their own thread work here).
    virtual void poll() {}
};

struct CameraBackend {
    std::string_view name;
    std::vector<CameraDevice> (*list)();
    // `localId` is the part after "<backend>:" (empty = the backend's default camera).
    std::unique_ptr<CameraStream> (*open)(std::string_view localId, const CameraConfig& cfg, CameraFrameSink& sink, std::string* error);
};

std::span<const CameraBackend> cameraBackends();
// Every camera of every backend (file backend excluded: it has no devices to list).
std::vector<CameraDevice> listCameras();

class CameraCapture {
public:
    CameraCapture();
    ~CameraCapture();
    CameraCapture(const CameraCapture&) = delete;
    CameraCapture& operator=(const CameraCapture&) = delete;

    bool open(const CameraConfig& cfg, std::string* error = nullptr);
    void close();
    bool isOpen() const { return stream_ != nullptr; }
    // Newest frame not returned yet. False when no new frame arrived (or the camera failed: see error()).
    bool latest(VideoFrame& out);
    uint64_t framesDelivered() const;
    int width() const { return stream_ ? stream_->width() : 0; }
    int height() const { return stream_ ? stream_->height() : 0; }
    int fps() const { return stream_ ? stream_->fps() : 0; }
    std::string_view backend() const { return stream_ ? stream_->backend() : std::string_view{}; }
    const std::string& device() const { return device_; }
    std::string error() const;

private:
    std::unique_ptr<CameraFrameSink> sink_;
    std::unique_ptr<CameraStream> stream_;
    std::string device_;
    uint64_t seen_ = 0;
};

// The mode of `modes` closest to the wish (size first, then frame rate); nullptr when `modes` is empty.
const CameraMode* chooseCameraMode(std::span<const CameraMode> modes, int width, int height, int fps,
                                   std::span<const std::string_view> formatPreference = {});

// UVC webcams send Motion-JPEG frames without Huffman tables (the JPEG standard ones are implied). Returns the
// frame with the standard DHT segment inserted before the first SOS when it has none, unchanged otherwise.
std::vector<uint8_t> mjpegWithHuffmanTables(std::span<const uint8_t> jpeg);

} // namespace aiverse::video
