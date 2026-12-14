// REEL video operations (MCP and Studio): which codecs this build can decode/encode, what a video file holds
// (tracks, codecs, size, rotation, duration, whether this build plays it), and a picture at a time as PNG for
// previews and for agents that need to look at a clip. Shared logic: engine/video. Guide: docs/video.md.
#include "VideoOps.h"
#include "BrandingOps.h"   // base64Encode

#include "engine/render/CameraPng.h"
#include "engine/video/CameraCapture.h"
#include "engine/video/Mp4.h"
#include "engine/video/VideoCodec.h"
#include "engine/video/VideoFrameReader.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <thread>

namespace fs = std::filesystem;

namespace aiverse::editor {

namespace {

// Paths are relative to the open game (or to the engine folder without a game); absolute paths and ".." are
// refused so operations stay inside the project.
fs::path resolveIn(const Workspace& ws, const std::string& rel) {
    if (rel.empty()) throw std::runtime_error("path is empty");
    const fs::path p(rel);
    if (p.is_absolute() || p.has_root_name()) throw std::runtime_error("path must be relative to the game folder");
    for (const auto& part : p) if (part == "..") throw std::runtime_error("path must stay inside the game folder");
    return (ws.project.dir.empty() ? fs::path(ws.engineDir) : fs::path(ws.project.dir)) / p;
}

const char* kindName(video::TrackKind k) {
    return k == video::TrackKind::Video ? "video" : k == video::TrackKind::Audio ? "audio" : "other";
}

Json trackJson(const video::Track& t) {
    Json o = Json::object();
    o.set("kind", Json::string(kindName(t.kind)));
    o.set("codec", Json::string(std::string(video::codecName(t.codec))));
    o.set("fourcc", Json::string(t.fourcc));
    o.set("samples", Json::number(int64_t(t.samples.size())));
    o.set("duration_us", Json::number(t.toMicroseconds(int64_t(t.duration))));
    if (t.kind == video::TrackKind::Video) {
        o.set("width", Json::number(int64_t(t.width)));
        o.set("height", Json::number(int64_t(t.height)));
        o.set("rotation", Json::number(int64_t(t.rotation)));
        if (t.duration) o.set("fps", Json::number(double(t.samples.size()) * double(t.timescale) / double(t.duration), 3));
    } else if (t.kind == video::TrackKind::Audio) {
        o.set("sample_rate", Json::number(int64_t(t.sampleRate)));
        o.set("channels", Json::number(int64_t(t.channels)));
    }
    std::string why;
    const bool playable = t.kind == video::TrackKind::Video ? video::createVideoDecoder(t, &why) != nullptr
                        : t.kind == video::TrackKind::Audio ? video::createAudioDecoder(t, &why) != nullptr : false;
    o.set("decodable", Json::fromBool(playable));
    if (!playable && !why.empty()) o.set("reason", Json::string(why));
    return o;
}

// Nearest-neighbour downscale so previews stay small over the Studio bridge.
std::vector<uint32_t> shrink(const video::VideoFrame& f, int maxWidth, int& w, int& h) {
    w = f.width; h = f.height;
    if (w <= maxWidth) return f.rgba;
    const int nw = maxWidth, nh = std::max(1, int(int64_t(h) * nw / w));
    std::vector<uint32_t> out(size_t(nw) * size_t(nh));
    for (int y = 0; y < nh; ++y)
        for (int x = 0; x < nw; ++x)
            out[size_t(y) * size_t(nw) + size_t(x)] = f.rgba[size_t(int64_t(y) * h / nh) * size_t(f.width) + size_t(int64_t(x) * w / nw)];
    w = nw; h = nh;
    return out;
}

} // namespace

void registerVideoOps(Workspace& ws) {
    ws.registerOp({"video_codecs",
        "Codec backends of this build in priority order (platform codecs first, the built-in Motion-JPEG + PCM last) and "
        "what each decodes and encodes. Use it before choosing a format for video textures or recordings.",
        Json::parse(R"({"properties": {}})"),
        [](const Json&) {
            Json list = Json::array();
            for (const auto& b : video::codecBackends()) {
                Json o = Json::object();
                o.set("name", Json::string(std::string(b.name)));
                Json dec = Json::array(), enc = Json::array();
                video::Track probe;
                for (auto c : {video::Codec::H264, video::Codec::Hevc, video::Codec::Vp9, video::Codec::Av1, video::Codec::Mjpeg}) {
                    probe.kind = video::TrackKind::Video; probe.codec = c;
                    if (b.videoDecoder && b.videoDecoder(probe)) dec.push(Json::string(std::string(video::codecName(c))));
                    if (b.videoEncoder && c != video::Codec::Vp9 && c != video::Codec::Av1)
                        if (auto e = b.videoEncoder(c); e && e->codec() == c) enc.push(Json::string(std::string(video::codecName(c))));
                }
                for (auto c : {video::Codec::Aac, video::Codec::PcmS16LE, video::Codec::PcmS16BE, video::Codec::PcmF32LE, video::Codec::Opus}) {
                    probe.kind = video::TrackKind::Audio; probe.codec = c; probe.channels = 2; probe.sampleRate = 48000;
                    if (b.audioDecoder && b.audioDecoder(probe)) dec.push(Json::string(std::string(video::codecName(c))));
                    if (b.audioEncoder)
                        if (auto e = b.audioEncoder(c); e && e->codec() == c) enc.push(Json::string(std::string(video::codecName(c))));
                }
                o.set("decodes", dec);
                o.set("encodes", enc);
                list.push(o);
            }
            Json r = Json::object();
            r.set("backends", list);
            return r;
        }});

    ws.registerOp({"video_info",
        "What a video file (.mp4 / .mov, path relative to the game) holds: brand, duration, every track with codec, size, "
        "fps, display rotation (clockwise), sample rate, and whether this build can decode it (reason when not).",
        Json::parse(R"({"properties": {"path": {"type": "string", "description": "video file relative to the game folder"}},
            "required": ["path"]})"),
        [&ws](const Json& p) {
            video::FileSource src;
            if (!src.open(resolveIn(ws, p.getStr("path")).string())) throw std::runtime_error("cannot open " + p.getStr("path"));
            std::string err;
            auto m = video::readMovie(src, &err);
            if (!m) throw std::runtime_error(err);
            Json r = Json::object();
            r.set("brand", Json::string(m->majorBrand));
            r.set("duration_us", Json::number(m->durationMicroseconds()));
            Json tracks = Json::array();
            for (const auto& t : m->tracks) tracks.push(trackJson(t));
            r.set("tracks", tracks);
            return r;
        }});

