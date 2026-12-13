// Parity of the shared core kernels with the engine copies they replaced (refactor 4.1 items 2 and 4).
// Each "old" function below is the body that lived in the caller before the move; the shared kernel must give the
// same bits for every input.
#include "engine/core/CurveKernels.h"
#include "engine/core/Fixed.h"
#include "engine/core/HashPrimitives.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

using namespace aiverse;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

namespace old {
// game/Lanes.cpp axis lambda (Fixed, / 2).
Fixed lanes(Fixed a, Fixed b, Fixed c, Fixed d, Fixed t) {
    Fixed t2 = t * t, t3 = t2 * t;
    return (b * 2 + (c - a) * t + (a * 2 - b * 5 + c * 4 - d) * t2 + (b * 3 - a - c * 3 + d) * t3) / 2;
}
// game/Environment.cpp (Fixed, half *).
Fixed environment(Fixed a, Fixed b, Fixed c, Fixed dd, Fixed t) {
    const Fixed half = Fixed::fromRatio(1, 2);
    Fixed t2 = t * t, t3 = t2 * t;
    return half * (b * 2 + (c - a) * t + (a * 2 - b * 5 + c * 4 - dd) * t2 + (b * 3 - a - c * 3 + dd) * t3);
}
// view/game/GameWater.cpp (float).
float water(float p0, float p1, float p2, float p3, float t) {
    const float t2 = t * t, t3 = t2 * t;
    return 0.5f * (2 * p1 + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2 + (-p0 + 3 * p1 - 3 * p2 + p3) * t3);
}
// view/game/GameTerrainDetail.cpp / GamePlanetDetail.cpp (float Horner).
float horner(float a, float b, float c, float d, float t) {
    return b + 0.5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
}
// FNV-1a 64 as copied in pack/meta/strata.
uint64_t fnv64(const void* p, size_t n) {
    uint64_t h = 14695981039346656037ull;
    auto* b = static_cast<const unsigned char*>(p);
    for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}
uint32_t fnv32(const void* p, size_t n) {
    uint32_t h = 2166136261u;
    auto* b = static_cast<const unsigned char*>(p);
    for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 16777619u; }
    return h;
}
// physis/Physis.h mix64 (full SplitMix64 step on the input).
uint64_t splitmix(uint64_t x) {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}
// terraweave detail::mix64 (finalizer only).
uint64_t finalize(uint64_t x) {
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}
} // namespace old

static uint64_t rng = 0x1234567ull;
static uint64_t next() { return splitMix64Next(rng); }

int main() {
    CHECK(old::fnv64("", 0) == kFnv64Offset);
    for (int i = 0; i < 20000; ++i) {
        // Fixed inputs in a map-sized range (|x| < 2^20), t in [0, 1).
        auto fx = [] { Fixed f; f.raw = int64_t(next() % (int64_t(1) << 37)) - (int64_t(1) << 36); return f; };
        Fixed a = fx(), b = fx(), c = fx(), d = fx();
        Fixed t = Fixed::fromInt(int(next() % 97)) / 97;
        Fixed t2 = t * t, t3 = t2 * t;
        CHECK(old::lanes(a, b, c, d, t).raw == (curveCatmullRomPoly2(a, b, c, d, t, t2, t3) / 2).raw);
        CHECK(old::environment(a, b, c, d, t).raw == (Fixed::fromRatio(1, 2) * curveCatmullRomPoly2(a, b, c, d, t, t2, t3)).raw);

        auto fl = [] { return float(int64_t(next() % 2000001) - 1000000) / 997.0f; };
        float fa = fl(), fb = fl(), fc = fl(), fd = fl(), ft = float(next() % 1001) / 1000.0f;
        float ft2 = ft * ft, ft3 = ft2 * ft;
        float w0 = old::water(fa, fb, fc, fd, ft), w1 = 0.5f * curveCatmullRomPoly2(fa, fb, fc, fd, ft, ft2, ft3);
        float h0 = old::horner(fa, fb, fc, fd, ft), h1 = curveCatmullRomHorner(fa, fb, fc, fd, ft, 0.5f);
        CHECK(std::memcmp(&w0, &w1, 4) == 0);
        CHECK(std::memcmp(&h0, &h1, 4) == 0);

        unsigned char buf[37];
        for (auto& x : buf) x = (unsigned char)next();
        const size_t n = size_t(next() % sizeof(buf));
        CHECK(old::fnv64(buf, n) == fnv1a64(buf, n));
        CHECK(old::fnv32(buf, n) == fnv1a32(buf, n));
        const uint64_t v = next();
        CHECK(old::splitmix(v) == splitMix64(v));
        CHECK(old::finalize(v) == splitMix64Finalize(v));
        uint64_t le[1] = {v};
        CHECK(fnv1a64Le(kFnv64Offset, v) == old::fnv64(le, 8)); // little-endian host
    }
    std::string s = "AIVERSE";
    CHECK(fnv1a64(std::string_view(s)) == old::fnv64(s.data(), s.size()));
    if (failures) { std::printf("core_kernels: %d failures\n", failures); return 1; }
    std::printf("core_kernels: ok\n");
    return 0;
}
