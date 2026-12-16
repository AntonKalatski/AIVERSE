// Gaussian splat importers (stage G1): .ply (binary LE/BE and ASCII), .splat, .spz v2/v3 (gzip)
// and v4 (zstd). Files are written by this test with the reference encodings, so no binary
// fixtures are checked in. Also checks the axis conversion against covariance and SH evaluation.
#include "engine/render/splat/SplatAspl.h"
#include "engine/render/splat/SplatConvert.h"
#include "engine/render/splat/SplatImport.h"
#include "../TestCheck.h"
#include "engine/data/Json.h"
#include "engine/data/Base64.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace aiverse::render::splat;

namespace {

struct Ref {   // one splat in "file" terms (3DGS PLY conventions)
    float pos[3], logScale[3], rotWxyz[4], opacityLogit, dc[3];
    float rest[45];   // channel-major like f_rest_*: [ch * 15 + j]
};

std::vector<Ref> makeRefs(int n) {
    std::vector<Ref> v(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        Ref& r = v[size_t(i)];
        for (int k = 0; k < 3; ++k) {
            r.pos[k] = float(i) * 0.37f - float(k) * 1.25f + 0.5f;
            r.logScale[k] = -3.0f + 0.4f * float((i + k) % 5);
            r.dc[k] = 0.6f * std::sin(float(i * 3 + k));
        }
        float q[4] = {1.0f + 0.1f * float(i), 0.3f * std::cos(float(i)), -0.2f + 0.05f * float(i), 0.4f * std::sin(float(i * 2))};
        const float qn = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        for (int k = 0; k < 4; ++k) r.rotWxyz[k] = q[k] / qn;
        r.opacityLogit = -1.5f + 0.6f * float(i % 7);
        for (int j = 0; j < 45; ++j) r.rest[j] = 0.45f * std::sin(float(i * 45 + j) * 0.7f);
    }
    return v;
}

float sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }

void put32(std::vector<uint8_t>& b, uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); }
void putF(std::vector<uint8_t>& b, float f, bool bigEndian = false) {
    uint32_t u; std::memcpy(&u, &f, 4);
    if (bigEndian) for (int k = 3; k >= 0; --k) b.push_back(uint8_t(u >> (8 * k)));
    else put32(b, u);
}
void putText(std::vector<uint8_t>& b, const std::string& s) { b.insert(b.end(), s.begin(), s.end()); }

std::vector<uint8_t> writePly(const std::vector<Ref>& refs, int degree, const char* encoding, bool extraNormals) {
    const int rest = degree == 0 ? 0 : (degree + 1) * (degree + 1) - 1;
    std::string h = "ply\nformat " + std::string(encoding) + " 1.0\ncomment written by splat_import test\n";
    h += "element vertex " + std::to_string(refs.size()) + "\n";
    h += "property float x\nproperty float y\nproperty float z\n";
    if (extraNormals) h += "property float nx\nproperty float ny\nproperty float nz\n";
    for (int k = 0; k < 3; ++k) h += "property float f_dc_" + std::to_string(k) + "\n";
    for (int j = 0; j < rest * 3; ++j) h += "property float f_rest_" + std::to_string(j) + "\n";
    h += "property float opacity\n";
    for (int k = 0; k < 3; ++k) h += "property float scale_" + std::to_string(k) + "\n";
    for (int k = 0; k < 4; ++k) h += "property float rot_" + std::to_string(k) + "\n";
    h += "end_header\n";
    std::vector<uint8_t> b;
    putText(b, h);
    const bool ascii = std::string(encoding) == "ascii", be = std::string(encoding) == "binary_big_endian";
    auto emit = [&](float f) {
        if (ascii) { char t[64]; std::snprintf(t, sizeof t, "%.9g ", double(f)); putText(b, t); }
        else putF(b, f, be);
    };
    for (const Ref& r : refs) {
        for (float p : r.pos) emit(p);
        if (extraNormals) for (int k = 0; k < 3; ++k) emit(0.0f);
        for (float d : r.dc) emit(d);
        for (int ch = 0; ch < 3; ++ch) for (int j = 0; j < rest; ++j) emit(r.rest[ch * 15 + j]);
        emit(r.opacityLogit);
        for (float s : r.logScale) emit(s);
        for (float q : r.rotWxyz) emit(q);
        if (ascii) putText(b, "\n");
    }
    return b;
}

uint8_t u8(float x) { return uint8_t(std::clamp(std::round(x), 0.0f, 255.0f)); }

std::vector<uint8_t> writeDotSplat(const std::vector<Ref>& refs) {
    std::vector<uint8_t> b;
    for (const Ref& r : refs) {
        for (float p : r.pos) putF(b, p);
        for (float s : r.logScale) putF(b, std::exp(s));
        for (float d : r.dc) b.push_back(u8((0.5f + kShC0 * d) * 255.0f));
        b.push_back(u8(sigmoid(r.opacityLogit) * 255.0f));
        for (float q : r.rotWxyz) b.push_back(u8(q * 128.0f + 128.0f));
    }
    return b;
}

