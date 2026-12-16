// .aspl writer and reader (stage G4). See SplatAspl.h for the layout.
// File I/O and format coding: outside the GPU twin rule (I/O code), no GPU twin.
#include "SplatAspl.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include "third_party/zstd/zstd.h"

namespace aiverse::render::splat {
namespace {

constexpr size_t kHeaderBytes = 64;
constexpr size_t kChunkFloats = 12;
constexpr float kDcScale = 4096.0f;
constexpr float kSqrt1_2 = 0.70710678118654752f;

template <class T> void put(std::vector<uint8_t>& b, T v) {
    const size_t at = b.size();
    b.resize(at + sizeof(T));
    std::memcpy(b.data() + at, &v, sizeof(T));
}
template <class T> T get(const uint8_t* p) {
    T v;
    std::memcpy(&v, p, sizeof(T));
    return v;
}

uint32_t packRotation(const float* q) {
    int big = 0;
    for (int k = 1; k < 4; ++k)
        if (std::fabs(q[k]) > std::fabs(q[big])) big = k;
    const float sign = q[big] < 0.0f ? -1.0f : 1.0f;
    uint32_t out = uint32_t(big) << 30;
    int slot = 0;
    for (int k = 0; k < 4; ++k) {
        if (k == big) continue;
        const float v = std::clamp(q[k] * sign / kSqrt1_2 * 0.5f + 0.5f, 0.0f, 1.0f);
        out |= uint32_t(std::lround(v * 1023.0f)) << (10 * (2 - slot));
        ++slot;
    }
    return out;
}
void unpackRotation(uint32_t v, float* q) {
    const int big = int(v >> 30);
    float sum = 0;
    int slot = 0;
    for (int k = 0; k < 4; ++k) {
        if (k == big) continue;
        const float u = float((v >> (10 * (2 - slot))) & 1023u) / 1023.0f;
        q[k] = (u - 0.5f) * 2.0f * kSqrt1_2;
        sum += q[k] * q[k];
        ++slot;
    }
    q[big] = std::sqrt(std::max(0.0f, 1.0f - sum));
}

size_t payloadBytes(uint32_t n, uint32_t chunks, size_t restPerSplat) {
    return size_t(chunks) * kChunkFloats * 4 + size_t(n) * (6 + 3 + 1 + 4 + 6 + restPerSplat);
}

} // namespace

bool splatAsplCanCompress() {
#if AIVERSE_SPLAT_ZSTD_WRITE
    return true;
#else
    return false;
#endif
}

bool writeSplatAspl(const SplatCloud& c, std::vector<uint8_t>& out, std::string* error, const SplatAsplWriteOptions& options) {
    auto fail = [&](const char* why) { if (error) *error = why; return false; };
    if (!c.sizesConsistent() || c.count == 0) return fail("cloud is empty or inconsistent");
    for (uint32_t i = 0; i < c.count; ++i)
        for (int k = 0; k < 3; ++k)
            if (!std::isfinite(c.position[size_t(i) * 3 + size_t(k)]) || !(c.scale[size_t(i) * 3 + size_t(k)] > 0.0f))
                return fail("cloud has invalid splats (run importSplats with dropInvalid)");
    const SplatChunkOrder o = buildSplatChunkOrder(c);
    const size_t rest = c.restPerSplat();
    const uint32_t n = c.count, chunkCount = uint32_t(o.chunks.size());
    float shScale = 0;
    for (float v : c.shRest) shScale = std::max(shScale, std::fabs(v));
    if (!(shScale > 0.0f)) shScale = 1.0f;

    std::vector<uint8_t> payload;
    payload.reserve(payloadBytes(n, chunkCount, rest));
    struct Box { float lo[3], hi[3], slo, shi; };
    std::vector<Box> boxes(chunkCount);
    for (uint32_t ch = 0; ch < chunkCount; ++ch) {
        const SplatChunk& k = o.chunks[ch];
        Box& b = boxes[ch];
        for (int a = 0; a < 3; ++a) { b.lo[a] = 1e30f; b.hi[a] = -1e30f; }
        b.slo = 1e30f; b.shi = -1e30f;
        for (uint32_t r = k.first; r < k.first + k.count; ++r) {
            const size_t i = o.order[r];
            for (int a = 0; a < 3; ++a) {
                b.lo[a] = std::min(b.lo[a], c.position[i * 3 + size_t(a)]);
                b.hi[a] = std::max(b.hi[a], c.position[i * 3 + size_t(a)]);
                const float ls = std::log(c.scale[i * 3 + size_t(a)]);
                b.slo = std::min(b.slo, ls); b.shi = std::max(b.shi, ls);
            }
        }
        for (int a = 0; a < 3; ++a) put(payload, k.centre[a]);
        put(payload, k.radius);
        for (int a = 0; a < 3; ++a) put(payload, b.lo[a]);
        for (int a = 0; a < 3; ++a) put(payload, b.hi[a]);
        put(payload, b.slo); put(payload, b.shi);
    }
    auto chunkOf = [&](uint32_t r) -> const Box& { return boxes[r >> kSplatChunkShift]; };
    for (uint32_t r = 0; r < n; ++r) {
        const Box& b = chunkOf(r);
        const size_t i = o.order[r];
        for (int a = 0; a < 3; ++a) {
            const float ext = b.hi[a] - b.lo[a];
            const float u = ext > 0.0f ? (c.position[i * 3 + size_t(a)] - b.lo[a]) / ext : 0.0f;
            put(payload, uint16_t(std::lround(std::clamp(u, 0.0f, 1.0f) * 65535.0f)));
        }
    }
    for (uint32_t r = 0; r < n; ++r) {
        const Box& b = chunkOf(r);
        const size_t i = o.order[r];
        const float ext = b.shi - b.slo;
        for (int a = 0; a < 3; ++a) {
            const float u = ext > 0.0f ? (std::log(c.scale[i * 3 + size_t(a)]) - b.slo) / ext : 0.0f;
            put(payload, uint8_t(std::lround(std::clamp(u, 0.0f, 1.0f) * 255.0f)));
        }
    }
    for (uint32_t r = 0; r < n; ++r) put(payload, uint8_t(std::lround(std::clamp(c.opacity[o.order[r]], 0.0f, 1.0f) * 255.0f)));
    for (uint32_t r = 0; r < n; ++r) put(payload, packRotation(&c.rotation[size_t(o.order[r]) * 4]));
    for (uint32_t r = 0; r < n; ++r)
        for (int a = 0; a < 3; ++a)
            put(payload, int16_t(std::clamp(std::lround(c.shDc[size_t(o.order[r]) * 3 + size_t(a)] * kDcScale), -32767L, 32767L)));
    for (uint32_t r = 0; r < n; ++r)
        for (size_t j = 0; j < rest; ++j)
            put(payload, int8_t(std::clamp(std::lround(c.shRest[size_t(o.order[r]) * rest + j] / shScale * 127.0f), -127L, 127L)));

    uint8_t flags = c.antialiased ? 1u : 0u;
    std::vector<uint8_t> stored;
#if AIVERSE_SPLAT_ZSTD_WRITE
    if (options.compress) {
        stored.resize(ZSTD_compressBound(payload.size()));
        const size_t got = ZSTD_compress(stored.data(), stored.size(), payload.data(), payload.size(), options.zstdLevel);
        if (ZSTD_isError(got)) return fail("zstd compression failed");
        stored.resize(got);
        flags |= 2u;
    }
#else
    (void)options;
#endif
    const std::vector<uint8_t>& body = (flags & 2u) ? stored : payload;
    out.clear();
    out.reserve(kHeaderBytes + body.size());
    out.insert(out.end(), {'A', 'S', 'P', 'L'});
    put(out, kAsplVersion);
    put(out, n);
    put(out, chunkCount);
    put(out, uint8_t(c.shDegree));
    put(out, flags);
    put(out, uint16_t(0));
    put(out, shScale);
    put(out, uint64_t(payload.size()));
    put(out, uint64_t(body.size()));
    out.resize(kHeaderBytes, 0);
    out.insert(out.end(), body.begin(), body.end());
    return true;
}

namespace {

struct Envelope {
    uint32_t n = 0, chunkCount = 0;
    uint8_t degree = 0, flags = 0;
    float shScale = 0;
    uint64_t payloadSize = 0, storedSize = 0;
    size_t rest = 0;
};

bool readHeader(std::span<const uint8_t> header, uint64_t fileBytes, const SplatImportOptions& options,
                Envelope& info, SplatImportResult& r) {
    r.format = SplatFormat::Aspl;
    r.sourceFrame = SplatFrame::RUB;
    if (header.size() < kHeaderBytes || std::memcmp(header.data(), "ASPL", 4) != 0) {
        r.error = "not an .aspl file";
        return false;
    }
    const uint8_t* h = header.data();
    const uint32_t version = get<uint32_t>(h + 4);
    auto& [n, chunkCount, degree, flags, shScale, payloadSize, storedSize, rest] = info;
    n = get<uint32_t>(h + 8);
    chunkCount = get<uint32_t>(h + 12);
    degree = h[16];
    flags = h[17];
    shScale = get<float>(h + 20);
    payloadSize = get<uint64_t>(h + 24);
    storedSize = get<uint64_t>(h + 32);
    r.declaredCount = n;
    if (version != kAsplVersion) { r.error = ".aspl version " + std::to_string(version) + " is not supported"; return false; }
    if (n == 0 || n > std::min(options.maxSplats, kMaxSplatsPerCloud) || degree > kMaxShDegree || !std::isfinite(shScale) ||
        chunkCount != (n + kSplatChunkSize - 1) / kSplatChunkSize) {
        r.error = ".aspl header is invalid";
        return false;
    }
    rest = size_t(shRestCount(degree)) * 3;
    const uint64_t expected = uint64_t(chunkCount) * kChunkFloats * 4 + uint64_t(n) * (20 + rest);
    if (payloadSize != expected || storedSize != fileBytes - kHeaderBytes ||
        (!(flags & 2u) && storedSize != payloadSize)) {
        r.error = ".aspl is truncated or its sizes do not match";
        return false;
    }
    return true;
}

} // namespace

std::optional<SplatImportResult> streamSplatAspl(uint64_t fileBytes, const SplatRangeRead& read,
    const SplatImportOptions& options, const SplatPageReady& firstPage, uint32_t chunksPerPage) {
    SplatImportResult out;
    std::array<uint8_t, kHeaderBytes> header{};
    if (!chunksPerPage || chunksPerPage > 4096 || !read || fileBytes < kHeaderBytes || !read(0, header.data(), header.size())) {
        out.error = "cannot read .aspl header or invalid page size";
        return out;
    }
    Envelope e;
    if (!readHeader(header, fileBytes, options, e, out)) return out;
    if (e.flags & 2u) return std::nullopt;
    out.sourceShDegree = e.degree;
    auto opts = options;
    opts.dropInvalid = false;  // drop once at the end, including pages consisting entirely of discarded splats
    auto finish = [&](SplatImportResult& result) {
        if (options.dropInvalid) result.dropped = dropInvalidSplats(result.cloud);
        if (result.dropped) {
            result.chunks.clear();
            result.warnings.push_back(std::to_string(result.dropped) + " invalid splats removed");
        }
        result.ok = result.cloud.count != 0;
        if (!result.ok) result.error = "file has no usable splats";
    };
    for (uint32_t start = 0; start < e.chunkCount;) {
        const uint32_t chunks = std::min(chunksPerPage, e.chunkCount - start);
        const uint32_t first = start * kSplatChunkSize;
        const uint32_t count = std::min(e.n - first, chunks * kSplatChunkSize);
        // Slice the table and six streams into a self-contained v1 page. Reuse
        // the normal decoder, including SH truncation and conservative spheres.
        std::vector<uint8_t> page(header.begin(), header.end());
        const uint64_t payload = payloadBytes(count, chunks, e.rest);
        std::memcpy(page.data() + 8, &count, sizeof count);
        std::memcpy(page.data() + 12, &chunks, sizeof chunks);
        std::memcpy(page.data() + 24, &payload, sizeof payload);
        std::memcpy(page.data() + 32, &payload, sizeof payload);
        page.resize(kHeaderBytes + size_t(payload));
        size_t dst = kHeaderBytes;
        uint64_t source = kHeaderBytes;
        auto slice = [&](size_t stride, uint32_t offset, uint32_t amount, uint32_t total) {
            const size_t size = stride * amount;
            if (size && !read(source + uint64_t(offset) * stride, page.data() + dst, size)) return false;
            dst += size;
            source += uint64_t(total) * stride;
            return true;
        };
        bool ok = slice(kChunkFloats * 4, start, chunks, e.chunkCount);
        for (size_t stride : std::array<size_t, 6>{6, 3, 1, 4, 6, e.rest}) ok = ok && slice(stride, first, count, e.n);
        if (!ok) { out.error = "cannot read .aspl page"; return out; }
        auto part = importSplats("page.aspl", page, opts);
        if (!part.ok) return part;
        if (chunks == e.chunkCount) { finish(part); return part; }
        if (!start) {
            out.cloud.count = e.n;
            out.cloud.shDegree = part.cloud.shDegree;
            out.cloud.antialiased = part.cloud.antialiased;
            out.chunks.reserve(e.chunkCount);
        }
        auto copy = [&](auto& target, const auto& src, size_t stride) {
            if (!start) target.reserve(size_t(e.n) * stride);
            target.insert(target.end(), src.begin(), src.end());
        };
        copy(out.cloud.position, part.cloud.position, 3);
        copy(out.cloud.rotation, part.cloud.rotation, 4);
        copy(out.cloud.scale, part.cloud.scale, 3);
        copy(out.cloud.opacity, part.cloud.opacity, 1);
        copy(out.cloud.shDc, part.cloud.shDc, 3);
        copy(out.cloud.shRest, part.cloud.shRest, part.cloud.restPerSplat());
        for (auto chunk : part.chunks) {
            chunk.first += first;
            out.chunks.push_back(chunk);
        }
        if (!start && firstPage) {
            finish(part);
            if (part.ok) firstPage(std::move(part));
        }
        start += chunks;
    }
    finish(out);
    return out;
}

SplatImportResult decodeSplatAspl(std::span<const uint8_t> bytes, const SplatImportOptions& options) {
    SplatImportResult r;
    Envelope info;
    if (!readHeader(bytes, bytes.size(), options, info, r)) return r;
    const auto& [n, chunkCount, degree, flags, shScale, payloadSize, storedSize, rest] = info;
    if (uint64_t(size_t(payloadSize)) != payloadSize) { r.error = ".aspl payload exceeds the address space"; return r; }
    std::vector<uint8_t> inflated;
    const uint8_t* p = bytes.data() + kHeaderBytes;
    if (flags & 2u) {
        inflated.resize(size_t(payloadSize));
        const size_t got = ZSTD_decompress(inflated.data(), inflated.size(), p, size_t(storedSize));
        if (ZSTD_isError(got) || got != inflated.size()) { r.error = ".aspl zstd payload is corrupt"; return r; }
        p = inflated.data();
    }
    r.sourceShDegree = degree;
    SplatCloud& c = r.cloud;
    c.resize(n, degree);
    c.antialiased = flags & 1u;
    struct Box { float lo[3], hi[3], slo, shi; };
    std::vector<Box> boxes(chunkCount);
    r.chunks.resize(chunkCount);
    for (uint32_t ch = 0; ch < chunkCount; ++ch, p += kChunkFloats * 4) {
        float f[kChunkFloats];
        std::memcpy(f, p, sizeof f);
        SplatChunk& k = r.chunks[ch];
        for (int a = 0; a < 3; ++a) k.centre[a] = f[a];
        k.radius = f[3];
        k.first = ch * kSplatChunkSize;
        k.count = std::min(kSplatChunkSize, n - k.first);
        for (int a = 0; a < 3; ++a) { boxes[ch].lo[a] = f[4 + a]; boxes[ch].hi[a] = f[7 + a]; }
        boxes[ch].slo = f[10]; boxes[ch].shi = f[11];
    }
    for (uint32_t i = 0; i < n; ++i, p += 6) {
        const Box& b = boxes[i >> kSplatChunkShift];
        for (int a = 0; a < 3; ++a)
            c.position[size_t(i) * 3 + size_t(a)] = b.lo[a] + float(get<uint16_t>(p + 2 * a)) / 65535.0f * (b.hi[a] - b.lo[a]);
    }
    for (uint32_t i = 0; i < n; ++i, p += 3) {
        const Box& b = boxes[i >> kSplatChunkShift];
        for (int a = 0; a < 3; ++a) c.scale[size_t(i) * 3 + size_t(a)] = std::exp(b.slo + float(p[a]) / 255.0f * (b.shi - b.slo));
    }
    for (uint32_t i = 0; i < n; ++i, ++p) c.opacity[i] = float(*p) / 255.0f;
    for (uint32_t i = 0; i < n; ++i, p += 4) unpackRotation(get<uint32_t>(p), &c.rotation[size_t(i) * 4]);
    for (uint32_t i = 0; i < n; ++i, p += 6)
        for (int a = 0; a < 3; ++a) c.shDc[size_t(i) * 3 + size_t(a)] = float(get<int16_t>(p + 2 * a)) / kDcScale;
    for (uint32_t i = 0; i < n; ++i, p += rest)
        for (size_t j = 0; j < rest; ++j) c.shRest[size_t(i) * rest + j] = float(int8_t(p[j])) / 127.0f * shScale;
    // Spheres from the decoded (quantised) splats, so chunk culling stays conservative for what is drawn.
    for (SplatChunk& k : r.chunks) {
        float rad = 0;
        for (uint32_t i = k.first; i < k.first + k.count; ++i) {
            float d2 = 0;
            for (int a = 0; a < 3; ++a) { const float d = c.position[size_t(i) * 3 + size_t(a)] - k.centre[a]; d2 += d * d; }
            const float sigma = std::max({c.scale[size_t(i) * 3], c.scale[size_t(i) * 3 + 1], c.scale[size_t(i) * 3 + 2]});
            rad = std::max(rad, std::sqrt(d2) + 3.0f * sigma);
        }
        k.radius = rad * 1.0001f + 1e-6f;
    }
    r.ok = true;
    return r;
}

} // namespace aiverse::render::splat
