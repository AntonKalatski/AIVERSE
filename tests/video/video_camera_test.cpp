// REEL stage V3: CameraCapture (engine/video/CameraCapture.h) - mode choice, the Motion-JPEG Huffman fix-up for
// UVC webcams, the file camera (real-time playback, newest-frame semantics, loop), backend routing and errors.
// Real devices are listed when present (V4L2 here; AVFoundation / Camera2 on their platforms) but not required.
//   aiverse_video_camera_test            unit checks
//   aiverse_video_camera_test --list     prints the cameras of this machine as JSON lines
//   aiverse_video_camera_test --grab <device> <seconds>   opens a camera and reports frames, size and first pixels
#include "engine/video/CameraCapture.h"
#include "engine/video/Mp4.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>

using namespace aiverse::video;

namespace {
int failures = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

std::vector<uint32_t> pattern(int w, int h, int i) {
    std::vector<uint32_t> px(size_t(w) * size_t(h));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            px[size_t(y * w + x)] = uint32_t((x * 7 + i * 20) & 255) | uint32_t((y * 5) & 255) << 8 | uint32_t((i * 40) & 255) << 16 | 0xff000000u;
    return px;
}

void testModes() {
    const std::vector<CameraMode> modes = {{640, 480, 30, "yuyv"}, {1280, 720, 10, "yuyv"}, {1280, 720, 30, "mjpeg"}, {1920, 1080, 30, "mjpeg"}};
    static constexpr std::string_view pref[] = {"nv12", "yuyv", "mjpeg"};
    const CameraMode* m = chooseCameraMode(modes, 1280, 720, 30, pref);
    CHECK(m && m->width == 1280 && m->format == "mjpeg");   // YUYV 720p only reaches 10 fps
    m = chooseCameraMode(modes, 1280, 720, 10, pref);
    CHECK(m && m->width == 1280 && m->format == "yuyv");    // enough frame rate: the preferred format wins
    m = chooseCameraMode(modes, 600, 400, 30, pref);
    CHECK(m && m->width == 640);
    CHECK(!chooseCameraMode({}, 640, 480, 30));
}

void testHuffman() {
    // The built-in encoder writes the standard tables; strip them, put them back, decode both.
    auto enc = createVideoEncoder(Codec::Mjpeg);
    CHECK(enc != nullptr);
    if (!enc) return;
    VideoEncoderConfig vc;
    vc.width = 48; vc.height = 32; vc.quality = 90;
    CHECK(enc->begin(vc));
    VideoFrame f;
    f.width = 48; f.height = 32; f.rgba = pattern(48, 32, 3);
    std::vector<EncodedSample> es;
    CHECK(enc->encode(f, es) && es.size() == 1);
    if (es.size() != 1) return;
    const std::vector<uint8_t>& jpeg = es[0].data;
    std::vector<uint8_t> stripped(jpeg.begin(), jpeg.begin() + 2);
    size_t i = 2, tables = 0;
    while (i + 4 <= jpeg.size()) {
        const uint8_t marker = jpeg[i + 1];
        if (marker == 0xda) { stripped.insert(stripped.end(), jpeg.begin() + std::ptrdiff_t(i), jpeg.end()); break; }
        const size_t len = size_t(jpeg[i + 2]) << 8 | jpeg[i + 3];
        if (marker == 0xc4) ++tables;
        else stripped.insert(stripped.end(), jpeg.begin() + std::ptrdiff_t(i), jpeg.begin() + std::ptrdiff_t(i + 2 + len));
        i += 2 + len;
    }
    CHECK(tables > 0 && stripped.size() < jpeg.size());
    const auto fixed = mjpegWithHuffmanTables(stripped);
    CHECK(fixed.size() == stripped.size() + 4 + 416);
    CHECK(mjpegWithHuffmanTables(jpeg) == jpeg);   // frames with tables stay as they are
    Track t;
    t.kind = TrackKind::Video; t.codec = Codec::Mjpeg; t.width = 48; t.height = 32;
    auto dec = createVideoDecoder(t);
    CHECK(dec != nullptr);
    if (!dec) return;
    std::vector<VideoFrame> a, b;
    CHECK(dec->decode(jpeg, 0, 0, a) && a.size() == 1);
    CHECK(dec->decode(fixed, 0, 0, b) && b.size() == 1);
    if (a.size() == 1 && b.size() == 1) {
        CHECK(a[0].makeRgba() && b[0].makeRgba());
        CHECK(a[0].rgba == b[0].rgba);   // bit-exact: the standard tables are the ones the encoder used
    }
}

std::string writeClip(const std::filesystem::path& path, int frames, int fps) {
    FileSink sink;
    if (!sink.open(path.string())) return "cannot write clip";
    MovieWriter mw;
    if (!mw.begin(sink, MovieWriter::Brand::QuickTime)) return mw.error();
    auto venc = createVideoEncoder(Codec::Mjpeg);
    VideoEncoderConfig vc;
    vc.width = 32; vc.height = 24; vc.fpsNum = fps;
    if (!venc || !venc->begin(vc)) return "encoder";
    const uint32_t vt = mw.addVideoTrack({Codec::Mjpeg, 32, 24, uint32_t(fps), {}, 0});
    for (int i = 0; i < frames; ++i) {
        VideoFrame f;
        f.width = 32; f.height = 24; f.rgba = pattern(32, 24, i);
        std::vector<EncodedSample> es;
        if (!venc->encode(f, es) || es.size() != 1 || !mw.writeSample(vt, es[0].data, i, 1, true)) return "encode";
    }
    return mw.finish() ? std::string{} : mw.error();
}

void testFileCamera() {
    const auto dir = std::filesystem::temp_directory_path() / ("reel_camera_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code mk;
    std::filesystem::create_directories(dir, mk);
    const auto clip = dir / "cam.mov";
    const std::string err = writeClip(clip, 6, 20);   // 0.3 s at 20 fps
    CHECK(err.empty());
    if (!err.empty()) { std::fprintf(stderr, "%s\n", err.c_str()); return; }

    CameraCapture cam;
    std::string e;
    CHECK(cam.open({.device = "file:" + clip.string(), .loop = true}, &e));
    CHECK(cam.backend() == "file" && cam.width() == 32 && cam.height() == 24 && cam.fps() == 20);
    VideoFrame f;
    CHECK(cam.latest(f) && f.ptsUs == 0);   // the first picture is due at once
    CHECK(!cam.latest(f));                   // nothing newer yet
    std::this_thread::sleep_for(std::chrono::milliseconds(420));   // past the end: the clip has looped
    CHECK(cam.latest(f));
    CHECK(f.ptsUs >= 300000 && f.ptsUs <= 450000 && f.width == 32);   // newest frame only, on the looped timeline
    CHECK(f.makeRgba() && f.rgba.size() == 32 * 24);
    CHECK(cam.framesDelivered() == 2 && cam.error().empty());
    cam.close();
    CHECK(!cam.isOpen() && !cam.latest(f));

    CameraCapture once;
    CHECK(once.open({.device = "file:" + clip.string(), .loop = false}, &e));
    std::this_thread::sleep_for(std::chrono::milliseconds(420));
    CHECK(once.latest(f) && f.ptsUs == 250000);   // last picture, no loop
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    CHECK(!once.latest(f));
    once.close();   // Windows cannot delete a file that is still open
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

void testRouting() {
    CameraCapture cam;
    std::string e;
    CHECK(!cam.open({.device = "nosuch:x"}, &e) && e.find("nosuch") != std::string::npos);
    CHECK(!cam.open({.device = "file:"}, &e) && !e.empty());
    CHECK(!cam.open({.device = "file:/definitely/missing.mov"}, &e) && !e.empty());
    bool hasFile = false;
    for (const auto& b : cameraBackends()) hasFile |= b.name == "file";
    CHECK(hasFile && cameraBackends().back().name == "file");
#if defined(AIVERSE_CAMERA_V4L2)
    CHECK(!cam.open({.device = "v4l2:/dev/null"}, &e) && !e.empty());
#endif
    for (const auto& d : listCameras()) CHECK(d.id.find(':') != std::string::npos && !d.modes.empty());
}

void printDevices() {
    for (const auto& d : listCameras()) {
        std::printf("{\"id\":\"%s\",\"name\":\"%s\",\"facing\":\"%s\",\"modes\":%zu", d.id.c_str(), d.name.c_str(), cameraFacingName(d.facing), d.modes.size());
        if (!d.modes.empty()) std::printf(",\"first\":[%d,%d,%d,\"%s\"]", d.modes[0].width, d.modes[0].height, d.modes[0].fps, d.modes[0].format.c_str());
        std::printf("}\n");
    }
}

int grab(const char* device, double seconds) {
    CameraCapture cam;
    std::string e;
    if (!cam.open({.device = device}, &e)) { std::printf("{\"ok\":false,\"error\":\"%s\"}\n", e.c_str()); return 1; }
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(int(seconds * 1000));
    int got = 0;
    VideoFrame f, last;
    while (std::chrono::steady_clock::now() < end) {
        if (cam.latest(f)) { ++got; last = std::move(f); }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const bool ok = got > 0 && last.makeRgba();
    std::printf("{\"ok\":%s,\"backend\":\"%s\",\"device\":\"%s\",\"size\":[%d,%d],\"frames\":%d,\"error\":\"%s\",\"pixel0\":%u}\n",
                ok ? "true" : "false", std::string(cam.backend()).c_str(), cam.device().c_str(), last.width, last.height, got,
                cam.error().c_str(), ok ? last.rgba[0] : 0u);
    return ok ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--list") == 0) { printDevices(); return 0; }
    if (argc > 3 && std::strcmp(argv[1], "--grab") == 0) return grab(argv[2], std::atof(argv[3]));
    testModes();
    testHuffman();
    testFileCamera();
    testRouting();
    if (failures) { std::printf("REEL camera: %d check(s) FAILED\n", failures); return 1; }
    std::printf("REEL camera: PASS\n");
    return 0;
}
