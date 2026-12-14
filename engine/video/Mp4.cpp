// REEL ISO BMFF demuxer and muxer. See Mp4.h.
#include "Mp4.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace aiverse::video {

std::string_view codecName(Codec c) {
    switch (c) {
    case Codec::H264: return "h264";
    case Codec::Hevc: return "hevc";
    case Codec::Vp9: return "vp9";
    case Codec::Av1: return "av1";
    case Codec::Mjpeg: return "mjpeg";
    case Codec::Aac: return "aac";
    case Codec::PcmS16LE: return "pcm_s16le";
    case Codec::PcmS16BE: return "pcm_s16be";
    case Codec::PcmF32LE: return "pcm_f32le";
    case Codec::Opus: return "opus";
    default: return "unknown";
    }
}
bool isPcm(Codec c) { return c == Codec::PcmS16LE || c == Codec::PcmS16BE || c == Codec::PcmF32LE; }

// ---------------------------------------------------------------- sources and sinks

bool MemorySource::read(uint64_t offset, void* dst, size_t bytes) {
    if (offset > data_.size() || bytes > data_.size() - offset) return false;
    if (bytes) std::memcpy(dst, data_.data() + offset, bytes);
    return true;
}

FileSource::~FileSource() { if (f_) std::fclose(f_); }
bool FileSource::open(const std::string& path) {
    if (f_) { std::fclose(f_); f_ = nullptr; }
    f_ = std::fopen(path.c_str(), "rb");
    if (!f_) return false;
#if defined(_WIN32)
    if (_fseeki64(f_, 0, SEEK_END) != 0) return false;
    const int64_t end = _ftelli64(f_);
#else
    if (fseeko(f_, 0, SEEK_END) != 0) return false;
    const int64_t end = int64_t(ftello(f_));
#endif
    if (end < 0) return false;
    size_ = uint64_t(end);
    return true;
}
bool FileSource::read(uint64_t offset, void* dst, size_t bytes) {
    if (!f_ || offset > size_ || bytes > size_ - offset) return false;
#if defined(_WIN32)
    if (_fseeki64(f_, int64_t(offset), SEEK_SET) != 0) return false;
#else
    if (fseeko(f_, off_t(offset), SEEK_SET) != 0) return false;
#endif
    return std::fread(dst, 1, bytes, f_) == bytes;
}

bool MemorySink::write(const void* data, size_t n) {
    const auto* p = static_cast<const uint8_t*>(data);
    bytes.insert(bytes.end(), p, p + n);
    return true;
}
bool MemorySink::patch(uint64_t offset, const void* data, size_t n) {
    if (offset > bytes.size() || n > bytes.size() - offset) return false;
    std::memcpy(bytes.data() + offset, data, n);
    return true;
}

FileSink::~FileSink() { close(); }
bool FileSink::open(const std::string& path) {
    close();
    f_ = std::fopen(path.c_str(), "wb");
    pos_ = 0; ok_ = f_ != nullptr;
    return ok_;
}
bool FileSink::close() {
    if (!f_) return ok_;
    ok_ = (std::fclose(f_) == 0) && ok_;
    f_ = nullptr;
    return ok_;
}
bool FileSink::write(const void* data, size_t n) {
    if (!f_ || !ok_) return false;
    if (std::fwrite(data, 1, n, f_) != n) return ok_ = false;
    pos_ += n;
    return true;
}
bool FileSink::patch(uint64_t offset, const void* data, size_t n) {
    if (!f_ || !ok_ || offset > pos_ || n > pos_ - offset) return false;
#if defined(_WIN32)
    const bool ok = _fseeki64(f_, int64_t(offset), SEEK_SET) == 0 && std::fwrite(data, 1, n, f_) == n &&
                    _fseeki64(f_, int64_t(pos_), SEEK_SET) == 0;
#else
    const bool ok = fseeko(f_, off_t(offset), SEEK_SET) == 0 && std::fwrite(data, 1, n, f_) == n &&
                    fseeko(f_, off_t(pos_), SEEK_SET) == 0;
#endif
    return ok_ = ok;
}

// ---------------------------------------------------------------- track helpers

namespace {
// a * num / den without 64-bit overflow for media times (truncates toward zero like the plain expression).
int64_t scaleTime(int64_t a, int64_t num, int64_t den) {
    if (den <= 0) return 0;
    return (a / den) * num + (a % den) * num / den;
}
} // namespace
int64_t Track::toMicroseconds(int64_t t) const { return scaleTime(t, 1000000, timescale); }
int64_t Track::fromMicroseconds(int64_t us) const { return scaleTime(us, timescale, 1000000); }
size_t Track::syncSampleAtOrBefore(int64_t us) const {
    const int64_t t = fromMicroseconds(us) + presentationOffset;
    size_t best = 0;
    bool found = false;
    for (size_t i = 0; i < samples.size(); ++i) {
        if (!samples[i].sync) continue;
        if (samples[i].pts <= t) { if (!found || samples[i].pts >= samples[best].pts) best = i; found = true; }
    }
    return best;
}
const Track* Movie::firstTrack(TrackKind kind) const {
    for (const auto& t : tracks) if (t.kind == kind) return &t;
    return nullptr;
}
int64_t Movie::durationMicroseconds() const {
    return scaleTime(int64_t(duration), 1000000, timescale);
}

// ---------------------------------------------------------------- demuxer

