#pragma once
// Procedural multi-node PBR weapon viewmodel factory for the 5-weapon Schism Armory:
//   - [1] 5.56 Tactical Carbine (anodized receiver, vented handguard, red-dot, moving bolt & 30-rd mag)
//   - [2]/[3] SPAS-12 Combat Shotgun (dark parkerized steel, perforated heatshield, folded skeletal stock,
//     independently sliding ribbed polymer forend node, moving bolt, red/green chambered shell)
//   - [4] M67 Frag Grenade (olive cast-iron body, safety spoon, animated brass pull-pin ring)
//   - [5] Schism Plasma Plane-Cutter (twin rotating emitter prongs + emissive plasma cut bar)
//   - Plus directional muzzle flash, ejected 12ga/5.56 shell hulls, translucent 3D cut-plane ribbon,
//     and dark-steel PBR-corrected external GLB override support (--weapon-model).

#include "engine/render/Model.h"
#include "engine/render/Renderer3D.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct Spas12RigModel {
    std::unique_ptr<render::Model> model;
    int receiverNode = 0;
    int forendNode = 1;
    int boltNode = 2;
    int buckShellNode = 3;
    int slugShellNode = 4;
    render::float3 muzzleLocal{0.0f, 0.025f, -0.56f};
    render::float3 ejectionLocal{0.028f, 0.012f, -0.05f};
};

struct CarbineRigModel {
    std::unique_ptr<render::Model> model;
    int bodyNode = 0;
    int boltNode = 1;
    int magNode = 2;
    render::float3 muzzleLocal{0.0f, 0.018f, -0.54f};
    render::float3 ejectionLocal{0.024f, 0.016f, -0.04f};
};

struct GrenadeRigModel {
    std::unique_ptr<render::Model> model;
    int bodyNode = 0;
    int pinNode = 1;
};

struct SlicerRigModel {
    std::unique_ptr<render::Model> model;
    int chassisNode = 0;
    int emitterHeadNode = 1;
    render::float3 muzzleLocal{0.0f, 0.012f, -0.34f};
};

struct ExternalWeaponOverride {
    std::unique_ptr<render::Model> model;
    render::mat4 normalizeXf = render::mat4::identity();
    render::float3 muzzleLocal{0.0f, 0.03f, -0.42f};
};

struct WeaponMeshFactory final {
    static constexpr float kPi = 3.14159265359f;

    static uint32_t hash2(int x, int y, uint32_t seed) noexcept {
        uint32_t h = static_cast<uint32_t>(x) * 374761393u +
                     static_cast<uint32_t>(y) * 668265263u + seed * 1442695041u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return h ^ (h >> 16);
    }

