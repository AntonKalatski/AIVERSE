// REEL clip recording. See ClipRecorder.h.
// No GPU twin here: queueing, timing, encoder calls and muxing, under the exemption video.clip_recorder
// (ClipRecorder.h); the per-pixel steps are rgbaHalve / rgbaToNv12 (VideoColor.h, twins in GpuVideoColor.h).
#include "ClipRecorder.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>

namespace aiverse::video {

void clipSize(int w, int h, int maxW, int maxH, int& outW, int& outH, int& halvings) {
    halvings = 0;
    maxW = std::max(2, maxW); maxH = std::max(2, maxH);
    while ((w > maxW || h > maxH) && w > 1 && h > 1) { w = (w + 1) / 2; h = (h + 1) / 2; ++halvings; }
    outW = w & ~1; outH = h & ~1;
    if (outW < 2 || outH < 2) outW = outH = 0;
}

namespace {

constexpr uint32_t kVideoTimescale = 90000;

int64_t to90k(int64_t us) { return (us * int64_t(kVideoTimescale) + 500000) / 1000000; }

bool isMp4Codec(Codec c) { return c == Codec::H264 || c == Codec::Hevc || c == Codec::Aac; }

std::string withExtension(const std::string& path, const char* ext) {
    std::filesystem::path p(path);
    p.replace_extension(ext);
    return p.string();
}

struct Job {
    bool picture = false;
    std::string savePath;   // instant replay: write the memory to this file
    VideoFrame frame;
    std::vector<float> sound;
};

} // namespace

struct ClipRecorder::Impl {
    ClipConfig cfg;
    // shared between the caller and the worker (mu)
    mutable std::mutex mu;
    std::condition_variable cv;
    std::deque<Job> jobs;
    size_t queuedPictures = 0;
    bool stopRequested = false;
    ClipStatus status;
    int64_t lastTakenUs = INT64_MIN;
    int64_t droppedEndUs = INT64_MIN;   // end of the last dropped picture (recording clock): the clip lasts until then
    std::thread worker;

    // worker only
    std::unique_ptr<VideoEncoder> venc;
    std::unique_ptr<AudioEncoder> aenc;
    FileSink file;
    MovieWriter writer;
    uint32_t videoTrack = 0, audioTrack = 0;
    bool tracksAdded = false, videoBegun = false, failed = false, finishing = false, done = false;
    int srcW = 0, srcH = 0, halvings = 0, clipW = 0, clipH = 0;
    int64_t firstUs = -1;
    // video samples are written one behind (the next sample's time gives the duration)
    bool havePending = false;
    EncodedSample pending;
    int64_t pendingDts = 0;
    int64_t lastVideoEndUs = 0;
    std::vector<EncodedSample> earlyVideo;     // encoded before the tracks were added
    std::vector<float> soundBeforePicture;      // sound from before the first picture (trimmed once it arrives)
    uint64_t soundFramesIn = 0;                 // frames handed to the audio encoder
    std::vector<EncodedSample> earlyAudio;
    int64_t audioDts = 0;                       // in samples

    // instant replay (cfg.replaySeconds > 0): encoded samples kept in memory instead of the file
    struct HeldVideo { EncodedSample s; int64_t dts = 0; };        // dts in 90 kHz
    struct HeldAudio { std::vector<uint8_t> data; int64_t start = 0; int64_t frames = 0; bool sync = true; };   // in samples
    bool replay = false;
    std::deque<HeldVideo> heldVideo;
    std::deque<HeldAudio> heldAudio;
    size_t heldBytes = 0;
    ReplayStatus replayResult;                  // (mu)

    void fail(std::string why) {
        if (failed) return;
        failed = true;
        std::lock_guard<std::mutex> l(mu);
        status.ok = false;
        if (status.error.empty()) status.error = std::move(why);
    }
    void publish() {
        if (replay) return;   // trimHeld() keeps the replay numbers
        std::lock_guard<std::mutex> l(mu);
        status.width = clipW; status.height = clipH;
        status.bytes = file.position();
        status.durationUs = lastVideoEndUs;
    }

