// REEL stage V1 core tests: color conversion, MP4/MOV mux + demux, built-in Motion-JPEG/PCM codec, media clock,
// CPU frame reader, hostile input. Also a small CLI used by tests/video/video_ffmpeg_interop.py:
//   aiverse_video_core_test --write <out.mov|out.mp4> <frames> <width> <height> [rotation]   synthetic clip with sound
//   aiverse_video_core_test --probe <file>                                       JSON summary of the container
//   aiverse_video_core_test --frame <file> <index> <out.rgba>                     decoded picture as raw RGBA8
#include "engine/video/Mp4.h"
#include "engine/video/VideoClock.h"
#include "engine/video/VideoCodec.h"
#include "engine/video/VideoColor.h"
#include "engine/video/VideoFrameReader.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace aiverse::video;

namespace {
int failures = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

uint32_t rgbaWord(int r, int g, int b) { return uint32_t(r) | uint32_t(g) << 8 | uint32_t(b) << 16 | 0xff000000u; }
int channel(uint32_t p, int c) { return int((p >> (8 * c)) & 255u); }

// Smooth pattern that moves with the frame number (JPEG-friendly, so PSNR checks are meaningful).
std::vector<uint32_t> pattern(int w, int h, int frame) {
    std::vector<uint32_t> px(size_t(w) * size_t(h));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int r = (x * 255) / std::max(1, w - 1);
            const int g = (y * 255) / std::max(1, h - 1);
            const int b = int(127.5 + 127.5 * std::sin((x + y + frame * 7) * 0.05));
            px[size_t(y) * size_t(w) + size_t(x)] = rgbaWord(r, g, b);
        }
    // A moving square makes every frame distinct.
    const int s = std::max(2, w / 8), ox = (frame * 5) % std::max(1, w - s), oy = h / 3;
    for (int y = oy; y < std::min(h, oy + s); ++y)
        for (int x = ox; x < ox + s; ++x) px[size_t(y) * size_t(w) + size_t(x)] = rgbaWord(250, 250, 250);
    return px;
}

double psnr(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    if (a.size() != b.size() || a.empty()) return 0;
    double se = 0;
    for (size_t i = 0; i < a.size(); ++i)
        for (int c = 0; c < 3; ++c) { const double d = channel(a[i], c) - channel(b[i], c); se += d * d; }
    const double mse = se / double(a.size() * 3);
    return mse <= 0 ? 99.0 : 10.0 * std::log10(255.0 * 255.0 / mse);
}

// ---------------------------------------------------------------- color

void testColor() {
    const YuvColorSpace spaces[] = {{YuvMatrix::Bt601, YuvRange::Limited}, {YuvMatrix::Bt601, YuvRange::Full},
                                    {YuvMatrix::Bt709, YuvRange::Limited}, {YuvMatrix::Bt709, YuvRange::Full}};
    for (const auto cs : spaces) {
        const auto k = yuvToRgbCoefficients(cs);
        const bool limited = cs.range == YuvRange::Limited;
        // Black and white.
        CHECK(yuvToRgbaPixel(limited ? 16 : 0, 128, 128, k) == rgbaWord(0, 0, 0));
        CHECK(yuvToRgbaPixel(limited ? 235 : 255, 128, 128, k) == rgbaWord(255, 255, 255));
        // RGB -> NV12 -> RGB of a gradient image: luma exact path, chroma subsampled; flat 2x2 blocks round trip
        // within 2 LSB per channel.
        const int w = 37, h = 21;   // odd sizes exercise the edge repeat and padded strides
        std::vector<uint32_t> src(size_t(w) * h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) src[size_t(y) * w + x] = rgbaWord(((x / 2) * 13) & 255, ((y / 2) * 29) & 255, ((x / 2 + y / 2) * 7) & 255);
        YuvImage yuv;
        yuv.colorSpace = cs;
        CHECK(rgbaToNv12(src, w, h, yuv));
        CHECK(yuv.valid() && yuv.strideY % 4 == 0 && yuv.strideC % 4 == 0);
        std::vector<uint32_t> back(src.size());
        CHECK(yuvToRgba(yuv, back));
        int worst = 0;
        for (int y = 0; y < h - 1; ++y)   // last odd row/column blocks mix with the repeated edge
            for (int x = 0; x < w - 1; ++x)
                for (int c = 0; c < 3; ++c)
                    worst = std::max(worst, std::abs(channel(src[size_t(y) * w + x], c) - channel(back[size_t(y) * w + x], c)));
        if (worst > (limited ? 3 : 2)) std::fprintf(stderr, "  color round trip worst %d LSB\n", worst);
        CHECK(worst <= (limited ? 3 : 2));
    }
    // I420 and NV12 decode identically.
    YuvImage nv = YuvImage::allocate(6, 4, YuvLayout::Nv12, {}), i4 = YuvImage::allocate(6, 4, YuvLayout::I420, {});
    for (size_t i = 0; i < nv.y.size(); ++i) nv.y[i] = i4.y[i] = uint8_t(16 + (i * 37) % 219);
    for (int cy = 0; cy < 2; ++cy)
        for (int cx = 0; cx < 3; ++cx) {
            const uint8_t u = uint8_t(40 + cx * 50 + cy), v = uint8_t(200 - cx * 40 - cy);
            nv.u[size_t(cy) * nv.strideC + size_t(cx) * 2] = u; nv.u[size_t(cy) * nv.strideC + size_t(cx) * 2 + 1] = v;
            i4.u[size_t(cy) * i4.strideC + size_t(cx)] = u; i4.v[size_t(cy) * i4.strideC + size_t(cx)] = v;
        }
    std::vector<uint32_t> a(24), b(24);
    CHECK(yuvToRgba(nv, a) && yuvToRgba(i4, b) && a == b);
    // Reference values: BT.709 limited 75% red bar (Y 51, U 109, V 212) -> (191, 0, 0) within 1 LSB.
    const uint32_t red = yuvToRgbaPixel(51, 109, 212, yuvToRgbCoefficients({YuvMatrix::Bt709, YuvRange::Limited}));
    CHECK(std::abs(channel(red, 0) - 191) <= 1 && channel(red, 1) <= 1 && channel(red, 2) <= 1);
}

