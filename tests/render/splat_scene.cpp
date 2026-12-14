// Splat scene placement (stage G5, docs/splats.md): the SplatScene component (archive round trip, schema
// registration), the map / Studio document components.SplatScene (read/write, refusals), the scan -> entity
// transform and the CPU preview used by MCP splat_preview.
#include "engine/render/splat/SplatPreview.h"
#include "engine/render/splat/SplatProxy.h"
#include "engine/render/splat/SplatLight.h"
#include "engine/render/splat/SplatSceneDocument.h"
#include "../TestCheck.h"

#include <cmath>
#include <cstdio>

using namespace aiverse;
using namespace aiverse::render;
using namespace aiverse::render::splat;

namespace {

void testArchive() {
    SplatScene s;
    s.path = "scans/room.aspl";
    s.offsetMm[0] = 1500; s.offsetMm[1] = -250; s.offsetMm[2] = 3;
    s.rotationMilliDeg[0] = 90000; s.rotationMilliDeg[1] = -12500; s.rotationMilliDeg[2] = 1;
    s.scalePermille = 2500; s.lodBiasPermille = 0; s.visible = false;
    std::string bytes;
    { Archive w(&bytes); io(w, s); AIVERSE_TEST_CHECK(w.ok()); }
    SplatScene back;
    { Archive r(bytes); io(r, back); AIVERSE_TEST_CHECK(r.ok()); }
    AIVERSE_TEST_CHECK(back == s);
    PersistentEcsRegistry reg;
    World world;
    registerSplatComponents(reg, world);
    bool found = false;
    for (const auto& schema : reg.schemas()) found |= schema.id == kSplatSceneSchema;
    AIVERSE_TEST_CHECK(found);
}

void testDocument() {
    const auto doc = Json::parse(R"({"path": "scans/yard.spz", "offset": [1.5, -0.25, 0.003], "rotation": [90, -12.5, 0],
        "scale": 2.5, "lodBias": 0, "visible": false})");
    const SplatScene s = readSplatSceneDocument(doc);
    AIVERSE_TEST_CHECK(s.path == "scans/yard.spz" && s.offsetMm[0] == 1500 && s.offsetMm[1] == -250 && s.offsetMm[2] == 3);
    AIVERSE_TEST_CHECK(s.rotationMilliDeg[0] == 90000 && s.rotationMilliDeg[1] == -12500 && s.scalePermille == 2500);
    AIVERSE_TEST_CHECK(s.lodBiasPermille == 0 && !s.visible);
    AIVERSE_TEST_CHECK(readSplatSceneDocument(writeSplatSceneDocument(s)) == s);
    const SplatScene d = readSplatSceneDocument(Json::parse(R"({"path": "a.ply"})"));
    AIVERSE_TEST_CHECK(d.scalePermille == 1000 && d.lodBiasPermille == 1000 && d.visible && d.offsetMm[0] == 0);
    int rejected = 0;
    for (const char* bad : {R"({"path": "../secret.ply"})", R"({"path": "/abs.ply"})", R"({"path": 3})", R"({})",
                            R"({"path": "c:x.ply"})", R"({"path": "a.ply", "scale": 0})", R"({"path": "a.ply", "offset": [1, 2]})",
                            R"({"path": "a.ply", "visible": 1})", R"({"path": "a.ply", "lodBias": -1})", R"([1])"}) {
        try { (void)readSplatSceneDocument(Json::parse(bad)); } catch (const std::exception&) { ++rejected; }
    }
    AIVERSE_TEST_CHECK(rejected == 10);
}

void testLocalTransform() {
    SplatScene s;
    s.offsetMm[0] = 2000; s.rotationMilliDeg[0] = 90000; s.scalePermille = 2000;
    const float3 p = splatSceneLocal(s).transformPoint({1.0f, 0.0f, 0.0f});
    // scale 2 -> (2,0,0), yaw +90 about Y -> (0,0,-2), then +2 on x.
    AIVERSE_TEST_CHECK(std::fabs(p.x - 2.0f) < 1e-4f && std::fabs(p.y) < 1e-4f && std::fabs(p.z + 2.0f) < 1e-4f);
}