    // ---------------------------------------------------------------- muxing
    bool addTracks() {
        if (tracksAdded) return true;
        MovieWriter::VideoTrackDesc vd;
        vd.codec = venc->codec(); vd.width = uint16_t(clipW); vd.height = uint16_t(clipH); vd.timescale = kVideoTimescale;
        vd.codecConfig = venc->codecConfig();
        if ((vd.codec == Codec::H264 || vd.codec == Codec::Hevc) && vd.codecConfig.empty()) return false;   // not known yet
        if (aenc && aenc->codec() == Codec::Aac && aenc->codecConfig().empty()) return false;
        if (replay) { tracksAdded = true; return true; }   // the tracks are made per saved replay
        videoTrack = writer.addVideoTrack(vd);
        if (!videoTrack) { fail("mux: " + writer.error()); return false; }
        if (aenc) {
            MovieWriter::AudioTrackDesc ad;
            ad.codec = aenc->codec(); ad.sampleRate = cfg.sampleRate; ad.channels = cfg.channels;
            ad.codecConfig = aenc->codecConfig();
            ad.primingFrames = aenc->primingFrames();
            if (ad.codec == Codec::Aac && ad.codecConfig.empty()) return false;   // not known yet
            audioTrack = writer.addAudioTrack(ad);
            if (!audioTrack) { fail("mux: " + writer.error()); return false; }
        }
        tracksAdded = true;
        return true;
    }
    void writeVideo(const EncodedSample& s) {
        const int64_t dts = to90k(s.dtsUs);
        if (replay) return holdVideo(s, dts);
        if (havePending) {
            const int64_t dur = std::max<int64_t>(1, dts - pendingDts);
            if (!writer.writeSample(videoTrack, pending.data, pendingDts, uint32_t(dur), pending.sync,
                                    int32_t(to90k(pending.ptsUs) - pendingDts)))
                return fail("mux: " + writer.error());
            std::lock_guard<std::mutex> l(mu);
            ++status.frames;
        }
        pending = s; pendingDts = std::max(dts, havePending ? pendingDts + 1 : int64_t(0));
        havePending = true;
        lastVideoEndUs = std::max(lastVideoEndUs, s.ptsUs + std::max<int64_t>(s.durationUs, 0));
    }
    void writeAudio(const EncodedSample& s) {
        if ((!audioTrack && !replay) || s.data.empty()) return;
        // PCM: the frames in the chunk; AAC: one access unit is always 1024 frames (AAC-LC).
        int64_t dur = isPcm(aenc->codec()) ? int64_t(s.data.size() / (size_t(cfg.channels) * 2))
                    : aenc->codec() == Codec::Aac ? 1024 : (s.durationUs * int64_t(cfg.sampleRate) + 500000) / 1000000;
        if (dur <= 0) dur = 1024;
        if (replay) {
            heldBytes += s.data.size();
            heldAudio.push_back({s.data, audioDts, dur, s.sync});
            audioDts += dur;
            trimHeld();
            return;
        }
        if (!writer.writeSample(audioTrack, s.data, audioDts, uint32_t(dur), s.sync)) return fail("mux: " + writer.error());
        audioDts += dur;
    }
    void videoOut(std::vector<EncodedSample>& v) {
        for (auto& s : v) {
            if (failed) return;
            if (!tracksAdded) { earlyVideo.push_back(std::move(s)); continue; }
            writeVideo(s);
        }
        v.clear();
        if (!tracksAdded && !earlyVideo.empty() && addTracks()) {
            for (auto& s : earlyVideo) if (!failed) writeVideo(s);
            earlyVideo.clear();
            for (auto& s : earlyAudio) if (!failed) writeAudio(s);
            earlyAudio.clear();
        }
    }
    void audioOut(std::vector<EncodedSample>& a) {
        for (auto& s : a) {
            if (failed) return;
            if (!tracksAdded) earlyAudio.push_back(std::move(s));
            else writeAudio(s);
        }
        a.clear();
    }

