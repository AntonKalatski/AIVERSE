// CPU reference of the splat projection (stage G2) against closed-form cases: an isotropic
// splat in front of the camera, depth ordering, culling and SH degree 0 colour.
#include "engine/render/splat/SplatProject.h"
#include "engine/render/Math3D.h"
#include "../TestCheck.h"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace aiverse::render;
using namespace aiverse::render::splat;

namespace {

bool near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }

SplatCloud cloudOf(std::initializer_list<std::array<float, 3>> positions, float sigma, float opacity) {
    SplatCloud c;
    c.resize(uint32_t(positions.size()), 0);
    uint32_t i = 0;
    for (const auto& p : positions) {
        for (int k = 0; k < 3; ++k) {
            c.position[size_t(i) * 3 + size_t(k)] = p[size_t(k)];
            c.scale[size_t(i) * 3 + size_t(k)] = sigma;
        }
        c.rotation[size_t(i) * 4 + 3] = 1.0f;
        c.opacity[i] = opacity;
        c.shDc[size_t(i) * 3 + 0] = 1.0f; c.shDc[size_t(i) * 3 + 1] = 0.0f; c.shDc[size_t(i) * 3 + 2] = -1.0f;
        ++i;
    }
    return c;
}

SplatCpuProjection run(const SplatCloud& c, const mat4& view, const float cam[3]) {
    const SplatViewParams p = makeSplatViewParams(view.m, cam, 800.0f, 800.0f, 1600.0f, 900.0f, 0.2f, c);
    SplatCpuProjection out;
    const auto rec = packSplatRecords(c);
    const auto sh = packSplatSh(c);
    projectAndSortSplatsCpu(rec, sh, p, out);
    return out;
}

} // namespace

