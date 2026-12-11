#pragma once
// Sculpted organic, mechanical, and arachnid gore/damage overlay meshes for Schism.
// All models borrow resident GPU textures from SchismMaterialBank (zero duplicate texture uploads).

#include "ProceduralPbrTextureUtil.h"
#include "SchismMaterialBank.h"
#include "engine/render/Model.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct OrganicGoreMeshSet final {
    // Organic VIVID humanoid assets
    std::array<std::unique_ptr<render::Model>, 3> gibModels;
    std::unique_ptr<render::Model> stumpFleshModel;
    std::unique_ptr<render::Model> stumpBoneModel;
    std::unique_ptr<render::Model> exposedRibsModel;
    std::unique_ptr<render::Model> bloodPoolModel;
    std::unique_ptr<render::Model> bulletHoleModel;
    std::unique_ptr<render::Model> exitWoundModel;
    std::unique_ptr<render::Model> cavityPlugModel;
    std::unique_ptr<render::Model> wallBloodBurstModel;
    std::unique_ptr<render::Model> wallBloodStreakModel;

    // Non-humanoid overlays (Combat Mech & 8-Legged Spider)
    std::unique_ptr<render::Model> mechArmorHoleModel;
    std::unique_ptr<render::Model> mechStumpCapModel;
    std::unique_ptr<render::Model> mechOilSplatModel;
    std::unique_ptr<render::Model> spiderIchorStumpModel;
    std::unique_ptr<render::Model> spiderIchorSplatModel;

    void init(gfx::Device& device, const SchismMaterialBank& bank) {
        stumpFleshModel = buildStumpFleshModel(device, bank);
        stumpBoneModel = buildStumpBoneModel(device, bank);
        exposedRibsModel = buildExposedRibsModel(device, bank);
        bloodPoolModel = buildPlanarDecalModel(device, bank, "gore/blood_pool", SchismMaterialId::BloodPool);
        bulletHoleModel = buildCuppedWoundPatch(device, bank, "gore/bullet_hole", SchismMaterialId::BulletHole);
        exitWoundModel = buildCuppedWoundPatch(device, bank, "gore/exit_wound", SchismMaterialId::ExitWound);
        cavityPlugModel = buildCavityPlugModel(device, bank);
        wallBloodBurstModel = buildPlanarDecalModel(device, bank, "gore/wall_blood_burst", SchismMaterialId::WallBloodBurst);
        wallBloodStreakModel = buildPlanarDecalModel(device, bank, "gore/wall_blood_streak", SchismMaterialId::WallBloodStreak);
        for (int v = 0; v < 3; ++v) {
            gibModels[static_cast<std::size_t>(v)] = buildGibModel(device, bank, v);
        }

        mechArmorHoleModel = buildCuppedWoundPatch(device, bank, "mech/armor_hole", SchismMaterialId::MechArmorHole);
        mechStumpCapModel = buildMechStumpCapModel(device, bank);
        mechOilSplatModel = buildPlanarDecalModel(device, bank, "mech/oil_splat", SchismMaterialId::MechOilSplat);
        spiderIchorStumpModel = buildSpiderIchorStumpModel(device, bank);
        spiderIchorSplatModel = buildPlanarDecalModel(device, bank, "spider/ichor_splat", SchismMaterialId::SpiderIchorSplat);
    }

    void shutdown(gfx::Device& device) {
        auto rel = [&](std::unique_ptr<render::Model>& m) {
            if (m) {
                render::releaseModel(device, *m);
                m.reset();
            }
        };
        for (auto& g : gibModels) rel(g);
        rel(stumpFleshModel);
        rel(stumpBoneModel);
        rel(exposedRibsModel);
        rel(bloodPoolModel);
        rel(bulletHoleModel);
        rel(exitWoundModel);
        rel(cavityPlugModel);
        rel(wallBloodBurstModel);
        rel(wallBloodStreakModel);
        rel(mechArmorHoleModel);
        rel(mechStumpCapModel);
        rel(mechOilSplatModel);
        rel(spiderIchorStumpModel);
        rel(spiderIchorSplatModel);
    }

    // Collects all resident gore/overlay/decal models for Wave 2 startup pipeline prewarming
    // (`Renderer3D::warmModelPipelinesChecked`) to eliminate mid-combat first-blood hitches.
    void collectWarmupModels(std::vector<const render::Model*>& out) const {
        auto add = [&](const std::unique_ptr<render::Model>& m) {
            if (m) out.push_back(m.get());
        };
        for (const auto& g : gibModels) add(g);
        add(stumpFleshModel);
        add(stumpBoneModel);
        add(exposedRibsModel);
        add(bloodPoolModel);
        add(bulletHoleModel);
        add(exitWoundModel);
        add(cavityPlugModel);
        add(wallBloodBurstModel);
        add(wallBloodStreakModel);
        add(mechArmorHoleModel);
        add(mechStumpCapModel);
        add(mechOilSplatModel);
        add(spiderIchorStumpModel);
        add(spiderIchorSplatModel);
    }