    // ---------------------------------------------------------------- instant replay
    void holdVideo(const EncodedSample& s, int64_t dts) {
        if (!heldVideo.empty()) dts = std::max(dts, heldVideo.back().dts + 1);
        heldBytes += s.data.size();
        heldVideo.push_back({s, dts});
        lastVideoEndUs = std::max(lastVideoEndUs, s.ptsUs + std::max<int64_t>(s.durationUs, 1000000 / std::max(1, cfg.fps)));
        trimHeld();
    }
    // Keeps the newest sync picture that still leaves replaySeconds behind it, and the sound from there on.
    void trimHeld() {
        if (heldVideo.empty()) return;
        const int64_t keep = int64_t(cfg.replaySeconds * kVideoTimescale);
        const int64_t newest = heldVideo.back().dts;
        size_t cut = 0;
        for (size_t i = 1; i < heldVideo.size(); ++i)
            if (heldVideo[i].s.sync && newest - heldVideo[i].dts >= keep) cut = i;
        for (size_t i = 0; i < cut; ++i) { heldBytes -= heldVideo.front().s.data.size(); heldVideo.pop_front(); }
        const int64_t fromFrame = heldVideo.front().dts * int64_t(cfg.sampleRate) / kVideoTimescale;
        while (heldAudio.size() > 1 && heldAudio[1].start <= fromFrame) { heldBytes -= heldAudio.front().data.size(); heldAudio.pop_front(); }
        std::lock_guard<std::mutex> l(mu);
        status.width = clipW; status.height = clipH;
        status.frames = heldVideo.size();
        status.bytes = heldBytes;
        status.durationUs = (newest - heldVideo.front().dts) * 1000000 / kVideoTimescale + 1000000 / std::max(1, cfg.fps);
    }
    void saveHeld(const std::string& path) {
        ReplayStatus r;
        auto done = [&](std::string error) {
            if (!error.empty()) { r.ok = false; r.error = std::move(error); }
            std::lock_guard<std::mutex> l(mu);
            r.saved = replayResult.saved + 1;
            replayResult = std::move(r);
        };
        if (heldVideo.empty() || !tracksAdded) return done("nothing recorded yet");
        const bool mp4 = isMp4Codec(venc->codec()) && (!aenc || isMp4Codec(aenc->codec()));
        r.path = withExtension(path, mp4 ? ".mp4" : ".mov");
        std::error_code ec;
        const auto parent = std::filesystem::path(r.path).parent_path();
        if (!parent.empty()) std::filesystem::create_directories(parent, ec);
        FileSink f;
        MovieWriter w;
        if (!f.open(r.path) || !w.begin(f, mp4 ? MovieWriter::Brand::Mp4 : MovieWriter::Brand::QuickTime)) return done("cannot create the replay file");
        MovieWriter::VideoTrackDesc vd;
        vd.codec = venc->codec(); vd.width = uint16_t(clipW); vd.height = uint16_t(clipH); vd.timescale = kVideoTimescale;
        vd.codecConfig = venc->codecConfig();
        const uint32_t vt = w.addVideoTrack(vd);
        if (!vt) return done("mux: " + w.error());
        const int64_t t0 = heldVideo.front().dts;
        const int64_t from = t0 * int64_t(cfg.sampleRate) / kVideoTimescale;
        const int64_t frameTicks = kVideoTimescale / std::max(1, cfg.fps);
        int64_t videoTicks = heldVideo.back().dts + frameTicks - t0;
        uint32_t at = 0;
        int64_t soundFrames = 0;
        if (aenc && !heldAudio.empty()) {
            MovieWriter::AudioTrackDesc ad;
            ad.codec = aenc->codec(); ad.sampleRate = cfg.sampleRate; ad.channels = cfg.channels;
            ad.codecConfig = aenc->codecConfig();
            if (ad.codec == Codec::Aac) {
                // Keep the packet straddling the cut and the AAC decoder pre-roll.
                // Rounding to the nearest packet can erase the first audible transient.
                const int64_t skip = from + aenc->primingFrames() - heldAudio.front().start;
                if (skip < 0 || skip > INT32_MAX) return done("invalid replay audio edit");
                ad.primingFrames = uint32_t(skip);
                soundFrames = -skip;
            }
            at = w.addAudioTrack(ad);
            if (!at) return done("mux: " + w.error());
        }
        struct Part { std::span<const uint8_t> data; uint32_t frames; bool sync; };
        std::vector<Part> parts;
        if (at) {
            const int64_t until = from + videoTicks * int64_t(cfg.sampleRate) / kVideoTimescale;
            const bool pcm = isPcm(aenc->codec());
            const size_t frameBytes = size_t(cfg.channels) * 2;
            for (const HeldAudio& h : heldAudio) {
                if (soundFrames >= until - from) break;
                if (pcm) {
                    const int64_t skip = std::clamp<int64_t>(from - h.start, 0, h.frames);
                    const int64_t take = std::min<int64_t>(h.frames - skip, until - from - soundFrames);
                    if (take <= 0) continue;
                    parts.push_back({std::span<const uint8_t>(h.data.data() + size_t(skip) * frameBytes, size_t(take) * frameBytes),
                                     uint32_t(take), true});
                    soundFrames += take;
                } else {
                    parts.push_back({std::span<const uint8_t>(h.data), uint32_t(h.frames), h.sync});
                    soundFrames += h.frames;
                }
            }
            // The newest sound is still inside the encoder (AAC: priming plus a part-filled packet, ~60-70 ms): end
            // the pictures where the sound ends, so both tracks have one length. Sound short by more than that is
            // missing for another reason (a stalled device, a capture run on game time): keep the pictures.
            const int64_t soundTicks = soundFrames * kVideoTimescale / std::max<int64_t>(1, cfg.sampleRate);
            if (soundTicks > 0 && soundTicks < videoTicks && videoTicks - soundTicks <= kVideoTimescale / 10)
                videoTicks = std::max<int64_t>(soundTicks, frameTicks);
        }
        size_t written = 0;
        for (size_t i = 0; i < heldVideo.size(); ++i) {
            const HeldVideo& h = heldVideo[i];
            if (i > 0 && h.dts - t0 >= videoTicks) break;
            const int64_t next = std::min<int64_t>(i + 1 < heldVideo.size() ? heldVideo[i + 1].dts : h.dts + frameTicks, t0 + videoTicks);
            if (!w.writeSample(vt, h.s.data, h.dts - t0, uint32_t(std::max<int64_t>(1, next - h.dts)), h.s.sync,
                               int32_t(to90k(h.s.ptsUs) - h.dts)))
                return done("mux: " + w.error());
            ++written;
        }
        r.frames = written;
        r.durationUs = videoTicks * 1000000 / kVideoTimescale;
        int64_t dts = 0;
        for (const Part& part : parts) {
            if (!w.writeSample(at, part.data, dts, part.frames, part.sync)) return done("mux: " + w.error());
            dts += part.frames;
        }
        if (!w.finish()) return done("mux: " + w.error());
        r.bytes = f.position();
        if (!f.close()) return done("file write error");
        std::fprintf(stderr, "[clip] replay saved: %llu pictures, %.2f s\n", (unsigned long long)r.frames, double(r.durationUs) / 1e6);
        done({});
    }

