#pragma once
// Single-upload shared PBR texture & material bank for all Schism gore, decal,
// non-humanoid archetype (Combat Mech, 8-Legged Spider), and mesh-fracture cap assets.
// Models borrow resident GPU TextureHandles (`Image::borrowedTexture = true`), eliminating
// redundant 256x256 texture uploads (~85% gore VRAM reduction) and centralizing cleanup.

#include "ProceduralPbrTextureUtil.h"
#include "engine/render/Model.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

enum class SchismMaterialId : std::size_t {
    OrganicFlesh = 0,
    OrganicBone,
    OrganicMarrow,
    OrganicCrossSectionCap,
    BloodPool,
    BulletHole,
    ExitWound,
    WallBloodBurst,
    WallBloodStreak,
    ConcreteExterior,
    ConcreteRubbleCap,
    GlassExterior,
    GlassFrostedCap,
    MechArmor,
    MechFrame,
    MechShearedCap,
    MechReactorCore,
    MechArmorHole,
    MechOilSplat,
    SpiderChitin,
    SpiderJoint,
    SpiderIchorCap,
    SpiderIchorSplat,
    Count
};

class SchismMaterialBank final {
public:
    bool init(gfx::Device& device) {
        if (initialized_) return true;
        buildOrganicTextures(device);
        buildDecalTextures(device);
        buildStructuralTextures(device);
        buildMechAndSpiderTextures(device);
        buildMaterialDescriptors();
        initialized_ = true;
        return true;
    }

    void shutdown(gfx::Device& device) {
        for (auto& img : images_) {
            if (img.tex.valid() && !img.borrowedTexture) {
                device.destroyTexture(img.tex);
            }
            img.tex = {};
        }
        images_.clear();
        initialized_ = false;
    }

    bool ready() const noexcept { return initialized_; }

    // Appends a material descriptor + its borrowed resident textures to `model` and
    // returns the material index inside `model.materials`.
    int bindMaterial(render::Model& model, SchismMaterialId id) const {
        const auto idx = static_cast<std::size_t>(id);
        if (idx >= templates_.size()) return 0;
        render::Material mat = templates_[idx];
        auto borrowSlot = [&](int bankImgIdx) -> int {
            if (bankImgIdx < 0 || static_cast<std::size_t>(bankImgIdx) >= images_.size()) {
                return -1;
            }
            const auto& src = images_[static_cast<std::size_t>(bankImgIdx)];
            if (!src.tex.valid()) return -1;
            for (std::size_t i = 0; i < model.images.size(); ++i) {
                if (model.images[i].tex == src.tex) {
                    return static_cast<int>(i);
                }
            }
            model.images.push_back(ProceduralPbrUtil::makeBorrowedImage(src));
            return static_cast<int>(model.images.size() - 1);
        };
        mat.baseTex = borrowSlot(mat.baseTex);
        mat.normalTex = borrowSlot(mat.normalTex);
        mat.mrTex = borrowSlot(mat.mrTex);
        mat.emissiveTex = borrowSlot(mat.emissiveTex);
        model.materials.push_back(std::move(mat));
        return static_cast<int>(model.materials.size() - 1);
    }

    // Maps an anatomy/fracture cap surface tag (or fallback style) to a SchismMaterialId.
    static SchismMaterialId capMaterialForTag(uint32_t capSurfaceTag) noexcept {
        switch (capSurfaceTag) {
            case 1u: return SchismMaterialId::ConcreteRubbleCap;
            case 2u: return SchismMaterialId::GlassFrostedCap;
            case 3u: return SchismMaterialId::MechShearedCap;
            case 4u: return SchismMaterialId::SpiderIchorCap;
            default: return SchismMaterialId::OrganicCrossSectionCap;
        }
    }

private:
    static constexpr int kTexSize = 256;

    int uploadOwnImage(gfx::Device& device, render::Image img) {
        if (!render::uploadStandaloneImage(device, img)) {
            return -1;
        }
        std::vector<uint8_t>{}.swap(img.rgba);
        images_.push_back(std::move(img));
        return static_cast<int>(images_.size() - 1);
    }

    static render::Image makeEmptyImage(const char* name, bool repeat = true) {
        render::Image img;
        img.name = name;
        img.width = kTexSize;
        img.height = kTexSize;
        img.repeat = repeat;
        img.rgba.resize(static_cast<std::size_t>(kTexSize) * static_cast<std::size_t>(kTexSize) * 4u, 255u);
        return img;
    }

