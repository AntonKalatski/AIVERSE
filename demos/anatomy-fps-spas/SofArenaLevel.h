#pragma once
// Soldier-of-Fortune style industrial tactical yard for the SPAS-12 anatomy demo.
// Composes native AIVERSE systems:
//   - RuntimeBuildingGenerator + runtimeTexturedBuildingModel (procedural PBR buildings)
//   - TerraWeaveArbor (makeArborModel + botanicalTreePresets) with procedural bark & leaf cutouts
//   - PhysicalSky / Prisma atmosphere presets & dynamic streetlamp PointLights
//   - Textured asphalt courtyard, jersey barriers, shipping containers, crates, barrels & AABB collision.

#include "engine/buildings/BuildingMaterialAssets.h"
#include "engine/render/Prisma.h"
#include "engine/render/Renderer3D.h"
#include "engine/render/TerraWeaveModelAdapter.h"
#include "engine/systems/RuntimeBuildingGenerator.h"
#include "engine/world/TerraWeaveTreePresets.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

enum class YardAtmosphere : int {
    Daylight = 0,
    GoldenDusk = 1,
    NightFloodlights = 2
};

struct SolidBox {
    render::float3 minPt{};
    render::float3 maxPt{};
    bool metallic = false;
};

struct RaySolidHit {
    bool hit = false;
    float distance = 0.0f;
    render::float3 point{};
    render::float3 normal{0.0f, 1.0f, 0.0f};
    bool metallic = false;
};

class SofArenaLevel final {
public:
    static constexpr float kYardMinX = -15.4f;
    static constexpr float kYardMaxX = 15.4f;
    static constexpr float kYardMinZ = -13.6f;
    static constexpr float kYardMaxZ = 15.4f;

    bool init(gfx::Device& device, const std::string& stylesDir) {
        buildGroundModel(device);
        buildCoverAndProps(device);
        buildProceduralBuildings(device, stylesDir);
        buildTerraWeaveTrees(device);
        return true;
    }

    void shutdown(gfx::Device& device) {
        if (groundModel_) {
            render::releaseModel(device, *groundModel_);
            groundModel_.reset();
        }
        if (propsModel_) {
            render::releaseModel(device, *propsModel_);
            propsModel_.reset();
        }
        for (auto& b : buildings_) {
            if (b.model) {
                render::releaseModel(device, *b.model);
            }
        }
        buildings_.clear();
        for (auto& tm : treeModels_) {
            if (tm) {
                render::releaseModel(device, *tm);
            }
        }
        treeModels_.clear();
        treePlacements_.clear();
        destroyMesh(lampFixturesMesh_, device);
        destroyMesh(lampBulbsMesh_, device);
        destroyMesh(markingsMesh_, device);
        solids_.clear();
    }

    void applyLighting(render::Renderer3D& renderer,
                       render::Prisma* prisma,
                       YardAtmosphere atmosphere,
                       double elapsedSec,
                       const render::float3& muzzleLightPos,
                       float muzzleLightStrength) const {
        using namespace render;
        Lighting& l = renderer.lighting;
        l = Lighting{};
        l.tonemap = true;
        l.shadowContactHardening = false;
        l.shadowSoftness = 0.055f;

        PhysicalSkySettings sky;
        sky.enabled = true;
        sky.clouds = true;
        sky.godRays = true;

        float lampIntensity = 0.35f;
        float3 lampColor{1.0f, 0.90f, 0.74f};

        if (atmosphere == YardAtmosphere::Daylight) {
            l.sunDir = normalize({-0.42f, 0.56f, 0.71f});
            l.sunColor = {1.0f, 0.96f, 0.89f};
            l.sunIntensity = 1.28f;
            l.skyColor = {0.42f, 0.54f, 0.72f};
            l.groundColor = {0.26f, 0.25f, 0.23f};
            l.fogColor = {0.58f, 0.68f, 0.80f};
            l.fogDensity = 0.0038f;
            sky.coverage = 0.48f;
            sky.cloudBase = 1100.0f;
            sky.cloudThickness = 1400.0f;
            sky.cloudScale = 2200.0f;
            sky.rayleigh = 1.2f;
            sky.mie = 1.1f;
            sky.sunRadiance = 24.0f;
            sky.haze = 0.000018f;
            lampIntensity = 0.40f;
        } else if (atmosphere == YardAtmosphere::GoldenDusk) {
            l.sunDir = normalize({-0.55f, 0.16f, 0.82f});
            l.sunColor = {1.0f, 0.62f, 0.30f};
            l.sunIntensity = 1.22f;
            l.skyColor = {0.32f, 0.25f, 0.34f};
            l.groundColor = {0.18f, 0.14f, 0.12f};
            l.fogColor = {0.54f, 0.35f, 0.24f};
            l.fogDensity = 0.0060f;
            sky.coverage = 0.54f;
            sky.cloudBase = 1050.0f;
            sky.cloudThickness = 1500.0f;
            sky.rayleigh = 1.35f;
            sky.mie = 1.6f;
            sky.sunRadiance = 22.0f;
            sky.haze = 0.000042f;
            lampIntensity = 1.75f;
            lampColor = {1.0f, 0.80f, 0.50f};
        } else {
            l.sunDir = normalize({0.35f, -0.32f, 0.88f});
            l.sunColor = {0.42f, 0.56f, 0.82f};
            l.sunIntensity = 0.22f;
            l.skyColor = {0.11f, 0.15f, 0.24f};
            l.groundColor = {0.06f, 0.07f, 0.09f};
            l.fogColor = {0.07f, 0.09f, 0.14f};
            l.fogDensity = 0.0090f;
            sky.coverage = 0.30f;
            sky.stars = true;
            sky.moon = true;
            sky.moonPhase = 0.46f;
            sky.moonSize = 3.2f;
            sky.moonBrightness = 2.4f;
            sky.starBrightness = 1.8f;
            sky.nightGlow = 1.4f;
            lampIntensity = 3.2f;
            lampColor = {1.0f, 0.86f, 0.62f};
        }

        if (prisma) {
            prisma->setPhysicalSky(sky);
            prisma->setPhysicalSkyTime(elapsedSec * 0.35 + 18.0);
        }

        // Fit directional shadow cascade around the tactical yard & nearby facades.
        renderer.setShadowBounds({-22.0f, -0.5f, -18.0f}, {22.0f, 16.0f, 24.0f});
        renderer.lights.setQuality(LightQuality::High);

        const float3 lampPositions[4] = {
            {-11.2f, 5.7f, -4.8f},
            { 11.2f, 5.7f, -4.8f},
            {-11.2f, 5.7f,  8.8f},
            { 11.2f, 5.7f,  8.8f}
        };
        for (int i = 0; i < 4; ++i) {
            PointLight pl;
            pl.pos = lampPositions[i];
            pl.radius = 22.0f;
            pl.color = lampColor;
            pl.intensity = lampIntensity;
            pl.key = static_cast<uint32_t>(0xA100 + i);
            renderer.lights.add(pl);
        }

        // Subtle overhead range spotlight over the central VIVID target zone for clear facial modeling.
        PointLight targetFill;
        targetFill.pos = {0.0f, 4.8f, 1.5f};
        targetFill.radius = 15.0f;
        targetFill.color = {0.96f, 0.94f, 0.90f};
        targetFill.intensity = (atmosphere == YardAtmosphere::NightFloodlights) ? 2.4f : 0.75f;
        targetFill.key = 0xA110u;
        renderer.lights.add(targetFill);

        if (muzzleLightStrength > 0.01f) {
            PointLight flash;
            flash.pos = muzzleLightPos;
            flash.radius = 11.0f;
            flash.color = {1.0f, 0.72f, 0.32f};
            flash.intensity = 4.2f * muzzleLightStrength;
            flash.key = 0xA120u;
            renderer.lights.add(flash);
        }
    }