    // A platform encoder that refuses the clip's size or settings: record with the built-in Motion-JPEG instead.
    // Nothing but the file header has been written yet, so the file starts over as .mov.
    bool fallBackToBuiltin(VideoEncoderConfig vc) {
        if (venc->backend() == "builtin") return false;
        auto mjpeg = createVideoEncoder(Codec::Mjpeg);
        if (!mjpeg) return false;
        clipSize(srcW, srcH, std::min(cfg.maxWidth, 1280), std::min(cfg.maxHeight, 720), clipW, clipH, halvings);
        vc.width = clipW; vc.height = clipH;
        if (!clipW || !mjpeg->begin(vc)) return false;
        if (!reopen(false)) return false;
        std::fprintf(stderr, "[clip] %s refused %dx%d: recording with the built-in codec\n", std::string(venc->backend()).c_str(), vc.width, vc.height);
        venc = std::move(mjpeg);
        std::lock_guard<std::mutex> l(mu);
        status.videoBackend = "builtin";
        status.videoCodec = Codec::Mjpeg;
        return true;
    }

    // Starts the file over (only the header has been written): another extension and brand.
    bool reopen(bool mp4) {
        if (replay) return true;   // nothing written to a file in replay mode
        const std::string old = status.path, next = withExtension(cfg.path, mp4 ? ".mp4" : ".mov");
        file.close();
        std::error_code ec;
        std::filesystem::remove(old, ec);
        writer = MovieWriter{};
        if (!file.open(next) || !writer.begin(file, mp4 ? MovieWriter::Brand::Mp4 : MovieWriter::Brand::QuickTime)) {
            fail("cannot create the clip file");
            return false;
        }
        std::lock_guard<std::mutex> l(mu);
        status.path = next;
        return true;
    }

    // A platform audio encoder that fails before anything was written (a browser without an AAC encoder):
    // record the sound as PCM instead. The sound it already took is replaced by silence of the same length,
    // so the pictures and the sound stay in step; the clip becomes .mov (MP4 has no PCM).
    bool audioFallBack() {
        if (!aenc || tracksAdded || aenc->backend() == "builtin") return false;
        auto pcm = createAudioEncoder(Codec::PcmS16LE);
        if (!pcm || !pcm->begin(cfg.sampleRate, cfg.channels)) return false;
        std::fprintf(stderr, "[clip] %s audio encoder failed: recording the sound as PCM\n", std::string(aenc->backend()).c_str());
        aenc = std::move(pcm);
        earlyAudio.clear();
        if (!reopen(false)) return true;
        {
            std::lock_guard<std::mutex> l(mu);
            status.audioBackend = "builtin";
            status.audioCodec = Codec::PcmS16LE;
        }
        const uint64_t taken = soundFramesIn;
        soundFramesIn = 0;
        if (taken) {
            std::vector<float> silence(size_t(taken) * cfg.channels, 0.f);
            std::vector<EncodedSample> out;
            if (!aenc->encode(silence, out)) { fail("audio encoder builtin failed"); return true; }
            soundFramesIn = taken;
            audioOut(out);
        }
        return true;
    }