namespace {

constexpr uint32_t fourcc(const char (&s)[5]) {
    return uint32_t(uint8_t(s[0])) << 24 | uint32_t(uint8_t(s[1])) << 16 | uint32_t(uint8_t(s[2])) << 8 | uint32_t(uint8_t(s[3]));
}
std::string fourccString(uint32_t v) {
    std::string s(4, ' ');
    for (int i = 0; i < 4; ++i) { const char c = char((v >> (24 - 8 * i)) & 255u); s[size_t(i)] = (c >= 32 && c < 127) ? c : '?'; }
    return s;
}

constexpr uint64_t kMaxMoovBytes = 256ull << 20;
constexpr uint64_t kMaxSamples = 50'000'000;

// Bounded big-endian reader over [pos, end) of a byte vector.
struct Cursor {
    const uint8_t* base = nullptr;
    size_t pos = 0, end = 0;
    bool ok = true;
    bool need(size_t n) { if (!ok || n > end - pos) { ok = false; return false; } return true; }
    uint8_t u8() { if (!need(1)) return 0; return base[pos++]; }
    uint16_t u16() { if (!need(2)) return 0; const uint16_t v = uint16_t(base[pos] << 8 | base[pos + 1]); pos += 2; return v; }
    uint32_t u24() { if (!need(3)) return 0; const uint32_t v = uint32_t(base[pos]) << 16 | uint32_t(base[pos + 1]) << 8 | base[pos + 2]; pos += 3; return v; }
    uint32_t u32() {
        if (!need(4)) return 0;
        const uint32_t v = uint32_t(base[pos]) << 24 | uint32_t(base[pos + 1]) << 16 | uint32_t(base[pos + 2]) << 8 | base[pos + 3];
        pos += 4; return v;
    }
    uint64_t u64() { const uint64_t hi = u32(); return hi << 32 | u32(); }
    void skip(size_t n) { if (need(n)) pos += n; }
    size_t left() const { return ok ? end - pos : 0; }
};

struct Box { uint32_t type = 0; size_t body = 0, end = 0; };
// Next child box inside [c.pos, c.end); false at the end or on a malformed header.
bool nextBox(Cursor& c, Box& b) {
    if (!c.ok || c.left() < 8) return false;
    const size_t start = c.pos;
    uint64_t size = c.u32();
    b.type = c.u32();
    if (size == 1) size = c.u64();
    else if (size == 0) size = c.end - start;
    const size_t header = c.pos - start;
    if (!c.ok || size < header || size > c.end - start) { c.ok = false; return false; }
    b.body = c.pos; b.end = start + size_t(size);
    c.pos = b.end;
    return true;
}
Cursor inside(const Cursor& parent, const Box& b) { return Cursor{parent.base, b.body, b.end, true}; }

struct TableRun { uint32_t count, value; };

struct RawTrack {
    Track t;
    uint32_t handler = 0;
    std::vector<TableRun> stts;
    std::vector<std::pair<uint32_t, int32_t>> ctts;
    std::vector<uint32_t> stss;
    bool hasStss = false;
    uint32_t constantSize = 0, sizeCount = 0;
    std::vector<uint32_t> sizes;
    struct Stsc { uint32_t firstChunk, samplesPerChunk; };
    std::vector<Stsc> stsc;
    std::vector<uint64_t> chunks;
    uint32_t movieTimescale = 0;
    int64_t elstMediaTime = 0;
    std::vector<int32_t> matrix;
};

uint32_t descriptorLength(Cursor& c) {
    uint32_t len = 0;
    for (int i = 0; i < 4; ++i) { const uint8_t b = c.u8(); len = len << 7 | (b & 0x7fu); if (!(b & 0x80u)) break; }
    return len;
}
void parseEsds(Cursor c, Track& t) {
    c.skip(4);   // version/flags
    while (c.ok && c.left() >= 2) {
        const uint8_t tag = c.u8();
        const uint32_t len = descriptorLength(c);
        if (!c.ok || len > c.left()) return;
        if (tag == 3) {   // ES_Descriptor: descend
            c.skip(2);
            const uint8_t flags = c.u8();
            if (flags & 0x80) c.skip(2);
            if (flags & 0x40) c.skip(c.u8());
            if (flags & 0x20) c.skip(2);
            continue;
        }
        if (tag == 4) {   // DecoderConfigDescriptor: objectType, streamType, buffer, bitrates, then children
            const uint8_t object = c.u8();
            if (object == 0x40 || object == 0x66 || object == 0x67 || object == 0x68) t.codec = Codec::Aac;
            c.skip(12);
            continue;
        }
        if (tag == 5) { t.codecConfig.assign(c.base + c.pos, c.base + c.pos + len); return; }
        c.skip(len);
    }
}

void parseVisualEntry(Cursor c, uint32_t type, RawTrack& r) {
    Track& t = r.t;
    c.skip(8 + 16);
    t.width = c.u16(); t.height = c.u16();
    c.skip(50);
    if (type == fourcc("avc1") || type == fourcc("avc3")) t.codec = Codec::H264;
    else if (type == fourcc("hvc1") || type == fourcc("hev1")) t.codec = Codec::Hevc;
    else if (type == fourcc("vp09")) t.codec = Codec::Vp9;
    else if (type == fourcc("av01")) t.codec = Codec::Av1;
    else if (type == fourcc("jpeg") || type == fourcc("mjpa") || type == fourcc("MJPG")) t.codec = Codec::Mjpeg;
    Box b;
    while (nextBox(c, b)) {
        if (b.type == fourcc("avcC") || b.type == fourcc("hvcC") || b.type == fourcc("vpcC") || b.type == fourcc("av1C"))
            t.codecConfig.assign(c.base + b.body, c.base + b.end);
    }
}

void parseAudioEntry(Cursor c, uint32_t type, RawTrack& r) {
    Track& t = r.t;
    c.skip(8);
    const uint16_t version = c.u16();
    c.skip(6);
    t.channels = c.u16();
    t.bitsPerSample = c.u16();
    c.skip(4);
    t.sampleRate = c.u32() >> 16;
    uint32_t lpcmFlags = 0;
    if (version == 1) c.skip(16);
    else if (version == 2) {
        c.skip(4);
        const uint64_t bits = c.u64();
        double rate;
        std::memcpy(&rate, &bits, sizeof rate);
        if (rate > 0 && rate < 1e7) t.sampleRate = uint32_t(rate + 0.5);
        t.channels = uint16_t(c.u32());
        c.skip(4);
        t.bitsPerSample = uint16_t(c.u32());
        lpcmFlags = c.u32();
        c.skip(8);
    }
    if (type == fourcc("sowt")) t.codec = t.bitsPerSample == 16 ? Codec::PcmS16LE : Codec::Unknown;
    else if (type == fourcc("twos")) t.codec = t.bitsPerSample == 16 ? Codec::PcmS16BE : Codec::Unknown;
    else if (type == fourcc("lpcm")) {
        const bool isFloat = lpcmFlags & 1u, bigEndian = lpcmFlags & 2u;
        if (!isFloat && !bigEndian && t.bitsPerSample == 16) t.codec = Codec::PcmS16LE;
        else if (!isFloat && bigEndian && t.bitsPerSample == 16) t.codec = Codec::PcmS16BE;
        else if (isFloat && !bigEndian && t.bitsPerSample == 32) t.codec = Codec::PcmF32LE;
    } else if (type == fourcc("Opus")) t.codec = Codec::Opus;
    Box b;
    while (nextBox(c, b)) {
        if (b.type == fourcc("esds")) parseEsds(inside(c, b), t);
        else if (b.type == fourcc("wave")) {   // QuickTime wraps esds in 'wave'
            Cursor w = inside(c, b);
            Box wb;
            while (nextBox(w, wb)) if (wb.type == fourcc("esds")) parseEsds(inside(w, wb), t);
        } else if (b.type == fourcc("pcmC") && type == fourcc("ipcm")) {
            Cursor p = inside(c, b);
            p.skip(4);
            const uint8_t flags = p.u8(), size = p.u8();
            if (p.ok && size == 16) t.codec = (flags & 1u) ? Codec::PcmS16LE : Codec::PcmS16BE;
            if (p.ok) t.bitsPerSample = size;
        }
    }
}

bool parseStbl(Cursor c, RawTrack& r, std::string& err) {
    Box b;
    while (nextBox(c, b)) {
        Cursor k = inside(c, b);
        if (b.type == fourcc("stsd")) {
            k.skip(4);
            const uint32_t n = k.u32();
            Box e;
            if (n >= 1 && nextBox(k, e)) {
                r.t.fourcc = fourccString(e.type);
                Cursor ec = inside(k, e);
                if (r.handler == fourcc("vide")) { r.t.kind = TrackKind::Video; parseVisualEntry(ec, e.type, r); }
                else if (r.handler == fourcc("soun")) { r.t.kind = TrackKind::Audio; parseAudioEntry(ec, e.type, r); }
            }
        } else if (b.type == fourcc("stts")) {
            k.skip(4);
            const uint32_t n = k.u32();
            if (uint64_t(n) * 8 > k.left()) { err = "stts table truncated"; return false; }
            r.stts.resize(n);
            for (auto& e : r.stts) { e.count = k.u32(); e.value = k.u32(); }
        } else if (b.type == fourcc("ctts")) {
            const uint8_t version = k.u8();
            k.skip(3);
            const uint32_t n = k.u32();
            if (uint64_t(n) * 8 > k.left()) { err = "ctts table truncated"; return false; }
            r.ctts.resize(n);
            for (auto& e : r.ctts) {
                e.first = k.u32();
                const uint32_t v = k.u32();
                e.second = version == 0 ? int32_t(std::min<uint32_t>(v, uint32_t(std::numeric_limits<int32_t>::max()))) : int32_t(v);
            }
        } else if (b.type == fourcc("stss")) {
            k.skip(4);
            const uint32_t n = k.u32();
            if (uint64_t(n) * 4 > k.left()) { err = "stss table truncated"; return false; }
            r.hasStss = true;
            r.stss.resize(n);
            for (auto& v : r.stss) v = k.u32();
        } else if (b.type == fourcc("stsz")) {
            k.skip(4);
            r.constantSize = k.u32();
            r.sizeCount = k.u32();
            if (r.sizeCount > kMaxSamples) { err = "too many samples"; return false; }
            if (r.constantSize == 0) {
                if (uint64_t(r.sizeCount) * 4 > k.left()) { err = "stsz table truncated"; return false; }
                r.sizes.resize(r.sizeCount);
                for (auto& v : r.sizes) v = k.u32();
            }
        } else if (b.type == fourcc("stz2")) {
            err = "compact sample sizes (stz2) are not supported"; return false;
        } else if (b.type == fourcc("stsc")) {
            k.skip(4);
            const uint32_t n = k.u32();
            if (uint64_t(n) * 12 > k.left()) { err = "stsc table truncated"; return false; }
            r.stsc.resize(n);
            for (auto& e : r.stsc) { e.firstChunk = k.u32(); e.samplesPerChunk = k.u32(); k.skip(4); }
        } else if (b.type == fourcc("stco") || b.type == fourcc("co64")) {
            const bool wide = b.type == fourcc("co64");
            k.skip(4);
            const uint32_t n = k.u32();
            if (uint64_t(n) * (wide ? 8 : 4) > k.left()) { err = "chunk offset table truncated"; return false; }
            r.chunks.resize(n);
            for (auto& v : r.chunks) v = wide ? k.u64() : k.u32();
        }
        if (!k.ok) { err = "malformed sample table box " + fourccString(b.type); return false; }
    }
    return c.ok || (err = "malformed stbl", false);
}

bool parseTrak(Cursor c, RawTrack& r, std::string& err) {
    Box b;
    while (nextBox(c, b)) {
        Cursor k = inside(c, b);
        if (b.type == fourcc("tkhd")) {
            const uint8_t version = k.u8();
            k.skip(3);
            if (version == 1) { k.skip(16); r.t.id = k.u32(); k.skip(4 + 8); }
            else { k.skip(8); r.t.id = k.u32(); k.skip(4 + 4); }
            k.skip(8 + 8);
            r.matrix.resize(9);
            for (auto& m : r.matrix) m = int32_t(k.u32());
            if (!k.ok) r.matrix.clear();
        } else if (b.type == fourcc("edts")) {
            Box e;
            while (nextBox(k, e)) {
                if (e.type != fourcc("elst")) continue;
                Cursor l = inside(k, e);
                const uint8_t version = l.u8();
                l.skip(3);
                const uint32_t n = l.u32();
                for (uint32_t i = 0; i < n && l.ok; ++i) {
                    if (version == 1) { l.skip(8); const int64_t mt = int64_t(l.u64()); l.skip(4); if (mt >= 0) { r.elstMediaTime = mt; break; } }
                    else { l.skip(4); const int32_t mt = int32_t(l.u32()); l.skip(4); if (mt >= 0) { r.elstMediaTime = mt; break; } }
                }
            }
        } else if (b.type == fourcc("mdia")) {
            Box m;
            while (nextBox(k, m)) {
                Cursor mk = inside(k, m);
                if (m.type == fourcc("mdhd")) {
                    const uint8_t version = mk.u8();
                    mk.skip(3);
                    if (version == 1) { mk.skip(16); r.t.timescale = mk.u32(); r.t.duration = mk.u64(); }
                    else { mk.skip(8); r.t.timescale = mk.u32(); r.t.duration = mk.u32(); }
                } else if (m.type == fourcc("hdlr")) {
                    mk.skip(8);
                    r.handler = mk.u32();
                } else if (m.type == fourcc("minf")) {
                    Box s;
                    while (nextBox(mk, s)) {
                        if (s.type != fourcc("stbl")) continue;
                        if (!parseStbl(inside(mk, s), r, err)) return false;
                    }
                }
            }
        }
    }
    return true;
}

int rotationFromMatrix(const std::vector<int32_t>& m) {
    if (m.size() != 9) return 0;
    const int32_t one = 0x10000;
    if (m[0] == 0 && m[1] == one && m[3] == -one && m[4] == 0) return 90;
    if (m[0] == -one && m[1] == 0 && m[3] == 0 && m[4] == -one) return 180;
    if (m[0] == 0 && m[1] == -one && m[3] == one && m[4] == 0) return 270;
    return 0;
}

bool buildSamples(RawTrack& r, uint64_t fileBytes, std::string& err) {
    Track& t = r.t;
    const uint64_t count = r.constantSize ? r.sizeCount : r.sizes.size();
    if (count == 0) return true;
    if (r.stsc.empty() || r.chunks.empty() || r.stts.empty()) { err = "track " + std::to_string(t.id) + " has an incomplete sample table"; return false; }
    const bool pcm = isPcm(t.codec);
    const uint32_t frameBytes = pcm ? uint32_t(t.channels) * (t.bitsPerSample / 8u) : 0;
    if (pcm && frameBytes == 0) { err = "PCM track without channels"; return false; }
    // Every sample lies inside the file, so a sample table can never describe more bytes than the file holds:
    // hostile counts fail here instead of allocating gigabytes of Sample records.
    if (!pcm && r.constantSize && uint64_t(r.constantSize) * count > fileBytes) { err = "sample table describes more data than the file"; return false; }

    size_t sttsRun = 0; uint32_t sttsLeft = r.stts[0].count;
    size_t cttsRun = 0; uint32_t cttsLeft = r.ctts.empty() ? 0 : r.ctts[0].first;
    auto nextDelta = [&]() -> uint32_t {
        while (sttsLeft == 0 && sttsRun + 1 < r.stts.size()) sttsLeft = r.stts[++sttsRun].count;
        if (sttsLeft) --sttsLeft;
        return r.stts[sttsRun].value;
    };
    auto nextCts = [&]() -> int32_t {
        if (r.ctts.empty()) return 0;
        while (cttsLeft == 0 && cttsRun + 1 < r.ctts.size()) cttsLeft = r.ctts[++cttsRun].first;
        if (cttsLeft) --cttsLeft;
        return r.ctts[cttsRun].second;
    };
    std::vector<bool> sync;
    if (r.hasStss) {
        sync.assign(size_t(count), false);
        for (uint32_t s : r.stss) if (s >= 1 && s <= count) sync[s - 1] = true;
    }
    if (!pcm) t.samples.reserve(size_t(std::min<uint64_t>(count, 1u << 16)));

    uint64_t sample = 0;
    int64_t dts = 0;
    size_t run = 0;
    for (size_t chunk = 0; chunk < r.chunks.size() && sample < count; ++chunk) {
        while (run + 1 < r.stsc.size() && r.stsc[run + 1].firstChunk <= chunk + 1) ++run;
        const uint32_t perChunk = r.stsc[run].samplesPerChunk;
        if (perChunk == 0 || perChunk > kMaxSamples) { err = "invalid samples per chunk"; return false; }
        uint64_t offset = r.chunks[chunk];
        if (pcm) {
            const uint32_t n = uint32_t(std::min<uint64_t>(perChunk, count - sample));
            Sample s;
            s.offset = offset; s.size = n * frameBytes; s.dts = dts; s.pts = dts; s.sync = true;
            uint64_t dur = 0;
            for (uint32_t i = 0; i < n; ++i) dur += nextDelta();
            s.duration = uint32_t(std::min<uint64_t>(dur, std::numeric_limits<uint32_t>::max()));
            if (s.offset > fileBytes || s.size > fileBytes - s.offset) { err = "a sample runs past the end of the file"; return false; }
            dts += int64_t(dur);
            sample += n;
            t.samples.push_back(s);
            continue;
        }
        for (uint32_t i = 0; i < perChunk && sample < count; ++i, ++sample) {
            Sample s;
            s.offset = offset;
            s.size = r.constantSize ? r.constantSize : r.sizes[size_t(sample)];
            s.duration = nextDelta();
            s.dts = dts;
            s.pts = dts + nextCts();
            s.sync = r.hasStss ? bool(sync[size_t(sample)]) : true;
            if (s.offset > fileBytes || s.size > fileBytes - s.offset) { err = "a sample runs past the end of the file"; return false; }
            dts += s.duration;
            offset += s.size;
            t.samples.push_back(s);
        }
    }
    if (!pcm && t.samples.size() != count) { err = "chunk table covers fewer samples than stsz"; return false; }
    return true;
}

} // namespace

