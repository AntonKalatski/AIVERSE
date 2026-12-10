// Local reflection probes on a real backend (engine/render/Renderer3DProbes.cpp).
//   aiverse_reflection_probes_gpu OUTPUT_PREFIX
// A closed room (red unlit ceiling, grey walls) with a mirror-like metal floor model; the camera
// looks down at the floor, no post-processing (no SSR). With the probe the floor must reflect the
// red ceiling (box-projected probe); with the probes removed the same pixel shows the global
// hemisphere (sky colour set to blue). Writes OUTPUT_PREFIX-probe.ppm and -off.ppm.
// Backend: the platform default (GL / GLES); AIVERSE_GFX=vulkan selects Vulkan where available.
#include "engine/render/Renderer3D.h"
#include "engine/render/Model.h"
#include "engine/render/CameraRig.h"
#include "engine/platform/Platform.h"
#include "tests/AlwaysCheck.h"
#include <cstdio>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace aiverse;
using namespace aiverse::render;

namespace {
std::unique_ptr<Model> floorModel() {
    auto m = std::make_unique<Model>();
    m->path = "reflection-probe-floor";
    m->batching.autoLod = false;
    Material mat;
    mat.name = "polished-metal";
    mat.baseColor = {0.95f, 0.95f, 0.95f, 1};
    mat.metallic = 1; mat.roughness = 0.05f;
    mat.castShadow = false;
    m->materials.push_back(mat);
    MeshDef mesh;
    mesh.name = "floor";
    const float s = 4.9f;
    for (const auto& p : {float3{-s, 0, -s}, float3{s, 0, -s}, float3{-s, 0, s}, float3{s, 0, s}}) {
        ModelVertex v; v.pos = p; v.nrm = {0, 1, 0}; v.uv = {p.x / s * 0.5f + 0.5f, p.z / s * 0.5f + 0.5f};
        m->vertices.push_back(v);
    }
    m->indices = {0, 2, 1, 1, 2, 3};
    Primitive prim;
    prim.material = 0; prim.firstIndex = 0; prim.indexCount = 6; prim.firstVertex = 0; prim.vertexCount = 4;
    prim.boundsMin = {-s, 0, -s}; prim.boundsMax = {s, 0.01f, s};
    mesh.primitives.push_back(prim);
    mesh.boundsMin = prim.boundsMin; mesh.boundsMax = prim.boundsMax;
    m->meshes.push_back(std::move(mesh));
    Node node; node.mesh = 0; node.name = "floor";
    m->nodes.push_back(std::move(node));
    m->finalize();
    return m;
}
} // namespace