    // ---------------------------------------------------------------- pictures
    void fit(VideoFrame& f) {
        if (f.layout != PixelLayout::Rgba8 && (f.width != clipW || f.height != clipH || halvings)) f.makeRgba();
        if (f.layout != PixelLayout::Rgba8) return;
        if (f.width == srcW && f.height == srcH) {
            std::vector<uint32_t> tmp;
            int w = f.width, h = f.height;
            for (int i = 0; i < halvings; ++i) {
                rgbaHalve(f.rgba, w, h, tmp);
                f.rgba.swap(tmp);
                w = (w + 1) / 2; h = (h + 1) / 2;
            }
            if (w != clipW || h != clipH) {   // drop the odd last column / row
                std::vector<uint32_t> even(size_t(clipW) * size_t(clipH));
                for (int y = 0; y < clipH; ++y)
                    std::memcpy(even.data() + size_t(y) * size_t(clipW), f.rgba.data() + size_t(y) * size_t(w), size_t(clipW) * 4);
                f.rgba.swap(even);
            }
        } else {   // size changed mid-recording (window resize): nearest pixel to the clip size
            std::vector<uint32_t> out(size_t(clipW) * size_t(clipH));
            for (int y = 0; y < clipH; ++y) {
                const size_t sy = size_t(std::min<int64_t>(f.height - 1, int64_t(y) * f.height / clipH));
                for (int x = 0; x < clipW; ++x)
                    out[size_t(y) * size_t(clipW) + size_t(x)] =
                        f.rgba[sy * size_t(f.width) + size_t(std::min<int64_t>(f.width - 1, int64_t(x) * f.width / clipW))];
            }
            f.rgba.swap(out);
        }
        f.width = clipW; f.height = clipH;
    }
    void picture(VideoFrame f) {
        if (failed) return;
        if (firstUs < 0) {
            firstUs = f.ptsUs;
            srcW = f.width; srcH = f.height;
            clipSize(f.width, f.height, cfg.maxWidth, cfg.maxHeight, clipW, clipH, halvings);
            if (!clipW) return fail("picture too small to record");
            VideoEncoderConfig vc;
            vc.width = clipW; vc.height = clipH; vc.fpsNum = std::max(1, cfg.fps); vc.fpsDen = 1;
            vc.bitrateKbps = cfg.bitrateKbps; vc.keyframeInterval = std::max(1, cfg.fps) * (replay ? 1 : 2);   // replay cuts at sync pictures
            vc.quality = cfg.quality;
            if (!venc->begin(vc) && !fallBackToBuiltin(vc)) return fail(std::string("video encoder ") + std::string(venc->backend()) + " refused " +
                                              std::to_string(clipW) + "x" + std::to_string(clipH));
            videoBegun = true;
            // Sound before the first picture is not part of the clip.
            const uint64_t skip = uint64_t(std::max<int64_t>(0, firstUs)) * cfg.sampleRate / 1000000 * cfg.channels;
            std::vector<float> rest;
            if (skip < soundBeforePicture.size()) rest.assign(soundBeforePicture.begin() + ptrdiff_t(skip), soundBeforePicture.end());
            soundBeforePicture.clear();
            soundBeforePicture.shrink_to_fit();
            sound(rest);
        }
        fit(f);
        if (venc->inputLayout() == PixelLayout::Nv12 && f.layout == PixelLayout::Rgba8) {
            YuvImage y;
            y.colorSpace = {YuvMatrix::Bt709, YuvRange::Limited};
            if (!rgbaToNv12(f.rgba, f.width, f.height, y)) return fail("RGBA -> NV12");
            f.yuv = std::move(y);
            f.rgba.clear();
            f.layout = PixelLayout::Nv12;
        }
        f.ptsUs -= firstUs;
        f.durationUs = 1000000 / std::max(1, cfg.fps);
        std::vector<EncodedSample> out;
        if (!venc->encode(f, out)) return fail(std::string("video encoder ") + std::string(venc->backend()) + " failed");
        venc->collect(out);
        videoOut(out);
        publish();
    }
    void sound(std::span<const float> s) {
        if (!aenc || failed || s.empty()) return;
        if (!videoBegun) { soundBeforePicture.insert(soundBeforePicture.end(), s.begin(), s.end()); return; }
        const size_t whole = s.size() - s.size() % cfg.channels;
        std::vector<EncodedSample> out;
        if (!aenc->encode(s.first(whole), out)) {
            if (!audioFallBack()) return fail(std::string("audio encoder ") + std::string(aenc->backend()) + " failed");
            if (failed || !aenc->encode(s.first(whole), out)) return fail("audio encoder builtin failed");
        }
        soundFramesIn += whole / cfg.channels;
        aenc->collect(out);
        audioOut(out);
    }

