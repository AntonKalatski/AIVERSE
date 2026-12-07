#pragma once
// Sculpted organic PBR-textured gore assets for the SPAS-12 anatomy demo:
//   - Raw torn muscle/fascia/blood PBR textures (albedo + tangent normal + metallicRoughness)
//   - Weathered bloody cortical bone + marrow PBR textures
//   - Ragged glossy venous blood-splatter pool model (AlphaMode::Mask + wet roughness)
//   - 3 noise-sculpted asymmetric torn flesh + snapped anatomical bone gib models (zero boxes!)
//   - Sculpted organic stump flesh collar, jagged snapped bone shaft, and curved exposed ribcage.

#include "engine/render/Model.h"
#include "engine/render/Renderer3D.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct GoreAssetSet {
    std::array<std::unique_ptr<render::Model>, 3> gibModels;
    std::unique_ptr<render::Model> stumpFleshModel;
    std::unique_ptr<render::Model> stumpBoneModel;
    std::unique_ptr<render::Model> exposedRibsModel;
    std::unique_ptr<render::Model> bloodPoolModel;
    std::unique_ptr<render::Model> bulletHoleModel;
    std::unique_ptr<render::Model> exitWoundModel;
    std::unique_ptr<render::Model> cavityPlugModel;

    void init(gfx::Device& device) {
        buildStumpFleshModel(device);
        buildStumpBoneModel(device);
        buildExposedRibsModel(device);
        buildBloodPoolModel(device);
        buildBulletHoleModel(device, false);
        buildBulletHoleModel(device, true);
        buildCavityPlugModel(device);
        for (int v = 0; v < 3; ++v) {
            buildGibModel(device, v);
        }
    }

    void shutdown(gfx::Device& device) {
        auto rel = [&](std::unique_ptr<render::Model>& m) {
            if (m) {
                render::releaseModel(device, *m);
                m.reset();
            }
        };
        for (auto& g : gibModels) {
            rel(g);
        }
        rel(stumpFleshModel);
        rel(stumpBoneModel);
        rel(exposedRibsModel);
        rel(bloodPoolModel);
        rel(bulletHoleModel);
        rel(exitWoundModel);
        rel(cavityPlugModel);
    }