// SPZ packing as in the reference packGaussians (positions in the file are RUB).
struct SpzArrays { std::vector<uint8_t> positions, alphas, colors, scales, rotations, sh; };
SpzArrays packSpz(const std::vector<Ref>& refs, int degree, int version) {
    SpzArrays a;
    const int dim = degree == 0 ? 0 : (degree + 1) * (degree + 1) - 1;
    for (const Ref& r : refs) {
        for (float p : r.pos) {
            const int32_t fx = int32_t(std::round(p * 4096.0f));
            for (int k = 0; k < 3; ++k) a.positions.push_back(uint8_t(uint32_t(fx) >> (8 * k)));
        }
        a.alphas.push_back(u8(sigmoid(r.opacityLogit) * 255.0f));
        for (float d : r.dc) a.colors.push_back(u8(d * (0.15f * 255.0f) + 0.5f * 255.0f));
        for (float s : r.logScale) a.scales.push_back(u8((s + 10.0f) * 16.0f));
        const float q[4] = {r.rotWxyz[1], r.rotWxyz[2], r.rotWxyz[3], r.rotWxyz[0]};   // xyzw
        if (version >= 3) {
            unsigned largest = 0;
            for (unsigned i = 1; i < 4; ++i) if (std::fabs(q[i]) > std::fabs(q[largest])) largest = i;
            const unsigned negate = q[largest] < 0;
            uint32_t comp = largest;
            for (unsigned i = 0; i < 4; ++i) {
                if (i == largest) continue;
                const uint32_t negbit = (q[i] < 0) ^ negate;
                const uint32_t mag = uint32_t(float((1u << 9) - 1u) * (std::fabs(q[i]) / 0.70710678f) + 0.5f);
                comp = (comp << 10) | (negbit << 9) | mag;
            }
            put32(a.rotations, comp);
        } else {
            const float s = q[3] < 0 ? -127.5f : 127.5f;
            for (int k = 0; k < 3; ++k) a.rotations.push_back(u8(q[k] * s + 127.5f));
        }
        for (int j = 0; j < dim; ++j)
            for (int ch = 0; ch < 3; ++ch) a.sh.push_back(uint8_t(std::clamp(int(std::round(r.rest[ch * 15 + j] * 128.0f) + 128.0f), 0, 255)));
    }
    return a;
}

std::vector<uint8_t> gzipStored(const std::vector<uint8_t>& raw) {
    std::vector<uint8_t> g = {0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff};
    size_t pos = 0;
    do {
        const size_t len = std::min<size_t>(raw.size() - pos, 65535);
        g.push_back(pos + len == raw.size() ? 1 : 0);
        g.push_back(uint8_t(len)); g.push_back(uint8_t(len >> 8));
        g.push_back(uint8_t(~len)); g.push_back(uint8_t(~len >> 8));
        g.insert(g.end(), raw.begin() + std::ptrdiff_t(pos), raw.begin() + std::ptrdiff_t(pos + len));
        pos += len;
    } while (pos < raw.size());
    put32(g, 0); put32(g, uint32_t(raw.size()));   // CRC not checked by the reader
    return g;
}

std::vector<uint8_t> zstdRaw(const std::vector<uint8_t>& raw) {   // one frame of raw blocks
    std::vector<uint8_t> f;
    put32(f, 0xFD2FB528u);
    f.push_back(0xA0);   // single segment, 4-byte frame content size, no checksum
    put32(f, uint32_t(raw.size()));
    size_t pos = 0;
    do {
        const size_t len = std::min<size_t>(raw.size() - pos, 1u << 17);
        const uint32_t hdr = uint32_t(pos + len == raw.size()) | (0u << 1) | uint32_t(len) << 3;
        f.push_back(uint8_t(hdr)); f.push_back(uint8_t(hdr >> 8)); f.push_back(uint8_t(hdr >> 16));
        f.insert(f.end(), raw.begin() + std::ptrdiff_t(pos), raw.begin() + std::ptrdiff_t(pos + len));
        pos += len;
    } while (pos < raw.size());
    return f;
}

std::vector<uint8_t> writeSpz(const std::vector<Ref>& refs, int degree, int version) {
    const SpzArrays a = packSpz(refs, degree, version);
    const std::vector<const std::vector<uint8_t>*> streams = {&a.positions, &a.alphas, &a.colors, &a.scales, &a.rotations, &a.sh};
    if (version < 4) {
        std::vector<uint8_t> raw;
        put32(raw, 0x5053474e); put32(raw, uint32_t(version)); put32(raw, uint32_t(refs.size()));
        raw.push_back(uint8_t(degree)); raw.push_back(12); raw.push_back(0); raw.push_back(0);
        for (auto* s : streams) raw.insert(raw.end(), s->begin(), s->end());
        return gzipStored(raw);
    }
    std::vector<std::vector<uint8_t>> frames;
    for (auto* s : streams) if (!s->empty()) frames.push_back(zstdRaw(*s));
    std::vector<uint8_t> f;
    put32(f, 0x5053474e); put32(f, 4); put32(f, uint32_t(refs.size()));
    f.push_back(uint8_t(degree)); f.push_back(12); f.push_back(1 /*antialiased*/); f.push_back(uint8_t(frames.size()));
    put32(f, 32);
    for (int k = 0; k < 12; ++k) f.push_back(0);
    size_t i = 0;
    for (auto* s : streams) {
        if (s->empty()) continue;
        put32(f, uint32_t(frames[i].size())); put32(f, 0);
        put32(f, uint32_t(s->size())); put32(f, 0);
        ++i;
    }
    for (auto& fr : frames) f.insert(f.end(), fr.begin(), fr.end());
    return f;
}

