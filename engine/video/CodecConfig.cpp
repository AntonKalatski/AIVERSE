// REEL codec configuration helpers. See CodecConfig.h.
// No GPU twin: header and bitstream parsing (control, I/O), under the exemption video.codec_config (CodecConfig.h).
#include "CodecConfig.h"

#include <cstdio>

#include <algorithm>

namespace aiverse::video {

namespace {

void fail(std::string* error, const char* why) { if (error) *error = why; }

// MSB-first bit reader over an RBSP (emulation prevention already removed).
struct Bits {
    std::span<const uint8_t> d;
    size_t pos = 0;   // bit position
    bool ok = true;
    uint32_t u(int n) {
        uint32_t v = 0;
        for (int i = 0; i < n; ++i) {
            if (pos >= d.size() * 8) { ok = false; return 0; }
            v = (v << 1) | ((d[pos >> 3] >> (7 - (pos & 7))) & 1u);
            ++pos;
        }
        return v;
    }
    void skip(size_t n) { pos += n; if (pos > d.size() * 8) ok = false; }
    uint32_t ue() {
        int zeros = 0;
        while (u(1) == 0) { if (!ok || ++zeros > 31) { ok = false; return 0; } }
        if (zeros == 0) return 0;
        return (uint32_t(1) << zeros) - 1 + u(zeros);
    }
    int32_t se() {
        const uint32_t k = ue();
        return (k & 1) ? int32_t((k + 1) / 2) : -int32_t(k / 2);
    }
};

void appendStartCode(std::vector<uint8_t>& out) { out.insert(out.end(), {0, 0, 0, 1}); }

void skipScalingList(Bits& b, int size) {
    int last = 8, next = 8;
    for (int j = 0; j < size && b.ok; ++j) {
        if (next != 0) next = (last + b.se() + 256) % 256;
        last = next == 0 ? last : next;
    }
}

} // namespace

std::vector<uint8_t> unescapeRbsp(std::span<const uint8_t> nal) {
    std::vector<uint8_t> out;
    out.reserve(nal.size());
    int zeros = 0;
    for (const uint8_t b : nal) {
        if (zeros >= 2 && b == 3) { zeros = 0; continue; }
        out.push_back(b);
        zeros = b == 0 ? zeros + 1 : 0;
    }
    return out;
}

bool parseAvcC(std::span<const uint8_t> c, ParameterSets& out, std::string* error) {
    out = {};
    if (c.size() < 7 || c[0] != 1) { fail(error, "avcC: bad header"); return false; }
    out.nalLengthSize = (c[4] & 3) + 1;
    if (out.nalLengthSize == 3) { fail(error, "avcC: 3-byte NAL lengths are invalid"); return false; }
    size_t p = 5;
    for (int kind = 0; kind < 2; ++kind) {
        if (p >= c.size()) { fail(error, "avcC: truncated"); return false; }
        const int count = kind == 0 ? (c[p] & 0x1f) : c[p];
        ++p;
        for (int i = 0; i < count; ++i) {
            if (p + 2 > c.size()) { fail(error, "avcC: truncated"); return false; }
            const size_t n = size_t(c[p]) << 8 | c[p + 1];
            p += 2;
            if (n == 0 || p + n > c.size()) { fail(error, "avcC: parameter set runs past the end"); return false; }
            (kind == 0 ? out.sps : out.pps).emplace_back(c.begin() + long(p), c.begin() + long(p + n));
            p += n;
        }
    }
    if (out.empty()) { fail(error, "avcC: no SPS/PPS"); return false; }
    return true;
}

std::vector<uint8_t> makeAvcC(const ParameterSets& ps) {
    if (ps.sps.empty() || ps.pps.empty() || ps.sps[0].size() < 4) return {};
    const Nal& sps = ps.sps[0];
    std::vector<uint8_t> o = {1, sps[1], sps[2], sps[3], 0xff, uint8_t(0xe0 | (ps.sps.size() & 0x1f))};
    auto put = [&o](const Nal& n) { o.push_back(uint8_t(n.size() >> 8)); o.push_back(uint8_t(n.size())); o.insert(o.end(), n.begin(), n.end()); };
    for (const Nal& n : ps.sps) put(n);
    o.push_back(uint8_t(ps.pps.size()));
    for (const Nal& n : ps.pps) put(n);
    const int profile = sps[1];
    if (profile == 100 || profile == 110 || profile == 122 || profile == 144)
        o.insert(o.end(), {0xfd /* chroma 4:2:0 */, 0xf8 /* luma 8-bit */, 0xf8 /* chroma 8-bit */, 0});
    return o;
}

std::vector<uint8_t> lengthPrefixedFromAnnexB(std::span<const uint8_t> stream, ParameterSets* take) {
    std::vector<uint8_t> o;
    for (const auto nal : splitAnnexB(stream)) {
        if (nal.empty()) continue;
        const int type = h264NalType(nal);
        if (take && (type == 7 || type == 8)) {
            Nal copy(nal.begin(), nal.end());
            auto& list = type == 7 ? take->sps : take->pps;
            if (std::find(list.begin(), list.end(), copy) == list.end()) list.push_back(std::move(copy));
            continue;
        }
        if (type == 9) continue;   // access unit delimiters carry nothing an MP4 needs
        const uint32_t n = uint32_t(nal.size());
        o.insert(o.end(), {uint8_t(n >> 24), uint8_t(n >> 16), uint8_t(n >> 8), uint8_t(n)});
        o.insert(o.end(), nal.begin(), nal.end());
    }
    return o;
}

bool parseHvcC(std::span<const uint8_t> c, ParameterSets& out, std::string* error) {
    out = {};
    if (c.size() < 23 || c[0] != 1) { fail(error, "hvcC: bad header"); return false; }
    out.nalLengthSize = (c[21] & 3) + 1;
    if (out.nalLengthSize == 3) { fail(error, "hvcC: 3-byte NAL lengths are invalid"); return false; }
    const int arrays = c[22];
    size_t p = 23;
    for (int a = 0; a < arrays; ++a) {
        if (p + 3 > c.size()) { fail(error, "hvcC: truncated"); return false; }
        const int type = c[p] & 0x3f;
        const size_t count = size_t(c[p + 1]) << 8 | c[p + 2];
        p += 3;
        for (size_t i = 0; i < count; ++i) {
            if (p + 2 > c.size()) { fail(error, "hvcC: truncated"); return false; }
            const size_t n = size_t(c[p]) << 8 | c[p + 1];
            p += 2;
            if (n == 0 || p + n > c.size()) { fail(error, "hvcC: parameter set runs past the end"); return false; }
            Nal nal(c.begin() + long(p), c.begin() + long(p + n));
            if (type == 32) out.vps.push_back(std::move(nal));
            else if (type == 33) out.sps.push_back(std::move(nal));
            else if (type == 34) out.pps.push_back(std::move(nal));
            else if (type == 39 || type == 40) out.sei.push_back(std::move(nal));
            p += n;
        }
    }
    if (out.empty() || out.vps.empty()) { fail(error, "hvcC: no VPS/SPS/PPS"); return false; }
    return true;
}

bool splitLengthPrefixed(std::span<const uint8_t> s, int lengthSize, std::vector<std::span<const uint8_t>>& nals) {
    nals.clear();
    if (lengthSize != 1 && lengthSize != 2 && lengthSize != 4) return false;
    size_t p = 0;
    while (p < s.size()) {
        if (p + size_t(lengthSize) > s.size()) return false;
        size_t n = 0;
        for (int i = 0; i < lengthSize; ++i) n = n << 8 | s[p + size_t(i)];
        p += size_t(lengthSize);
        if (n > s.size() - p) return false;
        if (n) nals.push_back(s.subspan(p, n));
        p += n;
    }
    return true;
}

std::vector<std::span<const uint8_t>> splitAnnexB(std::span<const uint8_t> s) {
    std::vector<std::span<const uint8_t>> nals;
    size_t i = 0, start = std::string::npos;
    auto close = [&](size_t end) {
        if (start == std::string::npos) return;
        while (end > start && s[end - 1] == 0) --end;   // trailing zero bytes belong to the next start code
        if (end > start) nals.push_back(s.subspan(start, end - start));
    };
    while (i + 3 <= s.size()) {
        if (s[i] == 0 && s[i + 1] == 0 && s[i + 2] == 1) {
            close(i);
            i += 3;
            start = i;
        } else ++i;
    }
    close(s.size());
    return nals;
}

bool appendAnnexB(std::span<const uint8_t> sample, int lengthSize, std::vector<uint8_t>& out, const ParameterSets* prefix) {
    std::vector<std::span<const uint8_t>> nals;
    if (!splitLengthPrefixed(sample, lengthSize, nals)) return false;
    if (prefix) {
        const auto ps = annexBParameterSets(*prefix);
        out.insert(out.end(), ps.begin(), ps.end());
    }
    for (const auto nal : nals) {
        appendStartCode(out);
        out.insert(out.end(), nal.begin(), nal.end());
    }
    return true;
}

std::vector<uint8_t> annexB(const std::vector<Nal>& nals) {
    std::vector<uint8_t> out;
    for (const auto& n : nals) { appendStartCode(out); out.insert(out.end(), n.begin(), n.end()); }
    return out;
}

std::vector<uint8_t> annexBParameterSets(const ParameterSets& ps) {
    std::vector<uint8_t> out = annexB(ps.vps);
    const auto s = annexB(ps.sps), p = annexB(ps.pps);
    out.insert(out.end(), s.begin(), s.end());
    out.insert(out.end(), p.begin(), p.end());
    const auto e = annexB(ps.sei);
    out.insert(out.end(), e.begin(), e.end());
    return out;
}

bool isKeyframeSample(std::span<const uint8_t> sample, int lengthSize, bool hevc) {
    std::vector<std::span<const uint8_t>> nals;
    if (!splitLengthPrefixed(sample, lengthSize, nals)) return false;
    for (const auto n : nals) {
        if (hevc) { const int t = hevcNalType(n); if (t >= 16 && t <= 23) return true; }
        else if (h264NalType(n) == 5) return true;
    }
    return false;
}

bool parseH264Sps(std::span<const uint8_t> nal, SpsInfo& o) {
    o = {};
    if (nal.size() < 4 || h264NalType(nal) != 7) return false;
    const auto rbsp = unescapeRbsp(nal.subspan(1));
    Bits b{rbsp};
    o.profile = int(b.u(8));
    b.skip(8);   // constraint flags
    o.level = int(b.u(8));
    b.ue();      // seq_parameter_set_id
    bool separatePlanes = false;
    switch (o.profile) {
    case 100: case 110: case 122: case 244: case 44: case 83: case 86: case 118: case 128: case 138: case 139:
    case 134: case 135: {
        o.chromaFormat = int(b.ue());
        if (o.chromaFormat > 3) return false;
        if (o.chromaFormat == 3) separatePlanes = b.u(1);
        o.bitDepth = int(b.ue()) + 8;
        b.ue();       // bit_depth_chroma_minus8
        b.u(1);       // qpprime_y_zero_transform_bypass_flag
        if (b.u(1)) { // seq_scaling_matrix_present_flag
            for (int i = 0; i < (o.chromaFormat != 3 ? 8 : 12) && b.ok; ++i)
                if (b.u(1)) skipScalingList(b, i < 6 ? 16 : 64);
        }
        break;
    }
    default: break;
    }
    b.ue();   // log2_max_frame_num_minus4
    const uint32_t pocType = b.ue();
    if (pocType == 0) b.ue();
    else if (pocType == 1) {
        b.u(1); b.se(); b.se();
        const uint32_t cycle = b.ue();
        if (cycle > 255) return false;
        for (uint32_t i = 0; i < cycle && b.ok; ++i) b.se();
    } else if (pocType != 2) return false;
    b.ue();   // max_num_ref_frames
    b.u(1);   // gaps_in_frame_num_value_allowed_flag
    const uint32_t wMbs = b.ue() + 1, hMapUnits = b.ue() + 1;
    const bool frameMbsOnly = b.u(1);
    if (!frameMbsOnly) b.u(1);
    b.u(1);   // direct_8x8_inference_flag
    uint32_t cl = 0, cr = 0, ct = 0, cb = 0;
    if (b.u(1)) { cl = b.ue(); cr = b.ue(); ct = b.ue(); cb = b.ue(); }
    if (!b.ok || wMbs > 2048 || hMapUnits > 2048) return false;
    o.codedWidth = int(wMbs * 16);
    o.codedHeight = int(hMapUnits * 16 * (frameMbsOnly ? 1 : 2));
    const int fmt = separatePlanes ? 0 : o.chromaFormat;
    const int subW = fmt == 1 || fmt == 2 ? 2 : 1, subH = fmt == 1 ? 2 : 1;
    const int cropX = fmt == 0 ? 1 : subW, cropY = (fmt == 0 ? 1 : subH) * (frameMbsOnly ? 1 : 2);
    o.width = o.codedWidth - cropX * int(cl + cr);
    o.height = o.codedHeight - cropY * int(ct + cb);
    if (o.width <= 0 || o.height <= 0) return false;
    if (b.u(1)) {   // vui_parameters_present_flag
        if (b.u(1)) { if (b.u(8) == 255) { b.u(16); b.u(16); } }   // aspect ratio
        if (b.u(1)) b.u(1);                                        // overscan
        if (b.u(1)) {                                              // video_signal_type_present_flag
            b.u(3);
            o.fullRange = b.u(1);
            if (b.u(1)) {
                o.colourDescription = true;
                o.primaries = int(b.u(8)); o.transfer = int(b.u(8)); o.matrix = int(b.u(8));
            }
        }
    }
    return b.ok;
}

bool parseHevcSps(std::span<const uint8_t> nal, SpsInfo& o) {
    o = {};
    if (nal.size() < 6 || hevcNalType(nal) != 33) return false;
    const auto rbsp = unescapeRbsp(nal.subspan(2));
    Bits b{rbsp};
    b.u(4);   // sps_video_parameter_set_id
    const int maxSub = int(b.u(3));
    b.u(1);
    // profile_tier_level(1, maxSub)
    b.u(2); b.u(1);
    o.profile = int(b.u(5));
    b.skip(32 + 48);
    o.level = int(b.u(8));
    bool profilePresent[8] = {}, levelPresent[8] = {};
    for (int i = 0; i < maxSub; ++i) { profilePresent[i] = b.u(1); levelPresent[i] = b.u(1); }
    if (maxSub > 0) for (int i = maxSub; i < 8; ++i) b.u(2);
    for (int i = 0; i < maxSub; ++i) {
        if (profilePresent[i]) b.skip(88);
        if (levelPresent[i]) b.skip(8);
    }
    b.ue();   // sps_seq_parameter_set_id
    o.chromaFormat = int(b.ue());
    if (o.chromaFormat > 3) return false;
    bool separatePlanes = false;
    if (o.chromaFormat == 3) separatePlanes = b.u(1);
    const uint32_t w = b.ue(), h = b.ue();
    uint32_t cl = 0, cr = 0, ct = 0, cb = 0;
    if (b.u(1)) { cl = b.ue(); cr = b.ue(); ct = b.ue(); cb = b.ue(); }
    o.bitDepth = int(b.ue()) + 8;
    if (!b.ok || w == 0 || h == 0 || w > 16888 || h > 16888) return false;
    o.codedWidth = int(w); o.codedHeight = int(h);
    const int fmt = separatePlanes ? 0 : o.chromaFormat;
    const int subW = fmt == 1 || fmt == 2 ? 2 : 1, subH = fmt == 1 ? 2 : 1;
    o.width = int(w) - subW * int(cl + cr);
    o.height = int(h) - subH * int(ct + cb);
    return o.width > 0 && o.height > 0;
}

YuvColorSpace colorSpaceFor(const SpsInfo& s) {
    YuvColorSpace cs;
    cs.range = s.fullRange ? YuvRange::Full : YuvRange::Limited;
    if (s.matrix == 1) cs.matrix = YuvMatrix::Bt709;
    else if (s.matrix == 5 || s.matrix == 6) cs.matrix = YuvMatrix::Bt601;
    else cs.matrix = s.height > 576 ? YuvMatrix::Bt709 : YuvMatrix::Bt601;
    return cs;
}

namespace {
constexpr int kAacRates[13] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350};
}