    // ---------------------------------------------------------------- end
    // Starts the drain once; true when everything is written (asynchronous encoders may need several calls).
    bool finishStep() {
        if (done) return true;
        std::vector<EncodedSample> out;
        if (!finishing) {
            finishing = true;
            {   // pictures dropped at the end still count as time on screen (the last written picture stays)
                std::lock_guard<std::mutex> l(mu);
                if (droppedEndUs != INT64_MIN && firstUs >= 0) lastVideoEndUs = std::max(lastVideoEndUs, droppedEndUs - firstUs);
            }
            // The last picture stays on screen until the clip stops: a game frame that took long (or the stop key
            // pressed well after the last picture) must not leave the sound running past the picture track.
            if (aenc && cfg.sampleRate)
                lastVideoEndUs = std::max(lastVideoEndUs, int64_t(soundFramesIn * 1000000 / cfg.sampleRate));
            if (!failed && videoBegun) {
                if (!venc->finish(out)) fail("video encoder finish");
                videoOut(out);
                if (aenc) {
                    // Pad the sound to the picture length (no audio device, a quiet start).
                    const uint64_t wantFrames = uint64_t(std::max<int64_t>(0, lastVideoEndUs)) * cfg.sampleRate / 1000000;
                    if (soundFramesIn < wantFrames) {
                        std::vector<float> silence(size_t(wantFrames - soundFramesIn) * cfg.channels, 0.f);
                        sound(silence);
                    }
                    if (!aenc->finish(out)) {
                        if (audioFallBack()) { if (!failed && !aenc->finish(out)) fail("audio encoder finish"); }
                        else fail("audio encoder finish");
                    }
                    audioOut(out);
                }
            }
        }
        if (!failed && videoBegun) {
            venc->collect(out);
            videoOut(out);
            if (aenc) { aenc->collect(out); audioOut(out); }
            if (venc->inFlight() || (aenc && aenc->inFlight())) return false;
            if (!tracksAdded && !earlyVideo.empty()) addTracks();
            if (havePending && tracksAdded) {
                const uint32_t dur = uint32_t(std::max<int64_t>(1, to90k(lastVideoEndUs) - pendingDts));
                if (!writer.writeSample(videoTrack, pending.data, pendingDts, dur, pending.sync,
                                        int32_t(to90k(pending.ptsUs) - pendingDts)))
                    fail("mux: " + writer.error());
                else { std::lock_guard<std::mutex> l(mu); ++status.frames; }
                havePending = false;
            }
        }
        if (replay) {   // nothing to close: saveReplay() wrote the files
            done = true;
            std::lock_guard<std::mutex> l(mu);
            status.recording = false;
            status.finished = true;
            return true;
        }
        if (!videoBegun && !failed) fail("no pictures were recorded");
        if (tracksAdded && !writer.finish() && !failed) fail("mux: " + writer.error());
        publish();
        if (!file.close() && !failed) fail("file write error");
        if (!tracksAdded) {   // nothing usable: remove the empty file
            std::error_code ec;
            std::filesystem::remove(status.path, ec);
        }
        done = true;
        std::lock_guard<std::mutex> l(mu);
        status.recording = false;
        status.finished = true;
        status.bytes = tracksAdded ? status.bytes : 0;
        return true;
    }

    // Runs queued jobs; when stop was requested and the queue is empty, finishes. True when done.
    bool step(bool wait) {
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> l(mu);
                if (wait) cv.wait(l, [&] { return !jobs.empty() || stopRequested; });
                if (jobs.empty()) {
                    if (!stopRequested) return false;
                    l.unlock();
                    if (finishStep()) return true;
                    if (!wait) return false;
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    continue;
                }
                job = std::move(jobs.front());
                jobs.pop_front();
                if (job.picture) --queuedPictures;
            }
            if (!job.savePath.empty()) {
                // what the encoders finished so far goes in too
                std::vector<EncodedSample> out;
                if (videoBegun && !failed) { venc->collect(out); videoOut(out); }
                if (aenc && !failed) { aenc->collect(out); audioOut(out); }
                saveHeld(job.savePath);
            } else if (job.picture) picture(std::move(job.frame));
            else sound(job.sound);
        }
    }
};