bool near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }

// Rotation matrix of quaternion (x, y, z, w) times diag(s^2) times transpose: the covariance.
std::array<float, 9> covariance(const float* q, const float* s) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float R[9] = {1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y),
                        2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x),
                        2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)};
    std::array<float, 9> c{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) c[size_t(i * 3 + j)] += R[i * 3 + k] * s[k] * s[k] * R[j * 3 + k];
    return c;
}

// Compares a decoded cloud (in the source frame) to the reference values with given tolerances.
void checkAgainstRefs(const SplatCloud& c, const std::vector<Ref>& refs, int degree, float posTol, float scaleRel,
                      float rotTol, float opTol, float dcTol, float shTol) {
    AIVERSE_TEST_CHECK(c.count == refs.size());
    AIVERSE_TEST_CHECK(c.shDegree == degree);
    AIVERSE_TEST_CHECK(c.sizesConsistent());
    const int rest = shRestCount(degree);
    for (size_t i = 0; i < refs.size(); ++i) {
        const Ref& r = refs[i];
        for (int k = 0; k < 3; ++k) {
            AIVERSE_TEST_CHECK(near(c.position[i * 3 + size_t(k)], r.pos[k], posTol));
            AIVERSE_TEST_CHECK(near(c.scale[i * 3 + size_t(k)], std::exp(r.logScale[k]), std::exp(r.logScale[k]) * scaleRel));
            AIVERSE_TEST_CHECK(near(c.shDc[i * 3 + size_t(k)], r.dc[k], dcTol));
        }
        const float q[4] = {r.rotWxyz[1], r.rotWxyz[2], r.rotWxyz[3], r.rotWxyz[0]};
        const float sign = q[3] < 0 ? -1.0f : 1.0f;   // decoded quaternions have w >= 0
        for (int k = 0; k < 4; ++k) AIVERSE_TEST_CHECK(near(c.rotation[i * 4 + size_t(k)], q[k] * sign, rotTol));
        AIVERSE_TEST_CHECK(near(c.opacity[i], sigmoid(r.opacityLogit), opTol));
        for (int j = 0; j < rest; ++j)
            for (int ch = 0; ch < 3; ++ch)
                AIVERSE_TEST_CHECK(near(c.shRest[i * size_t(rest) * 3 + size_t(j) * 3 + size_t(ch)], r.rest[ch * 15 + j], shTol));
    }
}

SplatImportOptions keepAxes() { SplatImportOptions o; o.convertToEngineAxes = false; return o; }

void testPly() {
    const auto refs = makeRefs(23);
    for (const char* enc : {"binary_little_endian", "binary_big_endian", "ascii"}) {
        for (int degree : {0, 1, 3}) {
            const auto bytes = writePly(refs, degree, enc, degree == 1);
            AIVERSE_TEST_CHECK(isGaussianSplatPly(bytes));
            AIVERSE_TEST_CHECK(detectSplatFormat("scan.ply", bytes) == SplatFormat::Ply);
            const auto r = importSplats("scan.ply", bytes, keepAxes());
            AIVERSE_TEST_CHECK(r.ok);
            AIVERSE_TEST_CHECK(r.sourceFrame == SplatFrame::RDF);
            AIVERSE_TEST_CHECK(r.sourceShDegree == degree);
            checkAgainstRefs(r.cloud, refs, degree, 1e-6f, 1e-5f, 1e-6f, 1e-6f, 1e-6f, 1e-6f);
        }
    }
    // SH truncation: degree 3 file, degree 1 requested.
    {
        const auto bytes = writePly(refs, 3, "binary_little_endian", false);
        SplatImportOptions o = keepAxes();
        o.maxShDegree = 1;
        const auto r = importSplats("scan.ply", bytes, o);
        AIVERSE_TEST_CHECK(r.ok && r.cloud.shDegree == 1 && r.sourceShDegree == 3);
        checkAgainstRefs(r.cloud, refs, 1, 1e-6f, 1e-5f, 1e-6f, 1e-6f, 1e-6f, 1e-6f);
    }
    // A mesh PLY is not a splat file.
    {
        std::vector<uint8_t> mesh;
        putText(mesh, "ply\nformat ascii 1.0\nelement vertex 3\nproperty float x\nproperty float y\nproperty float z\n"
                      "element face 1\nproperty list uchar int vertex_indices\nend_header\n0 0 0\n1 0 0\n0 1 0\n3 0 1 2\n");
        AIVERSE_TEST_CHECK(!isGaussianSplatPly(mesh));
        AIVERSE_TEST_CHECK(detectSplatFormat("mesh.ply", mesh) == SplatFormat::Unknown);
        const auto r = importSplats("mesh.ply", mesh);
        AIVERSE_TEST_CHECK(!r.ok && !r.error.empty());
    }
    // Truncated binary body fails cleanly.
    {
        auto bytes = writePly(refs, 1, "binary_little_endian", false);
        bytes.resize(bytes.size() - 7);
        const auto r = importSplats("scan.ply", bytes);
        AIVERSE_TEST_CHECK(!r.ok);
    }
    // Hostile count is refused before allocation.
    {
        std::vector<uint8_t> b;
        putText(b, "ply\nformat binary_little_endian 1.0\nelement vertex 4000000000\nproperty float x\nproperty float y\n"
                   "property float z\nproperty float f_dc_0\nproperty float f_dc_1\nproperty float f_dc_2\nproperty float opacity\n"
                   "property float scale_0\nproperty float scale_1\nproperty float scale_2\nproperty float rot_0\n"
                   "property float rot_1\nproperty float rot_2\nproperty float rot_3\nend_header\n");
        AIVERSE_TEST_CHECK(!importSplats("big.ply", b).ok);
    }
    // Invalid splats are dropped, order of the rest is kept.
    {
        auto bad = refs;
        bad[4].pos[1] = std::nanf("");
        bad[9].logScale[0] = -1000.0f;   // exp underflows to 0
        const auto r = importSplats("scan.ply", writePly(bad, 0, "binary_little_endian", false), keepAxes());
        AIVERSE_TEST_CHECK(r.ok && r.dropped == 2 && r.cloud.count == refs.size() - 2);
        AIVERSE_TEST_CHECK(near(r.cloud.position[4 * 3], refs[5].pos[0], 1e-6f));
    }
}