    void buildOrganicTextures(gfx::Device& device) {
        using U = ProceduralPbrUtil;

        // 1) Torn crimson muscle / fascia
        auto fleshAlb = makeEmptyImage("schism.flesh.albedo");
        auto fleshMr = makeEmptyImage("schism.flesh.mr");
        std::vector<float> fleshH(static_cast<std::size_t>(kTexSize) * kTexSize, 0.5f);
        for (int y = 0; y < kTexSize; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(kTexSize);
            for (int x = 0; x < kTexSize; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(kTexSize);
                const float wx = U::fbmTile(u, v, 4, 17u) * 0.22f;
                const float wy = U::fbmTile(u + 0.37f, v + 0.19f, 4, 31u) * 0.22f;
                const float fiber = U::fbmTile(u * 2.0f + wx, v * 0.5f + wy, 8, 53u);
                const float chunk = U::fbmTile(u + wy, v + wx, 5, 79u);
                const float vein = std::pow(std::clamp(1.0f - std::abs(fiber - 0.5f) * 4.5f, 0.0f, 1.0f), 2.0f);
                const float fascia = std::clamp((chunk - 0.65f) * 4.2f, 0.0f, 1.0f);
                const float pocket = std::clamp((0.36f - chunk) * 3.0f, 0.0f, 1.0f);

                float r = 0.36f + fiber * 0.24f - pocket * 0.14f + fascia * 0.28f;
                float g = 0.032f + fiber * 0.035f - pocket * 0.015f + fascia * 0.18f;
                float b = 0.034f + fiber * 0.030f - pocket * 0.015f + fascia * 0.15f;
                r *= (1.0f - vein * 0.34f);
                g *= (1.0f - vein * 0.40f);
                b *= (1.0f - vein * 0.40f);

                const std::size_t p = static_cast<std::size_t>(y) * kTexSize + static_cast<std::size_t>(x);
                fleshH[p] = 0.45f * chunk + 0.40f * fiber + 0.15f * fascia - 0.22f * pocket;
                const std::size_t i = p * 4u;
                fleshAlb.rgba[i + 0] = static_cast<uint8_t>(std::clamp(r * 255.0f, 18.0f, 240.0f));
                fleshAlb.rgba[i + 1] = static_cast<uint8_t>(std::clamp(g * 255.0f, 5.0f, 195.0f));
                fleshAlb.rgba[i + 2] = static_cast<uint8_t>(std::clamp(b * 255.0f, 6.0f, 175.0f));
                const float rough = std::clamp(0.16f + fiber * 0.14f + fascia * 0.14f - pocket * 0.05f, 0.12f, 0.46f);
                fleshMr.rgba[i + 0] = 255u;
                fleshMr.rgba[i + 1] = static_cast<uint8_t>(rough * 255.0f);
                fleshMr.rgba[i + 2] = 0u;
            }
        }
        fleshAlb_ = uploadOwnImage(device, std::move(fleshAlb));
        fleshNrm_ = uploadOwnImage(device, U::buildNormalFromHeight("schism.flesh.normal", fleshH, kTexSize, 5.0f));
        fleshMr_ = uploadOwnImage(device, std::move(fleshMr));

        // 2) High-contrast bloody ivory cortical bone
        auto boneAlb = makeEmptyImage("schism.bone.albedo");
        auto boneMr = makeEmptyImage("schism.bone.mr");
        std::vector<float> boneH(static_cast<std::size_t>(kTexSize) * kTexSize, 0.5f);
        for (int y = 0; y < kTexSize; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(kTexSize);
            for (int x = 0; x < kTexSize; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(kTexSize);
                const float striation = U::fbmTile(u * 2.0f, v * 0.35f, 12, 131u);
                const float blotch = U::fbmTile(u, v, 5, 163u);
                const float blood = std::clamp((0.32f - v) * 2.3f + (blotch - 0.56f) * 1.1f, 0.0f, 1.0f);
                const float ivR = 0.88f + striation * 0.10f - blotch * 0.06f;
                const float ivG = 0.82f + striation * 0.09f - blotch * 0.08f;
                const float ivB = 0.69f + striation * 0.08f - blotch * 0.08f;
                const std::size_t p = static_cast<std::size_t>(y) * kTexSize + static_cast<std::size_t>(x);
                boneH[p] = striation * 0.65f + blotch * 0.35f;
                const std::size_t i = p * 4u;
                boneAlb.rgba[i + 0] = static_cast<uint8_t>(std::clamp((ivR * (1.0f - blood) + 0.34f * blood) * 255.0f, 24.0f, 250.0f));
                boneAlb.rgba[i + 1] = static_cast<uint8_t>(std::clamp((ivG * (1.0f - blood) + 0.032f * blood) * 255.0f, 6.0f, 244.0f));
                boneAlb.rgba[i + 2] = static_cast<uint8_t>(std::clamp((ivB * (1.0f - blood) + 0.030f * blood) * 255.0f, 6.0f, 228.0f));
                const float rough = std::clamp(0.46f - blood * 0.22f + striation * 0.10f, 0.18f, 0.64f);
                boneMr.rgba[i + 0] = 255u;
                boneMr.rgba[i + 1] = static_cast<uint8_t>(rough * 255.0f);
                boneMr.rgba[i + 2] = 0u;
            }
        }
        boneAlb_ = uploadOwnImage(device, std::move(boneAlb));
        boneNrm_ = uploadOwnImage(device, U::buildNormalFromHeight("schism.bone.normal", boneH, kTexSize, 3.4f));
        boneMr_ = uploadOwnImage(device, std::move(boneMr));

        // 3) Radial anatomical cross-section cap (skin/fat rim -> muscle ring -> ivory bone -> dark marrow)
        auto capAlb = makeEmptyImage("schism.cap_organic.albedo", false);
        auto capMr = makeEmptyImage("schism.cap_organic.mr", false);
        std::vector<float> capH(static_cast<std::size_t>(kTexSize) * kTexSize, 0.5f);
        for (int y = 0; y < kTexSize; ++y) {
            const float ny = (static_cast<float>(y) / static_cast<float>(kTexSize - 1)) * 2.0f - 1.0f;
            for (int x = 0; x < kTexSize; ++x) {
                const float nx = (static_cast<float>(x) / static_cast<float>(kTexSize - 1)) * 2.0f - 1.0f;
                const float ang = std::atan2(ny, nx);
                const float n1 = U::fbmTile(nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, 6, 241u);
                const float rad = std::hypot(nx, ny) + (n1 - 0.5f) * 0.14f + 0.04f * std::sin(ang * 5.0f);
                float r = 0.42f, g = 0.038f, b = 0.040f, rough = 0.20f, hVal = 0.50f;
                if (rad < 0.17f) {
                    // Dark crimson bone marrow core
                    r = 0.22f + n1 * 0.10f; g = 0.018f; b = 0.020f; rough = 0.16f; hVal = 0.30f;
                } else if (rad < 0.34f) {
                    // Crisp readable ivory cortical bone ring
                    r = 0.86f + (n1 - 0.5f) * 0.10f;
                    g = 0.79f + (n1 - 0.5f) * 0.10f;
                    b = 0.65f + (n1 - 0.5f) * 0.08f;
                    rough = 0.42f; hVal = 0.85f;
                } else if (rad < 0.82f) {
                    // Striated muscle bundles with pale fascia lines
                    const float bundles = U::fbmTile(std::cos(ang) * 0.3f + 0.5f, rad * 1.4f, 8, 257u);
                    const float fascia = std::clamp((bundles - 0.68f) * 4.0f, 0.0f, 1.0f);
                    r = 0.38f + bundles * 0.22f + fascia * 0.30f;
                    g = 0.030f + bundles * 0.032f + fascia * 0.22f;
                    b = 0.032f + bundles * 0.028f + fascia * 0.18f;
                    rough = 0.18f + fascia * 0.18f;
                    hVal = 0.45f + bundles * 0.25f;
                } else {
                    // Subcutaneous fat & bruised dark rim
                    r = 0.58f - (rad - 0.82f) * 1.2f;
                    g = 0.22f - (rad - 0.82f) * 0.6f;
                    b = 0.14f - (rad - 0.82f) * 0.4f;
                    rough = 0.30f; hVal = 0.62f;
                }
                const std::size_t p = static_cast<std::size_t>(y) * kTexSize + static_cast<std::size_t>(x);
                capH[p] = hVal;
                const std::size_t i = p * 4u;
                capAlb.rgba[i + 0] = static_cast<uint8_t>(std::clamp(r * 255.0f, 16.0f, 248.0f));
                capAlb.rgba[i + 1] = static_cast<uint8_t>(std::clamp(g * 255.0f, 4.0f, 238.0f));
                capAlb.rgba[i + 2] = static_cast<uint8_t>(std::clamp(b * 255.0f, 4.0f, 224.0f));
                capMr.rgba[i + 0] = 255u;
                capMr.rgba[i + 1] = static_cast<uint8_t>(std::clamp(rough, 0.12f, 0.70f) * 255.0f);
                capMr.rgba[i + 2] = 0u;
            }
        }
        orgCapAlb_ = uploadOwnImage(device, std::move(capAlb));
        orgCapNrm_ = uploadOwnImage(device, U::buildNormalFromHeight("schism.cap_organic.normal", capH, kTexSize, 4.0f, false));
        orgCapMr_ = uploadOwnImage(device, std::move(capMr));
    }

