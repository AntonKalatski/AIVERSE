// REEL stage V3: codec configuration helpers (CodecConfig.h) - avcC/hvcC, Annex B, SPS, AAC config.
// Unit checks run without arguments. CLI for the ffmpeg cross-check (tests/video/video_codec_interop.py):
//   --probe <file>            prints one JSON line: codec, track size, SPS size/profile/level/bit depth/range
//   --annexb <file> <out>     writes the video track as an Annex B stream (parameter sets before keyframes)
#include "engine/video/CodecConfig.h"
#include "engine/video/Mp4.h"
#include "engine/video/VideoCodecPlatform.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

using namespace aiverse::video;

namespace {
int failures = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

// x264, 64x48 (no crop), profile High, level 1.0: the avcC of ffmpeg -f lavfi -i testsrc2=size=64x48 -c:v libx264
// (with the High-profile tail: chroma format, bit depths, no SPS extensions).
const std::vector<uint8_t> kAvcC = {
    0x01, 0x64, 0x00, 0x0a, 0xff, 0xe1, 0x00, 0x18, 0x67, 0x64, 0x00, 0x0a, 0xac, 0xd9, 0x44, 0x7b, 0x01, 0x10,
    0x00, 0x00, 0x03, 0x00, 0x10, 0x00, 0x00, 0x03, 0x01, 0x40, 0xf1, 0x22, 0x59, 0x60, 0x01, 0x00, 0x06, 0x68,
    0xeb, 0xe3, 0xcb, 0x22, 0xc0, 0xfd, 0xf8, 0xf8, 0x00};

void testUnits() {
    // Emulation prevention.
    const std::vector<uint8_t> esc = {0x00, 0x00, 0x03, 0x01, 0x00, 0x00, 0x03, 0x00, 0x03};
    CHECK((unescapeRbsp(esc) == std::vector<uint8_t>{0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x03}));
    // avcC + SPS.
    ParameterSets ps;
    std::string err;
    CHECK(parseAvcC(kAvcC, ps, &err));
    CHECK(ps.nalLengthSize == 4 && ps.sps.size() == 1 && ps.pps.size() == 1 && ps.vps.empty());
    SpsInfo sps;
    CHECK(parseH264Sps(ps.sps[0], sps));
    CHECK(sps.width == 64 && sps.height == 48 && sps.profile == 100 && sps.level == 10 && sps.chromaFormat == 1 && sps.bitDepth == 8);
    // Truncated / malformed configurations fail without reading past the end.
    for (size_t cut = 0; cut < kAvcC.size(); ++cut) {
        ParameterSets p;
        (void)parseAvcC(std::span<const uint8_t>(kAvcC.data(), cut), p);
        SpsInfo s;
        if (!ps.sps.empty()) (void)parseH264Sps(std::span<const uint8_t>(ps.sps[0].data(), std::min(cut, ps.sps[0].size())), s);
    }
    std::vector<uint8_t> bad = kAvcC;
    bad[7] = 0xff;   // SPS length past the end
    CHECK(!parseAvcC(bad, ps));
    // Length-prefixed <-> Annex B.
    const std::vector<uint8_t> sample = {0, 0, 0, 3, 0x65, 0xaa, 0xbb, 0, 0, 0, 2, 0x41, 0xcc};
    std::vector<uint8_t> out;
    CHECK(appendAnnexB(sample, 4, out));
    CHECK((out == std::vector<uint8_t>{0, 0, 0, 1, 0x65, 0xaa, 0xbb, 0, 0, 0, 1, 0x41, 0xcc}));
    const auto nals = splitAnnexB(out);
    CHECK(nals.size() == 2 && nals[0].size() == 3 && nals[1].size() == 2 && nals[1][0] == 0x41);
    CHECK(isKeyframeSample(sample, 4, false));
    const std::vector<uint8_t> pframe = {0, 0, 0, 2, 0x41, 0xcc};
    CHECK(!isKeyframeSample(pframe, 4, false));
    const std::vector<uint8_t> truncated = {0, 0, 0, 9, 0x65};
    std::vector<uint8_t> junk;
    CHECK(!appendAnnexB(truncated, 4, junk));
    // 3-byte start codes and trailing zeros.
    const std::vector<uint8_t> mixed = {0, 0, 1, 0x67, 0x10, 0, 0, 0, 0, 1, 0x68, 0x20, 0, 0, 1, 0x65};
    const auto m = splitAnnexB(mixed);
    CHECK(m.size() == 3 && m[0].size() == 2 && m[1].size() == 2 && m[2].size() == 1);
    // Colour space choice.
    SpsInfo hd; hd.height = 1080;
    CHECK(colorSpaceFor(hd).matrix == YuvMatrix::Bt709 && colorSpaceFor(hd).range == YuvRange::Limited);
    SpsInfo sd; sd.height = 480;
    CHECK(colorSpaceFor(sd).matrix == YuvMatrix::Bt601);
    SpsInfo full; full.height = 480; full.matrix = 1; full.fullRange = true;
    CHECK(colorSpaceFor(full).matrix == YuvMatrix::Bt709 && colorSpaceFor(full).range == YuvRange::Full);
    // AAC AudioSpecificConfig.
    AacConfig aac;
    CHECK(parseAudioSpecificConfig(std::vector<uint8_t>{0x11, 0x90}, aac) && aac.objectType == 2 && aac.sampleRate == 48000 && aac.channels == 2);
    CHECK(makeAudioSpecificConfig(2, 44100, 1) == (std::vector<uint8_t>{0x12, 0x08}));
    CHECK(parseAudioSpecificConfig(makeAudioSpecificConfig(2, 22050, 2), aac) && aac.sampleRate == 22050 && aac.channels == 2);
    // HE-AAC v1 (explicit SBR): object 5, 24 kHz core, 48 kHz output, then AAC-LC.
    CHECK(parseAudioSpecificConfig(std::vector<uint8_t>{0x2b, 0x11, 0x88, 0x00}, aac) && aac.sampleRate == 48000 && aac.objectType == 2);
    CHECK(!parseAudioSpecificConfig(std::vector<uint8_t>{0x11}, aac));
    // RFC 6381 codec strings.
    CHECK(codecString(Codec::H264, kAvcC) == "avc1.64000a");
    // hvcC head of an x265 Main stream, level 3.0 (90), progressive-source constraint 0x90 then zeros.
    const std::vector<uint8_t> hvcHead = {0x01, 0x01, 0x60, 0x00, 0x00, 0x00, 0x90, 0x00, 0x00, 0x00, 0x00, 0x00, 0x5a};
    CHECK(codecString(Codec::Hevc, hvcHead) == "hvc1.1.6.L90.90");
    CHECK(codecString(Codec::H264, std::vector<uint8_t>{1, 2}).empty() && codecString(Codec::Mjpeg, kAvcC).empty());
    // esds cookie: 03 <len> 00 00 00, 04 <len> 40 15 ..., 05 <len> ASC.
    const std::vector<uint8_t> asc = {0x11, 0x90};
    const auto esds = esdsDescriptor(asc);
    CHECK(esds.size() == 5 + 3 + 5 + 13 + 5 + 2);
    CHECK(esds[0] == 0x03 && esds[4] == 3 + 5 + 13 + 5 + 2 && esds[8] == 0x04 && esds[12] == 13 + 5 + 2 && esds[13] == 0x40);
    CHECK(esds[26] == 0x05 && esds[30] == 2 && esds[31] == 0x11 && esds[32] == 0x90);
    // Encoders (V4): x264's own avcC rebuilt from its SPS/PPS byte for byte, and Annex B access units -> MP4 samples.
    CHECK(parseAvcC(kAvcC, ps));
    CHECK(makeAvcC(ps) == kAvcC);
    CHECK(makeAvcC(ParameterSets{}).empty());
    std::vector<uint8_t> au = {0, 0, 0, 1, 0x09, 0x10};                         // access unit delimiter (dropped)
    au.insert(au.end(), {0, 0, 0, 1}); au.insert(au.end(), ps.sps[0].begin(), ps.sps[0].end());
    au.insert(au.end(), {0, 0, 1});    au.insert(au.end(), ps.pps[0].begin(), ps.pps[0].end());
    au.insert(au.end(), {0, 0, 0, 1, 0x65, 0x88, 0x84, 0, 0, 1, 0x65, 0x99});    // two IDR slices
    ParameterSets taken;
    const auto mp4 = lengthPrefixedFromAnnexB(au, &taken);
    CHECK((mp4 == std::vector<uint8_t>{0, 0, 0, 3, 0x65, 0x88, 0x84, 0, 0, 0, 2, 0x65, 0x99}));
    CHECK(taken.sps.size() == 1 && taken.pps.size() == 1 && makeAvcC(taken) == kAvcC);
    CHECK(isKeyframeSample(mp4, 4, false));
    const auto kept = lengthPrefixedFromAnnexB(au);   // without `take` the parameter sets stay in the sample
    CHECK(kept.size() == mp4.size() + 4 + ps.sps[0].size() + 4 + ps.pps[0].size());
}

// Plane copies of the platform backends (VideoCodecPlatform.h): strides, NV21 swap, P010 rounding, I420, YUYV.
void testPlaneCopies() {
    const YuvColorSpace cs{YuvMatrix::Bt601, YuvRange::Limited};
    const int w = 5, h = 3, cw = 3, ch = 2;   // odd sizes: chroma rounds up
    std::vector<uint8_t> yp(8 * h), uvp(8 * ch);
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) yp[size_t(y * 8 + x)] = uint8_t(10 * y + x);
    for (int y = 0; y < ch; ++y) for (int x = 0; x < cw; ++x) { uvp[size_t(y * 8 + 2 * x)] = uint8_t(100 + x); uvp[size_t(y * 8 + 2 * x + 1)] = uint8_t(200 + y); }
    VideoFrame f = nv12Frame(w, h, cs, yp.data(), 8, uvp.data(), 8, 42);
    CHECK(f.width == w && f.height == h && f.ptsUs == 42 && f.layout == PixelLayout::Nv12 && f.yuv.colorSpace == cs);
    CHECK(f.yuv.y[size_t(2 * f.yuv.strideY + 4)] == 24 && f.yuv.u[size_t(f.yuv.strideC + 4)] == 102 && f.yuv.u[size_t(f.yuv.strideC + 5)] == 201);
    VideoFrame s = nv12Frame(w, h, cs, yp.data(), 8, uvp.data(), 8, 0, true);
    CHECK(s.yuv.u[size_t(s.yuv.strideC + 4)] == 201 && s.yuv.u[size_t(s.yuv.strideC + 5)] == 102);
    // P010: sample in the high 10 bits; 0x3ff<<6 -> 255, 0x200<<6 = 0x8000 -> 128, 0x7f<<8 + 0x80 rounds up to 0x80.
    std::vector<uint8_t> py(2 * 2 * 2), puv(2 * 2 * 1);
    auto put = [](uint8_t* p, unsigned v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); };
    put(&py[0], 0x3ffu << 6); put(&py[2], 0x8000); put(&py[4], 0x7f80); put(&py[6], 0);
    put(&puv[0], 0x4000); put(&puv[2], 0xc000);
    VideoFrame p = p010Frame(2, 2, cs, py.data(), 4, puv.data(), 4, 0);
    CHECK(p.yuv.y[0] == 255 && p.yuv.y[1] == 128 && p.yuv.y[size_t(p.yuv.strideY)] == 128 && p.yuv.y[size_t(p.yuv.strideY) + 1] == 0);
    CHECK(p.yuv.u[0] == 64 && p.yuv.u[1] == 192);
    // I420 -> NV12 interleave.
    std::vector<uint8_t> u(4 * ch, 7), v(4 * ch, 9);
    VideoFrame i = i420Frame(w, h, cs, yp.data(), 8, u.data(), 4, v.data(), 4, 0);
    CHECK(i.yuv.y[size_t(i.yuv.strideY + 3)] == 13 && i.yuv.u[0] == 7 && i.yuv.u[1] == 9 && i.yuv.u[size_t(i.yuv.strideC + 4)] == 7);
    // YUYV: Y0 U Y1 V; chroma of rows 0 and 1 averaged.
    const std::vector<uint8_t> yuyv = {16, 100, 17, 200, 18, 110, 19, 210,   // row 0 (w = 4)
                                       20, 103, 21, 203, 22, 113, 23, 213};  // row 1
    VideoFrame k = yuyvFrame(4, 2, cs, yuyv.data(), 8, 0);
    CHECK(k.yuv.y[1] == 17 && k.yuv.y[size_t(k.yuv.strideY) + 3] == 23);
    CHECK(k.yuv.u[0] == 102 && k.yuv.u[1] == 202 && k.yuv.u[2] == 112 && k.yuv.u[3] == 212);
}