// ---------------------------------------------------------------- container + codec

struct ClipSpec { int frames = 12, w = 64, h = 48, fps = 30; uint32_t rate = 48000; uint16_t channels = 2; };

bool writeClip(ByteSink& sink, MovieWriter::Brand brand, const ClipSpec& c, std::string& err, bool co64 = false, int rotation = 0) {
    MovieWriter mw;
    if (!mw.begin(sink, brand)) { err = mw.error(); return false; }
    mw.forceLargeOffsets(co64);
    auto venc = createVideoEncoder(Codec::Mjpeg, &err);
    auto aenc = createAudioEncoder(Codec::PcmS16LE, &err);
    if (!venc || !aenc) return false;
    VideoEncoderConfig vc;
    vc.width = c.w; vc.height = c.h; vc.fpsNum = c.fps; vc.quality = 92;
    if (!venc->begin(vc) || !aenc->begin(c.rate, c.channels)) { err = "encoder begin"; return false; }
    const uint32_t vt = mw.addVideoTrack({Codec::Mjpeg, uint16_t(c.w), uint16_t(c.h), uint32_t(c.fps), {}, rotation});
    const uint32_t at = mw.addAudioTrack({Codec::PcmS16LE, c.rate, c.channels, {}});
    if (!vt || !at) { err = mw.error(); return false; }
    const uint32_t framesPerVideo = c.rate / uint32_t(c.fps);
    for (int i = 0; i < c.frames; ++i) {
        VideoFrame f;
        f.width = c.w; f.height = c.h; f.rgba = pattern(c.w, c.h, i);
        f.ptsUs = int64_t(i) * 1000000 / c.fps;
        std::vector<EncodedSample> es;
        if (!venc->encode(f, es) || es.size() != 1) { err = "video encode"; return false; }
        if (!mw.writeSample(vt, es[0].data, i, 1, true)) { err = mw.error(); return false; }
        // Interleave one video frame worth of sound: a 440 Hz tone, right channel inverted.
        std::vector<float> pcm(size_t(framesPerVideo) * c.channels);
        for (uint32_t s = 0; s < framesPerVideo; ++s) {
            const double t = double(uint32_t(i) * framesPerVideo + s) / c.rate;
            const float v = float(0.5 * std::sin(2 * 3.14159265358979 * 440 * t));
            for (uint16_t ch = 0; ch < c.channels; ++ch) pcm[size_t(s) * c.channels + ch] = ch & 1 ? -v : v;
        }
        std::vector<EncodedSample> as;
        if (!aenc->encode(pcm, as) || as.size() != 1) { err = "audio encode"; return false; }
        if (!mw.writeSample(at, as[0].data, int64_t(i) * framesPerVideo, 0, true)) { err = mw.error(); return false; }
    }
    if (!mw.finish()) { err = mw.error(); return false; }
    return true;
}

