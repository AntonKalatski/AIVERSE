// Niantic .spz decoding (MIT-licensed format, https://github.com/nianticlabs/spz):
//   version 4      32-byte plaintext header, TOC, one zstd frame per attribute stream
//   versions 1..3  one gzip stream holding a 16-byte header and the attribute arrays
// Data is stored in RUB (the engine frame) unless an extension says otherwise.
#include "SplatImport.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "third_party/zstd/zstd.h"

// stb_image with static linkage only for its zlib inflater (other TUs carry their own copies).
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "third_party/stb/stb_image.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace aiverse::render::splat {
namespace {

constexpr uint32_t kNgspMagic = 0x5053474e;
constexpr float kSpzColorScale = 0.15f;
constexpr float kSqrt1_2 = 0.707106781186547524401f;
constexpr uint8_t kFlagAntialiased = 0x1, kFlagExtensions = 0x2;

uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint64_t le64(const uint8_t* p) { return uint64_t(le32(p)) | uint64_t(le32(p + 4)) << 32; }

int dimForDegree(int d) { return d == 1 ? 3 : d == 2 ? 8 : d == 3 ? 15 : d == 4 ? 24 : 0; }

float halfToFloat(uint16_t h) {
    const uint32_t s = uint32_t(h >> 15) << 31, e = (h >> 10) & 0x1f, m = h & 0x3ff;
    uint32_t bits;
    if (e == 0) {
        if (m == 0) bits = s;
        else { float f = std::ldexp(float(m), -24); std::memcpy(&bits, &f, 4); bits |= s; }
    } else if (e == 31) bits = s | 0x7f800000u | (m << 13);
    else bits = s | ((e + 112) << 23) | (m << 13);
    float f; std::memcpy(&f, &bits, 4);
    return f;
}

struct Packed {
    uint32_t version = 0, count = 0;
    int shDegree = 0, fractionalBits = 0;
    uint8_t flags = 0;
    std::vector<uint8_t> positions, alphas, colors, scales, rotations, sh;
};

void sizeArrays(Packed& p) {
    const size_t n = p.count;
    p.positions.assign(n * 3 * (p.version == 1 ? 2 : 3), 0);
    p.alphas.assign(n, 0);
    p.colors.assign(n * 3, 0);
    p.scales.assign(n * 3, 0);
    p.rotations.assign(n * (p.version >= 3 ? 4 : 3), 0);
    p.sh.assign(n * size_t(dimForDegree(p.shDegree)) * 3, 0);
}

// gzip (RFC 1952) member -> raw deflate payload, inflated by stb.
bool gunzip(std::span<const uint8_t> in, std::vector<uint8_t>& out, std::string& error) {
    if (in.size() < 18 || in[0] != 0x1f || in[1] != 0x8b || in[2] != 8) { error = "bad gzip header"; return false; }
    const uint8_t flg = in[3];
    size_t pos = 10;
    if (flg & 4) { if (pos + 2 > in.size()) return false; pos += 2 + size_t(in[pos] | in[pos + 1] << 8); }
    if (flg & 8) { while (pos < in.size() && in[pos]) ++pos; ++pos; }
    if (flg & 16) { while (pos < in.size() && in[pos]) ++pos; ++pos; }
    if (flg & 2) pos += 2;
    if (pos + 8 > in.size() || in.size() - pos > size_t(0x7fffffff)) { error = "truncated gzip stream"; return false; }
    int len = 0;
    char* data = stbi_zlib_decode_noheader_malloc(reinterpret_cast<const char*>(in.data() + pos), int(in.size() - pos - 8), &len);
    if (!data || len < 0) { error = "gzip inflate failed"; return false; }
    out.assign(reinterpret_cast<uint8_t*>(data), reinterpret_cast<uint8_t*>(data) + len);
    std::free(data);
    return true;
}

bool readLegacy(std::span<const uint8_t> file, Packed& p, const SplatImportOptions& o, std::string& error) {
    std::vector<uint8_t> raw;
    if (!gunzip(file, raw, error)) return false;
    if (raw.size() < 16 || le32(raw.data()) != kNgspMagic) { error = "SPZ header not found"; return false; }
    p.version = le32(raw.data() + 4);
    p.count = le32(raw.data() + 8);
    p.shDegree = raw[12];
    p.fractionalBits = raw[13];
    p.flags = raw[14];
    if (p.version < 1 || p.version > 3) { error = "unsupported legacy SPZ version " + std::to_string(p.version); return false; }
    if (p.shDegree > 4) { error = "unsupported SPZ SH degree"; return false; }
    if (!p.count || p.count > o.maxSplats) { error = "bad SPZ point count"; return false; }
    sizeArrays(p);
    size_t pos = 16;
    for (auto* v : {&p.positions, &p.alphas, &p.colors, &p.scales, &p.rotations, &p.sh}) {
        if (v->empty()) continue;   // sh is empty at degree 0: data() may be null, memcpy(null, ..., 0) is UB
        if (raw.size() - pos < v->size()) { error = "SPZ data is truncated"; return false; }
        std::memcpy(v->data(), raw.data() + pos, v->size());
        pos += v->size();
    }
    return true;
}

bool readNgsp(std::span<const uint8_t> file, Packed& p, const SplatImportOptions& o, std::string& error,
              std::vector<std::string>& warnings) {
    if (file.size() < 32) { error = "SPZ header is truncated"; return false; }
    p.version = le32(file.data() + 4);
    p.count = le32(file.data() + 8);
    p.shDegree = file[12];
    p.fractionalBits = file[13];
    p.flags = file[14];
    const uint32_t numStreams = file[15], toc = le32(file.data() + 16);
    if (p.version != 4) { error = "unsupported SPZ version " + std::to_string(p.version); return false; }
    if (p.shDegree > 4) { error = "unsupported SPZ SH degree"; return false; }
    if (!p.count || p.count > o.maxSplats) { error = "bad SPZ point count"; return false; }
    if (toc < 32 || toc > file.size() || (file.size() - toc) / 16 < numStreams) { error = "bad SPZ table of contents"; return false; }
    if (p.flags & kFlagExtensions)
        warnings.push_back("SPZ extensions are ignored (data is read as RUB)");
    sizeArrays(p);
    std::vector<std::vector<uint8_t>*> dests;
    for (auto* v : {&p.positions, &p.alphas, &p.colors, &p.scales, &p.rotations, &p.sh}) if (!v->empty()) dests.push_back(v);
    if (dests.size() != numStreams) { error = "SPZ stream count mismatch"; return false; }
    uint64_t offset = uint64_t(toc) + uint64_t(numStreams) * 16;
    for (uint32_t i = 0; i < numStreams; ++i) {
        const uint64_t compressed = le64(file.data() + toc + i * 16), uncompressed = le64(file.data() + toc + i * 16 + 8);
        if (uncompressed != dests[i]->size()) { error = "SPZ stream size mismatch"; return false; }
        if (offset > file.size() || compressed > file.size() - offset) { error = "SPZ stream is truncated"; return false; }
        const size_t got = ZSTD_decompress(dests[i]->data(), dests[i]->size(), file.data() + offset, size_t(compressed));
        if (ZSTD_isError(got) || got != dests[i]->size()) { error = "SPZ zstd stream failed to decode"; return false; }
        offset += compressed;
    }
    return true;
}

void unpackSmallestThree(float q[4], const uint8_t* r) {   // q in x, y, z, w order
    uint32_t comp = le32(r);
    constexpr uint32_t mask = (1u << 9) - 1u;
    const int largest = int(comp >> 30);
    float sum = 0;
    for (int i = 3; i >= 0; --i) {
        if (i == largest) continue;
        const uint32_t mag = comp & mask, neg = (comp >> 9) & 1u;
        comp >>= 10;
        q[i] = kSqrt1_2 * float(mag) / float(mask) * (neg ? -1.0f : 1.0f);
        sum += q[i] * q[i];
    }
    q[largest] = std::sqrt(std::max(0.0f, 1.0f - sum));
}

} // namespace