const Track* videoTrack(const Movie& m) {
    for (const auto& t : m.tracks) if (t.kind == TrackKind::Video) return &t;
    return nullptr;
}

int cli(int argc, char** argv) {
    const std::string mode = argv[1];
    FileSource src;
    if (!src.open(argv[2])) { std::fprintf(stderr, "cannot open\n"); return 2; }
    std::string err;
    auto movie = readMovie(src, &err);
    if (!movie) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
    const Track* t = videoTrack(*movie);
    if (!t) { std::fprintf(stderr, "no video track\n"); return 2; }
    const bool hevc = t->codec == Codec::Hevc;
    ParameterSets ps;
    if (!(hevc ? parseHvcC(t->codecConfig, ps, &err) : parseAvcC(t->codecConfig, ps, &err))) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
    if (mode == "--probe") {
        SpsInfo s;
        const bool ok = hevc ? parseHevcSps(ps.sps[0], s) : parseH264Sps(ps.sps[0], s);
        int keys = 0, keyMatches = 0;
        std::vector<uint8_t> data;
        for (const auto& smp : t->samples) {
            if (!readSample(src, smp, data)) return 2;
            const bool k = isKeyframeSample(data, ps.nalLengthSize, hevc);
            keys += k;
            keyMatches += k == smp.sync;
        }
        std::printf("{\"codec\":\"%s\",\"track\":[%d,%d],\"sps_ok\":%s,\"sps\":[%d,%d],\"coded\":[%d,%d],\"profile\":%d,"
                    "\"level\":%d,\"bit_depth\":%d,\"full_range\":%s,\"matrix\":%d,\"nal_length\":%d,\"samples\":%zu,"
                    "\"keyframes\":%d,\"sync_agrees\":%d}\n",
                    std::string(codecName(t->codec)).c_str(), t->width, t->height, ok ? "true" : "false", s.width, s.height,
                    s.codedWidth, s.codedHeight, s.profile, s.level, s.bitDepth, s.fullRange ? "true" : "false", s.matrix,
                    ps.nalLengthSize, t->samples.size(), keys, keyMatches);
        return ok ? 0 : 1;
    }
    if (mode == "--annexb" && argc > 3) {
        std::vector<uint8_t> out, data;
        for (const auto& smp : t->samples) {
            if (!readSample(src, smp, data)) return 2;
            const bool key = isKeyframeSample(data, ps.nalLengthSize, hevc);
            if (!appendAnnexB(data, ps.nalLengthSize, out, key ? &ps : nullptr)) return 1;
        }
        std::ofstream f(argv[3], std::ios::binary);
        f.write(reinterpret_cast<const char*>(out.data()), std::streamsize(out.size()));
        return f ? 0 : 2;
    }
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 2) return cli(argc, argv);
    testUnits();
    testPlaneCopies();
    if (failures) { std::printf("REEL codec config: %d check(s) FAILED\n", failures); return 1; }
    std::printf("REEL codec config: PASS\n");
    return 0;
}
