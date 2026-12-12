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
    std::printf("splat_project: ok\n");
    return 0;
}