    ws.registerOp({"video_frame",
        "Decode the picture shown at time_us (microseconds) of a video and write it as PNG (both paths relative to the "
        "game folder): previews, thumbnails, and for an agent to look at a clip. Returns size and the picture's time.",
        Json::parse(R"({"properties": {"path": {"type": "string"}, "time_us": {"type": "integer", "minimum": 0},
            "out": {"type": "string", "description": "PNG to write, e.g. previews/intro-2s.png"}}, "required": ["path", "out"]})"),
        [&ws](const Json& p) {
            video::VideoFrameReader r;
            std::string err;
            if (!r.open(resolveIn(ws, p.getStr("path")).string(), &err)) throw std::runtime_error(err);
            const int64_t t = std::max<int64_t>(0, p.getInt("time_us", 0));
            if (!r.seek(t)) throw std::runtime_error("the file has no video track");
            video::VideoFrame f;
            if (!r.next(f)) throw std::runtime_error(r.error().empty() ? "no picture at that time" : r.error());
            const fs::path out = resolveIn(ws, p.getStr("out"));
            if (out.extension() != ".png") throw std::runtime_error("out must be a .png file");
            fs::create_directories(out.parent_path());
            const auto* bytes = reinterpret_cast<const uint8_t*>(f.rgba.data());
            if (!render::cameraWritePngRgba8(out.string(), f.width, f.height, {bytes, f.rgba.size() * 4}))
                throw std::runtime_error("cannot write the PNG");
            Json o = Json::object();
            o.set("width", Json::number(int64_t(f.width)));
            o.set("height", Json::number(int64_t(f.height)));
            o.set("pts_us", Json::number(f.ptsUs));
            o.set("out", Json::string(p.getStr("out")));
            o.set("decoder", Json::string(std::string(r.videoBackend())));
            return o;
        }});

    ws.registerOp({"video_preview",
        "The picture at time_us of a video as a base64 PNG (no file written), at most max_width pixels wide (default 480): "
        "the Studio Video window's scrubber and player. Also returns the clip duration and the picture's time.",
        Json::parse(R"({"properties": {"path": {"type": "string"}, "time_us": {"type": "integer", "minimum": 0},
            "max_width": {"type": "integer", "minimum": 16, "maximum": 1920}}, "required": ["path"]})"),
        [&ws](const Json& p) {
            video::VideoFrameReader r;
            std::string err;
            if (!r.open(resolveIn(ws, p.getStr("path")).string(), &err)) throw std::runtime_error(err);
            if (!r.seek(std::max<int64_t>(0, p.getInt("time_us", 0)))) throw std::runtime_error("the file has no video track");
            video::VideoFrame f;
            if (!r.next(f)) throw std::runtime_error(r.error().empty() ? "no picture at that time" : r.error());
            int w = 0, h = 0;
            const auto px = shrink(f, int(std::clamp<int64_t>(p.getInt("max_width", 480), 16, 1920)), w, h);
            std::vector<uint8_t> png;
            if (!render::cameraEncodePngRgba8(w, h, {reinterpret_cast<const uint8_t*>(px.data()), px.size() * 4}, png))
                throw std::runtime_error("cannot encode the PNG");
            Json o = Json::object();
            o.set("png_base64", Json::string(base64Encode(std::string(png.begin(), png.end()))));
            o.set("width", Json::number(int64_t(w)));
            o.set("height", Json::number(int64_t(h)));
            o.set("pts_us", Json::number(f.ptsUs));
            o.set("duration_us", Json::number(r.durationUs()));
            o.set("rotation", Json::number(int64_t(r.videoTrack()->rotation)));
            return o;
        }});

    ws.registerOp({"video_list",
        "Video files (.mp4, .mov, .m4v) in the open game, relative paths with sizes: the Studio Video window's file list.",
        Json::parse(R"({"properties": {}})"),
        [&ws](const Json&) {
            if (ws.project.dir.empty()) throw std::runtime_error("no game is open: call open_game first");
            Json list = Json::array();
            const fs::path root(ws.project.dir);
            std::error_code ec;
            for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
                 it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (ec) break;
                if (it->is_directory() && it->path().filename().string().rfind('.', 0) == 0) { it.disable_recursion_pending(); continue; }
                if (!it->is_regular_file()) continue;
                std::string ext = it->path().extension().string();
                for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
                if (ext != ".mp4" && ext != ".mov" && ext != ".m4v") continue;
                Json o = Json::object();
                o.set("path", Json::string(fs::relative(it->path(), root).generic_string()));
                o.set("bytes", Json::number(int64_t(it->file_size())));
                list.push(o);
                if (list.size() >= 500) break;
            }
            Json r = Json::object();
            r.set("videos", list);
            return r;
        }});

    ws.registerOp({"camera_list",
        "Cameras this machine has (webcams, phone front/back cameras), each with id (\"<backend>:<id>\"), name, facing "
        "and modes (size, fps, pixel format), plus the camera backends of this build. Pass an id to camera_grab.",
        Json::parse(R"({"properties": {}})"),
        [](const Json&) {
            Json cams = Json::array();
            for (const auto& d : video::listCameras()) {
                Json o = Json::object();
                o.set("id", Json::string(d.id));
                o.set("name", Json::string(d.name));
                o.set("facing", Json::string(video::cameraFacingName(d.facing)));
                Json modes = Json::array();
                for (size_t i = 0; i < d.modes.size() && i < 32; ++i) {
                    Json m = Json::object();
                    m.set("width", Json::number(int64_t(d.modes[i].width)));
                    m.set("height", Json::number(int64_t(d.modes[i].height)));
                    m.set("fps", Json::number(int64_t(d.modes[i].fps)));
                    m.set("format", Json::string(d.modes[i].format));
                    modes.push(m);
                }
                o.set("modes", modes);
                cams.push(o);
            }
            Json backends = Json::array();
            for (const auto& b : video::cameraBackends()) backends.push(Json::string(std::string(b.name)));
            Json r = Json::object();
            r.set("cameras", cams);
            r.set("backends", backends);
            return r;
        }});

    ws.registerOp({"camera_grab",
        "Open a camera, wait for a picture and return it as a base64 PNG (at most max_width wide, default 480); with out "
        "also writes the full picture as PNG (relative to the game). device: an id from camera_list, empty = the first "
        "camera, or \"file:<video relative to the game>\" to use a clip as a camera. The camera is closed afterwards.",
        Json::parse(R"({"properties": {"device": {"type": "string"}, "width": {"type": "integer", "minimum": 16, "maximum": 4096},
            "height": {"type": "integer", "minimum": 16, "maximum": 4096}, "fps": {"type": "integer", "minimum": 1, "maximum": 240},
            "wait_ms": {"type": "integer", "minimum": 100, "maximum": 10000}, "max_width": {"type": "integer", "minimum": 16, "maximum": 1920},
            "out": {"type": "string"}}})"),
        [&ws](const Json& p) {
            video::CameraConfig cfg;
            cfg.device = p.getStr("device");
            if (cfg.device.rfind("file:", 0) == 0) cfg.device = "file:" + resolveIn(ws, cfg.device.substr(5)).string();
            cfg.width = int(p.getInt("width", 1280));
            cfg.height = int(p.getInt("height", 720));
            cfg.fps = int(p.getInt("fps", 30));
            video::CameraCapture cam;
            std::string err;
            if (!cam.open(cfg, &err)) throw std::runtime_error(err);
            const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::clamp<int64_t>(p.getInt("wait_ms", 3000), 100, 10000));
            video::VideoFrame f;
            bool got = false;
            while (!got && std::chrono::steady_clock::now() < until) {
                got = cam.latest(f);
                if (!got && !cam.error().empty()) break;
                if (!got) std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            if (!got) throw std::runtime_error(cam.error().empty() ? "no picture from the camera in time" : cam.error());
            if (!f.makeRgba()) throw std::runtime_error("color conversion failed");
            Json o = Json::object();
            if (!p.getStr("out").empty()) {
                const fs::path out = resolveIn(ws, p.getStr("out"));
                if (out.extension() != ".png") throw std::runtime_error("out must be a .png file");
                fs::create_directories(out.parent_path());
                if (!render::cameraWritePngRgba8(out.string(), f.width, f.height, {reinterpret_cast<const uint8_t*>(f.rgba.data()), f.rgba.size() * 4}))
                    throw std::runtime_error("cannot write the PNG");
                o.set("out", Json::string(p.getStr("out")));
            }
            int w = 0, h = 0;
            const auto px = shrink(f, int(std::clamp<int64_t>(p.getInt("max_width", 480), 16, 1920)), w, h);
            std::vector<uint8_t> png;
            if (!render::cameraEncodePngRgba8(w, h, {reinterpret_cast<const uint8_t*>(px.data()), px.size() * 4}, png))
                throw std::runtime_error("cannot encode the PNG");
            o.set("png_base64", Json::string(base64Encode(std::string(png.begin(), png.end()))));
            o.set("width", Json::number(int64_t(f.width)));
            o.set("height", Json::number(int64_t(f.height)));
            o.set("backend", Json::string(std::string(cam.backend())));
            o.set("fps", Json::number(int64_t(cam.fps())));
            o.set("frames", Json::number(int64_t(cam.framesDelivered())));
            if (cfg.device.rfind("file:", 0) != 0) o.set("device", Json::string(cam.device()));   // never echo resolved file paths
            return o;
        }});
}

} // namespace aiverse::editor
