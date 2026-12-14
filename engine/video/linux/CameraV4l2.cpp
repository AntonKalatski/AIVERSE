// REEL CameraCapture backend for Linux desktops (CameraCapture.h): Video4Linux2 with memory-mapped streaming.
// Lists /dev/video* nodes that capture video (metadata nodes are skipped), picks the mode closest to the wish
// among NV12, YUYV and Motion-JPEG (MJPEG frames get the standard Huffman tables when the webcam leaves them out,
// then go through the built-in decoder), and runs one capture thread that keeps only the newest frame.
//
// No GPU twin: device / system codec I/O and plane copies, under the exemption video.camera_capture (CameraCapture.h).
#include "../CameraCapture.h"
#include "../VideoCodecPlatform.h"

#include <linux/videodev2.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <thread>

namespace aiverse::video {
namespace {

int xioctl(int fd, unsigned long req, void* arg) {
    int r;
    do r = ioctl(fd, req, arg); while (r == -1 && errno == EINTR);
    return r;
}

const char* formatName(uint32_t f) {
    switch (f) {
    case V4L2_PIX_FMT_NV12: return "nv12";
    case V4L2_PIX_FMT_YUYV: return "yuyv";
    case V4L2_PIX_FMT_MJPEG: return "mjpeg";
    default: return nullptr;
    }
}

uint32_t formatCode(std::string_view name) {
    if (name == "nv12") return V4L2_PIX_FMT_NV12;
    if (name == "yuyv") return V4L2_PIX_FMT_YUYV;
    return V4L2_PIX_FMT_MJPEG;
}

bool isCaptureNode(int fd, std::string& name) {
    v4l2_capability cap{};
    if (xioctl(fd, VIDIOC_QUERYCAP, &cap) < 0) return false;
    const uint32_t caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
    if (!(caps & V4L2_CAP_VIDEO_CAPTURE) || !(caps & V4L2_CAP_STREAMING)) return false;
    name = reinterpret_cast<const char*>(cap.card);
    return true;
}

std::vector<CameraMode> enumerateModes(int fd) {
    std::vector<CameraMode> modes;
    v4l2_fmtdesc fd_{};
    fd_.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    for (fd_.index = 0; xioctl(fd, VIDIOC_ENUM_FMT, &fd_) == 0; ++fd_.index) {
        const char* fmt = formatName(fd_.pixelformat);
        if (!fmt) continue;
        v4l2_frmsizeenum fs{};
        fs.pixel_format = fd_.pixelformat;
        for (fs.index = 0; xioctl(fd, VIDIOC_ENUM_FRAMESIZES, &fs) == 0; ++fs.index) {
            if (fs.type != V4L2_FRMSIZE_TYPE_DISCRETE) {   // stepwise: offer the largest size
                modes.push_back({int(fs.stepwise.max_width), int(fs.stepwise.max_height), 0, fmt});
                break;
            }
            CameraMode m{int(fs.discrete.width), int(fs.discrete.height), 0, fmt};
            v4l2_frmivalenum fi{};
            fi.pixel_format = fd_.pixelformat;
            fi.width = fs.discrete.width;
            fi.height = fs.discrete.height;
            for (fi.index = 0; xioctl(fd, VIDIOC_ENUM_FRAMEINTERVALS, &fi) == 0; ++fi.index)
                if (fi.type == V4L2_FRMIVAL_TYPE_DISCRETE && fi.discrete.numerator)
                    m.fps = std::max(m.fps, int(fi.discrete.denominator / fi.discrete.numerator));
            modes.push_back(m);
        }
    }
    return modes;
}

class V4l2Camera final : public CameraStream {
public:
    ~V4l2Camera() override {
        stop_ = true;
        if (thread_.joinable()) thread_.join();
        if (fd_ >= 0) {
            v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            xioctl(fd_, VIDIOC_STREAMOFF, &type);
        }
        for (auto& b : buffers_) if (b.data) munmap(b.data, b.size);
        if (fd_ >= 0) ::close(fd_);
    }