void testPreview() {
    SplatCloud c;
    c.resize(64, 0);
    for (uint32_t i = 0; i < 64; ++i) {
        c.position[i * 3 + 0] = float(i % 8) * 0.25f - 1.0f;
        c.position[i * 3 + 1] = float(i / 8) * 0.25f - 1.0f;
        c.position[i * 3 + 2] = 0.0f;
        for (int k = 0; k < 3; ++k) c.scale[i * 3 + size_t(k)] = 0.12f;
        c.rotation[i * 4 + 3] = 1.0f;
        c.opacity[i] = 0.9f;
        c.shDc[i * 3 + 0] = 1.5f; c.shDc[i * 3 + 1] = -1.5f; c.shDc[i * 3 + 2] = -1.5f;   // red
    }
    SplatPreviewView v;
    v.width = 96; v.height = 64; v.yawDeg = 0.0f; v.pitchDeg = 0.0f;
    const auto img = renderSplatPreviewCpu(c, v);
    AIVERSE_TEST_CHECK(img.rgba.size() == size_t(96 * 64 * 4) && img.visible == 64);
    const uint8_t* centre = &img.rgba[(size_t(32) * 96 + 48) * 4];
    AIVERSE_TEST_CHECK(centre[0] > 180 && centre[1] < 90 && centre[2] < 90 && centre[3] == 255);
    const uint8_t* corner = &img.rgba[0];   // background where nothing is drawn
    AIVERSE_TEST_CHECK(corner[0] == 0x18 && corner[1] == 0x1c && corner[2] == 0x20);
    std::printf("preview centre %d %d %d, visible %u\n", centre[0], centre[1], centre[2], img.visible);
}

void testProxy() {
    SplatCloud c;
    c.resize(6, 0);
    auto put = [&c](uint32_t i, float x, float y, float z, float sx, float sy, float sz, float qx, float qw, float a) {
        c.position[i * 3] = x; c.position[i * 3 + 1] = y; c.position[i * 3 + 2] = z;
        c.scale[i * 3] = sx; c.scale[i * 3 + 1] = sy; c.scale[i * 3 + 2] = sz;
        c.rotation[i * 4] = qx; c.rotation[i * 4 + 3] = qw;
        c.opacity[i] = a;
    };
    const float h = 0.70710678f;
    put(0, 0.1f, 1.0f, 0.1f, 1.0f, 0.1f, 1.0f, 0.0f, 1.0f, 0.9f);   // cell (0,0): top 1.1
    put(1, 0.2f, 2.0f, 0.2f, 1.0f, 0.1f, 1.0f, 0.0f, 1.0f, 0.9f);   // same cell: top 2.1
    put(2, 0.2f, 3.0f, 0.3f, 1.0f, 0.1f, 1.0f, 0.0f, 1.0f, 0.2f);   // too transparent: ignored
    put(3, 1.1f, 1.0f, 0.1f, 0.1f, 0.1f, 0.5f, h, h, 0.9f);         // cell (2,0), rotated 90 deg about X: sigma_y = 0.5
    put(4, 1.2f, 1.0f, 0.2f, 0.1f, 0.1f, 0.5f, h, h, 0.9f);
    put(5, 0.1f, 0.5f, 1.1f, 0.1f, 0.1f, 0.1f, 0.0f, 1.0f, 0.9f);   // lonely floater at cell (0,2)
    SplatProxyParams p;
    p.cellSize = 0.5f;
    SplatProxyGrid g;
    AIVERSE_TEST_CHECK(buildSplatProxy(c, p, g));
    float y = 0;
    AIVERSE_TEST_CHECK(g.heightAt(0.05f, 0.05f, y) && std::fabs(y - 2.1f) < 0.0011f);
    AIVERSE_TEST_CHECK(g.heightAt(1.15f, 0.15f, y) && std::fabs(y - 1.5f) < 0.0011f);
    AIVERSE_TEST_CHECK(!g.heightAt(0.1f, 1.1f, y));    // floater dropped (1 splat < minSplats 2)
    AIVERSE_TEST_CHECK(!g.heightAt(0.6f, 0.1f, y));    // empty cell between
    AIVERSE_TEST_CHECK(!g.heightAt(-5.0f, 0.1f, y));   // outside
    AIVERSE_TEST_CHECK(g.filledCells() == 2);
    const SplatProxyMesh m = splatProxyMesh(g);
    AIVERSE_TEST_CHECK(m.indices.size() == 2u * 5u * 6u && m.positions.size() == 2u * 5u * 4u * 3u);
    std::printf("proxy grid %ux%u, filled %u, mesh %zu triangles\n", g.nx, g.nz, g.filledCells(), m.indices.size() / 3);
}