    void draw(render::Renderer3D& renderer) const {
        using namespace render;
        if (groundModel_) {
            ModelDraw md;
            md.model = groundModel_.get();
            md.world = mat4::identity();
            renderer.drawModel(md);
        }
        if (propsModel_) {
            ModelDraw md;
            md.model = propsModel_.get();
            md.world = mat4::identity();
            renderer.drawModel(md);
        }
        for (const auto& b : buildings_) {
            if (!b.model) {
                continue;
            }
            ModelDraw md;
            md.model = b.model.get();
            md.world = b.world;
            renderer.drawModel(md);
        }
        for (const auto& tp : treePlacements_) {
            if (tp.modelIndex >= treeModels_.size() || !treeModels_[tp.modelIndex]) {
                continue;
            }
            ModelDraw md;
            md.model = treeModels_[tp.modelIndex].get();
            md.world = tp.world;
            renderer.drawModel(md);
        }

        renderer.drawMesh(markingsMesh_, mat4::identity(), {1, 1, 1, 1}, 0, 0.1f, 0.0f);
        renderer.drawMesh(lampFixturesMesh_, mat4::identity(), {1, 1, 1, 1}, 0, 0.45f, 0.0f);
        renderer.drawMesh(lampBulbsMesh_, mat4::identity(), {1.0f, 0.94f, 0.78f, 1.0f}, 0, 0.0f, 2.2f);
    }

    // Resolves circle-vs-AABB collisions on XZ plane for player and enemies.
    render::float3 clampAndSlideXZ(render::float3 pos, float radius) const noexcept {
        pos.x = std::clamp(pos.x, kYardMinX + radius, kYardMaxX - radius);
        pos.z = std::clamp(pos.z, kYardMinZ + radius, kYardMaxZ - radius);

        for (int pass = 0; pass < 2; ++pass) {
            for (const auto& box : solids_) {
                if (box.maxPt.y < 0.25f) {
                    continue;
                }
                const float cx = std::clamp(pos.x, box.minPt.x, box.maxPt.x);
                const float cz = std::clamp(pos.z, box.minPt.z, box.maxPt.z);
                const float dx = pos.x - cx;
                const float dz = pos.z - cz;
                const float distSq = dx * dx + dz * dz;
                if (distSq < radius * radius) {
                    if (distSq > 1e-6f) {
                        const float d = std::sqrt(distSq);
                        const float push = radius - d;
                        pos.x += (dx / d) * push;
                        pos.z += (dz / d) * push;
                    } else {
                        const float penLeft = std::abs(pos.x - box.minPt.x);
                        const float penRight = std::abs(box.maxPt.x - pos.x);
                        const float penBack = std::abs(pos.z - box.minPt.z);
                        const float penFront = std::abs(box.maxPt.z - pos.z);
                        const float m = std::min({penLeft, penRight, penBack, penFront});
                        if (m == penLeft) pos.x = box.minPt.x - radius;
                        else if (m == penRight) pos.x = box.maxPt.x + radius;
                        else if (m == penBack) pos.z = box.minPt.z - radius;
                        else pos.z = box.maxPt.z + radius;
                    }
                }
            }
        }
        return pos;
    }

    // Keeps flying severed limbs & gibs inside the yard and bounces them off containers/barriers.
    void collideFragment(render::float3& pos,
                         render::float3& vel,
                         float radius,
                         bool& bounced) const noexcept {
        bounced = false;
        if (pos.x < kYardMinX + radius) {
            pos.x = kYardMinX + radius;
            vel.x = std::abs(vel.x) * 0.42f;
            bounced = true;
        } else if (pos.x > kYardMaxX - radius) {
            pos.x = kYardMaxX - radius;
            vel.x = -std::abs(vel.x) * 0.42f;
            bounced = true;
        }
        if (pos.z < kYardMinZ + radius) {
            pos.z = kYardMinZ + radius;
            vel.z = std::abs(vel.z) * 0.42f;
            bounced = true;
        } else if (pos.z > kYardMaxZ - radius) {
            pos.z = kYardMaxZ - radius;
            vel.z = -std::abs(vel.z) * 0.42f;
            bounced = true;
        }

        for (const auto& box : solids_) {
            if (pos.y - radius > box.maxPt.y || pos.y + radius < box.minPt.y) {
                continue;
            }
            const float cx = std::clamp(pos.x, box.minPt.x, box.maxPt.x);
            const float cy = std::clamp(pos.y, box.minPt.y, box.maxPt.y);
            const float cz = std::clamp(pos.z, box.minPt.z, box.maxPt.z);
            const float dx = pos.x - cx;
            const float dy = pos.y - cy;
            const float dz = pos.z - cz;
            const float distSq = dx * dx + dy * dy + dz * dz;
            if (distSq >= radius * radius) {
                continue;
            }
            if (distSq > 1e-6f) {
                const float d = std::sqrt(distSq);
                const render::float3 n{dx / d, dy / d, dz / d};
                pos += n * (radius - d);
                const float vn = render::dot(vel, n);
                if (vn < 0.0f) {
                    vel = vel - n * (1.42f * vn);
                    vel = vel * 0.72f;
                    bounced = true;
                }
            }
        }
    }