void testDotSplat() {
    const auto refs = makeRefs(31);
    const auto bytes = writeDotSplat(refs);
    AIVERSE_TEST_CHECK(detectSplatFormat("room.splat", bytes) == SplatFormat::DotSplat);
    const auto r = importSplats("room.splat", bytes, keepAxes());
    AIVERSE_TEST_CHECK(r.ok && r.cloud.count == refs.size());
    // 8-bit colour/opacity/rotation quantisation.
    checkAgainstRefs(r.cloud, refs, 0, 1e-6f, 1e-5f, 0.02f, 1.0f / 255.0f, 1.0f / (255.0f * kShC0), 0.0f);
    std::vector<uint8_t> odd(bytes.begin(), bytes.end() - 3);
    AIVERSE_TEST_CHECK(!importSplats("room.splat", odd).ok);
}

void testSpz() {
    const auto refs = makeRefs(40);
    for (int version : {2, 3, 4}) {
        // Degree 0 in legacy v2/v3 leaves the SH array empty: the sanitizer regression for
        // memcpy into a null data() pointer (UBSan nonnull-attribute).
        for (int degree : {0, 2, 3}) {
            const auto bytes = writeSpz(refs, degree, version);
            AIVERSE_TEST_CHECK(detectSplatFormat("scan.spz", bytes) == SplatFormat::Spz);
            const auto r = importSplats("scan.spz", bytes);
            if (!r.ok) std::fprintf(stderr, "spz v%d d%d: %s\n", version, degree, r.error.c_str());
            AIVERSE_TEST_CHECK(r.ok);
            AIVERSE_TEST_CHECK(r.sourceFrame == SplatFrame::RUB);
            AIVERSE_TEST_CHECK(r.cloud.antialiased == (version == 4));
            // Tolerances from the encodings: 1/4096 m positions, 1/16 log scale, 8-bit colour/alpha/SH.
            const float rotTol = version >= 3 ? 0.003f : 0.012f;
            checkAgainstRefs(r.cloud, refs, degree, 0.6f / 4096.0f, 0.033f, rotTol, 0.6f / 255.0f,
                             0.6f / (255.0f * 0.15f), 0.6f / 128.0f);
        }
    }
    auto broken = writeSpz(refs, 1, 4);
    broken.resize(broken.size() - 5);
    AIVERSE_TEST_CHECK(!importSplats("scan.spz", broken).ok);
    auto wrongVersion = writeSpz(refs, 1, 4);
    wrongVersion[4] = 9;
    AIVERSE_TEST_CHECK(!importSplats("scan.spz", wrongVersion).ok);
}