void testRoundTrip(MovieWriter::Brand brand, bool co64) {
    const ClipSpec c;
    MemorySink sink;
    std::string err;
    CHECK(writeClip(sink, brand, c, err, co64));
    if (!err.empty()) std::fprintf(stderr, "  write: %s\n", err.c_str());
    MemorySource src(sink.bytes);
    auto movie = readMovie(src, &err);
    CHECK(movie.has_value());
    if (!movie) { std::fprintf(stderr, "  read: %s\n", err.c_str()); return; }
    CHECK(movie->quicktime == (brand == MovieWriter::Brand::QuickTime));
    CHECK(movie->tracks.size() == 2);
    const Track* v = movie->firstTrack(TrackKind::Video);
    const Track* a = movie->firstTrack(TrackKind::Audio);
    CHECK(v && a);
    if (!v || !a) return;
    CHECK(v->codec == Codec::Mjpeg && v->width == c.w && v->height == c.h && v->timescale == uint32_t(c.fps));
    CHECK(v->samples.size() == size_t(c.frames));
    CHECK(v->toMicroseconds(int64_t(v->duration)) == int64_t(c.frames) * 1000000 / c.fps);
    CHECK(a->codec == Codec::PcmS16LE && a->sampleRate == c.rate && a->channels == c.channels && a->bitsPerSample == 16);
    CHECK(a->samples.size() == size_t(c.frames));   // one chunk per video frame, collapsed
    CHECK(a->duration == uint64_t(c.frames) * (c.rate / c.fps));
    CHECK(movie->durationMicroseconds() == 400000);

    VideoFrameReader r;
    CHECK(r.open(std::make_unique<MemorySource>(sink.bytes), &err));
    CHECK(r.videoBackend() == "builtin");
    VideoFrame f;
    int n = 0;
    double worst = 99;
    while (r.next(f)) {
        CHECK(f.width == c.w && f.height == c.h && f.ptsUs == int64_t(n) * 1000000 / c.fps);
        worst = std::min(worst, psnr(f.rgba, pattern(c.w, c.h, n)));
        ++n;
    }
    CHECK(n == c.frames);
    CHECK(worst > 30.0);
    // Seek to the middle of frame 7.
    CHECK(r.seek(7 * 1000000 / c.fps + 1000));
    CHECK(r.next(f) && f.ptsUs == 7 * 1000000 / c.fps);
    // Sound: the full tone back within 16-bit quantization.
    AudioBlock blk;
    size_t frames = 0;
    double maxErr = 0;
    while (r.nextAudio(blk)) {
        CHECK(blk.channels == c.channels && blk.sampleRate == c.rate);
        for (size_t s = 0; s < blk.frames(); ++s, ++frames) {
            const double want = 0.5 * std::sin(2 * 3.14159265358979 * 440 * double(frames) / c.rate);
            maxErr = std::max(maxErr, std::abs(blk.samples[s * c.channels] - want));
            maxErr = std::max(maxErr, std::abs(blk.samples[s * c.channels + 1] + want));
        }
    }
    CHECK(frames == size_t(c.frames) * (c.rate / c.fps));
    CHECK(maxErr < 1.0 / 16384);
    CHECK(r.seekAudio(200000) && r.nextAudio(blk) && blk.ptsUs == 200000);
}