    bool open(const std::string& path, const CameraConfig& cfg, CameraFrameSink& sink, std::string* error) {
        auto fail = [&](const std::string& why) { if (error) *error = path + ": " + why; return false; };
        sink_ = &sink;
        fd_ = ::open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd_ < 0) return fail(std::strerror(errno));
        std::string name;
        if (!isCaptureNode(fd_, name)) return fail("not a video capture device");
        const auto modes = enumerateModes(fd_);
        static constexpr std::string_view kPreference[] = {"nv12", "yuyv", "mjpeg"};
        const CameraMode* mode = chooseCameraMode(modes, cfg.width, cfg.height, cfg.fps, kPreference);
        if (!mode) return fail("no NV12, YUYV or Motion-JPEG mode");
        v4l2_format f{};
        f.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        f.fmt.pix.width = uint32_t(mode->width);
        f.fmt.pix.height = uint32_t(mode->height);
        f.fmt.pix.pixelformat = formatCode(mode->format);
        f.fmt.pix.field = V4L2_FIELD_NONE;
        if (xioctl(fd_, VIDIOC_S_FMT, &f) < 0) return fail(std::string("VIDIOC_S_FMT: ") + std::strerror(errno));
        format_ = f.fmt.pix.pixelformat;
        w_ = int(f.fmt.pix.width);
        h_ = int(f.fmt.pix.height);
        stride_ = f.fmt.pix.bytesperline ? f.fmt.pix.bytesperline : uint32_t(w_) * (format_ == V4L2_PIX_FMT_YUYV ? 2 : 1);
        if (!formatName(format_)) return fail("driver switched to an unsupported pixel format");
        cs_.matrix = h_ > 576 ? YuvMatrix::Bt709 : YuvMatrix::Bt601;
        cs_.range = f.fmt.pix.quantization == V4L2_QUANTIZATION_FULL_RANGE ? YuvRange::Full : YuvRange::Limited;
        if (cfg.fps > 0) {
            v4l2_streamparm p{};
            p.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            p.parm.capture.timeperframe = {1, uint32_t(cfg.fps)};
            if (xioctl(fd_, VIDIOC_S_PARM, &p) == 0 && p.parm.capture.timeperframe.numerator)
                fps_ = int(p.parm.capture.timeperframe.denominator / p.parm.capture.timeperframe.numerator);
        }
        if (format_ == V4L2_PIX_FMT_MJPEG) {
            Track t;
            t.kind = TrackKind::Video;
            t.codec = Codec::Mjpeg;
            t.width = uint16_t(w_);
            t.height = uint16_t(h_);
            jpeg_ = createVideoDecoder(t, error);
            if (!jpeg_) return false;
        }
        v4l2_requestbuffers req{};
        req.count = 4;
        req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        req.memory = V4L2_MEMORY_MMAP;
        if (xioctl(fd_, VIDIOC_REQBUFS, &req) < 0 || req.count < 2) return fail("cannot allocate capture buffers");
        buffers_.resize(req.count);
        for (uint32_t i = 0; i < req.count; ++i) {
            v4l2_buffer b{};
            b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            b.memory = V4L2_MEMORY_MMAP;
            b.index = i;
            if (xioctl(fd_, VIDIOC_QUERYBUF, &b) < 0) return fail("VIDIOC_QUERYBUF");
            void* p = mmap(nullptr, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, b.m.offset);
            if (p == MAP_FAILED) return fail("mmap");
            buffers_[i] = {p, b.length};
            if (xioctl(fd_, VIDIOC_QBUF, &b) < 0) return fail("VIDIOC_QBUF");
        }
        v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        if (xioctl(fd_, VIDIOC_STREAMON, &type) < 0) return fail(std::string("VIDIOC_STREAMON: ") + std::strerror(errno));
        thread_ = std::thread([this] { run(); });
        return true;
    }