int main() {
    const mat4 view = mat4::identity();   // camera at the origin looking down -Z
    const float cam[3] = {0, 0, 0};
    // Isotropic splat 4 m ahead at the centre of the screen.
    {
        const float sigma = 0.05f, d = 4.0f, f = 800.0f;
        const auto out = run(cloudOf({{0.0f, 0.0f, -d}}, sigma, 0.8f), view, cam);
        AIVERSE_TEST_CHECK(out.visible == 1);
        const SplatProjected& s = out.projected[0];
        const float var = sigma * sigma * f * f / (d * d) + kSplatDilation;
        AIVERSE_TEST_CHECK(near(s.a[0], 800.0f, 1e-3f) && near(s.a[1], 450.0f, 1e-3f));
        AIVERSE_TEST_CHECK(near(s.a[2], 1.0f / var, 1e-6f) && near(s.a[3], 0.0f, 1e-7f) && near(s.b[0], 1.0f / var, 1e-6f));
        AIVERSE_TEST_CHECK(near(s.b[1], d, 1e-5f));
        AIVERSE_TEST_CHECK(s.b[2] == std::ceil(3.0f * std::sqrt(var)));
        uint32_t rgba; std::memcpy(&rgba, &s.b[3], 4);
        const auto byte = [](float v) { return uint32_t(std::floor(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f)); };
        AIVERSE_TEST_CHECK((rgba & 255u) == byte(0.5f + kShC0));
        AIVERSE_TEST_CHECK(((rgba >> 8) & 255u) == byte(0.5f));
        AIVERSE_TEST_CHECK(((rgba >> 16) & 255u) == byte(0.5f - kShC0));
        AIVERSE_TEST_CHECK((rgba >> 24) == byte(0.8f));
    }
    // An off-axis splat lands where the pinhole model says.
    {
        const auto out = run(cloudOf({{1.0f, -0.5f, -5.0f}}, 0.02f, 1.0f), view, cam);
        AIVERSE_TEST_CHECK(out.visible == 1);
        AIVERSE_TEST_CHECK(near(out.projected[0].a[0], 800.0f + 800.0f * 1.0f / 5.0f, 1e-3f));
        AIVERSE_TEST_CHECK(near(out.projected[0].a[1], 450.0f - 800.0f * 0.5f / 5.0f, 1e-3f));
    }
    // Back-to-front order: far splat first; behind-camera, off-screen and transparent splats last.
    {
        auto c = cloudOf({{0, 0, -2}, {0, 0, -9}, {0, 0, 3}, {500, 0, -2}, {0.1f, 0, -6}, {0, 0.1f, -5}}, 0.05f, 0.9f);
        c.opacity[4] = 0.001f;
        const auto out = run(c, view, cam);
        AIVERSE_TEST_CHECK(out.visible == 3);
        AIVERSE_TEST_CHECK(out.order[0].index == 1 && out.order[1].index == 5 && out.order[2].index == 0);
        for (int k = 3; k < 6; ++k) AIVERSE_TEST_CHECK(out.order[size_t(k)].key == kSplatCulledKey);
        AIVERSE_TEST_CHECK(out.order[3].index == 2 && out.order[4].index == 3 && out.order[5].index == 4);   // stable
        AIVERSE_TEST_CHECK(out.projected[2].b[2] == 0.0f);
    }
    // Rotation invariance of an isotropic splat and an anisotropic one seen end-on vs side-on.
    {
        auto c = cloudOf({{0, 0, -4}, {0, 0, -4}}, 0.05f, 1.0f);
        c.scale[3] = 0.4f;   // second splat long along x
        const auto out = run(c, view, cam);
        AIVERSE_TEST_CHECK(out.projected[1].a[2] < out.projected[0].a[2]);   // wider in x -> smaller conic a
        AIVERSE_TEST_CHECK(near(out.projected[1].b[0], out.projected[0].b[0], 1e-6f));
        const float q = std::sqrt(0.5f);
        c.rotation[4] = 0; c.rotation[5] = q; c.rotation[6] = 0; c.rotation[7] = q;   // 90 deg about y: long axis along z
        const auto end = run(c, view, cam);
        AIVERSE_TEST_CHECK(near(end.projected[1].a[2], end.projected[0].a[2], 1e-3f * end.projected[0].a[2]));
    }
    // G4 chunks: the order is a permutation, chunk spheres contain their splats' 3-sigma extent, chunk
    // culling never removes a splat the per-splat test keeps, and LOD keeps an importance prefix.
    {
        const uint32_t n = 5000;
        SplatCloud c;
        c.resize(n, 1);
        uint64_t s = 12345;
        auto rnd = [&s] { s = s * 6364136223846793005ull + 1442695040888963407ull; return float(uint32_t(s >> 40)) / float(1u << 24); };
        for (uint32_t i = 0; i < n; ++i) {
            for (int k = 0; k < 3; ++k) {
                c.position[size_t(i) * 3 + size_t(k)] = (rnd() - 0.5f) * 60.0f;
                c.scale[size_t(i) * 3 + size_t(k)] = 0.01f + 0.2f * rnd();
                c.shDc[size_t(i) * 3 + size_t(k)] = rnd() - 0.5f;
            }
            c.rotation[size_t(i) * 4 + 3] = 1.0f;
            c.opacity[i] = 0.05f + 0.95f * rnd();
        }
        const SplatChunkOrder o = buildSplatChunkOrder(c);
        AIVERSE_TEST_CHECK(o.chunks.size() == (n + kSplatChunkSize - 1) / kSplatChunkSize);
        std::vector<uint8_t> seen(n, 0);
        for (uint32_t k : o.order) { AIVERSE_TEST_CHECK(k < n && !seen[k]); seen[k] = 1; }
        for (const SplatChunk& ch : o.chunks)
            for (uint32_t r = ch.first; r < ch.first + ch.count; ++r) {
                const size_t i = o.order[r];
                float d2 = 0;
                for (int a = 0; a < 3; ++a) { const float d = c.position[i * 3 + size_t(a)] - ch.centre[a]; d2 += d * d; }
                AIVERSE_TEST_CHECK(std::sqrt(d2) + 3.0f * c.scale[i * 3] <= ch.radius);
                if (r > ch.first) AIVERSE_TEST_CHECK(splatImportance(c, o.order[r - 1]) >= splatImportance(c, uint32_t(i)));
            }
        const auto rec = packSplatRecordsChunked(c, o);
        const auto sh = packSplatShChunked(c, o);
        const auto plainRec = packSplatRecords(c);
        const auto plainSh = packSplatSh(c);
        const mat4 eyeView = mat4::lookAt({5.0f, 2.0f, 40.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f});
        const float eye[3] = {5.0f, 2.0f, 40.0f};
        SplatViewParams p = makeSplatViewParams(eyeView.m, eye, 600.0f, 600.0f, 1200.0f, 700.0f, 0.2f, c);
        SplatCpuProjection plain, culled, lod;
        projectAndSortSplatsCpu(plainRec, plainSh, p, plain);
        SplatViewParams pc = p; setSplatChunked(pc, 0.0f);
        projectAndSortSplatsCpu(rec, sh, pc, culled);
        SplatViewParams pl = p; setSplatChunked(pl, 0.002f);
        projectAndSortSplatsCpu(rec, sh, pl, lod);
        std::vector<uint32_t> keyAt(n);
        for (const auto& k : culled.order) keyAt[k.index] = k.key;
        uint32_t chunkCulled = 0;
        for (const auto& k : plain.order) {
            uint32_t r = 0;
            while (o.order[r] != k.index) ++r;
            if (k.key != kSplatCulledKey) AIVERSE_TEST_CHECK(keyAt[r] == k.key);   // chunk culling is conservative
        }
        for (const SplatChunk& ch : o.chunks) {
            bool any = false;
            for (uint32_t r = ch.first; r < ch.first + ch.count; ++r) any |= keyAt[r] != kSplatCulledKey;
            chunkCulled += !any;
        }
        AIVERSE_TEST_CHECK(culled.visible == plain.visible);
        AIVERSE_TEST_CHECK(chunkCulled > 0);
        AIVERSE_TEST_CHECK(lod.visible < culled.visible && lod.visible > culled.visible / 20);
        std::printf("splat_project chunks: visible %u, culled-by-chunk %u of %zu chunks, LOD 0.002 keeps %u\n", plain.visible,
                    chunkCulled, o.chunks.size(), lod.visible);
    }
    // A chunk with fewer splats than kSplatLodMinCount (the last chunk of a small cloud) keeps all of them under LOD;
    // the LOD count must not be clamped with min > max (undefined, asserts in debug standard libraries).
    {
        const uint32_t n = 10;
        SplatCloud c;
        c.resize(n, 1);
        for (uint32_t i = 0; i < n; ++i) {
            c.position[size_t(i) * 3] = 0.1f * float(i);
            for (int k = 0; k < 3; ++k) c.scale[size_t(i) * 3 + size_t(k)] = 0.05f;
            c.rotation[size_t(i) * 4 + 3] = 1.0f;
            c.opacity[i] = 0.9f;
        }
        const SplatChunkOrder o = buildSplatChunkOrder(c);
        AIVERSE_TEST_CHECK(o.chunks.size() == 1 && o.chunks[0].count == n);
        const mat4 eyeView = mat4::lookAt({0.5f, 0.0f, 30.0f}, {0.5f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f});
        const float eye[3] = {0.5f, 0.0f, 30.0f};
        SplatViewParams p = makeSplatViewParams(eyeView.m, eye, 600.0f, 600.0f, 1200.0f, 700.0f, 0.2f, c);
        SplatViewParams pl = p; setSplatChunked(pl, 0.002f);
        SplatCpuProjection lod;
        projectAndSortSplatsCpu(packSplatRecordsChunked(c, o), packSplatShChunked(c, o), pl, lod);
        AIVERSE_TEST_CHECK(lod.visible == n);
    }
    std::printf("splat_project: ok\n");
    return 0;
}