// Opaque H.264-style samples with B-frame reordering, sync table and a start delay: container fields only.
void testH264Tables() {
    MemorySink sink;
    MovieWriter mw;
    CHECK(mw.begin(sink, MovieWriter::Brand::Mp4));
    const std::vector<uint8_t> avcc = {1, 0x64, 0, 0x1f, 0xff, 0xe1, 0, 4, 0x67, 0x64, 0, 0x1f, 1, 0, 4, 0x68, 0xee, 0x3c, 0x80};
    const uint32_t t = mw.addVideoTrack({Codec::H264, 1920, 1080, 90000, avcc, 90});
    const uint32_t a = mw.addAudioTrack({Codec::Aac, 48000, 2, {0x11, 0x90}});
    CHECK(t == 1 && a == 2);
    // Decode order I P B B P B B with ctts: pts = dts + offset.
    const int32_t cts[] = {3000, 9000, 3000, 3000, 9000, 3000, 3000};
    const bool sync[] = {true, false, false, false, false, false, false};
    for (int i = 0; i < 7; ++i) {
        std::vector<uint8_t> data(size_t(100 + i * 10), uint8_t(i));
        CHECK(mw.writeSample(t, data, int64_t(i) * 3000, 3000, sync[i], cts[i]));
    }
    for (int i = 0; i < 3; ++i) {
        std::vector<uint8_t> data(200, uint8_t(0xa0 + i));
        CHECK(mw.writeSample(a, data, int64_t(i) * 1024, 1024, true));
    }
    CHECK(mw.finish());
    MemorySource src(sink.bytes);
    std::string err;
    auto m = readMovie(src, &err);
    CHECK(m.has_value());
    if (!m) { std::fprintf(stderr, "  %s\n", err.c_str()); return; }
    const Track* v = m->firstTrack(TrackKind::Video);
    const Track* au = m->firstTrack(TrackKind::Audio);
    CHECK(v && v->codec == Codec::H264 && v->fourcc == "avc1" && v->codecConfig == avcc && v->width == 1920 && v->rotation == 90);
    CHECK(au && au->codec == Codec::Aac && au->codecConfig == std::vector<uint8_t>({0x11, 0x90}) && au->samples.size() == 3);
    if (!v || !au) return;
    CHECK(v->samples.size() == 7);
    for (size_t i = 0; i < v->samples.size() && i < 7; ++i) {
        CHECK(v->samples[i].pts == int64_t(i) * 3000 + cts[i]);
        CHECK(v->samples[i].sync == sync[i]);
        CHECK(v->samples[i].size == 100 + i * 10);
        std::vector<uint8_t> data;
        CHECK(readSample(src, v->samples[i], data) && data.size() == 100 + i * 10 && data[0] == uint8_t(i));
    }
    CHECK(v->syncSampleAtOrBefore(5000000) == 0);
    CHECK(au->presentationOffset == 0);

    // AAC priming (V4b): an edit list starts presentation after the encoder delay; the track and movie lengths
    // leave the priming out. ffmpeg honours the same edit list (video_ffmpeg_interop, clips from encoders).
    MemorySink primed;
    MovieWriter pw;
    CHECK(pw.begin(primed, MovieWriter::Brand::Mp4));
    MovieWriter::AudioTrackDesc ad{Codec::Aac, 48000, 2, {0x11, 0x90}};
    ad.primingFrames = 2112;
    const uint32_t pa = pw.addAudioTrack(ad);
    for (int i = 0; i < 50; ++i) CHECK(pw.writeSample(pa, std::vector<uint8_t>(64, uint8_t(i)), int64_t(i) * 1024, 1024, true));
    CHECK(pw.finish());
    MemorySource ps(primed.bytes);
    auto pm = readMovie(ps, &err);
    const Track* pt = pm ? pm->firstTrack(TrackKind::Audio) : nullptr;
    CHECK(pt && pt->presentationOffset == 2112);
    // 50 * 1024 - 2112 = 49088 frames = 1022.67 ms presented
    CHECK(pm && pm->durationMicroseconds() >= 1022000 && pm->durationMicroseconds() <= 1023000);
}

void testMuxerErrors() {
    MemorySink sink;
    MovieWriter mw;
    CHECK(mw.begin(sink, MovieWriter::Brand::Mp4));
    CHECK(mw.addVideoTrack({Codec::H264, 64, 64, 90000, {}}) == 0);   // missing avcC
    const uint32_t t = mw.addVideoTrack({Codec::Mjpeg, 64, 64, 30, {}});
    CHECK(t == 1);
    const std::vector<uint8_t> d(10, 1);
    CHECK(!mw.writeSample(t, d, 5, 1, true));     // first sample must start at 0
    CHECK(mw.writeSample(t, d, 0, 1, true));
    CHECK(!mw.writeSample(t, d, 0, 1, true));     // time goes backwards
    CHECK(mw.addAudioTrack({Codec::PcmS16LE, 48000, 2, {}}) == 0);   // tracks after samples
    CHECK(mw.writeSample(t, d, 3, 1, true));      // gap lengthens the previous sample
    CHECK(mw.finish());
    MemorySource src(sink.bytes);
    auto m = readMovie(src);
    CHECK(m && m->tracks.size() == 1 && m->tracks[0].samples.size() == 2 && m->tracks[0].samples[1].pts == 3);
}