std::optional<Movie> readMovie(ByteSource& src, std::string* error) {
    std::string err;
    auto fail = [&](std::string why) -> std::optional<Movie> { if (error) *error = std::move(why); return std::nullopt; };
    Movie movie;
    std::vector<uint8_t> moov;
    bool fragmented = false;
    const uint64_t total = src.size();
    uint64_t pos = 0;
    while (pos + 8 <= total) {
        uint8_t h[16];
        if (!src.read(pos, h, 8)) return fail("read error at box header");
        uint64_t size = uint64_t(h[0]) << 24 | uint64_t(h[1]) << 16 | uint64_t(h[2]) << 8 | h[3];
        const uint32_t type = uint32_t(h[4]) << 24 | uint32_t(h[5]) << 16 | uint32_t(h[6]) << 8 | h[7];
        uint64_t header = 8;
        if (size == 1) {
            if (!src.read(pos + 8, h + 8, 8)) return fail("truncated large box header");
            size = 0;
            for (int i = 8; i < 16; ++i) size = size << 8 | h[i];
            header = 16;
        } else if (size == 0) size = total - pos;
        if (size < header || size > total - pos) return fail("box " + fourccString(type) + " runs past the end of the file");
        if (type == fourcc("ftyp") && size >= header + 4) {
            uint8_t b[4];
            if (src.read(pos + header, b, 4)) {
                movie.majorBrand = std::string(reinterpret_cast<const char*>(b), 4);
                movie.quicktime = movie.majorBrand == "qt  ";
            }
        } else if (type == fourcc("moov")) {
            if (size - header > kMaxMoovBytes) return fail("moov box is too large");
            moov.resize(size_t(size - header));
            if (!src.read(pos + header, moov.data(), moov.size())) return fail("cannot read moov");
        } else if (type == fourcc("moof")) fragmented = true;
        pos += size;
    }
    if (moov.empty()) return fail(total < 8 ? "file too small" : "no moov box (not an MP4/MOV file or not finished)");
    if (fragmented) return fail("fragmented MP4 (moof) is not supported yet");

    Cursor root{moov.data(), 0, moov.size(), true};
    Box b;
    while (nextBox(root, b)) {
        Cursor k = inside(root, b);
        if (b.type == fourcc("mvhd")) {
            const uint8_t version = k.u8();
            k.skip(3);
            if (version == 1) { k.skip(16); movie.timescale = k.u32(); movie.duration = k.u64(); }
            else { k.skip(8); movie.timescale = k.u32(); movie.duration = k.u32(); }
        } else if (b.type == fourcc("trak")) {
            RawTrack r;
            if (!parseTrak(k, r, err)) return fail(err);
            if (r.t.timescale == 0) continue;
            r.t.rotation = rotationFromMatrix(r.matrix);
            r.t.presentationOffset = r.elstMediaTime;
            if (!buildSamples(r, total, err)) return fail(err);
            movie.tracks.push_back(std::move(r.t));
        } else if (b.type == fourcc("mvex")) return fail("fragmented MP4 (mvex) is not supported yet");
    }
    if (!root.ok) return fail("malformed moov");
    return movie;
}