    static float noise2(float x, float y, uint32_t seed) noexcept {
        const int ix = static_cast<int>(std::floor(x));
        const int iy = static_cast<int>(std::floor(y));
        const float fx = x - float(ix);
        const float fy = y - float(iy);
        const float ux = fx * fx * (3.0f - 2.0f * fx);
        const float uy = fy * fy * (3.0f - 2.0f * fy);
        auto s = [&](int sx, int sy) -> float {
            return float(hash2(sx, sy, seed) & 0xFFFFu) / 65535.0f;
        };
        const float a = s(ix, iy);
        const float b = s(ix + 1, iy);
        const float c = s(ix, iy + 1);
        const float d = s(ix + 1, iy + 1);
        return (a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy;
    }

    // Generates paired brushed-steel (albedo, metallicRoughness, normal) and polymer (albedo, MR, normal) maps.
    static void addWeaponTextureSet(render::Model& model) {
        constexpr int kSz = 128;
        auto makeImage = [](const char* name) {
            render::Image img;
            img.name = name;
            img.width = kSz;
            img.height = kSz;
            img.rgba.resize(static_cast<std::size_t>(kSz) * static_cast<std::size_t>(kSz) * 4u, 255u);
            return img;
        };

        render::Image steelAlb = makeImage("armory.steel.albedo");
        render::Image steelMr = makeImage("armory.steel.mr");
        render::Image steelNrm = makeImage("armory.steel.nrm");
        render::Image polyAlb = makeImage("armory.poly.albedo");
        render::Image polyMr = makeImage("armory.poly.mr");
        render::Image polyNrm = makeImage("armory.poly.nrm");

        std::vector<float> steelH(static_cast<std::size_t>(kSz * kSz), 0.5f);
        std::vector<float> polyH(static_cast<std::size_t>(kSz * kSz), 0.5f);

        for (int y = 0; y < kSz; ++y) {
            for (int x = 0; x < kSz; ++x) {
                const std::size_t p = static_cast<std::size_t>(y * kSz + x);
                const std::size_t idx = p * 4u;

                // Fine longitudinal brushed parkerized steel grain + micro edge wear
                const float brush = noise2(float(x) * 0.12f, float(y) * 0.65f, 301u);
                const float wear = noise2(float(x) * 0.08f, float(y) * 0.08f, 307u);
                const float micro = float(hash2(x, y, 311u) & 255u) / 255.0f;
                const float sVal = 0.78f + brush * 0.16f + wear * 0.10f + micro * 0.04f;
                steelH[p] = 0.5f + (brush - 0.5f) * 0.35f + (micro - 0.5f) * 0.12f;

                steelAlb.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(sVal * 222.0f, 120.0f, 255.0f));
                steelAlb.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(sVal * 228.0f, 125.0f, 255.0f));
                steelAlb.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(sVal * 238.0f, 130.0f, 255.0f));
                // glTF MR: R=AO, G=Roughness, B=Metallic
                steelMr.rgba[idx + 0] = 255u;
                steelMr.rgba[idx + 1] = static_cast<uint8_t>(std::clamp((0.32f + (1.0f - wear) * 0.18f) * 255.0f, 45.0f, 175.0f));
                steelMr.rgba[idx + 2] = static_cast<uint8_t>(std::clamp((0.82f + wear * 0.14f) * 255.0f, 170.0f, 250.0f));

                // Fine stippled tactical matte polymer
                const float stipple = noise2(float(x) * 0.72f, float(y) * 0.72f, 401u);
                const float grime = noise2(float(x) * 0.10f, float(y) * 0.10f, 409u);
                const float pVal = 0.74f + stipple * 0.18f + grime * 0.10f;
                polyH[p] = stipple * 0.7f + grime * 0.3f;

                polyAlb.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(pVal * 215.0f, 110.0f, 245.0f));
                polyAlb.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(pVal * 218.0f, 112.0f, 248.0f));
                polyAlb.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(pVal * 224.0f, 116.0f, 252.0f));
                polyMr.rgba[idx + 0] = 255u;
                polyMr.rgba[idx + 1] = static_cast<uint8_t>(std::clamp((0.72f + (1.0f - stipple) * 0.20f) * 255.0f, 155.0f, 245.0f));
                polyMr.rgba[idx + 2] = 16u;
            }
        }

        auto bakeNormal = [&](const std::vector<float>& h, float strength, render::Image& dst) {
            for (int y = 0; y < kSz; ++y) {
                const int ym = (y + kSz - 1) % kSz;
                const int yp = (y + 1) % kSz;
                for (int x = 0; x < kSz; ++x) {
                    const int xm = (x + kSz - 1) % kSz;
                    const int xp = (x + 1) % kSz;
                    const float dx = (h[static_cast<std::size_t>(y * kSz + xp)] -
                                      h[static_cast<std::size_t>(y * kSz + xm)]) * strength;
                    const float dy = (h[static_cast<std::size_t>(yp * kSz + x)] -
                                      h[static_cast<std::size_t>(ym * kSz + x)]) * strength;
                    const render::float3 n = render::normalize({-dx, -dy, 1.0f});
                    const std::size_t idx = static_cast<std::size_t>(y * kSz + x) * 4u;
                    dst.rgba[idx + 0] = static_cast<uint8_t>(std::clamp((n.x * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
                    dst.rgba[idx + 1] = static_cast<uint8_t>(std::clamp((n.y * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
                    dst.rgba[idx + 2] = static_cast<uint8_t>(std::clamp((n.z * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
                }
            }
        };
        bakeNormal(steelH, 1.6f, steelNrm);
        bakeNormal(polyH, 2.4f, polyNrm);

        model.images.push_back(std::move(steelAlb)); // 0
        model.images.push_back(std::move(steelMr));  // 1
        model.images.push_back(std::move(steelNrm)); // 2
        model.images.push_back(std::move(polyAlb));  // 3
        model.images.push_back(std::move(polyMr));   // 4
        model.images.push_back(std::move(polyNrm));  // 5
    }

    static int addMat(render::Model& model,
                      const char* name,
                      render::float4 baseColor,
                      float metallic,
                      float roughness,
                      int baseTex,
                      int mrTex,
                      int normalTex,
                      render::float3 emissive = {0.0f, 0.0f, 0.0f},
                      float emissiveStrength = 1.0f) {
        render::Material m;
        m.name = name;
        m.baseColor = baseColor;
        m.metallic = metallic;
        m.roughness = roughness;
        m.baseTex = baseTex;
        m.mrTex = mrTex;
        m.normalTex = normalTex;
        m.normalScale = 0.85f;
        m.emissive = emissive;
        m.emissiveStrength = emissiveStrength;
        m.castShadow = false;
        m.receiveShadow = true;
        model.materials.push_back(m);
        return static_cast<int>(model.materials.size()) - 1;
    }

    static void appendBox(render::Model& model,
                          int meshIdx,
                          int matIdx,
                          render::float3 center,
                          render::float3 size,
                          float uvTile = 6.0f) {
        using namespace render;
        const float hx = size.x * 0.5f;
        const float hy = size.y * 0.5f;
        const float hz = size.z * 0.5f;
        const uint32_t firstVertex = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstIndex = static_cast<uint32_t>(model.indices.size());

        auto face = [&](float3 a, float3 b, float3 c, float3 d, float3 n, float su, float sv) {
            const uint32_t base = static_cast<uint32_t>(model.vertices.size());
            const float3 pts[4] = {a, b, c, d};
            const float2 uvs[4] = {{0, 0}, {su, 0}, {su, sv}, {0, sv}};
            for (int i = 0; i < 4; ++i) {
                ModelVertex v;
                v.pos = center + pts[i];
                v.nrm = n;
                v.uv = uvs[i];
                v.color = 0xffffffffu;
                model.vertices.push_back(v);
            }
            model.indices.push_back(base + 0);
            model.indices.push_back(base + 1);
            model.indices.push_back(base + 2);
            model.indices.push_back(base + 0);
            model.indices.push_back(base + 2);
            model.indices.push_back(base + 3);
        };

        face({-hx,  hy, -hz}, {-hx,  hy,  hz}, { hx,  hy,  hz}, { hx,  hy, -hz}, {0,  1, 0}, size.x * uvTile, size.z * uvTile);
        face({-hx, -hy,  hz}, {-hx, -hy, -hz}, { hx, -hy, -hz}, { hx, -hy,  hz}, {0, -1, 0}, size.x * uvTile, size.z * uvTile);
        face({-hx, -hy,  hz}, { hx, -hy,  hz}, { hx,  hy,  hz}, {-hx,  hy,  hz}, {0, 0,  1}, size.x * uvTile, size.y * uvTile);
        face({ hx, -hy, -hz}, {-hx, -hy, -hz}, {-hx,  hy, -hz}, { hx,  hy, -hz}, {0, 0, -1}, size.x * uvTile, size.y * uvTile);
        face({ hx, -hy,  hz}, { hx, -hy, -hz}, { hx,  hy, -hz}, { hx,  hy,  hz}, { 1, 0, 0}, size.z * uvTile, size.y * uvTile);
        face({-hx, -hy, -hz}, {-hx, -hy,  hz}, {-hx,  hy,  hz}, {-hx,  hy, -hz}, {-1, 0, 0}, size.z * uvTile, size.y * uvTile);

        Primitive prim;
        prim.material = matIdx;
        prim.firstVertex = firstVertex;
        prim.vertexCount = static_cast<uint32_t>(model.vertices.size()) - firstVertex;
        prim.firstIndex = firstIndex;
        prim.indexCount = static_cast<uint32_t>(model.indices.size()) - firstIndex;
        model.meshes[static_cast<std::size_t>(meshIdx)].primitives.push_back(prim);
    }

    static void appendCylinderZ(render::Model& model,
                                int meshIdx,
                                int matIdx,
                                render::float3 center,
                                float radius,
                                float lengthZ,
                                int segs = 16,
                                bool capEnds = true) {
        using namespace render;
        const float z0 = center.z - lengthZ * 0.5f;
        const float z1 = center.z + lengthZ * 0.5f;
        const uint32_t firstVertex = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstIndex = static_cast<uint32_t>(model.indices.size());

        const uint32_t sideBase = static_cast<uint32_t>(model.vertices.size());
        for (int i = 0; i <= segs; ++i) {
            const float u = float(i) / float(segs);
            const float a = u * 2.0f * kPi;
            const float ca = std::cos(a);
            const float sa = std::sin(a);
            const float3 n{ca, sa, 0.0f};
            ModelVertex v0;
            v0.pos = {center.x + ca * radius, center.y + sa * radius, z0};
            v0.nrm = n;
            v0.uv = {u * 2.0f, 0.0f};
            model.vertices.push_back(v0);

            ModelVertex v1;
            v1.pos = {center.x + ca * radius, center.y + sa * radius, z1};
            v1.nrm = n;
            v1.uv = {u * 2.0f, lengthZ * 6.0f};
            model.vertices.push_back(v1);
        }
        for (int i = 0; i < segs; ++i) {
            const uint32_t b0 = sideBase + static_cast<uint32_t>(i * 2);
            const uint32_t b1 = b0 + 2u;
            model.indices.push_back(b0);
            model.indices.push_back(b1);
            model.indices.push_back(b1 + 1u);
            model.indices.push_back(b0);
            model.indices.push_back(b1 + 1u);
            model.indices.push_back(b0 + 1u);
        }

        if (capEnds) {
            auto addCap = [&](float z, float nz) {
                const uint32_t cIdx = static_cast<uint32_t>(model.vertices.size());
                ModelVertex vc;
                vc.pos = {center.x, center.y, z};
                vc.nrm = {0.0f, 0.0f, nz};
                vc.uv = {0.5f, 0.5f};
                model.vertices.push_back(vc);
                for (int i = 0; i <= segs; ++i) {
                    const float a = (float(i) / float(segs)) * 2.0f * kPi;
                    const float ca = std::cos(a);
                    const float sa = std::sin(a);
                    ModelVertex vr;
                    vr.pos = {center.x + ca * radius, center.y + sa * radius, z};
                    vr.nrm = {0.0f, 0.0f, nz};
                    vr.uv = {0.5f + ca * 0.5f, 0.5f + sa * 0.5f};
                    model.vertices.push_back(vr);
                }
                for (int i = 0; i < segs; ++i) {
                    const uint32_t r0 = cIdx + 1u + static_cast<uint32_t>(i);
                    const uint32_t r1 = r0 + 1u;
                    model.indices.push_back(cIdx);
                    if (nz > 0.0f) {
                        model.indices.push_back(r0);
                        model.indices.push_back(r1);
                    } else {
                        model.indices.push_back(r1);
                        model.indices.push_back(r0);
                    }
                }
            };
            addCap(z0, -1.0f);
            addCap(z1, 1.0f);
        }

        Primitive prim;
        prim.material = matIdx;
        prim.firstVertex = firstVertex;
        prim.vertexCount = static_cast<uint32_t>(model.vertices.size()) - firstVertex;
        prim.firstIndex = firstIndex;
        prim.indexCount = static_cast<uint32_t>(model.indices.size()) - firstIndex;
        model.meshes[static_cast<std::size_t>(meshIdx)].primitives.push_back(prim);
    }

    static void appendSphere(render::Model& model,
                             int meshIdx,
                             int matIdx,
                             render::float3 center,
                             float radius,
                             int rings = 10,
                             int segs = 16) {
        using namespace render;
        const uint32_t firstVertex = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstIndex = static_cast<uint32_t>(model.indices.size());
        const uint32_t base = firstVertex;

        for (int i = 0; i <= rings; ++i) {
            const float v = float(i) / float(rings);
            const float phi = v * kPi;
            const float sp = std::sin(phi);
            const float cp = std::cos(phi);
            for (int j = 0; j <= segs; ++j) {
                const float u = float(j) / float(segs);
                const float th = u * 2.0f * kPi;
                const float3 n{sp * std::cos(th), cp, sp * std::sin(th)};
                ModelVertex mv;
                mv.pos = center + n * radius;
                mv.nrm = n;
                mv.uv = {u * 2.0f, v * 2.0f};
                model.vertices.push_back(mv);
            }
        }
        const uint32_t stride = static_cast<uint32_t>(segs + 1);
        for (int i = 0; i < rings; ++i) {
            for (int j = 0; j < segs; ++j) {
                const uint32_t a = base + static_cast<uint32_t>(i) * stride + static_cast<uint32_t>(j);
                const uint32_t b = a + 1u;
                const uint32_t c = a + stride;
                const uint32_t d = c + 1u;
                model.indices.push_back(a);
                model.indices.push_back(b);
                model.indices.push_back(d);
                model.indices.push_back(a);
                model.indices.push_back(d);
                model.indices.push_back(c);
            }
        }

        Primitive prim;
        prim.material = matIdx;
        prim.firstVertex = firstVertex;
        prim.vertexCount = static_cast<uint32_t>(model.vertices.size()) - firstVertex;
        prim.firstIndex = firstIndex;
        prim.indexCount = static_cast<uint32_t>(model.indices.size()) - firstIndex;
        model.meshes[static_cast<std::size_t>(meshIdx)].primitives.push_back(prim);
    }

    static bool finalizeAndUpload(gfx::Device& device, render::Model& model) {
        model.batching.autoLod = false;
        model.batching.mergeRigid = false;
        model.batching.allowGeometryPool = false;
        model.batching.geometryPoolPolicy = render::Model::Batching::GeometryPoolPolicy::Dedicated;
        for (const auto& mesh : model.meshes) {
            for (const auto& prim : mesh.primitives) {
                if (prim.indexCount >= 3u) {
                    render::generateTangents(model.vertices, model.indices, prim.firstIndex, prim.indexCount);
                }
            }
        }
        model.finalize();
        return render::uploadModel(device, model);
    }

    // [2]/[3] Crisp multi-node PBR SPAS-12 Combat Shotgun with independently sliding pump forend.
    static Spas12RigModel buildSpas12(gfx::Device& device) {
        Spas12RigModel out;
        auto m = std::make_unique<render::Model>();
        m->path = "armory/spas12-pbr";
        addWeaponTextureSet(*m);

        const int matParkerized = addMat(*m, "spas.steel.parkerized", {0.065f, 0.070f, 0.078f, 1.0f}, 0.86f, 0.42f, 0, 1, 2);
        const int matBarrel     = addMat(*m, "spas.steel.barrel",     {0.045f, 0.048f, 0.054f, 1.0f}, 0.90f, 0.34f, 0, 1, 2);
        const int matPolymer    = addMat(*m, "spas.polymer",          {0.032f, 0.034f, 0.038f, 1.0f}, 0.05f, 0.80f, 3, 4, 5);
        const int matChromeBolt = addMat(*m, "spas.bolt.chrome",      {0.46f,  0.48f,  0.52f,  1.0f}, 0.94f, 0.24f, 0, 1, 2);
        const int matTritium    = addMat(*m, "spas.sight.tritium",    {1.0f,   0.38f,  0.08f,  1.0f}, 0.0f,  0.25f, -1, -1, -1, {1.0f, 0.32f, 0.04f}, 2.4f);
        const int matBuckRed    = addMat(*m, "spas.shell.buck",       {0.58f,  0.04f,  0.04f,  1.0f}, 0.08f, 0.45f, -1, -1, -1);
        const int matSlugGreen  = addMat(*m, "spas.shell.slug",       {0.08f,  0.34f,  0.10f,  1.0f}, 0.08f, 0.45f, -1, -1, -1);
        const int matBrass      = addMat(*m, "spas.shell.brass",      {0.76f,  0.58f,  0.20f,  1.0f}, 0.92f, 0.26f, 0, 1, 2);

        m->meshes.push_back({"spas.receiver"}); // 0
        m->meshes.push_back({"spas.forend"});   // 1
        m->meshes.push_back({"spas.bolt"});     // 2
        m->meshes.push_back({"spas.shell.r"});  // 3
        m->meshes.push_back({"spas.shell.g"});  // 4

        // Receiver body + chamfered top spine + recessed port walls
        appendBox(*m, 0, matParkerized, {0.0f, 0.002f, -0.02f}, {0.046f, 0.064f, 0.245f});
        appendBox(*m, 0, matParkerized, {0.0f, 0.036f, -0.02f}, {0.034f, 0.010f, 0.235f});
        appendBox(*m, 0, matBarrel,     {0.022f, 0.004f, -0.042f}, {0.005f, 0.022f, 0.072f}); // dark port recess
        // Iconic perforated SPAS-12 heatshield shroud (twin side rails + slotted top bridges)
        appendBox(*m, 0, matParkerized, {-0.022f, 0.026f, -0.305f}, {0.006f, 0.028f, 0.34f});
        appendBox(*m, 0, matParkerized, { 0.022f, 0.026f, -0.305f}, {0.006f, 0.028f, 0.34f});
        appendBox(*m, 0, matParkerized, { 0.0f,   0.040f, -0.305f}, {0.048f, 0.006f, 0.34f});
        for (int rib = 0; rib < 7; ++rib) {
            const float rz = -0.155f - float(rib) * 0.048f;
            appendBox(*m, 0, matParkerized, {0.0f, 0.025f, rz}, {0.050f, 0.030f, 0.013f});
        }
        // Heavy 12-gauge barrel + front choke ring + tubular 8-shell magazine
        appendCylinderZ(*m, 0, matBarrel,     {0.0f,  0.024f, -0.345f}, 0.0125f, 0.43f, 16, true);
        appendCylinderZ(*m, 0, matParkerized, {0.0f,  0.024f, -0.545f}, 0.0145f, 0.030f, 16, true);
        appendCylinderZ(*m, 0, matBarrel,     {0.0f, -0.008f, -0.315f}, 0.0115f, 0.39f, 14, true);
        appendBox(*m, 0, matParkerized,       {0.0f,  0.008f, -0.495f}, {0.022f, 0.042f, 0.018f}); // barrel clamp
        // Pistol grip + trigger guard + compact folded skeletal top stock (never clips zNear!)
        appendBox(*m, 0, matPolymer,    {0.0f, -0.068f,  0.072f}, {0.034f, 0.095f, 0.042f});
        appendBox(*m, 0, matParkerized, {0.0f, -0.042f,  0.006f}, {0.018f, 0.028f, 0.056f});
        appendBox(*m, 0, matParkerized, {-0.019f, 0.052f, -0.015f}, {0.006f, 0.009f, 0.25f});
        appendBox(*m, 0, matParkerized, { 0.019f, 0.052f, -0.015f}, {0.006f, 0.009f, 0.25f});
        appendBox(*m, 0, matParkerized, { 0.0f,   0.054f,  0.112f}, {0.044f, 0.022f, 0.018f}); // compact fold hinge
        // Ghost-ring rear sight & glowing orange tritium front sight
        appendBox(*m, 0, matParkerized, {-0.012f, 0.049f,  0.065f}, {0.005f, 0.016f, 0.014f});
        appendBox(*m, 0, matParkerized, { 0.012f, 0.049f,  0.065f}, {0.005f, 0.016f, 0.014f});
        appendBox(*m, 0, matTritium,    { 0.0f,   0.048f, -0.515f}, {0.006f, 0.015f, 0.010f});

        // Node 1: Independently sliding ribbed SPAS-12 polymer pump forend + dual action bars
        appendBox(*m, 1, matPolymer,    {0.0f, -0.011f, -0.295f}, {0.048f, 0.042f, 0.175f});
        for (int g = 0; g < 6; ++g) {
            const float gz = -0.365f + float(g) * 0.027f;
            appendBox(*m, 1, matParkerized, {0.0f, -0.011f, gz}, {0.052f, 0.036f, 0.007f});
        }
        appendBox(*m, 1, matChromeBolt, {-0.021f, -0.008f, -0.175f}, {0.004f, 0.008f, 0.11f});
        appendBox(*m, 1, matChromeBolt, { 0.021f, -0.008f, -0.175f}, {0.004f, 0.008f, 0.11f});

        // Node 2: Sliding chrome-steel bolt inside ejection port
        appendBox(*m, 2, matChromeBolt, {0.021f, 0.004f, -0.044f}, {0.008f, 0.018f, 0.062f});

        // Node 3 & 4: Chambered shell mode indicator (red buckshot vs green slug)
        appendCylinderZ(*m, 3, matBuckRed,   {0.022f, 0.004f, -0.048f}, 0.008f, 0.044f, 10, true);
        appendCylinderZ(*m, 3, matBrass,     {0.022f, 0.004f, -0.022f}, 0.0085f, 0.014f, 10, true);
        appendCylinderZ(*m, 4, matSlugGreen, {0.022f, 0.004f, -0.048f}, 0.008f, 0.044f, 10, true);
        appendCylinderZ(*m, 4, matBrass,     {0.022f, 0.004f, -0.022f}, 0.0085f, 0.014f, 10, true);

        for (int ni = 0; ni < 5; ++ni) {
            render::Node n;
            n.name = m->meshes[static_cast<std::size_t>(ni)].name;
            n.mesh = ni;
            n.parent = (ni == 0) ? -1 : 0;
            n.runtimeMutable = true;
            m->nodes.push_back(n);
            if (ni > 0) m->nodes[0].children.push_back(ni);
        }

        if (finalizeAndUpload(device, *m)) {
            out.model = std::move(m);
        }
        return out;
    }

    // [1] 5.56 Tactical Carbine (dark anodized receiver, vented handguard, red-dot optic, moving bolt & mag).
    static CarbineRigModel buildCarbine(gfx::Device& device) {
        CarbineRigModel out;
        auto m = std::make_unique<render::Model>();
        m->path = "armory/carbine-556-pbr";
        addWeaponTextureSet(*m);

        const int matAnodized = addMat(*m, "carbine.anodized", {0.055f, 0.060f, 0.068f, 1.0f}, 0.84f, 0.34f, 0, 1, 2);
        const int matBarrel   = addMat(*m, "carbine.barrel",   {0.038f, 0.040f, 0.045f, 1.0f}, 0.90f, 0.32f, 0, 1, 2);
        const int matPolymer  = addMat(*m, "carbine.polymer",  {0.042f, 0.046f, 0.040f, 1.0f}, 0.05f, 0.78f, 3, 4, 5);
        const int matFdeRail  = addMat(*m, "carbine.fde",      {0.22f,  0.18f,  0.13f,  1.0f}, 0.38f, 0.54f, 0, 1, 2);
        const int matBolt     = addMat(*m, "carbine.bolt",     {0.34f,  0.36f,  0.40f,  1.0f}, 0.92f, 0.26f, 0, 1, 2);
        const int matRedDot   = addMat(*m, "carbine.reddot",   {1.0f,   0.10f,  0.08f,  1.0f}, 0.0f,  0.2f, -1, -1, -1, {1.0f, 0.08f, 0.06f}, 3.6f);

        m->meshes.push_back({"carbine.body"}); // 0
        m->meshes.push_back({"carbine.bolt"}); // 1
        m->meshes.push_back({"carbine.mag"});  // 2

        // Upper + lower receiver, continuous Picatinny top rail
        appendBox(*m, 0, matAnodized, {0.0f,  0.008f, -0.02f}, {0.038f, 0.056f, 0.21f});
        appendBox(*m, 0, matAnodized, {0.0f,  0.040f, -0.14f}, {0.024f, 0.009f, 0.44f});
        // Slim M-LOK tactical handguard with flat-dark-earth side panels for unmistakable carbine silhouette
        appendBox(*m, 0, matAnodized, {0.0f,  0.015f, -0.26f}, {0.040f, 0.044f, 0.26f});
        appendBox(*m, 0, matFdeRail,  {-0.022f, 0.015f, -0.26f}, {0.005f, 0.022f, 0.21f});
        appendBox(*m, 0, matFdeRail,  { 0.022f, 0.015f, -0.26f}, {0.005f, 0.022f, 0.21f});
        // Free-float 5.56 barrel + tactical muzzle brake
        appendCylinderZ(*m, 0, matBarrel,   {0.0f, 0.018f, -0.45f}, 0.0085f, 0.16f, 14, true);
        appendCylinderZ(*m, 0, matAnodized, {0.0f, 0.018f, -0.525f}, 0.0115f, 0.042f, 14, true);
        // Holographic reflex optic housing + glowing red dot inside window
        appendBox(*m, 0, matAnodized, { 0.0f,   0.049f, -0.03f}, {0.034f, 0.010f, 0.072f});
        appendBox(*m, 0, matAnodized, {-0.016f, 0.067f, -0.03f}, {0.005f, 0.030f, 0.068f});
        appendBox(*m, 0, matAnodized, { 0.016f, 0.067f, -0.03f}, {0.005f, 0.030f, 0.068f});
        appendBox(*m, 0, matAnodized, { 0.0f,   0.082f, -0.03f}, {0.036f, 0.005f, 0.068f});
        appendSphere(*m, 0, matRedDot, {0.0f,   0.066f, -0.03f}, 0.0022f, 6, 8);
        // Ergonomic pistol grip, angled foregrip, compact stock tube
        appendBox(*m, 0, matPolymer,  {0.0f, -0.062f,  0.048f}, {0.030f, 0.088f, 0.036f});
        appendBox(*m, 0, matPolymer,  {0.0f, -0.024f, -0.255f}, {0.024f, 0.038f, 0.072f});
        appendCylinderZ(*m, 0, matAnodized, {0.0f, 0.016f, 0.125f}, 0.014f, 0.095f, 12, true);

        // Node 1: Reciprocating bolt carrier
        appendBox(*m, 1, matBolt, {0.018f, 0.016f, -0.032f}, {0.007f, 0.014f, 0.056f});
        // Node 2: 30-round curved STANAG magazine
        appendBox(*m, 2, matAnodized, {0.0f, -0.074f, -0.078f}, {0.024f, 0.118f, 0.054f});
        appendBox(*m, 2, matFdeRail,  {0.0f, -0.134f, -0.082f}, {0.026f, 0.014f, 0.058f});

        for (int ni = 0; ni < 3; ++ni) {
            render::Node n;
            n.name = m->meshes[static_cast<std::size_t>(ni)].name;
            n.mesh = ni;
            n.parent = (ni == 0) ? -1 : 0;
            n.runtimeMutable = true;
            m->nodes.push_back(n);
            if (ni > 0) m->nodes[0].children.push_back(ni);
        }

        if (finalizeAndUpload(device, *m)) {
            out.model = std::move(m);
        }
        return out;
    }

    // [4] M67 Frag Grenade (olive cast-iron sphere, machined fuse, safety spoon, animated brass pull-ring).
    static GrenadeRigModel buildGrenade(gfx::Device& device) {
        GrenadeRigModel out;
        auto m = std::make_unique<render::Model>();
        m->path = "armory/m67-grenade-pbr";
        addWeaponTextureSet(*m);

        const int matOlive = addMat(*m, "grenade.olive", {0.13f, 0.18f, 0.10f, 1.0f}, 0.34f, 0.62f, 3, 4, 5);
        const int matSteel = addMat(*m, "grenade.steel", {0.26f, 0.28f, 0.31f, 1.0f}, 0.86f, 0.38f, 0, 1, 2);
        const int matBrass = addMat(*m, "grenade.brass", {0.82f, 0.64f, 0.22f, 1.0f}, 0.92f, 0.26f, 0, 1, 2);
        const int matBand  = addMat(*m, "grenade.band",  {0.78f, 0.64f, 0.12f, 1.0f}, 0.15f, 0.55f, -1, -1, -1);

        m->meshes.push_back({"grenade.body"}); // 0
        m->meshes.push_back({"grenade.pin"});  // 1

        appendSphere(*m, 0, matOlive, {0.0f, 0.0f, 0.0f}, 0.044f, 12, 18);
        appendBox(*m, 0, matBand,  {0.0f, 0.039f, 0.0f}, {0.036f, 0.007f, 0.036f}); // yellow explosive stencil collar
        appendBox(*m, 0, matSteel, {0.0f, 0.052f, 0.0f}, {0.022f, 0.024f, 0.022f}); // fuse assembly
        appendBox(*m, 0, matSteel, {0.032f, 0.026f, 0.0f}, {0.010f, 0.072f, 0.018f}); // safety spoon

        // Animated brass pull-ring on left side of fuse
        appendBox(*m, 1, matBrass, {-0.026f, 0.056f, 0.0f}, {0.024f, 0.005f, 0.005f});
        appendBox(*m, 1, matBrass, {-0.038f, 0.056f, 0.012f}, {0.005f, 0.022f, 0.005f});
        appendBox(*m, 1, matBrass, {-0.038f, 0.056f, -0.012f}, {0.005f, 0.022f, 0.005f});
        appendBox(*m, 1, matBrass, {-0.038f, 0.067f, 0.0f}, {0.005f, 0.005f, 0.026f});
        appendBox(*m, 1, matBrass, {-0.038f, 0.045f, 0.0f}, {0.005f, 0.005f, 0.026f});

        for (int ni = 0; ni < 2; ++ni) {
            render::Node n;
            n.name = m->meshes[static_cast<std::size_t>(ni)].name;
            n.mesh = ni;
            n.parent = (ni == 0) ? -1 : 0;
            n.runtimeMutable = true;
            m->nodes.push_back(n);
            if (ni > 0) m->nodes[0].children.push_back(ni);
        }

        if (finalizeAndUpload(device, *m)) {
            out.model = std::move(m);
        }
        return out;
    }

    // [5] Schism Precision Plasma Plane-Cutter (rotatable twin-prong emitter head + cyan plasma bar).
    static SlicerRigModel buildSlicer(gfx::Device& device) {
        SlicerRigModel out;
        auto m = std::make_unique<render::Model>();
        m->path = "armory/schism-slicer-pbr";
        addWeaponTextureSet(*m);

        const int matTitanium = addMat(*m, "slicer.titanium", {0.22f, 0.25f, 0.29f, 1.0f}, 0.85f, 0.34f, 0, 1, 2);
        const int matChassis  = addMat(*m, "slicer.chassis",  {0.06f, 0.07f, 0.09f, 1.0f}, 0.55f, 0.50f, 3, 4, 5);
        const int matAmber    = addMat(*m, "slicer.amber",    {0.85f, 0.52f, 0.08f, 1.0f}, 0.25f, 0.45f, -1, -1, -1);
        const int matPlasma   = addMat(*m, "slicer.plasma",   {0.25f, 0.94f, 1.00f, 1.0f}, 0.0f,  0.12f, -1, -1, -1, {0.14f, 0.88f, 1.00f}, 4.2f);

        m->meshes.push_back({"slicer.chassis"}); // 0
        m->meshes.push_back({"slicer.head"});    // 1

        // Industrial emitter chassis + capacitor core + caution stripe + grip
        appendBox(*m, 0, matChassis,  {0.0f,  0.002f, -0.04f}, {0.056f, 0.064f, 0.21f});
        appendBox(*m, 0, matTitanium, {0.0f,  0.036f, -0.05f}, {0.040f, 0.012f, 0.17f});
        appendBox(*m, 0, matAmber,    {-0.029f, 0.010f, -0.06f}, {0.004f, 0.014f, 0.12f});
        appendBox(*m, 0, matAmber,    { 0.029f, 0.010f, -0.06f}, {0.004f, 0.014f, 0.12f});
        appendCylinderZ(*m, 0, matPlasma, {0.0f, 0.014f, -0.09f}, 0.015f, 0.09f, 12, true);
        appendBox(*m, 0, matChassis,  {0.0f, -0.065f,  0.025f}, {0.034f, 0.090f, 0.042f});

        // Node 1: Rotating twin-prong emitter head (rotates around -Z to match cut plane roll angle!)
        appendCylinderZ(*m, 1, matTitanium, {0.0f, 0.012f, -0.175f}, 0.026f, 0.055f, 16, true);
        appendBox(*m, 1, matTitanium, {-0.058f, 0.012f, -0.255f}, {0.016f, 0.018f, 0.145f});
        appendBox(*m, 1, matTitanium, { 0.058f, 0.012f, -0.255f}, {0.016f, 0.018f, 0.145f});
        appendBox(*m, 1, matAmber,    {-0.067f, 0.012f, -0.280f}, {0.004f, 0.012f, 0.065f});
        appendBox(*m, 1, matAmber,    { 0.067f, 0.012f, -0.280f}, {0.004f, 0.012f, 0.065f});
        // Emissive horizontal plasma cutting arc bridging the prongs (visually tracks cut plane!)
        appendBox(*m, 1, matPlasma,   {0.0f, 0.012f, -0.312f}, {0.104f, 0.0045f, 0.008f});

        for (int ni = 0; ni < 2; ++ni) {
            render::Node n;
            n.name = m->meshes[static_cast<std::size_t>(ni)].name;
            n.mesh = ni;
            n.parent = (ni == 0) ? -1 : 0;
            n.runtimeMutable = true;
            m->nodes.push_back(n);
            if (ni > 0) m->nodes[0].children.push_back(ni);
        }

        if (finalizeAndUpload(device, *m)) {
            out.model = std::move(m);
        }
        return out;
    }

    // Optional external GLB override (--weapon-model) with dark parkerized steel PBR correction
    // and strict near-plane clearance so Tripo3D grey-clay assets never wash out or clip zNear.
    static ExternalWeaponOverride tryLoadExternalGlb(gfx::Device& device, const std::string& modelPath) {
        using namespace render;
        ExternalWeaponOverride out;
        std::error_code ec;
        if (modelPath.empty() || !std::filesystem::is_regular_file(modelPath, ec)) {
            return out;
        }
        auto readFile = [](const std::string& path, std::string& buf) -> bool {
            std::ifstream f(path, std::ios::binary);
            if (!f) return false;
            f.seekg(0, std::ios::end);
            const auto sz = f.tellg();
            if (sz < 0) return false;
            buf.resize(static_cast<std::size_t>(sz));
            f.seekg(0, std::ios::beg);
            if (sz > 0) f.read(buf.data(), sz);
            return static_cast<bool>(f);
        };
        try {
            std::vector<std::string> warnings;
            auto model = loadModel(modelPath, readFile, &warnings);
            if (!model || model->vertices.empty() || model->meshes.empty()) {
                return out;
            }
            for (auto& mat : model->materials) {
                mat.castShadow = false;
                // Correct pale chalky AI-generated albedo/plastic ORM into dark parkerized gunmetal.
                mat.baseColor = {
                    mat.baseColor.x * 0.28f,
                    mat.baseColor.y * 0.29f,
                    mat.baseColor.z * 0.32f,
                    mat.baseColor.w
                };
                mat.metallic = std::clamp(std::max(mat.metallic, 0.72f), 0.65f, 0.92f);
                mat.roughness = std::clamp(mat.roughness, 0.36f, 0.56f);
            }
            model->batching.autoLod = false;
            model->batching.mergeRigid = false;
            model->batching.allowGeometryPool = false;
            if (!uploadModel(device, *model)) {
                return out;
            }

            const float3 bmin = model->boundsMin;
            const float3 bmax = model->boundsMax;
            const float xSpan = std::max(0.01f, bmax.x - bmin.x);
            const float ySpan = std::max(0.01f, bmax.y - bmin.y);
            const float zSpan = std::max(0.01f, bmax.z - bmin.z);
            const bool alongX = xSpan > zSpan * 1.2f;
            const float mainSpan = alongX ? xSpan : zSpan;
            // Compact 0.66m normalized length keeps rear strictly behind z <= -0.18m (no zNear clip).
            const float targetLength = 0.66f;
            const float scale = targetLength / mainSpan;

            // Detect narrower vertical muzzle end vs taller grip/stock end so barrel always points along -Z.
            float negMinY = std::numeric_limits<float>::max();
            float negMaxY = std::numeric_limits<float>::lowest();
            float posMinY = std::numeric_limits<float>::max();
            float posMaxY = std::numeric_limits<float>::lowest();
            float negSumY = 0.0f;
            float posSumY = 0.0f;
            int negCount = 0;
            int posCount = 0;
            const float mainMin = alongX ? bmin.x : bmin.z;
            const float mainMax = alongX ? bmax.x : bmax.z;
            for (const auto& v : model->vertices) {
                const float coord = alongX ? v.pos.x : v.pos.z;
                if (coord < mainMin + mainSpan * 0.14f) {
                    negMinY = std::min(negMinY, v.pos.y);
                    negMaxY = std::max(negMaxY, v.pos.y);
                    negSumY += v.pos.y;
                    ++negCount;
                } else if (coord > mainMax - mainSpan * 0.14f) {
                    posMinY = std::min(posMinY, v.pos.y);
                    posMaxY = std::max(posMaxY, v.pos.y);
                    posSumY += v.pos.y;
                    ++posCount;
                }
            }
            const float negHeight = negCount > 0 ? (negMaxY - negMinY) : ySpan;
            const float posHeight = posCount > 0 ? (posMaxY - posMinY) : ySpan;
            const bool muzzleAtPosEnd = (posCount > 0 && posHeight < negHeight * 0.85f);
            const float muzzleRawY = muzzleAtPosEnd
                ? (posCount > 0 ? posSumY / float(posCount) : (bmin.y + bmax.y) * 0.5f)
                : (negCount > 0 ? negSumY / float(negCount) : (bmin.y + bmax.y) * 0.5f);

            const float3 center{
                (bmin.x + bmax.x) * 0.5f,
                bmin.y + ySpan * 0.52f,
                (bmin.z + bmax.z) * 0.5f
            };
            float yawOrient = 0.0f;
            if (alongX) {
                yawOrient = muzzleAtPosEnd ? 1.5707963f : -1.5707963f;
            } else if (muzzleAtPosEnd) {
                yawOrient = kPi;
            }
            out.normalizeXf =
                mat4::rotateY(yawOrient) *
                mat4::scale({scale, scale, scale}) *
                mat4::translate({-center.x, -center.y, -center.z});
            const float muzzleLocalY = (muzzleRawY - center.y) * scale + 0.006f;
            out.muzzleLocal = {0.0f, muzzleLocalY, -targetLength * 0.52f};
            out.model = std::move(model);
        } catch (const std::exception& ex) {
            std::cerr << "[anatomy-fps-spas] External weapon GLB fallback (" << ex.what() << ")\n";
            out.model.reset();
        }
        return out;
    }

    static render::Mesh buildMuzzleFlashMesh(gfx::Device& device) {
        using namespace render;
        MeshBuilder flash;
        flash.color(rgba(255, 244, 195, 255)).sphere({0.0f, 0.0f, -0.02f}, 0.024f, 6, 8);
        flash.color(rgba(255, 195, 72, 255)).box({0.0f, 0.0f, -0.085f}, {0.010f, 0.082f, 0.13f});
        flash.color(rgba(255, 195, 72, 255)).box({0.0f, 0.0f, -0.085f}, {0.082f, 0.010f, 0.13f});
        flash.color(rgba(255, 140, 38, 255))
            .transform(mat4::rotateZ(0.785398f))
            .box({0.0f, 0.0f, -0.072f}, {0.008f, 0.068f, 0.105f});
        flash.transform(mat4::rotateZ(-0.785398f))
            .box({0.0f, 0.0f, -0.072f}, {0.008f, 0.068f, 0.105f});
        return flash.upload(device);
    }

    static render::Mesh buildShellCasingMesh(gfx::Device& device) {
        using namespace render;
        MeshBuilder sh;
        sh.color(rgba(255, 255, 255, 255)).box({0.0f, 0.0f, 0.0f}, {0.014f, 0.014f, 0.048f});
        return sh.upload(device);
    }

    static render::Mesh buildSlicerLaserRibbonMesh(gfx::Device& device) {
        using namespace render;
        MeshBuilder beam;
        // Thin translucent laser cut-plane preview ribbon extending forward along -Z
        beam.color(rgba(70, 240, 255, 255)).box({0.0f, 0.0f, -1.65f}, {0.58f, 0.003f, 3.10f});
        beam.color(rgba(180, 252, 255, 255)).box({0.0f, 0.0f, -1.65f}, {0.010f, 0.005f, 3.12f});
        return beam.upload(device);
    }
};

} // namespace aiverse::demo::anatomy_fps