    void buildDecalTextures(gfx::Device& device) {
        using U = ProceduralPbrUtil;

        auto makeSplatter = [&](const char* prefix, uint32_t seed, bool elongated,
                                float baseR, float baseG, float baseB,
                                int& outAlb, int& outNrm) {
            auto alb = makeEmptyImage((std::string(prefix) + ".albedo").c_str(), false);
            std::vector<float> hMap(static_cast<std::size_t>(kTexSize) * kTexSize, 0.0f);
            struct Drop { float cx, cy, r; };
            const Drop drops[9] = {
                { 0.52f,  0.34f, 0.085f}, {-0.56f,  0.22f, 0.068f}, { 0.28f, -0.58f, 0.072f},
                {-0.38f, -0.48f, 0.055f}, { 0.64f, -0.18f, 0.048f}, {-0.14f,  0.65f, 0.052f},
                {-0.64f, -0.12f, 0.042f}, { 0.14f,  0.76f, 0.044f}, {-0.08f, -0.76f, 0.040f}
            };
            for (int y = 0; y < kTexSize; ++y) {
                const float ny = (static_cast<float>(y) / static_cast<float>(kTexSize - 1)) * 2.0f - 1.0f;
                for (int x = 0; x < kTexSize; ++x) {
                    const float nx = (static_cast<float>(x) / static_cast<float>(kTexSize - 1)) * 2.0f - 1.0f;
                    const float sx = elongated ? nx * 1.48f : nx;
                    const float sy = elongated ? ny * 0.72f : ny;
                    const float dist = std::hypot(sx, sy);
                    const float ang = std::atan2(sy, sx);
                    const float n1 = U::fbmTile(nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, 6, seed);
                    const float lobe = (elongated ? 0.52f : 0.58f) +
                                       0.13f * std::sin(ang * 3.0f + 0.6f) +
                                       0.09f * std::cos(ang * 5.0f - 1.1f) +
                                       0.07f * std::sin(ang * 7.0f + 2.2f) +
                                       (n1 - 0.5f) * 0.30f;
                    float cov = std::clamp((lobe - dist) * 9.5f + 0.5f, 0.0f, 1.0f);
                    for (const auto& d : drops) {
                        const float dx = elongated ? (nx - d.cx * 0.65f) : (nx - d.cx);
                        const float dy = elongated ? (ny - d.cy * 1.15f) : (ny - d.cy);
                        const float dc = std::clamp((d.r + (n1 - 0.5f) * 0.03f - std::hypot(dx, dy)) * 18.0f + 0.5f, 0.0f, 1.0f);
                        cov = std::max(cov, dc);
                    }
                    const float inner = std::clamp(1.0f - dist / std::max(0.15f, lobe), 0.0f, 1.0f);
                    const float shade = 0.78f + (1.0f - inner) * 0.32f + (n1 - 0.5f) * 0.14f;
                    const std::size_t p = static_cast<std::size_t>(y) * kTexSize + static_cast<std::size_t>(x);
                    hMap[p] = cov * (0.65f + 0.35f * inner) + n1 * 0.08f * cov;
                    const std::size_t i = p * 4u;
                    alb.rgba[i + 0] = static_cast<uint8_t>(std::clamp(baseR * shade * 255.0f, 6.0f, 245.0f));
                    alb.rgba[i + 1] = static_cast<uint8_t>(std::clamp(baseG * shade * 255.0f, 3.0f, 245.0f));
                    alb.rgba[i + 2] = static_cast<uint8_t>(std::clamp(baseB * shade * 255.0f, 3.0f, 245.0f));
                    alb.rgba[i + 3] = static_cast<uint8_t>(std::clamp(cov * 255.0f, 0.0f, 255.0f));
                }
            }
            outAlb = uploadOwnImage(device, std::move(alb));
            outNrm = uploadOwnImage(device, U::buildNormalFromHeight((std::string(prefix) + ".normal").c_str(), hMap, kTexSize, 2.4f, false));
        };

        makeSplatter("schism.blood_pool", 509u, false, 0.48f, 0.022f, 0.024f, poolAlb_, poolNrm_);
        makeSplatter("schism.wall_blood_burst", 547u, false, 0.54f, 0.024f, 0.026f, wallBurstAlb_, wallBurstNrm_);
        makeSplatter("schism.wall_blood_streak", 593u, true, 0.50f, 0.022f, 0.024f, wallStreakAlb_, wallStreakNrm_);
        makeSplatter("schism.mech_oil", 641u, false, 0.055f, 0.052f, 0.060f, oilAlb_, oilNrm_);
        makeSplatter("schism.spider_ichor", 683u, false, 0.36f, 0.58f, 0.08f, ichorSplatAlb_, ichorSplatNrm_);

        // High-contrast bullet entry & exit wound decals (readable even on dark-navy cloth!)
        auto makeWoundPatch = [&](const char* prefix, bool isExit, uint32_t seed,
                                  int& outAlb, int& outNrm, int& outMr) {
            auto alb = makeEmptyImage((std::string(prefix) + ".albedo").c_str(), false);
            auto mr = makeEmptyImage((std::string(prefix) + ".mr").c_str(), false);
            std::vector<float> hMap(static_cast<std::size_t>(kTexSize) * kTexSize, 0.5f);
            for (int y = 0; y < kTexSize; ++y) {
                const float ny = (static_cast<float>(y) / static_cast<float>(kTexSize - 1)) * 2.0f - 1.0f;
                for (int x = 0; x < kTexSize; ++x) {
                    const float nx = (static_cast<float>(x) / static_cast<float>(kTexSize - 1)) * 2.0f - 1.0f;
                    const float dist = std::hypot(nx, ny);
                    const float ang = std::atan2(ny, nx);
                    const float n1 = U::fbmTile(nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, 8, seed);
                    const float n2 = U::fbmTile(nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, 16, seed + 41u);
                    const float jag = isExit
                        ? (0.14f * std::sin(ang * 5.0f + 0.7f) + 0.10f * std::cos(ang * 7.0f - 1.1f) + (n1 - 0.5f) * 0.24f)
                        : (0.045f * std::sin(ang * 4.0f + 0.3f) + (n1 - 0.5f) * 0.11f);
                    const float outerR = (isExit ? 0.80f : 0.74f) + jag;
                    const float coreR = (isExit ? 0.34f : 0.28f) + jag * 0.45f;
                    const float lipR = (isExit ? 0.52f : 0.44f) + jag * 0.60f;
                    const float cov = std::clamp((outerR - dist) * 10.5f + 0.5f, 0.0f, 1.0f);
                    const float core = std::clamp((coreR - dist) * 14.0f + 0.5f, 0.0f, 1.0f);
                    const float lip = std::clamp((lipR - dist) * 10.0f + 0.5f, 0.0f, 1.0f) * (1.0f - core);
                    const float halo = std::clamp((outerR - dist) / std::max(0.08f, outerR - lipR), 0.0f, 1.0f);

                    // Bright torn tissue/frayed fabric lip around deep dark-crimson core for readability on dark shirts
                    float r = 0.46f * halo + 0.62f * lip + (n2 - 0.5f) * 0.07f;
                    float g = 0.032f * halo + 0.16f * lip;
                    float b = 0.034f * halo + 0.13f * lip;
                    if (core > 0.45f) {
                        r = 0.035f + (1.0f - core) * 0.10f;
                        g = 0.005f;
                        b = 0.006f;
                    }
                    const std::size_t p = static_cast<std::size_t>(y) * kTexSize + static_cast<std::size_t>(x);
                    hMap[p] = 0.55f - 0.50f * core + 0.22f * lip + (n2 - 0.5f) * 0.08f;
                    const std::size_t i = p * 4u;
                    alb.rgba[i + 0] = static_cast<uint8_t>(std::clamp(r * 255.0f, 6.0f, 225.0f));
                    alb.rgba[i + 1] = static_cast<uint8_t>(std::clamp(g * 255.0f, 2.0f, 120.0f));
                    alb.rgba[i + 2] = static_cast<uint8_t>(std::clamp(b * 255.0f, 2.0f, 105.0f));
                    alb.rgba[i + 3] = static_cast<uint8_t>(std::clamp(cov * 255.0f, 0.0f, 255.0f));
                    const float rough = std::clamp(0.16f + (1.0f - lip) * 0.18f + core * 0.28f, 0.14f, 0.62f);
                    mr.rgba[i + 0] = 255u;
                    mr.rgba[i + 1] = static_cast<uint8_t>(rough * 255.0f);
                    mr.rgba[i + 2] = 0u;
                }
            }
            outAlb = uploadOwnImage(device, std::move(alb));
            outNrm = uploadOwnImage(device, U::buildNormalFromHeight((std::string(prefix) + ".normal").c_str(), hMap, kTexSize, 4.4f, false));
            outMr = uploadOwnImage(device, std::move(mr));
        };
        makeWoundPatch("schism.bullet_hole", false, 613u, holeAlb_, holeNrm_, holeMr_);
        makeWoundPatch("schism.exit_wound", true, 911u, exitAlb_, exitNrm_, exitMr_);
    }