    std::string_view backend() const override { return "v4l2"; }
    int width() const override { return w_; }
    int height() const override { return h_; }
    int fps() const override { return fps_; }

private:
    struct Buffer { void* data = nullptr; size_t size = 0; };

    void run() {
        while (!stop_) {
            pollfd p{fd_, POLLIN, 0};
            const int r = ::poll(&p, 1, 100);
            if (r < 0 && errno != EINTR) { sink_->fail(std::string("poll: ") + std::strerror(errno)); return; }
            if (r <= 0) continue;
            v4l2_buffer b{};
            b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            b.memory = V4L2_MEMORY_MMAP;
            if (xioctl(fd_, VIDIOC_DQBUF, &b) < 0) {
                if (errno == EAGAIN) continue;
                sink_->fail(std::string("VIDIOC_DQBUF: ") + std::strerror(errno));   // unplugged
                return;
            }
            if (!(b.flags & V4L2_BUF_FLAG_ERROR) && b.index < buffers_.size() && b.bytesused > 0)
                deliver(static_cast<const uint8_t*>(buffers_[b.index].data), b.bytesused,
                        int64_t(b.timestamp.tv_sec) * 1000000 + b.timestamp.tv_usec);
            xioctl(fd_, VIDIOC_QBUF, &b);
        }
    }

    void deliver(const uint8_t* data, size_t size, int64_t us) {
        if (format_ == V4L2_PIX_FMT_YUYV) {
            if (size < size_t(stride_) * size_t(h_)) return;
            sink_->push(yuyvFrame(w_, h_, cs_, data, stride_, us));
        } else if (format_ == V4L2_PIX_FMT_NV12) {
            const size_t plane = size_t(stride_) * size_t(h_);
            if (size < plane + size_t(stride_) * size_t((h_ + 1) / 2)) return;
            sink_->push(nv12Frame(w_, h_, cs_, data, stride_, data + plane, stride_, us));
        } else {
            const auto jpeg = mjpegWithHuffmanTables({data, size});
            frames_.clear();
            jpeg_->reset();
            if (jpeg_->decode(jpeg, us, 0, frames_) && !frames_.empty()) sink_->push(std::move(frames_.back()));
        }
    }

    CameraFrameSink* sink_ = nullptr;
    int fd_ = -1;
    uint32_t format_ = 0, stride_ = 0;
    int w_ = 0, h_ = 0, fps_ = 0;
    YuvColorSpace cs_{};
    std::vector<Buffer> buffers_;
    std::unique_ptr<VideoDecoder> jpeg_;
    std::vector<VideoFrame> frames_;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

} // namespace

std::vector<CameraDevice> v4l2CameraList() {
    std::vector<CameraDevice> out;
    std::error_code ec;
    std::vector<std::string> nodes;
    for (const auto& e : std::filesystem::directory_iterator("/dev", ec)) {
        const std::string n = e.path().filename().string();
        if (n.rfind("video", 0) == 0) nodes.push_back(e.path().string());
    }
    std::sort(nodes.begin(), nodes.end());
    for (const auto& path : nodes) {
        const int fd = ::open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        std::string name;
        if (isCaptureNode(fd, name)) {
            CameraDevice d;
            d.id = "v4l2:" + path;
            d.name = name;
            d.facing = CameraFacing::External;
            d.modes = enumerateModes(fd);
            if (!d.modes.empty()) out.push_back(std::move(d));
        }
        ::close(fd);
    }
    return out;
}

std::unique_ptr<CameraStream> v4l2CameraOpen(std::string_view localId, const CameraConfig& cfg, CameraFrameSink& sink, std::string* error) {
    std::string path(localId);
    if (path.empty()) {
        const auto list = v4l2CameraList();
        if (list.empty()) { if (error) *error = "no V4L2 camera"; return nullptr; }
        path = list.front().id.substr(5);
    }
    auto cam = std::make_unique<V4l2Camera>();
    if (!cam->open(path, cfg, sink, error)) return nullptr;
    return cam;
}

} // namespace aiverse::video
