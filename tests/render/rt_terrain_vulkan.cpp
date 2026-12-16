// Terrain in the ray tracing scene (Vulkan ray query on lavapipe; exit 77 = SKIP). The RTS terrain
// renderer (GameTerrainRender.cpp, heightfield chunks drawn through drawCustomOpaque) publishes every
// resident chunk as a coarse-LOD RT source:
//   1. a ray from above hits the hill top (higher than the flat ground) and the hill chunk is in the
//      TLAS although it is behind the camera (out of frustum);
//   2. a vertical mirror in front of the camera reflects the hill BEHIND the camera with PRISMA
//      rayTracedReflections (RT on: terrain vertex colour; RT off: no terrain in the mirror);
//   3. with RT off nothing is published and the frame is byte-identical to a renderer that never
//      heard of RT (same binary, two runs).
#include "engine/gfx/vulkan/Vulkan.h"
#include "engine/data/Json.h"
#include "engine/nav/MapGrid.h"
#include "engine/render/Prisma.h"
#include "engine/render/PrismaData.h"
#include "engine/render/Renderer3D.h"
#include "engine/render/RtReflections.h"
#include "engine/render/RtScene.h"
#include "engine/view/game/GameTerrainRender.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace aiverse;
using namespace aiverse::render;

namespace {
int g_errors = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_errors; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
constexpr int W = 96, H = 64;

const char* kQueryKernel = R"(
layout(set = 0, binding = 12, std430) buffer Out { uvec4 r[]; } result;
layout(set = 0, binding = 16, std140) uniform U { vec4 origin[4]; vec4 dir[4]; } u;
layout(set = 0, binding = 17) uniform accelerationStructureEXT scene;
void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i >= 4u) return;
    rayQueryEXT q;
    rayQueryInitializeEXT(q, scene, gl_RayFlagsOpaqueEXT, 0xFFu, u.origin[i].xyz, 0.0, u.dir[i].xyz, 1000.0);
    while (rayQueryProceedEXT(q)) {}
    if (rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT) { result.r[i] = uvec4(0u); return; }
    result.r[i] = uvec4(1u, floatBitsToUint(rayQueryGetIntersectionTEXT(q, true)), uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, true)), 0u);
}
)";

std::unique_ptr<Model> mirrorQuad() {
    auto m = std::make_unique<Model>();
    m->path = "rt-terrain-mirror";
    m->batching.autoLod = false;
    const float p[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (auto& xy : p) {
        ModelVertex v;
        v.pos = {xy[0] * 4.0f, xy[1] * 2.0f, 0};
        v.nrm = {0, 0, 1};
        v.uv = {(xy[0] + 1) * 0.5f, (xy[1] + 1) * 0.5f};
        m->vertices.push_back(v);
    }
    m->indices = {0, 1, 2, 0, 2, 3};
    Primitive prim;
    prim.indexCount = 6; prim.vertexCount = 4; prim.material = 0;
    prim.boundsMin = {-4, -2, 0}; prim.boundsMax = {4, 2, 0.01f};
    MeshDef mesh; mesh.name = "mirror"; mesh.primitives.push_back(prim);
    mesh.boundsMin = prim.boundsMin; mesh.boundsMax = prim.boundsMax;
    m->meshes.push_back(std::move(mesh));
    Node node; node.name = "mirror"; node.mesh = 0;
    m->nodes.push_back(node);
    Material mirror; mirror.baseColor = {1, 1, 1, 1}; mirror.metallic = 1; mirror.roughness = 0.04f; mirror.doubleSided = true;
    m->materials.push_back(mirror);
    m->finalize();
    return m;
}

void writePpm(const std::string& path, const std::vector<uint8_t>& rgba, int w, int h) {
    std::ofstream f(path, std::ios::binary);
    f << "P6\n" << w << " " << h << "\n255\n";
    for (int i = 0; i < w * h; ++i) f.write(reinterpret_cast<const char*>(&rgba[size_t(i) * 4]), 3);
}
} // namespace