bool parseAudioSpecificConfig(std::span<const uint8_t> asc, AacConfig& o) {
    o = {};
    Bits b{asc};
    auto objectType = [&] { int t = int(b.u(5)); if (t == 31) t = 32 + int(b.u(6)); return t; };
    auto rate = [&] { const uint32_t i = b.u(4); return i == 15 ? int(b.u(24)) : i < 13 ? kAacRates[i] : 0; };
    o.objectType = objectType();
    o.sampleRate = rate();
    o.channels = int(b.u(4));
    if (o.channels == 7) o.channels = 8;   // channel configuration 7 is 7.1
    if (o.objectType == 5 || o.objectType == 29) {   // explicit SBR / PS: the output rate follows
        const int ext = rate();
        if (ext) o.sampleRate = ext;
        if (o.objectType == 29) o.channels = 2;
        o.objectType = objectType();
    }
    return b.ok && o.objectType > 0 && o.sampleRate > 0 && o.channels > 0;
}

std::vector<uint8_t> makeAudioSpecificConfig(int objectType, int sampleRate, int channels) {
    int index = 15;
    for (int i = 0; i < 13; ++i) if (kAacRates[i] == sampleRate) index = i;
    if (index == 15) return {};   // explicit rates are not needed by any encoder we drive
    const uint32_t v = uint32_t(objectType & 31) << 11 | uint32_t(index) << 7 | uint32_t(channels & 15) << 3;
    return {uint8_t(v >> 8), uint8_t(v)};
}