    void buildStructuralTextures(gfx::Device& device) {
        using U = ProceduralPbrUtil;

        // Concrete exterior & rubble cross-section cap
        auto concAlb = makeEmptyImage("schism.concrete.albedo");
        auto concCapAlb = makeEmptyImage("schism.concrete_cap.albedo");
        std::vector<float> concH(static_cast<std::size_t>(kTexSize) * kTexSize, 0.5f);
        std::vector<float> rubbleH(static_cast<std::size_t>(kTexSize) * kTexSize, 0.5f);
        for (int y = 0; y < kTexSize; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(kTexSize);
            for (int x = 0; x < kTexSize; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(kTexSize);
                const float base = U::fbmTile(u, v, 6, 701u);
                const float grain = U::fbmTile(u, v, 24, 733u);
                const float agg = U::fbmTile(u, v, 14, 761u);
                const std::size_t p = static_cast<std::size_t>(y) * kTexSize + static_cast<std::size_t>(x);
                concH[p] = base * 0.55f + grain * 0.45f;
                rubbleH[p] = agg * 0.65f + grain * 0.35f;
                const std::size_t i = p * 4u;
                const float c = 0.44f + (base - 0.5f) * 0.14f + (grain - 0.5f) * 0.08f;
                concAlb.rgba[i + 0] = static_cast<uint8_t>(std::clamp(c * 255.0f, 60.0f, 200.0f));
                concAlb.rgba[i + 1] = static_cast<uint8_t>(std::clamp((c * 0.99f) * 255.0f, 60.0f, 200.0f));
                concAlb.rgba[i + 2] = static_cast<uint8_t>(std::clamp((c * 0.96f) * 255.0f, 60.0f, 200.0f));

                // Rough exposed aggregate interior with subtle dark pores and pale crushed lime flecks
                const float fleck = agg > 0.68f ? 0.18f : (agg < 0.30f ? -0.16f : 0.0f);
                const float rc = 0.52f + (grain - 0.5f) * 0.18f + fleck;
                concCapAlb.rgba[i + 0] = static_cast<uint8_t>(std::clamp(rc * 255.0f, 55.0f, 225.0f));
                concCapAlb.rgba[i + 1] = static_cast<uint8_t>(std::clamp((rc * 0.97f) * 255.0f, 55.0f, 220.0f));
                concCapAlb.rgba[i + 2] = static_cast<uint8_t>(std::clamp((rc * 0.93f) * 255.0f, 55.0f, 215.0f));
            }
        }
        concAlb_ = uploadOwnImage(device, std::move(concAlb));
        concNrm_ = uploadOwnImage(device, U::buildNormalFromHeight("schism.concrete.normal", concH, kTexSize, 2.8f));
        concCapAlb_ = uploadOwnImage(device, std::move(concCapAlb));
        concCapNrm_ = uploadOwnImage(device, U::buildNormalFromHeight("schism.concrete_cap.normal", rubbleH, kTexSize, 6.0f));

        // Conchoidal frosted fracture normal map for broken glass edges
        std::vector<float> glassH(static_cast<std::size_t>(kTexSize) * kTexSize, 0.5f);
        for (int y = 0; y < kTexSize; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(kTexSize);
            for (int x = 0; x < kTexSize; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(kTexSize);
                const float ripple = std::sin(u * 28.0f + U::fbmTile(u, v, 6, 809u) * 5.0f) * 0.5f + 0.5f;
                const float chip = U::fbmTile(u, v, 16, 827u);
                glassH[static_cast<std::size_t>(y) * kTexSize + static_cast<std::size_t>(x)] = ripple * 0.55f + chip * 0.45f;
            }
        }
        glassEdgeNrm_ = uploadOwnImage(device, U::buildNormalFromHeight("schism.glass_edge.normal", glassH, kTexSize, 4.5f));
    }