bool readSample(ByteSource& src, const Sample& s, std::vector<uint8_t>& out) {
    const uint64_t total = src.size();
    if (s.offset > total || s.size > total - s.offset) { out.clear(); return false; }   // never allocate past the source
    out.resize(s.size);
    return src.read(s.offset, out.data(), s.size);
}

// ---------------------------------------------------------------- muxer

namespace {
struct Builder {
    std::vector<uint8_t>& o;
    void u8(uint32_t v) { o.push_back(uint8_t(v)); }
    void u16(uint32_t v) { u8(v >> 8); u8(v); }
    void u32(uint32_t v) { u16(v >> 16); u16(v); }
    void u64(uint64_t v) { u32(uint32_t(v >> 32)); u32(uint32_t(v)); }
    void tag(const char (&s)[5]) { u32(fourcc(s)); }
    void zeros(size_t n) { o.insert(o.end(), n, 0); }
    void bytes(std::span<const uint8_t> b) { o.insert(o.end(), b.begin(), b.end()); }
    size_t begin(const char (&type)[5]) { const size_t at = o.size(); u32(0); tag(type); return at; }
    size_t full(const char (&type)[5], uint8_t version, uint32_t flags) { const size_t at = begin(type); u8(version); u8(flags >> 16); u16(flags); return at; }
    void end(size_t at) {
        const uint32_t size = uint32_t(o.size() - at);
        o[at] = uint8_t(size >> 24); o[at + 1] = uint8_t(size >> 16); o[at + 2] = uint8_t(size >> 8); o[at + 3] = uint8_t(size);
    }
    // Track matrix {a b u, c d v, x y w}; rotation clockwise on screen, translation keeps the picture in place.
    void matrix(int rotation = 0, uint32_t w = 0, uint32_t h = 0) {
        const uint32_t one = 0x10000, neg = uint32_t(-0x10000);
        uint32_t m[9] = {one, 0, 0, 0, one, 0, 0, 0, 0x40000000};
        if (rotation == 90) { m[0] = 0; m[1] = one; m[3] = neg; m[4] = 0; m[6] = h << 16; }
        else if (rotation == 180) { m[0] = neg; m[4] = neg; m[6] = w << 16; m[7] = h << 16; }
        else if (rotation == 270) { m[0] = 0; m[1] = neg; m[3] = one; m[4] = 0; m[7] = w << 16; }
        for (uint32_t v : m) u32(v);
    }
};
} // namespace