int aiverseMain(int argc, char** argv) {
    if (argc != 2) { std::fprintf(stderr, "usage: reflection_probes_gpu OUTPUT_PREFIX\n"); return 2; }
    const std::string prefix = argv[1];
    constexpr int W = 640, H = 360;
    Renderer3D renderer; Mesh ceiling, wall; gfx::Device* device = nullptr;
    std::unique_ptr<Model> floor;
    ReflectionProbe probe; probe.id = "room"; probe.boxMin = {-5, 0, -5}; probe.boxMax = {5, 4, 5};
    probe.position = {0, 2, 0}; probe.resolution = 64; probe.blendDistance = 0.25f;
    int frame = 0; bool failed = false, finished = false;
    std::string backend = "?";
    float3 withProbe{};
    platform::AppConfig cfg; cfg.title = "Reflection probes"; cfg.width = W; cfg.height = H; cfg.highDpi = false;
    platform::AppCallbacks cb;
    cb.init = [&](gfx::Device& d) {
        device = &d;
        backend = d.info().name;
        if (!renderer.init(d)) { failed = true; return; }
        renderer.setMaterialQuality(MaterialQuality::High);
        renderer.lighting.fogDensity = 0;
        renderer.lighting.sunIntensity = 0.2f;
        renderer.lighting.skyColor = {0.1f, 0.25f, 0.95f};      // global hemisphere: blue above
        renderer.lighting.groundColor = {0.1f, 0.25f, 0.95f};
        ceiling = MeshBuilder().box({0, 4.1f, 0}, {10.4f, 0.2f, 10.4f}).upload(d);
        wall = MeshBuilder().box({0, 2, 0}, {10.4f, 4.2f, 0.2f}).upload(d);
        floor = floorModel();
        if (!uploadModel(d, *floor)) { failed = true; return; }
        renderer.setReflectionProbes({probe});
        if (!renderer.reflectionProbeStats().error.empty()) { std::printf("probe rejected: %s\n", renderer.reflectionProbeStats().error.c_str()); failed = true; }
    };
    cb.frame = [&](gfx::Device& d, double) {
        if (failed || finished || frame > 40) { platform::requestQuit(); return; }
        if (frame == 20) renderer.setReflectionProbes({});
        Camera cam; cam.setPose({0, 1.7f, 3.0f}, cameraLookRotation({0, 1.7f, 3.0f}, {0, 0, -0.5f}));
        cam.zNear = 0.05f; cam.zFar = 100; cam.fovY = 1.0f;
        renderer.beginScene(cam, W, H);
        renderer.drawMesh(ceiling, {}, {0.9f, 0.08f, 0.05f, 1}, kDrawUnlit);
        for (int k = 0; k < 4; ++k) {   // walls around the room (grey, unlit)
            mat4 m = mat4::rotateY(float(k) * 1.5707963f) * mat4::translate({0, 0, -5.1f});
            renderer.drawMesh(wall, m, {0.35f, 0.35f, 0.35f, 1}, kDrawUnlit);
        }
        ModelDraw md; md.model = floor.get(); md.world = mat4{};
        renderer.drawModel(md);
        gfx::PassDesc pass; renderer.render(pass);
        if (!renderer.modelError().empty() && frame == 8) std::printf("model error: %s\n", renderer.modelError().c_str());
        if (frame == 12 || frame == 30) {
            const bool on = frame == 12;
            const auto& st = renderer.reflectionProbeStats();
            std::printf("%s: probes=%d baked=%d active=%d bakes=%d bake=%.2f ms atlas=%dx%d error='%s'\n", on ? "probe" : "off",
                        st.probes, st.baked, st.active, st.bakes, st.lastBakeMs, st.atlasWidth, st.atlasHeight, st.error.c_str());
            if (on) failed |= st.baked != 1 || st.active != 1 || !st.error.empty();
            d.captureNextFrame([&, on](int w, int h, std::vector<uint8_t> px) {
                if (w != W || h != H || px.size() != size_t(w * h * 4)) { failed = true; return; }
                std::ofstream f(prefix + (on ? "-probe.ppm" : "-off.ppm"), std::ios::binary);
                f << "P6\n" << w << " " << h << "\n255\n";
                for (size_t i = 0; i < px.size(); i += 4) f.write(reinterpret_cast<const char*>(px.data() + i), 3);
                // Mean of the lower-middle floor region (no wall, no ceiling in view there).
                float3 c{};
                int n = 0;
                for (int y = h * 3 / 4; y < h * 9 / 10; ++y)
                    for (int x = w * 2 / 5; x < w * 3 / 5; ++x, ++n) {
                        const size_t i = (size_t(y) * w + x) * 4;
                        c = c + float3{px[i] / 255.f, px[i + 1] / 255.f, px[i + 2] / 255.f};
                    }
                c = c * (1.f / float(std::max(n, 1)));
                std::printf("%s: floor mean rgb %.3f %.3f %.3f\n", on ? "probe" : "off", c.x, c.y, c.z);
                if (on) {
                    withProbe = c;
                    failed |= !(c.x > c.z + 0.1f);            // the red ceiling, via the probe
                } else {
                    failed |= !(c.z > c.x + 0.1f);            // the blue global hemisphere
                    finished = true;
                }
            });
        }
        d.endPass(); ++frame;
    };
    cb.shutdown = [&] {
        for (Mesh* m : {&ceiling, &wall}) { device->destroyBuffer(m->vb); device->destroyBuffer(m->ib); }
        renderer.shutdown();
        // Some native hosts (macOS) terminate their run loop without returning to main: report and
        // fail here, or a failed check would still exit 0 there.
        std::printf("reflection_probes gpu (%s): %s\n", backend.c_str(), failed || !finished ? "FAILED" : "ok");
        std::fflush(stdout);
        AIVERSE_TEST_CHECK(!failed && finished);
    };
    platform::run(cfg, cb);
    return failed || !finished ? 1 : 0;
}