    void buildMechAndSpiderTextures(gfx::Device& device) {
        using U = ProceduralPbrUtil;

        // 1) Combat Mech brushed military olive-gunmetal armor & sheared internals cap
        auto armorAlb = makeEmptyImage("schism.mech_armor.albedo");
        auto armorMr = makeEmptyImage("schism.mech_armor.mr");
        auto shearAlb = makeEmptyImage("schism.mech_shear.albedo");
        std::vector<float> armorH(static_cast<std::size_t>(kTexSize) * kTexSize, 0.5f);
        std::vector<float> shearH(static_cast<std::size_t>(kTexSize) * kTexSize, 0.5f);
        for (int y = 0; y < kTexSize; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(kTexSize);
            for (int x = 0; x < kTexSize; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(kTexSize);
                const float brush = U::fbmTile(u * 4.0f, v * 0.5f, 8, 907u);
                const float wear = U::fbmTile(u, v, 6, 941u);
                const bool seam = (x % 64 < 2) || (y % 64 < 2);
                const float edgeWear = (x % 64 == 2 || y % 64 == 2) ? 0.16f : 0.0f;
                const std::size_t p = static_cast<std::size_t>(y) * kTexSize + static_cast<std::size_t>(x);
                armorH[p] = seam ? 0.18f : (0.52f + brush * 0.14f);
                const std::size_t i = p * 4u;
                const float shade = seam ? 0.42f : (0.92f + (brush - 0.5f) * 0.12f + edgeWear);
                armorAlb.rgba[i + 0] = static_cast<uint8_t>(std::clamp(0.24f * shade * 255.0f, 18.0f, 210.0f));
                armorAlb.rgba[i + 1] = static_cast<uint8_t>(std::clamp(0.28f * shade * 255.0f, 20.0f, 215.0f));
                armorAlb.rgba[i + 2] = static_cast<uint8_t>(std::clamp(0.23f * shade * 255.0f, 18.0f, 205.0f));
                armorMr.rgba[i + 0] = 255u;
                armorMr.rgba[i + 1] = static_cast<uint8_t>(std::clamp(0.38f + wear * 0.18f - edgeWear, 0.20f, 0.72f) * 255.0f);
                armorMr.rgba[i + 2] = static_cast<uint8_t>((edgeWear > 0.0f ? 0.90f : 0.72f) * 255.0f);

                // Sheared metal & internal conduit grid
                const float grid = ((x / 16 + y / 16) & 1) ? 0.20f : 0.10f;
                const float sparks = U::fbmTile(u, v, 12, 971u);
                shearH[p] = grid * 2.5f + sparks * 0.4f;
                const float sc = 0.28f + grid + (sparks - 0.5f) * 0.18f;
                shearAlb.rgba[i + 0] = static_cast<uint8_t>(std::clamp((sc + 0.08f) * 255.0f, 20.0f, 230.0f));
                shearAlb.rgba[i + 1] = static_cast<uint8_t>(std::clamp(sc * 255.0f, 18.0f, 215.0f));
                shearAlb.rgba[i + 2] = static_cast<uint8_t>(std::clamp((sc * 0.92f) * 255.0f, 16.0f, 210.0f));
            }
        }
        mechArmorAlb_ = uploadOwnImage(device, std::move(armorAlb));
        mechArmorNrm_ = uploadOwnImage(device, U::buildNormalFromHeight("schism.mech_armor.normal", armorH, kTexSize, 3.6f));
        mechArmorMr_ = uploadOwnImage(device, std::move(armorMr));
        mechShearAlb_ = uploadOwnImage(device, std::move(shearAlb));
        mechShearNrm_ = uploadOwnImage(device, U::buildNormalFromHeight("schism.mech_shear.normal", shearH, kTexSize, 5.2f));

        // 2) Mech scorched armor hole decal (dark curled-steel puncture + bright silver bevel ring)
        auto mHoleAlb = makeEmptyImage("schism.mech_hole.albedo", false);
        auto mHoleMr = makeEmptyImage("schism.mech_hole.mr", false);
        std::vector<float> mHoleH(static_cast<std::size_t>(kTexSize) * kTexSize, 0.5f);
        for (int y = 0; y < kTexSize; ++y) {
            const float ny = (static_cast<float>(y) / static_cast<float>(kTexSize - 1)) * 2.0f - 1.0f;
            for (int x = 0; x < kTexSize; ++x) {
                const float nx = (static_cast<float>(x) / static_cast<float>(kTexSize - 1)) * 2.0f - 1.0f;
                const float dist = std::hypot(nx, ny);
                const float ang = std::atan2(ny, nx);
                const float n1 = U::fbmTile(nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, 8, 997u);
                const float jag = 0.08f * std::sin(ang * 6.0f) + (n1 - 0.5f) * 0.16f;
                const float cov = std::clamp((0.76f + jag - dist) * 11.0f + 0.5f, 0.0f, 1.0f);
                const float core = std::clamp((0.32f + jag * 0.5f - dist) * 15.0f + 0.5f, 0.0f, 1.0f);
                const float curl = std::clamp((0.48f + jag * 0.7f - dist) * 12.0f + 0.5f, 0.0f, 1.0f) * (1.0f - core);
                const float val = core > 0.5f ? 0.04f : (curl > 0.3f ? 0.72f : 0.12f);
                const std::size_t p = static_cast<std::size_t>(y) * kTexSize + static_cast<std::size_t>(x);
                mHoleH[p] = 0.50f - 0.45f * core + 0.35f * curl;
                const std::size_t i = p * 4u;
                mHoleAlb.rgba[i + 0] = static_cast<uint8_t>(std::clamp(val * 255.0f, 8.0f, 235.0f));
                mHoleAlb.rgba[i + 1] = static_cast<uint8_t>(std::clamp((val * 0.96f) * 255.0f, 8.0f, 230.0f));
                mHoleAlb.rgba[i + 2] = static_cast<uint8_t>(std::clamp((val * 0.90f) * 255.0f, 8.0f, 225.0f));
                mHoleAlb.rgba[i + 3] = static_cast<uint8_t>(std::clamp(cov * 255.0f, 0.0f, 255.0f));
                mHoleMr.rgba[i + 0] = 255u;
                mHoleMr.rgba[i + 1] = static_cast<uint8_t>((curl > 0.3f ? 0.24f : 0.68f) * 255.0f);
                mHoleMr.rgba[i + 2] = static_cast<uint8_t>((curl > 0.3f ? 0.92f : 0.20f) * 255.0f);
            }
        }
        mechHoleAlb_ = uploadOwnImage(device, std::move(mHoleAlb));
        mechHoleNrm_ = uploadOwnImage(device, U::buildNormalFromHeight("schism.mech_hole.normal", mHoleH, kTexSize, 4.8f, false));
        mechHoleMr_ = uploadOwnImage(device, std::move(mHoleMr));

        // 3) Spider iridescent dark chitin carapace & radial amber-green ichor cap
        auto chitinAlb = makeEmptyImage("schism.chitin.albedo");
        auto chitinCapAlb = makeEmptyImage("schism.ichor_cap.albedo", false);
        std::vector<float> chitinH(static_cast<std::size_t>(kTexSize) * kTexSize, 0.5f);
        std::vector<float> ichorCapH(static_cast<std::size_t>(kTexSize) * kTexSize, 0.5f);
        for (int y = 0; y < kTexSize; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(kTexSize);
            const float ny = (static_cast<float>(y) / static_cast<float>(kTexSize - 1)) * 2.0f - 1.0f;
            for (int x = 0; x < kTexSize; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(kTexSize);
                const float nx = (static_cast<float>(x) / static_cast<float>(kTexSize - 1)) * 2.0f - 1.0f;
                const float plate = U::fbmTile(u * 2.0f, v * 2.0f, 6, 1031u);
                const float ridge = std::sin(v * U::kTwoPi * 6.0f + plate * 2.2f) * 0.5f + 0.5f;
                const std::size_t p = static_cast<std::size_t>(y) * kTexSize + static_cast<std::size_t>(x);
                chitinH[p] = ridge * 0.45f + plate * 0.55f;
                const std::size_t i = p * 4u;
                chitinAlb.rgba[i + 0] = static_cast<uint8_t>(std::clamp((0.12f + plate * 0.14f + ridge * 0.06f) * 255.0f, 14.0f, 140.0f));
                chitinAlb.rgba[i + 1] = static_cast<uint8_t>(std::clamp((0.10f + plate * 0.11f) * 255.0f, 12.0f, 115.0f));
                chitinAlb.rgba[i + 2] = static_cast<uint8_t>(std::clamp((0.08f + plate * 0.07f) * 255.0f, 10.0f, 95.0f));

                const float rad = std::hypot(nx, ny) + (plate - 0.5f) * 0.12f;
                const bool rim = rad > 0.78f;
                ichorCapH[p] = rim ? 0.78f : (0.35f + plate * 0.30f);
                chitinCapAlb.rgba[i + 0] = static_cast<uint8_t>((rim ? 0.14f : (0.38f + plate * 0.24f)) * 255.0f);
                chitinCapAlb.rgba[i + 1] = static_cast<uint8_t>((rim ? 0.11f : (0.64f + plate * 0.22f)) * 255.0f);
                chitinCapAlb.rgba[i + 2] = static_cast<uint8_t>((rim ? 0.08f : (0.09f + plate * 0.08f)) * 255.0f);
            }
        }
        chitinAlb_ = uploadOwnImage(device, std::move(chitinAlb));
        chitinNrm_ = uploadOwnImage(device, U::buildNormalFromHeight("schism.chitin.normal", chitinH, kTexSize, 3.8f));
        ichorCapAlb_ = uploadOwnImage(device, std::move(chitinCapAlb));
        ichorCapNrm_ = uploadOwnImage(device, U::buildNormalFromHeight("schism.ichor_cap.normal", ichorCapH, kTexSize, 3.6f, false));
    }