private:
    static uint32_t hash2(int x, int y, uint32_t seed) noexcept {
        uint32_t h = static_cast<uint32_t>(x) * 374761393u +
                     static_cast<uint32_t>(y) * 668265263u + seed * 1442695041u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return h ^ (h >> 16);
    }

    static float valueNoise2(float x, float y, int period, uint32_t seed) noexcept {
        const float xf = std::floor(x);
        const float yf = std::floor(y);
        const float fx = x - xf;
        const float fy = y - yf;
        const float ux = fx * fx * (3.0f - 2.0f * fx);
        const float uy = fy * fy * (3.0f - 2.0f * fy);
        auto wrap = [&](int v) -> int {
            int r = v % period;
            return r < 0 ? r + period : r;
        };
        const int ix0 = wrap(static_cast<int>(xf));
        const int iy0 = wrap(static_cast<int>(yf));
        const int ix1 = wrap(ix0 + 1);
        const int iy1 = wrap(iy0 + 1);
        auto s = [&](int sx, int sy) -> float {
            return float(hash2(sx, sy, seed) & 0xFFFFu) / 65535.0f;
        };
        const float a = s(ix0, iy0);
        const float b = s(ix1, iy0);
        const float c = s(ix0, iy1);
        const float d = s(ix1, iy1);
        return (a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy;
    }

    static float fbmTile(float u, float v, int baseFreq, uint32_t seed) noexcept {
        float sum = 0.0f;
        float amp = 0.55f;
        float norm = 0.0f;
        int freq = baseFreq;
        for (int oct = 0; oct < 4; ++oct) {
            sum += amp * valueNoise2(u * float(freq), v * float(freq), freq, seed + static_cast<uint32_t>(oct) * 97u);
            norm += amp;
            amp *= 0.5f;
            freq *= 2;
        }
        return sum / std::max(1e-4f, norm);
    }

    static float organicNoise3(render::float3 p, uint32_t seed) noexcept {
        const float s0 = float(seed % 97u) * 0.37f;
        const float a = std::sin(p.x * 3.4f + s0) * std::cos(p.y * 2.9f - s0 * 0.7f) +
                        std::sin(p.z * 3.8f + p.x * 1.9f + s0 * 1.3f);
        const float b = std::sin(p.x * 7.1f - p.z * 5.6f + s0 * 2.1f) *
                        std::cos(p.y * 6.4f + p.x * 2.8f);
        const float c = std::cos(p.y * 11.3f + p.z * 9.2f - s0);
        return 0.52f * a + 0.32f * b + 0.16f * c;
    }

    static render::Image buildNormalFromHeight(const std::string& name,
                                               const std::vector<float>& h,
                                               int size,
                                               float strength) {
        render::Image img;
        img.name = name;
        img.width = size;
        img.height = size;
        img.rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u);
        auto sample = [&](int x, int y) -> float {
            const int wx = (x % size + size) % size;
            const int wy = (y % size + size) % size;
            return h[static_cast<std::size_t>(wy) * static_cast<std::size_t>(size) + static_cast<std::size_t>(wx)];
        };
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const float dx = (sample(x + 1, y) - sample(x - 1, y)) * strength;
                const float dy = (sample(x, y + 1) - sample(x, y - 1)) * strength;
                render::float3 n = render::normalize({-dx, -dy, 1.0f});
                const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                                         static_cast<std::size_t>(x)) * 4u;
                img.rgba[idx + 0] = static_cast<uint8_t>(std::clamp((n.x * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
                img.rgba[idx + 1] = static_cast<uint8_t>(std::clamp((n.y * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
                img.rgba[idx + 2] = static_cast<uint8_t>(std::clamp((n.z * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
                img.rgba[idx + 3] = 255u;
            }
        }
        return img;
    }

    static void addFleshAndBoneMaterials(render::Model& model, int& outFleshMat, int& outBoneMat, int& outMarrowMat) {
        using namespace render;
        constexpr int kSize = 256;

        // 1) Raw torn muscle/meat/fascia PBR texture set (albedo + normal + metallicRoughness)
        Image fleshAlbedo;
        fleshAlbedo.name = "gore.flesh.albedo";
        fleshAlbedo.width = kSize;
        fleshAlbedo.height = kSize;
        fleshAlbedo.rgba.resize(static_cast<std::size_t>(kSize) * static_cast<std::size_t>(kSize) * 4u);

        Image fleshMr;
        fleshMr.name = "gore.flesh.mr";
        fleshMr.width = kSize;
        fleshMr.height = kSize;
        fleshMr.rgba.resize(static_cast<std::size_t>(kSize) * static_cast<std::size_t>(kSize) * 4u);

        std::vector<float> fleshH(static_cast<std::size_t>(kSize) * static_cast<std::size_t>(kSize), 0.5f);
        for (int y = 0; y < kSize; ++y) {
            const float v = float(y) / float(kSize);
            for (int x = 0; x < kSize; ++x) {
                const float u = float(x) / float(kSize);
                const float warpX = fbmTile(u, v, 4, 17u) * 0.22f;
                const float warpY = fbmTile(u + 0.37f, v + 0.19f, 4, 31u) * 0.22f;
                const float fiber = fbmTile(u * 2.0f + warpX, v * 0.5f + warpY, 8, 53u);
                const float chunk = fbmTile(u + warpY, v + warpX, 5, 79u);
                const float vein = std::pow(std::clamp(1.0f - std::abs(fiber - 0.5f) * 4.5f, 0.0f, 1.0f), 2.0f);
                const float fascia = std::clamp((chunk - 0.67f) * 4.2f, 0.0f, 1.0f);
                const float pocket = std::clamp((0.36f - chunk) * 3.2f, 0.0f, 1.0f);

                // Deep dark venous crimson muscle base, arterial folds, subtle pale tendon/fat marbling
                float r = 0.26f + fiber * 0.20f - pocket * 0.14f + fascia * 0.28f;
                float g = 0.022f + fiber * 0.028f - pocket * 0.015f + fascia * 0.16f;
                float b = 0.024f + fiber * 0.025f - pocket * 0.015f + fascia * 0.13f;
                r *= (1.0f - vein * 0.38f);
                g *= (1.0f - vein * 0.45f);
                b *= (1.0f - vein * 0.45f);

                const float height = 0.45f * chunk + 0.40f * fiber + 0.15f * fascia - 0.22f * pocket;
                const std::size_t pIdx = static_cast<std::size_t>(y) * static_cast<std::size_t>(kSize) + static_cast<std::size_t>(x);
                fleshH[pIdx] = height;

                const std::size_t idx = pIdx * 4u;
                fleshAlbedo.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(r * 255.0f, 6.0f, 235.0f));
                fleshAlbedo.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(g * 255.0f, 2.0f, 185.0f));
                fleshAlbedo.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(b * 255.0f, 2.0f, 165.0f));
                fleshAlbedo.rgba[idx + 3] = 255u;

                // Wet glistening blood valleys (low roughness 0.14) vs fibrous fascia (0.38)
                const float rough = std::clamp(0.16f + fiber * 0.14f + fascia * 0.14f - pocket * 0.06f, 0.12f, 0.48f);
                fleshMr.rgba[idx + 0] = 255u;
                fleshMr.rgba[idx + 1] = static_cast<uint8_t>(rough * 255.0f);
                fleshMr.rgba[idx + 2] = 0u;
                fleshMr.rgba[idx + 3] = 255u;
            }
        }
        Image fleshNormal = buildNormalFromHeight("gore.flesh.normal", fleshH, kSize, 5.2f);

        // 2) Weathered bloody cortical ivory bone PBR texture set
        Image boneAlbedo;
        boneAlbedo.name = "gore.bone.albedo";
        boneAlbedo.width = kSize;
        boneAlbedo.height = kSize;
        boneAlbedo.rgba.resize(static_cast<std::size_t>(kSize) * static_cast<std::size_t>(kSize) * 4u);

        Image boneMr;
        boneMr.name = "gore.bone.mr";
        boneMr.width = kSize;
        boneMr.height = kSize;
        boneMr.rgba.resize(static_cast<std::size_t>(kSize) * static_cast<std::size_t>(kSize) * 4u);

        std::vector<float> boneH(static_cast<std::size_t>(kSize) * static_cast<std::size_t>(kSize), 0.5f);
        for (int y = 0; y < kSize; ++y) {
            const float v = float(y) / float(kSize);
            for (int x = 0; x < kSize; ++x) {
                const float u = float(x) / float(kSize);
                const float striation = fbmTile(u * 2.0f, v * 0.35f, 12, 131u);
                const float blotch = fbmTile(u, v, 5, 163u);
                // Blood pooling heavily near v=0 (flesh root) and streaking up fractures
                const float bloodMask = std::clamp((0.40f - v) * 2.4f + (blotch - 0.52f) * 1.15f, 0.0f, 1.0f);

                const float ivR = 0.80f + striation * 0.12f - blotch * 0.08f;
                const float ivG = 0.74f + striation * 0.11f - blotch * 0.10f;
                const float ivB = 0.61f + striation * 0.09f - blotch * 0.10f;

                const float r = ivR * (1.0f - bloodMask) + 0.28f * bloodMask;
                const float g = ivG * (1.0f - bloodMask) + 0.025f * bloodMask;
                const float b = ivB * (1.0f - bloodMask) + 0.025f * bloodMask;

                const std::size_t pIdx = static_cast<std::size_t>(y) * static_cast<std::size_t>(kSize) + static_cast<std::size_t>(x);
                boneH[pIdx] = striation * 0.65f + blotch * 0.35f;

                const std::size_t idx = pIdx * 4u;
                boneAlbedo.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(r * 255.0f, 12.0f, 248.0f));
                boneAlbedo.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(g * 255.0f, 4.0f, 238.0f));
                boneAlbedo.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(b * 255.0f, 4.0f, 220.0f));
                boneAlbedo.rgba[idx + 3] = 255u;

                const float rough = std::clamp(0.48f - bloodMask * 0.24f + striation * 0.10f, 0.18f, 0.66f);
                boneMr.rgba[idx + 0] = 255u;
                boneMr.rgba[idx + 1] = static_cast<uint8_t>(rough * 255.0f);
                boneMr.rgba[idx + 2] = 0u;
                boneMr.rgba[idx + 3] = 255u;
            }
        }
        Image boneNormal = buildNormalFromHeight("gore.bone.normal", boneH, kSize, 3.4f);

        const int fleshBaseIdx = static_cast<int>(model.images.size());
        model.images.push_back(std::move(fleshAlbedo));
        const int fleshNormIdx = static_cast<int>(model.images.size());
        model.images.push_back(std::move(fleshNormal));
        const int fleshMrIdx = static_cast<int>(model.images.size());
        model.images.push_back(std::move(fleshMr));

        const int boneBaseIdx = static_cast<int>(model.images.size());
        model.images.push_back(std::move(boneAlbedo));
        const int boneNormIdx = static_cast<int>(model.images.size());
        model.images.push_back(std::move(boneNormal));
        const int boneMrIdx = static_cast<int>(model.images.size());
        model.images.push_back(std::move(boneMr));

        Material fleshMat;
        fleshMat.name = "gore.flesh";
        fleshMat.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
        fleshMat.baseTex = fleshBaseIdx;
        fleshMat.normalTex = fleshNormIdx;
        fleshMat.normalScale = 1.15f;
        fleshMat.mrTex = fleshMrIdx;
        fleshMat.roughness = 1.0f;
        fleshMat.metallic = 0.0f;
        fleshMat.sssStrength = 0.22f;
        fleshMat.sssColor = {0.55f, 0.04f, 0.03f};
        outFleshMat = static_cast<int>(model.materials.size());
        model.materials.push_back(fleshMat);

        Material boneMat;
        boneMat.name = "gore.bone";
        boneMat.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
        boneMat.baseTex = boneBaseIdx;
        boneMat.normalTex = boneNormIdx;
        boneMat.normalScale = 0.95f;
        boneMat.mrTex = boneMrIdx;
        boneMat.roughness = 1.0f;
        boneMat.metallic = 0.0f;
        outBoneMat = static_cast<int>(model.materials.size());
        model.materials.push_back(boneMat);

        Material marrowMat;
        marrowMat.name = "gore.marrow";
        marrowMat.baseColor = {0.14f, 0.008f, 0.009f, 1.0f};
        marrowMat.baseTex = fleshBaseIdx;
        marrowMat.normalTex = fleshNormIdx;
        marrowMat.roughness = 0.20f;
        marrowMat.metallic = 0.0f;
        outMarrowMat = static_cast<int>(model.materials.size());
        model.materials.push_back(marrowMat);
    }

    static void recomputeSmoothNormalsAndTangents(render::Model& model,
                                                  uint32_t firstVertex,
                                                  uint32_t vertexCount,
                                                  uint32_t firstIndex,
                                                  uint32_t indexCount) {
        using namespace render;
        for (uint32_t v = firstVertex; v < firstVertex + vertexCount; ++v) {
            model.vertices[v].nrm = {0.0f, 0.0f, 0.0f};
        }
        for (uint32_t i = firstIndex; i + 2 < firstIndex + indexCount; i += 3) {
            const uint32_t i0 = model.indices[i + 0];
            const uint32_t i1 = model.indices[i + 1];
            const uint32_t i2 = model.indices[i + 2];
            const float3 p0 = model.vertices[i0].pos;
            const float3 p1 = model.vertices[i1].pos;
            const float3 p2 = model.vertices[i2].pos;
            const float3 fn = cross(p1 - p0, p2 - p0);
            model.vertices[i0].nrm += fn;
            model.vertices[i1].nrm += fn;
            model.vertices[i2].nrm += fn;
        }
        for (uint32_t v = firstVertex; v < firstVertex + vertexCount; ++v) {
            float3 n = model.vertices[v].nrm;
            const float len = length(n);
            n = (len > 1e-5f) ? (n * (1.0f / len)) : float3{0.0f, 1.0f, 0.0f};
            model.vertices[v].nrm = n;
            const float3 upRef = std::abs(n.y) < 0.9f ? float3{0.0f, 1.0f, 0.0f} : float3{1.0f, 0.0f, 0.0f};
            const float3 t = normalize(cross(upRef, n));
            model.vertices[v].tangent = {t.x, t.y, t.z, 1.0f};
        }
    }

    static void appendSculptedOrganicBlob(render::Model& model,
                                          int materialIndex,
                                          render::float3 center,
                                          render::float3 radii,
                                          uint32_t seed,
                                          int rings = 12,
                                          int segs = 16,
                                          float irregularity = 0.34f,
                                          float flattenBottom = 0.0f) {
        using namespace render;
        const uint32_t firstVertex = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstIndex = static_cast<uint32_t>(model.indices.size());
        constexpr float kPi = 3.14159265359f;

        for (int r = 0; r <= rings; ++r) {
            const float vf = float(r) / float(rings);
            const float phi = vf * kPi;
            const float sinP = std::sin(phi);
            const float cosP = std::cos(phi);
            for (int s = 0; s <= segs; ++s) {
                const float uf = float(s) / float(segs);
                const float theta = uf * 2.0f * kPi;
                const float3 dir{sinP * std::cos(theta), cosP, sinP * std::sin(theta)};
                const float n = organicNoise3(dir, seed);
                const float disp = 1.0f + irregularity * n;
                float3 local{
                    dir.x * radii.x * disp,
                    dir.y * radii.y * disp,
                    dir.z * radii.z * disp
                };
                if (flattenBottom > 0.0f && local.y < -radii.y * (1.0f - flattenBottom)) {
                    local.y = -radii.y * (1.0f - flattenBottom) + (local.y + radii.y * (1.0f - flattenBottom)) * 0.25f;
                }
                ModelVertex mv;
                mv.pos = center + local;
                mv.nrm = dir;
                mv.uv = {uf * 2.0f, vf * 2.0f};
                mv.color = 0xffffffffu;
                model.vertices.push_back(mv);
            }
        }
        const int stride = segs + 1;
        for (int r = 0; r < rings; ++r) {
            for (int s = 0; s < segs; ++s) {
                const uint32_t a = firstVertex + static_cast<uint32_t>(r * stride + s);
                const uint32_t b = a + static_cast<uint32_t>(stride);
                const uint32_t c = b + 1u;
                const uint32_t d = a + 1u;
                model.indices.push_back(a);
                model.indices.push_back(b);
                model.indices.push_back(d);
                model.indices.push_back(d);
                model.indices.push_back(b);
                model.indices.push_back(c);
            }
        }
        const uint32_t vCount = static_cast<uint32_t>(model.vertices.size()) - firstVertex;
        const uint32_t iCount = static_cast<uint32_t>(model.indices.size()) - firstIndex;
        recomputeSmoothNormalsAndTangents(model, firstVertex, vCount, firstIndex, iCount);

        Primitive prim;
        prim.material = materialIndex;
        prim.firstVertex = firstVertex;
        prim.vertexCount = vCount;
        prim.firstIndex = firstIndex;
        prim.indexCount = iCount;
        model.meshes[0].primitives.push_back(prim);
    }

    // Builds an anatomically contoured bone shaft: flared base condyle, waisted shaft,
    // jagged splintered fracture tip, and recessed dark marrow core.
    static void appendSnappedBone(render::Model& model,
                                  int boneMatIdx,
                                  int marrowMatIdx,
                                  render::float3 base,
                                  render::float3 dir,
                                  float lengthMeters,
                                  float radius,
                                  uint32_t seed) {
        using namespace render;
        const float3 axis = normalize(dir);
        const float3 ref = std::abs(axis.y) < 0.9f ? float3{0, 1, 0} : float3{1, 0, 0};
        const float3 uAxis = normalize(cross(ref, axis));
        const float3 vAxis = cross(axis, uAxis);

        constexpr int kRings = 10;
        constexpr int kSegs = 14;
        constexpr float kTwoPi = 6.283185307f;

        const uint32_t firstVertex = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstIndex = static_cast<uint32_t>(model.indices.size());

        std::vector<float3> tipRing(static_cast<std::size_t>(kSegs + 1));
        for (int r = 0; r <= kRings; ++r) {
            const float t = float(r) / float(kRings);
            // Anatomical waisted contour: flared at base (t=0), slender mid-shaft, slight bevel at break
            const float profile = 1.24f * std::exp(-t * 5.0f) + 0.78f + 0.14f * t;
            const float bend = std::sin(t * 3.14159f) * radius * 0.35f;
            for (int s = 0; s <= kSegs; ++s) {
                const float uf = float(s) / float(kSegs);
                const float ang = uf * kTwoPi;
                const float cs = std::cos(ang);
                const float sn = std::sin(ang);
                // Asymmetric jagged oblique fracture height near the snapped tip (t -> 1)
                const float splin = 0.24f * std::sin(ang * 2.0f + float(seed) * 0.7f) +
                                    0.14f * std::cos(ang * 3.0f - float(seed) * 1.1f) +
                                    0.09f * std::sin(ang * 5.0f + float(seed));
                const float zLen = lengthMeters * (t + (t * t * t) * splin);
                const float radJitter = 1.0f + 0.10f * std::sin(ang * 3.0f + t * 4.0f + float(seed));
                const float rad = radius * profile * radJitter * (t > 0.92f ? 0.88f : 1.0f);
                const float3 radial = uAxis * (cs * rad) + vAxis * (sn * rad);
                const float3 p = base + axis * zLen + uAxis * bend + radial;
                ModelVertex mv;
                mv.pos = p;
                mv.nrm = normalize(radial);
                mv.uv = {uf, t};
                mv.color = 0xffffffffu;
                model.vertices.push_back(mv);
                if (r == kRings) {
                    tipRing[static_cast<std::size_t>(s)] = p;
                }
            }
        }
        const int stride = kSegs + 1;
        for (int r = 0; r < kRings; ++r) {
            for (int s = 0; s < kSegs; ++s) {
                const uint32_t a = firstVertex + static_cast<uint32_t>(r * stride + s);
                const uint32_t b = a + static_cast<uint32_t>(stride);
                const uint32_t c = b + 1u;
                const uint32_t d = a + 1u;
                model.indices.push_back(a);
                model.indices.push_back(b);
                model.indices.push_back(d);
                model.indices.push_back(d);
                model.indices.push_back(b);
                model.indices.push_back(c);
            }
        }
        const uint32_t vCount = static_cast<uint32_t>(model.vertices.size()) - firstVertex;
        const uint32_t iCount = static_cast<uint32_t>(model.indices.size()) - firstIndex;
        recomputeSmoothNormalsAndTangents(model, firstVertex, vCount, firstIndex, iCount);

        Primitive bonePrim;
        bonePrim.material = boneMatIdx;
        bonePrim.firstVertex = firstVertex;
        bonePrim.vertexCount = vCount;
        bonePrim.firstIndex = firstIndex;
        bonePrim.indexCount = iCount;
        model.meshes[0].primitives.push_back(bonePrim);

        // Recessed dark crimson marrow cap inside the snapped tip
        const uint32_t mFirstV = static_cast<uint32_t>(model.vertices.size());
        const uint32_t mFirstI = static_cast<uint32_t>(model.indices.size());
        ModelVertex centerV;
        centerV.pos = base + axis * (lengthMeters * 0.90f);
        centerV.nrm = axis;
        centerV.uv = {0.5f, 0.5f};
        centerV.tangent = {uAxis.x, uAxis.y, uAxis.z, 1.0f};
        model.vertices.push_back(centerV);
        for (int s = 0; s <= kSegs; ++s) {
            ModelVertex rv;
            rv.pos = tipRing[static_cast<std::size_t>(s)];
            rv.nrm = axis;
            rv.uv = {float(s) / float(kSegs), 1.0f};
            rv.tangent = {uAxis.x, uAxis.y, uAxis.z, 1.0f};
            model.vertices.push_back(rv);
        }
        for (int s = 0; s < kSegs; ++s) {
            model.indices.push_back(mFirstV);
            model.indices.push_back(mFirstV + 1u + static_cast<uint32_t>(s));
            model.indices.push_back(mFirstV + 2u + static_cast<uint32_t>(s));
        }
        Primitive marrowPrim;
        marrowPrim.material = marrowMatIdx;
        marrowPrim.firstVertex = mFirstV;
        marrowPrim.vertexCount = static_cast<uint32_t>(model.vertices.size()) - mFirstV;
        marrowPrim.firstIndex = mFirstI;
        marrowPrim.indexCount = static_cast<uint32_t>(model.indices.size()) - mFirstI;
        model.meshes[0].primitives.push_back(marrowPrim);
    }

    static void appendCurvedRib(render::Model& model,
                                int boneMatIdx,
                                render::float3 origin,
                                float sideSign,
                                float arcRadius,
                                float spanRad,
                                float thickY,
                                float thickZ) {
        using namespace render;
        constexpr int kSteps = 10;
        constexpr int kSides = 8;
        constexpr float kTwoPi = 6.283185307f;
        const uint32_t firstVertex = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstIndex = static_cast<uint32_t>(model.indices.size());

        for (int i = 0; i <= kSteps; ++i) {
            const float t = float(i) / float(kSteps);
            const float a = t * spanRad;
            // Rib curves horizontally outward from sternum and wraps back around the chest wall
            const float3 p{
                origin.x + sideSign * std::sin(a) * arcRadius,
                origin.y - t * 0.014f,
                origin.z + (std::cos(a) - 1.0f) * arcRadius * 0.72f
            };
            const float3 tanDir = normalize({
                sideSign * std::cos(a) * arcRadius,
                -0.014f,
                -std::sin(a) * arcRadius * 0.72f
            });
            const float3 up{0.0f, 1.0f, 0.0f};
            const float3 out = normalize(cross(tanDir, up) * sideSign);
            const float taper = 1.0f - t * 0.35f;
            for (int s = 0; s <= kSides; ++s) {
                const float uf = float(s) / float(kSides);
                const float ang = uf * kTwoPi;
                const float3 offset = up * (std::sin(ang) * thickY * taper) + out * (std::cos(ang) * thickZ * taper);
                ModelVertex mv;
                mv.pos = p + offset;
                mv.nrm = normalize(offset);
                mv.uv = {uf, t};
                mv.color = 0xffffffffu;
                model.vertices.push_back(mv);
            }
        }
        const int stride = kSides + 1;
        for (int i = 0; i < kSteps; ++i) {
            for (int s = 0; s < kSides; ++s) {
                const uint32_t a = firstVertex + static_cast<uint32_t>(i * stride + s);
                const uint32_t b = a + static_cast<uint32_t>(stride);
                const uint32_t c = b + 1u;
                const uint32_t d = a + 1u;
                model.indices.push_back(a);
                model.indices.push_back(b);
                model.indices.push_back(d);
                model.indices.push_back(d);
                model.indices.push_back(b);
                model.indices.push_back(c);
            }
        }
        const uint32_t vCount = static_cast<uint32_t>(model.vertices.size()) - firstVertex;
        const uint32_t iCount = static_cast<uint32_t>(model.indices.size()) - firstIndex;
        recomputeSmoothNormalsAndTangents(model, firstVertex, vCount, firstIndex, iCount);

        Primitive prim;
        prim.material = boneMatIdx;
        prim.firstVertex = firstVertex;
        prim.vertexCount = vCount;
        prim.firstIndex = firstIndex;
        prim.indexCount = iCount;
        model.meshes[0].primitives.push_back(prim);
    }

    static std::unique_ptr<render::Model> finalizeSingleNodeModel(gfx::Device& device,
                                                                  std::unique_ptr<render::Model> model) {
        render::Node root;
        root.name = model->path;
        root.mesh = 0;
        model->nodes.push_back(root);
        model->finalize();
        if (!render::uploadModel(device, *model)) {
            return nullptr;
        }
        return model;
    }

    void buildStumpFleshModel(gfx::Device& device) {
        auto m = std::make_unique<render::Model>();
        m->path = "gore/stump_flesh";
        m->batching.autoLod = false;
        m->meshes.push_back({"stump_flesh"});
        int fleshMat = 0, boneMat = 0, marrowMat = 0;
        addFleshAndBoneMaterials(*m, fleshMat, boneMat, marrowMat);
        appendSculptedOrganicBlob(*m, fleshMat, {0.0f, 0.0f, 0.0f}, {1.05f, 0.72f, 1.05f}, 11u, 12, 16, 0.30f);
        appendSculptedOrganicBlob(*m, fleshMat, {0.42f, -0.18f, 0.28f}, {0.58f, 0.48f, 0.52f}, 27u, 8, 12, 0.36f);
        appendSculptedOrganicBlob(*m, fleshMat, {-0.40f, -0.15f, -0.32f}, {0.54f, 0.46f, 0.55f}, 43u, 8, 12, 0.36f);
        stumpFleshModel = finalizeSingleNodeModel(device, std::move(m));
    }

    void buildStumpBoneModel(gfx::Device& device) {
        auto m = std::make_unique<render::Model>();
        m->path = "gore/stump_bone";
        m->batching.autoLod = false;
        m->meshes.push_back({"stump_bone"});
        int fleshMat = 0, boneMat = 0, marrowMat = 0;
        addFleshAndBoneMaterials(*m, fleshMat, boneMat, marrowMat);
        appendSnappedBone(*m, boneMat, marrowMat, {0.0f, -0.45f, 0.0f}, {0.05f, 1.0f, -0.04f}, 1.05f, 0.44f, 71u);
        stumpBoneModel = finalizeSingleNodeModel(device, std::move(m));
    }

    void buildExposedRibsModel(gfx::Device& device) {
        auto m = std::make_unique<render::Model>();
        m->path = "gore/exposed_ribs";
        m->batching.autoLod = false;
        m->meshes.push_back({"exposed_ribs"});
        int fleshMat = 0, boneMat = 0, marrowMat = 0;
        addFleshAndBoneMaterials(*m, fleshMat, boneMat, marrowMat);

        // Deep dark torn-muscle chest cavity bed
        appendSculptedOrganicBlob(*m, marrowMat, {0.0f, 0.01f, -0.020f}, {0.115f, 0.105f, 0.042f}, 103u, 10, 14, 0.25f);
        appendSculptedOrganicBlob(*m, fleshMat, {-0.072f, 0.045f, -0.008f}, {0.055f, 0.050f, 0.028f}, 119u, 8, 12, 0.35f);
        appendSculptedOrganicBlob(*m, fleshMat, {0.074f, -0.032f, -0.008f}, {0.052f, 0.048f, 0.028f}, 137u, 8, 12, 0.35f);
        appendSculptedOrganicBlob(*m, fleshMat, {-0.055f, -0.058f, -0.010f}, {0.048f, 0.044f, 0.026f}, 149u, 8, 12, 0.35f);
        appendSculptedOrganicBlob(*m, fleshMat, {0.058f, 0.056f, -0.010f}, {0.048f, 0.044f, 0.026f}, 163u, 8, 12, 0.35f);

        // Splintered central sternum + 4 pairs of anatomically curved broken ribs
        appendSnappedBone(*m, boneMat, marrowMat, {0.0f, -0.068f, 0.016f}, {0.02f, 1.0f, 0.04f}, 0.145f, 0.014f, 181u);
        const float ribY[4] = {0.068f, 0.024f, -0.020f, -0.060f};
        const float spanL[4] = {0.95f, 1.12f, 0.86f, 0.72f};
        const float spanR[4] = {0.88f, 1.04f, 0.98f, 0.66f};
        for (int r = 0; r < 4; ++r) {
            appendCurvedRib(*m, boneMat, {-0.010f, ribY[r], 0.022f}, -1.0f, 0.115f, spanL[r], 0.0075f, 0.0055f);
            appendCurvedRib(*m, boneMat, { 0.010f, ribY[r] - 0.004f, 0.022f}, 1.0f, 0.115f, spanR[r], 0.0075f, 0.0055f);
        }
        exposedRibsModel = finalizeSingleNodeModel(device, std::move(m));
    }

    void buildGibModel(gfx::Device& device, int variant) {
        auto m = std::make_unique<render::Model>();
        m->path = "gore/gib_" + std::to_string(variant);
        m->batching.autoLod = false;
        m->meshes.push_back({"gib_" + std::to_string(variant)});
        int fleshMat = 0, boneMat = 0, marrowMat = 0;
        addFleshAndBoneMaterials(*m, fleshMat, boneMat, marrowMat);

        if (variant == 0) {
            // Torn muscle mass with an angled fractured long-bone protruding from the meat
            appendSculptedOrganicBlob(*m, fleshMat, {0.0f, 0.0f, 0.0f}, {0.92f, 0.64f, 1.08f}, 211u, 12, 16, 0.36f, 0.25f);
            appendSculptedOrganicBlob(*m, marrowMat, {-0.38f, 0.12f, -0.34f}, {0.48f, 0.42f, 0.52f}, 227u, 8, 12, 0.38f);
            appendSnappedBone(*m, boneMat, marrowMat, {0.10f, -0.08f, 0.12f}, {0.45f, 0.35f, 0.82f}, 1.55f, 0.22f, 239u);
        } else if (variant == 1) {
            // Shredded tendon & organ clump with two jagged snapped rib splinters
            appendSculptedOrganicBlob(*m, fleshMat, {0.0f, 0.02f, 0.0f}, {1.05f, 0.58f, 0.86f}, 307u, 12, 16, 0.38f, 0.25f);
            appendSculptedOrganicBlob(*m, fleshMat, {0.46f, -0.06f, 0.30f}, {0.55f, 0.44f, 0.52f}, 317u, 8, 12, 0.40f);
            appendCurvedRib(*m, boneMat, {-0.25f, 0.18f, 0.10f}, 1.0f, 1.10f, 1.05f, 0.11f, 0.08f);
            appendSnappedBone(*m, boneMat, marrowMat, {-0.18f, -0.05f, -0.15f}, {-0.65f, 0.45f, -0.60f}, 1.25f, 0.18f, 331u);
        } else {
            // Heavy ragged torso/thigh meat chunk with exposed dark tissue fold + broken knuckle end
            appendSculptedOrganicBlob(*m, fleshMat, {0.0f, 0.0f, 0.0f}, {0.88f, 0.68f, 0.96f}, 401u, 12, 16, 0.35f, 0.22f);
            appendSculptedOrganicBlob(*m, marrowMat, {0.36f, 0.16f, -0.22f}, {0.50f, 0.46f, 0.48f}, 419u, 8, 12, 0.38f);
            appendSnappedBone(*m, boneMat, marrowMat, {-0.08f, 0.0f, 0.05f}, {-0.25f, 0.85f, 0.45f}, 1.38f, 0.24f, 433u);
        }
        gibModels[static_cast<std::size_t>(variant)] = finalizeSingleNodeModel(device, std::move(m));
    }

    void buildBloodPoolModel(gfx::Device& device) {
        using namespace render;
        constexpr int kSize = 256;
        auto m = std::make_unique<Model>();
        m->path = "gore/blood_pool";
        m->batching.autoLod = false;
        m->meshes.push_back({"blood_pool"});

        Image albedo;
        albedo.name = "gore.pool.albedo";
        albedo.width = kSize;
        albedo.height = kSize;
        albedo.repeat = false;
        albedo.rgba.resize(static_cast<std::size_t>(kSize) * static_cast<std::size_t>(kSize) * 4u);

        std::vector<float> poolH(static_cast<std::size_t>(kSize) * static_cast<std::size_t>(kSize), 0.0f);
        struct Droplet { float cx, cy, r; };
        const Droplet drops[7] = {
            { 0.52f,  0.34f, 0.085f},
            {-0.56f,  0.22f, 0.068f},
            { 0.28f, -0.58f, 0.072f},
            {-0.38f, -0.48f, 0.055f},
            { 0.64f, -0.18f, 0.048f},
            {-0.14f,  0.65f, 0.052f},
            {-0.64f, -0.12f, 0.042f}
        };

        for (int y = 0; y < kSize; ++y) {
            const float ny = (float(y) / float(kSize - 1)) * 2.0f - 1.0f;
            for (int x = 0; x < kSize; ++x) {
                const float nx = (float(x) / float(kSize - 1)) * 2.0f - 1.0f;
                const float dist = std::hypot(nx, ny);
                const float ang = std::atan2(ny, nx);
                const float n1 = fbmTile(nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, 6, 509u);
                const float lobe = 0.58f +
                                   0.13f * std::sin(ang * 3.0f + 0.6f) +
                                   0.09f * std::cos(ang * 5.0f - 1.1f) +
                                   0.06f * std::sin(ang * 7.0f + 2.2f) +
                                   (n1 - 0.5f) * 0.28f;
                float coverage = std::clamp((lobe - dist) * 9.0f + 0.5f, 0.0f, 1.0f);
                for (const auto& d : drops) {
                    const float dd = std::hypot(nx - d.cx, ny - d.cy);
                    const float dc = std::clamp((d.r + (n1 - 0.5f) * 0.03f - dd) * 18.0f + 0.5f, 0.0f, 1.0f);
                    coverage = std::max(coverage, dc);
                }

                // Deep rich venous crimson blood puddle (readable dark crimson on bright concrete)
                const float edgeBand = std::clamp(1.0f - dist / std::max(0.15f, lobe), 0.0f, 1.0f);
                const float r = 0.56f - edgeBand * 0.18f + (n1 - 0.5f) * 0.06f;
                const float g = 0.025f - edgeBand * 0.012f;
                const float b = 0.028f - edgeBand * 0.014f;

                const std::size_t pIdx = static_cast<std::size_t>(y) * static_cast<std::size_t>(kSize) + static_cast<std::size_t>(x);
                poolH[pIdx] = coverage * (0.65f + 0.35f * edgeBand) + n1 * 0.08f * coverage;

                const std::size_t idx = pIdx * 4u;
                albedo.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(r * 255.0f, 68.0f, 168.0f));
                albedo.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(g * 255.0f, 3.0f, 18.0f));
                albedo.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(b * 255.0f, 4.0f, 20.0f));
                albedo.rgba[idx + 3] = static_cast<uint8_t>(std::clamp(coverage * 255.0f, 0.0f, 255.0f));
            }
        }
        Image norm = buildNormalFromHeight("gore.pool.normal", poolH, kSize, 2.2f);
        norm.repeat = false;

        m->images.push_back(std::move(albedo));
        m->images.push_back(std::move(norm));

        Material mat;
        mat.name = "gore.blood_pool";
        mat.baseColor = {0.28f, 0.014f, 0.016f, 1.0f};
        mat.baseTex = 0;
        mat.roughness = 0.62f;
        mat.metallic = 0.0f;
        mat.alpha = AlphaMode::Mask;
        mat.alphaCutoff = 0.42f;
        mat.doubleSided = true;
        mat.castShadow = false;
        mat.receiveShadow = true;
        m->materials.push_back(mat);

        const float3 corners[4] = {{-1.0f, 0.0f, -1.0f}, {-1.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 1.0f}, {1.0f, 0.0f, -1.0f}};
        const float2 uvs[4] = {{0.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}};
        for (int i = 0; i < 4; ++i) {
            ModelVertex mv;
            mv.pos = corners[i];
            mv.nrm = {0.0f, 1.0f, 0.0f};
            mv.uv = uvs[i];
            mv.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
            mv.color = 0xffffffffu;
            m->vertices.push_back(mv);
        }
        m->indices = {0, 1, 2, 0, 2, 3};
        Primitive prim;
        prim.material = 0;
        prim.firstVertex = 0;
        prim.vertexCount = 4;
        prim.firstIndex = 0;
        prim.indexCount = 6;
        m->meshes[0].primitives.push_back(prim);

        bloodPoolModel = finalizeSingleNodeModel(device, std::move(m));
    }

    // Builds an anatomically crisp entry or exit bullet-wound decal patch in the XY plane (+Z normal),
    // with recessed concave center shading, torn darkened rim, subtle soaked blood halo, and AlphaMode::Mask.
    void buildBulletHoleModel(gfx::Device& device, bool isExit) {
        using namespace render;
        constexpr int kSize = 256;
        auto m = std::make_unique<Model>();
        m->path = isExit ? "gore/exit_wound" : "gore/bullet_hole";
        m->batching.autoLod = false;
        m->meshes.push_back({isExit ? "exit_wound" : "bullet_hole"});

        Image albedo;
        albedo.name = isExit ? "gore.exit.albedo" : "gore.hole.albedo";
        albedo.width = kSize;
        albedo.height = kSize;
        albedo.repeat = false;
        albedo.rgba.resize(static_cast<std::size_t>(kSize) * static_cast<std::size_t>(kSize) * 4u);

        Image mr;
        mr.name = isExit ? "gore.exit.mr" : "gore.hole.mr";
        mr.width = kSize;
        mr.height = kSize;
        mr.repeat = false;
        mr.rgba.resize(static_cast<std::size_t>(kSize) * static_cast<std::size_t>(kSize) * 4u);

        std::vector<float> hMap(static_cast<std::size_t>(kSize) * static_cast<std::size_t>(kSize), 0.5f);
        const uint32_t seed = isExit ? 911u : 613u;

        for (int y = 0; y < kSize; ++y) {
            const float ny = (float(y) / float(kSize - 1)) * 2.0f - 1.0f;
            for (int x = 0; x < kSize; ++x) {
                const float nx = (float(x) / float(kSize - 1)) * 2.0f - 1.0f;
                const float dist = std::hypot(nx, ny);
                const float ang = std::atan2(ny, nx);
                const float n1 = fbmTile(nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, 8, seed);
                const float n2 = fbmTile(nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, 16, seed + 41u);

                // Neat round bullet hole for entry; slightly ragged stellate tear for exit.
                const float jag = isExit
                    ? (0.14f * std::sin(ang * 5.0f + 0.7f) + 0.10f * std::cos(ang * 7.0f - 1.1f) + (n1 - 0.5f) * 0.24f)
                    : (0.04f * std::sin(ang * 4.0f + 0.3f) + (n1 - 0.5f) * 0.10f);
                const float outerR = (isExit ? 0.78f : 0.72f) + jag;
                const float coreR = (isExit ? 0.36f : 0.30f) + jag * 0.45f;
                const float rimR = (isExit ? 0.56f : 0.46f) + jag * 0.65f;

                const float coverage = std::clamp((outerR - dist) * 10.0f + 0.5f, 0.0f, 1.0f);
                const float insideCore = std::clamp((coreR - dist) * 14.0f + 0.5f, 0.0f, 1.0f);
                const float insideRim = std::clamp((rimR - dist) * 10.0f + 0.5f, 0.0f, 1.0f) * (1.0f - insideCore);
                const float halo = std::clamp((outerR - dist) / std::max(0.08f, outerR - rimR), 0.0f, 1.0f);

                // Deep almost-black arterial tunnel in the center, bruised crimson rim, damp blood stain edge.
                float r = 0.26f * halo + 0.22f * insideRim - 0.18f * insideCore + (n2 - 0.5f) * 0.05f;
                float g = 0.016f * halo + 0.014f * insideRim - 0.012f * insideCore;
                float b = 0.018f * halo + 0.014f * insideRim - 0.012f * insideCore;
                if (insideCore > 0.5f) {
                    r = 0.025f + (1.0f - insideCore) * 0.06f;
                    g = 0.004f;
                    b = 0.005f;
                }

                // Concave crater heightmap so lighting highlights the torn lip and darkens the cavity.
                const float craterH = 0.55f - 0.48f * insideCore + 0.16f * insideRim + (n2 - 0.5f) * 0.08f;
                const std::size_t pIdx = static_cast<std::size_t>(y) * static_cast<std::size_t>(kSize) + static_cast<std::size_t>(x);
                hMap[pIdx] = craterH;

                const std::size_t idx = pIdx * 4u;
                albedo.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(r * 255.0f, 4.0f, 175.0f));
                albedo.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(g * 255.0f, 1.0f, 38.0f));
                albedo.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(b * 255.0f, 1.0f, 38.0f));
                albedo.rgba[idx + 3] = static_cast<uint8_t>(std::clamp(coverage * 255.0f, 0.0f, 255.0f));

                const float rough = std::clamp(0.18f + (1.0f - insideRim) * 0.16f + insideCore * 0.30f, 0.14f, 0.65f);
                mr.rgba[idx + 0] = 255u;
                mr.rgba[idx + 1] = static_cast<uint8_t>(rough * 255.0f);
                mr.rgba[idx + 2] = 0u;
                mr.rgba[idx + 3] = 255u;
            }
        }
        Image norm = buildNormalFromHeight(isExit ? "gore.exit.normal" : "gore.hole.normal", hMap, kSize, 4.2f);
        norm.repeat = false;

        m->images.push_back(std::move(albedo));
        m->images.push_back(std::move(norm));
        m->images.push_back(std::move(mr));

        Material mat;
        mat.name = isExit ? "gore.exit_wound" : "gore.bullet_hole";
        mat.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
        mat.baseTex = 0;
        mat.normalTex = 1;
        mat.normalScale = 1.25f;
        mat.mrTex = 2;
        mat.roughness = 1.0f;
        mat.metallic = 0.0f;
        mat.alpha = AlphaMode::Mask;
        mat.alphaCutoff = 0.45f;
        mat.doubleSided = true;
        mat.castShadow = false;
        mat.receiveShadow = true;
        m->materials.push_back(mat);

        // Slightly cupped 3x3 grid patch in XY (+Z outward) so the center recedes naturally into the body.
        constexpr int kN = 4;
        for (int iy = 0; iy <= kN; ++iy) {
            const float v = float(iy) / float(kN);
            const float py = v * 2.0f - 1.0f;
            for (int ix = 0; ix <= kN; ++ix) {
                const float u = float(ix) / float(kN);
                const float px = u * 2.0f - 1.0f;
                const float r2 = std::min(1.0f, px * px + py * py);
                const float pz = -0.22f * (1.0f - r2);
                ModelVertex mv;
                mv.pos = {px, py, pz};
                mv.nrm = {0.0f, 0.0f, 1.0f};
                mv.uv = {u, v};
                mv.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
                mv.color = 0xffffffffu;
                m->vertices.push_back(mv);
            }
        }
        const int stride = kN + 1;
        for (int iy = 0; iy < kN; ++iy) {
            for (int ix = 0; ix < kN; ++ix) {
                const uint32_t a = static_cast<uint32_t>(iy * stride + ix);
                const uint32_t b = a + 1u;
                const uint32_t c = a + static_cast<uint32_t>(stride);
                const uint32_t d = c + 1u;
                m->indices.push_back(a); m->indices.push_back(b); m->indices.push_back(d);
                m->indices.push_back(a); m->indices.push_back(d); m->indices.push_back(c);
            }
        }
        recomputeSmoothNormalsAndTangents(*m, 0, static_cast<uint32_t>(m->vertices.size()),
                                          0, static_cast<uint32_t>(m->indices.size()));
        Primitive prim;
        prim.material = 0;
        prim.firstVertex = 0;
        prim.vertexCount = static_cast<uint32_t>(m->vertices.size());
        prim.firstIndex = 0;
        prim.indexCount = static_cast<uint32_t>(m->indices.size());
        m->meshes[0].primitives.push_back(prim);

        if (isExit) exitWoundModel = finalizeSingleNodeModel(device, std::move(m));
        else bulletHoleModel = finalizeSingleNodeModel(device, std::move(m));
    }

    // Concave internal torn-tissue pocket seated INSIDE a cutout wound hole (+Z faces outward).
    void buildCavityPlugModel(gfx::Device& device) {
        using namespace render;
        auto m = std::make_unique<Model>();
        m->path = "gore/cavity_plug";
        m->batching.autoLod = false;
        m->meshes.push_back({"cavity_plug"});
        int fleshMat = 0, boneMat = 0, marrowMat = 0;
        addFleshAndBoneMaterials(*m, fleshMat, boneMat, marrowMat);

        // Concave open bowl in XY extending into -Z (inside the body) so looking through a cutout
        // reveals glistening torn muscle walls and dark recessed interior rather than a hollow shell.
        constexpr int kRings = 6;
        constexpr int kSegs = 16;
        constexpr float kTwoPi = 6.283185307f;
        const uint32_t firstV = static_cast<uint32_t>(m->vertices.size());
        const uint32_t firstI = static_cast<uint32_t>(m->indices.size());
        for (int r = 0; r <= kRings; ++r) {
            const float t = float(r) / float(kRings); // 0 = rim (z=0), 1 = deep center (z=-1)
            const float rad = std::cos(t * 1.5707963f);
            const float z = -std::sin(t * 1.5707963f) * 1.15f;
            for (int s = 0; s <= kSegs; ++s) {
                const float uf = float(s) / float(kSegs);
                const float ang = uf * kTwoPi;
                const float bump = 1.0f + 0.14f * std::sin(ang * 3.0f + t * 5.0f) + 0.08f * std::cos(ang * 5.0f);
                const float px = std::cos(ang) * rad * bump;
                const float py = std::sin(ang) * rad * bump;
                ModelVertex mv;
                mv.pos = {px, py, z};
                mv.nrm = normalize({-px, -py, 0.85f});
                mv.uv = {uf * 2.0f, t * 2.0f};
                mv.color = rgba(
                    static_cast<uint8_t>(std::clamp(235.0f - t * 140.0f, 55.0f, 235.0f)),
                    static_cast<uint8_t>(std::clamp(210.0f - t * 145.0f, 35.0f, 210.0f)),
                    static_cast<uint8_t>(std::clamp(210.0f - t * 145.0f, 35.0f, 210.0f)),
                    255u);
                m->vertices.push_back(mv);
            }
        }
        const int stride = kSegs + 1;
        for (int r = 0; r < kRings; ++r) {
            for (int s = 0; s < kSegs; ++s) {
                const uint32_t a = firstV + static_cast<uint32_t>(r * stride + s);
                const uint32_t b = a + static_cast<uint32_t>(stride);
                const uint32_t c = b + 1u;
                const uint32_t d = a + 1u;
                // Winding faces inward/outward along +Z so viewer looking into the hole sees the cavity wall.
                m->indices.push_back(a); m->indices.push_back(d); m->indices.push_back(b);
                m->indices.push_back(d); m->indices.push_back(c); m->indices.push_back(b);
            }
        }
        const uint32_t vCount = static_cast<uint32_t>(m->vertices.size()) - firstV;
        const uint32_t iCount = static_cast<uint32_t>(m->indices.size()) - firstI;
        recomputeSmoothNormalsAndTangents(*m, firstV, vCount, firstI, iCount);
        m->materials[static_cast<std::size_t>(fleshMat)].doubleSided = true;
        Primitive prim;
        prim.material = fleshMat;
        prim.firstVertex = firstV;
        prim.vertexCount = vCount;
        prim.firstIndex = firstI;
        prim.indexCount = iCount;
        m->meshes[0].primitives.push_back(prim);

        cavityPlugModel = finalizeSingleNodeModel(device, std::move(m));
    }
};

} // namespace aiverse::demo::anatomy_fps