std::string codecString(Codec codec, std::span<const uint8_t> c) {
    char buf[96];
    if (codec == Codec::H264) {
        if (c.size() < 4) return {};
        std::snprintf(buf, sizeof(buf), "avc1.%02x%02x%02x", c[1], c[2], c[3]);
        return buf;
    }
    if (codec == Codec::Hevc) {
        if (c.size() < 13) return {};
        const int space = c[1] >> 6, tier = (c[1] >> 5) & 1, profile = c[1] & 31;
        uint32_t compat = uint32_t(c[2]) << 24 | uint32_t(c[3]) << 16 | uint32_t(c[4]) << 8 | c[5], reversed = 0;
        for (int i = 0; i < 32; ++i) if (compat & (1u << i)) reversed |= 1u << (31 - i);
        std::string s = "hvc1.";
        if (space) s += char('A' + space - 1);
        std::snprintf(buf, sizeof(buf), "%d.%x.%c%d", profile, reversed, tier ? 'H' : 'L', c[12]);
        s += buf;
        int last = 5;   // constraint bytes 6..11, trailing zero bytes left out
        while (last >= 0 && c[size_t(6 + last)] == 0) --last;
        for (int i = 0; i <= last; ++i) { std::snprintf(buf, sizeof(buf), ".%x", c[size_t(6 + i)]); s += buf; }
        return s;
    }
    return {};
}

std::vector<uint8_t> esdsDescriptor(std::span<const uint8_t> asc) {
    std::vector<uint8_t> out;
    auto descr = [&](uint8_t tag, size_t size) {   // tag + 4-byte expandable size (as written by most muxers)
        out.push_back(tag);
        for (int i = 3; i > 0; --i) out.push_back(uint8_t((size >> (7 * i)) | 0x80));
        out.push_back(uint8_t(size & 0x7f));
    };
    const size_t dsi = asc.size(), dcd = 13 + 5 + dsi, es = 3 + 5 + dcd;
    descr(0x03, es);
    out.insert(out.end(), {0, 0, 0});              // ES_ID 0, no flags
    descr(0x04, dcd);
    out.insert(out.end(), {0x40, 0x15, 0, 0, 0,    // MPEG-4 audio, audio stream, buffer size 0
                           0, 0, 0, 0, 0, 0, 0, 0}); // max / average bitrate unknown
    descr(0x05, dsi);
    out.insert(out.end(), asc.begin(), asc.end());
    return out;
}

} // namespace aiverse::video