// Truncations and random corruption must fail cleanly (run under ASan/UBSan in CI builds).
void testHostileInput() {
    MemorySink sink;
    std::string err;
    CHECK(writeClip(sink, MovieWriter::Brand::Mp4, ClipSpec{4, 16, 16, 30, 8000, 1}, err));
    const auto good = sink.bytes;
    for (size_t cut = 0; cut < good.size(); cut += std::max<size_t>(1, good.size() / 97)) {
        std::vector<uint8_t> bad(good.begin(), good.begin() + long(cut));
        MemorySource src(bad);
        auto m = readMovie(src);
        if (m) for (const auto& t : m->tracks) for (const auto& s : t.samples) { std::vector<uint8_t> d; (void)readSample(src, s, d); }
    }
    uint64_t seed = 12345;
    for (int round = 0; round < 400; ++round) {
        std::vector<uint8_t> bad = good;
        for (int k = 0; k < 8; ++k) {
            seed = seed * 6364136223846793005ull + 1442695040888963407ull;
            bad[size_t(seed >> 33) % bad.size()] = uint8_t(seed >> 13);
        }
        VideoFrameReader r;
        if (r.open(std::make_unique<MemorySource>(bad))) {
            VideoFrame f;
            for (int i = 0; i < 8 && r.next(f); ++i) {}
            AudioBlock b;
            for (int i = 0; i < 8 && r.nextAudio(b); ++i) {}
        }
    }
    // A sample table that claims far more data than the file holds fails at once (no giant allocation): constant
    // sample size 1000 x 40 million samples in a file of a few kilobytes.
    {
        std::vector<uint8_t> bad = good;
        bool patched = false;
        for (size_t i = 4; i + 16 <= bad.size() && !patched; ++i)
            if (bad[i] == 's' && bad[i + 1] == 't' && bad[i + 2] == 's' && bad[i + 3] == 'z') {
                const uint32_t vals[2] = {1000, 40000000};
                for (int v = 0; v < 2; ++v)
                    for (int b = 0; b < 4; ++b) bad[i + 8 + size_t(v) * 4 + size_t(b)] = uint8_t(vals[v] >> (24 - 8 * b));
                patched = true;
            }
        CHECK(patched);
        MemorySource src(bad);
        std::string why;
        CHECK(!readMovie(src, &why) && why.find("more data than the file") != std::string::npos);
        Sample huge;
        huge.offset = 16; huge.size = 0xffffffffu;
        std::vector<uint8_t> d;
        MemorySource whole(good);
        CHECK(!readSample(whole, huge, d) && d.empty());
    }
    MemorySource none(std::span<const uint8_t>{});
    CHECK(!readMovie(none, &err) && !err.empty());
}

// ---------------------------------------------------------------- clock

void testClock() {
    MediaClock c;
    c.setDuration(1000000);
    c.advance(500000);
    CHECK(c.position() == 0);   // paused
    c.play();
    c.advance(250000);
    CHECK(c.position() == 250000);
    c.setRate(2000);
    c.advance(250000);
    CHECK(c.position() == 750000);
    c.advance(500000);
    CHECK(c.ended() && !c.playing() && c.position() == 1000000);
    c.play();
    CHECK(c.position() == 0 && c.playing());
    c.setRate(1000);
    c.setLoop(true);
    c.advance(2300000);
    CHECK(c.position() == 300000 && c.loops() == 2 && c.playing());
    c.syncToAudio(3100000);
    CHECK(c.position() == 100000 && c.loops() == 3);
    c.seek(5000000);
    CHECK(c.position() == 1000000 % 1000000 || c.position() == 0);

    const int64_t q[] = {0, 33333, 66666, 100000};
    auto p = pickFrame(q, 70000);
    CHECK(p.index == 2 && p.dropped == 2 && !p.starving);
    p = pickFrame(q, 200000);
    CHECK(p.index == 3 && p.starving);
    p = pickFrame(std::span<const int64_t>(q + 1, 3), 1000);
    CHECK(p.index == -1 && !p.starving);
    CHECK(pickFrame({}, 0).starving);
}

// ---------------------------------------------------------------- CLI for the ffmpeg interop test