    void buildMaterialDescriptors() {
        using namespace render;
        auto& T = templates_;
        auto set = [&](SchismMaterialId id) -> Material& { return T[static_cast<std::size_t>(id)]; };

        {
            auto& m = set(SchismMaterialId::OrganicFlesh);
            m.name = "schism.organic_flesh";
            m.baseTex = fleshAlb_; m.normalTex = fleshNrm_; m.mrTex = fleshMr_;
            m.normalScale = 1.15f; m.roughness = 1.0f; m.metallic = 0.0f;
            m.sssStrength = 0.22f; m.sssColor = {0.60f, 0.05f, 0.04f};
        }
        {
            auto& m = set(SchismMaterialId::OrganicBone);
            m.name = "schism.organic_bone";
            m.baseTex = boneAlb_; m.normalTex = boneNrm_; m.mrTex = boneMr_;
            m.normalScale = 0.95f; m.roughness = 1.0f; m.metallic = 0.0f;
        }
        {
            auto& m = set(SchismMaterialId::OrganicMarrow);
            m.name = "schism.organic_marrow";
            m.baseColor = {0.26f, 0.018f, 0.020f, 1.0f};
            m.baseTex = fleshAlb_; m.normalTex = fleshNrm_;
            m.roughness = 0.20f; m.metallic = 0.0f;
        }
        {
            auto& m = set(SchismMaterialId::OrganicCrossSectionCap);
            m.name = "schism.organic_cap";
            m.baseTex = orgCapAlb_; m.normalTex = orgCapNrm_; m.mrTex = orgCapMr_;
            m.normalScale = 1.10f; m.roughness = 1.0f; m.metallic = 0.0f;
            m.sssStrength = 0.20f; m.sssColor = {0.58f, 0.05f, 0.04f};
        }
        {
            auto& m = set(SchismMaterialId::BloodPool);
            m.name = "schism.blood_pool";
            m.baseColor = {0.15f, 0.009f, 0.012f, 1.0f};
            m.baseTex = poolAlb_; m.normalTex = poolNrm_;
            m.roughness = 0.34f; m.metallic = 0.0f;
            m.alpha = AlphaMode::Mask; m.alphaCutoff = 0.42f;
            m.doubleSided = true; m.castShadow = false; m.receiveShadow = true;
        }
        {
            auto& m = set(SchismMaterialId::BulletHole);
            m.name = "schism.bullet_hole";
            m.baseTex = holeAlb_; m.normalTex = holeNrm_; m.mrTex = holeMr_;
            m.normalScale = 1.30f; m.roughness = 1.0f;
            m.alpha = AlphaMode::Mask; m.alphaCutoff = 0.44f;
            m.doubleSided = true; m.castShadow = false; m.receiveShadow = true;
        }
        {
            auto& m = set(SchismMaterialId::ExitWound);
            m.name = "schism.exit_wound";
            m.baseTex = exitAlb_; m.normalTex = exitNrm_; m.mrTex = exitMr_;
            m.normalScale = 1.30f; m.roughness = 1.0f;
            m.alpha = AlphaMode::Mask; m.alphaCutoff = 0.44f;
            m.doubleSided = true; m.castShadow = false; m.receiveShadow = true;
        }
        {
            auto& m = set(SchismMaterialId::WallBloodBurst);
            m.name = "schism.wall_blood_burst";
            m.baseTex = wallBurstAlb_; m.normalTex = wallBurstNrm_;
            m.roughness = 0.20f; m.alpha = AlphaMode::Mask; m.alphaCutoff = 0.42f;
            m.doubleSided = true; m.castShadow = false; m.receiveShadow = true;
        }
        {
            auto& m = set(SchismMaterialId::WallBloodStreak);
            m.name = "schism.wall_blood_streak";
            m.baseTex = wallStreakAlb_; m.normalTex = wallStreakNrm_;
            m.roughness = 0.22f; m.alpha = AlphaMode::Mask; m.alphaCutoff = 0.42f;
            m.doubleSided = true; m.castShadow = false; m.receiveShadow = true;
        }
        {
            auto& m = set(SchismMaterialId::ConcreteExterior);
            m.name = "schism.concrete_ext";
            m.baseTex = concAlb_; m.normalTex = concNrm_;
            m.roughness = 0.86f; m.metallic = 0.0f;
        }
        {
            auto& m = set(SchismMaterialId::ConcreteRubbleCap);
            m.name = "schism.concrete_cap";
            m.baseTex = concCapAlb_; m.normalTex = concCapNrm_;
            m.normalScale = 1.35f; m.roughness = 0.92f; m.metallic = 0.0f;
        }
        {
            auto& m = set(SchismMaterialId::GlassExterior);
            m.name = "schism.glass_ext";
            m.baseColor = {0.72f, 0.88f, 0.95f, 0.30f};
            m.roughness = 0.05f; m.metallic = 0.0f;
            m.alpha = AlphaMode::Blend; m.doubleSided = true;
            m.castShadow = false; m.receiveShadow = true;
            m.subsurface.mode = SubsurfaceMode::Thin;
            m.subsurface.thinTransmission = 0.78f;
            m.subsurface.ior = 1.52f;
            m.subsurface.transmissionTint = {0.82f, 0.94f, 1.0f};
        }
        {
            auto& m = set(SchismMaterialId::GlassFrostedCap);
            m.name = "schism.glass_cap";
            m.baseColor = {0.85f, 0.95f, 0.99f, 0.76f};
            m.normalTex = glassEdgeNrm_; m.normalScale = 1.25f;
            m.roughness = 0.22f; m.metallic = 0.0f;
            m.alpha = AlphaMode::Blend; m.doubleSided = true;
            m.castShadow = false; m.receiveShadow = true;
        }
        {
            auto& m = set(SchismMaterialId::MechArmor);
            m.name = "schism.mech_armor";
            m.baseTex = mechArmorAlb_; m.normalTex = mechArmorNrm_; m.mrTex = mechArmorMr_;
            m.normalScale = 1.10f; m.roughness = 1.0f; m.metallic = 1.0f;
        }
        {
            auto& m = set(SchismMaterialId::MechFrame);
            m.name = "schism.mech_frame";
            m.baseColor = {0.22f, 0.24f, 0.27f, 1.0f};
            m.normalTex = mechShearNrm_; m.roughness = 0.34f; m.metallic = 0.84f;
        }
        {
            auto& m = set(SchismMaterialId::MechShearedCap);
            m.name = "schism.mech_sheared_cap";
            m.baseTex = mechShearAlb_; m.normalTex = mechShearNrm_;
            m.normalScale = 1.25f; m.roughness = 0.36f; m.metallic = 0.78f;
            m.emissive = {0.95f, 0.28f, 0.05f}; m.emissiveStrength = 1.2f;
        }
        {
            auto& m = set(SchismMaterialId::MechReactorCore);
            m.name = "schism.mech_reactor";
            m.baseColor = {0.16f, 0.65f, 0.95f, 1.0f};
            m.roughness = 0.18f; m.metallic = 0.25f;
            m.emissive = {0.22f, 1.10f, 1.65f}; m.emissiveStrength = 1.6f;
        }
        {
            auto& m = set(SchismMaterialId::MechArmorHole);
            m.name = "schism.mech_armor_hole";
            m.baseTex = mechHoleAlb_; m.normalTex = mechHoleNrm_; m.mrTex = mechHoleMr_;
            m.normalScale = 1.30f; m.roughness = 1.0f; m.metallic = 1.0f;
            m.alpha = AlphaMode::Mask; m.alphaCutoff = 0.45f;
            m.doubleSided = true; m.castShadow = false; m.receiveShadow = true;
        }
        {
            auto& m = set(SchismMaterialId::MechOilSplat);
            m.name = "schism.mech_oil_splat";
            m.baseTex = oilAlb_; m.normalTex = oilNrm_;
            m.roughness = 0.12f; m.metallic = 0.18f;
            m.alpha = AlphaMode::Mask; m.alphaCutoff = 0.42f;
            m.doubleSided = true; m.castShadow = false; m.receiveShadow = true;
        }
        {
            auto& m = set(SchismMaterialId::SpiderChitin);
            m.name = "schism.spider_chitin";
            m.baseTex = chitinAlb_; m.normalTex = chitinNrm_;
            m.normalScale = 1.15f; m.roughness = 0.26f; m.metallic = 0.14f;
        }
        {
            auto& m = set(SchismMaterialId::SpiderJoint);
            m.name = "schism.spider_joint";
            m.baseColor = {0.58f, 0.24f, 0.08f, 1.0f};
            m.normalTex = chitinNrm_; m.roughness = 0.34f; m.metallic = 0.08f;
        }
        {
            auto& m = set(SchismMaterialId::SpiderIchorCap);
            m.name = "schism.spider_ichor_cap";
            m.baseTex = ichorCapAlb_; m.normalTex = ichorCapNrm_;
            m.normalScale = 1.10f; m.roughness = 0.16f; m.metallic = 0.04f;
            m.sssStrength = 0.20f; m.sssColor = {0.42f, 0.72f, 0.10f};
        }
        {
            auto& m = set(SchismMaterialId::SpiderIchorSplat);
            m.name = "schism.spider_ichor_splat";
            m.baseTex = ichorSplatAlb_; m.normalTex = ichorSplatNrm_;
            m.roughness = 0.16f; m.metallic = 0.04f;
            m.alpha = AlphaMode::Mask; m.alphaCutoff = 0.42f;
            m.doubleSided = true; m.castShadow = false; m.receiveShadow = true;
        }
    }