    // Raycast against cover props, perimeter walls and floor so bullets stop on solid cover.
    RaySolidHit raycastSolids(const render::float3& origin,
                              const render::float3& dir,
                              float maxDist) const noexcept {
        RaySolidHit best;
        best.distance = maxDist;

        // Ground plane (y = 0)
        if (dir.y < -1e-5f && origin.y > 0.0f) {
            const float t = -origin.y / dir.y;
            if (t > 0.02f && t < best.distance) {
                best.hit = true;
                best.distance = t;
                best.point = origin + dir * t;
                best.normal = {0.0f, 1.0f, 0.0f};
                best.metallic = false;
            }
        }

        for (const auto& box : solids_) {
            float tMin = 0.02f;
            float tMax = best.distance;
            render::float3 hitNormal{0.0f, 1.0f, 0.0f};
            bool ok = true;

            const float o[3] = {origin.x, origin.y, origin.z};
            const float d[3] = {dir.x, dir.y, dir.z};
            const float bMin[3] = {box.minPt.x, box.minPt.y, box.minPt.z};
            const float bMax[3] = {box.maxPt.x, box.maxPt.y, box.maxPt.z};

            for (int axis = 0; axis < 3; ++axis) {
                if (std::abs(d[axis]) < 1e-6f) {
                    if (o[axis] < bMin[axis] || o[axis] > bMax[axis]) {
                        ok = false;
                        break;
                    }
                    continue;
                }
                const float invD = 1.0f / d[axis];
                float t0 = (bMin[axis] - o[axis]) * invD;
                float t1 = (bMax[axis] - o[axis]) * invD;
                float sign = -1.0f;
                if (t0 > t1) {
                    std::swap(t0, t1);
                    sign = 1.0f;
                }
                if (t0 > tMin) {
                    tMin = t0;
                    hitNormal = {axis == 0 ? sign : 0.0f,
                                 axis == 1 ? sign : 0.0f,
                                 axis == 2 ? sign : 0.0f};
                }
                tMax = std::min(tMax, t1);
                if (tMin > tMax) {
                    ok = false;
                    break;
                }
            }
            if (ok && tMin < best.distance) {
                best.hit = true;
                best.distance = tMin;
                best.point = origin + dir * tMin;
                best.normal = hitNormal;
                best.metallic = box.metallic;
            }
        }
        return best;
    }

    const std::vector<SolidBox>& solids() const noexcept { return solids_; }

private:
    struct BuildingPlacement {
        std::unique_ptr<render::Model> model;
        render::mat4 world = render::mat4::identity();
    };

    struct TreePlacement {
        std::size_t modelIndex = 0;
        render::mat4 world = render::mat4::identity();
    };

    static void destroyMesh(render::Mesh& m, gfx::Device& dev) {
        if (m.vb.valid()) dev.destroyBuffer(m.vb);
        if (m.ib.valid()) dev.destroyBuffer(m.ib);
        m = {};
    }

    static uint32_t hash2d(int x, int y, uint32_t seed) noexcept {
        uint32_t h = static_cast<uint32_t>(x) * 374761393u +
                     static_cast<uint32_t>(y) * 668265263u + seed * 1442695041u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return h ^ (h >> 16);
    }