void testAxisConversion() {
    const auto refs = makeRefs(17);
    const auto bytes = writePly(refs, 3, "binary_little_endian", false);
    const auto src = importSplats("scan.ply", bytes, keepAxes());
    const auto eng = importSplats("scan.ply", bytes);
    AIVERSE_TEST_CHECK(src.ok && eng.ok);
    const std::array<float, 3> m = frameToEngineFlip(SplatFrame::RDF);
    for (uint32_t i = 0; i < src.cloud.count; ++i) {
        for (int k = 0; k < 3; ++k)
            AIVERSE_TEST_CHECK(near(eng.cloud.position[i * 3 + uint32_t(k)], m[size_t(k)] * src.cloud.position[i * 3 + uint32_t(k)], 1e-6f));
        // Covariance in engine space must be M * Sigma * M.
        const auto a = covariance(&src.cloud.rotation[i * 4], &src.cloud.scale[i * 3]);
        const auto b = covariance(&eng.cloud.rotation[i * 4], &eng.cloud.scale[i * 3]);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                AIVERSE_TEST_CHECK(near(b[size_t(r * 3 + c)], m[size_t(r)] * m[size_t(c)] * a[size_t(r * 3 + c)], 1e-5f));
        // Colour seen from direction d in the source equals colour from M d in engine space.
        for (const std::array<float, 3> d : {std::array<float, 3>{0.48f, -0.6f, 0.64f}, std::array<float, 3>{-0.8f, 0.0f, 0.6f},
                                             std::array<float, 3>{0.0f, 1.0f, 0.0f}}) {
            const auto ca = evalSplatSh(src.cloud, i, d);
            const auto cb = evalSplatSh(eng.cloud, i, {m[0] * d[0], m[1] * d[1], m[2] * d[2]});
            for (int ch = 0; ch < 3; ++ch) AIVERSE_TEST_CHECK(near(ca[size_t(ch)], cb[size_t(ch)], 1e-5f));
        }
    }
    // An odd reflection (Unity RUF -> RUB) still yields unit quaternions and the reflected covariance.
    SplatCloud c = src.cloud;
    const std::array<float, 3> f = frameToEngineFlip(SplatFrame::RUF);
    reflectAxes(c, f);
    for (uint32_t i = 0; i < c.count; ++i) {
        const float* q = &c.rotation[i * 4];
        AIVERSE_TEST_CHECK(near(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3], 1.0f, 1e-5f));
        const auto a = covariance(&src.cloud.rotation[i * 4], &src.cloud.scale[i * 3]);
        const auto b = covariance(q, &c.scale[i * 3]);
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 3; ++k) AIVERSE_TEST_CHECK(near(b[size_t(r * 3 + k)], f[size_t(r)] * f[size_t(k)] * a[size_t(r * 3 + k)], 1e-5f));
    }
    reflectAxes(c, f);   // involution
    for (size_t j = 0; j < c.shRest.size(); ++j) AIVERSE_TEST_CHECK(c.shRest[j] == src.cloud.shRest[j]);
    const auto bounds = splatBounds(eng.cloud);
    AIVERSE_TEST_CHECK(bounds.valid && bounds.lo[0] <= bounds.hi[0]);
}

} // namespace

// G4 .aspl: round trip through the writer and importSplats, compressed and stored, against the source
// cloud in chunk draw order; header validation; chunk spheres contain the decoded splats.
void testConversion() {
    SplatImportResult scan;
    scan.ok = true;
    auto& c = scan.cloud;
    c.resize(4, 1);
    c.position = {-1, 0, 2, 1, 3, 5, 2, -7, 5, 3, 6, 9};
    c.scale.assign(12, 0.5f);
    c.opacity = {1, 0.5f, 0.25f, 1};
    for (size_t i = 0; i < 4; ++i) {
        c.rotation[i*4+3] = 1;
        c.shRest[i*9] = float(i);
    }
    scan.chunks.resize(1);
    SplatConvertOptions edit;
    std::string error;
    AIVERSE_TEST_CHECK(prepareSplatConversion(scan, edit, error) && scan.chunks.size() == 1);
    edit.crop = {{1, -8, 0}, {3, 6, 9}, true};
    edit.minOpacity = 0.5f;
    edit.alignGround = true;
    edit.scale = 2;
    AIVERSE_TEST_CHECK(prepareSplatConversion(scan, edit, error));
    AIVERSE_TEST_CHECK(scan.chunks.empty() && scan.dropped == 2 && c.count == 2 && c.sizesConsistent());
    AIVERSE_TEST_CHECK(c.position == std::vector<float>({-2, 0, -4, 2, 6, 4}));
    AIVERSE_TEST_CHECK(c.scale[1] == 1 && c.shRest[0] == 1 && c.shRest[9] == 3 && c.opacity[0] == 0.5f);
    edit.scale = -1;
    AIVERSE_TEST_CHECK(!prepareSplatConversion(scan, edit, error));
    edit.scale = 1;
    edit.crop.hi[0] = 0;
    AIVERSE_TEST_CHECK(!prepareSplatConversion(scan, edit, error));
    edit.crop.hi[0] = 1;
    AIVERSE_TEST_CHECK(!prepareSplatConversion(scan, edit, error));
}