bool MovieWriter::fail(std::string why) { error_ = std::move(why); return false; }

bool MovieWriter::begin(ByteSink& sink, Brand brand) {
    *this = MovieWriter{};
    sink_ = &sink; brand_ = brand;
    std::vector<uint8_t> head;
    Builder w{head};
    const size_t ftyp = w.begin("ftyp");
    if (brand == Brand::QuickTime) { w.tag("qt  "); w.u32(0); w.tag("qt  "); }
    else { w.tag("isom"); w.u32(0x200); w.tag("isom"); w.tag("iso2"); w.tag("avc1"); w.tag("mp41"); }
    w.end(ftyp);
    mdatStart_ = sink.position() + head.size();
    w.u32(1); w.tag("mdat"); w.u64(16);   // 64-bit size, patched in finish()
    if (!sink.write(head.data(), head.size())) return fail("write error");
    started_ = true;
    return true;
}

uint32_t MovieWriter::addVideoTrack(const VideoTrackDesc& d) {
    if (!started_ || finished_) { fail("writer not started"); return 0; }
    if (d.codec != Codec::H264 && d.codec != Codec::Hevc && d.codec != Codec::Mjpeg) { fail("unsupported video codec for muxing"); return 0; }
    if (!d.width || !d.height || !d.timescale) { fail("video track needs a size and a timescale"); return 0; }
    if (d.rotation != 0 && d.rotation != 90 && d.rotation != 180 && d.rotation != 270) { fail("rotation must be 0, 90, 180 or 270"); return 0; }
    if ((d.codec == Codec::H264 || d.codec == Codec::Hevc) && d.codecConfig.empty()) { fail("H.264/HEVC track needs avcC/hvcC"); return 0; }
    for (const auto& t : tracks_) if (!t.sizes.empty() || !t.chunkOffsets.empty()) { fail("add tracks before samples"); return 0; }
    Out t;
    t.kind = TrackKind::Video; t.codec = d.codec; t.timescale = d.timescale; t.width = d.width; t.height = d.height;
    t.config = d.codecConfig;
    t.rotation = d.rotation;
    tracks_.push_back(std::move(t));
    return uint32_t(tracks_.size());
}