SplatImportResult decodeSpz(std::span<const uint8_t> bytes, const SplatImportOptions& options) {
    SplatImportResult r;
    r.format = SplatFormat::Spz;
    r.sourceFrame = SplatFrame::RUB;
    Packed p;
    const bool ngsp = bytes.size() >= 4 && le32(bytes.data()) == kNgspMagic;
    if (!(ngsp ? readNgsp(bytes, p, options, r.error, r.warnings) : readLegacy(bytes, p, options, r.error))) return r;
    r.declaredCount = p.count;
    r.sourceShDegree = p.shDegree;
    const int degree = std::min(p.shDegree, kMaxShDegree);
    if (p.shDegree > kMaxShDegree) r.warnings.push_back("SH degree 4 cut to 3");
    SplatCloud& c = r.cloud;
    c.resize(p.count, uint8_t(degree));
    c.antialiased = (p.flags & kFlagAntialiased) != 0;
    const float posScale = 1.0f / float(1u << std::min(p.fractionalBits, 30));
    const int fileDim = dimForDegree(p.shDegree), dim = shRestCount(degree);
    for (size_t i = 0; i < p.count; ++i) {
        for (int k = 0; k < 3; ++k) {
            const size_t j = i * 3 + size_t(k);
            if (p.version == 1) {
                c.position[j] = halfToFloat(uint16_t(p.positions[j * 2] | p.positions[j * 2 + 1] << 8));
            } else {
                int32_t fx = int32_t(uint32_t(p.positions[j * 3]) | uint32_t(p.positions[j * 3 + 1]) << 8 | uint32_t(p.positions[j * 3 + 2]) << 16);
                if (fx & 0x800000) fx |= int32_t(0xff000000u);
                c.position[j] = float(fx) * posScale;
            }
            c.scale[j] = std::exp(float(p.scales[j]) / 16.0f - 10.0f);
            c.shDc[j] = (float(p.colors[j]) / 255.0f - 0.5f) / kSpzColorScale;
        }
        c.opacity[i] = float(p.alphas[i]) / 255.0f;   // stored after the sigmoid
        float* q = c.rotation.data() + i * 4;
        if (p.version >= 3) unpackSmallestThree(q, p.rotations.data() + i * 4);
        else {
            float s = 0;
            for (int k = 0; k < 3; ++k) { q[k] = float(p.rotations[i * 3 + size_t(k)]) / 127.5f - 1.0f; s += q[k] * q[k]; }
            q[3] = std::sqrt(std::max(0.0f, 1.0f - s));
        }
        const uint8_t* src = p.sh.data() + i * size_t(fileDim) * 3;
        float* dst = c.shRest.data() + i * size_t(dim) * 3;
        for (int j = 0; j < dim * 3; ++j) dst[j] = (float(src[j]) - 128.0f) / 128.0f;
    }
    // SPZ colours are DC coefficients scaled by 0.15 instead of SH_C0 so that out-of-range base
    // colours survive 8 bits; the formula above already maps them back to raw DC.
    r.ok = true;
    return r;
}

} // namespace aiverse::render::splat