void testAspl() {
    const auto refs = makeRefs(1000);
    const auto ply = writePly(refs, 3, "binary_little_endian", false);
    const SplatImportResult src = importSplats("scan.ply", ply);
    AIVERSE_TEST_CHECK(src.ok);
    const SplatCloud& c = src.cloud;
    const SplatChunkOrder order = buildSplatChunkOrder(c);
    float shMax = 0;
    for (float v : c.shRest) shMax = std::max(shMax, std::fabs(v));
    for (bool compress : {true, false}) {
        std::vector<uint8_t> file;
        std::string error;
        SplatAsplWriteOptions wo;
        wo.compress = compress;
        AIVERSE_TEST_CHECK(writeSplatAspl(c, file, &error, wo));
        AIVERSE_TEST_CHECK(detectSplatFormat("anything.bin", file) == SplatFormat::Aspl);
        const SplatImportResult r = importSplats("scan.aspl", file);
        AIVERSE_TEST_CHECK(r.ok && r.format == SplatFormat::Aspl && r.cloud.count == c.count && r.cloud.shDegree == c.shDegree);
        AIVERSE_TEST_CHECK(r.chunks.size() == order.chunks.size());
        size_t bytesRead = 0, largest = 0, previews = 0;
        auto read = [&](uint64_t offset, void* dst, size_t size) {
            if (offset > file.size() || size > file.size() - offset) return false;
            std::memcpy(dst, file.data() + offset, size);
            bytesRead += size;
            largest = std::max(largest, size);
            return true;
        };
        auto preview = [&](SplatImportResult&& page) {
            ++previews;
            AIVERSE_TEST_CHECK(bytesRead < file.size() && page.ok && page.cloud.count == kSplatChunkSize);
            AIVERSE_TEST_CHECK(std::equal(page.cloud.position.begin(), page.cloud.position.end(), r.cloud.position.begin()));
        };
        auto streamed = streamSplatAspl(file.size(), read, {}, preview, 1);
        if (compress && splatAsplCanCompress()) {
            AIVERSE_TEST_CHECK(!streamed && previews == 0 && bytesRead == 64);
        } else {
            AIVERSE_TEST_CHECK(streamed && streamed->ok && previews == 1 && bytesRead == file.size());
            AIVERSE_TEST_CHECK(largest <= kSplatChunkSize * 45);
            const auto& a = streamed->cloud;
            AIVERSE_TEST_CHECK(a.position == r.cloud.position && a.scale == r.cloud.scale && a.rotation == r.cloud.rotation);
            AIVERSE_TEST_CHECK(a.opacity == r.cloud.opacity && a.shDc == r.cloud.shDc && a.shRest == r.cloud.shRest);
            AIVERSE_TEST_CHECK(streamed->chunks.size() == r.chunks.size());
            for (size_t j = 0; j < r.chunks.size(); ++j) {
                AIVERSE_TEST_CHECK(streamed->chunks[j].first == r.chunks[j].first);
                AIVERSE_TEST_CHECK(streamed->chunks[j].count == r.chunks[j].count);
                AIVERSE_TEST_CHECK(streamed->chunks[j].radius == r.chunks[j].radius);
            }
            SplatImportOptions reduced;
            reduced.maxShDegree = 0;
            const auto small = streamSplatAspl(file.size(), read, reduced, {}, 3);
            AIVERSE_TEST_CHECK(small && small->ok && small->cloud.shRest.empty() && small->cloud.position == a.position);
            const auto failed = streamSplatAspl(file.size(), [&](uint64_t offset, void* dst, size_t size) {
                return offset + size < file.size() && read(offset, dst, size);
            }, {}, {}, 1);
            AIVERSE_TEST_CHECK(failed && !failed->ok && !failed->error.empty());
            AIVERSE_TEST_CHECK(!streamSplatAspl(file.size() - 1, read)->ok);
            AIVERSE_TEST_CHECK(!streamSplatAspl(file.size(), read, {}, {}, 0)->ok);
        }
        if (compress && splatAsplCanCompress()) AIVERSE_TEST_CHECK(file.size() * 3 < ply.size());
        std::printf("splat aspl %s: %zu splats, PLY %zu bytes -> %zu bytes\n", compress ? "zstd" : "stored", size_t(c.count),
                    ply.size(), file.size());
        const SplatCloud& d = r.cloud;
        for (uint32_t k = 0; k < c.count; ++k) {
            const size_t i = order.order[k];
            for (int a = 0; a < 3; ++a) {
                AIVERSE_TEST_CHECK(near(d.position[size_t(k) * 3 + size_t(a)], c.position[i * 3 + size_t(a)], 1e-3f));
                const float sc = c.scale[i * 3 + size_t(a)];
                AIVERSE_TEST_CHECK(near(d.scale[size_t(k) * 3 + size_t(a)], sc, sc * 0.04f));
                AIVERSE_TEST_CHECK(near(d.shDc[size_t(k) * 3 + size_t(a)], c.shDc[i * 3 + size_t(a)], 1.0f / 8000.0f));
            }
            float dot = 0;
            for (int a = 0; a < 4; ++a) dot += d.rotation[size_t(k) * 4 + size_t(a)] * c.rotation[i * 4 + size_t(a)];
            AIVERSE_TEST_CHECK(std::fabs(dot) >= 0.9995f);
            AIVERSE_TEST_CHECK(near(d.opacity[k], c.opacity[i], 1.0f / 500.0f));
            const size_t rest = c.restPerSplat();
            for (size_t j = 0; j < rest; ++j)
                AIVERSE_TEST_CHECK(near(d.shRest[size_t(k) * rest + j], c.shRest[i * rest + j], shMax / 250.0f));
        }
        for (const SplatChunk& ch : r.chunks)
            for (uint32_t k = ch.first; k < ch.first + ch.count; ++k) {
                float d2 = 0;
                for (int a = 0; a < 3; ++a) { const float v = d.position[size_t(k) * 3 + size_t(a)] - ch.centre[a]; d2 += v * v; }
                const float sigma = std::max({d.scale[size_t(k) * 3], d.scale[size_t(k) * 3 + 1], d.scale[size_t(k) * 3 + 2]});
                AIVERSE_TEST_CHECK(std::sqrt(d2) + 3.0f * sigma <= ch.radius);
            }
        // Truncated, wrong version, hostile count: refused with a message.
        std::vector<uint8_t> cut(file.begin(), file.end() - 7);
        AIVERSE_TEST_CHECK(!importSplats("scan.aspl", cut).ok);
        std::vector<uint8_t> bad = file;
        bad[4] = 9;
        const auto badVersion = importSplats("scan.aspl", bad);
        AIVERSE_TEST_CHECK(!badVersion.ok && !badVersion.error.empty());
        bad = file;
        bad[8] = 0xff; bad[9] = 0xff; bad[10] = 0xff; bad[11] = 0x7f;
        AIVERSE_TEST_CHECK(!importSplats("scan.aspl", bad).ok);
    }
    // SH truncation keeps the chunk table (order unchanged).
    std::vector<uint8_t> file;
    AIVERSE_TEST_CHECK(writeSplatAspl(c, file));
    SplatImportOptions o;
    o.maxShDegree = 1;
    const auto r = importSplats("scan.aspl", file, o);
    AIVERSE_TEST_CHECK(r.ok && r.cloud.shDegree == 1 && r.chunks.size() == order.chunks.size());
}