uint32_t MovieWriter::addAudioTrack(const AudioTrackDesc& d) {
    if (!started_ || finished_) { fail("writer not started"); return 0; }
    if (d.codec != Codec::Aac && d.codec != Codec::PcmS16LE) { fail("unsupported audio codec for muxing"); return 0; }
    if (!d.sampleRate || d.sampleRate >= 65536 || !d.channels) { fail("audio track needs a rate below 65536 Hz and channels"); return 0; }
    if (d.codec == Codec::Aac && d.codecConfig.empty()) { fail("AAC track needs an AudioSpecificConfig"); return 0; }
    for (const auto& t : tracks_) if (!t.sizes.empty() || !t.chunkOffsets.empty()) { fail("add tracks before samples"); return 0; }
    Out t;
    t.kind = TrackKind::Audio; t.codec = d.codec; t.timescale = d.sampleRate; t.sampleRate = d.sampleRate; t.channels = d.channels;
    t.config = d.codecConfig;
    t.mediaStart = d.primingFrames;
    tracks_.push_back(std::move(t));
    return uint32_t(tracks_.size());
}

bool MovieWriter::writeSample(uint32_t track, std::span<const uint8_t> data, int64_t dts, uint32_t duration, bool sync,
                              int32_t ctsOffset) {
    if (!started_ || finished_) return fail("writer not started");
    if (track == 0 || track > tracks_.size()) return fail("unknown track");
    if (data.empty() || data.size() > 0xffffffffu) return fail("empty or oversized sample");
    Out& t = tracks_[track - 1];
    const bool pcm = isPcm(t.codec);
    if (pcm) {
        const uint32_t frameBytes = uint32_t(t.channels) * 2u;
        if (data.size() % frameBytes) return fail("PCM data is not a whole number of frames");
        duration = uint32_t(data.size() / frameBytes);
        sync = true; ctsOffset = 0;
    } else if (duration == 0) return fail("sample duration is zero");
    if (dts < t.nextDts) return fail("decode time goes backwards");
    if (dts > t.nextDts) {
        if (t.durations.empty() && t.chunkSamples.empty()) return fail("first sample must start at time 0 (use an edit for delays)");
        if (pcm) return fail("PCM gap");
        t.durations.back() += uint32_t(dts - t.nextDts);   // a gap lengthens the previous sample
    }
    const uint64_t at = sink_->position();
    if (!sink_->write(data.data(), data.size())) return fail("write error");
    t.chunkOffsets.push_back(at);
    if (pcm) {
        t.chunkSamples.push_back(duration);
    } else {
        t.chunkSamples.push_back(1);
        t.sizes.push_back(uint32_t(data.size()));
        t.durations.push_back(duration);
        t.cts.push_back(ctsOffset);
        if (ctsOffset) t.anyCts = true;
        if (sync) t.syncs.push_back(uint32_t(t.sizes.size()));
        else t.allSync = false;
    }
    t.nextDts = dts + duration;
    return true;
}