int cliWrite(const char* path, int frames, int w, int h, int rotation) {
    const std::string p = path;
    const bool mov = p.size() > 4 && p.substr(p.size() - 4) == ".mov";
    FileSink sink;
    if (!sink.open(p)) { std::fprintf(stderr, "cannot create output\n"); return 1; }
    std::string err;
    ClipSpec c;
    c.frames = frames; c.w = w; c.h = h;
    if (!writeClip(sink, mov ? MovieWriter::Brand::QuickTime : MovieWriter::Brand::Mp4, c, err, false, rotation)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    if (!sink.close()) return 1;
    // Also dump the reference pictures for comparison.
    for (int i = 0; i < frames; ++i) {
        const auto px = pattern(w, h, i);
        std::ofstream o(p + "." + std::to_string(i) + ".rgba", std::ios::binary);
        o.write(reinterpret_cast<const char*>(px.data()), std::streamsize(px.size() * 4));
    }
    return 0;
}

int cliProbe(const char* path) {
    FileSource src;
    if (!src.open(path)) return 1;
    std::string err;
    auto m = readMovie(src, &err);
    if (!m) { std::printf("{\"error\":\"%s\"}\n", err.c_str()); return 1; }
    std::printf("{\"brand\":\"%s\",\"duration_us\":%lld,\"tracks\":[", m->majorBrand.c_str(), (long long)m->durationMicroseconds());
    for (size_t i = 0; i < m->tracks.size(); ++i) {
        const auto& t = m->tracks[i];
        size_t syncs = 0;
        int64_t firstPts = t.samples.empty() ? 0 : INT64_MAX, lastPts = 0;
        uint64_t frames = 0;
        for (const auto& s : t.samples) {
            syncs += s.sync;
            firstPts = std::min(firstPts, s.pts - t.presentationOffset);
            lastPts = std::max(lastPts, s.pts - t.presentationOffset);
            frames += s.duration;
        }
        std::printf("%s{\"kind\":\"%s\",\"codec\":\"%.*s\",\"fourcc\":\"%s\",\"timescale\":%u,\"samples\":%zu,\"syncs\":%zu,"
                    "\"width\":%u,\"height\":%u,\"rotation\":%d,\"rate\":%u,\"channels\":%u,\"config_bytes\":%zu,"
                    "\"first_pts_us\":%lld,\"last_pts_us\":%lld,\"media_units\":%llu}",
                    i ? "," : "", t.kind == TrackKind::Video ? "video" : t.kind == TrackKind::Audio ? "audio" : "other",
                    int(codecName(t.codec).size()), codecName(t.codec).data(), t.fourcc.c_str(), t.timescale, t.samples.size(), syncs,
                    t.width, t.height, t.rotation, t.sampleRate, t.channels, t.codecConfig.size(),
                    (long long)t.toMicroseconds(firstPts), (long long)t.toMicroseconds(lastPts), (unsigned long long)frames);
    }
    std::printf("]}\n");
    return 0;
}

int cliFrame(const char* path, int index, const char* out) {
    VideoFrameReader r;
    std::string err;
    if (!r.open(path, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    VideoFrame f;
    for (int i = 0; i <= index; ++i) if (!r.next(f)) { std::fprintf(stderr, "no frame %d: %s\n", i, r.error().c_str()); return 1; }
    std::ofstream o(out, std::ios::binary);
    o.write(reinterpret_cast<const char*>(f.rgba.data()), std::streamsize(f.rgba.size() * 4));
    std::printf("{\"width\":%d,\"height\":%d,\"pts_us\":%lld}\n", f.width, f.height, (long long)f.ptsUs);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc >= 6 && std::strcmp(argv[1], "--write") == 0)
        return cliWrite(argv[2], std::atoi(argv[3]), std::atoi(argv[4]), std::atoi(argv[5]), argc >= 7 ? std::atoi(argv[6]) : 0);
    if (argc >= 3 && std::strcmp(argv[1], "--probe") == 0) return cliProbe(argv[2]);
    if (argc >= 5 && std::strcmp(argv[1], "--frame") == 0) return cliFrame(argv[2], std::atoi(argv[3]), argv[4]);
    testColor();
    testRoundTrip(MovieWriter::Brand::QuickTime, false);
    testRoundTrip(MovieWriter::Brand::Mp4, false);
    testRoundTrip(MovieWriter::Brand::Mp4, true);
    testH264Tables();
    testMuxerErrors();
    testHostileInput();
    testClock();
    if (failures) { std::printf("REEL video core: %d check(s) FAILED\n", failures); return 1; }
    std::printf("REEL video core: PASS\n");
    return 0;
}