// Generated glTF/GLB pair. Two interleaved records, normalized byte quaternion and opacity,
// integer scales, optional SH bands and an embedded buffer, also reused as a sidecar.
void testGltf() {
    using aiverse::Json;
    std::vector<uint8_t> data;
    for (int i = 0; i < 2; ++i) {
        putF(data, float(i+1)); putF(data, 0); putF(data, -2);
        data.insert(data.end(), {0,0,0,129, 1,2,3,0, uint8_t(100+i),0,0,0});
        for (int k = 0; k < 48; ++k) putF(data, float(k + i) * 0.015f);
    }
    const size_t stride = data.size()/2;
    AIVERSE_TEST_CHECK(stride == 216);
    Json root = Json::parse(R"({"asset":{"version":"2.0"},"extensionsUsed":["KHR_gaussian_splatting"],
        "buffers":[{"byteLength":432}],"bufferViews":[{"buffer":0,"byteLength":432,"byteStride":216}],
        "accessors":[],"meshes":[{"primitives":[{"mode":4},{"mode":0,"extensions":{"KHR_gaussian_splatting":{
        "kernel":"ellipse","colorSpace":"lin_rec709_display"}},"attributes":{}}]}],
        "nodes":[{"translation":[4,0,0],"children":[1]},{"mesh":0,"scale":[2,2,2],"rotation":[0,0,0.70710678,0.70710678]},
                 {"mesh":0,"matrix":[1,0,0,0,0,3,0,0,0,0,1,0,0,0,0,1]}],
        "scene":1,"scenes":[{"nodes":[]},{"nodes":[0,2]}]})");
    const auto number = [](size_t v) { return Json::number(int64_t(v)); };
    Json& primitive = root.member("meshes").at(0).member("primitives").at(1);
    auto field = [&](const std::string& name, const char* type, int component, bool norm, size_t off) {
        Json a = Json::object();
        a.set("count",number(2)); a.set("bufferView",number(0)); a.set("byteOffset",number(off));
        a.set("type",Json::string(type)); a.set("componentType",number(component)); a.set("normalized",Json::fromBool(norm));
        primitive.member("attributes").set(name, number(root["accessors"].size()));
        root.member("accessors").push(a);
    };
    field("POSITION","VEC3",5126,false,0);
    field("KHR_gaussian_splatting:ROTATION","VEC4",5120,true,12);
    field("KHR_gaussian_splatting:SCALE","VEC3",5121,false,16);
    field("KHR_gaussian_splatting:OPACITY","SCALAR",5121,true,20);
    for (int l = 0; l <= 3; ++l)
        for (int k = 0; k <= 2*l; ++k)
            field("KHR_gaussian_splatting:SH_DEGREE_" + std::to_string(l) + "_COEF_" + std::to_string(k),
                  "VEC3",5126,false,24 + size_t(l*l+k)*12);
    auto glb = [&](const Json& doc) {
        auto json = doc.dump(-1);
        while (json.size()%4) json += ' ';
        std::vector<uint8_t> bytes;
        putText(bytes,"glTF"); put32(bytes,2); put32(bytes,uint32_t(28 + data.size() + json.size()));
        put32(bytes,uint32_t(json.size())); put32(bytes,0x4e4f534a); putText(bytes,json);
        put32(bytes,uint32_t(data.size())); put32(bytes,0x004e4942);
        bytes.insert(bytes.end(),data.begin(),data.end());
        return bytes;
    };
    auto jsonBytes = [](const Json& doc) {
        const auto text = doc.dump(-1);
        return std::vector<uint8_t>(text.begin(), text.end());
    };
    const auto binary = glb(root);
    AIVERSE_TEST_CHECK(detectSplatFormat("model.glb",binary) == SplatFormat::Gltf);
    AIVERSE_TEST_CHECK(detectSplatFormat("model.gltf",jsonBytes(Json::parse(R"({"asset":{"version":"2.0"}})"))) == SplatFormat::Unknown);
    auto r = importSplats("scan.glb",binary);
    AIVERSE_TEST_CHECK(r.ok && r.cloud.sizesConsistent() && r.cloud.count == 4 && r.sourceShDegree == 3);
    const auto& c = r.cloud;
    AIVERSE_TEST_CHECK(std::abs(c.position[0]-4) < 1e-5f && std::abs(c.position[1]-2) < 1e-5f && c.position[2] == -4);
    AIVERSE_TEST_CHECK(std::abs(c.scale[1]-4) < 1e-5f && c.scale[7] == 6);
    AIVERSE_TEST_CHECK(std::abs(c.rotation[2]-0.7071068f) < 1e-5f && c.rotation[3] > 0);
    AIVERSE_TEST_CHECK(std::abs(c.opacity[1]-101.0f/255) < 1e-6f);
    AIVERSE_TEST_CHECK(std::abs(c.shRest[2*45+44]-47*0.015f) < 1e-5f);
    const auto a = evalSplatSh(c,0,{-0.8f,0.6f,0}), b = evalSplatSh(c,2,{0.6f,0.8f,0});
    for (int i=0; i<3; ++i) AIVERSE_TEST_CHECK(std::abs(a[i]-b[i]) < 3e-6f);
    std::vector<uint8_t> aspl;
    AIVERSE_TEST_CHECK(writeSplatAspl(c,aspl) && importSplats("roundtrip.aspl",aspl).cloud.count == 4);
    SplatImportOptions opts;
    opts.maxSplats = 3;
    AIVERSE_TEST_CHECK(!importSplats("limit.glb",binary,opts).ok);
    opts.maxSplats = 4;
    opts.maxShDegree = 1;
    auto bad = binary;
    bad.pop_back();
    AIVERSE_TEST_CHECK(!importSplats("bad.glb",bad).ok);
    auto reject = [&](Json d) {
        auto result = importSplats("bad.glb",glb(d));
        AIVERSE_TEST_CHECK(!result.ok && !result.error.empty() && result.cloud.count==0);
    };
    Json wrong = root;
    wrong.member("meshes").at(0).member("primitives").at(1).member("attributes").erase("KHR_gaussian_splatting:SH_DEGREE_1_COEF_1");
    reject(wrong);
    wrong = root; wrong.member("nodes").at(1).set("children",Json::parse("[0]")); reject(wrong);
    wrong = root; wrong.member("accessors").at(3).set("normalized",Json::fromBool(false)); reject(wrong);
    wrong = root; wrong.member("accessors").at(3).set("byteOffset",number(UINT32_MAX)); reject(wrong);
    wrong = root; wrong.member("accessors").at(1).set("count",number(1)); reject(wrong);
    wrong = root; wrong.set("scene",number(0)); reject(wrong);
    wrong = root; wrong.member("bufferViews").at(0).set("byteStride",number(1)); reject(wrong);
    wrong = root; wrong.member("meshes").at(0).member("primitives").at(1).set("mode",number(4)); reject(wrong);

    // Rotated axes with anisotropic node scale must preserve A*Sigma*A^T.
    data[14]=49; data[15]=117;
    auto stretch = importSplats("scan.glb",glb(root));
    AIVERSE_TEST_CHECK(stretch.ok);
    const auto cov = covariance(stretch.cloud.rotation.data()+8,stretch.cloud.scale.data()+6);
    const float len = std::sqrt(49.f*49.f+117.f*117.f);
    const float q[] = {0,0,49.f/len,117.f/len}, radii[] = {1,2,3}, factors[] = {1,3,1};
    const auto source = covariance(q,radii);
    for (size_t j=0; j<9; ++j)
        AIVERSE_TEST_CHECK(near(cov[j], source[j]*factors[j/3]*factors[j%3], 2e-5f));
    data[14]=0; data[15]=129;

    // Override the second vertex's alpha sparsely, draw in reverse order.
    data.insert(data.end(),{1,0,0,0, 204,0,0,0});
    root.member("buffers").at(0).set("byteLength", number(data.size()));
    root.member("bufferViews").push(Json::parse(R"({"buffer":0,"byteOffset":432,"byteLength":2})"));
    root.member("bufferViews").push(Json::parse(R"({"buffer":0,"byteOffset":436,"byteLength":1})"));
    root.member("accessors").at(3).set("sparse",Json::parse(R"({"count":1,"indices":{"componentType":5121,
                "bufferView":1},"values":{"bufferView":2}})"));
    primitive.set("indices", number(root["accessors"].size()));
    root.member("accessors").push(Json::parse(R"({"componentType":5121,"bufferView":1,"count":2,"type":"SCALAR"})"));
    auto uri = [&](std::string value) {
        root.member("buffers").at(0).set("uri", Json::string(std::move(value)));
        return importSplats("scan.gltf",jsonBytes(root),opts);
    };
    auto embedded = uri("data:application/octet-stream;base64," + aiverse::data::base64Encode(data.data(),data.size()));
    AIVERSE_TEST_CHECK(embedded.ok && embedded.cloud.shDegree == 1 && embedded.sourceShDegree == 3);
    AIVERSE_TEST_CHECK(embedded.cloud.position[6] == 2 && std::abs(embedded.cloud.opacity[0]-0.8f) < 1e-6f);
    int reads = 0;
    opts.readBuffer = [&](const std::string& file, std::string& out) {
        ++reads;
        out.assign(reinterpret_cast<const char*>(data.data()), data.size());
        return file == "room data.bin";
    };
    AIVERSE_TEST_CHECK(!uri("%2e%2e/outside.bin").ok && !uri("file:///outside.bin").ok && !uri("invalid%00.bin").ok && !reads);
    const auto external = uri("room%20data.bin");
    AIVERSE_TEST_CHECK(external.ok && reads==1 && external.cloud.shRest==embedded.cloud.shRest);
    data[432]=3;
    AIVERSE_TEST_CHECK(!uri("room%20data.bin").ok);
}


int main() {
    testGltf();
    testAspl();
    testConversion();
    testPly();
    testDotSplat();
    testSpz();
    testAxisConversion();
    std::printf("splat_import: ok\n");
    return 0;
}