void MovieWriter::writeStsd(std::vector<uint8_t>& o, const Out& t) const {
    Builder w{o};
    const size_t stsd = w.full("stsd", 0, 0);
    w.u32(1);
    if (t.kind == TrackKind::Video) {
        const size_t e = w.begin(t.codec == Codec::H264 ? "avc1" : t.codec == Codec::Hevc ? "hvc1" : "jpeg");
        w.zeros(6); w.u16(1);
        w.u16(0); w.u16(0);
        if (brand_ == Brand::QuickTime) { w.u32(0); w.u32(0); w.u32(t.codec == Codec::Mjpeg ? 512 : 0); }
        else w.zeros(12);
        w.u16(t.width); w.u16(t.height);
        w.u32(0x00480000); w.u32(0x00480000); w.u32(0); w.u16(1);
        const char* name = t.codec == Codec::Mjpeg ? "Photo - JPEG" : "AIVERSE REEL";
        const size_t len = std::strlen(name);
        w.u8(uint32_t(len));
        w.bytes({reinterpret_cast<const uint8_t*>(name), len});
        w.zeros(31 - len);
        w.u16(0x18); w.u16(0xffff);
        if (t.codec == Codec::H264 || t.codec == Codec::Hevc) {
            const size_t c = w.begin(t.codec == Codec::H264 ? "avcC" : "hvcC");
            w.bytes(t.config);
            w.end(c);
        }
        w.end(e);
    } else {
        const bool aac = t.codec == Codec::Aac;
        const bool ipcm = !aac && brand_ == Brand::Mp4;
        const size_t e = w.begin(aac ? "mp4a" : ipcm ? "ipcm" : "sowt");
        w.zeros(6); w.u16(1);
        w.u16(0); w.u16(0); w.u32(0);
        w.u16(t.channels); w.u16(16);
        w.u16(0); w.u16(0);
        w.u32(t.sampleRate << 16);
        if (aac) {
            const size_t es = w.full("esds", 0, 0);
            const uint32_t asc = uint32_t(t.config.size());
            w.u8(3); w.u8(3 + 2 + 13 + 2 + asc + 3); w.u16(0); w.u8(0);
            w.u8(4); w.u8(13 + 2 + asc); w.u8(0x40); w.u8(0x15); w.u8(0); w.u16(0); w.u32(0); w.u32(0);
            w.u8(5); w.u8(asc); w.bytes(t.config);
            w.u8(6); w.u8(1); w.u8(2);
            w.end(es);
        } else if (ipcm) {
            const size_t p = w.full("pcmC", 0, 0);
            w.u8(1); w.u8(16);   // little endian, 16 bits
            w.end(p);
        }
        w.end(e);
    }
    w.end(stsd);
}