ClipRecorder::ClipRecorder() = default;
ClipRecorder::~ClipRecorder() { stop(); }

bool ClipRecorder::start(const ClipConfig& config, std::string* error) {
    stop();
    auto m = std::make_shared<Impl>();
    m->cfg = config;
    m->cfg.fps = std::clamp(m->cfg.fps, 1, 240);
    m->cfg.channels = std::clamp<uint16_t>(m->cfg.channels, 1, 8);
    if (!m->cfg.sampleRate) m->cfg.sampleRate = 48000;
    auto bad = [&](std::string why) { if (error) *error = std::move(why); return false; };
    if (m->cfg.path.empty() && m->cfg.replaySeconds <= 0) return bad("no output path");
    std::string why;
    m->venc = createVideoEncoder(m->cfg.video, &why);
    if (!m->venc) return bad("no video encoder: " + why);
    if (m->cfg.sound) {
        // An MP4-friendly video codec asks for AAC first; PCM (built-in) otherwise.
        m->aenc = createAudioEncoder(m->cfg.audio, &why);
        if (!m->aenc) return bad("no audio encoder: " + why);
        bool begun = m->aenc->begin(m->cfg.sampleRate, m->cfg.channels);
        if (!begun && m->aenc->backend() != "builtin" && m->cfg.audio == Codec::Unknown) {   // "best available": PCM then
            std::fprintf(stderr, "[clip] %s refused the sound: recording it as PCM\n", std::string(m->aenc->backend()).c_str());
            m->aenc = createAudioEncoder(Codec::PcmS16LE, &why);
            if (!m->aenc) return bad("no audio encoder: " + why);
            begun = m->aenc->begin(m->cfg.sampleRate, m->cfg.channels);
        }
        if (!begun)
            return bad(std::string("audio encoder ") + std::string(m->aenc->backend()) + " refused " +
                       std::to_string(m->cfg.sampleRate) + " Hz x" + std::to_string(m->cfg.channels));
    }
    if (m->venc->backend() == "builtin") {   // software Motion-JPEG on one thread: keep it real time
        m->cfg.maxWidth = std::min(m->cfg.maxWidth, 1280);
        m->cfg.maxHeight = std::min(m->cfg.maxHeight, 720);
    }
    m->replay = m->cfg.replaySeconds > 0;
    if (!m->replay) {   // instant replay writes only on saveReplay()
        const bool mp4 = isMp4Codec(m->venc->codec()) && (!m->aenc || isMp4Codec(m->aenc->codec()));
        m->status.path = withExtension(m->cfg.path, mp4 ? ".mp4" : ".mov");
        std::error_code ec;
        const auto parent = std::filesystem::path(m->status.path).parent_path();
        if (!parent.empty()) std::filesystem::create_directories(parent, ec);
        if (!m->file.open(m->status.path)) return bad("cannot create the clip file");
        if (!m->writer.begin(m->file, mp4 ? MovieWriter::Brand::Mp4 : MovieWriter::Brand::QuickTime)) return bad("mux: " + m->writer.error());
    }
    m->status.recording = true;
    m->status.videoBackend = std::string(m->venc->backend());
    m->status.videoCodec = m->venc->codec();
    if (m->aenc) { m->status.audioBackend = std::string(m->aenc->backend()); m->status.audioCodec = m->aenc->codec(); }
    impl_ = m;
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    if (m->cfg.threaded) m->worker = std::thread([m] { m->step(true); });
#else
    m->cfg.threaded = false;
#endif
    return true;
}

bool ClipRecorder::recording() const {
    if (!impl_) return false;
    std::lock_guard<std::mutex> l(impl_->mu);
    return impl_->status.recording && !impl_->stopRequested;
}

bool ClipRecorder::frameDue(int64_t timeUs) const {
    if (!recording()) return false;
    std::lock_guard<std::mutex> l(impl_->mu);
    const int64_t period = 1000000 / impl_->cfg.fps;
    if (impl_->cfg.maxSeconds > 0 && double(timeUs) > impl_->cfg.maxSeconds * 1e6) return false;
    return impl_->lastTakenUs == INT64_MIN || timeUs + period / 8 >= impl_->lastTakenUs + period;
}