    static float noise2d(float x, float y, uint32_t seed) noexcept {
        const int ix = static_cast<int>(std::floor(x));
        const int iy = static_cast<int>(std::floor(y));
        const float fx = x - float(ix);
        const float fy = y - float(iy);
        const float ux = fx * fx * (3.0f - 2.0f * fx);
        const float uy = fy * fy * (3.0f - 2.0f * fy);
        auto sample = [&](int sx, int sy) -> float {
            return float(hash2d(sx, sy, seed) & 0xFFFFu) / 65535.0f;
        };
        const float a = sample(ix, iy);
        const float b = sample(ix + 1, iy);
        const float c = sample(ix, iy + 1);
        const float d = sample(ix + 1, iy + 1);
        return (a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy;
    }

    static render::Image makeAsphaltTexture(int size) {
        render::Image img;
        img.name = "sof.asphalt";
        img.width = size;
        img.height = size;
        img.rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const float n1 = noise2d(float(x) * 0.08f, float(y) * 0.08f, 11u);
                const float n2 = noise2d(float(x) * 0.35f, float(y) * 0.35f, 23u);
                const float grain = float(hash2d(x, y, 37u) & 255u) / 255.0f;
                float seam = 1.0f;
                if (x < 3 || y < 3) {
                    seam = 0.72f;
                }
                const float base = (0.24f + n1 * 0.09f + n2 * 0.05f + grain * 0.06f) * seam;
                const uint8_t r = static_cast<uint8_t>(std::clamp(base * 255.0f, 18.0f, 255.0f));
                const uint8_t g = static_cast<uint8_t>(std::clamp(base * 258.0f, 18.0f, 255.0f));
                const uint8_t b = static_cast<uint8_t>(std::clamp(base * 268.0f, 20.0f, 255.0f));
                const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                                         static_cast<std::size_t>(x)) * 4u;
                img.rgba[idx + 0] = r;
                img.rgba[idx + 1] = g;
                img.rgba[idx + 2] = b;
                img.rgba[idx + 3] = 255u;
            }
        }
        return img;
    }

    static render::Image makeGrassTexture(int size) {
        render::Image img;
        img.name = "sof.grass";
        img.width = size;
        img.height = size;
        img.rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const float n1 = noise2d(float(x) * 0.10f, float(y) * 0.10f, 101u);
                const float n2 = noise2d(float(x) * 0.45f, float(y) * 0.45f, 109u);
                const float r = 0.15f + n1 * 0.08f + n2 * 0.04f;
                const float g = 0.28f + n1 * 0.14f + n2 * 0.08f;
                const float b = 0.11f + n1 * 0.05f;
                const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                                         static_cast<std::size_t>(x)) * 4u;
                img.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(r * 255.0f, 0.0f, 255.0f));
                img.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(g * 255.0f, 0.0f, 255.0f));
                img.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(b * 255.0f, 0.0f, 255.0f));
                img.rgba[idx + 3] = 255u;
            }
        }
        return img;
    }

    static render::Image makeCrateTexture(int size) {
        render::Image img;
        img.name = "sof.crate";
        img.width = size;
        img.height = size;
        img.rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const bool border = x < 10 || y < 10 || x >= size - 10 || y >= size - 10;
                const bool plankSeam = (y % (size / 5)) < 3;
                const bool brace = std::abs(x - y) < 8;
                const float wood = noise2d(float(x) * 0.06f, float(y) * 0.35f, 211u);
                float k = 0.85f + wood * 0.25f;
                if (plankSeam) k *= 0.55f;
                if (border || brace) k *= 0.78f;
                const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                                         static_cast<std::size_t>(x)) * 4u;
                img.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(138.0f * k, 20.0f, 255.0f));
                img.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(108.0f * k, 18.0f, 255.0f));
                img.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(70.0f * k, 14.0f, 255.0f));
                img.rgba[idx + 3] = 255u;
            }
        }
        return img;
    }

    static render::Image makeCorrugatedTexture(int size, uint8_t baseR, uint8_t baseG, uint8_t baseB, uint32_t seed) {
        render::Image img;
        img.name = "sof.container";
        img.width = size;
        img.height = size;
        img.rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const float rib = 0.82f + 0.18f * std::sin(float(x) * 0.48f);
                const float grime = noise2d(float(x) * 0.07f, float(y) * 0.07f, seed);
                const float k = rib * (0.78f + grime * 0.30f);
                const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                                         static_cast<std::size_t>(x)) * 4u;
                img.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(float(baseR) * k, 10.0f, 255.0f));
                img.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(float(baseG) * k, 10.0f, 255.0f));
                img.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(float(baseB) * k, 10.0f, 255.0f));
                img.rgba[idx + 3] = 255u;
            }
        }
        return img;
    }

    static render::Image makeBarkTexture(int size) {
        render::Image img;
        img.name = "arbor.bark";
        img.width = size;
        img.height = size;
        img.rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const float furrow = noise2d(float(x) * 0.35f, float(y) * 0.06f, 401u);
                const float detail = noise2d(float(x) * 0.70f, float(y) * 0.20f, 409u);
                const float k = 0.55f + furrow * 0.40f + detail * 0.15f;
                const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                                         static_cast<std::size_t>(x)) * 4u;
                img.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(92.0f * k, 15.0f, 255.0f));
                img.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(68.0f * k, 12.0f, 255.0f));
                img.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(48.0f * k, 10.0f, 255.0f));
                img.rgba[idx + 3] = 255u;
            }
        }
        return img;
    }

    // Procedural botanical twig + pointed leaf / needle spray alpha-cutout texture for TerraWeave Arbor.
    static render::Image makeFoliageCutoutTexture(int size, bool conifer, uint32_t seed) {
        render::Image img;
        img.name = conifer ? "arbor.needles" : "arbor.leaves";
        img.width = size;
        img.height = size;
        img.rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u, 0u);

        struct LeafDef { float cx, cy, len, wid, angle, shade, warmth; };
        std::vector<LeafDef> leaves;
        if (!conifer) {
            // Arranged along a central twig (u=0.5, v=0.12..0.88) in realistic alternating pairs + tip leaf.
            const int pairs = 6;
            for (int i = 0; i < pairs; ++i) {
                const float v = 0.20f + float(i) * 0.115f;
                const float scale = 1.0f - 0.35f * std::abs(v - 0.52f);
                for (int side : {-1, 1}) {
                    const uint32_t h = hash2d(i * 2 + (side > 0 ? 1 : 0), 17, seed);
                    const float jitterA = (float(h & 255u) / 255.0f - 0.5f) * 0.25f;
                    const float angle = float(side) * (0.95f + jitterA);
                    const float len = (0.14f + float((h >> 8) & 127u) / 127.0f * 0.06f) * scale;
                    const float wid = len * 0.48f;
                    const float cx = 0.5f + std::sin(angle) * len * 0.62f;
                    const float cy = v + std::cos(angle) * len * 0.35f;
                    const float shade = 0.72f + float((h >> 16) & 255u) / 255.0f * 0.42f;
                    const float warmth = float((h >> 24) & 255u) / 255.0f;
                    leaves.push_back({cx, cy, len, wid, angle, shade, warmth});
                }
            }
            leaves.push_back({0.5f, 0.87f, 0.13f, 0.062f, 0.0f, 1.05f, 0.6f});
        } else {
            // Conifer needle spray radiating from twig stem.
            for (int i = 0; i < 42; ++i) {
                const uint32_t h = hash2d(i, 29, seed);
                const float v = 0.12f + (float(i) / 42.0f) * 0.78f;
                const float side = (i % 2 == 0) ? 1.0f : -1.0f;
                const float spread = 0.55f + (float(h & 255u) / 255.0f) * 0.75f;
                const float angle = side * spread;
                const float len = 0.13f + float((h >> 8) & 255u) / 255.0f * 0.09f;
                const float cx = 0.5f + std::sin(angle) * len * 0.55f;
                const float cy = v + std::cos(angle) * len * 0.35f;
                const float shade = 0.68f + float((h >> 16) & 255u) / 255.0f * 0.44f;
                leaves.push_back({cx, cy, len, 0.018f, angle, shade, 0.25f});
            }
        }

        for (int y = 0; y < size; ++y) {
            const float v = (float(y) + 0.5f) / float(size);
            for (int x = 0; x < size; ++x) {
                const float u = (float(x) + 0.5f) / float(size);
                bool hit = false;
                bool isTwig = false;
                float bestShade = 0.8f;
                float bestWarmth = 0.4f;
                float midrib = 0.0f;

                // Thin woody central twig stem
                if (v >= 0.08f && v <= 0.85f && std::abs(u - 0.5f) < (conifer ? 0.014f : 0.011f)) {
                    hit = true;
                    isTwig = true;
                }

                for (const auto& lf : leaves) {
                    const float dx = u - lf.cx;
                    const float dy = v - lf.cy;
                    const float c = std::cos(-lf.angle);
                    const float s = std::sin(-lf.angle);
                    const float lx = dx * c - dy * s;
                    const float ly = dx * s + dy * c;
                    // Pointed botanical leaf profile: tapers cleanly at base and tip.
                    const float ny = ly / lf.len;
                    if (std::abs(ny) > 1.0f) {
                        continue;
                    }
                    const float widthAtY = lf.wid * std::max(0.0f, 1.0f - ny * ny) * (1.0f - 0.22f * ny);
                    if (std::abs(lx) <= widthAtY) {
                        hit = true;
                        isTwig = false;
                        bestShade = lf.shade * (0.86f + 0.22f * (1.0f - std::abs(lx) / std::max(0.001f, widthAtY)));
                        bestWarmth = lf.warmth;
                        midrib = std::exp(-std::abs(lx) * 95.0f) * 0.18f;
                    }
                }

                const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                                         static_cast<std::size_t>(x)) * 4u;
                if (isTwig) {
                    img.rgba[idx + 0] = 86u;
                    img.rgba[idx + 1] = 62u;
                    img.rgba[idx + 2] = 42u;
                    img.rgba[idx + 3] = 255u;
                } else {
                    const float grain = 0.92f + 0.14f * noise2d(u * 22.0f, v * 22.0f, seed + 13u);
                    const float s = bestShade * grain;
                    const float baseR = (conifer ? 42.0f : (58.0f + bestWarmth * 26.0f)) + midrib * 45.0f;
                    const float baseG = (conifer ? 96.0f : (116.0f + bestWarmth * 24.0f)) + midrib * 38.0f;
                    const float baseB = (conifer ? 44.0f : 38.0f) + midrib * 16.0f;
                    img.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(baseR * s, 12.0f, 255.0f));
                    img.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(baseG * s, 22.0f, 255.0f));
                    img.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(baseB * s, 10.0f, 255.0f));
                    img.rgba[idx + 3] = hit ? 255u : 0u;
                }
            }
        }
        return img;
    }

    static void appendBoxToModel(render::Model& model,
                                 int materialIndex,
                                 render::float3 center,
                                 render::float3 size,
                                 float uvTile = 1.0f) {
        using namespace render;
        const float hx = size.x * 0.5f;
        const float hy = size.y * 0.5f;
        const float hz = size.z * 0.5f;
        const uint32_t firstVertex = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstIndex = static_cast<uint32_t>(model.indices.size());

        auto addFace = [&](float3 a, float3 b, float3 c, float3 d, float3 n, float uScale, float vScale) {
            const uint32_t base = static_cast<uint32_t>(model.vertices.size());
            const float3 pts[4] = {a, b, c, d};
            const float2 uvs[4] = {{0, 0}, {uScale, 0}, {uScale, vScale}, {0, vScale}};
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

        // Top (+Y), Bottom (-Y), Front (+Z), Back (-Z), Right (+X), Left (-X)
        addFace({-hx,  hy, -hz}, {-hx,  hy,  hz}, { hx,  hy,  hz}, { hx,  hy, -hz}, {0,  1, 0}, size.x * uvTile, size.z * uvTile);
        addFace({-hx, -hy,  hz}, {-hx, -hy, -hz}, { hx, -hy, -hz}, { hx, -hy,  hz}, {0, -1, 0}, size.x * uvTile, size.z * uvTile);
        addFace({-hx, -hy,  hz}, { hx, -hy,  hz}, { hx,  hy,  hz}, {-hx,  hy,  hz}, {0, 0,  1}, size.x * uvTile, size.y * uvTile);
        addFace({ hx, -hy, -hz}, {-hx, -hy, -hz}, {-hx,  hy, -hz}, { hx,  hy, -hz}, {0, 0, -1}, size.x * uvTile, size.y * uvTile);
        addFace({ hx, -hy,  hz}, { hx, -hy, -hz}, { hx,  hy, -hz}, { hx,  hy,  hz}, { 1, 0, 0}, size.z * uvTile, size.y * uvTile);
        addFace({-hx, -hy, -hz}, {-hx, -hy,  hz}, {-hx,  hy,  hz}, {-hx,  hy, -hz}, {-1, 0, 0}, size.z * uvTile, size.y * uvTile);

        Primitive prim;
        prim.material = materialIndex;
        prim.firstVertex = firstVertex;
        prim.vertexCount = static_cast<uint32_t>(model.vertices.size()) - firstVertex;
        prim.firstIndex = firstIndex;
        prim.indexCount = static_cast<uint32_t>(model.indices.size()) - firstIndex;
        model.meshes[0].primitives.push_back(prim);
    }

    void buildGroundModel(gfx::Device& device) {
        using namespace render;
        groundModel_ = std::make_unique<Model>();
        groundModel_->path = "sof-arena/ground";
        groundModel_->batching.autoLod = false;
        groundModel_->meshes.push_back({"ground"});

        groundModel_->images.push_back(makeAsphaltTexture(256));
        groundModel_->images.push_back(makeGrassTexture(128));

        Material asphalt;
        asphalt.name = "sof.asphalt";
        asphalt.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
        asphalt.roughness = 0.86f;
        asphalt.metallic = 0.0f;
        asphalt.baseTex = 0;
        groundModel_->materials.push_back(asphalt);

        Material grass;
        grass.name = "sof.grass";
        grass.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
        grass.roughness = 0.92f;
        grass.metallic = 0.0f;
        grass.baseTex = 1;
        groundModel_->materials.push_back(grass);

        // Main tactical yard asphalt pad.
        appendBoxToModel(*groundModel_, 0, {0.0f, -0.10f, 1.0f}, {36.0f, 0.20f, 34.0f}, 0.22f);
        // Outer grassy ground skirt under perimeter trees and surrounding buildings.
        appendBoxToModel(*groundModel_, 1, {0.0f, -0.14f, 2.0f}, {120.0f, 0.20f, 120.0f}, 0.14f);
        // Landscaped tree planter lawns in yard corners.
        appendBoxToModel(*groundModel_, 1, {-13.5f, 0.03f, 13.5f}, {4.2f, 0.06f, 4.2f}, 0.4f);
        appendBoxToModel(*groundModel_, 1, { 13.5f, 0.03f, 13.5f}, {4.2f, 0.06f, 4.2f}, 0.4f);
        appendBoxToModel(*groundModel_, 1, {-13.8f, 0.03f, -11.2f}, {3.8f, 0.06f, 4.0f}, 0.4f);
        appendBoxToModel(*groundModel_, 1, { 13.8f, 0.03f, -11.2f}, {3.8f, 0.06f, 4.0f}, 0.4f);

        Node root;
        root.name = "ground";
        root.mesh = 0;
        groundModel_->nodes.push_back(root);
        generateTangents(groundModel_->vertices, groundModel_->indices, 0,
                         static_cast<uint32_t>(groundModel_->indices.size()));
        groundModel_->finalize();
        (void)uploadModel(device, *groundModel_);
    }

    void addSolidPropBox(render::Model& model,
                         int matIdx,
                         render::float3 center,
                         render::float3 size,
                         float uvTile,
                         bool metallic,
                         bool collide = true) {
        appendBoxToModel(model, matIdx, center, size, uvTile);
        if (collide) {
            const render::float3 half = size * 0.5f;
            solids_.push_back({center - half, center + half, metallic});
        }
    }

    void buildCoverAndProps(gfx::Device& device) {
        using namespace render;
        propsModel_ = std::make_unique<Model>();
        propsModel_->path = "sof-arena/props";
        propsModel_->batching.autoLod = false;
        propsModel_->meshes.push_back({"props"});

        // 0: Concrete walls/barriers, 1: Red container, 2: Blue container, 3: Wood crates, 4: Oil barrels
        propsModel_->images.push_back(makeAsphaltTexture(128));
        propsModel_->images.push_back(makeCorrugatedTexture(128, 165, 58, 44, 511u));
        propsModel_->images.push_back(makeCorrugatedTexture(128, 52, 92, 138, 613u));
        propsModel_->images.push_back(makeCrateTexture(128));

        Material concrete;
        concrete.name = "sof.concrete";
        concrete.baseColor = {1.15f, 1.13f, 1.08f, 1.0f};
        concrete.roughness = 0.88f;
        concrete.baseTex = 0;
        propsModel_->materials.push_back(concrete);

        Material redContainer;
        redContainer.name = "sof.container.red";
        redContainer.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
        redContainer.metallic = 0.45f;
        redContainer.roughness = 0.52f;
        redContainer.baseTex = 1;
        propsModel_->materials.push_back(redContainer);

        Material blueContainer;
        blueContainer.name = "sof.container.blue";
        blueContainer.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
        blueContainer.metallic = 0.45f;
        blueContainer.roughness = 0.52f;
        blueContainer.baseTex = 2;
        propsModel_->materials.push_back(blueContainer);

        Material woodCrate;
        woodCrate.name = "sof.crate";
        woodCrate.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
        woodCrate.roughness = 0.82f;
        woodCrate.baseTex = 3;
        propsModel_->materials.push_back(woodCrate);

        Material darkSteel;
        darkSteel.name = "sof.barrel";
        darkSteel.baseColor = {0.22f, 0.30f, 0.24f, 1.0f};
        darkSteel.metallic = 0.55f;
        darkSteel.roughness = 0.42f;
        propsModel_->materials.push_back(darkSteel);

        // Perimeter tactical concrete fence (2.5m high so buildings and trees tower behind it).
        addSolidPropBox(*propsModel_, 0, {0.0f, 1.25f, 16.2f}, {33.0f, 2.5f, 0.6f}, 0.35f, false);
        addSolidPropBox(*propsModel_, 0, {0.0f, 1.25f, -14.2f}, {33.0f, 2.5f, 0.6f}, 0.35f, false);
        addSolidPropBox(*propsModel_, 0, {-16.2f, 1.25f, 1.0f}, {0.6f, 2.5f, 30.8f}, 0.35f, false);
        addSolidPropBox(*propsModel_, 0, { 16.2f, 1.25f, 1.0f}, {0.6f, 2.5f, 30.8f}, 0.35f, false);
        for (float px = -12.0f; px <= 12.0f; px += 6.0f) {
            appendBoxToModel(*propsModel_, 0, {px, 1.45f, 16.0f}, {0.7f, 2.9f, 0.9f}, 0.5f);
            appendBoxToModel(*propsModel_, 0, {px, 1.45f, -14.0f}, {0.7f, 2.9f, 0.9f}, 0.5f);
        }

        // Two shipping containers framing the yard flanks.
        addSolidPropBox(*propsModel_, 1, {-8.6f, 1.35f, 6.2f}, {2.6f, 2.7f, 6.2f}, 0.5f, true);
        addSolidPropBox(*propsModel_, 2, { 8.8f, 1.35f, 4.4f}, {2.6f, 2.7f, 6.2f}, 0.5f, true);

        // Concrete Jersey cover barriers.
        addSolidPropBox(*propsModel_, 0, {-4.8f, 0.52f, -2.0f}, {2.2f, 1.04f, 0.68f}, 0.5f, false);
        addSolidPropBox(*propsModel_, 0, { 4.8f, 0.52f, -1.2f}, {2.2f, 1.04f, 0.68f}, 0.5f, false);
        addSolidPropBox(*propsModel_, 0, { 0.0f, 0.52f, 11.4f}, {3.8f, 1.04f, 0.72f}, 0.5f, false);

        // Military wooden supply crates & steel drums.
        addSolidPropBox(*propsModel_, 3, {-6.2f, 0.55f, 3.0f}, {1.15f, 1.10f, 1.15f}, 0.9f, false);
        addSolidPropBox(*propsModel_, 3, { 6.4f, 0.58f, 1.4f}, {1.20f, 1.16f, 1.20f}, 0.9f, false);
        addSolidPropBox(*propsModel_, 3, { 6.3f, 1.56f, 1.3f}, {0.82f, 0.80f, 0.82f}, 1.0f, false);
        addSolidPropBox(*propsModel_, 3, {-7.2f, 0.50f, -6.5f}, {1.10f, 1.00f, 1.10f}, 0.9f, false);
        addSolidPropBox(*propsModel_, 4, {-6.4f, 0.48f, 1.5f}, {0.62f, 0.96f, 0.62f}, 1.0f, true);
        addSolidPropBox(*propsModel_, 4, { 6.5f, 0.48f, 2.8f}, {0.62f, 0.96f, 0.62f}, 1.0f, true);

        // Curbs around corner tree planters.
        appendBoxToModel(*propsModel_, 0, {-13.5f, 0.10f, 11.4f}, {4.4f, 0.20f, 0.25f}, 0.6f);
        appendBoxToModel(*propsModel_, 0, {-11.4f, 0.10f, 13.5f}, {0.25f, 0.20f, 4.4f}, 0.6f);
        appendBoxToModel(*propsModel_, 0, { 13.5f, 0.10f, 11.4f}, {4.4f, 0.20f, 0.25f}, 0.6f);
        appendBoxToModel(*propsModel_, 0, { 11.4f, 0.10f, 13.5f}, {0.25f, 0.20f, 4.4f}, 0.6f);

        Node root;
        root.name = "props";
        root.mesh = 0;
        propsModel_->nodes.push_back(root);
        generateTangents(propsModel_->vertices, propsModel_->indices, 0,
                         static_cast<uint32_t>(propsModel_->indices.size()));
        propsModel_->finalize();
        (void)uploadModel(device, *propsModel_);

        // Painted shooting-range lane markings & hazard stripes.
        MeshBuilder marks;
        const uint32_t hazardYellow = rgba(212, 174, 58);
        const uint32_t fadedWhite = rgba(196, 200, 205);
        marks.color(hazardYellow).box({0.0f, 0.008f, -3.5f}, {10.0f, 0.012f, 0.14f});
        marks.color(hazardYellow).box({0.0f, 0.008f, 0.5f}, {8.0f, 0.012f, 0.10f});
        marks.color(fadedWhite).box({0.0f, 0.008f, 5.5f}, {8.0f, 0.012f, 0.10f});
        marks.color(fadedWhite).box({-4.0f, 0.008f, 3.0f}, {0.10f, 0.012f, 13.0f});
        marks.color(fadedWhite).box({ 4.0f, 0.008f, 3.0f}, {0.10f, 0.012f, 13.0f});
        markingsMesh_ = marks.upload(device);

        // Industrial floodlight poles and emissive lamp heads.
        MeshBuilder poles;
        MeshBuilder bulbs;
        const uint32_t poleSteel = rgba(48, 52, 58);
        const float3 lampCoords[4] = {
            {-11.2f, 0.0f, -4.8f},
            { 11.2f, 0.0f, -4.8f},
            {-11.2f, 0.0f,  8.8f},
            { 11.2f, 0.0f,  8.8f}
        };
        for (const auto& lp : lampCoords) {
            const float inward = lp.x < 0.0f ? 0.65f : -0.65f;
            poles.color(poleSteel).cylinder(lp, 0.11f, 6.2f, 10, true, 0.07f);
            poles.color(poleSteel).box({lp.x + inward * 0.5f, 6.15f, lp.z}, {1.2f, 0.10f, 0.14f});
            bulbs.color(rgba(255, 240, 200)).box({lp.x + inward, 5.98f, lp.z}, {0.55f, 0.12f, 0.34f});
            solids_.push_back({{lp.x - 0.18f, 0.0f, lp.z - 0.18f},
                               {lp.x + 0.18f, 6.2f, lp.z + 0.18f}, true});
        }
        lampFixturesMesh_ = poles.upload(device);
        lampBulbsMesh_ = bulbs.upload(device);
    }

    static std::string readTextFile(const std::filesystem::path& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f) {
            return {};
        }
        std::ostringstream ss;
        ss << f.rdbuf();
        return ss.str();
    }

    static std::string embeddedIndustrialStyleJson() {
        return R"({
  "id": "industrial-steel",
  "name": "Industrial Tactical Warehouse",
  "materials": {
    "hull":     {"color": [0.46, 0.50, 0.54], "metallic": 0.42, "roughness": 0.52, "surfacePattern": "corrugated", "surfaceSeed": 7101, "uvScale": [0.95, 0.95], "normalScale": 0.9, "occlusionStrength": 1},
    "steel":    {"color": [0.22, 0.25, 0.29], "metallic": 0.78, "roughness": 0.42, "surfacePattern": "metal",      "surfaceSeed": 7102, "uvScale": [1.0, 1.0],   "normalScale": 0.6, "occlusionStrength": 1},
    "concrete": {"color": [0.48, 0.48, 0.46], "metallic": 0.04, "roughness": 0.86, "surfacePattern": "concrete",   "surfaceSeed": 7104, "uvScale": [0.75, 0.75], "normalScale": 0.85,"occlusionStrength": 1},
    "trim":     {"color": [0.16, 0.18, 0.20], "metallic": 0.72, "roughness": 0.44, "surfacePattern": "metal",      "surfaceSeed": 7106, "uvScale": [2.0, 2.0],   "normalScale": 0.6, "occlusionStrength": 1},
    "deck":     {"color": [0.30, 0.34, 0.39], "metallic": 0.55, "roughness": 0.50, "surfacePattern": "corrugated", "surfaceSeed": 7108, "uvScale": [1.0, 1.0],   "normalScale": 0.9, "occlusionStrength": 1},
    "glass":    {"color": [0.14, 0.21, 0.26], "metallic": 0.18, "roughness": 0.14, "surfacePattern": "glass",      "surfaceSeed": 7109, "uvScale": [2.0, 2.0],   "normalScale": 0.4, "occlusionStrength": 1},
    "glassLit": {"color": [0.58, 0.62, 0.55], "metallic": 0.10, "roughness": 0.18, "surfacePattern": "glass",      "surfaceSeed": 7110, "uvScale": [2.0, 2.0],   "normalScale": 0.4, "occlusionStrength": 1, "emissive": [0.90, 0.86, 0.66], "emissiveStrength": 1.1}
  },
  "palette": {
    "shell": "hull", "roof": "deck", "trim": "trim", "accent": "steel",
    "base": "concrete", "glass": "glass", "glassLit": "glassLit", "door": "steel"
  },
  "functions": {
    "workshop":   {"size": [18, 12], "height": [7.5, 9.0], "massing": "bastion", "taper": 0, "chamfer": 0.08, "roofRise": 1.8, "bands": 2, "door": {"width": 0.22, "height": 0.55, "count": 1}, "pad": 0.4, "body": "shed",  "facadeBay": 6.0, "facadeStorey": 3.8, "glazingFraction": 0.65, "profileRoofScale": 0.75},
    "hall":       {"size": [22, 14], "height": [9.0, 11.0],"massing": "bastion", "taper": 0, "chamfer": 0.08, "roofRise": 2.4, "bands": 2, "door": {"width": 0.18, "height": 0.50, "count": 2}, "pad": 0.4, "body": "gable", "facadeBay": 6.0, "facadeStorey": 4.2, "glazingFraction": 0.70, "profileRoofScale": 0.85},
    "watchtower": {"size": [8, 8],   "height": [11.5,13.5],"massing": "bastion", "taper": 0, "chamfer": 0.08, "roofRise": 0.6, "bands": 3, "door": {"width": 0.24, "height": 0.26, "count": 1}, "pad": 0.6, "body": "flat",  "facadeBay": 4.0, "facadeStorey": 3.6, "glazingFraction": 0.60, "profileRoofScale": 0.60}
  }
})";
    }

    void buildProceduralBuildings(gfx::Device& device, const std::string& stylesDir) {
        using namespace lib::systems;
        RuntimeBuildingGenerator gen;
        std::string err;

        std::string styleJson;
        if (!stylesDir.empty()) {
            styleJson = readTextFile(std::filesystem::path(stylesDir) / "industrial-steel.json");
        }
        if (styleJson.empty() || !gen.registerStyleJson(styleJson, &err)) {
            (void)gen.registerStyleJson(embeddedIndustrialStyleJson(), &err);
        }

        // Optional second architectural style (modern concrete/glass office block).
        bool hasModern = false;
        if (!stylesDir.empty()) {
            const std::string modernJson = readTextFile(std::filesystem::path(stylesDir) / "modern.json");
            if (!modernJson.empty() && gen.registerStyleJson(modernJson, &err)) {
                hasModern = true;
            }
        }

        BuildingSurfaceCache surfaceCache;
        struct Spec {
            const char* style;
            const char* func;
            uint64_t seed;
            StructureSize size;
            render::float3 pos;
            float yawRad;
        };
        const Spec specs[5] = {
            {"industrial-steel", "hall",       101u, {26.0f, 9.5f, 12.0f}, {-13.0f, 0.0f, 21.0f}, 0.0f},
            {"industrial-steel", "watchtower", 202u, { 7.0f, 13.0f, 7.0f}, { 22.5f, 0.0f, 21.5f}, 0.0f},
            {hasModern ? "modern" : "industrial-steel",
             hasModern ? "residence" : "workshop", 303u, {11.0f, 11.5f, 22.0f}, {-33.5f, 0.0f, -10.0f}, 0.0f},
            {"industrial-steel", "workshop",   404u, {11.0f, 9.0f, 20.0f}, { 23.0f, 0.0f, -9.0f}, 0.0f},
            {hasModern ? "modern" : "industrial-steel",
             hasModern ? "workshop" : "hall",  505u, {28.0f, 9.5f, 10.0f}, {-14.0f, 0.0f, -29.0f}, 0.0f}
        };

        for (std::size_t i = 0; i < 5; ++i) {
            RuntimeBuildingRequest req;
            req.style = specs[i].style;
            req.function = specs[i].func;
            req.seed = specs[i].seed;
            req.size = specs[i].size;
            const RuntimeBuildingResult res = gen.generate(req);
            if (!res) {
                continue;
            }
            std::string bindErr;
            auto model = building::runtimeTexturedBuildingModel(
                res.building, {}, "sof-building-" + std::to_string(i), &bindErr, &surfaceCache);
            if (!model) {
                model = building::runtimeBuildingModel(res.building, "sof-building-" + std::to_string(i));
            }
            if (!model) {
                continue;
            }
            render::generateTangents(model->vertices, model->indices, 0,
                                     static_cast<uint32_t>(model->indices.size()));
            model->finalize();
            if (render::uploadModel(device, *model)) {
                BuildingPlacement bp;
                bp.model = std::move(model);
                bp.world = render::mat4::translate(specs[i].pos) * render::mat4::rotateY(specs[i].yawRad);
                buildings_.push_back(std::move(bp));
            }
        }
    }

    void buildTerraWeaveTrees(gfx::Device& device) {
        using namespace terraweave;
        struct SpeciesCfg {
            const char* name;
            uint64_t seed;
            bool conifer;
        };
        const SpeciesCfg species[3] = {
            {"oak",   4101u, false},
            {"pine",  4202u, true},
            {"birch", 4303u, false}
        };

        for (std::size_t i = 0; i < 3; ++i) {
            const TreePreset* preset = findBotanicalPreset(species[i].name);
            if (!preset) {
                continue;
            }
            ArborMeshSettings cfg;
            cfg.radialSegments = 8;
            cfg.doubleSidedLeaves = true;
            cfg.leafPlanes = 2;
            cfg.naturalConifer = species[i].conifer;
            cfg.naturalBroadleaf = !species[i].conifer;
            cfg.organicBranches = true;
            cfg.trunkFlare = true;
            std::unique_ptr<render::Model> model;
            try {
                model = makeArborModel(preset->profile, species[i].seed, cfg);
            } catch (const std::exception&) {
                ArborMeshSettings fallbackCfg;
                fallbackCfg.radialSegments = 6;
                fallbackCfg.doubleSidedLeaves = true;
                model = makeArborModel(preset->profile, species[i].seed, fallbackCfg);
            }
            if (!model) {
                continue;
            }

            // Attach procedural bark and alpha-cutout foliage textures so Arbor crowns read organically.
            model->images.push_back(makeBarkTexture(128));
            model->images.push_back(makeFoliageCutoutTexture(128, species[i].conifer, 900u + uint32_t(i) * 31u));
            if (model->materials.size() >= 2) {
                model->materials[0].baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
                model->materials[0].baseTex = 0;
                model->materials[0].roughness = 0.90f;

                model->materials[1].baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
                model->materials[1].baseTex = 1;
                model->materials[1].alpha = render::AlphaMode::Mask;
                model->materials[1].alphaCutoff = 0.42f;
                model->materials[1].doubleSided = true;
                model->materials[1].roughness = 0.82f;
            }
            if (render::uploadModel(device, *model)) {
                treeModels_.push_back(std::move(model));
            }
        }

        if (treeModels_.empty()) {
            return;
        }

        struct Spot {
            std::size_t kind;
            render::float3 pos;
            float scale;
            float yaw;
        };
        // All tree positions maintain >= 4.5 m clearance from building walls so branches never clip facades.
        const Spot spots[8] = {
            {0, {-13.4f, 0.0f,  13.2f}, 0.48f, 0.4f},
            {1, { 13.4f, 0.0f,  13.2f}, 0.46f, 1.2f},
            {2, {-13.6f, 0.0f, -11.0f}, 0.48f, 2.1f},
            {0, { 13.6f, 0.0f, -11.0f}, 0.46f, 0.9f},
            {1, {-22.0f, 0.0f,  21.5f}, 0.68f, 1.7f},
            {2, {-22.0f, 0.0f, -19.5f}, 0.64f, 2.8f},
            {1, { 22.0f, 0.0f, -19.0f}, 0.64f, 1.5f},
            {0, { -1.5f, 0.0f,  38.0f}, 0.78f, 2.4f}
        };

        for (const auto& s : spots) {
            const std::size_t idx = s.kind % treeModels_.size();
            TreePlacement tp;
            tp.modelIndex = idx;
            tp.world = render::mat4::translate(s.pos) *
                       render::mat4::rotateY(s.yaw) *
                       render::mat4::scale({s.scale, s.scale, s.scale});
            treePlacements_.push_back(tp);
            // Trunk collider for trees planted inside the courtyard corners.
            if (s.pos.x > kYardMinX && s.pos.x < kYardMaxX &&
                s.pos.z > kYardMinZ && s.pos.z < kYardMaxZ) {
                solids_.push_back({{s.pos.x - 0.45f, 0.0f, s.pos.z - 0.45f},
                                   {s.pos.x + 0.45f, 3.8f, s.pos.z + 0.45f}, false});
            }
        }
    }

    std::unique_ptr<render::Model> groundModel_;
    std::unique_ptr<render::Model> propsModel_;
    std::vector<BuildingPlacement> buildings_;
    std::vector<std::unique_ptr<render::Model>> treeModels_;
    std::vector<TreePlacement> treePlacements_;
    render::Mesh markingsMesh_{};
    render::Mesh lampFixturesMesh_{};
    render::Mesh lampBulbsMesh_{};
    std::vector<SolidBox> solids_;
};

} // namespace aiverse::demo::anatomy_fps