    bool initialized_ = false;
    std::vector<render::Image> images_;
    std::array<render::Material, static_cast<std::size_t>(SchismMaterialId::Count)> templates_{};

    int fleshAlb_ = -1, fleshNrm_ = -1, fleshMr_ = -1;
    int boneAlb_ = -1, boneNrm_ = -1, boneMr_ = -1;
    int orgCapAlb_ = -1, orgCapNrm_ = -1, orgCapMr_ = -1;
    int poolAlb_ = -1, poolNrm_ = -1;
    int wallBurstAlb_ = -1, wallBurstNrm_ = -1;
    int wallStreakAlb_ = -1, wallStreakNrm_ = -1;
    int holeAlb_ = -1, holeNrm_ = -1, holeMr_ = -1;
    int exitAlb_ = -1, exitNrm_ = -1, exitMr_ = -1;
    int concAlb_ = -1, concNrm_ = -1, concCapAlb_ = -1, concCapNrm_ = -1;
    int glassEdgeNrm_ = -1;
    int mechArmorAlb_ = -1, mechArmorNrm_ = -1, mechArmorMr_ = -1;
    int mechShearAlb_ = -1, mechShearNrm_ = -1;
    int mechHoleAlb_ = -1, mechHoleNrm_ = -1, mechHoleMr_ = -1;
    int oilAlb_ = -1, oilNrm_ = -1;
    int chitinAlb_ = -1, chitinNrm_ = -1;
    int ichorCapAlb_ = -1, ichorCapNrm_ = -1;
    int ichorSplatAlb_ = -1, ichorSplatNrm_ = -1;
};

} // namespace aiverse::demo::anatomy_fps