bool ClipRecorder::pushFrame(int width, int height, std::vector<uint8_t> rgba, int64_t timeUs) {
    if (width <= 0 || height <= 0 || rgba.size() != size_t(width) * size_t(height) * 4) return false;
    VideoFrame f;
    f.width = width; f.height = height; f.ptsUs = timeUs; f.layout = PixelLayout::Rgba8;
    f.rgba.resize(size_t(width) * size_t(height));
    std::memcpy(f.rgba.data(), rgba.data(), rgba.size());   // little-endian R,G,B,A words
    return pushFrame(std::move(f));
}

bool ClipRecorder::pushFrame(VideoFrame frame) {
    if (!impl_) return false;
    Impl& m = *impl_;
    {
        std::lock_guard<std::mutex> l(m.mu);
        if (!m.status.recording || m.stopRequested) return false;
        const int64_t period = 1000000 / m.cfg.fps;
        const bool late = m.cfg.maxSeconds > 0 && double(frame.ptsUs) > m.cfg.maxSeconds * 1e6;
        const bool early = m.lastTakenUs != INT64_MIN && frame.ptsUs + period / 8 < m.lastTakenUs + period;
        if (early) return false;
        if (!late && m.lastTakenUs != INT64_MIN) {
            const int64_t slots = (frame.ptsUs - m.lastTakenUs + period / 2) / period;
            if (slots > 1) m.status.missed += uint64_t(slots - 1);
        }
        if (late || m.queuedPictures >= std::max<size_t>(1, m.cfg.maxQueuedFrames) || !m.status.ok) {
            ++m.status.dropped;
            if (!late) { m.droppedEndUs = std::max(m.droppedEndUs, frame.ptsUs + period); m.lastTakenUs = frame.ptsUs; }
            return false;
        }
        m.lastTakenUs = frame.ptsUs;
        Job j;
        j.picture = true;
        j.frame = std::move(frame);
        m.jobs.push_back(std::move(j));
        ++m.queuedPictures;
    }
    m.cv.notify_one();
    return true;
}

void ClipRecorder::pushSound(std::span<const float> interleaved) {
    if (!impl_ || interleaved.empty()) return;
    Impl& m = *impl_;
    {
        std::lock_guard<std::mutex> l(m.mu);
        if (!m.status.recording || m.stopRequested || !m.cfg.sound) return;
        if (!m.jobs.empty() && !m.jobs.back().picture && m.jobs.back().savePath.empty()) {
            m.jobs.back().sound.insert(m.jobs.back().sound.end(), interleaved.begin(), interleaved.end());
        } else {
            Job j;
            j.sound.assign(interleaved.begin(), interleaved.end());
            m.jobs.push_back(std::move(j));
        }
    }
    m.cv.notify_one();
}

void ClipRecorder::pump() {
    if (!impl_ || impl_->cfg.threaded) return;
    if (!impl_->done) impl_->step(false);
}

bool ClipRecorder::stop(ClipStatus* result) {
    if (!impl_) { if (result) *result = {}; return false; }
    Impl& m = *impl_;
    {
        std::lock_guard<std::mutex> l(m.mu);
        m.stopRequested = true;
    }
    m.cv.notify_one();
    if (m.cfg.threaded) {
        if (m.worker.joinable()) m.worker.join();
    } else {
        m.step(false);
    }
    const ClipStatus s = status();
    if (result) *result = s;
    return s.ok && (s.finished || !m.cfg.threaded);
}

bool ClipRecorder::finished() const {
    if (!impl_) return true;
    std::lock_guard<std::mutex> l(impl_->mu);
    return impl_->status.finished;
}

bool ClipRecorder::saveReplay(const std::string& path) {
    if (!impl_ || path.empty()) return false;
    Impl& m = *impl_;
    {
        std::lock_guard<std::mutex> l(m.mu);
        if (m.cfg.replaySeconds <= 0 || !m.status.recording || m.stopRequested) return false;
        Job j;
        j.savePath = path;
        m.jobs.push_back(std::move(j));
    }
    m.cv.notify_one();
    return true;
}

ReplayStatus ClipRecorder::replayStatus() const {
    if (!impl_) return {};
    std::lock_guard<std::mutex> l(impl_->mu);
    return impl_->replayResult;
}

ClipStatus ClipRecorder::status() const {
    if (!impl_) return {};
    std::lock_guard<std::mutex> l(impl_->mu);
    ClipStatus s = impl_->status;
    if (impl_->stopRequested) s.recording = false;
    return s;
}

} // namespace aiverse::video