int aiverseMain(int argc, char** argv) {
    std::string err;
    auto dev = gfx::createVulkanDevice(gfx::VulkanWindow{}, &err);
    if (!dev) { std::printf("rt_terrain_vulkan: SKIPPED (no Vulkan: %s)\n", err.c_str()); return 77; }
    gfx::Device& d = *dev;
    if (!d.info().rayTracing || !d.textureTableCaps().supported) { std::printf("rt_terrain_vulkan: SKIPPED (no ray query / tables)\n"); return 77; }
    std::printf("%s\n", d.info().name.c_str());
    const std::string outDir = argc > 1 ? argv[1] : "";

    // 64 x 64 heightfield map (2 x 2 chunks): flat at 0, a round hill of 10 units at cell (16, 44), in a
    // chunk entirely behind the camera.
    game::MapGrid grid;
    grid.init(64, 64);
    for (auto& f : grid.flags) f = game::kCellGround;
    grid.corner.assign(size_t(65 * 65), 0);
    for (int y = 0; y <= 64; ++y)
        for (int x = 0; x <= 64; ++x) {
            const float r = std::sqrt(float((x - 16) * (x - 16) + (y - 44) * (y - 44)));
            grid.corner[size_t(y * 65 + x)] = int16_t(std::max(0.0f, 1.0f - r / 6.0f) * 160.0f);   // 1/16 units
        }
    game::Rules rules;
    game::TerrainRenderer terrain;
    const FileReader none = [](const std::string&, std::string&) { return false; };
    terrain.init(d, rules, none, "");
    CHECK(terrain.build(d, grid, false));
    std::printf("terrain: %d chunks, heightfield %d\n", terrain.stats().chunks, int(terrain.shaderFog()));
    auto mirror = mirrorQuad();
    CHECK(uploadModel(d, *mirror));

    // Camera at (16, 2, 12) looking -z at the mirror (plane z = 4, facing +z); the hill is behind it.
    Camera cam;
    cam.target = {16, 2, 4}; cam.distance = 8; cam.pitch = 0; cam.yaw = 0;
    cam.minDistance = 0.1f; cam.zNear = 0.1f; cam.zFar = 200; cam.fovY = 0.9f;

    gfx::ComputeDesc cd; cd.glsl = kQueryKernel; cd.vulkanLayout = gfx::VulkanComputeLayout::TextureResourcesRayQuery;
    const gfx::ComputeHandle kernel = d.createCompute(cd);
    gfx::BufferDesc ob; ob.type = gfx::BufferType::Storage; ob.size = 4 * 16;
    const gfx::BufferHandle out = d.createBuffer(ob);

    const auto run = [&](bool rt, std::vector<uint8_t>& image, int frames, bool probeRays) {
        Renderer3D r;
        CHECK(r.init(d));
        r.setShadowQuality(ShadowQuality::Off);
        r.lighting.fogDensity = 0;
        r.lighting.skyColor = {0.25f, 0.35f, 0.9f};
        r.lighting.groundColor = {0.2f, 0.2f, 0.25f};
        Prisma post;
        CHECK(post.init(d));
        post.setQuality(PrismaQuality::High);
        std::string fx = R"([{"type":"bloom","threshold":64,"intensity":0.01})";
        if (rt) fx += R"(,{"type":"rayTracedReflections","mode":"full","resolutionScale":1,"temporal":false,"denoise":false})";
        fx += "]";
        PrismaSettings s = parsePrisma(Json::parse("{\"effects\":" + fx + "}"), Json());
        s.hdr = HdrMode::On;
        post.setSettings(s);
        for (int f = 0; f < frames; ++f) {
            auto color = std::make_shared<std::vector<uint8_t>>();
            const bool last = f == frames - 1;
            if (last) d.captureNextFrame([color](int, int, std::vector<uint8_t> px) { *color = std::move(px); });
            d.beginFrame(W, H);
            r.beginScene(cam, W, H);
            terrain.draw(r, grid, nullptr, false);
            ModelDraw m; m.model = mirror.get(); m.persistentId = 1; m.flags = kDrawStatic;
            m.world = mat4::translate({16, 2, 4});
            r.drawModel(m);
            r.render(gfx::PassDesc{}, &post);
            r.resolvePrisma();
            d.endPass();
            d.endFrame();
            if (last) { for (int k = 0; k < 4 && color->empty(); ++k) { d.beginFrame(W, H); d.endFrame(); } image = *color; }
        }
        const RtScene* scene = r.rayTracingScene();
        if (rt) {
            CHECK(scene != nullptr);
            if (!scene) return;
            uint32_t terrainInstances = 0;
            for (const auto& rec : scene->instances()) terrainInstances += rec.owner == &terrain;
            std::printf("RT: instances %u (terrain chunks %u), traced %d\n", scene->stats().instances, terrainInstances,
                        r.rayTracingFrame() ? int(r.rayTracingFrame()->available) : -1);
            CHECK(terrainInstances >= 1 && terrainInstances == uint32_t(terrain.stats().chunks));
            if (probeRays && scene->topLevel().valid()) {
                // Straight down from y = 50: on the hill top (16, 44) and on flat ground (4, 4).
                struct { float origin[4][4]; float dir[4][4]; } u{};
                const float o[2][3] = {{16, 50, 44}, {4, 50, 4}};
                for (int i = 0; i < 2; ++i) { for (int k = 0; k < 3; ++k) u.origin[i][k] = o[i][k]; u.dir[i][1] = -1; }
                d.beginFrame(W, H);
                if (d.beginCompute(kernel)) {
                    d.setComputeBuffer(0, out);
                    CHECK(d.bindComputeAccel(0, scene->topLevel()));
                    d.setComputeUniforms(&u, sizeof u);
                    CHECK(d.dispatchChecked(4, 1));
                    d.endCompute();
                }
                d.endFrame();
                uint32_t raw[16] = {};
                CHECK(d.readBuffer(out, raw, sizeof raw));
                float tHill, tFlat;
                std::memcpy(&tHill, &raw[1], 4); std::memcpy(&tFlat, &raw[5], 4);
                std::printf("ray down: hill hit %u t %.3f (height %.3f), flat hit %u t %.3f (height %.3f)\n", raw[0], double(tHill),
                            50.0 - double(tHill), raw[4], double(tFlat), 50.0 - double(tFlat));
                CHECK(raw[0] == 1 && raw[4] == 1 && tFlat - tHill > 5.0f);   // hill 10 units, coarse LOD
            }
        }
        else CHECK(scene == nullptr);
    };
    std::vector<uint8_t> off, off2, on;
    run(false, off, 4, false);
    run(false, off2, 4, false);
    run(true, on, 6, true);
    CHECK(off.size() == size_t(W * H * 4) && on.size() == off.size());
    CHECK(off == off2);   // RT off: deterministic, nothing added
    if (on.size() == off.size() && !on.empty()) {
        // Mirror centre (the image centre): mean colour of a 9 x 9 block.
        const auto mean = [&](const std::vector<uint8_t>& px, int c) {
            double s = 0;
            for (int y = H / 2 - 4; y <= H / 2 + 4; ++y)
                for (int x = W / 2 - 4; x <= W / 2 + 4; ++x) s += px[size_t(y * W + x) * 4 + size_t(c)];
            return s / 81.0;
        };
        std::printf("mirror centre RGB: RT off (%.1f %.1f %.1f), RT on (%.1f %.1f %.1f)\n", mean(off, 0), mean(off, 1), mean(off, 2),
                    mean(on, 0), mean(on, 1), mean(on, 2));
        // RT off: the mirror shows only the environment (blue sky colour). RT on: the terrain behind the camera
        // (grass vertex colour lit at the hit) replaces it: much less blue, much more green.
        CHECK(mean(off, 2) > mean(off, 1) + 60.0);
        CHECK(mean(on, 1) > mean(off, 1) + 40.0 && mean(on, 2) < mean(off, 2) - 15.0);
        // The hill itself: above the reflected horizon (upper half of the mirror) the hill column is not sky.
        const auto at = [&](const std::vector<uint8_t>& px, int x, int y, int c) { return double(px[size_t(y * W + x) * 4 + size_t(c)]); };
        const int hy = H / 2 - 8;   // above the horizon line of the reflected ground
        std::printf("hill column (%d, %d): RT off (%.0f %.0f %.0f), RT on (%.0f %.0f %.0f)\n", W / 2, hy, at(off, W / 2, hy, 0),
                    at(off, W / 2, hy, 1), at(off, W / 2, hy, 2), at(on, W / 2, hy, 0), at(on, W / 2, hy, 1), at(on, W / 2, hy, 2));
        CHECK(std::fabs(at(on, W / 2, hy, 1) - at(off, W / 2, hy, 1)) + std::fabs(at(on, W / 2, hy, 2) - at(off, W / 2, hy, 2)) > 30.0);
        if (!outDir.empty()) {
            writePpm(outDir + "/terrain-mirror-rt-off.ppm", off, W, H);
            writePpm(outDir + "/terrain-mirror-rt-on.ppm", on, W, H);
        }
    }
    terrain.shutdown(d);
    d.destroyCompute(kernel);
    d.destroyBuffer(out);
    std::printf("rt_terrain_vulkan: %d checks, %d failures\n", g_checks, g_errors);
    return g_errors ? 1 : 0;
}