void testLight() {
    // One small red splat on +x: light comes from +x only.
    SplatCloud one;
    one.resize(1, 0);
    one.position[0] = 2.0f; one.scale[0] = one.scale[1] = one.scale[2] = 0.1f; one.rotation[3] = 1.0f; one.opacity[0] = 1.0f;
    one.shDc[0] = (1.0f - 0.5f) / kShC0; one.shDc[1] = one.shDc[2] = -0.5f / kShC0;   // base colour (1, 0, 0)
    const float o[3] = {0, 0, 0};
    const auto c1 = splatLightProbeCpu(one, o);
    const float w = kSplatLightPi * 0.01f / 4.0f;   // pi r^2 / s^2
    AIVERSE_TEST_CHECK(std::fabs(c1[0] - w / 4.0f) < 1e-6f && std::fabs(c1[3] - w / 2.0f) < 1e-6f);
    AIVERSE_TEST_CHECK(c1[1] == 0.0f && c1[6] == 0.0f && c1[9] == 0.0f);
    const float px[3] = {1, 0, 0}, nx[3] = {-1, 0, 0};
    AIVERSE_TEST_CHECK(splatLightIrradiance(c1, px)[0] > splatLightIrradiance(c1, nx)[0]);
    // A closed shell of grey splats around the probe: uniform radiance g -> irradiance pi g in every direction.
    SplatCloud shell;
    const uint32_t n = 4000;
    shell.resize(n, 0);
    for (uint32_t i = 0; i < n; ++i) {   // Fibonacci sphere, radius 3
        const float y = 1.0f - 2.0f * (float(i) + 0.5f) / float(n), r = std::sqrt(1.0f - y * y), t = 2.39996323f * float(i);
        shell.position[i * 3] = 3.0f * r * std::cos(t); shell.position[i * 3 + 1] = 3.0f * y; shell.position[i * 3 + 2] = 3.0f * r * std::sin(t);
        for (int k = 0; k < 3; ++k) { shell.scale[i * 3 + size_t(k)] = 0.2f; shell.shDc[i * 3 + size_t(k)] = 0.0f; }   // colour 0.5
        shell.rotation[i * 4 + 3] = 1.0f; shell.opacity[i] = 1.0f;
    }
    float weight = 0;
    const auto cs = splatLightProbeCpu(shell, o, &weight);
    const float g = 0.25f;   // 0.5 squared (gamma 2)
    AIVERSE_TEST_CHECK(weight > 4.0f * kSplatLightPi);   // overlapping splats: normalised to the sphere
    for (const float* nn : {px, nx}) {
        const auto e = splatLightIrradiance(cs, nn);
        AIVERSE_TEST_CHECK(std::fabs(e[0] - kSplatLightPi * g) < 0.01f && std::fabs(e[1] - e[0]) < 1e-6f);
    }
    std::printf("light: one splat a=%.6f b=%.6f; shell E=%.4f (pi g = %.4f), weight %.1f sr\n", double(c1[0]), double(c1[3]),
                double(splatLightIrradiance(cs, px)[0]), double(kSplatLightPi * g), double(weight));
}

} // namespace

int main() {
    testArchive();
    testDocument();
    testLocalTransform();
    testPreview();
    testProxy();
    testLight();
    std::printf("splat_scene: ok\n");
    return 0;
}