void MovieWriter::writeTrak(std::vector<uint8_t>& o, const Out& t, uint32_t id) const {
    Builder w{o};
    const bool pcm = isPcm(t.codec);
    uint64_t mediaDuration = 0, samples = 0;
    if (pcm) for (uint32_t n : t.chunkSamples) { mediaDuration += n; samples += n; }
    else { for (uint32_t d : t.durations) mediaDuration += d; samples = t.sizes.size(); }
    // An edit list hides the encoder's priming: presentation starts at media time mediaStart.
    const uint64_t presented = mediaDuration > t.mediaStart ? mediaDuration - t.mediaStart : 0;
    const uint64_t movieDuration = presented * 1000 / std::max<uint32_t>(1, t.timescale);

    const size_t trak = w.begin("trak");
    const size_t tkhd = w.full("tkhd", 0, 3);
    w.u32(0); w.u32(0); w.u32(id); w.u32(0); w.u32(uint32_t(std::min<uint64_t>(movieDuration, 0xffffffffu)));
    w.zeros(8); w.u16(0); w.u16(t.kind == TrackKind::Audio ? 1 : 0); w.u16(t.kind == TrackKind::Audio ? 0x0100 : 0); w.u16(0);
    w.matrix(t.rotation, t.width, t.height);
    w.u32(uint32_t(t.width) << 16); w.u32(uint32_t(t.height) << 16);
    w.end(tkhd);
    if (t.mediaStart > 0) {
        const size_t edts = w.begin("edts");
        const size_t elst = w.full("elst", 0, 0);
        w.u32(1);
        w.u32(uint32_t(std::min<uint64_t>(movieDuration, 0xffffffffu)));   // segment duration (movie timescale)
        w.u32(t.mediaStart);                                                 // media time
        w.u16(1); w.u16(0);                                                  // rate 1.0
        w.end(elst);
        w.end(edts);
    }

    const size_t mdia = w.begin("mdia");
    const size_t mdhd = w.full("mdhd", mediaDuration > 0xffffffffu ? 1 : 0, 0);
    if (mediaDuration > 0xffffffffu) { w.u64(0); w.u64(0); w.u32(t.timescale); w.u64(mediaDuration); }
    else { w.u32(0); w.u32(0); w.u32(t.timescale); w.u32(uint32_t(mediaDuration)); }
    w.u16(0x55c4); w.u16(0);
    w.end(mdhd);
    const size_t hdlr = w.full("hdlr", 0, 0);
    if (brand_ == Brand::QuickTime) w.tag("mhlr"); else w.u32(0);
    if (t.kind == TrackKind::Video) w.tag("vide"); else w.tag("soun");
    w.zeros(12);
    const char* name = t.kind == TrackKind::Video ? "VideoHandler" : "SoundHandler";
    if (brand_ == Brand::QuickTime) w.u8(uint32_t(std::strlen(name)));
    w.bytes({reinterpret_cast<const uint8_t*>(name), std::strlen(name) + (brand_ == Brand::QuickTime ? 0 : 1)});
    w.end(hdlr);

    const size_t minf = w.begin("minf");
    if (t.kind == TrackKind::Video) { const size_t v = w.full("vmhd", 0, 1); w.zeros(8); w.end(v); }
    else { const size_t s = w.full("smhd", 0, 0); w.zeros(4); w.end(s); }
    const size_t dinf = w.begin("dinf");
    const size_t dref = w.full("dref", 0, 0);
    w.u32(1);
    const size_t url = w.full("url ", 0, 1); w.end(url);
    w.end(dref);
    w.end(dinf);

    const size_t stbl = w.begin("stbl");
    writeStsd(o, t);
    {   // stts
        const size_t b = w.full("stts", 0, 0);
        if (pcm) { w.u32(1); w.u32(uint32_t(samples)); w.u32(1); }
        else {
            std::vector<TableRun> runs;
            for (uint32_t d : t.durations) { if (!runs.empty() && runs.back().value == d) ++runs.back().count; else runs.push_back({1, d}); }
            w.u32(uint32_t(runs.size()));
            for (auto r : runs) { w.u32(r.count); w.u32(r.value); }
        }
        w.end(b);
    }
    if (!pcm && t.anyCts) {
        bool negative = false;
        for (int32_t c : t.cts) negative |= c < 0;
        const size_t b = w.full("ctts", negative ? 1 : 0, 0);
        std::vector<std::pair<uint32_t, int32_t>> runs;
        for (int32_t c : t.cts) { if (!runs.empty() && runs.back().second == c) ++runs.back().first; else runs.push_back({1, c}); }
        w.u32(uint32_t(runs.size()));
        for (auto r : runs) { w.u32(r.first); w.u32(uint32_t(r.second)); }
        w.end(b);
    }
    if (!pcm && !t.allSync) {
        const size_t b = w.full("stss", 0, 0);
        w.u32(uint32_t(t.syncs.size()));
        for (uint32_t s : t.syncs) w.u32(s);
        w.end(b);
    }
    {   // stsz
        const size_t b = w.full("stsz", 0, 0);
        if (pcm) { w.u32(uint32_t(t.channels) * 2u); w.u32(uint32_t(samples)); }
        else {
            const bool same = !t.sizes.empty() && std::all_of(t.sizes.begin(), t.sizes.end(), [&](uint32_t s) { return s == t.sizes[0]; });
            w.u32(same ? t.sizes[0] : 0); w.u32(uint32_t(t.sizes.size()));
            if (!same) for (uint32_t s : t.sizes) w.u32(s);
        }
        w.end(b);
    }
    {   // stsc
        const size_t b = w.full("stsc", 0, 0);
        std::vector<std::pair<uint32_t, uint32_t>> runs;   // first chunk, samples per chunk
        for (size_t i = 0; i < t.chunkSamples.size(); ++i)
            if (runs.empty() || runs.back().second != t.chunkSamples[i]) runs.push_back({uint32_t(i + 1), t.chunkSamples[i]});
        w.u32(uint32_t(runs.size()));
        for (auto r : runs) { w.u32(r.first); w.u32(r.second); w.u32(1); }
        w.end(b);
    }
    {   // stco / co64
        const bool wide = forceCo64_ || (!t.chunkOffsets.empty() && t.chunkOffsets.back() > 0xffffffffu);
        const size_t b = wide ? w.full("co64", 0, 0) : w.full("stco", 0, 0);
        w.u32(uint32_t(t.chunkOffsets.size()));
        for (uint64_t c : t.chunkOffsets) { if (wide) w.u64(c); else w.u32(uint32_t(c)); }
        w.end(b);
    }
    w.end(stbl);
    w.end(minf);
    w.end(mdia);
    w.end(trak);
}

std::vector<uint8_t> MovieWriter::buildMoov() const {
    std::vector<uint8_t> o;
    Builder w{o};
    uint64_t duration = 0;
    for (const auto& t : tracks_) {
        uint64_t d = 0;
        if (isPcm(t.codec)) for (uint32_t n : t.chunkSamples) d += n;
        else for (uint32_t x : t.durations) d += x;
        d = d > t.mediaStart ? d - t.mediaStart : 0;
        duration = std::max<uint64_t>(duration, d * 1000 / std::max<uint32_t>(1, t.timescale));
    }
    const size_t moov = w.begin("moov");
    const size_t mvhd = w.full("mvhd", 0, 0);
    w.u32(0); w.u32(0); w.u32(1000); w.u32(uint32_t(std::min<uint64_t>(duration, 0xffffffffu)));
    w.u32(0x00010000); w.u16(0x0100); w.zeros(10);
    w.matrix();
    w.zeros(24);
    w.u32(uint32_t(tracks_.size() + 1));
    w.end(mvhd);
    for (size_t i = 0; i < tracks_.size(); ++i) writeTrak(o, tracks_[i], uint32_t(i + 1));
    w.end(moov);
    return o;
}

bool MovieWriter::finish() {
    if (!started_ || finished_) return fail("writer not started");
    if (tracks_.empty()) return fail("no tracks");
    const uint64_t mdatEnd = sink_->position();
    const uint64_t mdatSize = mdatEnd - mdatStart_;
    uint8_t size[8];
    for (int i = 0; i < 8; ++i) size[i] = uint8_t(mdatSize >> (56 - 8 * i));
    if (!sink_->patch(mdatStart_ + 8, size, 8)) return fail("cannot patch mdat size");
    const auto moov = buildMoov();
    if (moov.size() > 0xffffffffu) return fail("moov too large");
    if (!sink_->write(moov.data(), moov.size())) return fail("write error");
    finished_ = true;
    return true;
}

} // namespace aiverse::video