private:
    static void appendSculptedBlob(render::Model& model,
                                   int materialIndex,
                                   render::float3 center,
                                   render::float3 radii,
                                   uint32_t seed,
                                   int rings = 10,
                                   int segs = 14,
                                   float irregularity = 0.32f,
                                   float flattenBottom = 0.0f) {
        using namespace render;
        using U = ProceduralPbrUtil;
        const uint32_t firstV = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstI = static_cast<uint32_t>(model.indices.size());

        for (int r = 0; r <= rings; ++r) {
            const float vf = static_cast<float>(r) / static_cast<float>(rings);
            const float phi = vf * U::kPi;
            const float sinP = std::sin(phi);
            const float cosP = std::cos(phi);
            for (int s = 0; s <= segs; ++s) {
                const float uf = static_cast<float>(s) / static_cast<float>(segs);
                const float theta = uf * U::kTwoPi;
                const float3 dir{sinP * std::cos(theta), cosP, sinP * std::sin(theta)};
                const float disp = 1.0f + irregularity * U::organicNoise3(dir, seed);
                float3 local{dir.x * radii.x * disp, dir.y * radii.y * disp, dir.z * radii.z * disp};
                if (flattenBottom > 0.0f && local.y < -radii.y * (1.0f - flattenBottom)) {
                    const float lim = -radii.y * (1.0f - flattenBottom);
                    local.y = lim + (local.y - lim) * 0.25f;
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
                const uint32_t a = firstV + static_cast<uint32_t>(r * stride + s);
                const uint32_t b = a + static_cast<uint32_t>(stride);
                model.indices.push_back(a); model.indices.push_back(b); model.indices.push_back(a + 1u);
                model.indices.push_back(a + 1u); model.indices.push_back(b); model.indices.push_back(b + 1u);
            }
        }
        const uint32_t vCnt = static_cast<uint32_t>(model.vertices.size()) - firstV;
        const uint32_t iCnt = static_cast<uint32_t>(model.indices.size()) - firstI;
        U::recomputeSmoothNormalsAndTangents(model, firstV, vCnt, firstI, iCnt);
        Primitive prim;
        prim.material = materialIndex;
        prim.firstVertex = firstV; prim.vertexCount = vCnt;
        prim.firstIndex = firstI; prim.indexCount = iCnt;
        model.meshes[0].primitives.push_back(prim);
    }

    static void appendRadialCapDisc(render::Model& model,
                                    int materialIndex,
                                    render::float3 center,
                                    float radius,
                                    float domeHeight,
                                    int segs = 18) {
        using namespace render;
        using U = ProceduralPbrUtil;
        const uint32_t firstV = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstI = static_cast<uint32_t>(model.indices.size());
        ModelVertex cv;
        cv.pos = center + float3{0.0f, domeHeight, 0.0f};
        cv.nrm = {0.0f, 1.0f, 0.0f};
        cv.uv = {0.5f, 0.5f};
        cv.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
        cv.color = 0xffffffffu;
        model.vertices.push_back(cv);
        for (int s = 0; s <= segs; ++s) {
            const float ang = (static_cast<float>(s) / static_cast<float>(segs)) * U::kTwoPi;
            const float cs = std::cos(ang);
            const float sn = std::sin(ang);
            const float jitter = 1.0f + 0.08f * std::sin(ang * 3.0f) + 0.05f * std::cos(ang * 5.0f);
            ModelVertex rv;
            rv.pos = center + float3{cs * radius * jitter, 0.0f, sn * radius * jitter};
            rv.nrm = normalize({cs * 0.25f, 1.0f, sn * 0.25f});
            rv.uv = {0.5f + cs * 0.48f, 0.5f + sn * 0.48f};
            rv.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
            rv.color = 0xffffffffu;
            model.vertices.push_back(rv);
        }
        for (int s = 0; s < segs; ++s) {
            model.indices.push_back(firstV);
            model.indices.push_back(firstV + 2u + static_cast<uint32_t>(s));
            model.indices.push_back(firstV + 1u + static_cast<uint32_t>(s));
        }
        const uint32_t vCnt = static_cast<uint32_t>(model.vertices.size()) - firstV;
        const uint32_t iCnt = static_cast<uint32_t>(model.indices.size()) - firstI;
        U::recomputeSmoothNormalsAndTangents(model, firstV, vCnt, firstI, iCnt);
        Primitive prim;
        prim.material = materialIndex;
        prim.firstVertex = firstV; prim.vertexCount = vCnt;
        prim.firstIndex = firstI; prim.indexCount = iCnt;
        model.meshes[0].primitives.push_back(prim);
    }

    static void appendSnappedBone(render::Model& model,
                                  int boneMatIdx,
                                  int marrowMatIdx,
                                  render::float3 base,
                                  render::float3 dir,
                                  float lengthMeters,
                                  float radius,
                                  uint32_t seed) {
        using namespace render;
        using U = ProceduralPbrUtil;
        const float3 axis = normalize(dir);
        const float3 ref = std::abs(axis.y) < 0.9f ? float3{0.0f, 1.0f, 0.0f} : float3{1.0f, 0.0f, 0.0f};
        const float3 uAxis = normalize(cross(ref, axis));
        const float3 vAxis = cross(axis, uAxis);

        constexpr int kRings = 10;
        constexpr int kSegs = 14;
        const uint32_t firstV = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstI = static_cast<uint32_t>(model.indices.size());
        std::vector<float3> tipRing(static_cast<std::size_t>(kSegs + 1));

        for (int r = 0; r <= kRings; ++r) {
            const float t = static_cast<float>(r) / static_cast<float>(kRings);
            const float profile = 1.24f * std::exp(-t * 5.0f) + 0.78f + 0.14f * t;
            const float bend = std::sin(t * U::kPi) * radius * 0.32f;
            for (int s = 0; s <= kSegs; ++s) {
                const float uf = static_cast<float>(s) / static_cast<float>(kSegs);
                const float ang = uf * U::kTwoPi;
                const float splin = 0.24f * std::sin(ang * 2.0f + static_cast<float>(seed) * 0.7f) +
                                    0.14f * std::cos(ang * 3.0f - static_cast<float>(seed) * 1.1f) +
                                    0.08f * std::sin(ang * 5.0f + static_cast<float>(seed));
                const float zLen = lengthMeters * (t + (t * t * t) * splin);
                const float rad = radius * profile * (1.0f + 0.09f * std::sin(ang * 3.0f + t * 4.0f + static_cast<float>(seed))) *
                                  (t > 0.92f ? 0.88f : 1.0f);
                const float3 radial = uAxis * (std::cos(ang) * rad) + vAxis * (std::sin(ang) * rad);
                const float3 p = base + axis * zLen + uAxis * bend + radial;
                ModelVertex mv;
                mv.pos = p; mv.nrm = normalize(radial); mv.uv = {uf, t}; mv.color = 0xffffffffu;
                model.vertices.push_back(mv);
                if (r == kRings) tipRing[static_cast<std::size_t>(s)] = p;
            }
        }
        const int stride = kSegs + 1;
        for (int r = 0; r < kRings; ++r) {
            for (int s = 0; s < kSegs; ++s) {
                const uint32_t a = firstV + static_cast<uint32_t>(r * stride + s);
                const uint32_t b = a + static_cast<uint32_t>(stride);
                model.indices.push_back(a); model.indices.push_back(b); model.indices.push_back(a + 1u);
                model.indices.push_back(a + 1u); model.indices.push_back(b); model.indices.push_back(b + 1u);
            }
        }
        const uint32_t vCnt = static_cast<uint32_t>(model.vertices.size()) - firstV;
        const uint32_t iCnt = static_cast<uint32_t>(model.indices.size()) - firstI;
        U::recomputeSmoothNormalsAndTangents(model, firstV, vCnt, firstI, iCnt);
        Primitive bonePrim;
        bonePrim.material = boneMatIdx;
        bonePrim.firstVertex = firstV; bonePrim.vertexCount = vCnt;
        bonePrim.firstIndex = firstI; bonePrim.indexCount = iCnt;
        model.meshes[0].primitives.push_back(bonePrim);

        // Recessed crimson marrow cap inside the snapped tip
        const uint32_t mFirstV = static_cast<uint32_t>(model.vertices.size());
        const uint32_t mFirstI = static_cast<uint32_t>(model.indices.size());
        ModelVertex centerV;
        centerV.pos = base + axis * (lengthMeters * 0.88f);
        centerV.nrm = axis; centerV.uv = {0.5f, 0.5f};
        centerV.tangent = {uAxis.x, uAxis.y, uAxis.z, 1.0f};
        model.vertices.push_back(centerV);
        for (int s = 0; s <= kSegs; ++s) {
            ModelVertex rv;
            rv.pos = tipRing[static_cast<std::size_t>(s)];
            rv.nrm = axis; rv.uv = {static_cast<float>(s) / static_cast<float>(kSegs), 1.0f};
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
        using U = ProceduralPbrUtil;
        constexpr int kSteps = 10;
        constexpr int kSides = 8;
        const uint32_t firstV = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstI = static_cast<uint32_t>(model.indices.size());
        for (int i = 0; i <= kSteps; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(kSteps);
            const float a = t * spanRad;
            const float3 p{
                origin.x + sideSign * std::sin(a) * arcRadius,
                origin.y - t * 0.008f,
                origin.z + (std::cos(a) - 1.0f) * arcRadius * 0.85f
            };
            const float3 tanDir = normalize({sideSign * std::cos(a) * arcRadius, -0.008f, -std::sin(a) * arcRadius * 0.85f});
            const float3 up{0.0f, 1.0f, 0.0f};
            const float3 out = normalize(cross(tanDir, up) * sideSign);
            const float taper = 1.0f - t * 0.32f;
            for (int s = 0; s <= kSides; ++s) {
                const float uf = static_cast<float>(s) / static_cast<float>(kSides);
                const float ang = uf * U::kTwoPi;
                const float3 off = up * (std::sin(ang) * thickY * taper) + out * (std::cos(ang) * thickZ * taper);
                ModelVertex mv;
                mv.pos = p + off; mv.nrm = normalize(off); mv.uv = {uf, t}; mv.color = 0xffffffffu;
                model.vertices.push_back(mv);
            }
        }
        const int stride = kSides + 1;
        for (int i = 0; i < kSteps; ++i) {
            for (int s = 0; s < kSides; ++s) {
                const uint32_t a = firstV + static_cast<uint32_t>(i * stride + s);
                const uint32_t b = a + static_cast<uint32_t>(stride);
                model.indices.push_back(a); model.indices.push_back(b); model.indices.push_back(a + 1u);
                model.indices.push_back(a + 1u); model.indices.push_back(b); model.indices.push_back(b + 1u);
            }
        }
        const uint32_t vCnt = static_cast<uint32_t>(model.vertices.size()) - firstV;
        const uint32_t iCnt = static_cast<uint32_t>(model.indices.size()) - firstI;
        U::recomputeSmoothNormalsAndTangents(model, firstV, vCnt, firstI, iCnt);
        Primitive prim;
        prim.material = boneMatIdx;
        prim.firstVertex = firstV; prim.vertexCount = vCnt;
        prim.firstIndex = firstI; prim.indexCount = iCnt;
        model.meshes[0].primitives.push_back(prim);
    }

    static std::unique_ptr<render::Model> buildStumpFleshModel(gfx::Device& device, const SchismMaterialBank& bank) {
        auto m = std::make_unique<render::Model>();
        m->path = "gore/stump_flesh";
        m->meshes.push_back({"stump_flesh"});
        const int fleshMat = bank.bindMaterial(*m, SchismMaterialId::OrganicFlesh);
        const int capMat = bank.bindMaterial(*m, SchismMaterialId::OrganicCrossSectionCap);
        // Sculpted crimson collar + clearly readable anatomical cross-section cap on the top (+Y) cut face
        appendSculptedBlob(*m, fleshMat, {0.0f, -0.18f, 0.0f}, {1.02f, 0.62f, 1.02f}, 11u, 10, 14, 0.28f);
        appendSculptedBlob(*m, fleshMat, {0.42f, -0.26f, 0.28f}, {0.50f, 0.42f, 0.48f}, 27u, 8, 12, 0.34f);
        appendSculptedBlob(*m, fleshMat, {-0.38f, -0.24f, -0.30f}, {0.48f, 0.40f, 0.50f}, 43u, 8, 12, 0.34f);
        appendRadialCapDisc(*m, capMat, {0.0f, 0.24f, 0.0f}, 0.96f, 0.14f, 18);
        return ProceduralPbrUtil::finalizeSingleNodeModel(device, std::move(m));
    }

    static std::unique_ptr<render::Model> buildStumpBoneModel(gfx::Device& device, const SchismMaterialBank& bank) {
        auto m = std::make_unique<render::Model>();
        m->path = "gore/stump_bone";
        m->meshes.push_back({"stump_bone"});
        const int boneMat = bank.bindMaterial(*m, SchismMaterialId::OrganicBone);
        const int marrowMat = bank.bindMaterial(*m, SchismMaterialId::OrganicMarrow);
        appendSnappedBone(*m, boneMat, marrowMat, {0.0f, -0.35f, 0.0f}, {0.04f, 1.0f, -0.03f}, 1.12f, 0.46f, 71u);
        return ProceduralPbrUtil::finalizeSingleNodeModel(device, std::move(m));
    }

    // Recessed chest cavity ribcage: ALL vertices sit strictly behind z=0 (-Z inside body)
    // and strictly upright along +Y so ribs never float outside clothing or tilt diagonally.
    static std::unique_ptr<render::Model> buildExposedRibsModel(gfx::Device& device, const SchismMaterialBank& bank) {
        auto m = std::make_unique<render::Model>();
        m->path = "gore/exposed_ribs";
        m->meshes.push_back({"exposed_ribs"});
        const int fleshMat = bank.bindMaterial(*m, SchismMaterialId::OrganicFlesh);
        const int boneMat = bank.bindMaterial(*m, SchismMaterialId::OrganicBone);
        const int marrowMat = bank.bindMaterial(*m, SchismMaterialId::OrganicMarrow);

        // Deep dark torn-muscle chest bed strictly recessed at z = -0.042..-0.014
        appendSculptedBlob(*m, marrowMat, {0.0f, 0.0f, -0.042f}, {0.088f, 0.082f, 0.026f}, 103u, 8, 12, 0.22f);
        appendSculptedBlob(*m, fleshMat, {-0.056f, 0.034f, -0.026f}, {0.038f, 0.036f, 0.016f}, 119u, 8, 10, 0.30f);
        appendSculptedBlob(*m, fleshMat, {0.056f, -0.028f, -0.026f}, {0.038f, 0.036f, 0.016f}, 137u, 8, 10, 0.30f);

        // Upright central sternum + 4 pairs of ivory ribs tucked strictly inside z <= -0.008
        appendSnappedBone(*m, boneMat, marrowMat, {0.0f, -0.058f, -0.016f}, {0.0f, 1.0f, 0.0f}, 0.118f, 0.011f, 181u);
        const float ribY[4] = {0.048f, 0.016f, -0.016f, -0.046f};
        const float spanL[4] = {0.72f, 0.86f, 0.78f, 0.62f};
        const float spanR[4] = {0.68f, 0.82f, 0.84f, 0.58f};
        for (int r = 0; r < 4; ++r) {
            appendCurvedRib(*m, boneMat, {-0.008f, ribY[r], -0.013f}, -1.0f, 0.086f, spanL[r], 0.0068f, 0.0046f);
            appendCurvedRib(*m, boneMat, { 0.008f, ribY[r] - 0.003f, -0.013f}, 1.0f, 0.086f, spanR[r], 0.0068f, 0.0046f);
        }
        return ProceduralPbrUtil::finalizeSingleNodeModel(device, std::move(m));
    }

    static std::unique_ptr<render::Model> buildGibModel(gfx::Device& device, const SchismMaterialBank& bank, int variant) {
        auto m = std::make_unique<render::Model>();
        m->path = "gore/gib_" + std::to_string(variant);
        m->meshes.push_back({"gib_" + std::to_string(variant)});
        const int fleshMat = bank.bindMaterial(*m, SchismMaterialId::OrganicFlesh);
        const int boneMat = bank.bindMaterial(*m, SchismMaterialId::OrganicBone);
        const int marrowMat = bank.bindMaterial(*m, SchismMaterialId::OrganicMarrow);

        if (variant == 0) {
            appendSculptedBlob(*m, fleshMat, {0.0f, 0.0f, 0.0f}, {0.92f, 0.64f, 1.08f}, 211u, 10, 14, 0.36f, 0.25f);
            appendSculptedBlob(*m, marrowMat, {-0.38f, 0.12f, -0.34f}, {0.48f, 0.42f, 0.52f}, 227u, 8, 10, 0.38f);
            appendSnappedBone(*m, boneMat, marrowMat, {0.10f, -0.08f, 0.12f}, {0.45f, 0.35f, 0.82f}, 1.55f, 0.22f, 239u);
        } else if (variant == 1) {
            appendSculptedBlob(*m, fleshMat, {0.0f, 0.02f, 0.0f}, {1.05f, 0.58f, 0.86f}, 307u, 10, 14, 0.38f, 0.25f);
            appendSculptedBlob(*m, fleshMat, {0.46f, -0.06f, 0.30f}, {0.55f, 0.44f, 0.52f}, 317u, 8, 10, 0.40f);
            appendCurvedRib(*m, boneMat, {-0.25f, 0.18f, 0.10f}, 1.0f, 1.10f, 1.05f, 0.11f, 0.08f);
            appendSnappedBone(*m, boneMat, marrowMat, {-0.18f, -0.05f, -0.15f}, {-0.65f, 0.45f, -0.60f}, 1.25f, 0.18f, 331u);
        } else {
            appendSculptedBlob(*m, fleshMat, {0.0f, 0.0f, 0.0f}, {0.88f, 0.68f, 0.96f}, 401u, 10, 14, 0.35f, 0.22f);
            appendSculptedBlob(*m, marrowMat, {0.36f, 0.16f, -0.22f}, {0.50f, 0.46f, 0.48f}, 419u, 8, 10, 0.38f);
            appendSnappedBone(*m, boneMat, marrowMat, {-0.08f, 0.0f, 0.05f}, {-0.25f, 0.85f, 0.45f}, 1.38f, 0.24f, 433u);
        }
        return ProceduralPbrUtil::finalizeSingleNodeModel(device, std::move(m));
    }

    // Planar +Y unit quad compatible with both floor blood pools and render::ImpactMarkBuffer::markMatrix.
    static std::unique_ptr<render::Model> buildPlanarDecalModel(gfx::Device& device,
                                                                const SchismMaterialBank& bank,
                                                                const char* path,
                                                                SchismMaterialId matId) {
        using namespace render;
        auto m = std::make_unique<Model>();
        m->path = path;
        m->meshes.push_back({path});
        const int matIdx = bank.bindMaterial(*m, matId);
        const float3 corners[4] = {{-1.0f, 0.0f, -1.0f}, {-1.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 1.0f}, {1.0f, 0.0f, -1.0f}};
        const float2 uvs[4] = {{0.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}};
        for (int i = 0; i < 4; ++i) {
            ModelVertex mv;
            mv.pos = corners[i]; mv.nrm = {0.0f, 1.0f, 0.0f}; mv.uv = uvs[i];
            mv.tangent = {1.0f, 0.0f, 0.0f, 1.0f}; mv.color = 0xffffffffu;
            m->vertices.push_back(mv);
        }
        m->indices = {0, 1, 2, 0, 2, 3};
        Primitive prim;
        prim.material = matIdx; prim.firstVertex = 0; prim.vertexCount = 4;
        prim.firstIndex = 0; prim.indexCount = 6;
        m->meshes[0].primitives.push_back(prim);
        return ProceduralPbrUtil::finalizeSingleNodeModel(device, std::move(m));
    }

    // Cupped XY (+Z outward) bullet/exit/armor hole patch.
    static std::unique_ptr<render::Model> buildCuppedWoundPatch(gfx::Device& device,
                                                                const SchismMaterialBank& bank,
                                                                const char* path,
                                                                SchismMaterialId matId) {
        using namespace render;
        auto m = std::make_unique<Model>();
        m->path = path;
        m->meshes.push_back({path});
        const int matIdx = bank.bindMaterial(*m, matId);
        constexpr int kN = 4;
        for (int iy = 0; iy <= kN; ++iy) {
            const float v = static_cast<float>(iy) / static_cast<float>(kN);
            const float py = v * 2.0f - 1.0f;
            for (int ix = 0; ix <= kN; ++ix) {
                const float u = static_cast<float>(ix) / static_cast<float>(kN);
                const float px = u * 2.0f - 1.0f;
                const float r2 = std::min(1.0f, px * px + py * py);
                ModelVertex mv;
                mv.pos = {px, py, -0.22f * (1.0f - r2)};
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
        ProceduralPbrUtil::recomputeSmoothNormalsAndTangents(
            *m, 0, static_cast<uint32_t>(m->vertices.size()), 0, static_cast<uint32_t>(m->indices.size()));
        Primitive prim;
        prim.material = matIdx; prim.firstVertex = 0;
        prim.vertexCount = static_cast<uint32_t>(m->vertices.size());
        prim.firstIndex = 0;
        prim.indexCount = static_cast<uint32_t>(m->indices.size());
        m->meshes[0].primitives.push_back(prim);
        return ProceduralPbrUtil::finalizeSingleNodeModel(device, std::move(m));
    }

    static std::unique_ptr<render::Model> buildCavityPlugModel(gfx::Device& device, const SchismMaterialBank& bank) {
        using namespace render;
        using U = ProceduralPbrUtil;
        auto m = std::make_unique<Model>();
        m->path = "gore/cavity_plug";
        m->meshes.push_back({"cavity_plug"});
        const int fleshMat = bank.bindMaterial(*m, SchismMaterialId::OrganicFlesh);
        m->materials[static_cast<std::size_t>(fleshMat)].doubleSided = true;

        constexpr int kRings = 7;
        constexpr int kSegs = 16;
        const uint32_t firstV = static_cast<uint32_t>(m->vertices.size());
        const uint32_t firstI = static_cast<uint32_t>(m->indices.size());
        for (int r = 0; r <= kRings; ++r) {
            const float t = static_cast<float>(r) / static_cast<float>(kRings);
            const float rad = std::cos(t * (U::kPi * 0.5f));
            const float z = -std::sin(t * (U::kPi * 0.5f)) * 1.32f;
            for (int s = 0; s <= kSegs; ++s) {
                const float uf = static_cast<float>(s) / static_cast<float>(kSegs);
                const float ang = uf * U::kTwoPi;
                const float bump = 1.0f + 0.14f * std::sin(ang * 3.0f + t * 5.0f) + 0.08f * std::cos(ang * 5.0f);
                const float px = std::cos(ang) * rad * bump;
                const float py = std::sin(ang) * rad * bump;
                ModelVertex mv;
                mv.pos = {px, py, z};
                mv.nrm = normalize({-px, -py, 0.85f});
                mv.uv = {uf * 2.0f, t * 2.0f};
                mv.color = rgba(
                    static_cast<uint8_t>(std::clamp(245.0f - t * 150.0f, 55.0f, 245.0f)),
                    static_cast<uint8_t>(std::clamp(205.0f - t * 155.0f, 25.0f, 205.0f)),
                    static_cast<uint8_t>(std::clamp(205.0f - t * 155.0f, 25.0f, 205.0f)),
                    255u);
                m->vertices.push_back(mv);
            }
        }
        const int stride = kSegs + 1;
        for (int r = 0; r < kRings; ++r) {
            for (int s = 0; s < kSegs; ++s) {
                const uint32_t a = firstV + static_cast<uint32_t>(r * stride + s);
                const uint32_t b = a + static_cast<uint32_t>(stride);
                m->indices.push_back(a); m->indices.push_back(a + 1u); m->indices.push_back(b);
                m->indices.push_back(a + 1u); m->indices.push_back(b + 1u); m->indices.push_back(b);
            }
        }
        const uint32_t vCnt = static_cast<uint32_t>(m->vertices.size()) - firstV;
        const uint32_t iCnt = static_cast<uint32_t>(m->indices.size()) - firstI;
        U::recomputeSmoothNormalsAndTangents(*m, firstV, vCnt, firstI, iCnt);
        Primitive prim;
        prim.material = fleshMat; prim.firstVertex = firstV; prim.vertexCount = vCnt;
        prim.firstIndex = firstI; prim.indexCount = iCnt;
        m->meshes[0].primitives.push_back(prim);
        return U::finalizeSingleNodeModel(device, std::move(m));
    }

    static std::unique_ptr<render::Model> buildMechStumpCapModel(gfx::Device& device, const SchismMaterialBank& bank) {
        using U = ProceduralPbrUtil;
        auto m = std::make_unique<render::Model>();
        m->path = "mech/stump_cap";
        m->meshes.push_back({"mech_stump_cap"});
        const int frameMat = bank.bindMaterial(*m, SchismMaterialId::MechFrame);
        const int shearMat = bank.bindMaterial(*m, SchismMaterialId::MechShearedCap);
        U::appendTaperedCylinder(*m, 0, frameMat, {0.0f, -0.40f, 0.0f}, {0.0f, 0.16f, 0.0f}, 0.96f, 0.88f, 12, true);
        appendRadialCapDisc(*m, shearMat, {0.0f, 0.18f, 0.0f}, 0.84f, 0.06f, 14);
        // Snapped hydraulic pipes protruding from the sheared collar
        U::appendTaperedCylinder(*m, 0, frameMat, {0.28f, 0.05f, 0.22f}, {0.42f, 0.72f, 0.30f}, 0.14f, 0.11f, 8, true);
        U::appendTaperedCylinder(*m, 0, frameMat, {-0.26f, 0.05f, -0.18f}, {-0.38f, 0.58f, -0.10f}, 0.12f, 0.10f, 8, true);
        return U::finalizeSingleNodeModel(device, std::move(m));
    }

    static std::unique_ptr<render::Model> buildSpiderIchorStumpModel(gfx::Device& device, const SchismMaterialBank& bank) {
        using U = ProceduralPbrUtil;
        auto m = std::make_unique<render::Model>();
        m->path = "spider/ichor_stump";
        m->meshes.push_back({"spider_ichor_stump"});
        const int chitinMat = bank.bindMaterial(*m, SchismMaterialId::SpiderChitin);
        const int ichorMat = bank.bindMaterial(*m, SchismMaterialId::SpiderIchorCap);
        U::appendTaperedCylinder(*m, 0, chitinMat, {0.0f, -0.35f, 0.0f}, {0.0f, 0.14f, 0.0f}, 0.94f, 0.86f, 10, true);
        appendRadialCapDisc(*m, ichorMat, {0.0f, 0.16f, 0.0f}, 0.82f, 0.16f, 14);
        return U::finalizeSingleNodeModel(device, std::move(m));
    }
};

} // namespace aiverse::demo::anatomy_fps
