#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
// Renderer3D: models (PBR materials, GPU skinning, alpha modes) — shader permutations, culling,
// sorting and the per-draw uniform blocks. See ModelShaders.h for the uniform layouts.
#include "RtMaterials.h"
#include "SurfaceGBuffer.h"
#include "Renderer3D.h"
#include "SunShadowCasterPages.h"
#include "SunShadowBakedSource.h"
#include "SunShadowVertexStreamSource.h"
#include "SunShadowSamplingShaders.h"
#include "VirtualShadowSurfaceShaders.h"
#include "BspVisibility.h"
#include "../gfx/GpuTier.h"
#include "../gfx/metal/MetalIndirectSlots.h"
#include "ModelMerge.h"
#include "GpuMaterialState.h"
#include "MaterialSubsurface.h"
#include "SubsurfaceShaders.h"
#include "ModelShaders.h"
#include "MacroCompositeShaders.h"
#include "MacroParticleMixShaders.h"
#include "MacroSedimentSampling.h"
#include "MacroSlabTransmissionShaders.h"
#include "MacroMicroOptics.h"
#include "MacroProjectedDetail.h"
#include "MacroModelReceiverShaders.h"
#include "MacroUploadedRelief.h"
#include "MacroTileModelShaders.h"
#include "MacroSurfaceRayBinding.h"
#include "MacroSurfaceRayPlanarModel.h"
#include "MacroSurfaceRayStrataProof.h"
#include "MacroSurfaceRayModelShaders.h"
#include "MacroTileReplay.h"
#include "ModelVirtualTextureSampling.h"
#include "ModelSamplingPolicy.h"
#include "Animation.h"
#include "ModelVisibility.h"
#include "ModelLodTransition.h"
#include "ModelHostRigidLod.h"
#include "GpuIcbPolicy.h"
#include "engine/gfx/GpuIcbReceiverOwners.h"
#include "engine/gfx/GpuIcbMacroContract.h"
#include "StaticModelCachePolicy.h"
#include "StaticCrossModelBatchPolicy.h"
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
#include "StrataGpuCulling.h"
#include "StrataMetalIcbProbe.h"
#include "StrataPortableRender.h"
#endif
#include "StrataMetalIcbRoster.h"
#include "GiMainCpuBridge.h"
#include "GiMainGpuBridge.h"
#include "GiTextureBudget.h"
#include "ModelVertexStreamOverride.h"

#include <algorithm>
#include <optional>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <chrono>
#include <unordered_map>
#include <tuple>
#include <functional>
#include <limits>

namespace aiverse::render {

#if defined(AIVERSE_STRATA_STAGING_ENABLED)
namespace strata {
struct StrataMetalRendererRequest {
    StrataMetalIcbProbe* probe=nullptr;
    const GpuClusterCulling* selector=nullptr;
    const GpuMetadataScene* owner=nullptr;
    const Model* model=nullptr;
    const ModelAsset* asset=nullptr;
    std::string key;
    GpuSceneInstance instance{};
    GpuPassConfig view{};
    GpuSelectionSubmission selection{};
    MetalIcbInstanceRow row{};
    uint32_t item=kMetalIcbInvalidItem;
    size_t rosterSize=0;
    bool prepared=false;
};
}
#endif

namespace {
static_assert(sizeof(macro::AppearanceGpuParams)==gfx::gpuIcbMacroUniformBytes(1));
static_assert(sizeof(macro::AnalyticGpuParams)==gfx::gpuIcbMacroUniformBytes(2)&&
              sizeof(macro::AnalyticGpuParams)==gfx::gpuIcbMacroUniformBytes(3)&&
              sizeof(macro::AnalyticGpuParams)==gfx::gpuIcbMacroUniformBytes(4));
struct MaterialUniforms { float base[4]; float emissive[4]; float pbr[4]; float misc[4]; float uv0[4]; float uv1[4]; float light[4]; float reveal[4]; float revealAxis[4]; };
// Exact nine-vec4 material U2 pack shared by regular CPU draws and
// per-command Metal ICB, without the actor reveal override (GPU ICB
// excludes kDrawActorReveal). Keep byte parity across both paths.
static_assert(sizeof(MaterialUniforms) == 36u*sizeof(float));
inline MaterialUniforms packGpuPbrMaterialU2(const Material& mt,bool linearEmissive=false,bool linearBaseColor=false,bool bc5Normal=false) {
        MaterialUniforms mu{};
        mu.base[0] = mt.baseColor.x; mu.base[1] = mt.baseColor.y; mu.base[2] = mt.baseColor.z; mu.base[3] = mt.baseColor.w;
        mu.emissive[0] = mt.emissive.x * mt.emissiveStrength; mu.emissive[1] = mt.emissive.y * mt.emissiveStrength; mu.emissive[2] = mt.emissive.z * mt.emissiveStrength;
        mu.emissive[3] = std::isfinite(mt.shadowDiffusion) ? std::clamp(mt.shadowDiffusion, 0.0f, 1.0f) : 0.0f;
        mu.pbr[0] = mt.metallic; mu.pbr[1] = mt.roughness; mu.pbr[2] = mt.normalScale; mu.pbr[3] = mt.occlusionStrength;
        // Negative = coverage fringe: a blended material that draws only the soft coverage below its
        // cutoff (the alpha-tested twin owns the rest; hair cards, vivid::addHumanHairFringes).
        mu.misc[0] = mt.alpha == AlphaMode::Mask ? mt.alphaCutoff :
            (mt.alpha == AlphaMode::Blend && mt.coverageFringe && mt.alphaCutoff > 0.0f ? -std::min(mt.alphaCutoff, 1.0f) : 0.0f);
        mu.misc[1] = float(int(mt.team)); mu.misc[2] = mt.teamStrength; mu.misc[3] = (mt.vertexColors ? 1.0f : 0.0f) + (mt.vertexOcclusion ? 2.0f : 0.0f) + (mt.vertexOcclusion && mt.backOcclusion ? 4.0f : 0.0f) + (linearEmissive?8.0f:0.0f) + (linearBaseColor?16.0f:0.0f)+(bc5Normal?32.0f:0.0f);
        mu.uv0[0] = mt.uvOffset.x; mu.uv0[1] = mt.uvOffset.y; mu.uv0[2] = mt.uvScale.x; mu.uv0[3] = mt.uvScale.y;
        mu.uv1[0] = mt.uvRotation;
        mu.uv1[1] = float(int(mt.shading));  // 0 PBR, 1 Unlit, 2 Skin, 3 Eye, 4 Hair, 5 Cloth (VIVID)
        const bool humanShading = mt.shading != ShadingModel::Pbr && mt.shading != ShadingModel::Unlit;
        mu.uv1[2] = mt.shading == ShadingModel::Pbr ? std::clamp(mt.sssStrength, 0.0f, 1.0f) :
            humanShading ? mt.humanProfile.x : mt.fixedShade.x;
        mu.uv1[3] = mt.shading == ShadingModel::Pbr ? std::clamp(mt.sssScale, 0.0f, 1.0f) :
            humanShading ? mt.humanProfile.y : mt.fixedShade.y;
        mu.light[0] = mt.shading == ShadingModel::Pbr ? mt.sssColor.x : mt.fixedLight.x;
        mu.light[1] = mt.shading == ShadingModel::Pbr ? mt.sssColor.y : mt.fixedLight.y;
        mu.light[2] = mt.shading == ShadingModel::Pbr ? mt.sssColor.z : mt.fixedLight.z;
        // PBR light.w packs two independent features: integer part = thin
        // transmission quantised to 1/255, fraction = SSS max transmitted
        // world depth in [0,1) (0 keeps the artistic backlight).
        mu.light[3] = mt.shading == ShadingModel::Unlit ? mt.fixedLight.w : gpuPackThinSss(mt.thinTransmission, mt.sssThickness);
    return mu;
}
// Regular (non-ICB) draws append the VIVID layered-eye row (MU2.eyeOptics).
// Per-command ICB keeps the nine-row pack; its 256-byte stride leaves the
// tenth row zero (legacy eye shading), and human shading models are kept
// off the experimental ICB path below.
struct ModelMaterialUniforms : MaterialUniforms { float eyeOptics[4]; };
static_assert(sizeof(ModelMaterialUniforms) == 40u*sizeof(float));
inline ModelMaterialUniforms packModelMaterialU2(const Material& mt,bool linearEmissive=false,bool linearBaseColor=false,bool bc5Normal=false) {
    ModelMaterialUniforms mu{};
    static_cast<MaterialUniforms&>(mu)=packGpuPbrMaterialU2(mt,linearEmissive,linearBaseColor,bc5Normal);
    mu.eyeOptics[0]=mt.eyeOptics.x;mu.eyeOptics[1]=mt.eyeOptics.y;
    mu.eyeOptics[2]=mt.eyeOptics.z;mu.eyeOptics[3]=mt.eyeOptics.w;
    return mu;
}
// SUBSURFACE permutation (SubsurfaceShaders.h): the regular rows plus the five block rows of Subsurface.h.
// Only materials with an active block upload them; every other draw keeps the 40-float block above.
struct ModelSubsurfaceUniforms : ModelMaterialUniforms { float sss[5][4]; };
static_assert(sizeof(ModelSubsurfaceUniforms) == 60u*sizeof(float));
inline void packModelSubsurfaceRows(ModelSubsurfaceUniforms& mu, const Material& mt) {
    const Subsurface s = effectiveSubsurface(mt);
    const auto rows = gpuPackSubsurface(s, subsurfaceThicknessSource(mt, s));
    std::memcpy(mu.sss, rows.v, sizeof(mu.sss));
    if (subsurfaceThicknessInOcclusionSlot(mt, s)) mu.pbr[3] = 0;   // tex4 holds thickness, not occlusion
}
inline std::array<gfx::TextureHandle,4> gpuGraphSourceTextures(
    const Model& model, const Material& material,
    gfx::TextureHandle white) {
    std::array<gfx::TextureHandle,4> result{};
    if (!material.shaderGraph) return result;
    const size_t count=std::min(size_t(4),material.shaderGraph->textures.size());
    for(size_t i=0;i<count;++i) {
        result[i]=resolvedGraphSourceTexture(model,material,i,white);
    }
    return result;
}
inline std::array<gfx::TextureHandle,6> gpuPbrSourceTextures(
    const Model& model, const Material& mt, gfx::TextureHandle white,
    gfx::TextureHandle black, gfx::TextureHandle flatNormal) {
    const auto tex=[&](int Material::* slot,gfx::TextureHandle fallback){
        return resolvedMaterialTexture(model,mt,slot,fallback);
    };
    return {tex(&Material::baseTex,white),tex(&Material::mrTex,white),
            tex(&Material::normalTex,flatNormal),tex(&Material::occlusionTex,white),
            tex(&Material::emissiveTex,white),tex(&Material::teamTex,black)};
}

constexpr size_t kJointFloats = size_t(kMaxPaletteJoints) * 12; // 3 rows of vec4 per joint
static_assert(kJointFloats * 4 <= 4096, "joint palette must fit a 4 KB uniform block");

constexpr uint32_t kKeyDrawCallView = 32768;
constexpr uint32_t kKeyModelEnvironment = 1u << 16;
constexpr uint32_t kKeyReflectionProbes = 1u << 21; // ReflectionProbes.h atlas at the first free texture slot
constexpr uint32_t kKeyOpaqueUnlit = 1u << 22; // shared by shader and pipeline caches
constexpr uint32_t kKeyDynamicGi = 1u << 25; // isolated opt-in model shader variant
constexpr uint32_t kKeyMaterialInstancePalette = 1u << 27; // editor draw-call diagnostic shader permutation
constexpr uint32_t kKeyModelVirtualTexture = 1u << 28;
constexpr uint32_t kKeyModelVirtualAlpha = 1u << 30;
constexpr uint32_t kKeyModelVirtualTrilinear = 1u << 31; // opt-in indexed page-table permutation
constexpr uint32_t kKeySkinned = 1, kKeyNormalMap = 2, kKeyAlphaMask = 4, kKeyShadow = 8, kKeyBaked = 64, kKeyMorph = 128,
                   kKeyInstanced = 256, kKeyOutline = 512, kKeyLightmap = 2048, kKeyProbes = 4096, kKeyLodFade = 8192, kKeyMaterialPalette = 16384;   // GI keys: agent-lightbake
struct ProfileTimer {
    double* value;
    std::chrono::steady_clock::time_point start;
    explicit ProfileTimer(double* v):value(v) { if(value)start=std::chrono::steady_clock::now(); }
    ~ProfileTimer(){if(value)*value+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();}
};

bool transparentItem(uint32_t flags) { return (flags & kDrawTransparent) != 0; }
// Freeze exactly the sampled Mask state of the actual selected
// Renderer3D material, with no borrowed Material pointers in provenance.
void fillModelMaskProvenance(
        Renderer3D::ModelViewPrimitive& result,
        const Model& model,const Material& material) {
    result.maskedMaterial=material.alpha==AlphaMode::Mask;
    if(!result.maskedMaterial)return;
    result.maskBaseTexture=resolvedMaterialTexture(model,material,&Material::baseTex);
    result.maskAlpha=material.baseColor.w;
    result.maskCutoff=material.alphaCutoff;
    result.maskUvOffset=material.uvOffset;
    result.maskUvScale=material.uvScale;
    result.maskUvRotation=material.uvRotation;
    result.maskVertexColors=material.vertexColors;
}

// Model fragment slots 0..6, 9..12 are taken (12: SSR scene depth); up to four graph textures follow.
// Metal has sampler slots 0..15 only, so graph slots from 16 use a constexpr repeat/linear sampler.
constexpr int kGraphTextureSlot = 13;
std::string metalGraphSampler(int slot) {
    return slot < 16 ? ", sampler s"+std::to_string(slot)+" [[sampler("+std::to_string(slot)+")]]" : std::string();
}

std::array<double, 8> cpuMdiStageValues(
    const ModelRenderStats::CpuMdiStageProfile& p) {
    return {p.totalMs, p.selectionMs, p.groupingSortMs, p.candidateScanMs,
            p.commandPackingMs, p.pipelineSetupMs, p.bufferUploadMs,
            p.backendSubmitMs};
}

} // namespace

bool Renderer3D::setDynamicGiOverlay(const GiMainCpuBridge& bridge) {
    dynamicGiAtlas_={};
    if (!dev_ || bridge.atlas().device()!=dev_ ||
        !giFragmentTextureBudgetAllows(16,false,false,false))
        return false;
    const auto atlas=bridge.borrowedAtlas();
    if (!atlas.valid()) return false;
    const auto& config=bridge.config();
    if (!std::isfinite(config.spacing) || config.spacing<=0 ||
        config.nx<1 || config.ny<1 || config.nz<1)
        return false;
    dynamicGiUniforms_={};
    const float base[12]={
        config.origin.x,config.origin.y,config.origin.z,1.0f/config.spacing,
        float(config.nx),float(config.ny),float(config.nz),0.0f,
        0.0f,0.0f,0.0f,1.0f
    };
    std::copy(std::begin(base),std::end(base),dynamicGiUniforms_.begin());
    dynamicGiAtlas_=atlas;
    return true;
}

bool Renderer3D::setDynamicGiOverlay(const GiMainGpuBridge& bridge) {
    dynamicGiAtlas_={};
    if (!dev_ || bridge.device()!=dev_ ||
        !giFragmentTextureBudgetAllows(16,false,false,false))
        return false;
    const auto atlas=bridge.borrowForFrame();
    if (!atlas.valid()) return false;
    const auto& config=bridge.config();
    if (!std::isfinite(config.spacing) || config.spacing<=0 ||
        config.nx<1 || config.ny<1 || config.nz<1)
        return false;
    // U6 layout: three float4 per cascade (GiDynamicShaders.h); the cascade
    // count rides in cascade 0's ring.w.
    dynamicGiUniforms_={};
    const int cascades=std::clamp(bridge.cascadeCount(),1,3);
    for(int k=0;k<cascades;++k) {
        const auto c=bridge.cascade(k);
        float* u=dynamicGiUniforms_.data()+size_t(k)*12;
        u[0]=c.origin.x;u[1]=c.origin.y;u[2]=c.origin.z;u[3]=1.0f/c.spacing;
        u[4]=float(c.nx);u[5]=float(c.ny);u[6]=float(c.nz);u[7]=float(bridge.cascadeProbeOffset(k));
        // Scrolling cascades address their probes through a toroidal ring.
        const auto ring=bridge.cascadeRing(k);
        u[8]=float(ring[0]);u[9]=float(ring[1]);u[10]=float(ring[2]);u[11]=k==0?float(cascades):0.0f;
    }
    dynamicGiAtlas_=atlas;
    return true;
}

void Renderer3D::recordCpuMdiStageSample(
    size_t phase, const ModelRenderStats::CpuMdiStageProfile& before) {
    if (phase >= cpuMdiRolling_.size() || !profiling_) return;
    auto& history = cpuMdiRolling_[phase];
    const auto start = cpuMdiStageValues(before);
    const auto finish = cpuMdiStageValues(modelStats_.mdiCpuStages[phase]);
    auto& target = history.samples[history.next];
    for (size_t i = 0; i < target.size(); ++i)
        target[i] = std::max(0.0, finish[i] - start[i]);
    history.next = (history.next + 1) % history.samples.size();
    history.count = std::min(history.count + 1, history.samples.size());
}

Renderer3D::CpuMdiRollingSummary Renderer3D::cpuMdiRollingSummary(
    size_t phase) const {
    CpuMdiRollingSummary result{};
    if (phase >= cpuMdiRolling_.size()) return result;
    const auto& history = cpuMdiRolling_[phase];
    result.samples = history.count;
    if (!result.samples) return result;
    // Only the read-only UI/query path sorts a fixed stack scratch array.
    // Nothing allocates, sorts or scans the ring while rendering a pass.
    std::array<double, kCpuMdiRollingWindow> sorted{};
    const size_t rank = ((95 * result.samples + 99) / 100) - 1; // nearest-rank P95
    const size_t medianRank = ((50 * result.samples + 99) / 100) - 1; // nearest-rank P50
    for (size_t metric = 0; metric < result.meanMs.size(); ++metric) {
        double sum = 0.0;
        for (size_t i = 0; i < result.samples; ++i) {
            const double value = history.samples[i][metric];
            sum += value;
            sorted[i] = value;
        }
        std::sort(sorted.begin(), sorted.begin() + result.samples);
        result.meanMs[metric] = sum / double(result.samples);
        result.p50Ms[metric] = sorted[medianRank];
        result.p95Ms[metric] = sorted[rank];
    }
    // Variance diagnosis runs on the same explicit summary/UI read as
    // Stage 31's bounded sorting, never in the renderer hot loop. A high
    // P95 only indicates intermittent CPU latency, not a regression.
    result.hasBaseline = result.samples >= kCpuMdiSpikeMinSamples;
    if (result.hasBaseline) {
        for (size_t metric = 0; metric < result.spike.size(); ++metric) {
            const double excess = result.p95Ms[metric] - result.meanMs[metric];
            result.spike[metric] =
                result.p95Ms[metric] >= kCpuMdiSpikeMinP95Ms &&
                excess >= kCpuMdiSpikeMinExcessMs &&
                result.p95Ms[metric] >=
                    result.meanMs[metric] * kCpuMdiSpikeP95ToMeanRatio;
            if (metric > 0 && result.spike[metric]) {
                ++result.highlightedStages;
                if (excess > result.dominantExcessMs) {
                    result.dominantStage = int(metric);
                    result.dominantExcessMs = excess;
                }
            }
            // Independently identify stages that are consistently costly:
            // P50 protects against isolated outliers lifting the mean.
            // Index 0 is a whole-pass total and never attributed as a
            // specific CPU MDI stage. Stage time share is only diagnostic;
            // individual stages can overlap and must not be summed.
            if (metric > 0 && result.meanMs[0] > 0.0) {
                const double share = result.meanMs[metric] / result.meanMs[0];
                result.sustained[metric] =
                    result.p50Ms[metric] >= kCpuMdiSustainedMinMedianMs &&
                    share >= kCpuMdiSustainedMinMeanShare;
                if (result.sustained[metric]) {
                    ++result.sustainedStages;
                    if (result.p50Ms[metric] > result.dominantSustainedP50Ms) {
                        result.dominantSustainedStage = int(metric);
                        result.dominantSustainedP50Ms = result.p50Ms[metric];
                        result.dominantSustainedShare = share;
                    }
                }
            }
        }
    }
    return result;
}

MaterialQuality Renderer3D::defaultMaterialQualityFor(const gfx::Device& dev, bool mobile) {
    if (const char* q = std::getenv("AIVERSE_MATERIALS")) { // testing override: low|medium|high
        std::string v = q;
        return v == "low" ? MaterialQuality::Low : v == "medium" ? MaterialQuality::Medium : MaterialQuality::High;
    }
    const std::string& n = dev.info().name;
    if (mobile) {
        if (gfx::isWeakMobileGpu(n)) return MaterialQuality::Low;   // GpuTier.h
        return MaterialQuality::Medium;
    }
    return MaterialQuality::High;
}

void Renderer3D::initModels() {
    auto tex1x1 = [&](uint32_t rgbaPx, const char* label) {
        gfx::TextureDesc td; td.width = td.height = 1; td.data = &rgbaPx; td.repeat = true; td.label = label;
        return dev_->createTexture(td);
    };
    white_ = tex1x1(0xffffffffu, "white");
    black_ = tex1x1(0xff000000u, "black");
    flatNormal_ = tex1x1(0xffff8080u, "flat normal");
    jointData_.reserve(kJointFloats * 64);
    setInstanceLimit(0);
}


void Renderer3D::clearIndirectLayoutCaches() {
    // Call between render passes, never while drawModelIndirectBatch borrows
    // entry.commands for its synchronous GPU upload/submission.
    for (size_t phase = 0; phase < 5; ++phase) {
        indirectLayoutsRetired_ += indirectLayoutCache_[phase].size();
        std::vector<IndirectLayoutEntry>().swap(indirectLayoutCache_[phase]);
        indirectLayoutCursor_[phase] = 0;
    }
}

void Renderer3D::retireIndirectLayoutsFor(const Model* model) {
    if (!model) return;
    // Compare borrowed pointer identity only: never inspect an unloaded Model.
    // A mixed-model indirect layout must be retired if ANY source unloads.
    for (size_t phase = 0; phase < 5; ++phase) {
        auto& entries = indirectLayoutCache_[phase];
        const size_t before = entries.size();
        entries.erase(std::remove_if(entries.begin(), entries.end(),
            [model](const IndirectLayoutEntry& entry) {
                return std::any_of(entry.signature.begin(), entry.signature.end(),
                    [model](const IndirectLayoutItem& item) {
                        return item.model == model;
                    });
            }), entries.end());
        indirectLayoutsRetired_ += before - entries.size();
        if (entries.size() != before) {
            indirectLayoutCursor_[phase] = 0;
            if (entries.size() * 2 < entries.capacity())
                entries.shrink_to_fit();
        }
    }
}

void Renderer3D::maintainIndirectLayoutCaches() {
    // No renderModels call is needed to age out a scene's old layouts:
    // empty scenes and changed viewports also release inactive entries.
    if (++indirectLayoutSceneEpoch_ == 0) {
        clearIndirectLayoutCaches();
        indirectLayoutSceneEpoch_ = 1;
    }
    if (indirectLayoutSceneEpoch_ <= kMdiLayoutIdleScenes) return;
    const uint64_t cutoff = indirectLayoutSceneEpoch_ - kMdiLayoutIdleScenes;
    for (size_t phase = 0; phase < 5; ++phase) {
        auto& entries = indirectLayoutCache_[phase];
        const size_t before = entries.size();
        entries.erase(std::remove_if(entries.begin(), entries.end(),
            [cutoff](const IndirectLayoutEntry& entry) {
                return entry.lastUsedScene < cutoff;
            }), entries.end());
        indirectLayoutsRetired_ += before - entries.size();
        if (entries.size() != before) {
            indirectLayoutCursor_[phase] = 0;
            if (entries.size() * 2 < entries.capacity())
                entries.shrink_to_fit();
        }
    }
}

Renderer3D::IndirectLayoutCacheStats Renderer3D::indirectLayoutCacheStats() const {
    IndirectLayoutCacheStats stats{};
    stats.retired = indirectLayoutsRetired_;
    for (const auto& entries : indirectLayoutCache_) {
        stats.entries += entries.size();
        stats.retainedBytes += entries.capacity() * sizeof(IndirectLayoutEntry);
        for (const auto& entry : entries) {
            stats.retainedBytes += entry.signature.capacity() * sizeof(IndirectLayoutItem);
            stats.retainedBytes += entry.commands.capacity() *
                sizeof(gfx::DrawIndexedIndirectCommand);
        }
    }
    return stats;
}

void Renderer3D::shutdownModels() {
    // Invalidate CPU staging tickets before any model GPU handles retire.
    gpuMaterialResources_.reset();
    gpuEncodedBatches_.clear();
    clearCpuMdiRollingHistory();
    clearIndirectLayoutCaches();
    std::vector<gfx::DrawIndexedIndirectCommand>().swap(indirectCommandScratch_);
    if (indirectCommands_.valid()) dev_->destroyBuffer(indirectCommands_);
    indirectCommands_ = {};
    modelError_.clear();
    for (auto& [k, p] : modelPipes_) dev_->destroyPipeline(p);
    for (auto& [k, s] : modelShaders_) if (s.shader.valid()) dev_->destroyShader(s.shader);
    pendingModelPipes_.clear(); pendingColorWarms_.clear(); failedColorWarms_.clear();
    modelPipes_.clear(); modelShaders_.clear();
    macroSurfaceRaySources_.reset();
    for (auto t : {white_, black_, flatNormal_})
        if(t.valid()) dev_->destroyTexture(t);
    white_=black_=flatNormal_={};
}

void Renderer3D::retireModelPrograms() {
    if(!dev_)return;
    checkGpuDevice(*dev_);
    if(!programRetirement_)
        throw std::logic_error("Renderer3D shader retirement owner unavailable");
    // Reserve BEFORE detaching any renderer pipeline/shader handles. An
    // allocation failure leaves the previous material cache usable.
    GpuProgramBatch resources;
    resources.pipelines.reserve(modelPipes_.size());
    resources.shaders.reserve(modelShaders_.size());
    for(const auto& [key,pipeline]:modelPipes_) {
        (void)key;
        if(pipeline.valid())resources.pipelines.push_back(pipeline);
    }
    for(const auto& [key,shader]:modelShaders_) {
        (void)key;
        if(shader.shader.valid())resources.shaders.push_back(shader.shader);
    }
    // Pending native compiler jobs own their own cancellation semantics.
    // They are never mistaken for completed shader handles.
    pendingModelPipes_.clear();
    surfaceGBufferBroken_ = false;   // new shader generation: retry the MRT permutation
    indirectDiffuseGBufferBroken_ = false;
    aoMotionRasterBroken_=false;
    pendingColorWarms_.clear(); // invalidated pipeline handles must not be polled
    failedColorWarms_.clear(); // failures belong to this retired pipeline generation
    modelPipes_.clear();
    modelShaders_.clear();
    macroSurfaceRaySources_.reset();
    programRetirement_->retire(std::move(resources));
}

void Renderer3D::setInstanceLimit(uint32_t limit) {
    const auto maximum=dev_?uint32_t(std::clamp<size_t>(dev_->maxUniformBytes()/144,1,256)):32u;
    const auto next=limit?std::clamp(limit,1u,maximum):maximum;
    if(next==instanceLimit_)return;
    if(dev_)retireModelPrograms();
    instanceLimit_=next;
}
void StaticModelCache::prepare(const Model& source,const mat4& transform) {
    model=&source;world=transform;transforms.clear();primitiveOffsets.clear();
    for(const auto& m:source.bindWorld)transforms.push_back(world*m);
    size_t offset=0;for(const auto& mesh:source.meshes){primitiveOffsets.push_back(offset);offset+=mesh.primitives.size();}
    displaced=std::any_of(source.materials.begin(),source.materials.end(),[](const Material& m){return m.shaderGraph&&m.shaderGraph->outputs.count("vertexOffset");});
    const auto c=(source.boundsMin+source.boundsMax)*.5f,e=(source.boundsMax-source.boundsMin)*.75f+float3{.1f,.1f,.1f};
    min={1e30f,1e30f,1e30f};max={-1e30f,-1e30f,-1e30f};
    for(int i=0;i<8;++i){auto p=world.transformPoint({c.x+(i&1?e.x:-e.x),c.y+(i&2?e.y:-e.y),c.z+(i&4?e.z:-e.z)});min=min3(min,p);max=max3(max,p);}
}
void Renderer3D::setMaterialQuality(MaterialQuality q) {
    if(q==matQuality_)return;
    if(dev_)retireModelPrograms();
    matQuality_=q;
}

// Only ordinary, rigid, single-sided alpha-blended dielectric sheets
// participate. Additive/coverage fringes/depth-after and conflicting PBR
// permutations keep the existing path without borrowing scene textures.
bool Renderer3D::macroSlabCandidate(const ModelItem& it)const {
    if(!dev_||!it.inView||!it.rigid||!it.model||!it.mat||!it.prim||
       it.mat->alpha!=AlphaMode::Blend||it.mat->transparent||it.mat->doubleSided||
       it.mat->coverageFringe||it.mat->shading!=ShadingModel::Pbr||
       it.mat->metallic!=0.f||it.mat->shaderGraph||subsurfaceShaderActive(*it.mat)||
       matQuality_==MaterialQuality::Low||dev_->maxFragmentTextureSlots()<13||
       dynamicGiAtlas_.valid()||modelEnvironment_.valid()||reflectionProbesBound()||
       it.gi||it.joints>=0||it.baked||it.morph>=0||it.vertexOverride.valid()||
       it.displacedVertexSource||it.paletteMaterials||it.materialRole||it.shadowRole||
       it.gpuIndexed.valid()||it.gpuLodAvailable||it.lodThreshold<1.f||it.lodInvert||
       it.tint.w<.99f||it.dissolve>0.f||
       (it.flags&(kDrawTransparent|kDrawFadeDepth|kDrawActorReveal))||
       !macro::transmissionEnabled(it.mat->macro)||it.mat->normalTex<0||
       !resolvedMaterialTexture(*it.model,*it.mat,&Material::normalTex).valid())return false;
    ModelVirtualTextureBinding vt;
    return !resolveModelVirtualTexture(*it.model,*it.mat,vt);
}

bool Renderer3D::localVsmSurfaceModelCurrent()const{
    const auto* p=localVsmSurfaceModelPacket_;
    return p&&p->valid()&&dev_&&dev_->gpuHealthy()&&
        p->fence==dev_->gpuSubmissionFence()&&geometryMainView_&&!auxiliaryModelPass_&&
        !lumaMaterialCapture_&&!lumaSurfaceCapture_&&
        !surfaceGBufferPass_&&!specularGBufferPass_&&!aoReplayExecuting_;
}
bool Renderer3D::bindLocalVsmSurfaceModel(bool combined){
    if(!localVsmSurfaceModelCurrent()||!localVsmSurfaceSlotsFit(dev_->maxFragmentTextureSlots(),combined))return false;
    const auto& p=*localVsmSurfaceModelPacket_;
    dev_->setUniforms(kLocalVsmModelUniformSlot,&p.uniforms,sizeof(p.uniforms));
    dev_->setTexture(localVsmSurfaceAtlasSlot(combined),p.atlas);
    dev_->setTexture(localVsmSurfaceTableSlot(combined),p.table);
    dev_->setTexture(localVsmSurfaceSpotSlot(combined),p.spot);
    return dev_->gpuHealthy();
}

// Shadow ALPHAMASK uses base factor * texture coverage. The ordinary
// colour shader can additionally rewrite alpha via vertex colours, team
// remapping, procedural hair and fringe. Admit only the equivalent contract.
static bool sunVsmEquivalentCutout(const Material& mat){
    return mat.alpha==AlphaMode::Mask&&mat.shading==ShadingModel::Pbr&&
        !mat.transparent&&!mat.vertexColors&&!mat.coverageFringe&&
        (!mat.shaderGraph||mat.shaderGraph==wind::windRigGraph()||mat.shaderGraph==terraweave::canopyWindGraph())&&
        mat.team!=TeamMode::BaseAlpha&&mat.team!=TeamMode::VertexAlpha&&
        std::isfinite(mat.alphaCutoff)&&mat.alphaCutoff>=0&&mat.alphaCutoff<=1&&
        std::isfinite(mat.baseColor.w)&&mat.baseColor.w>=0&&mat.baseColor.w<=1;
}
gfx::PipelineHandle Renderer3D::modelPipeline(const ModelItem& it, int phase, bool instanced,
                                              bool gpuInstances, bool instancePalette,
                                              bool allowMacroAppearance, uint8_t* macroApplied, bool allowMacroAnalytic,
                                              uint8_t tilePass,int forcedMacroMode,uint8_t screenDetailMask,bool* slabApplied,
                                              std::shared_ptr<const macro::SurfaceRayShaderSource> surfaceRay,bool checkedMacro,
                                              bool sunVsmReceiver,bool localSurfaceReceiver) {
    if(macroApplied)*macroApplied=0;
    if(slabApplied)*slabApplied=false;
    if(checkedMacro&&(phase!=1||instanced||gpuInstances||instancePalette||tilePass||
       forcedMacroMode<2||forcedMacroMode>4))return {};
    const auto tilePhase=static_cast<macro::TileModelPass>(tilePass);
    const bool tileReplay=tilePass!=0;
    if(tileReplay&&(!macro::validTileModelPass(tilePhase)||phase!=1||
       (instanced&&tilePhase!=macro::TileModelPass::NativeReceiver)||
       (gpuInstances&&tilePhase!=macro::TileModelPass::NativeReceiver)||
       instancePalette||forcedMacroMode<0||forcedMacroMode>4))return {};
    const uint8_t particleSide=phase==1?it.particleSide:0;
    const bool shadow = phase == 0, outline = phase == 3, depthAfter = phase == 4;
    const bool maskPass = outline && selectionMaskPass_;
    const bool skinned = it.joints >= 0, baked = it.baked, morph = it.morph >= 0;
    const bool materialPalette = phase == 1 && (it.paletteMaterials || instancePalette);
    const bool lodFade = it.lodThreshold<1 || it.lodInvert ||
        (phase==1 && it.gpuLodFadeWidth>0);
    // The screen-space selection pass must honour cutout materials; the
    // legacy inflated-hull pass intentionally remains a solid silhouette.
    const bool mask = (!outline || maskPass) && it.mat->alpha == AlphaMode::Mask;
    const bool normalMap = phase != 0 && !outline && it.mat->normalTex >= 0 && matQuality_ != MaterialQuality::Low;
    const bool blend = (outline && !maskPass) || (!outline && !shadow && !depthAfter &&
        (alphaBlended(it.mat->alpha) || it.tint.w < 0.99f || transparentItem(it.flags)));
    const bool twoSided = !outline && it.mat->doubleSided;
    const bool giPhase = phase == 1 || phase == 2;
    const bool surfaceCapture=lumaSurfaceCapture_ && giPhase;
    // Surface G-buffer MRT permutation: only inside Renderer3D's split opaque model pass.
    const uint8_t gbufferMrt=surfaceGBufferPass_ && phase == 1 ? (specularGBufferPass_ ? 2 : aoMotionRasterPass_ ? (aoMotionDeformedRasterPass_?5:4) : indirectDiffuseGBufferPass_ ? 3 : 1) : 0;
    const bool materialCapture=(lumaMaterialCapture_ || surfaceCapture) && giPhase;
    if(!warmingPipelines_ && giPhase) {   // pass variants rendered once are warmed for every later model
        warmVariants_.materialCapture |= lumaMaterialCapture_ && !lumaSurfaceCapture_;
        warmVariants_.surfaceCapture |= lumaSurfaceCapture_;
        warmVariants_.surfaceGBuffer |= gbufferMrt != 0;
        warmVariants_.specularGBuffer |= gbufferMrt == 2;
    }
    const bool lightmap = giPhase && it.gi == 1, probes = giPhase && it.gi == 2;
    // Subsurface block (Subsurface.h): its own permutation, injected into the colour passes only.
    const uint8_t subsurface = giPhase && !materialCapture && subsurfaceShaderActive(*it.mat) ? 1 : 0;
    // tex13 is Shader Graph's first sampler; opt-in GI and graph materials
    // move to tex14+ when GI occupies tex13. GPU-driven ICB uses a separate ABI.
    const bool dynamicGi = giPhase &&
                           dynamicGiAtlas_.valid();
    const uint32_t gpuInstanceShaderBit = gpuInstances ? (1u << 26) : 0u;
    const uint32_t studioShaderBits = (geometryMainView_ && (phase == 1 || phase == 2) && studioDebugMode_ >= 2)
                                    ? uint32_t(studioDebugMode_) << 17 : 0u;
    const auto* candidateGraph=it.mat->shaderGraph&&int(matQuality_)>=it.mat->shaderGraph->minQuality?it.mat->shaderGraph.get():nullptr;
    const bool availableAlphaR8=mask&&resolvedMaterialAlphaCoverage(*it.model,*it.mat).valid();
    const bool allowVirtual=giPhase&&!materialPalette;
    ModelVirtualTextureBinding vtBinding;
    const bool availableVirtual=allowVirtual&&resolveModelVirtualTexture(*it.model,*it.mat,vtBinding);
    const auto sampling=modelSamplingPlan(dev_->maxFragmentTextureSlots(),candidateGraph?candidateGraph->textures.size():0,
        candidateGraph!=nullptr,candidateGraph&&candidateGraph->usesVirtualTexture,availableVirtual,dynamicGi,availableAlphaR8,allowVirtual);
    const auto selectedGraph=sampling.graph?it.mat->shaderGraph:nullptr;
    const auto* graph=selectedGraph.get();
    const bool alphaR8=sampling.alphaR8,vtSampling=sampling.virtualTexture;
    const bool environment=giPhase&&modelEnvironment_.valid();
    // Thin-sheet transmission uses existing U2 rows and tex2/4. It does
    // not consume MACRO's U6 or height tex13. Volume/wrap-only modes and
    // replay still retain their previous conservative admission.
    const bool macroSubsurfaceCompatible=!subsurface||
        effectiveSubsurface(*it.mat).mode==SubsurfaceMode::Thin;
    // Ordinary forward GI + MACRO have disjoint bindings only when the
    // renderer can borrow U7 and tex14 for the atlas. VT, graphs, probes,
    // tile replay and external material capture keep their existing routes.
    // Reflection probes take the first slot after MACRO tex13 and the GI
    // atlas (modelMacroUsedTextureSlots), so they only need one more slot.
    const int probeExtraSlot=reflectionProbesBound()?1:0;
    // Thin-subsurface foliage keeps the previous GI+probe refusal: grass
    // blades at MACRO1/2 under heavy overdraw tripled the museum frame
    // (soil-daylight camera 3: 119 -> ~300 ms GPU) while ground materials
    // cost little. Opaque ground/granular surfaces are admitted.
    const bool thinFoliage=subsurfaceShaderActive(*it.mat)&&
        effectiveSubsurface(*it.mat).mode==SubsurfaceMode::Thin;
    const bool macroGiCompatible=!dynamicGi||
        (dev_->maxFragmentTextureSlots()>=15+probeExtraSlot&&!tileReplay&&
         !(probeExtraSlot&&thinFoliage));
    // Only the engine-owned wind rig is vertex-only with a known identity
    // fragment output. Do not admit arbitrary graph code or debug graphs.
    // MACRO U6/tex13, wind tables tex14/15 and optional GI U7/tex16
    // are disjoint. The existing per-fragment metric checks reject locally
    // stretched/nonorthogonal charts; temporal/tile proof remains rigid-only.
    const bool macroWindCompatible=candidateGraph&&selectedGraph==wind::windRigGraph()&&
        !availableVirtual&&!gbufferMrt&&!tileReplay&&
        dev_->maxFragmentTextureSlots()>=(dynamicGi?17:16)+probeExtraSlot;
    // Initial fused colour route: existing UVs and PBR lighting. It does NOT
    // change source geometry, point coverage or depth. U6 is free only in
    // these permutations; all other paths retain their original material.
    // Diagnostic: first reason an authored MACRO material stays at base in
    // the main pass. Counts only; never changes the route.
    if(allowMacroAppearance&&phase==1&&geometryMainView_&&!auxiliaryModelPass_&&
       it.mat->macro.mode!=macro::MaterialMode::Off){
        const char* why=aoReplayExecuting_?"aoReplay":drawCallDebug_||studioDebugMode_?"debugView":
            !normalMap?"noNormalMap":mask?"alphaMask":blend?"blend":lodFade?"lodFade":
            (gpuInstances&&!macroGpuIcbMaterialEligible(it))?"gpuInstances":it.paletteMaterials?"palette":
            (skinned||baked||morph)?"animated":it.vertexOverride.valid()?"vertexOverride":
            (candidateGraph&&!macroWindCompatible)?"graph":availableVirtual?"virtualTexture":
            !macroGiCompatible?"dynamicGi":environment?"environment":(materialCapture&&!checkedMacro)?"materialCapture":
            !macroSubsurfaceCompatible?"subsurface":it.mat->shading!=ShadingModel::Pbr?"shading":
            (it.mat->alpha!=AlphaMode::Opaque||it.mat->transparent)?"transparent":
            !resolvedMaterialTexture(*it.model,*it.mat,&Material::normalTex).valid()?"normalTexture":nullptr;
        if(why)++macroRefusals_[why];
    }
    const bool macroEligible=allowMacroAppearance && !aoReplayExecuting_ && phase==1 &&
        geometryMainView_&&(!auxiliaryModelPass_||checkedMacro)&&!drawCallDebug_&&studioDebugMode_==0&&
        normalMap&&!mask&&!blend&&!lodFade&&
        (!gpuInstances||macroGpuIcbMaterialEligible(it))&&!it.paletteMaterials&&
        !skinned&&!baked&&!morph&&!it.vertexOverride.valid()&&
        (!candidateGraph||macroWindCompatible)&&!availableVirtual&&macroGiCompatible&&!environment&&(!materialCapture||checkedMacro)&&macroSubsurfaceCompatible&&
        it.mat->shading==ShadingModel::Pbr&&it.mat->alpha==AlphaMode::Opaque&&!it.mat->transparent&&
        resolvedMaterialTexture(*it.model,*it.mat,&Material::normalTex).valid();
    // Initial real point-hit route is one analytical sample per covered
    // fragment on locally metric rigid granular charts. MRT, RT and baked
    // receiver parity are separate acceptance gates. Colour-only fallback
    // can still run there under its original admission policy.
    const bool macroBaseSurface=it.nodeIndex<it.model->nodes.size()&&
        it.model->nodes[it.nodeIndex].mesh==int(it.meshIndex);
    // WebKit can lose the entire context during first draw of the combined
    // height/grain shader. Keep the colour variant and ordinary PBR resources
    // for both streamed and resident models, including pipeline warm-up.
#ifdef __EMSCRIPTEN__
    static const bool webkitColourOnly=EM_ASM_INT({
        return /AppleWebKit/.test(navigator.userAgent) &&
            !/Chrome|Chromium|Edg/.test(navigator.userAgent) ? 1 : 0;
    })!=0;
#else
    constexpr bool webkitColourOnly=false;
#endif
    const bool macroDepthEligible=!webkitColourOnly&&macroEligible&&allowMacroAnalytic&&it.rigid&&macroBaseSurface&&
        !materialPalette&&!gbufferMrt&&!rtReflectionsFrame_&&!lightmap&&!probes&&
        !(it.flags&kDrawActorReveal)&&it.dissolve<=0&&
        (dev_->info().backend==gfx::Backend::Metal||dev_->info().backend==gfx::Backend::Vulkan||
         dev_->info().backend==gfx::Backend::GL33||dev_->info().backend==gfx::Backend::GLES3);
    // Main draws use the screen admission mask; a tile replay validates
    // the recorded native permutation's resources without reselecting it
    // from a cropped/supersampled projection or a single batch member.
    const bool grainAllowed=tileReplay?(forcedMacroMode==2||forcedMacroMode==4):
        bool(screenDetailMask&macro::screenDetailGrains);
    const bool heightAllowed=tileReplay?forcedMacroMode>=3:bool(screenDetailMask&macro::screenDetailHeight);
    const bool colourAllowed=tileReplay?forcedMacroMode==1:bool(screenDetailMask&macro::screenDetailColour);
    const bool macroAnalytic=grainAllowed&&macroDepthEligible&&macro::analyticSurfaceEnabled(it.mat->macro);
    // Height uses spare tex13 only in the non-probe ordinary PBR permutation.
    // The existing Model owns and retires the image; no per-draw upload.
    const bool macroHeight=heightAllowed&&macroDepthEligible&&
        dev_->maxFragmentTextureSlots()>=macro::heightReliefTextureSlots+probeExtraSlot&&
        macro::residentHeightReliefTexture(*dev_,*it.model,*it.mat).valid();
    uint8_t macroAppearance=macroHeight?(macroAnalytic?4:3):macroAnalytic?2:
        (colourAllowed&&macroEligible&&macro::appearanceEnabled(it.mat->macro)?1:0);
    if(macroEligible&&!macroAppearance&&!tileReplay&&geometryMainView_&&!auxiliaryModelPass_)
        ++macroRefusals_[!colourAllowed?"screenDetail":!macro::appearanceEnabled(it.mat->macro)?"appearanceDisabled":"other"];
    if(checkedMacro&&(!macroDepthEligible||macroAppearance!=uint8_t(forcedMacroMode)||
       graph||dynamicGi||it.particleSide||subsurfaceShaderActive(*it.mat)||it.mat->doubleSided||it.mat->coverageFringe))return {};
    if(tileReplay){
        // No conflicting uniform/MRT ABI and no re-evaluation of the
        // main pass's chosen analytical mode. Replay failure is fatal
        // to the scratch tile, never to the ordinary scene.
        if(gbufferMrt||materialCapture||materialPalette||lodFade||blend||
           graph||candidateGraph||availableVirtual||dynamicGi||environment||
           lightmap||probes||subsurface||rtReflectionsFrame_||
           (it.flags&kDrawActorReveal))return {};
        if(forcedMacroMode>=2&&uint8_t(forcedMacroMode)!=macroAppearance)return {};
        if(forcedMacroMode==1&&(!macroEligible||!macro::appearanceEnabled(it.mat->macro)))return {};
        if(tilePhase==macro::TileModelPass::Base&&forcedMacroMode>=2)return {};
        macroAppearance=uint8_t(forcedMacroMode);
    }
    if(surfaceRay&&(materialCapture||checkedMacro||macroAppearance!=3||phase!=1||instancePalette||twoSided||warmingPipelines_||
       particleSide||candidateGraph||dynamicGi||subsurface||
       (gpuInstances&&(!instanced||dev_->info().backend!=gfx::Backend::Metal))||
       (tileReplay&&(instanced||gpuInstances||(tilePhase!=macro::TileModelPass::NativeCentre&&
                                              tilePhase!=macro::TileModelPass::Candidate)))))return {};
    const bool macroSlab=allowMacroAppearance&&phase==2&&!tileReplay&&!instanced&&!gpuInstances&&!instancePalette&&
        macroSlabCaptureReady_&&hdrFrame_&&geometryMainView_&&!auxiliaryModelPass_&&!drawCallDebug_&&studioDebugMode_==0&&
        blend&&normalMap&&!mask&&!materialCapture&&!availableVirtual&&!candidateGraph&&!dynamicGi&&!environment&&!subsurface&&
        macroSlabCandidate(it);
    if(slabApplied)*slabApplied=macroSlab;
    if(macroApplied)*macroApplied=macroAppearance;
    const uint8_t particleOwnerMode=!particleSide||!it.particleTraceEligible?0:
        particleSide==2?particleOwnerMode_:(macroAppearance==2||macroAppearance==4?macroAppearance:0);
    const bool aoPreviousDeformation=gbufferMrt==5&&(skinned||baked||morph)&&!normalMap&&!graph&&!vtSampling&&!dynamicGi&&!environment&&!lightmap&&!probes&&!subsurface&&!materialPalette;
    if(environment&&(candidateGraph||availableVirtual||dynamicGi||lightmap||probes||materialCapture||matQuality_==MaterialQuality::Low||dev_->maxFragmentTextureSlots()<14)){
        modelError_="model HDR environment conflicts with graph/VT/GI or material tier";return {};
    }
    const int virtualAtlasSlot=sampling.atlasSlot,virtualTableSlot=sampling.tableSlot;
    const bool vtTrilinear=vtSampling&&vtBinding.indexedMipTable;
    const bool macroGi=dynamicGi&&macroAppearance!=0;
    const bool macroWind=macroWindCompatible&&macroAppearance!=0;
    const int graphTextureSlot=macroWind?14:sampling.graphSlot,
              dynamicGiTextureSlot=macroGi?(macroWind?16:14):sampling.dynamicGiSlot;
    if(dynamicGi&&dynamicGiTextureSlot>=dev_->maxFragmentTextureSlots()) {
        modelError_="dynamic GI exceeds base PBR fragment texture budget";
        return {};
    }
    const int usedTextureSlots=std::max(modelUsedTextureSlots(sampling,graph?graph->textures.size():0,shadow,dynamicGi,environment),
        modelMacroUsedTextureSlots(macroAppearance,macroGi,macroWind,graph?graph->textures.size():0));
    const int probeSlot=modelReflectionProbeSlot(usedTextureSlots,giPhase,shadow,materialCapture);
    // Only a single plain colour draw can prove that no fragment is discarded.
    // Mixed batches, auxiliary outputs and authored effects keep the general shader.
    // Explicit secondary PSO request; leave the ordinary material/geometry
    // permutation selection untouched. A certified dedicated stream already
    // contains final positions/normals: it must not execute skin/morph twice.
    const bool vsmStream=(sunVsmReceiver||localSurfaceReceiver)&&!instanced&&
        it.sunVsmCertifiedVertexStream&&it.vertexOverride.valid()&&
        modelVertexOverrideGpuReady(*dev_,*it.model,it.vertexOverride,it.vertexOverrideCount);
    // BAKED and canonical WindRig use per-instance U0.anim. The actual
    // batch is checked member-by-member in drawModelBatch before requesting
    // this permutation. Shared U3 skin matrices and U4 morph remain single.
    const bool vsmShaderPose=(sunVsmReceiver||localSurfaceReceiver)&&
        (!instanced||(baked&&!skinned&&!morph))&&
        it.sunVsmCertifiedShaderPose&&(!it.vertexOverride.valid()||
            (vsmStream&&skinned&&!baked&&!morph));
    const bool vsmWind=(sunVsmReceiver||localSurfaceReceiver)&&
        it.sunVsmCertifiedWind&&
        ((selectedGraph==wind::windRigGraph()&&sampling.graphSlot==13)||
         (selectedGraph==terraweave::canopyWindGraph()&&it.mat->shaderGraph==selectedGraph)||
         (!selectedGraph&&!it.mat->shaderGraph))&&
        !dynamicGi&&!availableVirtual&&!environment&&!skinned&&!baked&&!morph&&
        !it.vertexOverride.valid();
    const bool vsmGeometry=(it.rigid&&!it.vertexOverride.valid())||vsmStream||vsmShaderPose||vsmWind;
    const bool vsmMask=mask&&sunVsmAlphaEpoch_&&(vsmStream||vsmShaderPose||vsmWind)&&
        sunVsmEquivalentCutout(*it.mat)&&(!instanced||vsmWind||(vsmShaderPose&&baked&&!morph));
    // Reject unqualified source variants.
    if(sunVsmReceiver&&(phase!=1||!sunVsmColourResourcesCurrent()||gpuInstances||instancePalette||
       tileReplay||checkedMacro||surfaceRay||(mask&&!vsmMask)||blend||lodFade||((skinned||baked||morph)&&!vsmShaderPose)||
       !vsmGeometry||(it.displacedVertexSource&&!vsmWind)||it.gpuIndexed.valid()||
       it.gpuLodAvailable||(it.mat->shaderGraph&&!vsmWind)||materialPalette||materialCapture||gbufferMrt||
       aoReplayExecuting_||it.gi||vtSampling||subsurface||(macroAppearance&&localSurfaceReceiver)||
       macroSlab||particleSide||it.mat->shadowDiffusion>0.f||it.mat->thinTransmission>0.f||
       it.mat->shading!=ShadingModel::Pbr||
       usedTextureSlots>kSunVsmAtlasSlot||probeSlot>=kSunVsmAtlasSlot))return {};
    if(localSurfaceReceiver&&(!localVsmSurfaceSlotsFit(dev_->maxFragmentTextureSlots(),sunVsmReceiver)||phase!=1||!localVsmSurfaceModelCurrent()||
       (instanced&&!vsmWind&&!(vsmShaderPose&&baked&&!morph))||
       gpuInstances||instancePalette||tileReplay||checkedMacro||surfaceRay||
       (mask&&!vsmMask)||blend||lodFade||((skinned||baked||morph)&&!vsmShaderPose)||!vsmGeometry||
       (it.displacedVertexSource&&!vsmWind)||it.gpuIndexed.valid()||it.gpuLodAvailable||(it.mat->shaderGraph&&!vsmWind)||
       materialPalette||materialCapture||gbufferMrt||aoReplayExecuting_||it.gi||lightmap||probes||
       vtSampling||subsurface||macroAppearance||macroSlab||particleSide||
       it.mat->shadowDiffusion>0.f||it.mat->thinTransmission>0.f||it.mat->sssStrength>0.f||
       it.mat->shading!=ShadingModel::Pbr||probeSlot>=kLocalVsmSurfaceAtlasSlot||usedTextureSlots>kLocalVsmSurfaceAtlasSlot))
        return {};
    const bool opaqueUnlit = phase == 1 && !instanced && !gpuInstances && !materialPalette &&
        !blend && !lodFade && !normalMap && !graph && !vtSampling && !materialCapture &&
        !gbufferMrt && !aoReplayExecuting_ && !studioDebugMode_ && !drawCallDebug_ &&
        !particleSide && !macroAppearance && !it.dissolve && !(it.flags & kDrawActorReveal) &&
        it.mat->alpha == AlphaMode::Opaque && it.mat->shading == ShadingModel::Unlit &&
        it.mat->fixedLight.w <= 0.5f;
    const uint32_t shaderKey = (opaqueUnlit ? kKeyOpaqueUnlit : 0u) | (environment ? kKeyModelEnvironment : 0u) | (probeSlot >= 0 ? kKeyReflectionProbes : 0u) | (vtSampling ? kKeyModelVirtualTexture : 0u) |
        (vtTrilinear ? kKeyModelVirtualTrilinear : 0u) |
        (alphaR8 ? kKeyModelVirtualAlpha : 0u) |
        gpuInstanceShaderBit | (materialCapture ? 0u : studioShaderBits) |
        (materialCapture ? (1u<<24) : 0u) | (surfaceCapture ? (1u<<23) : 0u) |
                               (instancePalette ? kKeyMaterialInstancePalette : 0u) | (skinned ? kKeySkinned : 0u) | (normalMap ? kKeyNormalMap : 0u) | (mask ? kKeyAlphaMask : 0u) |
                               (shadow ? kKeyShadow : 0u) | (baked ? kKeyBaked : 0u) | (morph ? kKeyMorph : 0u) |
                               (instanced ? kKeyInstanced : 0u) | (outline ? kKeyOutline : 0u) |
                               ((drawCallDebug_ && geometryMainView_ && (phase == 1 || phase == 2)) ? kKeyDrawCallView : 0u) |
                               (lightmap ? kKeyLightmap : 0u) | (probes ? kKeyProbes : 0u) | (lodFade ? kKeyLodFade : 0u) | (materialPalette ? kKeyMaterialPalette : 0u) | (dynamicGi ? kKeyDynamicGi : 0u);
    const bool fadeDepth = blend && !outline && !alphaBlended(it.mat->alpha) && (it.flags & kDrawFadeDepth) && !transparentItem(it.flags);
    const uint32_t pipeKey = shaderKey | (blend ? 16u : 0u) | (twoSided ? 32u : 0u) |
        (fadeDepth ? 64u : 0u) | (depthAfter ? 1024u : 0u) | (maskPass ? (1u << 29) : 0u);

    const uint8_t gbufferKey=gbufferMrt|uint8_t(aoReplayExecuting_&&phase==1?0x80u:0u)|uint8_t(depthPrepass_&&phase==1?0x40u:0u);
    const auto pattern=it.mat->macro.appearance.pattern;
    const bool sediment=macroAppearance&&(pattern==macro::AppearancePattern::SedimentLight||pattern==macro::AppearancePattern::SedimentDark);
    // A close particle shoulder replays the primary grain owner on the second
    // draw. Compile the two actual shape families as constants so neither
    // lookup carries the other sphere, crystal, fibre and pore intersectors.
    const uint8_t nativeLayout=particleSide&&(macroAppearance==2||macroAppearance==4)
        ?it.mat->macro.grain.layoutVersion:0;
    const uint8_t ownerLayout=particleOwnerMode
        ?(particleSide==2?uint8_t(particleOwner_.surface.appearance.keys[3]):nativeLayout):0;
    const uint16_t particleLayouts=uint16_t(nativeLayout)|(uint16_t(ownerLayout)<<8);
    const bool singleCompare = !shadow && !opaqueUnlit && mobileSingleCompare();
    const bool splitSunVsm=sunVsmReceiver&&sunVsmSplitRequested_;
    const ModelShaderKey skey{shaderKey, selectedGraph, gfx::BlendMode::Opaque, gbufferKey, subsurface, macroAppearance,tilePass,macroSlab,particleSide,particleOwnerMode,sediment,particleLayouts,surfaceRay,singleCompare,sunVsmReceiver,splitSunVsm,localSurfaceReceiver};
    const auto blendMode=particleSide==2?gfx::BlendMode::Alpha:blend ? (outline ? gfx::BlendMode::Alpha :
        alphaBlended(it.mat->alpha) ? materialBlendMode(it.mat->alpha) : gfx::BlendMode::Alpha) : gfx::BlendMode::Opaque;
    const ModelShaderKey pkey{pipeKey, selectedGraph, blendMode, gbufferKey, subsurface, macroAppearance,tilePass,macroSlab,particleSide,particleOwnerMode,sediment,particleLayouts,surfaceRay,singleCompare,sunVsmReceiver,splitSunVsm,localSurfaceReceiver};
    for (auto& [k, p] : modelPipes_) if (k == pkey) {
        if(warmingPipelines_ && !p.valid())warmingFailed_=true;
        if(environment&&!p.valid())modelError_="HDR environment model pipeline unavailable";
        return p;
    }

    // Count failed variants too: no unbounded retry or graph-specialized
    // native PSO growth within the existing fenced program generation.
    if(surfaceRay&&static_cast<size_t>(std::count_if(modelPipes_.begin(),modelPipes_.end(),
       [](const auto& entry){return bool(entry.first.surfaceRay);}))>=macro::maxSurfaceRayNativeVariants)return {};
    for (auto it=pendingModelPipes_.begin();it!=pendingModelPipes_.end();++it) if(it->first==pkey) {
        gfx::PipelineHandle result;
        if (!it->second(result)) { warmingPending_=true; return {}; }
        pendingModelPipes_.erase(it);
        if (!result.valid()) {
            modelError_="model pipeline: "+dev_->lastError();
            if(warmingPipelines_)warmingFailed_=true;
        }
        modelPipes_.push_back({pkey,result}); return result;
    }
    ShaderEntry* entry = nullptr;
    for (auto& [k, s] : modelShaders_) if (k == skey) entry = &s;
    if (!entry) {
        if(std::getenv("AIVERSE_STREAM_TRACE"))std::fprintf(stderr,"[stream-pipeline] shader=%u graph=%d\n",shaderKey,graph?1:0);
        std::string defs;
        defs += "#define AIVERSE_INST " + std::to_string(instanced ? instanceLimit_ : 1) + "\n";
        if (gpuInstances && dev_->info().backend == gfx::Backend::Metal){
            defs += "#define GPU_INSTANCE_BUFFER 1\n";
            if(macroAppearance)defs+=gfx::gpuIcbMacroModeDefine(macroAppearance);
        }
        if (opaqueUnlit) defs += "#define AIVERSE_OPAQUE_UNLIT 1\n";
        if (singleCompare) defs += "#define AIVERSE_MOBILE_SINGLE_COMPARE 1\n";
        if (skinned) defs += "#define SKINNED 1\n";
        if (baked) defs += "#define BAKED 1\n";
        if (morph) defs += "#define MORPH 1\n";
        if(particleSide)defs+="#define MACRO_PARTICLE_SIDE "+std::to_string(particleSide)+"\n";
        if (normalMap) defs += "#define NORMALMAP 1\n";
        if (environment) defs += "#define AIVERSE_MODEL_ENVIRONMENT 1\n";
        if (probeSlot >= 0) defs += reflection_probe::defines(probeSlot);
        if (mask) defs += "#define ALPHAMASK 1\n";
        if (alphaR8) defs += "#define VIRTUAL_ALPHA_MASK 1\n";
        if (vtSampling) defs += "#define AIVERSE_MODEL_VT 1\n";
        // Only fragment-only, opaque Shader Graph permutations can have
        // their direct texture slots remapped into the Metal PBR ICB
        // argument table. Vertex-graph texture arguments stay on CPU draws.
        const bool graphIcbCandidate = graph && !dynamicGi && !shadow && !outline &&
            !depthAfter && !mask && !blend && !lodFade &&
            !skinned && !baked && !morph && !materialPalette &&
            graph->vertexMsl.empty() && graph->vertexGlsl.empty() &&
            !graph->outputs.count("vertexOffset") &&
            !graph->outputs.count("vertexNormal") &&
            graph->textures.size() <= 4 && !vtTrilinear;
        if (graphIcbCandidate) {
            defs += "#define AIVERSE_SG_ICB_GRAPH 1\n";
            defs += "#define AIVERSE_SG_TEXTURE_COUNT " +
                std::to_string(graph->textures.size()) + "\n";
        }
        if (materialPalette) defs += "#define MATERIAL_PALETTE 1\n";
        if (instancePalette) defs += "#define MATERIAL_INSTANCE_PALETTE 1\n";
        if (lodFade) defs += "#define LODFADE 1\n";
        if (outline) defs += "#define OUTLINE 1\n";
        if (maskPass) defs += "#define SELECTION_MASK 1\n";
        if (shaderKey & kKeyDrawCallView) defs += "#define DRAW_CALL_VIEW 1\n";
        if (materialCapture) defs += surfaceCapture ? "#define LUMAWEAVE_SURFACE 1\n" : "#define LUMAWEAVE_MATERIAL 1\n";
        if (studioShaderBits && !materialCapture) defs += "#define STUDIO_DEBUG_VIEW " + std::to_string(studioShaderBits >> 17) + "\n";
        if (lightmap) defs += "#define LIGHTMAP 1\n";
        if (probes) defs += "#define PROBES 1\n";
        if (dynamicGi) {
            defs += "#define DYNAMIC_GI 1\n";
            defs += "#define DYNAMIC_GI_TEXTURE tex"+std::to_string(dynamicGiTextureSlot)+"\n";
            defs += "#define DYNAMIC_GI_SLOT "+std::to_string(dynamicGiTextureSlot)+"\n";
            defs += "#define DYNAMIC_GI_BUFFER "+std::to_string((vtSampling||macroGi)?8:7)+"\n";
            defs += std::string("#define DYNAMIC_GI_UNIFORM U")+((vtSampling||macroGi)?"7":"6")+"\n";
        }
        if (lightmap || probes) defs += "#define AIVERSE_GIQ " + std::to_string(bakedQuality_ == BakedQuality::Low ? 1 : 2) + "\n";
        defs += "#define AIVERSE_Q " + std::to_string(int(matQuality_)) + "\n";
        std::string vs = defs + (shadow ? shaders::kModelShadowVS : shaders::kModelVS);
        std::string fs = defs + (probeSlot >= 0 ? reflection_probe::glslAtlasDeclaration(probeSlot) : std::string()) +
            (shadow ? shaders::kModelShadowFS : shaders::kModelFS);
        // WebGL does not consume MSL. Keep it only for the existing paired
        // source-injection contracts until those are split into backend stages.
#if defined(__EMSCRIPTEN__)
        constexpr bool buildMsl = false;
#else
        constexpr bool buildMsl = true;
#endif
        std::string msl;
        if (buildMsl) msl = defs + (shadow ? shaders::kModelShadowMSL : shaders::kModelMSL);
        if(dynamicGi && (vtSampling||macroGi)) {
            // Resolve names before the Vulkan source binding translator sees them.
            auto rename=[](std::string& text,const std::string& from,const std::string& to) {
                size_t at=0;while((at=text.find(from,at))!=std::string::npos) {
                    text.replace(at,from.size(),to);at+=to.size();
                }
            };
            rename(fs,"uniform U6 {","uniform U7 {");
            rename(fs,"tex13","tex"+std::to_string(dynamicGiTextureSlot));
        }
        // Before the graph: its subsurface outputs assign the variables this injection declares.
        if (subsurface && (!subsurface::injectGlslVertex(vs) || !subsurface::injectGlsl(fs) || (buildMsl && !subsurface::injectMsl(msl)))) {
            modelError_ = "subsurface model shader injection failed";
            ShaderEntry failedEntry;
            failedEntry.failed = true;
            modelShaders_.push_back({skey, failedEntry});
            modelPipes_.push_back({pkey, {}});
            return {};
        }
        if (graph) {
            auto replace = [](std::string& source,const std::string& marker,const std::string& text) {
                const auto at=source.find(marker);if(at!=std::string::npos)source.replace(at,marker.size(),text);
            };
            auto inject = [&](std::string& source,bool metal,bool vertexOnly) {
                const std::string v=metal?"float4":"vec4", v3=metal?"float3":"vec3";
                if(!vertexOnly&&!macroWind) {
                    std::string declarations, args, macros;
                    for(size_t i=0;i<graph->textures.size();++i) {
                        const auto slot=std::to_string(graphTextureSlot+int(i)), index=std::to_string(i);
                        declarations+="uniform sampler2D tex"+slot+";\n";
                        args+=", texture2d<float> tex"+slot+" [[texture("+slot+")]]"+metalGraphSampler(graphTextureSlot+int(i));
                        macros+="#define SG_TEXTURE"+index+"(uv) "+(metal?"tex"+slot+".sample(s"+slot+",uv)":"texture(tex"+slot+",uv)")+"\n";
                        macros+="#define SG_TEXTURE_LOD"+index+"(uv,lod) "+(metal?"tex"+slot+".sample(s"+slot+",uv,level(lod))":"textureLod(tex"+slot+",uv,lod)")+"\n";
                        macros+="#define SG_TEXEL"+index+"(x,y) "+(metal?"tex"+slot+".read(uint2(uint(x),uint(y)))":"texelFetch(tex"+slot+",ivec2(x,y),0)")+"\n";
                    }
                    if(metal) {
                        // The entry point starts a line ("fragment float4 fs_main("): a bare "fragment " also
                        // matches comments, and the parameter list would then be appended to a helper inserted
                        // before the entry (the subsurface block's aiverseSssThrough: Metal compile error).
                        const auto f=source.find("\nfragment ");
                        const auto at=f==std::string::npos?f:source.find(") {",f);
                        // Direct Metal graph parameters are not valid in a
                        // GPU-encoded ICB. Its fragment instead reads the
                        // same resources from IcbPbrTextures [[buffer(8)]].
                        if(at!=std::string::npos)
                            source.insert(at,
                                "#if !defined(AIVERSE_ICB_PBR)\n"+
                                args+"\n#endif\n");
                    } else source=declarations+source;
                    const auto uv=metal?"in.uv":"v_uv", wp=metal?"in.wpos":"v_wpos", np=metal?"in.nrm":"v_nrm";
                    std::string code;
                    if(metal && graphIcbCandidate) {
                        code+="#if defined(AIVERSE_ICB_PBR)\n";
                        for(size_t i=0;i<graph->textures.size();++i) {
                            const auto slot=std::to_string(kGraphTextureSlot+int(i));
                            code+="#define tex"+slot+" icbTextures.tex"+slot+"\n";
                            if(kGraphTextureSlot+int(i)<16)
                                code+="#define s"+slot+" icbTextures.s"+slot+"\n";
                        }
                        code+="#endif\n";
                    }
                    code+="\n#define SG_SAMPLE(uv) "+std::string(metal?"tex1.sample(s1,uv)":"texture(tex1,uv)")+"\n"+macros;
                    if (graph->usesVirtualTexture) {
                        if (vtSampling) {
                            const std::string sampled =
                                modelVirtualSampleExpression(metal,vtTrilinear,
                                    "tex"+std::to_string(virtualAtlasSlot),
                                    "tex"+std::to_string(virtualTableSlot),
                                    "uv",metal ? "tex1.sample(s1,(uv))" :
                                                 "texture(tex1,(uv))");
                            code+="#define SG_SAMPLE_VIRTUAL(uv) "+sampled+"\n";
                        } else
                            code+="#define SG_SAMPLE_VIRTUAL(uv) SG_SAMPLE(uv)\n";
                    }
                    code+=std::string(metal?"float2":"vec2")+" sg_uv="+uv+"; "+v+" sg_input=base;\n";
                    code+=v3+" sg_world="+wp+", sg_object="+(metal?"in.opos":"v_opos")+", sg_normal="+np+", sg_view="+(metal?"f.camPos.xyz":"u_camPos.xyz")+"-"+wp+";\n";
                    code+=v+" sg_color="+(metal?"in.col":"v_col")+"; float sg_time="+(metal?"f.camPos.w":"u_camPos.w")+";\n";
                    // Projected world position gives the same normalized screen coordinates in colour/shadow passes.
                    code+=v+" sg_clip="+(metal?"f.viewProj":"u_viewProj")+"*"+v+"("+wp+",1.0); "+(metal?"float2":"vec2")+" sg_screen=sg_clip.xy/max(abs(sg_clip.w),0.00001)*0.5+0.5;\n";
                    code+=graph::statements(*graph,metal)+"base="+graph->outputs.at("color")+";\n";
                    if (graph->usesVirtualTexture) code+="#undef SG_SAMPLE_VIRTUAL\n";
                    code+="#undef SG_SAMPLE\n";
                    replace(source,"// SG_COLOR",code);
                    std::string surface;
                    for(auto name:{"roughness","metallic","occlusion","emission","normal"}) {
                        auto it=graph->outputs.find(name);if(it==graph->outputs.end())continue;
                        const std::string key=name;
                        if(key=="normal") surface+="n="+it->second+".xyz/max(length("+it->second+".xyz),0.00001);\n";
                        else if(key=="occlusion") surface+="ao=clamp("+it->second+".r,0.0,1.0);\n";
                        else surface+=(key=="roughness"?"rough":key=="emission"?"emis":"metallic")+std::string(" = ")+it->second+(key=="emission"?".rgb;\n":".r;\n");
                    }
                    // Subsurface outputs exist only in the SUBSURFACE permutation (SubsurfaceShaders.h).
                    if(subsurface) {
                        if(auto it=graph->outputs.find("subsurfaceColor");it!=graph->outputs.end())surface+="sss_color=max("+it->second+".rgb,"+v3+"(0.0));\n";
                        if(auto it=graph->outputs.find("thickness");it!=graph->outputs.end())surface+="sss_thickness=clamp("+it->second+".r,0.0,1.0);\n";
                        if(auto it=graph->outputs.find("transmission");it!=graph->outputs.end())surface+="sss_transmission=clamp("+it->second+".r,0.0,1.0);\n";
                    }
                    replace(source,"// SG_SURFACE",surface);
                }
                // Do not inject unused texture arguments into the Metal
                // vertex entry point of a fragment-only graph ICB shader.
                // A GPU-encoded ICB does not bind per-command vertex textures.
                if(vertexOnly || (metal && !graphIcbCandidate)) {
                    const std::string pos=metal?"d.p":"p", normal=metal?"d.n":"n";
                    std::string code="{\n"+std::string(metal?"float2 sg_uv=uvTransform(m,in.uv);":"vec2 sg_uv=uvTransform(a_uv);");
                    code+=v3+" sg_object="+pos+".xyz, sg_world=(I.model*"+pos+").xyz;\n";
                    code+=v3+" sg_c0=I.model[0].xyz,sg_c1=I.model[1].xyz,sg_c2=I.model[2].xyz;\n";
                    code+=v3+" sg_normal="+(metal?"float3x3":"mat3")+"(cross(sg_c1,sg_c2),cross(sg_c2,sg_c0),cross(sg_c0,sg_c1))*"+normal+"*(dot(sg_c0,cross(sg_c1,sg_c2))<0.0?-1.0:1.0);\n";
                    code+=v3+" sg_view="+(metal?"f.camPos.xyz":"u_camPos.xyz")+"-sg_world; "+v+" sg_color="+(metal?"in.col":"a_col")+"; float sg_time="+(metal?"f.camPos.w":"u_camPos.w")+";\n";
                    std::string args,declarations,macros;
                    for(size_t i=0;i<graph->textures.size();++i) {
                        const auto slot=std::to_string(graphTextureSlot+int(i)),index=std::to_string(i);
                        declarations+="uniform sampler2D tex"+slot+";\n";
                        args+=", texture2d<float> tex"+slot+" [[texture("+slot+")]]"+metalGraphSampler(graphTextureSlot+int(i));
                        macros+="#define SG_TEXTURE_LOD"+index+"(uv,lod) "+(metal?"tex"+slot+".sample(s"+slot+",uv,level(lod))":"textureLod(tex"+slot+",uv,lod)")+"\n";
                        // Exact integer texel fetch for vertex data tables (hierarchical
                        // wind rigs, WindRigShader.h): no filtering, wrapping or mips.
                        macros+="#define SG_TEXEL"+index+"(x,y) "+(metal?"tex"+slot+".read(uint2(uint(x),uint(y)))":"texelFetch(tex"+slot+",ivec2(x,y),0)")+"\n";
                    }
                    if(metal)replace(source,"vs_main(VERTEX_ARGS)","vs_main(VERTEX_ARGS"+args+")");else source=declarations+source;
                    code+=macros;
                    code+=metal?graph->vertexMsl:graph->vertexGlsl;
                    if(auto it=graph->outputs.find("vertexOffset");it!=graph->outputs.end())code+=pos+".xyz += "+it->second+".xyz;\n";
                    if(auto it=graph->outputs.find("vertexNormal");it!=graph->outputs.end())code+=normal+" = "+it->second+".xyz;\n";
                    code+="}\n";replace(source,"// SG_VERTEX",code);
                }
            };
            inject(vs,false,true);inject(fs,false,false);
            if (buildMsl) {
                inject(msl,true,false);
                for(int slot=16;slot<graphTextureSlot+int(graph->textures.size());++slot) {
                    const auto at=msl.find("using namespace metal;");
                    if(at!=std::string::npos)msl.insert(at+22,"\nconstexpr sampler s"+std::to_string(slot)+"(coord::normalized, address::repeat, filter::linear, mip_filter::linear);");
                }
            }
        }
        const bool extendedVtSlots = dev_->info().backend == gfx::Backend::Metal &&
                                     dev_->maxFragmentTextureSlots() > 16;
        if (vtSampling && !(buildMsl ?
            injectModelVirtualTextureSampling(fs,msl,virtualAtlasSlot,virtualTableSlot,
                                              extendedVtSlots,vtTrilinear) :
            injectModelVirtualTextureGlsl(fs,virtualAtlasSlot,virtualTableSlot,
                                          extendedVtSlots,vtTrilinear))) {
            modelError_ = "model virtual-texture shader insertion failed";
            return {};
        }
        // Inject before MRT rewriting; the existing surface G-buffer still
        // receives the ordinary PBR normal/roughness and the refined colour.
        const bool displacedReceiver=materialCapture&&macroAppearance>=2;
        if(surfaceRay?!macro::injectSurfaceRayModelShaders(fs,msl,*surfaceRay,buildMsl):
           ((displacedReceiver&&!macro::injectCheckedMacroModelReceiverShaders(fs,msl,macroAppearance,buildMsl))||
           (!displacedReceiver&&((macroAppearance==4&&!macro::injectCompositeReliefShaders(fs,msl,buildMsl))||
           (macroAppearance==3&&!macro::injectHeightReliefShaders(fs,msl,buildMsl))||
           (macroAppearance==2&&!macro::injectAnalyticShaders(fs,msl,buildMsl))||
           (macroAppearance==1&&!macro::injectAppearanceShaders(fs,msl,buildMsl))))||
           (sediment&&!macro::injectSedimentSampling(fs,msl,buildMsl))||
           (macroSlab&&!macro::injectSlabTransmissionShaders(fs,msl,buildMsl)))){
            ShaderEntry failedEntry;failedEntry.failed=true;
            modelShaders_.push_back({skey,failedEntry});
            modelPipes_.push_back({pkey,{}});
            return {};
        }
        // Surface G-buffer: second colour output derived from the final sources (graph/VT included).
        // The request-free path never reaches this, so its sources stay byte-for-byte unchanged.
        const bool certifyDiffuse=!subsurface&&!graph&&!vtSampling&&!lightmap&&!probes;
        if (gbufferMrt && (!gbuffer::injectModelGlsl(fs) || (buildMsl && !gbuffer::injectModelMsl(msl)) ||
                           (gbufferMrt == 2 && (!gbuffer::injectSpecularGlsl(fs) || (buildMsl && !gbuffer::injectSpecularMsl(msl)))) ||
                            (gbufferMrt >= 3 && (!gbuffer::injectIndirectDiffuseGlsl(fs,certifyDiffuse) ||
                                                (buildMsl && !gbuffer::injectIndirectDiffuseMsl(msl,certifyDiffuse)))) ||
                            (gbufferMrt >= 4 && (!gbuffer::injectAoMotionIdentityGlsl(fs)||(buildMsl && !gbuffer::injectAoMotionIdentityMsl(msl)))) ||
                            (gbufferMrt == 5 && (!gbuffer::injectAoMotionFloat32Glsl(vs,fs,aoPreviousDeformation)||(buildMsl && !gbuffer::injectAoMotionFloat32Msl(msl,aoPreviousDeformation)))))) {
            modelError_ = "surface G-buffer model shader injection failed";
            ShaderEntry failedEntry;
            failedEntry.failed = true;
            modelShaders_.push_back({skey, failedEntry});
            modelPipes_.push_back({pkey, {}});
            return {};
        }
        if(tileReplay&&!macro::injectTileModelShaders(vs,fs,msl,tilePhase,macroAppearance,buildMsl)){
            modelError_="MACRO tile model shader injection failed";
            ShaderEntry failedEntry;failedEntry.failed=true;
            modelShaders_.push_back({skey,failedEntry});
            modelPipes_.push_back({pkey,{}});
            return {};
        }
        if(particleSide&&!macro::injectParticleMix(vs,fs,msl,particleSide,macroAppearance,particleOwnerMode,nativeLayout,ownerLayout,buildMsl)){
            modelError_="particle material shader interface mismatch";
            return {};
        }
        if(sunVsmReceiver&&!(localSurfaceReceiver?local_vsm_surface_shader::injectCombined(vs,fs,msl,true,splitSunVsm):
           sun_vsm_sampling_shader::injectReceiverVariant(vs,fs,msl,true,splitSunVsm))){
            ShaderEntry failedEntry;failedEntry.failed=true;
            modelShaders_.push_back({skey,failedEntry});modelPipes_.push_back({pkey,{}});
            return {};
        }
        if(localSurfaceReceiver&&!sunVsmReceiver&&!local_vsm_surface_shader::injectModel(fs,msl)){
            ShaderEntry failedEntry;failedEntry.failed=true;
            modelShaders_.push_back({skey,failedEntry});modelPipes_.push_back({pkey,{}});
            return {};
        }
        gfx::ShaderDesc sd;
        // A separate mesh compilation is safe only for the unmodified rigid
        // permutation. Graphs, displacement and additional vertex bindings stay indexed.
        if (dev_->info().backend==gfx::Backend::Metal && !shadow && (!instanced || !lodFade) &&
            !gpuInstances && !skinned && !baked && !morph &&
            !lightmap && !probes && !materialPalette && !outline && !maskPass &&
            !materialCapture && !gbufferMrt && msl==defs+shaders::kModelMSL) {
            msl += "\n// AIVERSE_RIGID_MESH_ENTRY\n";
        }
        sd.glslVertex = vs.c_str(); sd.glslFragment = fs.c_str(); sd.msl = msl.c_str();
        sd.linearTarget = gbufferMrt||tileReplay||displacedReceiver;   // MRT pipelines declare RGBA16F directly (no backend HDR variant)
        // tex11/tex12: SSR scene colour/depth; graph textures follow at kGraphTextureSlot.
        sd.uniformSlots = aoPreviousDeformation ? 8 : dynamicGi ? ((vtSampling||macroGi) ? 8 : 7) : (vtSampling||environment||macroAppearance||macroSlab) ? 7 : (shadow ? 5 : 6);
        if(tileReplay)sd.uniformSlots=tilePhase==macro::TileModelPass::NativeReceiver?7:8;
        sd.textureSlots = alphaR8 ? 16 : vtSampling ? virtualTableSlot+1 :
            (graph && !graph->textures.empty() ?
            graphTextureSlot+int(graph->textures.size()) : shadow ? 9 : 13);
        sd.textureSlots=std::max(sd.textureSlots,dynamicGi ? dynamicGiTextureSlot+1 : 0);
        if(environment)sd.textureSlots=std::max(sd.textureSlots,14);
        if(macroAppearance>=3)sd.textureSlots=std::max(sd.textureSlots,macro::heightReliefTextureSlots);
        if(particleSide==2&&particleOwnerMode==4)sd.textureSlots=std::max(sd.textureSlots,16);
        if(probeSlot>=0)sd.textureSlots=std::max(sd.textureSlots,probeSlot+1);
        if(sunVsmReceiver){sd.textureSlots=(splitSunVsm?kSunVsmDynamicTableSlot:kSunVsmPageTableSlot)+1;sd.requireLinkedProgram=true;}
        if(localSurfaceReceiver){
            sd.uniformSlots=kLocalVsmModelUniformSlot+1;sd.textureSlots=localVsmSurfaceSpotSlot(sunVsmReceiver)+1;sd.requireLinkedProgram=true;
        }
        sd.label = localSurfaceReceiver?(sunVsmReceiver?"combined VSM PBR model receiver":"local VSM PBR model receiver"):sunVsmReceiver?"sun VSM model receiver":surfaceRay?"MACRO surface ray model":macroSlab?"MACRO dielectric slab":tileReplay?"MACRO tile model":shadow ? "model shadow" : "model"; // U5/tex9: lights, tex10: height field
        ShaderEntry e;
        if (warmingPipelines_ || asyncPipelineCompiles_) e.job=dev_->createShaderAsync(sd);
        else e.shader = dev_->createShader(sd);
        if (!e.job && !e.shader.valid()) {
            e.failed = true;
            if(warmingPipelines_)warmingFailed_=true;
            modelError_ = "model shader (" + defs + "): " + dev_->lastError();
            std::fprintf(stderr, "%s\n", modelError_.c_str());
        }
        modelShaders_.push_back({skey, e});
        entry = &modelShaders_.back().second;
    }
    if (entry->job) {
        if (!entry->job(entry->shader)) { warmingPending_=true; return {}; }
        entry->job={};
        if (!entry->shader.valid()) {
            entry->failed=true;
            if(warmingPipelines_)warmingFailed_=true;
            modelError_="model shader: "+dev_->lastError();
        }
    }
    if(warmingPipelines_ && entry->failed)warmingFailed_=true;
    if(std::getenv("AIVERSE_STREAM_TRACE"))std::fprintf(stderr,"[stream-pipeline-state] key=%u phase=%d\n",pipeKey,phase);
    gfx::PipelineHandle ph;
    if (!entry->failed) {
        gfx::PipelineDesc pd;
        pd.shader = entry->shader;
        pd.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
        pd.attrs[1] = {1, gfx::VertexFormat::Float3, 12};
        pd.attrs[2] = {2, gfx::VertexFormat::Float2, 24};
        pd.attrs[3] = {3, gfx::VertexFormat::Float4, 32};
        pd.attrs[4] = {4, gfx::VertexFormat::UByte4N, 48};
        pd.attrs[5] = {5, gfx::VertexFormat::UByte4, 52};
        pd.attrs[6] = {6, gfx::VertexFormat::UByte4N, 56};
        pd.attrCount = 7;
        pd.stride = sizeof(ModelVertex);
        pd.indexType = gfx::IndexType::UInt32;
        pd.cull = maskPass ? (it.mat->doubleSided ? gfx::CullMode::None : gfx::CullMode::Back) :
                  outline ? gfx::CullMode::Front : twoSided ? gfx::CullMode::None : gfx::CullMode::Back;
        if (maskPass) {
            pd.depthWrite=false;
            // A separately compiled mask VS can round coplanar depth by an
            // ulp. Bias only this read-only replay to avoid internal holes.
            pd.depthBiasConstant=-1.f;pd.depthBiasSlope=-1.f;
        }
        if (shadow) {
            pd.depthOnly = true;
            pd.depthBiasConstant = 2.0f; pd.depthBiasSlope = 2.5f;
        } else if(particleSide==2){
            pd.blend=gfx::BlendMode::Alpha;
            pd.depthWrite=true;
        } else if (blend) {
            pd.blend = blendMode;
            pd.depthWrite = fadeDepth;
        } else if (depthAfter) {
            pd.colorWrite = false;
        }
        if (depthPrepass_ && phase == 1) {
            pd.colorWrite = false;
            pd.depthBiasConstant = 2.0f; pd.depthBiasSlope = 1.0f;
        }
        pd.label = shadow ? "model shadow" : outline ? "model outline" : depthAfter ? "model depth" : "model";
        if (gbufferMrt) {
            pd.colorFormat = gfx::PixelFormat::RGBA16F;
            pd.colorAttachmentCount = (gbufferMrt == 2 || gbufferMrt >= 4) ? 4 : gbufferMrt == 3 ? 3 : 2;
            pd.additionalColorFormats[0] = gfx::PixelFormat::RGBA16F;
            pd.additionalColorFormats[1] = gfx::PixelFormat::RGBA16F;   // specular weight W (RT composite)
            pd.additionalColorFormats[2] = gbufferMrt==5?gfx::PixelFormat::RGBA32F:gfx::PixelFormat::RGBA16F; // specular E or AO guide
            pd.label = gbufferMrt == 2 ? "model + surface + specular G-buffer" : gbufferMrt == 3 ? "model + surface + indirect diffuse" : "model + surface G-buffer";
        }
        if(materialCapture&&macroAppearance>=2)pd.colorFormat=gfx::PixelFormat::RGBA16F;
        if(tileReplay){
            // Native colour + compact receiver use homogeneous FP16.
            // Legacy scratch tile passes retain exact FP32 metadata.
            const bool receiver=tilePhase==macro::TileModelPass::NativeReceiver;
            pd.colorFormat=receiver?gfx::PixelFormat::RGBA16F:gfx::PixelFormat::RGBA32F;
            pd.colorAttachmentCount=tilePhase==macro::TileModelPass::NativeCentre?1:2;
            pd.additionalColorFormats[0]=pd.colorFormat;
            pd.label=receiver?"MACRO native receiver MRT":"MACRO tile model";
        }
        if(surfaceRay)pd.label=tileReplay?"MACRO surface ray tile":"MACRO surface ray main";
        if(aoReplayExecuting_&&phase==1){pd.depthTest=true;pd.depthWrite=false;pd.depthEqualOnly=true;}
        if (warmingPipelines_ || asyncPipelineCompiles_) {
            auto job=dev_->createPipelineAsync(pd);
            if (!job(ph)) { pendingModelPipes_.push_back({pkey,std::move(job)}); warmingPending_=true; return {}; }
        } else ph = dev_->createPipeline(pd);
        if (!ph.valid()) {
            modelError_ = "model pipeline: " + dev_->lastError();
            if(warmingPipelines_)warmingFailed_=true;
        }
    }
    modelPipes_.push_back({pkey, ph});
    return ph;
}

Renderer3D::PipelineWarmStatus
Renderer3D::warmModelPipelinesChecked(const Model& model,const std::vector<Material>* materials) {
    return warmModelPipelinesChecked(model,materials,PipelineWarmForms{});
}
Renderer3D::PipelineWarmStatus
Renderer3D::warmModelPipelinesChecked(
        const Model& model,const std::vector<Material>* materials,const PipelineWarmForms& forms) {
    if(dev_)checkGpuDevice(*dev_);
    warmingPipelines_=true;
    // Shader/pipeline jobs or user-authored graph generation may throw;
    // never let an exception leak the temporary warming mode into the
    // regular frame renderer.
    struct WarmingScope {
        bool& enabled;
        ~WarmingScope(){enabled=false;}
    } scope{warmingPipelines_};
    warmingPending_=warmingFailed_=false;
    auto warm=[&](const ModelItem& item,int phase,bool instanced) {
        const auto pipe=modelPipeline(item,phase,instanced);
        if(!pipe.valid())return;
        // A pending colour variant has no backend ShaderJob to poll.
        // Record its stable handle exactly once; all later owner frames
        // advance it without regenerating the authored scratch Model.
        if(std::find(failedColorWarms_.begin(),failedColorWarms_.end(),
                     pipe)!=failedColorWarms_.end()) {
            warmingFailed_=true;
        }else if(std::find(pendingColorWarms_.begin(),pendingColorWarms_.end(),
                            pipe)!=pendingColorWarms_.end()) {
            warmingPending_=true;
        }else {
            switch(dev_->warmPipelineColorStatus(pipe,gfx::PixelFormat::RGBA16F)) {
            case gfx::Device::PipelineColorWarmStatus::Ready:
                break;
            case gfx::Device::PipelineColorWarmStatus::Pending:
                warmingPending_=true;
                pendingColorWarms_.push_back(pipe);
                break;
            case gfx::Device::PipelineColorWarmStatus::Failed:
                warmingFailed_=true;
                failedColorWarms_.push_back(pipe);
                ++colorWarmFailed_;
                modelError_="model HDR pipeline: "+dev_->lastError();
                break;
            }
        }
    };
    const auto& mats = materials ? *materials : model.materials;
    // Pass contexts (PipelineWarmVariants): the renderer's flags are set as inside that pass, restored after.
    const bool savedMaterial=lumaMaterialCapture_,savedSurface=lumaSurfaceCapture_,savedMrt=surfaceGBufferPass_,savedSpecular=specularGBufferPass_;
    struct Restore { Renderer3D& r; bool m,s,g,sp; ~Restore(){r.lumaMaterialCapture_=m;r.lumaSurfaceCapture_=s;r.surfaceGBufferPass_=g;r.specularGBufferPass_=sp;r.warmProbeVariant_=false;} }
        restore{*this,savedMaterial,savedSurface,savedMrt,savedSpecular};
    struct Context { bool material, surface, mrt, specular, probes; };
    std::vector<Context> contexts;
    const bool probesConfigured = reflectionProbesEnabled_ && !reflectionProbes_.empty() && matQuality_ != MaterialQuality::Low;
    for (bool probes : {false, true}) {
        if (probes && !probesConfigured) continue;
        contexts.push_back({savedMaterial, savedSurface, savedMrt, savedSpecular, probes});
        if (warmVariants_.surfaceGBuffer) contexts.push_back({false, false, true, false, probes});
        if (warmVariants_.specularGBuffer) contexts.push_back({false, false, true, true, probes});
    }
    if (warmVariants_.materialCapture && forms.receiverPasses) contexts.push_back({true, false, false, false, false});
    if (warmVariants_.surfaceCapture && forms.receiverPasses) contexts.push_back({false, true, false, false, false});
    for (const auto& c : contexts) {
    lumaMaterialCapture_=c.material;lumaSurfaceCapture_=c.surface;surfaceGBufferPass_=c.mrt;specularGBufferPass_=c.specular;warmProbeVariant_=c.probes;
    bool lod = false, palette = false;
    for (const auto& mesh : model.meshes) {
        lod |= !mesh.lods.empty();
        palette |= !mesh.materialBatches.empty();
    }
    for (const auto& material : mats) {
        ModelItem item{}; item.model=&model; item.mat=&material; item.tint={1,1,1,1}; item.joints=model.skins.empty()?-1:0; item.morph=-1;
        for (int skin=0; skin<(model.baked.tex.valid()?2:1); ++skin) {
            item.baked=skin!=0; if(item.baked)item.joints=-1;
            for (int fade=0; fade<(lod&&forms.fades?2:1); ++fade) {
                item.lodThreshold=fade?.5f:1.0f;
                for (bool instanced : {false,true}) for(int phase : {0,1}) {
                    if(instanced && !forms.instanced) continue;
                    item.paletteMaterials=nullptr; item.tint.w=1;
                    warm(item,phase,instanced);
                    // Fading passengers/roofs changes blend state, but should not compile during movement.
                    if(phase==1){
                        if(forms.fades){
                            item.tint.w=.5f;warm(item,phase,instanced);
                            item.flags=kDrawFadeDepth;warm(item,phase,instanced);
                            item.tint.w=1;item.flags=0;
                        }
                        if(forms.outline)warm(item,3,instanced);
                        warm(item,4,instanced);
                    }
                    if(phase==1 && palette){item.paletteMaterials=&mats;warm(item,phase,instanced);}
                }
            }
        }
    }
    }   // contexts
    return warmingFailed_ ? PipelineWarmStatus::Failed :
           warmingPending_ ? PipelineWarmStatus::Pending :
                             PipelineWarmStatus::Ready;
}

bool Renderer3D::warmModelPipelines(
        const Model& model,const std::vector<Material>* materials) {
    return warmModelPipelinesChecked(model,materials)==PipelineWarmStatus::Ready;
}

Renderer3D::GpuWarmStats Renderer3D::gpuWarmStats() const noexcept {
    GpuWarmStats out;
    out.pipelineJobs=pendingModelPipes_.size();
    out.colorVariants=pendingColorWarms_.size();
    out.colorPollAttempts=colorWarmPollAttempts_;
    out.colorVariantsReady=colorWarmReady_;
    out.colorVariantsFailed=colorWarmFailed_;
    for(const auto& [key,shader]:modelShaders_) {
        (void)key;
        if(shader.job)++out.shaderJobs;
    }
    return out;
}

bool Renderer3D::hasPendingModelPipelineJobs() const noexcept {
    if(!pendingModelPipes_.empty() || !pendingColorWarms_.empty())
        return true;
    for(const auto& [key,entry]:modelShaders_) {
        (void)key;
        if(entry.job)return true;
    }
    return false;
}

bool Renderer3D::pollPendingModelPipelineJobs() {
    if(!dev_)return false;
    checkGpuDevice(*dev_);
    // Do not allocate or upload a Model, texture, or material merely to
    // advance GPU compiler jobs that have already been submitted.
    for(auto it=pendingColorWarms_.begin();it!=pendingColorWarms_.end();) {
        ++colorWarmPollAttempts_;
        switch(dev_->warmPipelineColorStatus(*it,gfx::PixelFormat::RGBA16F)) {
        case gfx::Device::PipelineColorWarmStatus::Ready:
            ++colorWarmReady_;
            it=pendingColorWarms_.erase(it);
            break;
        case gfx::Device::PipelineColorWarmStatus::Failed:
            failedColorWarms_.push_back(*it);
            ++colorWarmFailed_;
            modelError_="model HDR pipeline: "+dev_->lastError();
            it=pendingColorWarms_.erase(it);
            break;
        case gfx::Device::PipelineColorWarmStatus::Pending:
            ++it;
            break;
        }
    }
    for(auto& [key,entry]:modelShaders_) {
        (void)key;
        if(!entry.job)continue;
        if(!entry.job(entry.shader))continue;
        entry.job={};
        if(!entry.shader.valid()) {
            entry.failed=true;
            modelError_="model shader: "+dev_->lastError();
        }
    }
    // Reserve room for all completed programs before polling a backend job:
    // if vector allocation fails, the job is still in its original slot.
    modelPipes_.reserve(modelPipes_.size()+pendingModelPipes_.size());
    for(auto it=pendingModelPipes_.begin();it!=pendingModelPipes_.end();) {
        gfx::PipelineHandle pipeline{};
        if(!it->second(pipeline)) {++it;continue;}
        if(!pipeline.valid())
            modelError_="model pipeline: "+dev_->lastError();
        modelPipes_.push_back({it->first,pipeline});
        it=pendingModelPipes_.erase(it);
    }
    return hasPendingModelPipelineJobs();
}

void Renderer3D::recordPersistentModel(const ModelDraw& d) {
    if (!persistentSceneEnabled_ || !d.persistentId || !d.model) return;
    GpuSceneRecord record{};
    std::memcpy(record.world, d.world.m, sizeof(record.world));
    const auto& lo = d.model->boundsMin;
    const auto& hi = d.model->boundsMax;
    const float offset=std::isfinite(d.maxVertexOffsetMetres) ?
        std::clamp(d.maxVertexOffsetMetres,0.0f,10.0f) : 0.0f;
    record.boundsMin[0] = lo.x-offset; record.boundsMin[1] = lo.y-offset; record.boundsMin[2] = lo.z-offset;
    record.boundsMax[0] = hi.x+offset; record.boundsMax[1] = hi.y+offset; record.boundsMax[2] = hi.z+offset;
    record.geometry = d.model->vb.id;
    record.material = d.model->ib.id;
    record.flags = d.flags;
    auto it = persistentIds_.find(d.persistentId);
    if (it == persistentIds_.end()) {
        const auto handle = persistentScene_.insert(record);
        if (handle.valid())
            persistentIds_.emplace(d.persistentId, PersistentEntry{handle, persistentSceneEpoch_});
    } else {
        it->second.seen = persistentSceneEpoch_;
        persistentScene_.update(it->second.handle, record);
    }
}

void Renderer3D::syncPersistentModels() {
    if (!persistentSceneEnabled_ || !dev_) return;
    // Tolerate an entity being absent from an occasional Scene/Game viewport.
    // Stale handles are retired before its GPU slot is synchronized.
    for (auto it = persistentIds_.begin(); it != persistentIds_.end();) {
        if (persistentSceneEpoch_ > it->second.seen + 3) {
            persistentScene_.erase(it->second.handle);
            it = persistentIds_.erase(it);
        } else ++it;
    }
    persistentStats_.live = persistentScene_.liveCount();
    persistentStats_.ranges = persistentStats_.records = 0;
    persistentStats_.bytes = 0;
    persistentStats_.gpuFrustumDispatched = false;
    const uint64_t frame = dev_->frameSerial();
    if (!frame) return;
    if (!persistentUpload_)
        persistentUpload_ = std::make_unique<PersistentGpuSceneUpload>(*dev_);
    const auto changed = persistentUpload_->sync(persistentScene_, frame);
    persistentStats_.ranges = changed.ranges;
    persistentStats_.records = changed.records;
    persistentStats_.bytes = changed.bytes;
    static const bool gpuCull = [] {
        const char* setting = std::getenv("AIVERSE_GPU_SCENE_CULL");
        return setting && std::strcmp(setting, "1") == 0;
    }();
    if (gpuCull && persistentScene_.capacity() <= UINT32_MAX)
        persistentStats_.gpuFrustumDispatched = persistentCull_.dispatch(
            *dev_, persistentUpload_->buffer(frame),
            uint32_t(persistentScene_.capacity()), frame, viewProj_);
}

const Renderer3D::SharedMaterialEntry* Renderer3D::cachedSharedMaterialState(
    const Model& model, const ModelDraw& draw,
    const std::vector<Material>& materials) {
    if (!draw.materialOwnerKey || !draw.materialOwnerRevision ||
        !draw.staticPacketRevision || !draw.persistentId ||
        !(draw.flags & kDrawStatic) || materials.empty())
        return nullptr;
    // Large unique/streamed material sets use exact per-packet validation.
    // Cap owner count and the actual retained signature payload separately.
    constexpr size_t kMaxMaterialEntries = 4096;
    constexpr size_t kMaxMaterialBytes = 8u * 1024u * 1024u;
    constexpr size_t kMaxMaterialsPerOwner = 512;
    if (materials.size() > kMaxMaterialsPerOwner) return nullptr;
    const MaterialOwnerKey key{&model, draw.materialOwnerKey};
    auto it = staticMaterialOwners_.find(key);
    if (it != staticMaterialOwners_.end()) {
        SharedMaterialEntry& state = it->second;
        if (state.ownerRevision == draw.materialOwnerRevision &&
            state.modelMaterialRevision == model.materialRevision &&
            state.geometryRevision == model.geometryRevision &&
            state.count == materials.size()) {
            state.seen = staticMaterialOwnerEpoch_;
            ++sharedMaterialStateStats_.hits;
            return &state;
        }
    }
    ++sharedMaterialStateStats_.misses;
    const size_t newBytes = materials.size() * sizeof(uint64_t);
    const size_t replacedBytes = it == staticMaterialOwners_.end()
        ? 0 : it->second.hashes.size() * sizeof(uint64_t);
    if ((it == staticMaterialOwners_.end() &&
         staticMaterialOwners_.size() >= kMaxMaterialEntries) ||
        newBytes > kMaxMaterialBytes ||
        newBytes > kMaxMaterialBytes - (staticMaterialOwnerBytes_ - replacedBytes))
        return nullptr;
    // Every new owner revision receives a different serial, so packets
    // referencing an earlier signature can never accidentally hot-replay.
    // The cache is effectively bounded far below the 64-bit wrap interval.
    SharedMaterialEntry& state = staticMaterialOwners_[key];
    state.hashes = staticPacketMaterialHashes(model, materials);
    state.minVertexOffsetQuality = std::numeric_limits<int>::max();
    for (const Material& material : materials)
        if (material.shaderGraph &&
            material.shaderGraph->outputs.count("vertexOffset"))
            state.minVertexOffsetQuality = std::min(
                state.minVertexOffsetQuality, int(material.shaderGraph->minQuality));
    state.ownerRevision = draw.materialOwnerRevision;
    state.modelMaterialRevision = model.materialRevision;
    state.geometryRevision = model.geometryRevision;
    state.count = materials.size();
    state.seen = staticMaterialOwnerEpoch_;
    // A wrap can only occur after 2^64 signature changes; treat it as
    // a global packet invalidation rather than reusing an old serial.
    if (++staticMaterialOwnerSerial_ == 0) {
        staticRenderPackets_.clear();
        staticRenderPacketBytes_ = 0;
        staticMaterialOwnerSerial_ = 1;
    }
    state.serial = staticMaterialOwnerSerial_;
    staticMaterialOwnerBytes_ = staticMaterialOwnerBytes_ - replacedBytes + newBytes;
    return &state;
}

Renderer3D::CpuMdiPageEntry* Renderer3D::cpuMdiPageEntry(const Model& model) {
    const auto page = model.geometryPoolPage;
    if (!page || !model.vb.valid() || !model.ib.valid()) return nullptr;
    const CpuMdiPageKey key{
        page.get(), model.vb.id, model.ib.id, cpuMdiAdaptiveScope_};
    auto it = cpuMdiPages_.find(key);
    if (it != cpuMdiPages_.end()) {
        // An allocator can recycle the raw pointer and even GPU handle IDs.
        // A weak reference to the actual shared arena detects that case.
        const auto retained = it->second.lifetime.lock();
        if (retained == page) {
            ++cpuMdiPageStats_.reused;
            it->second.seen = cpuMdiPageEpoch_;
            return &it->second;
        }
        cpuMdiPages_.erase(it);
        ++cpuMdiPageStats_.evicted;
    }
    constexpr size_t kMaxTrackedPages = 256;
    if (cpuMdiPages_.size() >= kMaxTrackedPages) {
        // No tracked feedback means "allow original CPU MDI", not an unsafe
        // inferred decision or a new unbounded allocation.
        ++cpuMdiPageStats_.untracked;
        return nullptr;
    }
    CpuMdiPageEntry entry{};
    entry.lifetime = page;
    entry.seen = cpuMdiPageEpoch_;
    ++cpuMdiPageStats_.created;
    return &cpuMdiPages_.emplace(key, std::move(entry)).first->second;
}

ModelStaticEligibility Renderer3D::cachedStaticModelEligibility(const Model& source) {
    // Model* is a lookup key, not proof of identity or unchanged content.
    // Revision, GPU allocation, public cardinalities and geometry attachment
    // are checked on every hit; asset owners must invalidate before destruction.
    auto it = staticModelEligibility_.find(&source);
    if (it != staticModelEligibility_.end()) {
        const auto& entry = it->second;
        if (entry.geometryRevision == source.geometryRevision &&
            entry.vb == source.vb.id && entry.ib == source.ib.id &&
            entry.nodes == source.nodes.size() &&
            entry.meshes == source.meshes.size() &&
            entry.bindNodes == source.bindWorld.size() &&
            entry.skins == source.skins.size() &&
            entry.materials == source.materials.size() &&
            entry.geometry == source.geometry.get()) {
            it->second.seen = staticEligibilityEpoch_;
            ++staticEligibilityStats_.hits;
            return entry.eligibility;
        }
    }
    ++staticEligibilityStats_.misses;
    const ModelStaticEligibility result = classifyModelStaticEligibility(source);
    // Retain the hottest assets without unbounded growth from procedural or
    // streamed one-shot models. At capacity, unmatched models are evaluated
    // directly until the next epoch sweep or an explicit asset invalidation.
    constexpr size_t kMaximumModelEntries = 8192;
    if (it != staticModelEligibility_.end() ||
        staticModelEligibility_.size() < kMaximumModelEntries) {
        StaticEligibilityEntry entry{};
        entry.eligibility = result;
        entry.geometryRevision = source.geometryRevision;
        entry.seen = staticEligibilityEpoch_;
        entry.vb = source.vb.id;
        entry.ib = source.ib.id;
        entry.nodes = source.nodes.size();
        entry.meshes = source.meshes.size();
        entry.bindNodes = source.bindWorld.size();
        entry.skins = source.skins.size();
        entry.materials = source.materials.size();
        entry.geometry = source.geometry.get();
        staticModelEligibility_[&source] = entry;
    }
    return result;
}

// Rigged draws (windRigGraph materials): fill scene wind and the editor
// debug material override, then resubmit once. Returns true if resubmitted.
bool Renderer3D::applyWindRig(const ModelDraw& d,bool captureVsm) {
    const bool debug = windDebugView_ == wind::WindDebugView::Parts ||
                       windDebugView_ == wind::WindDebugView::Depth ||
                       windDebugView_ == wind::WindDebugView::Weight;
    const bool needWind = !d.useVertexParameters && sceneWind_.enabled();
    if (!debug && !needWind) return false;
    const auto& source = d.materials && d.materials->size() >= d.model->materials.size()
        ? *d.materials : d.model->materials;
    const auto& rigGraph = wind::windRigGraph();
    bool rigged = false;
    for (const auto& mat : source) if (mat.shaderGraph == rigGraph) { rigged = true; break; }
    if (!rigged) return false;
    ModelDraw copy = d;
    if (needWind) {
        const auto params = wind::windRigParamsForDraw(sceneWind_, d.world);
        copy.useVertexParameters = true;
        copy.vertexParameters = wind::windRigVertexParameters(params);
        copy.maxVertexOffsetMetres = std::max(copy.maxVertexOffsetMetres,
                                              std::min(10.f, wind::windRigMaxOffsetMetres(params)));
    }
    if (debug) {
        const void* key = d.materials ? static_cast<const void*>(d.materials) : static_cast<const void*>(d.model);
        auto& cached = windDebugMaterials_[key];
        if (cached.model != d.model || cached.revision != d.model->materialRevision || cached.count != source.size() ||
            cached.materials.size() != source.size()) {
            cached.materials = source;
            const auto program = wind::windRigDebugGraph(windDebugView_);
            for (auto& mat : cached.materials) if (mat.shaderGraph == rigGraph) mat.shaderGraph = program;
            cached.model = d.model;
            cached.revision = d.model->materialRevision;
            cached.count = source.size();
        }
        copy.materials = &cached.materials;
        copy.materialOwnerKey = 0; copy.materialOwnerRevision = 0;
        copy.staticPacketRevision = 0;
    }
    if (!copy.useVertexParameters) copy.useVertexParameters = d.useVertexParameters;
    // Guard: the copy carries vertex parameters and/or debug materials, so the
    // recursive call returns false here.
    if (!debug) { drawModelImpl(copy,captureVsm); return true; }
    const auto saved = windDebugView_;
    windDebugView_ = wind::WindDebugView::Off;
    drawModelImpl(copy,captureVsm);
    windDebugView_ = saved;
    return true;
}

bool Renderer3D::sunCasterVisible(const mat4& world, float3 mn, float3 mx) const {
    return modelBoxVisible(lightViewProj_ * world, mn, mx) ||
           (farRenderThisFrame_ && modelBoxVisible(farLightViewProj_ * world, mn, mx));
}

// Same certificate for page raster and primary colour receiver. Never
// infer stream content identity from a recycled buffer handle.
static bool sunVsmCertifiedPredeformed(const gfx::Device& dev,const ModelDraw& d){
    if(!d.model||!d.sunVsmSourceGeneration||!d.sunVsmVertexStreamRevision||
       !sunVsmVertexStreamFrameCurrent(dev,d)||
       !std::isfinite(d.sunVsmVertexStreamLocalOffset)||d.sunVsmVertexStreamLocalOffset<0||
       d.sunVsmVertexStreamLocalOffset>kSunVsmFiniteWorldLimit||
       (d.flags&kDrawStatic)||d.sunVsmStaticCaster||d.staticCache||
       d.baked||d.useVertexParameters||d.maxVertexOffsetMetres!=0||
       !modelVertexOverrideGpuReady(dev,*d.model,d.vertexOverride,d.vertexOverrideCount))return false;
    gfx::BufferInfo vb{};
    return dev.bufferInfo(d.vertexOverride,vb)&&
        uint64_t(d.vertexOverrideCount)*sizeof(ModelVertex)<=vb.logicalBytes;
}
static bool sunVsmCertifiedShaderAnimation(const ModelDraw& d,bool windRig=false,bool combinedStream=false){
    const auto* model=d.model;
    return model&&d.sunVsmSourceGeneration&&d.sunVsmAnimationRevision&&
        SunVsmWorldBounds{d.sunVsmAnimationBoundsMin,d.sunVsmAnimationBoundsMax}.valid()&&
        ((!d.vertexOverride.valid()&&!d.vertexOverrideCount)||
         (combinedStream&&!windRig&&!d.baked&&d.nodeWorld))&&
        !(d.flags&kDrawStatic)&&!d.sunVsmStaticCaster&&!d.staticCache&&
        (windRig?(d.useVertexParameters&&!d.baked&&
            std::isfinite(d.vertexParameters.x)&&std::isfinite(d.vertexParameters.y)&&
            std::isfinite(d.vertexParameters.z)&&std::isfinite(d.vertexParameters.w)&&
            d.vertexParameters.w>=0&&d.vertexParameters.w<=1&&
            std::isfinite(d.maxVertexOffsetMetres)&&d.maxVertexOffsetMetres>=0):
            (!d.useVertexParameters&&d.maxVertexOffsetMetres==0))&&
        ((!d.hostSelectedRigidLod&&d.lodLevel<=0)||
         (windRig&&hostRigidLodDrawAdmitted(d)))&&
        !model->geometryPoolPage&&!model->gpuBaseVertex&&!model->gpuFirstIndex&&
        !model->geometry&&!model->bspVisibility&&!model->hasPortableImageAlias()&&
        !d.gpuIndexed.valid()&&d.gpuIndexedPrimitives.empty()&&d.gpuShadowPrimitives.empty()&&
        !d.geometry.clusters&&!d.geometry.shadowClusters&&
        (!d.nodeWorld||d.nodeWorld->size()==model->nodes.size())&&
        (!d.pose||d.pose->size()==model->nodes.size());
}
// The finite impostor owner has checked the exact retained alpha upload.
// Keep this route narrow and distinct from arbitrary vertex graphs.
static bool sunVsmCertifiedImpostor(const ModelDraw& d){
    return d.sunVsmImpostorCaster&&sunVsmCertifiedShaderAnimation(d,true)&&
        !d.hostSelectedRigidLod&&d.lodLevel<=0&&!d.nodeWorld&&!d.pose&&!d.nodeMask&&
        !d.nodeMaterial&&d.variant<0&&d.model->nodes.size()==1&&
        d.model->bindWorld.size()==1&&d.model->meshes.size()==1&&
        d.model->nodes[0].mesh==0&&d.model->nodes[0].skin<0&&
        d.model->skins.empty()&&d.model->meshes[0].lods.empty()&&
        d.model->meshes[0].primitives.size()==2&&canonicalCanopyParamsValid(d.vertexParameters);
}
void Renderer3D::captureSunVsmModel(const ModelDraw& d,const strata::PortableSource* portable) {
#if !defined(AIVERSE_STRATA_STAGING_ENABLED)
    (void)portable;
#endif
    if(!sunVsmCasterCollecting_||!sunVsmCasterPages_)return;
    auto& roster=sunVsmCasterPages_->roster();
    if(roster.stats().refusal!=SunVsmCasterRefusal::None||
       !(d.layers&visibilityMask_)||(d.flags&(kDrawNoCastShadow|kDrawTransparent)))return;
    if(!std::isfinite(d.tint.w)||!std::isfinite(d.dissolve)){
        roster.refuse(SunVsmCasterRefusal::UnsupportedMaterial);return;
    }
    if((d.tint.w<.99f&&!(d.flags&kDrawKeepShadow))||d.dissolve>0)return;
    const auto* m=d.model;
    const bool predeformed=d.vertexOverride.valid()||d.vertexOverrideCount;
    const bool certifiedStream=predeformed&&sunVsmCertifiedPredeformed(*dev_,d);
    const bool certifiedAnimation=sunVsmCertifiedShaderAnimation(d,false,certifiedStream);
    const bool certifiedWind=sunVsmCertifiedShaderAnimation(d,true)&&
        windDebugView_==wind::WindDebugView::Off;
    const bool impostor=certifiedWind&&sunVsmCertifiedImpostor(d)&&!portable;
    const bool windHostLod=certifiedWind&&d.hostSelectedRigidLod&&!portable;
    if(d.sunVsmImpostorCaster&&!impostor){roster.refuse(SunVsmCasterRefusal::UnsupportedGeometry);return;}
    float4 bakedRows{};
    if(d.baked&&(!certifiedAnimation||!m||!sunVsmBakedRows(*m,*d.baked,bakedRows))){
        roster.refuse(SunVsmCasterRefusal::UnsupportedGeometry);return;
    }
    if(predeformed&&(!certifiedStream||(d.sunVsmAnimationRevision&&!certifiedAnimation))){
        roster.refuse(SunVsmCasterRefusal::UnsupportedGeometry);return;
    }
    if(!m||!m->vb.valid()||!m->ib.valid()||!m->geometryRevision||!m->materialRevision||
       m->geometry||m->bspVisibility||m->hasPortableImageAlias()||
       ((d.useVertexParameters||d.maxVertexOffsetMetres!=0)&&!certifiedWind)||
       d.gpuIndexed.valid()||!d.gpuIndexedPrimitives.empty()||!d.gpuShadowPrimitives.empty()||
       d.geometry.clusters||d.geometry.shadowClusters||
       ((d.hostSelectedRigidLod||d.lodLevel>0)&&!windHostLod)||
       (d.nodeMask&&(d.nodeMask->size()!=m->nodes.size()||d.persistentId||
                     d.staticCache||(d.flags&kDrawStatic)))||
       (d.variant<0&&!m->materialTechniques.bySource.empty())){
        roster.refuse(SunVsmCasterRefusal::UnsupportedGeometry);return;
    }
    // Original uploaded nodes and primitives, or the exact certified
    // host-selected WindRig mesh. Never camera-selected ModelItems,
    // shadow proxy batches, or a separately registered RT model.
    const auto& pose=d.nodeWorld?*d.nodeWorld:m->bindWorld;
    if(pose.size()!=m->nodes.size()||m->nodes.empty()||m->materials.empty()||
       m->order.size()!=m->nodes.size()||
       m->gpuBaseVertex>uint32_t(std::numeric_limits<int32_t>::max())){
        roster.refuse(SunVsmCasterRefusal::Incomplete);return;
    }
    gfx::BufferInfo vb{},ib{};
    if(!dev_->bufferInfo(predeformed?d.vertexOverride:m->vb,vb)||!dev_->bufferInfo(m->ib,ib)||
       (predeformed&&uint64_t(d.vertexOverrideCount)*sizeof(ModelVertex)>vb.logicalBytes)){
        roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
    }
    const auto& mats=d.materials&&d.materials->size()>=m->materials.size()?*d.materials:m->materials;
    // Match ordinary rigid node/material routing including live overrides,
    // variants and masks. Masked depth additionally snapshots the resolved
    // phase-0 material bindings and explicit coverage generation.
    for(int nodeIndex:m->order){
        if(nodeIndex<0||size_t(nodeIndex)>=m->nodes.size()){
            roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
        }
        const size_t n=size_t(nodeIndex);
        if(d.nodeMask&&!(*d.nodeMask)[n])continue;
        const auto& node=m->nodes[n];
        if(node.mesh<0)continue;
        if(size_t(node.mesh)>=m->meshes.size()){
            roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
        }
        const int meshIndex=windHostLod?hostRigidLodMesh(*m,node,d.lodLevel):node.mesh;
        if(meshIndex<0||size_t(meshIndex)>=m->meshes.size()){
            roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
        }
        const auto& mesh=m->meshes[size_t(meshIndex)];
        const mat4 world=d.world*pose[n];
        for(size_t i=0;i<mesh.primitives.size();++i){
            const auto& prim=mesh.primitives[i];
            if(!prim.indexCount||(d.primitiveMaterialFilter>=0&&prim.material!=d.primitiveMaterialFilter))continue;
            if(d.materialMask&&(prim.material<0||size_t(prim.material)>=d.materialMask->size()||
                               !(*d.materialMask)[size_t(prim.material)]))continue;
            int material=prim.material;
            if(d.variant>=0&&size_t(d.variant)<prim.variantMaterial.size()&&
               prim.variantMaterial[size_t(d.variant)]>=0)
                material=prim.variantMaterial[size_t(d.variant)];
            if(d.nodeMaterial&&n<d.nodeMaterial->size()&&(*d.nodeMaterial)[n]>=0&& &mats==d.materials)
                material=(*d.nodeMaterial)[n];
            if(material<0||size_t(material)>=mats.size()){
                roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
            }
            const auto& mat=mats[size_t(material)];
            if(!mat.castShadow||mat.transparent||alphaBlended(mat.alpha))continue;
            const bool masked=mat.alpha==AlphaMode::Mask;
            const bool packedWind=mat.shaderGraph==wind::windRigGraph();
            const bool spatialCanopy=impostor&&mat.shaderGraph==terraweave::horizonSpatialWindGraph();
            const bool exactCanopy=impostor&&mat.shaderGraph==terraweave::horizonExactFieldWindGraph();
            const bool canopyCaster=impostor&&(mat.shaderGraph==terraweave::canopyWindGraph()||spatialCanopy||exactCanopy);
            const bool windCaster=packedWind||canopyCaster;
            // Horizon is a caster-only unlit canonical canopy. Do not
            // broaden PBR colour receiver admission or arbitrary graphs.
            const bool unlitCanopy=canopyCaster&&mat.shading==ShadingModel::Unlit&&
                !mat.receiveShadow&&mat.alpha==AlphaMode::Mask&&!mat.transparent&&
                !mat.vertexColors&&!mat.coverageFringe&&mat.team!=TeamMode::BaseAlpha&&
                mat.team!=TeamMode::VertexAlpha&&mat.baseTex>=0&&
                mat.baseColor.w==1.f&&mat.alphaCutoff==.5f&&
                size_t(mat.baseTex)<m->images.size()&&
                m->images[size_t(mat.baseTex)].uploadedAlphaVisibility&&
                m->images[size_t(mat.baseTex)].uploadedAlphaVisibility->texture==m->images[size_t(mat.baseTex)].tex;
            if((mat.alpha!=AlphaMode::Opaque&&(!masked||!sunVsmAlphaEpoch_))||
               (impostor&&(!masked||(!sunVsmEquivalentCutout(mat)&&!unlitCanopy)||packedWind))||
               (mat.shaderGraph&&!windCaster)||(windHostLod&&!packedWind)||
               (mat.macroParticleMix.material>=0&&mat.macroParticleMix.fraction>0)){
                roster.refuse(SunVsmCasterRefusal::UnsupportedMaterial);return;
            }
            const bool skin=node.skin>=0&&!prim.jointPalette.empty();
            const bool bakedSkin=skin&&d.baked&&node.skin==m->baked.skin;
            const bool shaderAnimation=skin||(!predeformed&&(prim.morphTargets>0||windCaster));
            if((node.skin>=0&&!skin)||(!prim.jointPalette.empty()&&!skin)||
               (predeformed&&(windCaster||(skin&&!certifiedAnimation)))||
               (!predeformed&&mesh.deformable&&!shaderAnimation)||
               (windCaster&&(!certifiedWind||skin||prim.morphTargets||mat.vertexColors||
                    (mat.shading!=ShadingModel::Pbr&&!unlitCanopy)||(packedWind&&dev_->maxFragmentTextureSlots()<15)))||
               (shaderAnimation&&((windCaster?!certifiedWind:!certifiedAnimation)||portable))||
               ((predeformed||shaderAnimation)&&masked&&!sunVsmEquivalentCutout(mat)&&!unlitCanopy)){

                roster.refuse(SunVsmCasterRefusal::UnsupportedGeometry);return;
            }
            const uint64_t first=uint64_t(m->gpuFirstIndex)+prim.firstIndex;
            const uint64_t end=first+prim.indexCount;
            const uint64_t vertexEnd=uint64_t(m->gpuBaseVertex)+prim.firstVertex+prim.vertexCount;
            if(first>std::numeric_limits<uint32_t>::max()||end>std::numeric_limits<uint32_t>::max()||
               end*sizeof(uint32_t)>ib.logicalBytes||!prim.vertexCount||
               vertexEnd*sizeof(ModelVertex)>vb.logicalBytes){
                roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
            }
            SunVsmCasterDraw record;
            record.vertex=predeformed?d.vertexOverride:m->vb;record.index=m->ib;record.firstIndex=uint32_t(first);
            record.indexCount=prim.indexCount;record.baseVertex=m->gpuBaseVertex;
            record.geometryRevision=m->geometryRevision;record.materialRevision=m->materialRevision;
            record.sourceGeneration=d.sunVsmSourceGeneration;
            if(predeformed){
                record.vertexStreamRevision=d.sunVsmVertexStreamRevision;
                record.vertexStreamCount=d.vertexOverrideCount;
            }
            record.instance=d.persistentId;record.node=uint32_t(n);record.primitive=uint32_t(i);
            record.layout=SunVsmCasterLayout::Model;record.doubleSided=mat.doubleSided;
            record.staticCaster=d.sunVsmStaticCaster||(d.flags&kDrawStatic)!=0;
            if(shaderAnimation){
                if(!roster.animationCapacityAvailable()){
                    roster.refuse(SunVsmCasterRefusal::Capacity);return;
                }
                std::shared_ptr<SunVsmAnimationPacket> packet;
                try{packet=std::make_shared<SunVsmAnimationPacket>();}catch(...){
                    roster.refuse(SunVsmCasterRefusal::Capacity);return;
                }
                if(canopyCaster){
                    packet->canopyWind=true;
                    packet->canopyVariant=exactCanopy?2:(spatialCanopy?1:0);
                    packet->windParameters={d.vertexParameters.x,d.vertexParameters.y,
                        d.vertexParameters.z,d.vertexParameters.w};
                }else if(packedWind){
                    packet->windRig=true;
                    packet->windParameters={d.vertexParameters.x,d.vertexParameters.y,
                        d.vertexParameters.z,d.vertexParameters.w};
                    for(size_t slot=0;slot<2;++slot){
                        const auto texture=resolvedGraphSourceTexture(*m,mat,slot);
                        gfx::TextureInfo info{};
                        if(!texture.valid()||!dev_->textureInfo(texture,info)||
                           info.format!=gfx::PixelFormat::RGBA8||info.sampleCount!=1||
                           info.width!=wind::kTextureWidth||info.height<1){
                            roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
                        }
                        packet->windTextures[slot]=texture;packet->windHeights[slot]=info.height;
                    }
                }else if(bakedSkin){
                    gfx::TextureInfo info{};
                    if(!dev_->textureInfo(m->baked.tex,info)||info.format!=gfx::PixelFormat::RGBA32F||
                       info.sampleCount!=1||info.width!=m->baked.joints*3||info.height!=m->baked.rows||
                       prim.jointPalette.size()>size_t(kMaxPaletteJoints)){
                        roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
                    }
                    packet->baked=true;packet->bakedTexture=m->baked.tex;
                    packet->bakedJoints=uint32_t(m->baked.joints);packet->bakedRows=uint32_t(m->baked.rows);
                    packet->bakedPaletteCount=uint32_t(prim.jointPalette.size());
                    packet->bakedSample={bakedRows.x,bakedRows.y,bakedRows.z,0};
                    for(size_t j=0;j<prim.jointPalette.size();++j)
                        packet->bakedPalette[j]=float(prim.jointPalette[j]);
                }else if(skin){
                    if(size_t(node.skin)>=m->skins.size()||prim.jointPalette.size()>size_t(kMaxPaletteJoints)){
                        roster.refuse(SunVsmCasterRefusal::UnsupportedGeometry);return;
                    }
                    const auto& skeleton=m->skins[size_t(node.skin)];
                    for(auto joint:prim.jointPalette){
                        if(joint>=skeleton.joints.size()||joint>=skeleton.inverseBind.size()||
                           skeleton.joints[joint]<0||size_t(skeleton.joints[joint])>=pose.size()){
                            roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
                        }
                    }
                    // Identical palette owner and row packing to ordinary
                    // ModelDraw. No second animation evaluation or CPU skin.
                    std::vector<mat4> palette;
                    paletteMatrices(*m,skeleton,prim,pose,palette);
                    if(palette.size()!=prim.jointPalette.size()){
                        roster.refuse(SunVsmCasterRefusal::Incomplete);return;
                    }
                    packet->skin=true;
                    for(size_t j=0;j<palette.size();++j)
                        for(int r=0;r<3;++r)for(int col=0;col<4;++col)
                            packet->joints[j*12+size_t(r)*4+size_t(col)]=palette[j].at(r,col);
                }
                if(!predeformed&&prim.morphTargets>0){
                    gfx::TextureInfo info{};
                    const uint64_t last=uint64_t(prim.morphTexel)+uint64_t(prim.vertexCount)*uint64_t(prim.morphTargets)*2;
                    if(prim.morphTargets>kMaxMorphTargets||!m->morphTex.valid()||
                       !dev_->textureInfo(m->morphTex,info)||info.format!=gfx::PixelFormat::RGBA32F||
                       info.sampleCount!=1||info.width!=m->morphTexWidth||info.width<=0||info.height<=0||
                       last>uint64_t(info.width)*uint64_t(info.height)||last>16777216u||
                       uint64_t(prim.firstVertex)+prim.vertexCount>16777216u){
                        roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
                    }
                    const float* weights=d.pose?(*d.pose)[n].w:node.weights;
                    size_t active=0;
                    for(int channel=0;channel<prim.morphTargets;++channel){
                        const float w=weights[channel];
                        if(!std::isfinite(w)){roster.refuse(SunVsmCasterRefusal::InvalidRange);return;}
                        if(w==0.f)continue;
                        packet->weights[active]=w;packet->weights[kMaxMorphTargets+active]=float(channel);++active;
                    }
                    if(active){
                        packet->morph=true;packet->morphTexture=m->morphTex;
                        packet->weights[128]=float(prim.morphTexel);
                        packet->weights[129]=float(prim.firstVertex);
                        packet->weights[130]=float(prim.vertexCount);
                        packet->weights[131]=float(prim.morphTargets);
                        packet->weights[132]=float(m->morphTexWidth);
                        packet->weights[133]=float(active);
                    }
                }
                if(!packet->valid()){roster.refuse(SunVsmCasterRefusal::InvalidRange);return;}
                ModelItem item{};
                item.model=m;item.prim=&prim;item.mat=&mat;
                item.nodeIndex=uint32_t(n);item.meshIndex=uint32_t(meshIndex);
                if(predeformed){item.vertexOverride=d.vertexOverride;item.vertexOverrideCount=d.vertexOverrideCount;}
                item.joints=packet->skin?0:-1;item.morph=packet->morph?0:-1;item.baked=packet->baked;
                item.world=skin?d.world:world;item.tint=d.tint;
                const auto savedError=modelError_;
                record.animationPipeline=modelPipeline(item,0,false);
                // Optional direct instanced phase-0 permutation. The
                // single PSO remains the mandatory correctness route.
                if(record.animationPipeline.valid()&&modelInstancingEnabled_&&instanceLimit_>1&&
                   instanceLimit_<=SunVsmPageAnimationBatch::capacity&&!packet->skin&&!packet->morph&&
                   (packet->baked||packet->windRig))
                    record.animationInstancedPipeline=modelPipeline(item,0,true);
                modelError_=savedError;
                if(!record.animationPipeline.valid()){roster.refuse(SunVsmCasterRefusal::Pipeline);return;}
                record.animationRevision=d.sunVsmAnimationRevision;record.animation=std::move(packet);
            }
            if(masked){
                // Reuse ordinary phase-0 shader permutation and U2 pack.
                // No retained Model/Material pointer in either roster snapshot.
                const auto base=resolvedMaterialTexture(*m,mat,&Material::baseTex);
                const auto coverage=resolvedMaterialAlphaCoverage(*m,mat);
                const auto sampling=modelSamplingPlan(dev_->maxFragmentTextureSlots(),packedWind?2:0,windCaster,false,
                    false,false,coverage.valid(),false);
                if((windCaster&&!sampling.graph)||
                   modelUsedTextureSlots(sampling,packedWind?2:0,true,false,false)>dev_->maxFragmentTextureSlots()){
                    roster.refuse(SunVsmCasterRefusal::UnsupportedMaterial);return;
                }
                record.alphaEpoch=sunVsmAlphaEpoch_;
                record.alphaBase=base.valid()?base:white_;
                if(sampling.alphaR8)record.alphaCoverage=coverage;
                gfx::TextureInfo info{};
                // Do not certify a temporarily missing authored texture as
                // opaque white. R8 coverage must also be resident if selected.
                if((mat.baseTex>=0&&!base.valid()&&!record.alphaCoverage.valid())||
                   !dev_->textureInfo(record.alphaBase,info)||info.sampleCount!=1||info.format==gfx::PixelFormat::Depth||
                   (record.alphaCoverage.valid()&&(!dev_->textureInfo(record.alphaCoverage,info)||
                     info.sampleCount!=1||info.format!=gfx::PixelFormat::R8))||
                   !std::isfinite(mat.alphaCutoff)||mat.alphaCutoff<0||mat.alphaCutoff>1||
                   !std::isfinite(mat.baseColor.w)||mat.baseColor.w<0||mat.baseColor.w>1){
                    roster.refuse(SunVsmCasterRefusal::UnsupportedMaterial);return;
                }
                ModelItem item{};
                item.model=m;item.prim=&prim;item.mat=&mat;item.rigid=true;
                item.nodeIndex=uint32_t(n);item.meshIndex=uint32_t(meshIndex);
                item.joints=item.morph=-1;item.world=world;item.tint=d.tint;
                const auto savedError=modelError_;
                // The animation permutation already contains ALPHAMASK
                // and optional R8 coverage; never substitute a rigid PSO.
                record.alphaPipeline=record.animation?record.animationPipeline:modelPipeline(item,0,false);
                modelError_=savedError;
                if(!record.alphaPipeline.valid()){
                    roster.refuse(SunVsmCasterRefusal::Pipeline);return;
                }
                const auto mu=packModelMaterialU2(mat,resolvedLinearEmissive(*m,mat),
                    resolvedLinearBaseColor(*m,mat),resolvedBc5Normal(*m,mat));
                static_assert(sizeof(mu)==sizeof(record.alphaU2));
                std::memcpy(record.alphaU2.data(),&mu,sizeof mu);
            }
            const float offset=predeformed?d.sunVsmVertexStreamLocalOffset:0.f;
            const float3 margin{offset,offset,offset};
            if(!sunVsmSetCasterTransform(record,skin?d.world:world,
                    shaderAnimation?d.sunVsmAnimationBoundsMin:prim.boundsMin-margin,
                    shaderAnimation?d.sunVsmAnimationBoundsMax:prim.boundsMax+margin)){
                roster.refuse(SunVsmCasterRefusal::Bounds);return;
            }
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
            // Exact equivalent depth geometry only. Original record remains
            // the invalidation identity and fallback for every page.
            if(portable&&!masked&&!predeformed&&!shaderAnimation)record.strataLeaves=portable->sunVsmLeafBinding(
                *m,uint32_t(node.mesh),uint32_t(i));
#endif
            if(!roster.add(std::move(record)))return;
        }
    }
}

void Renderer3D::drawModel(const ModelDraw& d) {
    drawModelImpl(d,true);
}
bool Renderer3D::submitCheckedSunVsmResidentPacket(const strata::ResidentViewPacket& packet,
        const Model& original,const mat4& world,uint32_t layers){
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    if(!dev_||!sunVsmCheckedBorrowing()||!sunVsmCasterCollecting_||!sunVsmCasterPages_||
       !geometryMainView_||auxiliaryModelPass_||probeBakePass_||modelSubmissionMainEncoded_||
       sunVsmAudienceChanged_||sunVsmAudience_.layers!=visibilityMask_||
       !(layers&visibilityMask_)||modelLodEnabled_||modelMultiDrawEnabled_||
       gpuAuthoredDrawEnabled_||modelInstancingEnabled_||capture_||modelPacketTap_||
       rayTracingSceneEnabled()||automaticAoCaptureActive()||
       !packet.matchesExactReceiver(*dev_,original,sunVsmAudience_.view,world,
           viewProj_,sceneW_,sceneH_,clipDepthZeroToOne()))return false;
    ModelDraw source;source.model=&original;source.world=world;source.layers=layers;
    source.sunVsmStaticCaster=true;
    captureSunVsmModel(source);
    // The full-resolution original is the only caster identity. The alias
    // contains the exact same oriented triangles, so even if cohort or
    // shader admission fails it remains a valid conventional indexed draw.
    ModelDraw colour;colour.model=&packet.model();colour.world=world;
    colour.layers=layers;colour.flags=kDrawStatic;
    const auto first=modelItems_.size();
    drawModelImpl(colour,false);
    for(size_t i=first;i<modelItems_.size();++i)
        if(modelItems_[i].model==colour.model)modelItems_[i].sunVsmResidentPacket=&packet;
    return true;
#else
    (void)packet;(void)original;(void)world;(void)layers;return false;
#endif
}
bool Renderer3D::submitDiagnosticSunVsmCoarseResidentPacket(
        const strata::ResidentViewPacket& packet,const Model& original,
        const mat4& world,uint32_t layers,SunVsmCoarseReceiverMode mode){
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    // Keep this separate from exact admission. Refuse before any draw or
    // roster mutation if the explicit checked native experiment is unsafe.
    if((mode!=SunVsmCoarseReceiverMode::Conventional&&
        mode!=SunVsmCoarseReceiverMode::DiagnosticDirectional)||
       !dev_||!sunVsmCheckedBorrowing()||!sunVsmCasterCollecting_||!sunVsmCasterPages_||
       !geometryMainView_||auxiliaryModelPass_||probeBakePass_||modelSubmissionMainEncoded_||
       sunVsmAudienceChanged_||sunVsmAudience_.layers!=visibilityMask_||
       !(layers&visibilityMask_)||modelLodEnabled_||modelMultiDrawEnabled_||
       gpuAuthoredDrawEnabled_||modelInstancingEnabled_||capture_||modelPacketTap_||
       rayTracingSceneEnabled()||automaticAoCaptureActive()||
       macroSurfaceRayEnabled_||macroAutoDetail_||macroOpaqueTilePass_||
       original.geometry||original.bspVisibility||!original.materialTechniques.bySource.empty()||
       !packet.matchesCoarseReceiver(*dev_,original,sunVsmAudience_.view,world,
           viewProj_,sceneW_,sceneH_,clipDepthZeroToOne()))return false;
    // Keep the first native split limited to plain, opaque rigid materials.
    // Do not admit graph, relief, particle-mix or surface-ray variants.
    for(const auto& mat:original.materials)
        if(mat.transparent||mat.alpha!=AlphaMode::Opaque||mat.shaderGraph||
           macro::analyticSurfaceEnabled(mat.macro)||macro::heightReliefProfileEnabled(mat.macro)||
           mat.macroSurfaceRay||mat.macroParticleMix.material>=0)return false;

    ModelDraw source;source.model=&original;source.world=world;source.layers=layers;
    source.flags=kDrawStatic;source.sunVsmStaticCaster=true;
    const auto first=modelItems_.size();
    // Exactly one original capture, before ordinary shadow or camera culls.
    drawModelImpl(source,true);
    for(size_t i=first;i<modelItems_.size();++i){
        auto& item=modelItems_[i];
        item.sunVsmResidentRasterRole=SunVsmResidentRasterRole::OriginalShadowAndAuxiliary;
        // Suppress primary-view provenance, motion, AO and other readers
        // of the ordinary camera visibility bit. Auxiliary selection uses
        // its own frustum and the explicit role, never this bit alone.
        item.inView=false;
    }

    ModelDraw colour;colour.model=&packet.model();colour.world=world;
    colour.layers=layers;colour.flags=kDrawStatic|kDrawNoCastShadow;
    const auto receiverFirst=modelItems_.size();
    drawModelImpl(colour,false); // never add a simplified caster to the roster
    for(size_t i=receiverFirst;i<modelItems_.size();++i){
        auto& item=modelItems_[i];
        item.sunVsmResidentRasterRole=SunVsmResidentRasterRole::CameraReceiver;
        item.inShadow=false;item.castShadow=false;
        // The exact receipt is never assigned to a coarse draw.
        if(mode==SunVsmCoarseReceiverMode::DiagnosticDirectional&&item.model==colour.model)
            item.sunVsmCoarseResidentPacket=&packet;
    }
    return true;
#else
    (void)packet;(void)original;(void)world;(void)layers;(void)mode;return false;
#endif
}
void Renderer3D::drawModelImpl(const ModelDraw& d,bool captureVsm) {
    // Resolve the exact owner wind parameters BEFORE capturing the source.
    // Recursive resubmission preserves the caller's capture policy; never
    // capture the unprepared source or a portable cut a second time.
    if(d.model&&d.model->vb.valid()&&!d.model->nodes.empty()&&
       (d.layers&visibilityMask_)&&applyWindRig(d,captureVsm))return;
    // Capture before LOD/camera/shadow culling or packet-cache reuse.
    if(captureVsm&&sunVsmCasterCollecting_)captureSunVsmModel(d);
    ProfileTimer timer(profiling_?&profile_.submitMs:nullptr);
    const Model* m = d.model;
    if (!m || !m->vb.valid() || m->nodes.empty()) return;
    if(d.nodeMask&&(d.nodeMask->size()!=m->nodes.size()||d.persistentId||d.staticCache||(d.flags&kDrawStatic)))return;
    if ((d.layers & visibilityMask_) == 0) return;
    if(modelPacketTap_){
        if(!captureVsm&&sunVsmCasterCollecting_){
            auto packet=d;packet.cameraSceneGeometryPacket=true;modelPacketTap_(packet);
        }else modelPacketTap_(d);
    }
    const auto overrideStatus = modelVertexOverrideStatus(
        *m, d.vertexOverride, d.vertexOverrideCount);
    if (overrideStatus != ModelVertexOverrideStatus::Ready &&
        overrideStatus != ModelVertexOverrideStatus::Disabled) {
        // An invalid override must not silently draw stale/unmorphed geometry.
        modelError_ = "model vertex override: rejected invalid/pooled 60B stream";
        return;
    }
    const bool customVertexStream = overrideStatus == ModelVertexOverrideStatus::Ready;
    // Admit the actual dedicated 60B stream before any raster/RT path can
    // consume it. Vulkan storage output has both vertex-input and SSBO
    // usage; compute completion is ordered before vertex input by the RHI.
    // Never mix this stream with pooled, static or independent indexed draws.
    if(customVertexStream&&
       (!modelVertexOverrideGpuReady(*dev_,*m,d.vertexOverride,d.vertexOverrideCount)||
        (d.flags&kDrawStatic)||d.baked||d.gpuIndexed.valid()||
        !d.gpuIndexedPrimitives.empty()||!d.gpuShadowPrimitives.empty())){
        modelError_="model vertex override: unsupported backend, extent or draw route";
        return;
    }
    const bool certifiedVsmStream=customVertexStream&&sunVsmCasterCollecting_&&
        sunVsmCertifiedPredeformed(*dev_,d);
    const bool certifiedVsmWind=sunVsmCasterCollecting_&&
        windDebugView_==wind::WindDebugView::Off&&sunVsmCertifiedShaderAnimation(d,true);
    const bool certifiedVsmImpostor=certifiedVsmWind&&sunVsmCertifiedImpostor(d);
    const bool certifiedVsmAnimation=sunVsmCasterCollecting_&&
        (sunVsmCertifiedShaderAnimation(d,false,certifiedVsmStream)||certifiedVsmWind);
    // Same admitted source for ray tracing, before camera/shadow culling.
    if(rtScene_)collectRayTracingModel(d,customVertexStream);
    if(automaticAoCaptureActive())captureAutomaticAoModel(d,customVertexStream);
    const uint64_t drawInvocation=++modelDrawInvocation_;
    if (customVertexStream && d.persistentId) {
        // A character that switched from a static source VB to a dynamic
        // override must not keep its previous persistent GPU draw record.
        const auto stale = persistentIds_.find(d.persistentId);
        if (stale != persistentIds_.end()) {
            persistentScene_.erase(stale->second.handle);
            persistentIds_.erase(stale);
        }
    }
    if (!customVertexStream) recordPersistentModel(d);
    // Partial primitive draws and per-instance vertex parameters cannot
    // replay an immutable whole-model static packet/cache.
    const bool techniques = d.variant < 0 && !m->materialTechniques.bySource.empty();
    unsigned techniqueCaps = 0;
    if (techniques) {
        if (dev_->supportsCompute()) techniqueCaps |= TechniqueCompute;
        if (dev_->supports(gfx::PixelFormat::RGBA16F)) techniqueCaps |= TechniqueHdr;
        if (dev_->supportsTextureDimension(gfx::TextureDimension::Texture2DArray)) techniqueCaps |= TechniqueTextureArrays;
    }
    const bool hostRigidLod=hostRigidLodDrawAdmitted(d);
    // Explicit owner selection must not replay a static packet with a
    // different mesh or be replaced later by GPU screen-size selection.
    const bool specialDraw = d.hostSelectedRigidLod || techniques || d.primitiveMaterialFilter >= 0 || d.useVertexParameters || d.nodeMask || m->bspVisibility;
    if (capture_ && (d.flags & kDrawStatic) && d.primitiveMaterialFilter < 0 && !d.materialMask) {   // light baker: the static scene, every node in world space
        const auto& pose = d.nodeWorld && d.nodeWorld->size() == m->nodes.size() ? *d.nodeWorld : m->bindWorld;
        std::vector<mat4> nodeWorld(pose.size());
        for (size_t i = 0; i < pose.size(); ++i) nodeWorld[i] = d.world * pose[i];
        capture_(d, nodeWorld);
    }
    const auto& graphMaterials = d.materials && d.materials->size() >= m->materials.size()
        ? *d.materials : m->materials;
    // This lookup is entirely optional. Without explicit owner identity and
    // owner revision, the original full material fingerprint path is used.
    const SharedMaterialEntry* sharedMaterials =
        staticRenderPacketsEnabled_ && d.model && d.persistentId
            ? cachedSharedMaterialState(*m, d, graphMaterials) : nullptr;
    const bool activeDisplacement = sharedMaterials
        ? int(matQuality_) >= sharedMaterials->minVertexOffsetQuality
        : std::any_of(
            graphMaterials.begin(), graphMaterials.end(), [this](const Material& mat) {
                return mat.shaderGraph && int(matQuality_) >= mat.shaderGraph->minQuality &&
                       mat.shaderGraph->outputs.count("vertexOffset");
            });
    // Only the geometry-revision-dependent asset traits are memoized.
    // Current draw flags, pose and displacement remain live per instance.
    ModelStaticEligibility eligibility{};
    if ((staticModelCacheEnabled_ || staticRenderPacketsEnabled_) &&
        d.persistentId && (d.flags & kDrawStatic))
        eligibility = cachedStaticModelEligibility(*m);
    const StaticModelCache* cache = d.staticCache;
    if (customVertexStream) cache = nullptr;
    if (cache && (specialDraw || !staticModelCacheGeometryCompatible(*cache, d, activeDisplacement)))
        cache = nullptr;
    if (!customVertexStream && !cache && !specialDraw && staticModelCacheEnabled_) {
        if (staticModelCacheDrawCandidate(d, activeDisplacement, eligibility)) {
            auto& entry = staticModelCaches_[d.persistentId];
            const bool unchanged =
                entry.vertexBuffer == m->vb.id &&
                entry.indexBuffer == m->ib.id &&
                entry.geometryRevision == m->geometryRevision &&
                staticModelCacheGeometryCompatible(entry.cache, d, false);
            if (!unchanged) {
                entry.cache.prepare(*m, d.world);
                entry.vertexBuffer = m->vb.id;
                entry.indexBuffer = m->ib.id;
                entry.geometryRevision = m->geometryRevision;
                ++staticModelCacheStats_.rebuilds;
            } else {
                ++staticModelCacheStats_.hits;
            }
            entry.seen = staticModelCacheEpoch_;
            cache = &entry.cache;
        } else {
            ++staticModelCacheStats_.declined;
        }
    }
    if (cache) ++profile_.cachedModels;
    // Whole-model culling continues to use the current camera / shadow frusta.
    float3 c = (m->boundsMin + m->boundsMax) * 0.5f,
           e = (m->boundsMax - m->boundsMin) * 0.75f + float3{0.1f, 0.1f, 0.1f};
    const bool displaced = cache ? cache->displaced : activeDisplacement;
    // Bounded vertex graphs retain conservative node culling/LOD.
    // Unknown displacement stays uncullable (legacy safe fallback).
    const float offset=(displaced && std::isfinite(d.maxVertexOffsetMetres) &&
                        d.maxVertexOffsetMetres>0.0f &&
                        d.maxVertexOffsetMetres<=10.0f) ?
                        d.maxVertexOffsetMetres : 0.0f;
    const bool unboundedDisplacement=displaced && offset==0.0f;
    const float3 margin{offset,offset,offset};
    const bool inView = customVertexStream || certifiedVsmAnimation || unboundedDisplacement || (cache?modelBoxVisible(viewProj_,cache->min,cache->max):modelBoxVisible(viewProj_ * d.world, c - e - margin, c + e + margin));
    const bool inShadow = quality_ != ShadowQuality::Off && !(d.flags & kDrawNoCastShadow) && (d.tint.w >= 0.99f || (d.flags & kDrawKeepShadow)) && d.dissolve <= 0 &&
                          (customVertexStream || certifiedVsmAnimation || unboundedDisplacement || (cache?sunCasterVisible(mat4::identity(),cache->min,cache->max):sunCasterVisible(d.world, c - e - margin, c + e + margin)));
    if (!inView && !inShadow) {
        // A reflection probe bake this frame (Renderer3DProbes.cpp) re-culls rigid parts per cube face.
        if (!probeCaptureKeep_ || customVertexStream || unboundedDisplacement) return;
        float3 lo, hi;
        if (cache) { lo = cache->min; hi = cache->max; }
        else {
            lo = {1e30f, 1e30f, 1e30f}; hi = {-1e30f, -1e30f, -1e30f};
            for (int k = 0; k < 8; ++k) {
                const float3 q = d.world.transformPoint({c.x + (k & 1 ? e.x : -e.x), c.y + (k & 2 ? e.y : -e.y), c.z + (k & 4 ? e.z : -e.z)});
                lo = min3(lo, q); hi = max3(hi, q);
            }
        }
        if (!probeCaptureKeeps(lo, hi)) return;
    }
    const std::vector<mat4>& world = d.nodeWorld && d.nodeWorld->size() == m->nodes.size() ? *d.nodeWorld : m->bindWorld;
    const std::vector<Material>& mats = d.materials && d.materials->size() >= m->materials.size() ? *d.materials : m->materials;
    const bool usePose = d.pose && d.pose->size() == m->nodes.size();
    float4 anim{0, 0, 0, 0};
    const bool canBake = d.baked && m->baked.tex.valid();
    if (canBake) {
        const BakedSample& b = *d.baked;
        anim = {float(bakedRow(*m, b.clipA, b.timeA, b.loopA)), float(bakedRow(*m, b.clipB, b.timeB, b.loopB)), std::clamp(b.mix, 0.0f, 1.0f), 0};
    }
    // Revision-aware immutable CPU packet replay. Material copies are
    // checked by resolved GPU state and remapped by index, never by stale
    // vector element pointers. Camera, sun shadow, LOD and depth remain live.
    const auto& gpuPolicy=GpuDrawPolicy::current();
    const bool gpuLod=gpuAuthoredDrawEnabled_ && modelMultiDrawEnabled_ && modelLodEnabled_ &&
        gpuPolicy.lod && (d.flags & kDrawStatic) && !m->hasPortableImageAlias() &&
        dev_ && gpuPolicy.available(*dev_);
    const bool gpuPacketLod=gpuLod && staticRenderPacketsEnabled_ &&
        std::any_of(m->meshes.begin(),m->meshes.end(),[](const MeshDef& mesh){return !mesh.lods.empty();});
    // Tracked draws need current-frame provenance, never cached invocation IDs.
    const bool packetEligible = !customVertexStream && !certifiedVsmAnimation && trackedModelCount_ == 0 &&
        staticRenderPacketsEnabled_ && !m->batching.independentShadowLod && !gpuPacketLod && !specialDraw &&
        staticRenderPacketDrawCandidate(d, activeDisplacement, bakedActive(),
                                        lodDiagnosticsEnabled_ || modelLodReportEnabled_, eligibility);
    const size_t packetStart = modelItems_.size();
    std::vector<int> packetSelectedMeshes;
    bool packetHasFade = false;
    // The selected-mesh vector is needed only if a packet is missing or
    // invalidated. Never allocate it on a successful hot replay.
    if (packetEligible) {
        auto found = staticRenderPackets_.find(d.persistentId);
        if (found != staticRenderPackets_.end()) {
            StaticPacketEntry& packet = found->second;
            const bool sameSource = packet.geometryRevision == m->geometryRevision &&
                packet.materialRevision == m->materialRevision &&
                packet.vertexBuffer == m->vb.id && packet.indexBuffer == m->ib.id &&
                packet.selectedMeshes.size() == m->nodes.size() &&
                packet.hasNodeMaterialOverride == (d.nodeMaterial != nullptr) &&
                (!d.nodeMaterial || packet.nodeMaterialSnapshot == *d.nodeMaterial) &&
                equivalentStaticRenderPacketDraw(packet.draw, d) &&
                (sharedMaterials
                    ? packet.sharedMaterialSerial == sharedMaterials->serial
                    : (packet.sharedMaterialSerial == 0 &&
                       staticPacketMaterialStateMatches(
                           *m, mats, packet.materialsSnapshot, packet.materialHashes))) &&
                std::all_of(packet.items.begin(), packet.items.end(),
                    [m, &mats](const ModelItem& item) {
                        return item.model == m && item.prim &&
                            item.sourceNode >= 0 &&
                            size_t(item.sourceNode) < m->nodes.size() &&
                            item.materialIndex >= 0 &&
                            size_t(item.materialIndex) < mats.size();
                    });
            if (sameSource) {
                // Reuse a renderer-owned buffer instead of allocating on
                // each cache hit across thousands of static entities.
                auto& nodeStates = staticPacketNodeScratch_;
                nodeStates.resize(m->nodes.size());
                bool sameLods = true;
                const bool opaque = d.tint.w >= .99f && d.dissolve <= 0 &&
                    !transparentItem(d.flags) &&
                    std::none_of(mats.begin(), mats.end(), [](const Material& mat) {
                        return alphaBlended(mat.alpha) || mat.transparent;
                    });
                const float fadeWidth = opaque && !m->geometry &&
                    matQuality_ != MaterialQuality::Low ? modelLodFadeWidth_ : 0.0f;
                for (int n : m->order) {
                    const Node& node = m->nodes[size_t(n)];
                    if (node.mesh < 0) continue;
                    const MeshDef& mesh = m->meshes[size_t(node.mesh)];
                    const mat4 xf = cache ? cache->transforms[size_t(n)]
                                          : d.world * world[size_t(n)];
                    auto& st = nodeStates[size_t(n)];
                    st.inView = inView;
                    st.inShadow = inShadow;
                    if (modelCullingEnabled_) {
                        st.inView = inView && modelBoxVisible(viewProj_ * xf,
                                                              mesh.boundsMin, mesh.boundsMax);
                        st.inShadow = inShadow && sunCasterVisible(xf,
                                                                   mesh.boundsMin, mesh.boundsMax);
                    }
                    ModelLodBlend lod{node.mesh};
                    // Explicit variant/node-material selection disables normal
                    // CPU LOD selection in the baseline model draw path too.
                    if (modelLodEnabled_ && d.variant < 0 && !d.nodeMaterial &&
                        !mesh.lods.empty()) {
                        const float error = length(mesh.boundsMax - mesh.boundsMin);
                        const bool z01 = dev_->info().clipDepthZeroToOne;
                        const float cameraPixels = st.inView
                            ? geometryErrorPixels(viewProj_ * xf, mesh.boundsMin,
                                                  mesh.boundsMax, error,
                                                  sceneW_, sceneH_, z01) : 0.0f;
                        float pixels = cameraPixels;
                        if (st.inShadow)
                            pixels = std::max(pixels, geometryErrorPixels(
                                lightViewProj_ * xf, mesh.boundsMin, mesh.boundsMax,
                                error, shadowSize_, shadowSize_, z01));
                        if (!st.inView && !st.inShadow)
                            pixels = std::numeric_limits<float>::infinity();
                        lod = d.lodLevel >= 0 ? forcedModelLod(node.mesh, mesh.lods, d.lodLevel)
                                              : selectModelLod(node.mesh, mesh.lods, pixels, fadeWidth);
                    }
                    st.mesh = lod.mesh;
                    st.level = lod.level;
                    st.transitioning = lod.incoming >= 0;
                    if (st.transitioning ||
                        st.mesh != packet.selectedMeshes[size_t(n)]) {
                        sameLods = false;
                        break;
                    }
                }
                if (sameLods) {
                    packet.seen = staticRenderPacketEpoch_;
                    ++staticRenderPacketStats_.hits;
                    size_t itemIndex = 0;
                    for (int n : m->order) {
                        const Node& node = m->nodes[size_t(n)];
                        if (node.mesh < 0) continue;
                        const auto& st = nodeStates[size_t(n)];
                        ++modelStats_.nodes;
                        ++modelStats_.lodNodes[std::min<size_t>(st.level, 3)];
                        if (st.mesh != node.mesh) ++profile_.lodNodes;
                        if (!st.inView && !st.inShadow && modelCullingEnabled_)
                            ++modelStats_.culledNodes;
                        while (itemIndex < packet.items.size() &&
                               packet.items[itemIndex].sourceNode == n) {
                            ModelItem item = packet.items[itemIndex++];
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
                            item.markupEntity=d.markupEntity;
                            item.markupAuthoredToken=d.markupAuthoredToken;
#endif
                            // Index validation is completed before replay,
                            // so no individual source draw can disappear here.
                            item.mat = &mats[size_t(item.materialIndex)];
                            item.paletteMaterials = item.materialRole == 2 ? &mats : nullptr;
                            item.inView = item.shadowRole != 2 && st.inView;
                            item.inShadow = st.inShadow && item.castShadow;
                            const float3 center = item.world.transformPoint(
                                (item.prim->boundsMin + item.prim->boundsMax) * 0.5f);
                            item.depth = cam_.ortho
                                ? dot(center - camPos_, normalize(cam_.target - camPos_))
                                : length(center - camPos_);
                            modelItems_.push_back(std::move(item));
                        }
                    }
                    return;
                }
            }
        }
    } else if (staticRenderPacketsEnabled_) {
        ++staticRenderPacketStats_.declined;
    }
    if (packetEligible)
        packetSelectedMeshes.assign(m->nodes.size(), -1);
    // Opt-in per-draw LOD report (index: entries may reallocate in this call).
    size_t lodReportIndex = SIZE_MAX;
    if (modelLodReportEnabled_ && d.persistentId != 0) {
        for (size_t k = 0; k < modelLodReport_.size(); ++k)
            if (modelLodReport_[k].persistentId == d.persistentId) { lodReportIndex = k; break; }
        if (lodReportIndex == SIZE_MAX && modelLodReport_.size() < 4096) {
            lodReportIndex = modelLodReport_.size();
            modelLodReport_.push_back({});
            modelLodReport_.back().persistentId = d.persistentId;
        }
    }
    std::optional<float> drawFadeWidth;
    for (int n : m->order) {
        if(d.nodeMask&&!(*d.nodeMask)[size_t(n)])continue;
        const Node& node = m->nodes[size_t(n)];
        if (node.mesh < 0) continue;
        ++modelStats_.nodes;
        const MeshDef& baseMesh = m->meshes[size_t(node.mesh)];
        const bool rigid = !customVertexStream && node.skin < 0 && !baseMesh.deformable && !unboundedDisplacement;
        // Facial morphing is a deformation even without bones. Permit
        // explicitly authored morph-aware LODs for such models; the current
        // draw packet still has the only parent/child pose writer.
        const bool baseHasMorph=std::any_of(
            baseMesh.primitives.begin(),baseMesh.primitives.end(),
            [](const Primitive& p){return p.morphTargets>0;});
        // The Model's import-time expanded bounds cover every independent
        // channel at normalized weights in [0,1]. If an additive/authoring
        // Graph sends negative or >1 weights, stay at LOD0 rather than
        // choosing a coarse LOD with unbounded screen-size estimates.
        bool morphWeightsBounded=true;
        bool morphMappingsReady=true;
        if(baseHasMorph) {
            int maxChannels=0;
            for(const auto& p:baseMesh.primitives)
                maxChannels=std::max(maxChannels,p.morphTargets);
            if(maxChannels>kMaxMorphTargets) {
                // Native Models may bypass importer upload preflight.
                // Never read beyond NodePose::w for such invalid assets.
                morphWeightsBounded=false;
                morphMappingsReady=false;
            }else {
                const float* weights=usePose
                    ? (*d.pose)[size_t(n)].w:node.weights;
                for(int k=0;k<maxChannels;++k)
                    if(!std::isfinite(weights[k]) ||
                       weights[k]<0.f || weights[k]>1.f) {
                        morphWeightsBounded=false;break;
                    }
            }
            // Native hosts may author ModelLod directly. If their morph
            // remap is absent/incomplete, fall back to LOD0 instead of
            // displaying a bind-face or mismatched expression on LOD1.
            for(const auto& lod:baseMesh.lods) {
                if(lod.mesh<0 || size_t(lod.mesh)>=m->meshes.size()) {
                    morphMappingsReady=false;break;
                }
                int targetCount=0;
                for(const auto& p:m->meshes[size_t(lod.mesh)].primitives)
                    targetCount=std::max(targetCount,p.morphTargets);
                if(targetCount<=0 ||
                   lod.morphSourceForTarget.size()<size_t(targetCount)) {
                    morphMappingsReady=false;break;
                }
                for(int k=0;k<targetCount;++k) {
                    const int src=lod.morphSourceForTarget[size_t(k)];
                    if(src<0 || src>=maxChannels) {
                        morphMappingsReady=false;break;
                    }
                }
                if(!morphMappingsReady)break;
            }
        }
        const bool morphLod=node.skin<0 && !unboundedDisplacement &&
                            baseHasMorph && morphWeightsBounded &&
                            morphMappingsReady;
        const mat4 nodeWorld = cache ? cache->transforms[size_t(n)] : d.world * world[size_t(n)];
        int bspCluster = -1;
        if (m->bspVisibility && node.mesh == 0 && modelCullingEnabled_ && !cam_.ortho &&
            !unboundedDisplacement && !customVertexStream && !d.baked) {
            const float3 localEye = nodeWorld.inverse().transformPoint(camPos_);
            if (length(nodeWorld.transformPoint(localEye) - camPos_) < 0.01f)
                bspCluster = m->bspVisibility->cameraCluster(localEye);
        }
        bool nodeView = inView, nodeShadow = inShadow;
        if (rigid && modelCullingEnabled_ && !certifiedVsmAnimation) {
            nodeView = inView && modelBoxVisible(viewProj_ * nodeWorld, baseMesh.boundsMin-margin, baseMesh.boundsMax+margin);
            nodeShadow = inShadow && sunCasterVisible(nodeWorld, baseMesh.boundsMin-margin, baseMesh.boundsMax+margin);
            if (!nodeView && !nodeShadow) ++modelStats_.culledNodes; // retained for later mirror/spot frusta
        }
        int meshIndex = node.mesh; size_t level = 0;
        ModelLodBlend lodBlend{node.mesh};
        float gpuShadowFloor=0;
        // Palette poses provide conservative current skin bounds. Baked-only draws keep
        // LOD0 until they supply pose bounds; bind bounds can underestimate a bent limb.
        const bool skinLod = node.skin >= 0 && !unboundedDisplacement && usePose &&
            !canBake && d.nodeWorld && d.nodeWorld->size() == m->nodes.size() &&
            (!baseHasMorph || (morphWeightsBounded && morphMappingsReady));
        const bool lodEligible = !customVertexStream && !certifiedVsmAnimation && (rigid || skinLod || morphLod) &&
                                 !baseMesh.lods.empty() &&
                                 d.variant < 0 && !d.nodeMaterial;
        // CPU-owned rigid scenery only. GPU-authored packets retain their own
        // mesh/primitive identities and never borrow a second shadow LOD.
        const bool independentLod=!techniques&&m->batching.independentShadowLod&&rigid&&lodEligible&&!m->geometry&&
            !d.gpuIndexed.valid()&&d.gpuIndexedPrimitives.empty()&&d.gpuShadowPrimitives.empty();
        int shadowLodMesh=node.mesh;
        if(hostRigidLod){
            lodBlend=forcedModelLod(node.mesh,baseMesh.lods,d.lodLevel);
            meshIndex=lodBlend.mesh;level=lodBlend.level;shadowLodMesh=meshIndex;
            if(meshIndex!=node.mesh)++profile_.lodNodes;
        }else if (!d.hostSelectedRigidLod && modelLodEnabled_ && lodEligible) {
            mat4 lodWorld = nodeWorld;
            // Detail is chosen by the projected size of the geometry itself.
            // The vertex-offset margin (wind, up to 10 m) only widens the
            // culling box: on a 2 m branch it would pin every node at LOD0.
            float3 lodMin = baseMesh.boundsMin, lodMax = baseMesh.boundsMax;
            if (skinLod) {
                lodMin = {1e30f, 1e30f, 1e30f}; lodMax = {-1e30f, -1e30f, -1e30f};
                const Skin& skin = m->skins[size_t(node.skin)];
                for (const auto& prim : baseMesh.primitives) for (uint16_t joint : prim.jointPalette) {
                    if (size_t(joint) >= skin.joints.size()) continue;
                    const mat4 bone = world[size_t(skin.joints[joint])] * skin.inverseBind[joint];
                    for (int corner = 0; corner < 8; ++corner) {
                        const float3 v = bone.transformPoint({corner & 1 ? prim.boundsMax.x : prim.boundsMin.x, corner & 2 ? prim.boundsMax.y : prim.boundsMin.y, corner & 4 ? prim.boundsMax.z : prim.boundsMin.z});
                        lodMin = {std::min(lodMin.x, v.x), std::min(lodMin.y, v.y), std::min(lodMin.z, v.z)};
                        lodMax = {std::max(lodMax.x, v.x), std::max(lodMax.y, v.y), std::max(lodMax.z, v.z)};
                    }
                }
                lodWorld = d.world;
            }
            const float error = length(lodMax - lodMin);
            const bool zeroToOne = dev_->info().clipDepthZeroToOne;
            const float cameraPixels = nodeView
                ? geometryErrorPixels(viewProj_ * lodWorld, lodMin, lodMax, error,
                                       sceneW_, sceneH_, zeroToOne) * modelLodScale_ : 0.0f;
            float pixels = cameraPixels;
            const float shadowPixels=nodeShadow?geometryErrorPixels(lightViewProj_*lodWorld,lodMin,lodMax,error,shadowSize_,shadowSize_,zeroToOne)*modelLodScale_*shadowLodScale_:0.f;
            // Opt-in size cull (".batching.json" cullPixels), measured in
            // real projected pixels, independent of the LOD scale.
            // Nodes outside both frusta keep the old path (later mirror passes).
            if(m->batching.cullPixels>0.f && d.lodLevel<0 && rigid && (nodeView || nodeShadow)) {
                const float cull=m->batching.cullPixels*modelLodScale_;
                if(nodeView && cameraPixels<cull) nodeView=false;
                if(nodeShadow && shadowPixels<cull*shadowLodScale_) nodeShadow=false;
                if(!nodeView && !nodeShadow) { ++modelStats_.culledNodes; continue; }
            }
            if(d.lodLevel>=0)shadowLodMesh=forcedModelLod(node.mesh,baseMesh.lods,d.lodLevel).mesh;
            else if(independentLod)shadowLodMesh=selectModelLod(node.mesh,baseMesh.lods,shadowPixels,0.f).mesh;
            else if(nodeShadow) {
                pixels=std::max(pixels,shadowPixels);
                gpuShadowFloor=shadowPixels;
            }
            if (!nodeView && !nodeShadow) {
                // Later mirror/spot frusta: no frustum here, so estimate the
                // size from the distance to the camera instead of forcing
                // LOD0 (a planar reflection sees the same distances).
                const mat4 clip = viewProj_ * lodWorld;
                const float3 centre = (lodMin + lodMax) * .5f;
                const float4 cc = clip * float4{centre.x, centre.y, centre.z, 1};
                const float focal = length(float3{clip.at(1,0), clip.at(1,1), clip.at(1,2)});
                const float dist = std::max(std::fabs(cc.w), error);
                pixels = std::isfinite(cc.w) && std::isfinite(focal)
                    ? .5f * float(sceneH_) * error * focal / dist * modelLodScale_
                    : std::numeric_limits<float>::infinity();
            }
            if (!drawFadeWidth) {
                const bool canFade = !m->geometry && matQuality_ != MaterialQuality::Low &&
                    d.tint.w >= .99f && d.dissolve <= 0 && !transparentItem(d.flags) &&
                    std::none_of(mats.begin(), mats.end(), [](const Material& mat) {
                        return alphaBlended(mat.alpha) || mat.transparent;
                    });
                drawFadeWidth = canFade ? modelLodFadeWidth_ : 0.f;
            }
            const float fadeWidth = *drawFadeWidth;
            if (independentLod && d.lodLevel < 0 && rigidHeroTriangleBudget_ && rigidHeroRadius_ > 0) {
                // Distance to the transformed section bounds. An elongated section
                // can come close at either end while its centre is still distant.
                const float3 half = (lodMax - lodMin) * .5f;
                const float3 offset = camPos_ - nodeWorld.transformPoint((lodMin + lodMax) * .5f);
                const auto axisGap = [&](int row, float delta) {
                    const float extent = std::fabs(nodeWorld.at(row,0))*half.x +
                        std::fabs(nodeWorld.at(row,1))*half.y + std::fabs(nodeWorld.at(row,2))*half.z;
                    return std::max(0.f, std::fabs(delta) - extent);
                };
                const float distance = length(float3{axisGap(0,offset.x),axisGap(1,offset.y),axisGap(2,offset.z)});
                if (distance > 0)
                    pixels = std::min(pixels,baseMesh.lods.front().maxPixels * rigidHeroRadius_ / distance);
            }
            lodBlend=d.lodLevel>=0?forcedModelLod(node.mesh,baseMesh.lods,d.lodLevel)
                                   :selectModelLod(node.mesh,baseMesh.lods,pixels,fadeWidth);
            if (independentLod && d.lodLevel < 0 && rigidHeroTriangleBudget_ != 0) {
                if (shadowLodMesh == node.mesh) shadowLodMesh = baseMesh.lods.front().mesh;
                if (lodBlend.mesh == node.mesh) {
                    uint64_t triangles = 0;
                    for (const auto& primitive : baseMesh.primitives) triangles += primitive.indexCount / 3;
                    const uint64_t spent = modelStats_.rigidHeroTriangles;
                    if (nodeView && spent <= rigidHeroTriangleBudget_ && triangles <= rigidHeroTriangleBudget_ - spent) {
                        modelStats_.rigidHeroTriangles += triangles;
                    } else {
                        lodBlend = forcedModelLod(node.mesh, baseMesh.lods, 1);
                        if (nodeView) ++modelStats_.rigidHeroDenials;
                    }
                }
            }
            meshIndex=lodBlend.mesh;level=lodBlend.level;
            // This extra camera-only LOD selection is a diagnostic, not
            // part of rendering. Avoid doing it on every frame when the
            // LOD inspector is closed, especially in dense cities.
            if (lodDiagnosticsEnabled_ && nodeView && nodeShadow && pixels > cameraPixels &&
                selectModelLod(node.mesh, baseMesh.lods, cameraPixels, fadeWidth).level > level) {
                ++modelStats_.cameraShadowLimitedLod;
                if (lodDebugTarget_ && d.persistentId == lodDebugTarget_)
                    ++lodDebugSample_.shadowLimited;
            }
            if(lodBlend.incoming>=0)++profile_.lodTransitionNodes;
            if (meshIndex != node.mesh) ++profile_.lodNodes;
        }
        if (packetEligible) {
            packetSelectedMeshes[size_t(n)] = meshIndex;
            packetHasFade |= lodBlend.incoming >= 0;
        }
        ++modelStats_.lodNodes[std::min<size_t>(level, 3)];
        if (lodReportIndex != SIZE_MAX && nodeView) {
            auto& entry = modelLodReport_[lodReportIndex];
            ++entry.visibleNodes;
            ++entry.levels[std::min<size_t>(level, 3)];
            if (lodBlend.incoming >= 0) ++entry.transitions;
            if (!baseMesh.lods.empty()) ++entry.withChain;
            entry.maxChainLevels = std::max(entry.maxChainLevels, uint32_t(baseMesh.lods.size()));
        }
        if (lodDiagnosticsEnabled_ && nodeView) {
            ++modelStats_.cameraLodNodes[std::min<size_t>(level, 3)];
            if (baseMesh.lods.empty()) ++modelStats_.cameraNoLodChains;
            else {
                ++modelStats_.cameraLodChains;
                if (!lodEligible) ++modelStats_.cameraLodBlocked;
            }
            // Editor only: the selected map entity provides a stable ID from
            // SceneObject::persistentKey, so we can inspect its actual LOD
            // without storing per-entity traces or changing draw grouping.
            if (lodDebugTarget_ && d.persistentId == lodDebugTarget_) {
                lodDebugSample_.matched = true;
                ++lodDebugSample_.visibleNodes;
                ++lodDebugSample_.levels[std::min<size_t>(level, 3)];
                if (baseMesh.lods.empty()) ++lodDebugSample_.withoutChain;
                else ++lodDebugSample_.withChain;
            }
        }
        // Shadow batch (mergeStaticPrimitives): one shadow draw covers the opaque parts of the mesh.
        // Material copies are common in game views; only shadow-incompatible overrides disable batching.
        const int cameraParts=lodBlend.incoming>=0?2:1;
        // Both CPU fallback halves come from this node's same LOD chain.
        std::optional<bool> compatibleGpuChain;
        const size_t nodeStart=modelItems_.size();
        const bool separateShadow=!d.hostSelectedRigidLod&&independentLod&&modelLodEnabled_&&nodeShadow&&std::any_of(baseMesh.primitives.begin(),baseMesh.primitives.end(),[&](const Primitive& p){return p.material>=0&&size_t(p.material)<mats.size()&&mats[size_t(p.material)].castShadow;});
        for(int part=0;part<cameraParts+(separateShadow?1:0);++part) {
        const bool shadowOnly=part==cameraParts;
        meshIndex=shadowOnly?shadowLodMesh:(part?lodBlend.incoming:lodBlend.mesh);
        const MeshDef& drawMesh = m->meshes[size_t(meshIndex)];
        // The authored LOD edge owns the mapping. A visual LOD can have
        // fewer/reordered expression channels than the original source mesh.
        // Never use target slot indices to read source NodePose weights.
        const ModelLod* morphMapping=nullptr;
        if(meshIndex!=node.mesh)
            for(const auto& lod:baseMesh.lods)
                if(lod.mesh==meshIndex) {morphMapping=&lod;break;}
        // A GPU-indexed source has separate GPU command packets for each
        // original primitive. Never replace those originals with the CPU
        // shadow/material batch proxy: one ModelItem must own one material.
        // If Vulkan indirect is rejected later, original items still draw
        // through the exact conventional material/instance code path.
        const bool gpuPacketSource = d.gpuIndexed.valid() ||
                                     !d.gpuIndexedPrimitives.empty() ||
                                     !d.gpuShadowPrimitives.empty();
        const bool shadowBatch = !techniques && !customVertexStream && !certifiedVsmWind && d.primitiveMaterialFilter < 0 && !d.materialMask &&
                                 !gpuPacketSource && !m->geometry &&
                                 !d.nodeMaterial && d.variant < 0 &&
                                 shadowBatchCompatible(drawMesh,mats);
        std::vector<const MaterialBatch*> colourBatches;
        if (bspCluster < 0 && !techniques && !customVertexStream && !certifiedVsmWind && !shadowOnly && d.primitiveMaterialFilter < 0 && !d.materialMask && !gpuPacketSource &&
            !m->geometry && !d.nodeMaterial &&
            d.variant < 0 && d.tint.w >= .99f && !transparentItem(d.flags))
            for (const auto& batch : drawMesh.materialBatches)
                if (materialBatchCompatible(drawMesh, batch, mats)) colourBatches.push_back(&batch);
        const double techniqueDistance = techniques
            ? length(nodeWorld.transformPoint((baseMesh.boundsMin + baseMesh.boundsMax) * 0.5f) - camPos_)
            : 0.0;
        // All primitives in this selected mesh share its flattened base index.
        size_t primitiveBase = cache ? cache->primitiveOffsets[size_t(meshIndex)] : 0;
        if (!cache)
            for (int mesh = 0; mesh < meshIndex; ++mesh)
                primitiveBase += m->meshes[size_t(mesh)].primitives.size();
        // A validated rigid pair shares all instance and material state.
        // Preserve both full CPU fallback items, including mesh provenance
        // and independent depth, without preparing identical bindings twice.
        if (part==1 && !shadowOnly && !shadowBatch && !bakedActive() && !m->bspVisibility &&
            modelItems_.size()==nodeStart+1 && modelItems_.back().gpuLodPart==1 &&
            !modelItems_.back().particleSide && modelItems_.back().gi==0) {
            modelItems_.push_back(modelItems_.back());
            auto& far=modelItems_.back();
            const auto& p=drawMesh.primitives.front();
            far.prim=&p;
            far.meshIndex=uint32_t(meshIndex);
            far.geometryPrimitive=primitiveBase;
            far.firstIndex=p.firstIndex;far.indexCount=p.indexCount;
            far.lodInvert=false;far.gpuLodPart=2;far.lodTintLevel=float(level+1);
            const float3 wc=far.world.transformPoint((p.boundsMin+p.boundsMax)*.5f);
            far.depth=cam_.ortho ? dot(wc-camPos_,normalize(cam_.target-camPos_)) : length(wc-camPos_);
            if (lodReportIndex!=SIZE_MAX && far.inView)
                modelLodReport_[lodReportIndex].cameraTriangles+=p.indexCount/3;
            continue;
        }
        auto addItem = [&](const Primitive& p, uint8_t shadowRole, uint8_t materialRole = 0,
                           uint32_t originalPrimitive=UINT32_MAX) {
            if(shadowOnly) {
                if(shadowRole==1)return; // covered by the opaque shadow batch
                shadowRole=2; // excludes shadow detail from reflections/auxiliary colour
            }
            if (p.indexCount == 0 ||
                (d.primitiveMaterialFilter >= 0 &&
                 p.material != d.primitiveMaterialFilter)) return;
            if (d.materialMask && (p.material < 0 || size_t(p.material) >= d.materialMask->size() ||
                                   !(*d.materialMask)[size_t(p.material)])) return;
            int mi = techniques ? m->materialTechniques.select(p.material, techniqueDistance, techniqueCaps, materialScheme_) : p.material;
            if (d.variant >= 0 && d.variant < int(p.variantMaterial.size()) && p.variantMaterial[size_t(d.variant)] >= 0) mi = p.variantMaterial[size_t(d.variant)];
            if (d.nodeMaterial && size_t(n) < d.nodeMaterial->size() && (*d.nodeMaterial)[size_t(n)] >= 0 && &mats == d.materials) mi = (*d.nodeMaterial)[size_t(n)];
            ModelItem it;
            it.sourceNode = n;
            it.nodeIndex=uint32_t(n);
            it.meshIndex=uint32_t(meshIndex);
            it.drawInvocation=drawInvocation;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
            it.markupEntity=d.markupEntity;
            it.markupAuthoredToken=d.markupAuthoredToken;
#endif
            it.primitiveIndex=originalPrimitive;
            it.vertexOverrideCount=customVertexStream?
                d.vertexOverrideCount:0;
            it.displacedVertexSource=displaced;
            it.geometry = d.geometry;
            // Copy GPU packets BY VALUE into the renderer's immutable
            // ModelItem list. Mesh/material identities come from original
            // primitives, not from the atomic GPU output order. CPU batch
            // proxies and alternate authored LODs never borrow a packet.
            if(!techniques && shadowRole!=2 && materialRole==0 && part==0) {
                if(!d.gpuIndexedPrimitives.empty()) {
                    const uint32_t primitiveId=uint32_t(
                        &p-drawMesh.primitives.data());
                    for(const auto& packet:d.gpuIndexedPrimitives) {
                        if(packet.sourceMesh==uint32_t(meshIndex) &&
                           packet.sourcePrimitive==primitiveId &&
                           packet.sourceFirstIndex==p.firstIndex &&
                           packet.sourceIndexCount==p.indexCount &&
                           packet.expectedMaterial==uint32_t(p.material)){
                            it.gpuIndexed=packet;
                            break;
                        }
                    }
                }else{
                    it.gpuIndexed=d.gpuIndexed;
                }
                if(!d.gpuShadowPrimitives.empty()){
                    const uint32_t primitiveId=uint32_t(
                        &p-drawMesh.primitives.data());
                    for(const auto& packet:d.gpuShadowPrimitives) {
                        if(packet.sourceMesh==uint32_t(meshIndex) &&
                           packet.sourcePrimitive==primitiveId &&
                           packet.sourceFirstIndex==p.firstIndex &&
                           packet.sourceIndexCount==p.indexCount &&
                           packet.expectedMaterial==uint32_t(p.material)){
                            it.gpuShadowIndexed=packet;
                            break;
                        }
                    }
                }
            }
            if(!shadowOnly&&lodBlend.incoming>=0){it.lodThreshold=lodBlend.progress;it.lodInvert=(part==0);}
            it.lodTintLevel=d.debugLodLevel>=0.f?d.debugLodLevel:baseMesh.lods.empty()?-1.f:
                float(level+(part==1&&!shadowOnly&&lodBlend.incoming>=0?1u:0u));
            it.firstIndex = p.firstIndex; it.indexCount = p.indexCount;
            // Restrict GPU LOD to a single compatible rigid primitive in each
            // level of the authored chain. The non-instanced Metal/Vulkan indirect route
            // can carry the GPU dither mask in baseInstance. ICB owns that
            // field for its instance table and keeps the CPU fade fallback.
            static const bool directLod = [] {
                auto on=[](const char* key) { const char* v=std::getenv(key); return v && std::strcmp(v,"1")==0; };
                return !on("AIVERSE_GPU_ENCODED_ICB") &&
                       !on("AIVERSE_GPU_ICB_ADAPTIVE") && !on("AIVERSE_BATCH_AUTO");
            }();
            const float gpuWidth = gpuLod && directLod &&
                !techniques && !gpuPacketSource && !d.materialMask && d.primitiveMaterialFilter<0 &&
                bspCluster<0 && !unboundedDisplacement && d.debugLodLevel<0 ?
                drawFadeWidth.value_or(0.f) : 0.f;
            if (gpuLod && !d.hostSelectedRigidLod && !separateShadow && modelLodEnabled_ && rigid && !m->geometry &&
                (lodBlend.incoming < 0 || gpuWidth>0) && d.lodLevel<0 && lodEligible &&
                !(independentLod && rigidHeroTriangleBudget_) && d.variant < 0 && !d.nodeMaterial &&
                !shadowBatch && materialRole == 0 && shadowRole == 0 &&
                (directLod || baseMesh.lods.size()==1) && baseMesh.primitives.size()==1 &&
                baseMesh.materialBatches.empty()) {
                const auto& nearPrim=baseMesh.primitives.front();
                // All alternatives share one material, a pooled vertex base
                // and a conservative bound for both Hi-Z classifications.
                auto compatible=[&](const Primitive& prim) {
                    const auto& lo=prim.boundsMin; const auto& hi=prim.boundsMax;
                    const uint64_t end=uint64_t(prim.firstIndex)+prim.indexCount;
                    return prim.material==nearPrim.material && prim.indexCount &&
                           end+m->gpuFirstIndex<=UINT32_MAX &&
                           (!m->gpuPoolIndexBytes || end<=m->gpuPoolIndexBytes/sizeof(uint32_t)) &&
                           !prim.morphTargets && prim.jointPalette.empty() &&
                           lo.x>=baseMesh.boundsMin.x && lo.y>=baseMesh.boundsMin.y && lo.z>=baseMesh.boundsMin.z &&
                           hi.x<=baseMesh.boundsMax.x && hi.y<=baseMesh.boundsMax.y && hi.z<=baseMesh.boundsMax.z &&
                           lo.x<=hi.x && lo.y<=hi.y && lo.z<=hi.z;
                };
                if (!compatibleGpuChain.has_value()) {
                    bool valid=compatible(nearPrim);
                    float previous=std::numeric_limits<float>::infinity();
                    for (const auto& lod:baseMesh.lods) {
                        if (lod.mesh<0 || size_t(lod.mesh)>=m->meshes.size() ||
                            !(lod.maxPixels>0 && lod.maxPixels<previous)) { valid=false; break; }
                        const auto& mesh=m->meshes[size_t(lod.mesh)];
                        if (mesh.deformable || mesh.primitives.size()!=1 ||
                            !mesh.materialBatches.empty() || !compatible(mesh.primitives.front())) {
                            valid=false;
                            break;
                        }
                        previous=lod.maxPixels;
                    }
                    compatibleGpuChain=valid;
                }
                if (*compatibleGpuChain && &p==&drawMesh.primitives.front()) {
                    it.gpuLodAvailable=true;
                    it.gpuLodBaseMesh=uint32_t(node.mesh);
                    it.gpuLodNear={nearPrim.indexCount,1u,nearPrim.firstIndex+m->gpuFirstIndex,
                                   int32_t(m->gpuBaseVertex),0};
                    it.gpuLodMaxPixels=baseMesh.lods.front().maxPixels;
                    it.gpuLodFadeWidth=gpuWidth;
                    it.gpuLodShadowPixels=gpuShadowFloor;
                    if (lodBlend.incoming>=0) it.gpuLodPart=uint8_t(part+1);
                    it.gpuLodError=length(baseMesh.boundsMax-baseMesh.boundsMin);
                    it.gpuLodBoundsMin=baseMesh.boundsMin;
                    it.gpuLodBoundsMax=baseMesh.boundsMax;
                }
            }
            it.geometryPrimitive = shadowRole == 2 || materialRole == 2 ? 0 : primitiveBase + originalPrimitive;
            const int materialIndex = std::clamp(mi, 0, int(mats.size()) - 1);
            it.model = m; it.prim = &p; it.materialIndex = materialIndex;
            it.mat = &mats[size_t(materialIndex)];
            it.vertexOverride = customVertexStream ? d.vertexOverride : gfx::BufferHandle{};
            it.tint = d.tint; it.team = d.team; it.flash = d.flash; it.flashColor = d.flashColor; it.flags = d.flags | (mats[size_t(std::clamp(mi, 0, int(mats.size()) - 1))].transparent ? uint32_t(kDrawTransparent) : 0u);
            it.dissolve = d.dissolve; it.teamGlow = d.teamGlow; it.outline = d.outline;
            it.rigid = rigid;
            it.sunVsmCertifiedVertexStream=certifiedVsmStream&&
                ((node.skin<0&&p.jointPalette.empty())||
                 (certifiedVsmAnimation&&node.skin>=0&&!p.jointPalette.empty()))&&
                meshIndex==node.mesh&&!displaced&&materialRole==0&&shadowRole==0;
            it.motionPersistentId = d.persistentId;
            // Deliberately disjoint from ordinary/static/RT identities. The
            // portable host does not opt into cached original draw packets.
            it.macroReceiverPersistentId = !d.persistentId&&!d.staticPacketRevision&&!d.staticCache?
                d.macroReceiverPersistentId:0;
            it.motionNodeIndex = n;
            it.castShadow = !(d.flags & kDrawNoCastShadow) && (d.tint.w >= 0.99f || (d.flags & kDrawKeepShadow)) && d.dissolve <= 0 && it.mat->castShadow && !alphaBlended(it.mat->alpha) && !transparentItem(it.flags);
            it.inView = nodeView && !shadowOnly &&
                (bspCluster < 0 || meshIndex != node.mesh ||
                 m->bspVisibility->visible(bspCluster, originalPrimitive));
            it.inShadow = nodeShadow && it.castShadow && (shadowOnly||!separateShadow);
            if (lodReportIndex != SIZE_MAX && it.inView && materialRole != 1 && shadowRole != 2)
                modelLodReport_[lodReportIndex].cameraTriangles += p.indexCount / 3;
            it.joints = -1; it.baked = false; it.anim = anim; it.morph = -1;
            const bool skinnedPrim = node.skin >= 0 && !p.jointPalette.empty();
            if (skinnedPrim && canBake && node.skin == m->baked.skin) {
                it.baked = true;
                it.world = d.world;
            } else if (skinnedPrim) {
                // joint matrices are in model space: the mesh node transform is ignored (glTF skinning rule)
                paletteMatrices(*m, m->skins[size_t(node.skin)], p, world, palette_);
                it.joints = int32_t(jointData_.size());
                jointData_.resize(jointData_.size() + kJointFloats, 0.0f);
                float* dst = jointData_.data() + it.joints;
                for (size_t j = 0; j < palette_.size() && j < size_t(kMaxPaletteJoints); ++j)
                    for (int r = 0; r < 3; ++r)
                        for (int col = 0; col < 4; ++col) dst[j * 12 + size_t(r) * 4 + size_t(col)] = palette_[j].at(r, col);
                it.world = d.world;
            } else {
                it.world = nodeWorld;
            }
            if (!customVertexStream && p.morphTargets > 0 &&
                p.morphTargets <= kMaxMorphTargets && m->morphTex.valid()) {
                const float* weights = usePose
                    ? (*d.pose)[size_t(n)].w : node.weights;
                const auto sourceChannelFor=[&](int target)->int {
                    if(!morphMapping)return target; // original LOD0 order
                    const auto& map=morphMapping->morphSourceForTarget;
                    return size_t(target)<map.size()?map[size_t(target)]:-1;
                };
                // Sparse palette indexes TARGET morph texture slots, while
                // values come from the exact mapped SOURCE NodePose channel.
                // Invalid/unmapped source indices or NaNs cannot enter GPU.
                bool valid=true;
                int active=0;
                for(int channel=0;channel<p.morphTargets;++channel) {
                    const int source=sourceChannelFor(channel);
                    if(source<0 || source>=kMaxMorphTargets ||
                       !std::isfinite(weights[source])) {
                        valid=false;break;
                    }
                    active+=weights[source]!=0.f;
                }
                if(valid && active>0) {
                    it.morph=int32_t(morphData_.size());
                    const size_t off=morphData_.size();
                    morphData_.resize(
                        off+2u*size_t(kMaxMorphTargets)+1u,0.f);
                    int slot=0;
                    for(int channel=0;channel<p.morphTargets;++channel) {
                        const float value=weights[sourceChannelFor(channel)];
                        if(value==0.f)continue;
                        morphData_[off+size_t(slot)]=value;
                        morphData_[off+size_t(kMaxMorphTargets)+size_t(slot)]=
                            float(channel);
                        ++slot;
                    }
                    morphData_[off+2u*size_t(kMaxMorphTargets)]=float(slot);
                }
            }
            it.sunVsmCertifiedShaderPose=certifiedVsmAnimation&&!certifiedVsmWind&&
                (!customVertexStream||(it.sunVsmCertifiedVertexStream&&it.joints>=0&&!it.baked&&it.morph<0))&&
                (it.joints>=0||it.baked||p.morphTargets>0)&&meshIndex==node.mesh&&
                !displaced&&materialRole==0&&shadowRole==0;
            float3 wc = it.world.transformPoint((p.boundsMin + p.boundsMax) * 0.5f);
            // sort distance: ortho cameras along the view direction (Unity's TransparencySortMode.Default), else from the eye
            it.depth = cam_.ortho ? dot(wc - camPos_, normalize(cam_.target - camPos_)) : length(wc - camPos_);
            bakedItem(it, d, n);
            // Main branch ShaderGraph vertex params reuse Inst.anim only
            // when not overwritten by baked clips, morphs or lightmaps.
            if(d.useVertexParameters && it.joints<0 && !it.baked &&
               it.morph<0 && it.gi!=1 && it.mat->shaderGraph)
                it.anim=d.vertexParameters;
            const int certifiedWindMesh=hostRigidLod?hostRigidLodMesh(*m,node,d.lodLevel):node.mesh;
            it.sunVsmCertifiedWind=certifiedVsmWind&&
                (it.mat->shaderGraph==wind::windRigGraph()||
                 (certifiedVsmImpostor&&(!it.mat->shaderGraph||it.mat->shaderGraph==terraweave::canopyWindGraph())))&&
                it.joints<0&&!it.baked&&it.morph<0&&!it.gi&&!customVertexStream&&
                meshIndex==certifiedWindMesh&&materialRole==0&&shadowRole==0;
            it.shadowRole = shadowRole;
            it.materialRole = materialRole;
            if (materialRole == 2) it.paletteMaterials = &mats;
            if (shadowRole == 2) it.inView = false;   // the batch exists only for shadow passes
            const auto& mix=it.mat->macroParticleMix;
            if(mix.material>=0&&size_t(mix.material)<mats.size()&&mix.cellMetres>=1e-6f&&mix.cellMetres<=100.f&&
               mix.fraction>0.f&&mix.fraction<=1.f&&it.mat->shading==ShadingModel::Pbr&&
               mix.material!=materialIndex&&materialRole==0&&shadowRole!=2&&it.tint.w>=.99f&&
               !transparentItem(it.flags)&&it.mat->alpha==AlphaMode::Opaque){
                const auto& secondary=mats[size_t(mix.material)];
                if(secondary.alpha==AlphaMode::Opaque&&secondary.shading==ShadingModel::Pbr){
                    if(!mix.vertexAlpha&&mix.fraction>=1.f){
                        it.mat=&secondary;it.materialIndex=mix.material;
                    }else{
                        it.particleParams={it.mat->macro.tileMetresU/mix.cellMetres,it.mat->macro.tileMetresV/mix.cellMetres,
                            mix.vertexAlpha?-(1.f+mix.fraction):mix.fraction,std::bit_cast<float>(mix.seed)};
                        it.particleTraceEligible=it.gi==0&&it.morph<0&&!it.mat->shaderGraph&&!secondary.shaderGraph&&
                            dev_->maxFragmentTextureSlots()>=16;
                        it.particleSide=1;
                        modelItems_.push_back(it);
                        it.particleSide=2;it.mat=&secondary;it.materialIndex=mix.material;
                        it.inShadow=false;it.castShadow=false;
                    }
                }
            }
            modelItems_.push_back(it);
        };
        for (size_t i = 0; i < drawMesh.primitives.size(); ++i) {
            const auto& p = drawMesh.primitives[i];
            bool covered = false;
            for (const auto* batch : colourBatches)
                covered |= std::find(batch->parts.begin(), batch->parts.end(), i) != batch->parts.end();
            addItem(p, shadowBatch && p.shadowBatched ? 1 : 0,
                    covered ? 1 : 0,uint32_t(i));
        }
        for (const auto* batch : colourBatches) addItem(batch->primitive, 0, 2);
        if (shadowBatch) addItem(drawMesh.shadowBatch, 2);
        }
    }
    if (packetEligible) {
        // Crossfade blends depend continuously on camera pixels, so never
        // replay a stored packet across a transition. Frame falls back to
        // ordinary drawModel even if the last stable LOD had a packet.
        constexpr size_t kMaxPacketItems = 128;
        constexpr size_t kMaxPacketBytes = 64u * 1024u * 1024u;
        const size_t count = modelItems_.size() - packetStart;
        const size_t newBytes = count * sizeof(ModelItem) +
            (sharedMaterials ? 0 : mats.size() * (sizeof(Material) + sizeof(uint64_t))) +
            packetSelectedMeshes.size() * sizeof(int) +
            (d.nodeMaterial ? d.nodeMaterial->size() * sizeof(int) : 0);
        auto old = staticRenderPackets_.find(d.persistentId);
        const size_t replacedBytes = old == staticRenderPackets_.end()
            ? 0 : staticPacketBytes(old->second);
        if (!packetHasFade && count <= kMaxPacketItems &&
            newBytes <= kMaxPacketBytes &&
            newBytes <= kMaxPacketBytes - (staticRenderPacketBytes_ - replacedBytes)) {
            StaticPacketEntry& packet = staticRenderPackets_[d.persistentId];
            packet.draw = d;
            packet.draw.staticCache = nullptr;
            packet.draw.materials = nullptr; // don't retain caller-owned vector
            packet.draw.nodeMaterial = nullptr;
            packet.hasNodeMaterialOverride = d.nodeMaterial != nullptr;
            if (d.nodeMaterial)
                packet.nodeMaterialSnapshot = *d.nodeMaterial;
            else
                packet.nodeMaterialSnapshot.clear();
            packet.geometryRevision = m->geometryRevision;
            packet.materialRevision = m->materialRevision;
            packet.sharedMaterialSerial = sharedMaterials ? sharedMaterials->serial : 0;
            packet.vertexBuffer = m->vb.id;
            packet.indexBuffer = m->ib.id;
            packet.seen = staticRenderPacketEpoch_;
            packet.items.assign(modelItems_.begin() + packetStart, modelItems_.end());
            packet.selectedMeshes = std::move(packetSelectedMeshes);
            if (sharedMaterials) {
                // Fingerprints are shared across all objects with this owner.
                // Free prior unversioned snapshot allocations on migration;
                // clear() alone would retain capacity outside the 64 MiB cap.
                std::vector<uint64_t>().swap(packet.materialHashes);
                std::vector<Material>().swap(packet.materialsSnapshot);
            } else {
                packet.materialHashes = staticPacketMaterialHashes(*m, mats);
                packet.materialsSnapshot = mats;
            }
            staticRenderPacketBytes_ = staticRenderPacketBytes_ - replacedBytes +
                                       staticPacketBytes(packet);
            ++staticRenderPacketStats_.rebuilds;
        } else {
            ++staticRenderPacketStats_.declined;
            if (old != staticRenderPackets_.end()) {
                staticRenderPacketBytes_ -= replacedBytes;
                staticRenderPackets_.erase(old);
            }
        }
    }
}

Renderer3D::ModelViewProvenance Renderer3D::modelViewProvenance(
        const Model& source) const {
    ModelViewProvenance snapshot;
    snapshot.frameSerial=dev_?dev_->frameSerial():0;
    snapshot.complete=snapshot.frameSerial!=0;
    for(const auto& it:modelItems_) {
        if(it.model!=&source)continue;
        snapshot.hasModel=true;
        // Provenance is built from Renderer3D's own selected ModelItems,
        // after its actual per-node LOD/culling/material batching choices,
        // not from a duplicate simulation of those algorithms.
        const bool candidate=it.inView && it.tint.w>0.f &&
                             it.shadowRole!=2 && it.materialRole!=1;
        if(!candidate)continue;
        ModelViewPrimitive primitive;
        primitive.model=&source;
        primitive.nodeIndex=it.nodeIndex;
        primitive.meshIndex=it.meshIndex;
        primitive.drawInvocation=it.drawInvocation;
        primitive.primitiveIndex=it.primitiveIndex;
        primitive.firstIndex=it.firstIndex;
        primitive.indexCount=it.indexCount;
        primitive.vertexOverride=it.vertexOverride;
        primitive.vertexOverrideCount=it.vertexOverrideCount;
        primitive.visible=it.inView;
        primitive.colourCandidate=candidate;
        primitive.gpuLodConditional=it.gpuLodAvailable;
        primitive.lodFade=it.lodThreshold<1.f || it.lodInvert;
        primitive.alternativeMeshLod=
            it.nodeIndex>=source.nodes.size() ||
            source.nodes[it.nodeIndex].mesh!=int(it.meshIndex);
        primitive.batched=it.materialRole!=0 ||
                          it.primitiveIndex==UINT32_MAX;
        primitive.skinning=it.joints>=0;
        primitive.baked=it.baked;
        primitive.shaderVertexOffset=it.displacedVertexSource;
        primitive.translucent=alphaBlended(it.mat->alpha) ||
            it.mat->transparent || it.tint.w<0.99f ||
            transparentItem(it.flags);
        primitive.customGpuStream=it.vertexOverride.valid();
        fillModelMaskProvenance(primitive,*it.model,*it.mat);
        primitive.world=it.world;
        if(primitive.gpuLodConditional || primitive.lodFade ||
           primitive.alternativeMeshLod || primitive.batched ||
           primitive.shaderVertexOffset || primitive.baked ||
           primitive.translucent)
            snapshot.complete=false;
        snapshot.primitives.push_back(primitive);
    }
    if(snapshot.primitives.empty())snapshot.complete=false;
    return snapshot;
}

Renderer3D::ModelSubmissionProvenance Renderer3D::modelSubmissionProvenance(
        const Model& source) const {
    ModelSubmissionProvenance result;
    result.frameSerial=dev_?dev_->frameSerial():0;
    bool tracked=false;
    for(std::size_t i=0;i<trackedModelCount_;++i)
        tracked |= trackedModels_[i]==&source;
    if(!tracked || !result.frameSerial)return result;
    result.mainPassEncoded=modelSubmissionMainEncoded_;
    result.truncated=modelSubmissionTruncated_;
    for(const auto& command:modelSubmitted_)
        if(command.source.model==&source)
            result.commands.push_back(command);
    return result;
}

void Renderer3D::recordModelSubmission(
        const ModelItem& it,int phase,ModelSubmissionKind kind,
        gfx::PipelineHandle pipeline) {
    bool tracked=false;
    for(std::size_t i=0;i<trackedModelCount_;++i)
        tracked |= trackedModels_[i]==it.model;
    if(!tracked || !geometryMainView_ ||
       (phase!=1 && phase!=2 && phase!=4))return;
    if(modelSubmitted_.size()>=4096u) {
        modelSubmissionTruncated_=true;
        return;
    }
    ModelSubmittedPrimitive out;
    auto& p=out.source;
    p.model=it.model;
    p.nodeIndex=it.nodeIndex;
    p.meshIndex=it.meshIndex;
    p.primitiveIndex=it.primitiveIndex;
    p.drawInvocation=it.drawInvocation;
    p.firstIndex=it.firstIndex;
    p.indexCount=it.indexCount;
    p.vertexOverride=it.vertexOverride;
    p.vertexOverrideCount=it.vertexOverrideCount;
    p.visible=it.inView;
    p.colourCandidate=phase==1 && it.inView;
    p.gpuLodConditional=it.gpuLodAvailable;
    p.lodFade=it.lodThreshold<1.f || it.lodInvert;
    p.alternativeMeshLod=
        it.nodeIndex>=it.model->nodes.size() ||
        it.model->nodes[it.nodeIndex].mesh!=int(it.meshIndex);
    p.batched=it.materialRole!=0 || it.primitiveIndex==UINT32_MAX;
    p.skinning=it.joints>=0;
    p.baked=it.baked;
    p.shaderVertexOffset=it.displacedVertexSource;
    p.translucent=alphaBlended(it.mat->alpha) ||
        it.mat->transparent || it.tint.w<0.99f ||
        transparentItem(it.flags);
    p.customGpuStream=it.vertexOverride.valid();
    fillModelMaskProvenance(p,*it.model,*it.mat);
    p.world=it.world;
    out.phase=uint8_t(phase);
    out.kind=kind;
    out.pipeline=pipeline;
    modelSubmitted_.push_back(std::move(out));
}

void Renderer3D::packModelInstance(const ModelItem& x, int phase,
                                   const float4& callColour, float* d,
                                   uint32_t instanceMaterial) const {
    const bool colourDraw = drawCallDebug_ && geometryMainView_ && (phase == 1 || phase == 2);
    const bool lodColour = studioDebugMode_ == kStudioDebugLodLevels && geometryMainView_ && (phase == 1 || phase == 2);
    const float3 lodRgb = lodColour ? lodDebugColor(x.lodTintLevel) : float3{1, 1, 1};
    std::memcpy(d, x.world.m, 16 * sizeof(float));
    d[16] = colourDraw ? callColour.x : lodColour ? lodRgb.x : x.tint.x;
    d[17] = colourDraw ? callColour.y : lodColour ? lodRgb.y : x.tint.y;
    d[18] = colourDraw ? callColour.z : lodColour ? lodRgb.z : x.tint.z;
    d[19] = phase == 0 && (x.flags & kDrawKeepShadow) ? 1.f : x.tint.w;
    if (phase == 3) {
        d[20] = x.outline.x; d[21] = x.outline.y;
        d[22] = x.outline.z; d[23] = 0;
    } else {
        d[20] = x.team.x; d[21] = x.team.y;
        d[22] = x.team.z; d[23] = x.flash;
    }
    d[24] = (x.mat->receiveShadow && !(x.flags & kDrawNoReceiveShadow)) ? 1.0f : 0.0f;
    d[25] = x.dissolve;
    d[26] = selectionMaskPass_ && phase == 3 ? 0.0f : x.outline.w;
    d[27] = phase == 3 ? 0.0f : x.teamGlow;
    d[28] = x.anim.x; d[29] = x.anim.y;
    d[30] = x.anim.z; d[31] = x.anim.w;
    d[32] = x.lodThreshold;
    d[33] = x.lodInvert ? 1.0f : 0.0f;
    // Two spare floats in the existing 144-byte Inst slot (vec4 lod).
    // Per-instance palette mode uses z; normal LOD and GI keep xy/anim.
    d[34] = float(aoMotionRasterPass_&&phase==1&&x.opaqueAoMotionRow&&!x.paletteMaterials ? x.opaqueAoMotionRow : instanceMaterial);
    d[35] = float(x.flashColor); // RGB8 + 1 is exactly representable in float32.
}

bool Renderer3D::canBindMacroTileCustom(const macro::SelectedOpaqueCommand& command)const {
    return command.kind==macro::SelectedOpaqueKind::CustomOpaque&&
        macro::validSelectedOpaqueCommand(command)&&command.sourceSlot<customOpaque_.size()&&
        bool(customOpaque_[command.sourceSlot].selected)&&bool(customOpaque_[command.sourceSlot].bind);
}

#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
bool Renderer3D::bindMarkupOpaqueModel(const macro::SelectedOpaqueCommand& command,std::uint32_t token) {
    // Reuse the native-centre PBR metadata permutation at identity crop.
    // No rerun of game/view update or independent LOD/material selection.
    if(!dev_||!macroSelectedCommands_.complete()||command.macroMode>=2||
       command.surfaceRay||!canBindMacroTileModel(command))return false;
    macro::TileModelUniforms u;
    u.crop[0]=1.f;u.crop[1]=1.f;u.screen[2]=1.f;
    u.owner[0]=float(token&65535u);u.owner[1]=float(token>>16u);
    currentPipe_={};lastItem_=nullptr;
    uint8_t applied=0;
    const auto slot=command.sourceSlot;
    if(!drawModelBatch(&slot,1,1,false,false,false,&applied,&u,
        uint8_t(macro::TileModelPass::NativeCentre),command.macroMode)||applied!=command.macroMode){
        currentPipe_={};lastItem_=nullptr;return false;
    }
    const auto seed=ssrFrameSeed_;
    uploadFrameUniforms(false);ssrFrameSeed_=seed;bindShadowMap(0);
    currentPipe_={};lastItem_=nullptr;
    return dev_->gpuHealthy();
}
#endif

bool Renderer3D::canBindMacroTileModel(const macro::SelectedOpaqueCommand& command)const {
    if(!macro::validSelectedOpaqueCommand(command)||command.kind==macro::SelectedOpaqueKind::Mesh||
       command.kind==macro::SelectedOpaqueKind::CustomOpaque||
       (command.kind==macro::SelectedOpaqueKind::GpuIcb&&!command.icbSourceReplay)||command.instancePalette||
       command.sourceSlot>=modelItems_.size())return false;
    const auto& it=modelItems_[command.sourceSlot];
    // A replay must consume the exact graph source actually encoded by
    // the native opaque draw; a later baked choice is not interchangeable.
    if(command.surfaceRay&&(!dev_||!it.model||!it.mat||
       command.surfaceRay!=macro::residentSurfaceRayBinding(*dev_,*it.model,*it.mat)||
       command.surfaceRaySource->key!=command.surfaceRay->specialization))return false;
    if(command.surfaceRay){
        if(command.kind==macro::SelectedOpaqueKind::StrataIndirect){
            const auto& packet=it.gpuIndexed;
            if(!canSubmitStrataGpuPacket(it,packet,1)||command.gpuArguments!=packet.commands||
               command.gpuDrawCount!=packet.commandCapacity||command.gpuStride!=sizeof(gfx::DrawIndexedIndirectCommand)||
               macroStrataRayBound(it,packet)!=command.surfaceRayIndexBound)return false;
        }else if(command.kind==macro::SelectedOpaqueKind::GpuIcb){
            if(!dev_||gpuModelFrame_!=dev_->frameSerial()||command.sourceSlot>=gpuModelSlots_.size()||
               command.gpuArguments!=gpuModelCommands_.output(gpuModelFrame_,gpuModelSubmission_))return false;
            const uint32_t slot=gpuModelSlots_[command.sourceSlot];
            if(slot>=gpuModelRecords_.size()||command.gpuOffset!=size_t(slot)*sizeof(gfx::DrawIndexedIndirectCommand))return false;
            const auto& record=gpuModelRecords_[slot];
            if(!record.enabled||record.lodEnabled||record.command.indexCount!=command.surfaceRayIndexBound)return false;
            const auto group=std::find_if(gpuEncodedBatches_.begin(),gpuEncodedBatches_.end(),
                [&](const auto& g){return g.token==command.icbToken;});
            if(group==gpuEncodedBatches_.end()||command.instanceOrdinal>=group->items.size()||
               group->items[command.instanceOrdinal]!=command.sourceSlot||
               !macroIcbRayIndices(uint32_t(group-gpuEncodedBatches_.begin()),group->items))return false;
        }else if(command.cpu.indexCount!=it.indexCount||
                 command.cpu.firstIndex!=uint64_t(it.firstIndex)+it.model->gpuFirstIndex||
                 command.cpu.baseVertex!=int32_t(it.model->gpuBaseVertex))return false;
    }
    // Initial production binder is deliberately limited to exact built-in
    // rigid model PBR state. A missing ordinary blocker rejects the tile.
    return it.model&&it.mat&&it.prim&&it.rigid&&it.joints<0&&!it.baked&&it.morph<0&&
       !it.displacedVertexSource&&!it.vertexOverride.valid()&&!it.paletteMaterials&&
       !it.materialRole&&it.lodThreshold>=1.f&&!it.lodInvert&&!it.gi&&
       !it.mat->shaderGraph&&!subsurfaceShaderActive(*it.mat)&&!it.mat->transparent&&it.tint.w>=.99f&&
       !alphaBlended(it.mat->alpha)&&!transparentItem(it.flags)&&!(it.flags&kDrawActorReveal)&&
       command.vertex==it.model->vb&&command.index==it.model->ib;
}

bool Renderer3D::bindMacroTileModel(const macro::TileReplayContext& ctx,
        const macro::SelectedOpaqueCommand& command) {
    if(!dev_||!macroTileActiveViewEpoch_||ctx.key.viewEpoch!=macroTileActiveViewEpoch_||
       ctx.key.fence!=dev_->gpuSubmissionFence()||!ctx.key.valid()||
       ctx.key.viewportWidth!=uint32_t(sceneW_)||ctx.key.viewportHeight!=uint32_t(sceneH_)||
       !macroSelectedCommands_.complete()||!hdrFrame_||!dev_->gpuHealthy()||
       !macro::validSelectedOpaqueCommand(command))return false;
    if(command.kind==macro::SelectedOpaqueKind::CustomOpaque) {
        if(!canBindMacroTileCustom(command))return false;
        const auto& item=customOpaque_[command.sourceSlot];
        currentPipe_={};lastItem_=nullptr;
        const bool ok=item.bind(*dev_,ctx,command);
        currentPipe_={};lastItem_=nullptr;
        return ok&&dev_->gpuHealthy();
    }
    if(!canBindMacroTileModel(command))return false;
    const auto& it=modelItems_[command.sourceSlot];
    const bool native=ctx.phase==macro::TileReplayPhase::NativeCentre;
    const bool base=ctx.phase==macro::TileReplayPhase::Base;
    if(!native&&!base&&ctx.phase!=macro::TileReplayPhase::Candidate)return false;
    if(ctx.key.samplesPerAxis!=2&&ctx.key.samplesPerAxis!=4)return false;
    const uint32_t rate=native?1u:ctx.key.samplesPerAxis;
    macro::ScreenGrid grid;
    macro::ScreenTile tile;
    macro::ScreenTileRasterView raster;
    if(!macro::makeTileScreenGrid(ctx.key.viewportWidth,ctx.key.viewportHeight,rate,clipDepthZeroToOne(),grid)||
       !macro::makeScreenTile(grid.width,grid.height,ctx.key.tileId,rate,tile)||
       !macro::makeScreenTileRasterView(grid,tile,raster)||
       ctx.raster.tile.id!=tile.id||ctx.raster.tile.samplesPerAxis!=rate||
       ctx.raster.tile.x!=tile.x||ctx.raster.tile.y!=tile.y||
       ctx.raster.rasterWidth!=raster.rasterWidth||ctx.raster.rasterHeight!=raster.rasterHeight)return false;
    const auto backend=dev_->info().backend;
    if(backend!=gfx::Backend::Metal&&backend!=gfx::Backend::Vulkan)return false;
    macro::TileModelUniforms u;
    u.crop[0]=raster.scaleBias.x;u.crop[1]=raster.scaleBias.y;
    u.crop[2]=raster.scaleBias.z;u.crop[3]=raster.scaleBias.w;
    u.screen[0]=float(tile.x);
    u.screen[1]=float(backend==gfx::Backend::Metal?tile.y:grid.height-tile.y-tile.height);
    u.screen[2]=1.f/float(rate);
    u.owner[0]=float(command.owner&65535u);u.owner[1]=float(command.owner>>16u);
    u.owner[2]=command.macroMode>=2?1.f:0.f;
    const auto pass=native?macro::TileModelPass::NativeCentre:
        base?macro::TileModelPass::Base:macro::TileModelPass::Candidate;
    const int mode=base&&command.macroMode>=2?
        (macro::appearanceEnabled(it.mat->macro)?1:0):command.macroMode;
    // The existing binder uses the original full-view U1, including
    // projection, camera, lights, material textures and shadow map.
    // The crop is a separate U7, applied only at the vertex output.
    currentPipe_={};lastItem_=nullptr;
    uint8_t applied=0;
    const uint32_t slot=command.sourceSlot;
    const std::shared_ptr<const macro::SurfaceRayShaderSource> source=base?
        std::shared_ptr<const macro::SurfaceRayShaderSource>{}:command.surfaceRaySource;
    const uint32_t indices=command.surfaceRayIndexBound?command.surfaceRayIndexBound:command.cpu.indexCount;
    if(source&&!macroSurfaceRayBudget_.charge(raster.rasterWidth,raster.rasterHeight,indices))return false;
    if(!drawModelBatch(&slot,1,1,false,false,false,&applied,&u,uint8_t(pass),mode,nullptr,source)||
       applied!=mode){currentPipe_={};lastItem_=nullptr;return false;}
    if(source)++macroSurfaceRayBudget_.stats.replayBinds;
    const auto seed=ssrFrameSeed_;
    uploadFrameUniforms(false);ssrFrameSeed_=seed;
    bindShadowMap(0);
    currentPipe_={};lastItem_=nullptr;
    return dev_->gpuHealthy();
}

// Both the ordinary renderer and the optional native receiver transaction
// consume exactly the existing pass/pose/material/revision checked packet.
bool Renderer3D::canSubmitStrataGpuPacket(const ModelItem& strataItem,
        const GpuIndexedSelectionPacket& packet,int phase) const {
    if(!dev_||!packet.valid())return false;
    if(packet.spatialBatch){
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
        if(phase!=1||packet.pass!=GpuIndexedPass::MainOpaque||auxiliaryModelPass_||
           quality_!=ShadowQuality::Off||!packet.selector||!strataItem.model||
           packet.allowSpotShadow||packet.allowReflection)return false;
        const uint64_t first=uint64_t(strataItem.model->gpuFirstIndex)+packet.sourceFirstIndex;
        if(first>UINT32_MAX||!packet.selector->ownsSpatialBatchIndirect(*dev_,
            packet.commands,packet.metadata,packet.commandCapacity,packet.sourcePrimitive,
            packet.instanceToken,uint32_t(first),packet.sourceIndexCount,packet.sourceBaseVertex,
            packet.selectedWorld,packet.viewProjection,packet.viewWidth,packet.viewHeight))return false;
#else
        return false;
#endif
    }
    const bool correctMain=phase==1 && geometryMainView_ &&
        !auxiliaryModelPass_ &&
        packet.matchesView(GpuIndexedPass::MainOpaque,
                           viewProj_,sceneW_,sceneH_) &&
        (quality_==ShadowQuality::Off ||
         strataItem.gpuShadowIndexed.valid());
    const bool correctSun=phase==0 &&
        !auxiliaryModelPass_ && quality_!=ShadowQuality::Off &&
        packet.matchesView(GpuIndexedPass::SunShadow,
                           lightViewProj_,shadowSize_,shadowSize_) &&
        strataItem.castShadow &&
        !(strataItem.flags&(kDrawNoCastShadow|kDrawUnlit));
    const bool correctSpot=phase==0 &&
        auxiliaryModelPass_ &&
        packet.matchesView(GpuIndexedPass::SpotShadow,
            lightViewProj_,geometryShadowSize_,geometryShadowSize_) &&
        strataItem.castShadow &&
        !(strataItem.flags&(kDrawNoCastShadow|kDrawUnlit));
    const bool correctReflection=phase==1 &&
        auxiliaryModelPass_ && !geometryMainView_ &&
        packet.matchesView(GpuIndexedPass::PlanarReflection,
            viewProj_,sceneW_,sceneH_);
    return (correctMain || correctSun ||
                         correctSpot || correctReflection) &&
        !drawCallDebug_ &&
        dev_->info().backend==gfx::Backend::Vulkan &&
        dev_->supportsMultiDrawIndirect() && dev_->gpuHealthy() &&
        dev_->frameSerial()==packet.frameSerial &&
        !gpuModelCommandsReady_ &&
        packet.sourceIndexCount>0 &&
        strataItem.model && strataItem.prim && strataItem.mat &&
        strataItem.model->vb==packet.vertex &&
        strataItem.model->ib==packet.index &&
        strataItem.model->geometryRevision==packet.geometryRevision &&
        strataItem.model->materialRevision==packet.materialRevision &&
        packet.sourceBaseVertex>=0 &&
        strataItem.model->gpuBaseVertex==uint32_t(packet.sourceBaseVertex) &&
        strataItem.firstIndex==packet.sourceFirstIndex &&
        strataItem.indexCount==packet.sourceIndexCount &&
        strataItem.model->geometryPoolPage &&
        !strataItem.model->geometry &&
        strataItem.model->meshes.size()==1 &&
        !strataItem.model->materials.empty() &&
        strataItem.model->nodes.size()==1 &&
        packet.sourceMesh==0 &&
        packet.sourcePrimitive<
            strataItem.model->meshes[0].primitives.size() &&
        strataItem.model->meshes[0].primitives.size()<=16 &&
        strataItem.prim==&strataItem.model->meshes[0].primitives[
            packet.sourcePrimitive] &&
        packet.expectedMaterial<
            strataItem.model->materials.size() &&
        strataItem.mat==&strataItem.model->materials[
            packet.expectedMaterial] &&
        strataItem.rigid && strataItem.joints<0 &&
        strataItem.morph<0 && !strataItem.baked &&
        !strataItem.mat->shaderGraph &&
        strataItem.mat->alpha==AlphaMode::Opaque &&
        !strataItem.mat->transparent &&
        strataItem.gi==0 && !strataItem.materialRole &&
        strataItem.shadowRole!=2 && !strataItem.paletteMaterials &&
        strataItem.lodThreshold>=1.f && !strataItem.lodInvert &&
        strataItem.tint.w>=.99f &&
        strataItem.dissolve<=0.f &&
        (strataItem.flags&kDrawStatic)!=0 &&
        !transparentItem(strataItem.flags) &&
        strataItem.outline.w==0.f &&
        std::memcmp(strataItem.world.m,
                    packet.selectedWorld.m,
                    sizeof(packet.selectedWorld.m))==0;
}

uint32_t Renderer3D::macroStrataRayBound(const ModelItem& item,const GpuIndexedSelectionPacket& packet)const{
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    if(!dev_||!item.model||!packet.selector||!packet.metadata.valid()||!packet.valid())return 0;
    const uint64_t first=uint64_t(item.model->gpuFirstIndex)+packet.sourceFirstIndex;
    if(first>UINT32_MAX)return 0;
    return packet.selector->boundedRasterIndices(*dev_,packet.commands,packet.metadata,
        packet.commandCapacity,packet.sourcePrimitive,packet.instanceToken,uint32_t(first),
        packet.sourceIndexCount,packet.sourceBaseVertex);
#else
    (void)item;(void)packet;return 0;
#endif
}

// Separate opt-in for existing homogeneous GPU-authored ICB. Do not
// silently move other material/LOD/graph routes into the fused permutation.
bool Renderer3D::macroGpuIcbMaterialEligible(const ModelItem& it) const {
    const char* flag=std::getenv("AIVERSE_MACRO_GPU_ICB");
    if(!flag||std::strcmp(flag,"1")!=0||!dev_||
       dev_->info().backend!=gfx::Backend::Metal||!dev_->supportsGpuEncodedIcb()||
       dynamicGiAtlas_.valid()||modelEnvironment_.valid()||
       reflectionProbesBound()||!it.model||!it.mat||!it.prim||!it.rigid||
       it.model->geometry||it.geometry.occlusion||it.gpuIndexed.valid()||it.gpuLodAvailable||
       it.nodeIndex>=it.model->nodes.size()||it.model->nodes[it.nodeIndex].mesh!=int(it.meshIndex)||
       it.joints>=0||it.morph>=0||it.baked||it.gi||it.vertexOverride.valid()||
       it.displacedVertexSource||it.materialRole||it.shadowRole||it.paletteMaterials||
       it.lodThreshold<1.f||it.lodInvert||it.tint.w<.99f||it.dissolve>0.f||
       (it.flags&(kDrawTransparent|kDrawFadeDepth|kDrawActorReveal))||
       it.mat->shaderGraph||it.mat->alpha!=AlphaMode::Opaque||it.mat->transparent||
       it.mat->shading!=ShadingModel::Pbr||subsurfaceShaderActive(*it.mat)||
       matQuality_==MaterialQuality::Low||it.mat->normalTex<0||
       !resolvedMaterialTexture(*it.model,*it.mat,&Material::normalTex).valid()||
       !macro::fusedMacroMaterialEnabled(*it.mat))return false;
    ModelVirtualTextureBinding vt;
    if(resolveModelVirtualTexture(*it.model,*it.mat,vt))return false;
    return macro::appearanceEnabled(it.mat->macro)||macro::analyticSurfaceEnabled(it.mat->macro)||
        (dev_->maxFragmentTextureSlots()>=macro::heightReliefTextureSlots&&
         macro::residentHeightReliefTexture(*dev_,*it.model,*it.mat).valid());
}

// Conservative subset of the existing GPU ICB submission contract.
// The original group, token, resource snapshot and source records agree;
// native receiver admission also requires the bounded exact owner mask.
bool Renderer3D::canSubmitHomogeneousGpuIcbGroup(uint32_t ordinal,
        std::span<const uint32_t> members,bool requireReceiverOwners)const{
    if(!dev_||dev_->info().backend!=gfx::Backend::Metal||!dev_->gpuHealthy()||
       !dev_->supportsGpuEncodedIcb()||!gpuModelCommandsReady_||
       gpuModelFrame_!=dev_->frameSerial()||ordinal>=gpuEncodedBatches_.size()||
       members.size()<2||members.size()>instanceLimit_||
       (requireReceiverOwners&&members.size()>macro::maxTemporalReceiverSources))return false;
    const auto& group=gpuEncodedBatches_[ordinal];
    if(!group.token||(requireReceiverOwners&&!group.macroReceiverOwnerMask)||
       group.items.size()!=members.size()||
       !std::equal(group.items.begin(),group.items.end(),members.begin())||
       group.perCommandPbr||group.perCommandVt||group.usesVirtualTexture||
       group.shaderGraph||group.alphaCoverage.valid()||
       !group.materialResources.valid()||members.front()>=modelItems_.size())return false;
    const auto& first=modelItems_[members.front()];
    if(!first.model||!first.mat)return false;
    uint32_t mask=0;
    const auto arguments=gpuModelCommands_.output(gpuModelFrame_,gpuModelSubmission_);
    if(group.fusedMacro&&(first.model->geometryRevision!=group.macroGeometryRevision||
       first.model->materialRevision!=group.macroMaterialRevision))return false;
    for(uint32_t slot:members){
        if(slot>=modelItems_.size()||slot>=gpuModelSlots_.size())return false;
        if(requireReceiverOwners){
            if(slot>=macro::maxTemporalReceiverSources)return false;
            const uint32_t bit=uint32_t(1)<<slot;
            if(mask&bit)return false;mask|=bit;
        }
        const auto& item=modelItems_[slot];
        if(!item.model||!item.mat||item.model!=first.model||item.flags!=first.flags||
           !item.inView||!item.rigid||item.gpuIndexed.valid()||item.gpuLodAvailable||
           item.mat->alpha!=AlphaMode::Opaque||item.mat->transparent||item.mat->shaderGraph||
           macro::fusedMacroMaterialEnabled(*item.mat)!=group.fusedMacro||item.vertexOverride.valid()||
           item.displacedVertexSource||item.materialRole||item.shadowRole||item.paletteMaterials||
           !equivalentGpuMaterial(*first.model,*first.mat,*item.model,*item.mat))return false;
        if(group.fusedMacro&&(!macroGpuIcbMaterialEligible(item)||
           !equivalentGpuMaterial(*first.model,group.pbrPipelineSnapshot,*item.model,*item.mat)||
           resolvedMaterialTexture(*item.model,*item.mat,&Material::normalTex)!=group.macroNormalTexture||
           macro::residentHeightReliefTexture(*dev_,*item.model,*item.mat)!=group.macroHeightTexture))return false;
        ModelVirtualTextureBinding liveVt;
        if(resolveModelVirtualTexture(*item.model,*item.mat,liveVt))return false;
        GpuMaterialResourceBinding live{};
        if(!gpuMaterialResources_.matches(group.materialResources,live))return false;
        const uint32_t source=gpuModelSlots_[slot];
        if(source>=gpuModelRecords_.size())return false;
        const auto& record=gpuModelRecords_[source];
        if(!record.enabled||record.lodEnabled||
           std::memcmp(record.world,item.world.m,sizeof(record.world))!=0||
           record.command.indexCount!=item.indexCount||
           record.command.firstIndex!=item.firstIndex+item.model->gpuFirstIndex||
           record.command.baseVertex!=int32_t(item.model->gpuBaseVertex))return false;
        gfx::BufferInfo vb{},ib{},args{};
        const uint64_t byteOffset=uint64_t(source)*sizeof(gfx::DrawIndexedIndirectCommand);
        if(!dev_->bufferInfo(item.model->vb,vb)||!dev_->bufferInfo(item.model->ib,ib)||
           !dev_->bufferInfo(arguments,args)||byteOffset>args.logicalBytes||
           sizeof(gfx::DrawIndexedIndirectCommand)>args.logicalBytes-byteOffset||
           !macro::validIcbSourceCommand(record.command,ib.logicalBytes,vb.logicalBytes,sizeof(ModelVertex)))return false;
    }
    return !requireReceiverOwners||mask==group.macroReceiverOwnerMask;
}

// The pre-existing homogeneous GPU ICB contract proves fixed source
// commands and no LOD alternative. The optional graph route must also
// match the frozen leader source and bound every potentially visible member.
uint64_t Renderer3D::macroIcbRayIndices(uint32_t ordinal,std::span<const uint32_t> members)const{
    if(ordinal>=gpuEncodedBatches_.size()||members.size()>macro::maxSurfaceRayRasterDraws)return 0;
    const auto& group=gpuEncodedBatches_[ordinal];
    // Avoid re-running the homogeneous GPU contract for ordinary groups.
    if(!group.fusedMacro||!group.pbrPipelineSnapshot.macroSurfaceRay||
       !canSubmitHomogeneousGpuIcbGroup(ordinal,members,false))return 0;
    const auto& leader=modelItems_[members.front()];
    const auto first=macro::residentSurfaceRayBinding(*dev_,*leader.model,*leader.mat);
    if(!first||first!=group.pbrPipelineSnapshot.macroSurfaceRay)return 0;
    uint64_t total=0;
    for(uint32_t member:members){
        const auto& item=modelItems_[member];
        const auto binding=macro::residentSurfaceRayBinding(*dev_,*item.model,*item.mat);
        const auto& record=gpuModelRecords_[gpuModelSlots_[member]];
        if(!binding||binding->specialization!=first->specialization||
           !record.command.indexCount||record.command.indexCount%3u)return 0;
        total+=record.command.indexCount;
    }
    return total;
}

bool Renderer3D::macroPortableReceiverCandidate(const ModelItem& it) const {
    if(!dev_||!macro::surfaceRayStrataTemporalOptIn()||!it.model||!it.mat||!it.prim||
       !it.model->hasPortableImageAlias()||!it.macroReceiverPersistentId||it.motionPersistentId||
       it.gpuIndexed.valid()||it.gpuLodAvailable||!it.rigid||
       it.firstIndex!=it.prim->firstIndex||it.indexCount!=it.prim->indexCount||
       uint64_t(it.firstIndex)+it.model->gpuFirstIndex>UINT32_MAX||it.model->gpuBaseVertex>INT32_MAX)return false;
    const auto& catalog=it.model->macroSurfaceRayStrataAliasCatalog;
    return catalog&&catalog->liveDraw(*dev_,*it.model,*it.mat,it.meshIndex,it.primitiveIndex,
        it.firstIndex,it.indexCount,it.model->vb,it.model->ib,it.firstIndex+it.model->gpuFirstIndex,
        int32_t(it.model->gpuBaseVertex));
}

bool Renderer3D::makeMacroTemporalReceiverSource(const macro::SelectedOpaqueCommand& cmd,
        macro::TemporalReceiverSource& source,bool allowFrameLocal) const {
    const bool strata=cmd.kind==macro::SelectedOpaqueKind::StrataIndirect;
    const bool icb=cmd.kind==macro::SelectedOpaqueKind::GpuIcb;
    if(!macro::validSelectedOpaqueCommand(cmd)||cmd.kind==macro::SelectedOpaqueKind::Mesh||
       (cmd.gpuSelected()&&((!strata&&!icb)||!allowFrameLocal))||
       cmd.instancePalette||!canBindMacroTileModel(cmd))return false;
    const auto& it=modelItems_[cmd.sourceSlot];
    const bool portable=it.model->hasPortableImageAlias();
    const bool portableReplay=portable&&!allowFrameLocal&&!cmd.gpuSelected()&&
        macroPortableReceiverCandidate(it)&&cmd.cpu.indexCount==it.indexCount&&
        cmd.cpu.firstIndex==uint64_t(it.firstIndex)+it.model->gpuFirstIndex&&
        cmd.cpu.baseVertex==int32_t(it.model->gpuBaseVertex);
    if(portable){
        const auto proof=it.model->portableImageAliasProof.lock();
        const auto* original=proof?proof->source(dev_):nullptr;
        if((!allowFrameLocal&&!portableReplay)||!original||it.model->geometryRevision!=original->geometryRevision||
           it.model->materialRevision!=original->materialRevision||it.model->vb!=original->vb)return false;
    }
    // Only the actual certified CPU selected draw may get persistent
    // graph identity. Uncertified neighbours are exact current-only
    // occluders; MRT/ICB/GPU-selected and other aliases keep old policy.
    std::shared_ptr<const macro::SurfaceRayTrianglePatch> portablePatch;
    if(portableReplay&&cmd.surfaceRay&&macroSurfaceRayTemporal_&&macroSurfaceRayHistory_&&!cam_.obliqueClip)
        portablePatch=macro::selectedSurfaceRayStrataPatch(*dev_,*it.model,*it.mat,
            it.meshIndex,it.primitiveIndex,it.firstIndex,it.indexCount,cmd.vertex,cmd.index,
            cmd.cpu.firstIndex,cmd.cpu.baseVertex);
    const bool pairedPortable=bool(portablePatch);
    const bool frameLocal=strata||icb||(portable?!pairedPortable:!it.motionPersistentId);
    if(!it.inView||(frameLocal&&!allowFrameLocal&&!portableReplay)||it.motionNodeIndex<0||it.outline.w!=0.f||
       it.dissolve>0.f||it.mat->alpha!=AlphaMode::Opaque||
       !macro::rigidTemporalTransform(it.world))return false;
    if(strata){
        const auto& packet=it.gpuIndexed;
        if(!canSubmitStrataGpuPacket(it,packet,1)||!packet.metadata.valid()||!packet.selector||
           !packet.instanceToken||cmd.gpuArguments!=packet.commands||cmd.gpuOffset||
           cmd.gpuDrawCount!=packet.commandCapacity||
           cmd.gpuStride!=sizeof(gfx::DrawIndexedIndirectCommand))return false;
    }
    // Alias addresses, selected ordinals and physical index offsets may
    // change with neighbouring LODs. Pin the exact immutable node patch
    // in the proof; its namespace cannot be recycled while history lives.
    if(pairedPortable)source.key={it.macroReceiverPersistentId,
        uint64_t(reinterpret_cast<uintptr_t>(portablePatch.get())),uint32_t(it.motionNodeIndex),
        portablePatch->mesh,portablePatch->primitive,portablePatch->firstIndex,portablePatch->indexCount,false,true};
    else source.key={frameLocal?uint64_t(cmd.owner):it.motionPersistentId,
        uint64_t(reinterpret_cast<uintptr_t>(it.model)),uint32_t(it.motionNodeIndex),
        it.meshIndex,it.primitiveIndex,it.firstIndex,it.indexCount,frameLocal};
    source.owner=cmd.owner;source.mode=cmd.macroMode;source.world=it.world;
    source.graphCurrentOnly=bool(cmd.surfaceRay);
    source.historyEligible=!frameLocal&&!source.graphCurrentOnly;
    const float2 graphJitterUv{cam_.jitter.x*.5f,cam_.jitter.y*.5f};
    const char* graphPointFlag=std::getenv("AIVERSE_MACRO_SURFACE_RAY_POINT_HISTORY");
    const char* graphJitterFlag=std::getenv("AIVERSE_MACRO_SURFACE_RAY_JITTER_HISTORY");
    const bool nativeGraphJitter=graphPointFlag&&std::strcmp(graphPointFlag,"1")==0&&
        graphJitterFlag&&std::strcmp(graphJitterFlag,"1")==0&&
        macro::validSurfaceRayNativeJitter(graphJitterUv,macroSurfaceRayWidth_,macroSurfaceRayHeight_);
    if(source.graphCurrentOnly&&macroSurfaceRayTemporal_&&macroSurfaceRayHistory_&&!frameLocal&&
       !cmd.gpuSelected()&&!cam_.obliqueClip&&
       ((cam_.jitter.x==0.f&&cam_.jitter.y==0.f)||nativeGraphJitter)){
        // Pin the ACTUAL checked immutable program and chart generation;
        // no history may infer graph identity from a baked-material hash.
        macro::SurfaceRayHistoryProof proof;
        proof.generation=cmd.surfaceRay;proof.projection=viewProj_;
        proof.featureMetres=cmd.surfaceRay->program.minFeature();
        proof.nativeJitterGrid=nativeGraphJitter;proof.jitterUv=graphJitterUv;
        const auto cameraView=cam_.view();
        proof.ray=cam_.ortho?normalize(float3{cameraView.at(2,0),cameraView.at(2,1),cameraView.at(2,2)}):camPos_;
        proof.vertex=cmd.vertex;proof.index=cmd.index;
        proof.geometryRevision=it.model->geometryRevision;proof.materialRevision=it.model->materialRevision;
        proof.firstIndex=cmd.cpu.firstIndex;proof.indexCount=cmd.cpu.indexCount;proof.baseVertex=cmd.cpu.baseVertex;
        proof.width=macroSurfaceRayWidth_;proof.height=macroSurfaceRayHeight_;
        proof.orthographic=cam_.ortho;proof.zeroToOne=clipDepthZeroToOne();
        if(pairedPortable){
            proof.strataPairedOnly=true;proof.trianglePatch=portablePatch;
            proof.planarProgram=std::shared_ptr<const macro::SurfaceRayProgram>(cmd.surfaceRay,&cmd.surfaceRay->program);
        }
        if(macro::validSurfaceRayHistoryProof(proof)){
            if(!portable){
                proof.planarChart=macro::selectedSurfaceRayPlanarChart(*it.model,*it.mat,
                    it.meshIndex,it.primitiveIndex,it.firstIndex,it.indexCount,cmd.vertex,cmd.index,
                    cmd.cpu.firstIndex,cmd.cpu.baseVertex);
                if(!proof.planarChart)proof.trianglePatch=macro::selectedSurfaceRayTrianglePatch(*it.model,*it.mat,
                    it.meshIndex,it.primitiveIndex,it.firstIndex,it.indexCount,cmd.vertex,cmd.index,
                    cmd.cpu.firstIndex,cmd.cpu.baseVertex);
                if(proof.planarChart||proof.trianglePatch)proof.planarProgram=std::shared_ptr<const macro::SurfaceRayProgram>(
                    cmd.surfaceRay,&cmd.surfaceRay->program);
            }
            source.graphHistory=std::move(proof);
        }
    }
    // A phase or proof failure cannot publish a persistent cluster key.
    // Keep an exact native current-only blocker instead.
    if(pairedPortable&&!source.graphHistory.strataPairedOnly){
        source.key={uint64_t(cmd.owner),uint64_t(reinterpret_cast<uintptr_t>(it.model)),
            uint32_t(it.motionNodeIndex),it.meshIndex,it.primitiveIndex,it.firstIndex,it.indexCount,true};
        source.historyEligible=false;
    }
    macro::TemporalMemberHash revision;
    if(source.graphCurrentOnly)revision.add(0x5355524647524159ull);
    revision.add(it.model->geometryRevision);revision.add(it.model->materialRevision);
    revision.add(cmd.vertex.id);
    if(source.graphHistory.strataPairedOnly){
        revision.add(0x5354524154415041ull);revision.add(source.key.firstIndex);
        revision.add(source.key.indexCount);revision.add(uint64_t(int64_t(cmd.cpu.baseVertex)));
    }else{
        revision.add(cmd.index.id);
    }
    if(strata){
        const auto& packet=it.gpuIndexed;
        revision.add(packet.metadata.id);revision.add(packet.sourceFirstIndex);
        revision.add(packet.sourceIndexCount);revision.add(uint64_t(int64_t(packet.sourceBaseVertex)));
    }else if(icb){
        // Diagnostic identity only; no mapping of GPU ICB across frames.
        revision.add(cmd.gpuArguments.id);revision.add(cmd.gpuOffset);
        revision.add(cmd.icbToken);revision.add(cmd.instanceOrdinal);
    }else if(!source.graphHistory.strataPairedOnly){
        revision.add(cmd.cpu.firstIndex);revision.add(cmd.cpu.indexCount);
        revision.add(uint64_t(int64_t(cmd.cpu.baseVertex)));
    }
    revision.add(gpuMaterialStateHash(*it.model,*it.mat));
    revision.add(it.flags);revision.add(it.flashColor);
    for(float value:{it.tint.x,it.tint.y,it.tint.z,it.tint.w,it.team.x,it.team.y,it.team.z,
                     it.flash,it.teamGlow,it.anim.x,it.anim.y,it.anim.z,it.anim.w})
        revision.addFloat(value);
    if(!revision.valid)return false;
    source.revision=revision.value;return true;
}

// Replace the original GPU ICB prefix and sorted direct/instanced/MDI/
// STRATA sequence. Every group retains its actual route and member order.
// GPU packets and ICB tokens are borrowed, never rebuilt or expanded.
// On a partial encode failure,
// discard the complete scene colour/depth transaction and let the existing
// renderer draw its ordinary pass. No partial source inventory is committed.
bool Renderer3D::renderMacroReceiverMrt(const gfx::PassDesc& mainPass,int w,int h,
        std::span<const uint32_t> sorted,std::span<const MacroReceiverBatch> batches) {
    if(!dev_||!post_||!dev_->gpuHealthy()||!macroSelectedCommands_.active()||
       macroSelectedCommands_.blockers()||!macroSelectedCommands_.commands().empty()||
       !macro::temporalReceiverBudget(w,h,sorted.size())||sorted.size()!=modelItems_.size()||
       batches.empty()||batches.size()>sorted.size()||
       dynamicGiAtlas_.valid()||modelEnvironment_.valid()||reflectionProbesBound()||
       rtReflectionsFrame_||surfaceGBufferPass_||!mainPass.clearColorEnabled||
       !mainPass.clearDepthEnabled||mainPass.clearDepth!=1.f)return false;
    gfx::TextureInfo colour{};
    if(!dev_->textureInfo(mainPass.colorTarget,colour)||colour.format!=gfx::PixelFormat::RGBA16F||
       colour.width!=w||colour.height!=h)return false;
    const auto savedError=modelError_;
    struct RestoreError {std::string& error;const std::string& saved;
        ~RestoreError(){error=saved;}} restoreError{modelError_,savedError};
    std::vector<macro::SelectedOpaqueCommand> commands;commands.reserve(sorted.size());
    std::vector<macro::TemporalReceiverSource> sources;sources.reserve(sorted.size());
    std::array<bool,macro::maxTemporalReceiverSources> seen{};
    // Validate the full inventory and rigid base ranges before examining
    // batch leaders. No native encoder has been touched yet.
    for(uint32_t slot:sorted){
        if(slot>=modelItems_.size()||seen[slot])return false;
        seen[slot]=true;const auto& it=modelItems_[slot];
        if(!it.model||!it.mat||!it.prim||!it.rigid||it.model->geometry||
           it.nodeIndex>=it.model->nodes.size()||it.model->nodes[it.nodeIndex].mesh!=int(it.meshIndex)||
           it.gpuLodAvailable||it.shadowRole||it.materialRole||
           it.joints>=0||it.baked||it.morph>=0||it.vertexOverride.valid()||
           it.displacedVertexSource||it.paletteMaterials||it.gi||
           it.lodThreshold<1.f||it.lodInvert||it.dissolve>0.f||it.mat->shaderGraph||
           it.mat->alpha!=AlphaMode::Opaque||it.mat->transparent||it.tint.w<.99f||
           transparentItem(it.flags)||(it.flags&kDrawActorReveal))return false;
    }
    // Each prepared batch owns its exact CPU command list until all encoding
    // completes; the list is local to this bounded view, never a new GPU owner.
    struct PreparedBatch {
        std::vector<gfx::DrawIndexedIndirectCommand> mdiCommands;
        uint64_t triangles=0;
        bool existingIndirectBuffer=false;
    };
    std::vector<PreparedBatch> prepared;prepared.reserve(batches.size());
    const bool allowFrameLocal=std::any_of(batches.begin(),batches.end(),
        [](const MacroReceiverBatch& batch){return batch.gpuStrata||batch.gpuIcbGroup!=UINT32_MAX;})||
        std::any_of(sorted.begin(),sorted.end(),[&](uint32_t slot){
            return modelItems_[slot].model->hasPortableImageAlias();
        });
    bool analytical=false,autoMacroInventory=false,hasMdi=false,hasStrata=false,hasIcb=false;
    size_t offset=0;
    for(const auto& batch:batches){
        const uint32_t count=batch.count;const bool cpuMdi=batch.cpuMdi,gpuStrata=batch.gpuStrata;
        const bool gpuIcb=batch.gpuIcbGroup!=UINT32_MAX;
        if(!count||count>sorted.size()-offset||
           (count>1&&((!cpuMdi&&!modelInstancingEnabled_)||count>instanceLimit_))||
           (cpuMdi&&(count<2||!modelMultiDrawEnabled_||!dev_->supportsMultiDrawIndirect()))||
           (gpuStrata&&(cpuMdi||gpuIcb||count!=1))||(gpuIcb&&cpuMdi))return false;
        if(gpuIcb){
            if(!canSubmitHomogeneousGpuIcbGroup(batch.gpuIcbGroup,sorted.subspan(offset,count),true))return false;
            hasIcb=true;
        }else if(gpuModelCommandsReady_){
            for(uint32_t n=0;n<count;++n){
                const auto slot=sorted[offset+n];
                if(slot<gpuModelSlots_.size()&&gpuModelSlots_[slot]!=UINT32_MAX)return false;
            }
        }
        // Never silently absorb a valid GPU packet into a CPU batch. The
        // old ordinary route is the only authority for ambiguous selection.
        for(uint32_t n=0;n<count;++n)
            if(modelItems_[sorted[offset+n]].gpuIndexed.valid()!=gpuStrata)return false;
        if(gpuStrata){
            const auto& it=modelItems_[sorted[offset]];
            if(!canSubmitStrataGpuPacket(it,it.gpuIndexed,1))return false;
            hasStrata=true;
        }
        auto& plan=prepared.emplace_back();
        size_t mdiRun=0;
        if(cpuMdi){
            hasMdi=true;
            plan.triangles=packModelIndirectCommands(sorted.data()+offset,count,plan.mdiCommands);
            if(plan.mdiCommands.empty())return false;
            uint32_t next=0;
            for(const auto& c:plan.mdiCommands){
                if(c.firstInstance!=next||!c.instanceCount||!c.indexCount||
                   c.firstInstance>count||c.instanceCount>count-c.firstInstance)return false;
                for(uint32_t n=0;n<c.instanceCount;++n){
                    const auto& it=modelItems_[sorted[offset+c.firstInstance+n]];
                    if(it.indexCount!=c.indexCount||it.firstIndex+it.model->gpuFirstIndex!=c.firstIndex||
                       int32_t(it.model->gpuBaseVertex)!=c.baseVertex)return false;
                    if(dev_->info().backend==gfx::Backend::Vulkan&&it.model->gpuBaseVertex&&
                       (!vulkanPooledMdiAddressingEnabled()||!it.model->geometryPoolPage||
                        !(it.flags&kDrawStatic)))return false;
                }
                next+=c.instanceCount;
            }
            if(next!=count)return false;
        }
        const auto& first=modelItems_[sorted[offset]];
        // The ordinary material-equivalent grouping was already chosen by
        // renderModels. Require exact shared geometry and addressing as an
        // additional certificate; never split, merge or reorder its batch.
        for(uint32_t n=1;n<count;++n){
            const auto& it=modelItems_[sorted[offset+n]];
            if(it.model!=first.model||it.flags!=first.flags||
               !equivalentGpuMaterial(*first.model,*first.mat,*it.model,*it.mat)||
               (!cpuMdi&&!gpuIcb&&(it.prim!=first.prim||it.firstIndex!=first.firstIndex||
                 it.indexCount!=first.indexCount)))return false;
        }
        // EXACT ordinary admission: one screen mask for the original
        // batch, never for a cropped tile or only its first instance.
        const auto* members=sorted.data()+offset;
        const auto screenDetail=macroBatchScreenDetail(members,count,1);
        const bool analyticBatch=macroBatchAnalyticEligible(members,count,1);
        uint8_t mode=0;
        auto ordinary=modelPipeline(first,1,count>1,gpuIcb,false,true,&mode,analyticBatch,0,-1,screenDetail);
        if(!ordinary.valid()||(gpuIcb&&!macro::gpuIcbScreenModeAllowed(
            gpuEncodedBatches_[batch.gpuIcbGroup].fusedMacro,macroAutoDetail_,screenDetail,mode)))return false;
        // Exact resident height handle must agree for every member, not
        // merely its material hash. Other permutations need no extra image.
        if(mode>=3){
            const auto height=macro::residentHeightReliefTexture(*dev_,*first.model,*first.mat);
            if(!height.valid())return false;
            for(uint32_t n=1;n<count;++n){
                const auto& it=modelItems_[sorted[offset+n]];
                if(macro::residentHeightReliefTexture(*dev_,*it.model,*it.mat)!=height)return false;
            }
        }
        uint8_t applied=0;
        const auto mrt=modelPipeline(first,1,count>1,gpuIcb,false,true,&applied,analyticBatch,
            uint8_t(macro::TileModelPass::NativeReceiver),mode);
        if(!mrt.valid()||applied!=mode)return false;
        const bool canonical=dev_->info().backend==gfx::Backend::Vulkan&&
            vulkanPooledMdiAddressingEnabled()&&first.model->geometryPoolPage&&(first.flags&kDrawStatic);
        for(uint32_t n=0;n<count;++n){
            const uint32_t slot=sorted[offset+n];
            macro::SelectedOpaqueCommand cmd;
            cmd.kind=gpuIcb?macro::SelectedOpaqueKind::GpuIcb:
                gpuStrata?macro::SelectedOpaqueKind::StrataIndirect:
                cpuMdi?macro::SelectedOpaqueKind::CpuMdi:
                canonical?macro::SelectedOpaqueKind::ModelCanonical:macro::SelectedOpaqueKind::ModelDirect;
            cmd.sourceSlot=slot;cmd.owner=macro::selectedOpaqueOwner(false,slot);
            cmd.pipeline=ordinary;cmd.vertex=first.model->vb;cmd.index=first.model->ib;
            cmd.macroMode=mode;
            if(gpuIcb){
                const auto& encodedGroup=gpuEncodedBatches_[batch.gpuIcbGroup];
                cmd.icbToken=encodedGroup.token;cmd.instanceOrdinal=n;
                const uint32_t source=gpuModelSlots_[slot];
                // Attach exact original per-source GPU argument for
                // provenance only; native submission executes the token.
                if(!macro::attachIcbSourceReplay(*dev_,cmd,
                    gpuModelCommands_.output(gpuModelFrame_,gpuModelSubmission_),source,
                    std::span<const gfx::DrawIndexedIndirectCommand>(&gpuModelRecords_[source].command,1),
                    sizeof(ModelVertex),encodedGroup.fusedMacro))return false;
            }else if(gpuStrata){
                const auto& packet=first.gpuIndexed;
                cmd.gpuArguments=packet.commands;cmd.gpuDrawCount=packet.commandCapacity;
                cmd.gpuStride=sizeof(gfx::DrawIndexedIndirectCommand);
            }else if(cpuMdi){
                const auto& mdiCommands=plan.mdiCommands;
                while(mdiRun<mdiCommands.size()&&n>=mdiCommands[mdiRun].firstInstance+
                      mdiCommands[mdiRun].instanceCount)++mdiRun;
                if(mdiRun>=mdiCommands.size()||n<mdiCommands[mdiRun].firstInstance)return false;
                cmd.cpu=mdiCommands[mdiRun];cmd.instanceOrdinal=n-cmd.cpu.firstInstance;
            }else{
                cmd.cpu={first.indexCount,count,first.firstIndex+first.model->gpuFirstIndex,
                    int32_t(first.model->gpuBaseVertex),0};
                cmd.instanceOrdinal=n;
            }
            macro::TemporalReceiverSource source;
            if(!makeMacroTemporalReceiverSource(cmd,source,allowFrameLocal))return false;
            cmd.pipeline=mrt;
            commands.push_back(cmd);sources.push_back(source);
        }
        // A selected GPU cluster count is unknown until completion.
        if(gpuIcb){
            // Preserve the ordinary ICB counter convention: source-bound
            // triangles, not a readback of actually visible GPU commands.
            for(uint32_t n=0;n<count;++n)plan.triangles+=modelItems_[sorted[offset+n]].indexCount/3u;
        }else if(!cpuMdi&&!gpuStrata)plan.triangles=uint64_t(first.indexCount/3u)*count;
        analytical|=mode>=2;
        autoMacroInventory|=macroAutoDetail_&&macro::fusedMacroMaterialEnabled(*first.mat);
        offset+=count;
    }
    // Preserve the established fallback for MDI-enabled scenes without
    // any certified MDI group. Never pretend that those exercised MDI.
    uint64_t checkedDrawCost=0;
    // Keep an opted-in automatic view's receiver provenance through the
    // Base and colour-only retreat as well. A mode transition invalidates
    // only the changed mapping, not unrelated stable receiver history.
    if(offset!=sorted.size()||(!analytical&&!autoMacroInventory)||
       (gpuModelCommandsReady_&&!hasIcb)||
       (modelMultiDrawEnabled_&&!hasMdi&&!hasStrata&&!hasIcb)||
       !macro::validCompactReceiverTable(sources)||
       !macro::selectedOpaqueReplayCost(*dev_,commands,checkedDrawCost)||
       checkedDrawCost>macro::maxSelectedOpaqueReplayDraws)return false;
    const auto t=post_->macroReceiverNativeTargets(w,h,mainPass.depthTarget);
    if(!t.nativeMrt||!macro::validTemporalReceiverTargets(*dev_,t,mainPass.depthTarget,w,h)||
       t.metadata==mainPass.colorTarget)return false;
    // No earlier native opaque fragments exist: the caller certified an
    // empty ordinary mesh/custom/overlay inventory and a fresh clear.
    // Reuse the already cleared native attachments; only metadata clears.
    const auto seed=ssrFrameSeed_;
    auto restoreFrame=[&]{
        // Main pass already consumed one temporal seed. Encoder rebind
        // must not advance or change the original shading sequence.
        ssrFrameSeed_=seed-1;uploadFrameUniforms(false);ssrFrameSeed_=seed;
        bindShadowMap(0);
    };
    dev_->endPass();
    gfx::RenderTargetPassDesc pass;
    pass.colorCount=2;pass.colors[0].texture=mainPass.colorTarget;pass.colors[0].clear=false;
    pass.colors[1].texture=t.metadata; // zero packed tag = invalid/background
    pass.depth.texture=mainPass.depthTarget;pass.depth.clear=false;
    bool encoded=false;
    if(dev_->beginRenderTargets(pass)){
        dev_->setViewport({0,0,w,h});restoreFrame();
        dev_->pushGpuDebugGroup("MACRO native receiver MRT");
        // Unlike scratch replay, this is the original batched geometry
        // submission. The per-member inventory must not be re-expanded to
        // N single draws. Bind the original instance array once per batch.
        encoded=true;offset=0;
        for(size_t group=0;group<batches.size();++group){
            const uint32_t count=batches[group].count;
            const bool cpuMdi=batches[group].cpuMdi,gpuStrata=batches[group].gpuStrata;
            const bool gpuIcb=batches[group].gpuIcbGroup!=UINT32_MAX;
            auto& plan=prepared[group];const auto& mdiCommands=plan.mdiCommands;
            const auto& cmd=commands[offset];
            macro::TileModelUniforms u;
            u.owner[2]=cmd.macroMode>=2?1.f:0.f;
            currentPipe_={};lastItem_=nullptr;
            uint8_t applied=0;
            if(gpuIcb)dev_->setGpuIcbUniformBinding(true);
            const bool bound=drawModelBatch(sorted.data()+offset,count,1,false,gpuIcb,false,&applied,&u,
                uint8_t(macro::TileModelPass::NativeReceiver),cmd.macroMode)&&
                applied==cmd.macroMode&&currentPipe_==cmd.pipeline&&dev_->gpuHealthy();
            if(gpuIcb){
                encoded=bound&&canSubmitHomogeneousGpuIcbGroup(batches[group].gpuIcbGroup,
                    sorted.subspan(offset,count),true)&&dev_->executeGpuEncodedIndexedIcb(cmd.icbToken);
                dev_->setGpuIcbUniformBinding(false);
            }else if(!bound){encoded=false;break;}
            else if(gpuStrata){
                // Same GPU-authored guarded buffer and fixed capacity as
                // the ordinary main pass. No readback, rewrite or new cut.
                encoded=canSubmitStrataGpuPacket(modelItems_[cmd.sourceSlot],
                    modelItems_[cmd.sourceSlot].gpuIndexed,1)&&
                    dev_->drawIndexedIndirect(cmd.gpuArguments,cmd.gpuOffset,cmd.gpuDrawCount,cmd.gpuStride);
            }else if(cpuMdi){
                // Same CPU-authored ordered 20-byte command ABI and
                // snapshot-on-update lifetime as the ordinary MDI path.
                const size_t bytes=mdiCommands.size()*sizeof(mdiCommands[0]);
                plan.existingIndirectBuffer=indirectCommands_.valid();
                if(!plan.existingIndirectBuffer){
                    gfx::BufferDesc d;d.type=gfx::BufferType::Indirect;
                    d.usage=gfx::Usage::Dynamic;d.snapshotUpdates=true;d.discardOnUpdate=true;
                    d.size=bytes;d.data=mdiCommands.data();d.label="model indexed indirect commands";
                    indirectCommands_=dev_->createBuffer(d);
                }else dev_->updateBuffer(indirectCommands_,mdiCommands.data(),bytes);
                gfx::BufferInfo info{};
                encoded=indirectCommands_.valid()&&dev_->gpuHealthy()&&
                    dev_->bufferInfo(indirectCommands_,info)&&info.logicalBytes>=bytes&&
                    dev_->drawIndexedIndirect(indirectCommands_,0,uint32_t(mdiCommands.size()));
            }else encoded=dev_->drawIndexedChecked(cmd.cpu.indexCount,cmd.cpu.firstIndex,cmd.cpu.baseVertex,count,
                    cmd.kind==macro::SelectedOpaqueKind::ModelCanonical);
            if(!encoded||!dev_->gpuHealthy()){encoded=false;break;}
            offset+=count;
        }
        dev_->popGpuDebugGroup();dev_->endPass();
    }
    currentPipe_={};lastItem_=nullptr;
    auto resume=mainPass;
    if(encoded){resume.clearColorEnabled=false;resume.clearDepthEnabled=false;}
    // On any failure clear both actual native attachments, including any
    // prefix that was written. Ordinary renderModels continues unchanged.
    dev_->beginPass(resume);dev_->setViewport({0,0,w,h});restoreFrame();
    if(!encoded||!dev_->gpuHealthy())return false;
    // All checked draws succeeded; only now publish the actual inventory,
    // detail counters, provenance and metadata. No extra geometry replay.
    offset=0;
    for(size_t group=0;group<batches.size();++group){
        const uint32_t count=batches[group].count;
        const bool cpuMdi=batches[group].cpuMdi,gpuStrata=batches[group].gpuStrata;
        const bool gpuIcb=batches[group].gpuIcbGroup!=UINT32_MAX;
        const auto& plan=prepared[group];const auto& mdiCommands=plan.mdiCommands;
        for(uint32_t n=0;n<count;++n){
            const auto& cmd=commands[offset+n];
            const auto& item=modelItems_[cmd.sourceSlot];
            recordMacroSelectedModel(cmd.sourceSlot,1,cmd);
            noteMacroTileDemand(item,1,cmd.macroMode,gpuStrata||gpuIcb);
            if(!sources[offset+n].historyEligible&&macroTemporalTracking_){
                // If receiver resolve is unavailable, the global canonical
                // path must not treat a current-only source as a stable cut.
                macroTemporalStamp_.uncertain=true;
                macroTemporalIdentityStamp_.uncertain=true;
            }
            if(gpuIcb)gpuEncodedCovered_[cmd.sourceSlot]=1;
            recordModelSubmission(item,1,gpuIcb?ModelSubmissionKind::GpuIcb:
                gpuStrata?ModelSubmissionKind::GpuIndirect:
                cpuMdi?ModelSubmissionKind::IndexedIndirect:
                count==1?ModelSubmissionKind::Direct:ModelSubmissionKind::DirectInstanced,cmd.pipeline);
        }
        const uint64_t triangles=plan.triangles;
        modelStats_.triangles+=triangles;
        if(gpuIcb){
            ++gpuEncodedDrawCalls_;gpuEncodedCommands_+=count;
        }else if(gpuStrata){
            ++modelStats_.strataGpuCandidates;++modelStats_.strataGpuSubmitted;
        }else if(cpuMdi){
            ++modelStats_.multiDrawSubmissions;
            modelStats_.indirectCommands+=mdiCommands.size();
            modelStats_.mdiIndirectCommandBytes+=mdiCommands.size()*sizeof(mdiCommands[0]);
            if(plan.existingIndirectBuffer)++modelStats_.mdiIndirectPrefixOverwrites;
            for(const auto& c:mdiCommands)if(c.instanceCount>1){
                ++modelStats_.instancedDraws;modelStats_.drawnInstances+=c.instanceCount;
            }
        }else if(count>1){++modelStats_.instancedDraws;modelStats_.drawnInstances+=count;}
        ++drawCalls_;++profile_.draws[1];profile_.instances[1]+=count;
        profile_.triangles[1]+=triangles;
        offset+=count;
    }
    macroReceiverSources_=std::move(sources);
    macroReceiverFrame_={t,macroReceiverSources_,true};
    return true;
}

// Full native-centre metadata, using the existing tile shader with an
// identity crop and the exact selected commands. This first producer is
// deliberately restricted to rigid model-only opaque scenes; arbitrary
// Mesh, transparent/deformed, custom and GPU-selected paths are not proof.
void Renderer3D::replayMacroTemporalReceivers(PostProcess& post,const gfx::PassDesc& mainPass,int w,int h) {
    macroReceiverFrame_={};macroReceiverSources_.clear();
    if(!dev_||!dev_->gpuHealthy()||!dev_->supportsRenderTargetPasses()||
       !macroSelectedCommands_.complete()||dynamicGiAtlas_.valid()||modelEnvironment_.valid()||
       rtReflectionsFrame_||macroTemporalStamp_.uncertain)return;
    const auto commands=macroSelectedCommands_.commands();
    if(commands.size()!=modelItems_.size()||!macro::temporalReceiverBudget(w,h,commands.size()))return;
    std::array<bool,macro::maxTemporalReceiverSources> seen{};
    uint64_t graphIndices=0;uint32_t graphMembers=0;
    for(const auto& cmd:commands){
        if(!macro::validSelectedOpaqueCommand(cmd)||cmd.kind==macro::SelectedOpaqueKind::Mesh||
           cmd.gpuSelected()||cmd.instancePalette||cmd.sourceSlot>=modelItems_.size()||
           seen[cmd.sourceSlot]||!canBindMacroTileModel(cmd))return;
        macro::TemporalReceiverSource source;
        if(!makeMacroTemporalReceiverSource(cmd,source))return;
        if(cmd.surfaceRay){
            if(!cmd.cpu.indexCount||cmd.cpu.indexCount%3u||cmd.cpu.indexCount>UINT64_MAX-graphIndices)return;
            graphIndices+=cmd.cpu.indexCount;++graphMembers;
        }
        seen[cmd.sourceSlot]=true;
        macroReceiverSources_.push_back(source);
    }
    if(!macro::validCompactReceiverTable(macroReceiverSources_)||graphMembers!=macroTemporalStamp_.surfaceGraphMembers)return;
    if(!macroSurfaceRayBudget_.admitTemporalReceivers(uint64_t(w)*uint64_t(h),graphIndices,graphMembers))return;
    uint64_t cost=0;
    if(!macro::selectedOpaqueReplayCost(*dev_,commands,cost)||cost>macro::maxTemporalReceiverSources)return;
    const auto t=post.macroReceiverReplayTargets(w,h,mainPass.depthTarget);
    if(!macro::validTemporalReceiverTargets(*dev_,t,mainPass.depthTarget,w,h)||
       t.metadata==mainPass.colorTarget||t.scratchDepth==mainPass.colorTarget)return;
    // The main opaque encoder is open on entry. Only the borrowed replay
    // attachments are cleared. Resume scene colour/depth without clearing.
    const auto savedError=modelError_;
    dev_->endPass();
    gfx::RenderTargetPassDesc pass;
    pass.colorCount=1;pass.colors[0].texture=t.metadata;
    pass.colors[0].clearColor[0]=1.f;pass.colors[0].clearColor[3]=1.f;
    pass.depth.texture=t.scratchDepth;pass.clearDepth=1.f;
    bool encoded=false;
    if(dev_->beginRenderTargets(pass)){
        dev_->setViewport({0,0,w,h});
        macro::SelectedOpaqueReplayBudget budget{macro::maxTemporalReceiverSources,true};
        encoded=macro::replaySelectedOpaqueCommands(*dev_,commands,budget,
            [&](gfx::Device&,const macro::SelectedOpaqueCommand& cmd){
                macro::TileModelUniforms u;
                u.crop[0]=u.crop[1]=1.f;u.screen[2]=1.f;
                u.owner[0]=float(cmd.owner&65535u);u.owner[1]=float(cmd.owner>>16u);
                u.owner[2]=cmd.macroMode>=2?1.f:0.f;
                // U7.w is private to full native-centre temporal replay.
                // Tile replay leaves it zero, preserving its 1/2 metadata ABI.
                const auto* receiver=macro::temporalReceiverByOwner(macroReceiverSources_,cmd.owner);
                u.owner[3]=receiver&&receiver->graphHistory.generation?
                    (receiver->graphHistory.nativeJitterGrid?2.f:1.f):0.f;
                currentPipe_={};lastItem_=nullptr;
                uint8_t applied=0;const uint32_t slot=cmd.sourceSlot;
                if(cmd.surfaceRay&&!macroSurfaceRayBudget_.charge(uint32_t(w),uint32_t(h),cmd.cpu.indexCount))return false;
                if(!drawModelBatch(&slot,1,1,false,false,false,&applied,&u,
                        uint8_t(macro::TileModelPass::NativeCentre),cmd.macroMode,nullptr,cmd.surfaceRaySource)||
                        applied!=cmd.macroMode)return false;
                if(cmd.surfaceRay)++macroSurfaceRayBudget_.stats.temporalReceiverBinds;
                const auto seed=ssrFrameSeed_;
                uploadFrameUniforms(false);ssrFrameSeed_=seed;
                bindShadowMap(0);
                return dev_->gpuHealthy();
            });
        dev_->endPass();
    }
    currentPipe_={};lastItem_=nullptr;
    auto resume=mainPass;resume.clearColorEnabled=false;resume.clearDepthEnabled=false;
    dev_->beginPass(resume);dev_->setViewport({0,0,w,h});
    // Optional replay failure must not poison the native material route.
    // No incomplete metadata or source table may be published.
    modelError_=savedError;
    if(encoded&&dev_->gpuHealthy())
        macroReceiverFrame_={t,macroReceiverSources_,true};
}

void Renderer3D::recordMacroSelectedModel(uint32_t sourceSlot,int phase,
        macro::SelectedOpaqueCommand command) {
    if(phase!=1||!geometryMainView_||auxiliaryModelPass_||modelSubmissionMainEncoded_||
       !macroSelectedCommands_.active())return;
    if(sourceSlot>=modelItems_.size()){
        macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::InvalidCommand);return;
    }
    command.sourceSlot=sourceSlot;
    command.owner=macro::selectedOpaqueOwner(false,sourceSlot);
    // Graph pins originate only from the actual checked direct draw, never
    // from a subsequent material lookup or an indirect command estimate.
    macroSelectedCommands_.append(command);
}

void Renderer3D::noteMacroTileDemand(const ModelItem& item,int phase,uint8_t appliedMacro,bool gpuSelection,bool surfaceGraph) {
    // MACRO mode 1 only refines colour; it does not demand extra geometric
    // samples. Never record warmed pipelines, auxiliary views, or a later
    // SSR replay as another main-camera submission.
    if(phase!=1||!geometryMainView_||auxiliaryModelPass_||modelSubmissionMainEncoded_||
       !item.inView||!item.prim||!item.mat)return;
    const uint32_t tier=macro::logicalScreenDetail(appliedMacro);
    if(item.mat->macro.mode!=macro::MaterialMode::Off){
        ++macroDetailDraws_[tier];
        if(item.model==macroInspectedModel_ && size_t(item.materialIndex)<macroInspectedTiers_.size())
            ++macroInspectedTiers_[size_t(item.materialIndex)][tier];
        if(item.mat->macro.mode==macro::MaterialMode::Granular)++macroGranularDetailDraws_[tier];
        if(item.mat->shaderGraph==wind::windRigGraph())++macroWindDetailDraws_[tier];
        if(subsurfaceShaderActive(*item.mat)&&effectiveSubsurface(*item.mat).mode==SubsurfaceMode::Thin)
            ++macroThinDetailDraws_[tier];
    }
    // An ordinary colour-only GPU-selected occluder can still change
    // coverage of a MACRO receiver. Keep canonical fallback conservative
    // whenever the view armed an opaque receiver/geometry inventory.
    const bool portable=item.model&&item.model->hasPortableImageAlias();
    const bool portableReplay=macroTemporalTracking_&&!gpuSelection&&portable&&
        macroSelectedCommands_.active()&&macroPortableReceiverCandidate(item);
    if(portableReplay)macroPortableReplaySeen_=true;
    if(macroTemporalTracking_&&(gpuSelection||(portable&&!portableReplay))&&macroSelectedCommands_.active()){
        macroTemporalStamp_.uncertain=true;macroTemporalIdentityStamp_.uncertain=true;
    }
    if(macroTemporalTracking_&&tier>0){
        item.macroTemporalDepthEncoded|=tier>=2;
        macro::TemporalMemberHash signature;
        const auto* model=item.model;
        // Pointer value is one process-local namespace component only; no
        // pointer retained or dereferenced across frames. Revisions, buffer
        // generations/ranges, exact GPU material state, and world pose are
        // also recorded. Camera and command order do not enter this stamp.
        signature.add(reinterpret_cast<uintptr_t>(model));
        if(model){
            signature.add(model->geometryRevision);signature.add(model->materialRevision);
            signature.add(model->vb.id);signature.add(model->ib.id);
            signature.add(model->gpuFirstIndex);signature.add(model->gpuBaseVertex);
            signature.add(gpuMaterialStateHash(*model,*item.mat));
        }
        signature.add(appliedMacro);signature.add(item.motionPersistentId);
        if(surfaceGraph)signature.add(0x5355524647524159ull);
        signature.add(item.nodeIndex);signature.add(item.meshIndex);signature.add(item.primitiveIndex);
        signature.add(item.firstIndex);signature.add(item.indexCount);
        signature.add(item.flags);signature.add(item.vertexOverride.id);
        signature.add(item.flashColor);signature.add(item.gi);
        signature.add(uint64_t(int64_t(item.lmPage)));
        for(float value:{item.tint.x,item.tint.y,item.tint.z,item.tint.w,
                         item.team.x,item.team.y,item.team.z,item.flash,item.teamGlow,
                         item.dissolve,item.lodThreshold,item.anim.x,item.anim.y,item.anim.z,item.anim.w})
            signature.addFloat(value);
        signature.add(item.lodInvert);
        // Unknown GPU-selected LOD/frontier, deformation, overrides and
        // dynamic material palettes cannot certify previous microgeometry.
        const bool uncertain=gpuSelection||!model||(portable&&!portableReplay)||!item.rigid||item.joints>=0||
            item.baked||item.morph>=0||item.vertexOverride.valid()||item.displacedVertexSource||
            item.paletteMaterials||item.mat->shaderGraph||item.lodThreshold<1.f||item.lodInvert;
        // A separate pose-free identity is usable ONLY with complete
        // exclusive source coverage proof and a valid rigid transform.
        macroTemporalIdentityStamp_.append(signature,tier>=2,uncertain,surfaceGraph);
        for(float value:item.world.m)signature.addFloat(value);
        macroTemporalStamp_.append(signature,tier>=2,uncertain,surfaceGraph);
    }
    if(tier<2||!macroTileDemandCollector_.active())return;
    const uint32_t rate=tier==3?4u:2u;
    // Actual native logical tier is a scheduling priority, not a projected
    // coverage or occlusion result. Per-site visibility remains required.
    macroTileDemandCollector_.add(viewProj_*item.world,item.prim->boundsMin,
        item.prim->boundsMax,clipDepthZeroToOne(),tier,rate);
}

bool Renderer3D::macroBatchAnalyticEligible(const uint32_t* items,uint32_t count,int phase) const {
    if(!items||!count||items[0]>=modelItems_.size())return false;
    const auto& it=modelItems_[items[0]];
    if(!it.mat)return false;
    if(phase!=1||(!macro::analyticSurfaceEnabled(it.mat->macro)&&!macro::heightReliefMaterialEnabled(*it.mat)))return true;
    for(uint32_t n=0;n<count;++n){
        if(items[n]>=modelItems_.size())return false;
        const auto& x=modelItems_[items[n]];
        if(!x.rigid||!x.model||x.nodeIndex>=x.model->nodes.size()||
           x.model->nodes[x.nodeIndex].mesh!=int(x.meshIndex)||
           x.joints>=0||x.baked||x.morph>=0||x.vertexOverride.valid()||
           x.paletteMaterials||x.lodThreshold<1||x.lodInvert||x.gi||
           x.dissolve>0||(x.flags&kDrawActorReveal))return false;
    }
    return true;
}

uint8_t Renderer3D::macroBatchScreenDetail(const uint32_t* items,uint32_t count,int phase) const {
    if(!macroAutoDetail_||phase!=1||!geometryMainView_||auxiliaryModelPass_||
       !items||!count||items[0]>=modelItems_.size())return macro::screenDetailAll;
    const auto& first=modelItems_[items[0]];
    if(!first.mat||!macro::fusedMacroMaterialEnabled(*first.mat))return macro::screenDetailAll;
    // Whole original batch selects the union of possible detail routes.
    // Fixed-range GPU ICB uses the same world bounds as CPU draws.
    // Unknown GPU-selected geometry retains the authored cap: never
    // estimate a different STRATA frontier or read back indirect commands.
    uint8_t mask=0;
    for(uint32_t n=0;n<count&&mask!=macro::screenDetailAll;++n){
        if(items[n]>=modelItems_.size())return macro::screenDetailAll;
        const auto& x=modelItems_[items[n]];
        if(!x.rigid||!x.prim||!x.model||!x.mat||x.gpuLodAvailable||
           x.gpuIndexed.commands.valid()||x.vertexOverride.valid())
            return macro::screenDetailAll;
        float3 margin{};
        // The culling flag covers the entire ModelDraw. A rigid primitive
        // sharing the model with a wind graph still has its original bounds.
        if(x.displacedVertexSource&&x.paletteMaterials)return macro::screenDetailAll;
        const auto& graph=x.mat->shaderGraph;
        if(x.displacedVertexSource&&graph&&int(matQuality_)>=graph->minQuality&&
           graph->outputs.count("vertexOffset")){
            if(graph!=wind::windRigGraph())return macro::screenDetailAll;
            // Keep the conservative wind bound in the shared screen policy.
            // GPU-selected/unknown deformed sources still retain the cap.
            const float extent=wind::windRigMaxOffsetMetres({x.anim.x,x.anim.y,x.anim.z,x.anim.w});
            if(!std::isfinite(extent)||extent>10.f)return macro::screenDetailAll;
            margin={extent,extent,extent};
        }
        const auto ppm=macro::projectedDetailPixelsPerMetre(viewProj_,x.world,
            x.prim->boundsMin-margin,x.prim->boundsMax+margin,sceneW_,sceneH_);
        const auto* height=resolveMaterialImageIndex(*x.model,macro::heightReliefImageIndex(*x.mat));
        mask|=macro::projectedDetailMask(x.mat->macro,ppm,height?height->width:0,height?height->height:0);
    }
    return mask;
}

// A view can reuse the unused Hi-Z buffer tails for one coherent material
// page. The sparse partitions remain intact on every rejection. Sort only
// equal-state candidates here, then verify the final order at submission.
void Renderer3D::prepareOrderedLod(GpuLodRuns& runs,gfx::BufferHandle args,
                                    gfx::BufferHandle source,bool late) {
    const uint32_t sparse=uint32_t(gpuModelRecords_.size());
    if(!args.valid() || !source.valid() || gpuHiZ_.packed(0) || gpuModelLodEligible_<64 ||
       dev_->info().backend!=gfx::Backend::Metal || modelVirtualTextureResolver_ || dynamicGiAtlas_.valid())return;
    if(!late) {
        struct Bucket {const Primitive* prim;bool fade;uint32_t first,last;};
        std::array<Bucket,32> buckets{};
        std::array<const Primitive*,32> foreign{};
        size_t foreignCount=0;
        bool splitAll=false;
        const auto addForeign=[&](const Primitive* p) {
            if(foreignCount && foreign[foreignCount-1]==p)return;
            if(foreignCount==foreign.size()){splitAll=true;return;}
            foreign[foreignCount++]=p;
        };
        size_t used=0;
        auto& next=gpuIcbSourceSlotsScratch_;
        next.resize(modelItems_.size());
        const ModelItem* first=nullptr;
        for(uint32_t i=0;i<modelItems_.size();++i) {
            const auto& item=modelItems_[i];
            if(!(item.gpuLodFadeWidth>0) || gpuModelSlots_[i]==UINT32_MAX ||
               item.mat->alpha!=AlphaMode::Opaque || item.outline.w){
                addForeign(item.prim);
                continue;
            }
            if(!first){
                if(item.mat->shaderGraph || macro::fusedMacroMaterialEnabled(*item.mat))return;
                first=&item;
            }
            if(item.mat!=first->mat || item.model!=first->model || item.flags!=first->flags ||
               item.lmPage!=first->lmPage){addForeign(item.prim);continue;}
            const bool fade=item.lodThreshold<1 || item.lodInvert;
            size_t k=0;
            for(;k<used;++k)if(item.prim==buckets[k].prim && fade==buckets[k].fade)break;
            if(k==used) {
                if(used==buckets.size())return;
                buckets[used++]={item.prim,fade,i,i};
            } else {
                next[buckets[k].last]=i;
                buckets[k].last=i;
            }
            runs.slots+=item.gpuLodPart ? 1u : 2u;
        }
        if(runs.slots<64 || !GpuLodRuns::fits(sparse,runs.slots))return;
        std::sort(buckets.begin(),buckets.begin()+used,[](const Bucket& a,const Bucket& b){
            return a.prim==b.prim ? a.fade<b.fade : a.prim<b.prim;
        });
        runs.items.reserve(gpuModelLodEligible_);
        auto& rows=gpuIcbInstancesScratch_;
        // Separate material-sort boundaries on dispatch block edges. A
        // foreign item may interleave two of these ranges in the final view.
        // Prefer wider ordered scans on large pages. Keep the smaller
        // block size when alignment would exhaust the scratch tail.
        const uint32_t boundaries=splitAll ? uint32_t(used) :
            std::min(uint32_t(used),uint32_t(foreignCount)+1);
        runs.rowsPerLane=GpuLodRuns::fits(sparse,runs.slots+boundaries*255u) ? 4u : 1u;
        const uint32_t alignment=64u*runs.rowsPerLane;
        const auto maxSlots=runs.slots+uint32_t(used)*(alignment-1u);
        rows.resize(size_t(maxSlots)*36);
        float* row=rows.data();
        GpuLodRuns::Page page{};
        for(size_t k=0;k<used;++k){
            for(uint32_t i=buckets[k].first;;i=next[i]){
                const auto& item=modelItems_[i];
                runs.items.push_back(i);
                packModelInstance(item,1,{1,1,1,1},row);
                row[32]=float(gpuModelSlots_[i]);
                row+=36;
                if(!item.gpuLodPart){
                    std::memcpy(row,row-36,144);
                    row[32]+=1.f;
                    row+=36;
                }
                if(i==buckets[k].last)break;
            }
            // Join adjacent buckets unless an interleaving draw could
            // require a distinct ICB execution range. The final renderer
            // order remains authoritative even when the prediction misses.
            if(k+1<used && !splitAll){
                bool split=false;
                for(size_t j=0;j<foreignCount;++j)
                    if(foreign[j]>=buckets[k].prim && foreign[j]<=buckets[k+1].prim){split=true;break;}
                if(!split)continue;
            }
            page.end=uint32_t(runs.items.size());
            page.logical=uint32_t((row-rows.data())/36)-page.first;
            page.slots=(page.logical+alignment-1u)&~(alignment-1u);
            for(uint32_t n=page.logical;n<page.slots;++n,row+=36)row[32]=float(sparse);
            runs.pages.push_back(page);
            page.begin=page.end;
            page.first+=page.slots;
        }
        runs.slots=uint32_t((row-rows.data())/36);
        if(!GpuLodRuns::fits(sparse,runs.slots))return;
        rows.resize(size_t(runs.slots)*36);
        if(!dev_->updateStorageBufferChecked(source,rows.data(),rows.size()*sizeof(float),
                                              GpuLodRuns::sourceOffset(runs.slots)))return;
    }
    if(runs.items.empty() || !GpuLodRuns::pack(*dev_,runs.pipeline,args,source,sparse,runs.slots,runs.rowsPerLane))return;
    const auto index=modelItems_[runs.items.front()].model->ib;
    std::array<gfx::MetalOrderedRange,32> ranges;
    for(size_t i=0;i<runs.pages.size();++i)
        ranges[i]={runs.pages[i].first,runs.pages[i].slots};
    const auto ticket=gfx::prepareMetalOrderedRuns(*dev_,args,index,GpuLodRuns::firstSlot(sparse),
        runs.slots,GpuLodRuns::instanceOffset(sparse,runs.slots),std::span(ranges).first(runs.pages.size()));
    ++gpuIcbCandidates_;
    if(ticket)++gpuIcbPrepared_;
    else ++gpuIcbRejected_;
    (late ? runs.late : runs.early)=ticket;
}

bool Renderer3D::drawOrderedLod(GpuLodRuns& runs,uint32_t page,bool late) {
    const auto ticket=late ? runs.late : runs.early;
    if(!ticket || page>=runs.pages.size())return false;
    const auto& range=runs.pages[page];
    const auto items=std::span(runs.items).subspan(range.begin,range.end-range.begin);
    if(items.empty())return false;
    uint8_t mode=0;
    if(!drawModelBatch(items.data(),uint32_t(items.size()),1,false,true,false,&mode) ||
       mode || !gfx::drawMetalOrderedRuns(*dev_,ticket,range.first,range.slots)){
        currentPipe_={};lastItem_=nullptr;
        ++gpuIcbExecuteFailed_;
        return false;
    }
    ++gpuEncodedDrawCalls_;
    if(late)gpuHiZRetests_+=range.logical;
    else {
        runs.submitted=true;
        gpuHiZReplay_.push_back({items.front(),page,GpuOcclusionSpan::orderedMask});
        gpuModelDrawn_+=uint32_t(items.size());
        if(trackedModelCount_)for(const auto i:items)
            recordModelSubmission(modelItems_[i],1,ModelSubmissionKind::GpuIcb,currentPipe_);
    }
    lastItem_=&modelItems_[items.back()];
    // One API execution. GPU run lengths and active command counts remain
    // device-resident and are inspected only in the standalone test.
    ++drawCalls_;++profile_.draws[1];
    return true;
}

// Bind one uniform array for consecutive indirect draws. Sorting can change
// after compute preparation, so end a run before two owners use the same row.
// Replay may contain only a subset of the original slots and is regrouped
// independently, without changing the order of any surviving command.
size_t Renderer3D::submitGpuLodRun(std::span<const uint32_t> order,
                                    std::span<const GpuOcclusionSpan> replay,
                                    gfx::BufferHandle partition, gfx::BufferHandle original) {
    const bool late=!replay.empty();
    const size_t available=late ? replay.size() : order.size();
    if (available<2 || instanceLimit_<2 || instanceLimit_>256 || !original.valid()) return 0;
    const auto& first=modelItems_[late ? replay.front().item : order.front()];
    if (!(first.gpuLodFadeWidth>0) || first.mat->alpha!=AlphaMode::Opaque || first.outline.w) return 0;
    std::array<uint32_t,256> items;
    std::array<uint64_t,4> rows{};
    uint32_t count=0;
    for (;count<std::min<size_t>(available,instanceLimit_);++count) {
        if(late && replay[count].mask==GpuOcclusionSpan::orderedMask)break;
        const uint32_t index=late ? replay[count].item : order[count];
        const auto& item=modelItems_[index];
        if (!(item.gpuLodFadeWidth>0) || item.model!=first.model || item.mat!=first.mat ||
            item.flags!=first.flags || item.outline.w || index>=gpuModelSlots_.size() ||
            gpuModelSlots_[index]==UINT32_MAX) break;
        const uint32_t row=(gpuModelRecords_[gpuModelSlots_[index]].command.firstInstance-256u)>>6;
        const uint64_t bit=uint64_t(1)<<(row%64);
        if (rows[row/64]&bit) break;
        rows[row/64]|=bit;
        items[count]=index;
    }
    if (count<2 || !drawModelBatch(items.data(),count,1,false)) return 0;
#if defined(__APPLE__)
    if (dev_->info().backend==gfx::Backend::Metal) {
        std::array<uint32_t,512> slots;
        size_t draws=0;
        for (uint32_t n=0;n<count;++n) {
            const auto index=items[n];
            const auto slot=late ? replay[n].slot : gpuModelSlots_[index];
            const auto mask=late ? replay[n].mask : (modelItems_[index].gpuLodPart ? 1u : 3u);
            if (mask&1u) slots[draws++]=slot;
            if (mask&2u) slots[draws++]=slot+1;
        }
        // All-or-none preflight allows the ordinary sparse fallback below.
        const auto args=partition.valid() ? partition : original;
        if (gfx::drawMetalIndirectSlots(*dev_,args,slots.data(),draws)) {
            drawCalls_+=draws;
            profile_.draws[1]+=draws;
            if (late) {
                if (partition.valid()) gpuHiZRetests_+=draws;
            } else {
                for (uint32_t n=0;n<count;++n) {
                    const auto index=items[n];
                    const auto& item=modelItems_[index];
                    if (partition.valid())
                        gpuHiZReplay_.push_back({index,gpuModelSlots_[index],item.gpuLodPart ? 1u : 3u});
                    recordModelSubmission(item,1,ModelSubmissionKind::GpuIndirect,currentPipe_);
                }
                gpuModelDrawn_+=count;
            }
            lastItem_=&modelItems_[items[count-1]];
            return count;
        }
    }
#endif
    for (uint32_t n=0;n<count;++n) {
        const auto index=items[n];
        const auto& item=modelItems_[index];
        const GpuOcclusionSpan span=late ? replay[n] :
            GpuOcclusionSpan{index,gpuModelSlots_[index],item.gpuLodPart ? 1u : 3u};
        const auto result=span.submit(partition,original,[&](auto args,size_t offset) {
            return dev_->drawIndexedGpuIndirect(args,offset);
        });
        const uint32_t draws=GpuOcclusionSpan::count(result.issued);
        drawCalls_+=draws;
        profile_.draws[1]+=draws;
        if (late) gpuHiZRetests_+=GpuOcclusionSpan::count(result.partitioned);
        if (result.issued!=span.mask) {
            // CPU recovery changes the bound pipeline. Restart the next
            // run rather than issuing further commands against stale MU0.
            currentPipe_={};lastItem_=nullptr;
            drawModelBatch(&index,1,1);
            return n+1;
        }
        if (!late) {
            if (result.partitioned) gpuHiZReplay_.push_back({index,span.slot,result.partitioned});
            recordModelSubmission(item,1,ModelSubmissionKind::GpuIndirect,currentPipe_);
            ++gpuModelDrawn_;
        }
        lastItem_=&item;
    }
    return count;
}

bool Renderer3D::drawModelBatch(const uint32_t* items, uint32_t count,
                                int phase, bool submit, bool gpuInstances,
                                bool instancePalette,uint8_t* appliedMacro,
                                const macro::TileModelUniforms* tileUniforms,uint8_t tilePass,int forcedMacroMode,
                                uint8_t* appliedScreenDetail,
                                std::shared_ptr<const macro::SurfaceRayShaderSource> forcedSurfaceRay,
                                uint32_t selectedRayIndexBound,macro::SelectedOpaqueCommand* boundGraph,
                                macro::SurfaceRayBatchReceipt* batchGraph,bool checkedMacro,bool checkedStrataIcb) {
    if(checkedStrataIcb&&(submit||!gpuInstances||count!=1||phase!=1||tilePass||instancePalette))return false;
    if(appliedMacro)*appliedMacro=0;
    if(appliedScreenDetail)*appliedScreenDetail=macro::screenDetailAll;
    const bool nativeReceiver=tilePass==uint8_t(macro::TileModelPass::NativeReceiver);
    if(tilePass&&count&&modelItems_[items[0]].particleSide)return false;
    if(forcedSurfaceRay&&(!tilePass||nativeReceiver||submit||count!=1||forcedMacroMode!=3))return false;
    if(boundGraph){boundGraph->surfaceRay.reset();boundGraph->surfaceRaySource.reset();boundGraph->surfaceRayIndexBound=0;}
    if(batchGraph){batchGraph->clearBound();if(boundGraph||tilePass||submit||count<2||phase!=1||instancePalette)return false;}
    if(selectedRayIndexBound&&(!boundGraph||tilePass||submit||count!=1||phase!=1||gpuInstances||instancePalette))return false;
    if(tilePass&&(!tileUniforms||submit||!count||(!nativeReceiver&&count!=1)||
       (nativeReceiver&&(count>macro::maxTemporalReceiverSources||
        (count>1&&count>instanceLimit_)))||phase!=1||
       (gpuInstances&&!nativeReceiver)||instancePalette))return false;
    if(nativeReceiver)
        for(uint32_t n=0;n<count;++n)
            if(items[n]>=modelItems_.size()||items[n]>=macro::maxTemporalReceiverSources)return false;
    if(checkedMacro&&(!submit||count!=1||phase!=1||tilePass||gpuInstances||instancePalette||
       forcedMacroMode<2||forcedMacroMode>4))return false;
    const bool tracePreparation = !submit && std::getenv("AIVERSE_ICB_PROFILE") != nullptr;
    const auto prepStart = tracePreparation ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const ModelItem& it = modelItems_[items[0]];
    const bool residentSplit=it.sunVsmResidentRasterRole!=SunVsmResidentRasterRole::Ordinary;
    // The diagnostic split is direct-only. Re-check at the final encoder
    // boundary too; no replay/indirect or unexpected pass can consume it.
    if(residentSplit&&(!submit||count!=1||gpuInstances||instancePalette||tilePass||checkedMacro||
       !sunVsmResidentRasterAllowed(it.sunVsmResidentRasterRole,phase,geometryMainView_,
           auxiliaryModelPass_,lumaMaterialCapture_||lumaSurfaceCapture_))){
        ++modelStats_.sunVsmResidentRaster.unexpectedPasses;return false;
    }
    // Renderer material batching groups GPU-equivalent source materials,
    // but an external VT resolver can assign different physical atlases.
    // Validate each batch that shares GPU parent texture bindings.
    // Direct/CPU MDI batches keep exact VT homogeneity. Only the
    // experimental per-command Metal GPU ICB has independent U6/PBR
    // bindings and can skip this check after its ticket prevalidation.
    if (count > 1 && (phase == 1 || phase == 2) &&
        modelVirtualTextureResolver_ &&
        !(phase == 1 && gpuInstances && gpuIcbPerCommandMaterialSubmit_)) {
        ModelVirtualTextureBinding first;
        const bool firstUsesVt = resolveModelVirtualTexture(
            *it.model,*it.mat,first);
        for (uint32_t n = 1; n < count; ++n) {
            const auto& next = modelItems_[items[n]];
            ModelVirtualTextureBinding candidate;
            const bool usesVt = resolveModelVirtualTexture(
                *next.model,*next.mat,candidate);
            if (!compatibleModelVirtualTextureBinding(
                    firstUsesVt, first, usesVt, candidate)) {
                if (!submit) return false;
                bool ok = true;
                for (uint32_t k = 0; k < count; ++k)
                    ok = drawModelBatch(items+k,1,phase,true,false,false)
                        && ok;
                return ok;
            }
        }
    }
    if((aoMotionDeformedRasterPass_||(aoReplayCapture_&&aoReplayDeformed_))&&phase==1&&count>1&&(it.joints>=0||it.baked||it.morph>=0)){
        if(!submit)return false;
        bool ok=true;for(uint32_t i=0;i<count;++i)ok=drawModelBatch(items+i,1,phase)&&ok;
        return ok;
    }
    const bool instanced = count > 1;
    // Scratch/native bind consumes the preflight-selected physical mode;
    // ordinary draws use the same whole-batch screen policy as native preflight.
    const bool analyticBatch=macroBatchAnalyticEligible(items,count,phase);
    const uint8_t screenDetail=(tilePass||checkedMacro)?macro::screenDetailAll:macroBatchScreenDetail(items,count,phase);
    if(appliedScreenDetail)*appliedScreenDetail=screenDetail;
    uint8_t macroApplied=0;
    bool slabApplied=false;
    gfx::PipelineHandle ph=modelPipeline(it,phase,instanced,gpuInstances,instancePalette,true,&macroApplied,analyticBatch,tilePass,forcedMacroMode,screenDetail,&slabApplied,forcedSurfaceRay,checkedMacro);
    macro::TransmissionGpuParams slabParams{};
    const bool slabReady=!slabApplied||macro::packTransmissionGpu(it.mat->macro,cam_.ortho,slabParams);
    // Resolve every depth input before changing the bound pipeline. A
    // resource or camera failure follows the same safe fallback as a shader failure.
    macro::AnalyticGpuParams macroDepthParams{};
    gfx::TextureHandle macroHeightTexture;
    bool macroDepthReady=true;
    if(ph.valid()&&macroApplied>=2){
        const auto cameraView=cam_.view();
        const float3 toward=normalize(float3{cameraView.at(2,0),cameraView.at(2,1),cameraView.at(2,2)});
        if(macroApplied>=3){
            macroHeightTexture=macro::residentHeightReliefTexture(*dev_,*it.model,*it.mat);
            macroDepthReady=macroHeightTexture.valid()&&
                (macroApplied==4?
                 macro::packCompositeReliefGpu(it.mat->macro,toward,cam_.ortho,clipDepthZeroToOne(),macroDepthParams):
                 macro::packHeightReliefGpu(it.mat->macro,toward,cam_.ortho,clipDepthZeroToOne(),macroDepthParams));
            if(macroDepthReady&&it.mat->macro.heightTex>=0){
                const auto* image=resolveMaterialImageIndex(*it.model,it.mat->macro.heightTex);
                if(image&&image->rayAlphaTexture==macroHeightTexture&&image->rayAlphaCoverage){
                    const float maxHeight=std::clamp(image->rayAlphaCoverage->baseRedMax*(2.f/255.f)-1.f+1e-6f,0.f,1.f);
                    // Negative encodes a known fraction; zero keeps the full unknown range.
                    if(macroApplied==4)macroDepthParams.pigment[3]=-1.f-maxHeight;
                    else if(macroDepthParams.grain[1]==0.f)macroDepthParams.grain[1]=-1.f-maxHeight;
                }
            }
        }else{
            macroDepthReady=macro::packAnalyticGpu(it.mat->macro,toward,cam_.ortho,clipDepthZeroToOne(),macroDepthParams);
        }
    }
    // A missing optional analytical depth shader retries colour-only, then
    // the original base route. Never lose source coverage on shader failure.
    if(tilePass||checkedMacro){
        if(!ph.valid()||!macroDepthReady||macroApplied!=forcedMacroMode)return false;
    }else{
        if(macroApplied>=2&&(!ph.valid()||!macroDepthReady))
            ph=modelPipeline(it,phase,instanced,gpuInstances,instancePalette,true,&macroApplied,false,0,-1,screenDetail);
        if((!ph.valid()&&(macroApplied||slabApplied))||!slabReady)
            ph=modelPipeline(it,phase,instanced,gpuInstances,instancePalette,false,&macroApplied,false,0,-1,screenDetail,&slabApplied);
    }
    // Native analytic route is a bounded specialization of ordinary height
    // resources. Keep the original screen-selected baked/base PSO as a
    // complete fallback; never alter another path's automatic detail mask.
    std::shared_ptr<const macro::SurfaceRayBinding> surfaceRayBinding;
    std::shared_ptr<const macro::SurfaceRayShaderSource> surfaceRaySource;
    bool surfaceRayBound=false;
    const bool strataGraphBind=boundGraph&&selectedRayIndexBound&&!submit&&
        canSubmitStrataGpuPacket(it,it.gpuIndexed,1)&&macroStrataRayBound(it,it.gpuIndexed)==selectedRayIndexBound;
    const bool icbGraphBind=batchGraph&&gpuInstances&&batchGraph->requestedIndices&&
        batchGraph->requestedIndices==macroIcbRayIndices(batchGraph->icbGroup,{items,count});
    const bool mdiGraphBind=batchGraph&&!gpuInstances&&batchGraph->icbGroup==UINT32_MAX&&batchGraph->requestedIndices;
    std::vector<std::shared_ptr<const macro::SurfaceRayBinding>> graphMembers;
    const bool graphRoute=!tilePass&&(submit||strataGraphBind||mdiGraphBind||icbGraphBind)&&
        (!macroTemporalTracking_||(!strataGraphBind&&!icbGraphBind))&&
        macroSurfaceRayMainPass_&&phase==1&&!instancePalette&&count&&count<=macro::maxSurfaceRayRasterDraws;
    bool graphCandidate=it.mat&&bool(it.mat->macroSurfaceRay);
    if(graphRoute&&!graphCandidate&&count>1){
        // Baked-equivalent sorting can place the non-graph member first.
        // Refuse the mixed batch symmetrically, independent of order.
        for(uint32_t n=1;n<count;++n){
            const auto* material=modelItems_[items[n]].mat;
            if(material&&material->macroSurfaceRay){graphCandidate=true;break;}
        }
    }
    if(graphRoute&&
       count&&count<=instanceLimit_&&count<=macro::maxSurfaceRayRasterDraws&&phase==1&&
       (!gpuInstances||icbGraphBind)&&!instancePalette&&
       macroSurfaceRayMainPass_&&geometryMainView_&&!auxiliaryModelPass_&&!modelSubmissionMainEncoded_&&
       ph.valid()&&analyticBatch&&macroDepthReady&&
       (macroApplied==3||(macroAutoDetail_&&macroApplied<2&&!(screenDetail&macro::screenDetailHeight)))&&
       it.model&&it.mat&&it.prim&&it.rigid&&graphCandidate){
        surfaceRayBinding=macro::residentSurfaceRayBinding(*dev_,*it.model,*it.mat);
        uint64_t actualIndices=0;bool visible=false,compatible=bool(surfaceRayBinding);
        if(compatible){
            graphMembers.reserve(count);
            for(uint32_t n=0;n<count&&compatible;++n){
                const auto& member=modelItems_[items[n]];
                // This first batch route is same-Model, shared PBR state.
                // Baked-equivalent materials can still contain DISTINCT
                // graphs: never specialize a mixed batch from its leader.
                compatible=member.model==it.model&&member.mat&&member.prim&&member.rigid&&
                    (!macroTemporalTracking_||(!member.gpuIndexed.valid()&&
                         (!member.model->hasPortableImageAlias()||macroPortableReceiverCandidate(member))))&&
                    (strataGraphBind||!member.gpuIndexed.valid())&&!member.gpuLodAvailable&&
                    !member.displacedVertexSource&&!member.vertexOverride.valid()&&
                    !member.materialRole&&!member.shadowRole&&!member.paletteMaterials&&
                    member.inView&&member.tint.w>=.99f&&
                    !(member.flags&(kDrawTransparent|kDrawFadeDepth|kDrawActorReveal))&&
                    member.firstIndex==member.prim->firstIndex&&member.indexCount==member.prim->indexCount&&
                    member.indexCount&&member.indexCount%3u==0&&
                    (!submit||(member.firstIndex==it.firstIndex&&member.indexCount==it.indexCount))&&
                    equivalentGpuMaterial(*it.model,*it.mat,*member.model,*member.mat);
                if(!compatible)break;
                auto pin=macro::residentSurfaceRayBinding(*dev_,*member.model,*member.mat);
                if(!pin||pin->specialization!=surfaceRayBinding->specialization){compatible=false;break;}
                const auto ppm=macro::projectedDetailPixelsPerMetre(viewProj_,member.world,
                    member.prim->boundsMin,member.prim->boundsMax,int(macroSurfaceRayWidth_),int(macroSurfaceRayHeight_));
                visible|=pin->program.potentiallyVisible(ppm);
                actualIndices+=member.indexCount;
                graphMembers.push_back(std::move(pin));
            }
        }
        if((mdiGraphBind||icbGraphBind)&&actualIndices!=batchGraph->requestedIndices)compatible=false;
        if(!compatible&&count>1)++macroSurfaceRayBudget_.stats.incompatibleBatches;
        if(compatible&&visible){
            macro::AnalyticGpuParams directParams{};
            const auto cameraView=cam_.view();
            const float3 toward=normalize(float3{cameraView.at(2,0),cameraView.at(2,1),cameraView.at(2,2)});
            const auto directHeight=macro::residentHeightReliefTexture(*dev_,*it.model,*it.mat);
            if(directHeight.valid()&&macro::packHeightReliefGpu(it.mat->macro,toward,cam_.ortho,
                   clipDepthZeroToOne(),directParams)){
                const uint64_t indices=strataGraphBind?selectedRayIndexBound:actualIndices;
                // Charge all member triangles even when the GPU may cull
                // instances. One batch does not get one member's budget.
                if(macroSurfaceRayBudget_.charge(macroSurfaceRayWidth_,macroSurfaceRayHeight_,indices,count)){
                    const auto previousError=modelError_;
                    if(!macroSurfaceRaySources_)macroSurfaceRaySources_=std::make_shared<macro::SurfaceRaySourceCache>();
                    auto source=macroSurfaceRaySources_->acquire(surfaceRayBinding->program);
                    if(source){
                        uint8_t directMode=0;
                        const uint8_t directScreen=screenDetail|macro::screenDetailHeight;
                        const auto direct=modelPipeline(it,phase,instanced,gpuInstances,false,true,&directMode,true,0,-1,directScreen,nullptr,source);
                        if(direct.valid()&&directMode==3&&dev_->setPipelineChecked(direct)){
                            ph=direct;surfaceRaySource=std::move(source);surfaceRayBound=true;
                            macroApplied=directMode;macroHeightTexture=directHeight;macroDepthParams=directParams;
                            if(appliedScreenDetail)*appliedScreenDetail=directScreen;
                        }
                    }
                    if(!surfaceRayBound){
                        ++macroSurfaceRayBudget_.stats.pipelineFallbacks;
                        modelError_=previousError;currentPipe_={};lastItem_=nullptr;
                        if(!dev_->gpuHealthy())return false;
                    }
                }
            }
        }
        if(!surfaceRayBound){surfaceRayBinding.reset();graphMembers.clear();}
    }
    // A missing MRT permutation (e.g. strict precompiled Metal archives) disables the G-buffer
    // from the next frame on instead of dropping models every frame.
    if (!ph.valid() && surfaceGBufferPass_ && phase == 1 && !warmingPending_) {
        if(aoMotionRasterPass_)aoMotionRasterBroken_=true;
        else if(indirectDiffuseGBufferPass_)indirectDiffuseGBufferBroken_=true;
        else surfaceGBufferBroken_=true;
    }
    if (!ph.valid()){if(aoReplayCapture_&&phase==1)aoReplayComplete_=false;return false;}
    const auto conventionalPipe=ph;
    bool virtualReceiver=false,localSurfaceReceiver=false;
    // Ordinary batching is not a VSM certificate. For animated instances
    // verify every member, not only the representative ModelItem. Never
    // split or reorder an already selected ordinary batch to force VSM.
    bool animatedVsmBatch=false;
    bool vsmBatchQualified=true;
    if(instanced&&submit&&phase==1&&!gpuInstances&&!instancePalette&&
       (sunVsmColourResourcesCurrent()||localVsmSurfaceModelCurrent())){
        const bool bakedBatch=it.baked&&it.sunVsmCertifiedShaderPose;
        const bool windBatch=it.sunVsmCertifiedWind;
        if(bakedBatch||windBatch){
            animatedVsmBatch=count<=instanceLimit_&&it.model&&it.prim&&it.mat&&
                it.joints<0&&it.morph<0&&!it.vertexOverride.valid()&&
                !it.model->geometryPoolPage&&!it.model->gpuBaseVertex&&!it.model->gpuFirstIndex;
            for(uint32_t k=0;k<count&&animatedVsmBatch;++k){
                const auto& member=modelItems_[items[k]];
                // Exact material and original primitive identity make all
                // shared shader state, atlas/palette and graph bindings
                // identical. Per-instance world/anim values may differ.
                animatedVsmBatch=member.model==it.model&&member.prim==it.prim&&member.mat==it.mat&&
                    member.firstIndex==it.firstIndex&&member.indexCount==it.indexCount&&
                    member.baked==it.baked&&member.sunVsmCertifiedShaderPose==it.sunVsmCertifiedShaderPose&&
                    member.sunVsmCertifiedWind==it.sunVsmCertifiedWind&&
                    member.joints<0&&member.morph<0&&!member.vertexOverride.valid()&&
                    !member.gpuIndexed.valid()&&!member.gpuLodAvailable&&!member.gi&&
                    !member.materialRole&&!member.shadowRole&&!member.particleSide&&!member.paletteMaterials&&
                    member.lodThreshold>=1.f&&!member.lodInvert&&member.gpuLodFadeWidth==0&&
                    member.tint.w>=.99f&&member.dissolve<=0&&
                    !(member.flags&(kDrawNoReceiveShadow|kDrawUnlit|kDrawActorReveal|kDrawTransparent))&&
                    std::isfinite(member.anim.x)&&std::isfinite(member.anim.y)&&
                    std::isfinite(member.anim.z)&&std::isfinite(member.anim.w);
            }
            vsmBatchQualified=animatedVsmBatch;
        }else{
            // Preserve the established rigid directional batch path,
            // but never let a rigid representative admit a mixed batch.
            for(uint32_t k=0;k<count;++k){
                const auto& member=modelItems_[items[k]];
                if(member.sunVsmCertifiedWind||member.sunVsmCertifiedShaderPose||member.baked||
                   member.joints>=0||member.morph>=0||member.vertexOverride.valid()){
                    vsmBatchQualified=false;break;
                }
            }
        }
    }
    bool exactResidentReceiver=false,coarseResidentReceiver=false;
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    if(dev_&&it.sunVsmResidentPacket&&!instanced&&sunVsmCheckedBorrowing()&&
       it.sunVsmResidentPacket->view()==sunVsmAudience_.view&&
       &it.sunVsmResidentPacket->model()==it.model&&it.sunVsmResidentPacket->current(*dev_)&&
       it.prim&&it.rigid&&it.firstIndex==it.prim->firstIndex&&it.indexCount==it.prim->indexCount&&
       !it.gpuIndexed.valid()&&!it.gpuLodAvailable)
        exactResidentReceiver=true;
    // The full caster cohort has already been compared by the ordinary
    // checked borrower path. Revalidate the selected approximate receiver
    // view/fence and actual indexed range independently from exact leaf proof.
    if(dev_&&it.sunVsmCoarseResidentPacket&&!it.sunVsmResidentPacket&&!instanced&&
       it.sunVsmResidentRasterRole==SunVsmResidentRasterRole::CameraReceiver&&
       sunVsmCheckedBorrowing()&&sunVsmBorrowMatched_&&it.model&&
       it.sunVsmCoarseResidentPacket->matchesCoarseReceiverRaster(*dev_,*it.model,
           sunVsmAudience_.view,viewProj_,sceneW_,sceneH_,clipDepthZeroToOne())&&
       it.prim&&it.rigid&&!it.castShadow&&!it.inShadow&&
       it.firstIndex==it.prim->firstIndex&&it.indexCount==it.prim->indexCount&&
       it.indexCount&&it.indexCount%3u==0&&!it.gpuIndexed.valid()&&!it.gpuLodAvailable)
        coarseResidentReceiver=true;
#endif
    const bool residentReceiver=exactResidentReceiver||coarseResidentReceiver;
    // Obtain the baseline pipeline first. Optional compiler/pipeline
    // failure never replaces a valid ordinary draw with missing geometry.
    // Ordinary main-pass MACRO appearance/relief receivers are admitted: the
    // injector rewrites their refined-position shadow call. Tile replay,
    // checked receivers, surface rays and slabs keep the conventional map.
    if(submit&&phase==1&&sunVsmColourResourcesCurrent()&&vsmBatchQualified&&!tilePass&&!checkedMacro&&
       !gpuInstances&&!instancePalette&&!surfaceRayBound&&!slabApplied&&
       it.mat&&it.model&&!(it.flags&(kDrawNoReceiveShadow|kDrawUnlit|kDrawActorReveal))&&
       (!it.model->hasPortableImageAlias()||residentReceiver)&&!it.materialRole&&!it.particleSide&&
       (it.rigid||it.sunVsmCertifiedVertexStream||it.sunVsmCertifiedShaderPose||it.sunVsmCertifiedWind)&&
       (it.mat->alpha==AlphaMode::Opaque||sunVsmEquivalentCutout(*it.mat))&&it.tint.w>=.99f&&it.dissolve<=0&&
       (!it.mat->shaderGraph||it.sunVsmCertifiedWind)&&!it.paletteMaterials){
        // No VSM-specific state leaked into an unrelated ordinary compile
        // error. The existing cache owns/polls/retire-fences optional PSOs.
        const auto savedError=modelError_;
        // Prefer the combined permutation, but keep the directional
        // receiver if the local permutation or packet cannot be consumed.
        if(!residentReceiver&&!macroApplied&&(!instanced||animatedVsmBatch)&&localVsmSurfaceModelCurrent()){
            const auto both=modelPipeline(it,phase,instanced,false,false,false,nullptr,false,
                0,-1,screenDetail,nullptr,{},false,true,true);
            if(both.valid()&&dev_->setPipelineChecked(both)&&bindSunVsmReceiverTextures()&&bindLocalVsmSurfaceModel(true)){
                ph=both;virtualReceiver=true;localSurfaceReceiver=true;
            }else{
                ++localVsmSurfaceStats_.pipelineFallbacks;
                currentPipe_={};lastItem_=nullptr;
            }
        }
        if(!virtualReceiver){
            // Same MACRO mode as the ordinary pipeline, or no VSM at all.
            uint8_t vsmMacro=0;
            const auto candidate=modelPipeline(it,phase,instanced,false,false,macroApplied!=0,&vsmMacro,analyticBatch,
                0,-1,screenDetail,nullptr,{},false,true);
            if(candidate.valid()&&vsmMacro==macroApplied&&dev_->setPipelineChecked(candidate)&&bindSunVsmReceiverTextures()){
                ph=candidate;virtualReceiver=true;
            }else{
                ++sunVsmLightingStats_.pipelineFallbacks;
                currentPipe_={};lastItem_=nullptr;
            }
        }
        modelError_=savedError;
    }
    if(submit&&phase==1&&!virtualReceiver&&localVsmSurfaceModelCurrent()&&vsmBatchQualified&&!tilePass&&!checkedMacro&&
       (!instanced||animatedVsmBatch)&&!gpuInstances&&!instancePalette&&!macroApplied&&!surfaceRayBound&&!slabApplied&&
       it.mat&&it.model&&!(it.flags&(kDrawNoReceiveShadow|kDrawUnlit|kDrawActorReveal))&&
       !it.model->hasPortableImageAlias()&&!it.materialRole&&!it.particleSide&&
       (it.rigid||it.sunVsmCertifiedVertexStream||it.sunVsmCertifiedShaderPose||it.sunVsmCertifiedWind)&&
       (it.mat->alpha==AlphaMode::Opaque||sunVsmEquivalentCutout(*it.mat))&&it.tint.w>=.99f&&it.dissolve<=0&&
       (!it.mat->shaderGraph||it.sunVsmCertifiedWind)&&!it.paletteMaterials){
        const auto savedError=modelError_;
        const auto candidate=modelPipeline(it,phase,instanced,false,false,false,nullptr,false,
            0,-1,screenDetail,nullptr,{},false,false,true);
        modelError_=savedError;
        if(candidate.valid()&&dev_->setPipelineChecked(candidate)&&bindLocalVsmSurfaceModel()){
            ph=candidate;localSurfaceReceiver=true;
        }else{
            ++localVsmSurfaceStats_.pipelineFallbacks;
            currentPipe_={};lastItem_=nullptr;
        }
    }
    if (!(ph == currentPipe_)) {
        if(tilePass||checkedMacro||checkedStrataIcb){
            if(!dev_->setPipelineChecked(ph))return false;
        }else if(!surfaceRayBound&&!virtualReceiver&&!localSurfaceReceiver)dev_->setPipeline(ph);
        currentPipe_ = ph;
        // RT reflections replace the reflections of opaque models: the light map's glossy "lit ground along the
        // reflected ray" estimate (dynLight ds) is off for them while a traced scene is published (no double count).
        if (phase != 0) { lights.bind(5, 9, -1, !(rtReflectionsFrame_ && phase == 1)); bindTrace(10); bindSceneTextures(11, 12); }
    }
    // Even if the model pipeline is already bound, another pass may have
    // changed the texture/uniform state. Always refresh this opt-in borrow.
    const Material& mt = *it.mat;
    if(phase==1&&it.particleSide==1&&it.particleTraceEligible&&(macroApplied==2||macroApplied==4)){
        particleOwnerMode_=macroApplied;
        particleOwner_.surface=macroDepthParams;
        particleOwner_.scaleOffset={mt.uvScale.x,mt.uvScale.y,mt.uvOffset.x,mt.uvOffset.y};
        particleOwner_.rotation={std::cos(mt.uvRotation),std::sin(mt.uvRotation),mt.normalScale,resolvedBc5Normal(*it.model,mt)?1.f:0.f};
        particleOwnerNormal_=resolvedMaterialTexture(*it.model,mt,&Material::normalTex);
        particleOwnerHeight_=macroHeightTexture;
    }
    if(phase==1&&it.particleSide==2&&particleOwnerMode_){
        dev_->setUniforms(4,&particleOwner_,sizeof(particleOwner_));
        if(particleOwnerMode_==4)dev_->setTexture(15,particleOwnerHeight_);
    }
    if(tilePass&&!nativeReceiver)dev_->setUniforms(7,tileUniforms,sizeof(*tileUniforms));
    if(slabApplied){
        // Phase 2 borrows the current view's immutable opaque snapshot.
        // Refresh both resources and the independent packet for every draw.
        bindSceneTextures(11,12);
        dev_->setUniforms(6,&slabParams,sizeof(slabParams));
    }else if(macroApplied>=2){
        if(macroApplied>=3)dev_->setTexture(macro::heightReliefTextureSlot,macroHeightTexture);
        dev_->setUniforms(6,&macroDepthParams,sizeof(macroDepthParams));
    }else if(macroApplied==1){
        macro::AppearanceGpuParams params;
        // UVs are the material chart; identical instances intentionally share
        // the pattern. No camera, pixel, draw ordinal or LOD triangle seed.
        if(!macro::packAppearanceGpu(mt.macro,0,params))return false;
        dev_->setUniforms(6,&params,sizeof(params));
    }
    const auto* candidateGraph=mt.shaderGraph&&int(matQuality_)>=mt.shaderGraph->minQuality?mt.shaderGraph.get():nullptr;
    const bool availableAlphaR8=mt.alpha==AlphaMode::Mask&&(phase!=3||selectionMaskPass_)&&
        resolvedMaterialAlphaCoverage(*it.model,mt).valid();
    const bool materialPalette=phase==1&&(instancePalette||it.paletteMaterials);
    const bool allowVirtual=(phase==1||phase==2)&&!materialPalette;
    const bool dynamicGi=(phase==1||phase==2)&&dynamicGiAtlas_.valid();
    ModelVirtualTextureBinding vt;
    const bool availableVirtual=allowVirtual&&resolveModelVirtualTexture(*it.model,mt,vt);
    const auto sampling=modelSamplingPlan(dev_->maxFragmentTextureSlots(),candidateGraph?candidateGraph->textures.size():0,
        candidateGraph!=nullptr,candidateGraph&&candidateGraph->usesVirtualTexture,availableVirtual,dynamicGi,availableAlphaR8,allowVirtual);
    const auto* activeGraph=sampling.graph?candidateGraph:nullptr;
    const bool drawVt=sampling.virtualTexture;
    if((phase==1||phase==2)&&modelEnvironment_.valid()){
        const float params[4]={modelEnvironmentRotation_,modelEnvironmentIntensity_,0.f,0.f};
        dev_->setUniforms(6,params,sizeof params);dev_->setTexture(13,modelEnvironment_);
    }
    if((phase==1||phase==2)&&reflectionProbesBound()){
        // Same slot rule as modelPipeline (one free slot after every other sampler of the permutation).
        const bool capture=lumaMaterialCapture_||lumaSurfaceCapture_;
        const int used=std::max(modelUsedTextureSlots(sampling,activeGraph?activeGraph->textures.size():0,false,dynamicGi,
                                             modelEnvironment_.valid()),
            modelMacroUsedTextureSlots(macroApplied,dynamicGi&&macroApplied!=0,
                macroApplied!=0&&activeGraph==wind::windRigGraph().get(),activeGraph?activeGraph->textures.size():0));
        const int slot=modelReflectionProbeSlot(used,true,false,capture);
        if(slot>=0)dev_->setTexture(slot,probeAtlas_);
    }
    const int atlasSlot=sampling.atlasSlot,tableSlot=sampling.tableSlot;
    if(dynamicGi) {
        // Match the exact active shader permutation, including fallback.
        // Never overwrite the MACRO U6/tex13 binding on a native hit route.
        const bool macroGi=macroApplied!=0;
        const bool macroWind=macroGi&&activeGraph==wind::windRigGraph().get();
        dev_->setUniforms((drawVt||macroGi)?7:6,dynamicGiUniforms_.data(),dynamicGiUniforms_.size()*sizeof(float));
        dev_->setTexture(macroGi?(macroWind?16:14):sampling.dynamicGiSlot,dynamicGiAtlas_);
    }
    const auto afterPipeBind = tracePreparation ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    // Upload the whole instance block declared by this backend's shader variant.
    const bool colourDraw = drawCallDebug_ && geometryMainView_ && (phase == 1 || phase == 2);
    const float4 callColour = colourDraw ? drawCallDebugColor(++debugMainDrawId_) : float4{1, 1, 1, 1};
    // Each indirect instance can index the PBR factors for its own material
    // without changing geometry, textures or the per-model node transform.
    // Kept separate from the existing per-vertex mesh material palettes.
    // Palette has a fixed shader ABI of 64 entries. Stack storage avoids
    // allocating and freeing one vector per indirect submission.
    std::array<const Material*, kMaxMaterialPalette> instanceMaterialSlots{};
    size_t instanceMaterialSlotCount = 0;
    if (!gpuInstances) {
        const uint32_t slots = instanced ? instanceLimit_ : 1u;
        instData_.assign(size_t(slots) * 36, 0.0f);
        for (uint32_t i = 0; i < count; ++i) {
            const auto& part = modelItems_[items[i]];
            uint32_t materialSlot = 0;
            if (instancePalette) {
                const auto last = instanceMaterialSlots.begin() + instanceMaterialSlotCount;
                const auto found = std::find(instanceMaterialSlots.begin(), last, part.mat);
                if (found == last) {
                    // The independent preflight in drawModelIndirectBatch
                    // already checked the same fixed 64-material limit.
                    if (instanceMaterialSlotCount == kMaxMaterialPalette) return false;
                    materialSlot = uint32_t(instanceMaterialSlotCount);
                    instanceMaterialSlots[instanceMaterialSlotCount++] = part.mat;
                } else {
                    materialSlot = uint32_t(found - instanceMaterialSlots.begin());
                }
            }
            // Native MRT reserves lod.z for the exact compact frame-local
            // source owner. Palette permutations are rejected above; all
            // normal and scratch replay instance blocks remain unchanged.
            if(nativeReceiver)materialSlot=macro::selectedOpaqueOwner(false,items[i]);
            // A grouped GPU LOD submission may be sorted differently from
            // preparation. Each command carries its stable row in firstInstance.
            const bool groupedLod=!submit && instanced && phase==1 && it.gpuLodFadeWidth>0 &&
                                  gpuModelCommandsReady_ && items[i]<gpuModelSlots_.size() &&
                                  gpuModelSlots_[items[i]]<gpuModelRecords_.size() &&
                                  !tilePass && !instancePalette && !batchGraph;
            const uint32_t row=groupedLod ? (gpuModelRecords_[gpuModelSlots_[items[i]]].command.firstInstance-256u)>>6 : i;
            packModelInstance(part, phase, callColour,
                              instData_.data() + size_t(row) * 36, materialSlot);
        }
    }
    const auto afterInstanceBuild = tracePreparation ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    if (!gpuInstances)
        dev_->setUniforms(0, instData_.data(), instData_.size() * sizeof(float));
    const auto afterInstanceUpload = tracePreparation ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    // GI draws rebind tex7 / tex8 (lightmap, mask or probes): restore the model's own textures after them
    const bool newModel = !lastItem_ || lastItem_->model != it.model || (phase != 0 && lastItem_->gi != 0);
    // As in a state-oriented render batch, Material* identity does not decide
    // whether to upload U2. Distinct instances of the same GPU state share
    // shader parameters; geometry/model-specific state is handled separately.
    // GI can override sampled bindings, so the texture stage below still
    // refreshes those slots after a GI draw.
    const bool materialStateChanged = !lastItem_ ||
        ((lastItem_->mat != it.mat || lastItem_->model != it.model) &&
         !equivalentGpuMaterial(*lastItem_->model, *lastItem_->mat, *it.model, mt));
    const bool actorRevealChanged = lastItem_ &&
        ((lastItem_->flags ^ it.flags) & kDrawActorReveal) != 0;
    if (materialStateChanged || actorRevealChanged || it.particleSide || (lastItem_&&lastItem_->particleSide)) {
        ModelSubsurfaceUniforms mu{};
        static_cast<ModelMaterialUniforms&>(mu)=packModelMaterialU2(mt,resolvedLinearEmissive(*it.model,mt),resolvedLinearBaseColor(*it.model,mt),resolvedBc5Normal(*it.model,mt));
        if(phase==1&&it.particleSide){
            // Opaque PBR has no VIVID eye optics. These parameters need no texture or UBO slot.
            std::memcpy(mu.eyeOptics,&it.particleParams,sizeof(mu.eyeOptics));
            if(it.particleParams.z<0.f)mu.misc[3]=float(int(mu.misc[3])&~6);
        }
        const bool subsurfaceRows = subsurfaceShaderActive(mt);
        if (subsurfaceRows) packModelSubsurfaceRows(mu, mt);
        if (phase != 0 && geometryMainView_ && (it.flags & kDrawActorReveal) && actorReveal.w > 0) {
            mu.reveal[0]=actorReveal.x;mu.reveal[1]=actorReveal.y;mu.reveal[2]=actorReveal.z;mu.reveal[3]=actorReveal.w;
            const float3 centre{actorReveal.x,actorReveal.y,actorReveal.z};
            const float3 axis=normalize(cam_.ortho ? cam_.eye()-cam_.target : cam_.eye()-centre);
            mu.revealAxis[0]=axis.x;mu.revealAxis[1]=axis.y;mu.revealAxis[2]=axis.z;
            mu.revealAxis[3]=cam_.ortho ? 0.f : 1.f/std::max(.01f,length(cam_.eye()-centre));
        }
        dev_->setUniforms(2, &mu, subsurfaceRows ? sizeof(ModelSubsurfaceUniforms) : sizeof(ModelMaterialUniforms));
    }
    const bool windGraph=activeGraph==wind::windRigGraph().get();
    if (materialStateChanged || newModel || windGraph) {
        const int graphTextureSlot=windGraph&&macroApplied?14:sampling.graphSlot;
        auto tex = [&](int Material::* slot,gfx::TextureHandle def){
            return resolvedMaterialTexture(*it.model,mt,slot,def);
        };
        dev_->setTexture(1,tex(&Material::baseTex,white_));
        if(mt.alpha==AlphaMode::Mask&&sampling.alphaR8){
            const auto coverage=resolvedMaterialAlphaCoverage(*it.model,mt);
            if(coverage.valid())dev_->setTexture(15,coverage);
        }
        if(activeGraph)for(size_t i=0;i<activeGraph->textures.size();++i)
            dev_->setTexture(graphTextureSlot+int(i),resolvedGraphSourceTexture(*it.model,mt,i,white_));
        if(phase!=0){
            dev_->setTexture(2,tex(&Material::mrTex,white_));
            dev_->setTexture(3,tex(&Material::normalTex,flatNormal_));
            dev_->setTexture(4,subsurfaceThicknessInOcclusionSlot(mt,mt.subsurface)
                ? resolvedSubsurfaceThicknessTexture(*it.model,mt,white_) : tex(&Material::occlusionTex,white_));
            dev_->setTexture(5,tex(&Material::emissiveTex,white_));
            dev_->setTexture(6,tex(&Material::teamTex,black_));
        }
    }
    // Resolve every submission, not just on material pointer changes:
    // the scene may switch a Horizon archive generation between frames.
    // Shader variants use two spare built-in fragment slots (13/14) and
    // one U6 vec4. The original tex1 remains bound as fallback.
    if (drawVt) {
            ModelVirtualTextureUniforms params;
            params.layer = float(vt.layer);
            params.gutterPixels = vt.gutterPixels;
            params.addressU = float(uint32_t(vt.addressU));
            params.addressV = float(uint32_t(vt.addressV));
            dev_->setTexture(atlasSlot,vt.physicalAtlas);
            dev_->setTexture(tableSlot,vt.pageTable);
            if(vt.indexedMipTable) {
                ModelVirtualTextureTrilinearUniforms trilinear;
                trilinear.base=params;
                trilinear.widthPixels=vt.virtualWidthPixels;
                trilinear.heightPixels=vt.virtualHeightPixels;
                trilinear.mipLevels=float(vt.virtualMipLevels);
                trilinear.mipBias=vt.virtualMipBias;
                trilinear.anisotropyTaps=float(vt.virtualAnisotropyTaps);
                dev_->setUniforms(6,&trilinear,sizeof(trilinear));
            } else dev_->setUniforms(6,&params,sizeof(params));
    }
    if (newModel) {
        dev_->setTexture(7, it.model->baked.tex.valid() ? it.model->baked.tex : white_);
        dev_->setTexture(8, it.model->morphTex.valid() ? it.model->morphTex : white_);
    }
    if(phase==1&&it.particleSide==2&&particleOwnerMode_) dev_->setTexture(7,particleOwnerNormal_);
    if (it.gi && (phase == 1 || phase == 2)) bindBakedGI(it);
    if (instancePalette) {
        float palette[kMaxMaterialPalette * 8] = {};
        for (size_t i = 0; i < instanceMaterialSlotCount; ++i) {
            const auto& material = *instanceMaterialSlots[i];
            float* p = palette + i * 8;
            p[0] = material.baseColor.x; p[1] = material.baseColor.y;
            p[2] = material.baseColor.z; p[3] = material.baseColor.w;
            p[4] = material.metallic; p[5] = material.roughness;
        }
        dev_->setUniforms(3, palette, sizeof palette);
    } else if (phase == 1 && it.paletteMaterials) {
        float palette[kMaxMaterialPalette * 8] = {};
        for (size_t i = 0; i < it.paletteMaterials->size(); ++i) {
            const auto& m = (*it.paletteMaterials)[i];
            float* p = palette + i * 8;
            p[0] = m.baseColor.x; p[1] = m.baseColor.y; p[2] = m.baseColor.z; p[3] = m.baseColor.w;
            p[4] = m.metallic; p[5] = m.roughness;
        }
        dev_->setUniforms(3, palette, sizeof palette);
    }
    if (it.joints >= 0) dev_->setUniforms(3, jointData_.data() + it.joints, kJointFloats * sizeof(float));
    else if (it.baked && (!lastItem_ || !lastItem_->baked || lastItem_->prim != it.prim)) {
        float pal[80] = {};
        for (size_t j = 0; j < it.prim->jointPalette.size() && j < 80; ++j) pal[j] = float(it.prim->jointPalette[j]);
        dev_->setUniforms(3, pal, sizeof pal);
    }
    if (it.morph >= 0) {
        // U4 std140/MSL: 64 sparse weights, 64 source channel IDs,
        // then two vec4 metadata records (136 floats / 544 bytes).
        static_assert(kMaxMorphTargets==64,
            "Update Metal/GLSL morph palette when changing CPU capacity");
        constexpr size_t kSlots=size_t(kMaxMorphTargets);
        float mo[2*kMaxMorphTargets+8] = {};
        std::memcpy(mo,morphData_.data()+it.morph,
                    2*kSlots*sizeof(float));
        mo[2*kSlots+0]=float(it.prim->morphTexel);
        mo[2*kSlots+1]=float(it.prim->firstVertex);
        mo[2*kSlots+2]=float(it.prim->vertexCount);
        mo[2*kSlots+3]=float(it.prim->morphTargets);
        mo[2*kSlots+4]=float(it.model->morphTexWidth);
        mo[2*kSlots+5]=morphData_[size_t(it.morph)+2*kSlots];
        dev_->setUniforms(4,mo,sizeof mo);
    }
    if(aoMotionDeformedRasterPass_&&phase==1&&(it.joints>=0||it.baked||it.morph>=0)&&
       !dynamicGi&&!modelEnvironment_.valid()&&!activeGraph&&!drawVt&&!it.gi&&!materialPalette&&
       (it.mat->normalTex<0||matQuality_==MaterialQuality::Low)&&!subsurfaceShaderActive(*it.mat)){
        const auto row=it.opaqueAoMotionRow;
        const AoMotionDeformedPose* prior=row&&row<=aoMotionPreviousPoses_.size()?aoMotionPreviousPoses_[row-1].get():nullptr;
        const hybrid::HybridAoPreviousPose emptyPose{};const hybrid::HybridAoPreviousMorph emptyMorph{};
        dev_->setUniforms(6,prior?&prior->pose:&emptyPose,sizeof emptyPose);
        dev_->setUniforms(7,prior?&prior->morph:&emptyMorph,sizeof emptyMorph);
    }
    dev_->setVertexBuffer(it.vertexOverride.valid() ? it.vertexOverride : it.model->vb);
    dev_->setIndexBuffer(it.model->ib);
    if (!submit) {
        if (tracePreparation) {
            static uint32_t samples = 0;
            static double sums[4] = {};
            const auto ms = [](auto a, auto b) {
                return std::chrono::duration<double, std::milli>(b - a).count();
            };
            sums[0] += ms(prepStart, afterPipeBind);
            sums[1] += ms(afterPipeBind, afterInstanceBuild);
            sums[2] += ms(afterInstanceBuild, afterInstanceUpload);
            sums[3] += ms(afterInstanceUpload, std::chrono::steady_clock::now());
            if (++samples == 600) {
                std::fprintf(stderr,
                    "[model-prep] avg/600 pipeline=%.4f instance-build=%.4f instance-upload=%.4f material-bind=%.4f ms\n",
                    sums[0]/samples, sums[1]/samples, sums[2]/samples, sums[3]/samples);
                samples = 0;
                for (double& v : sums) v = 0.0;
            }
        }
        if(surfaceRayBound&&strataGraphBind){
            boundGraph->surfaceRay=surfaceRayBinding;boundGraph->surfaceRaySource=surfaceRaySource;
            boundGraph->surfaceRayIndexBound=selectedRayIndexBound;
        }
        if(surfaceRayBound&&(mdiGraphBind||icbGraphBind)){
            batchGraph->source=surfaceRaySource;batchGraph->members=std::move(graphMembers);
        }
        if(appliedMacro)*appliedMacro=macroApplied;
        return true; // Bind shared state for one indirect multi-draw.
    }
    // Only immutable, static pooled rigid Models use Vulkan-standard indexed
    // vertexOffset semantics, matching the indirect command path. Other
    // imported/posed/morphed RHI draws keep their legacy vertex-ID behavior.
    const bool canonicalVulkan = dev_->info().backend == gfx::Backend::Vulkan &&
        vulkanPooledMdiAddressingEnabled() && it.model->geometryPoolPage &&
        (it.flags & kDrawStatic) && it.rigid && it.joints < 0 &&
        it.morph < 0 && !it.baked && !it.mat->shaderGraph;
    if(checkedMacro){
        if(!dev_->drawIndexedChecked(it.indexCount,it.firstIndex+it.model->gpuFirstIndex,
             int32_t(it.model->gpuBaseVertex),count,canonicalVulkan)||!dev_->gpuHealthy())return false;
    }else if(virtualReceiver||localSurfaceReceiver){
        const auto failed=[&](){
            if(residentSplit)++modelStats_.sunVsmResidentRaster.checkedDrawFailures;
            return false;
        };
        if(!dev_->drawIndexedChecked(it.indexCount,it.firstIndex+it.model->gpuFirstIndex,
                int32_t(it.model->gpuBaseVertex),count,canonicalVulkan)){
            if(!dev_->gpuHealthy())return failed();
            if(localSurfaceReceiver)++localVsmSurfaceStats_.pipelineFallbacks;
            if(virtualReceiver)++sunVsmLightingStats_.pipelineFallbacks;
            virtualReceiver=false;localSurfaceReceiver=false;ph=conventionalPipe;currentPipe_={};lastItem_=nullptr;
            if(!dev_->setPipelineChecked(ph))return failed();
            currentPipe_=ph;
            if(!dev_->drawIndexedChecked(it.indexCount,it.firstIndex+it.model->gpuFirstIndex,
                    int32_t(it.model->gpuBaseVertex),count,canonicalVulkan))return failed();
        }
        if(residentSplit&&!dev_->gpuHealthy())return failed();
    }else if(residentSplit){
        // No Metal mesh shader shortcut for the certified indexed ranges.
        // Count only a checked RHI submission; a refused draw is not evidence.
        if(!dev_->drawIndexedChecked(it.indexCount,it.firstIndex+it.model->gpuFirstIndex,
                int32_t(it.model->gpuBaseVertex),count,canonicalVulkan)||!dev_->gpuHealthy()){
            ++modelStats_.sunVsmResidentRaster.checkedDrawFailures;
            currentPipe_={};lastItem_=nullptr;return false;
        }
    }else if(surfaceRayBound){
        if(!dev_->drawIndexedChecked(it.indexCount,it.firstIndex+it.model->gpuFirstIndex,
               int32_t(it.model->gpuBaseVertex),count,canonicalVulkan)){
            ++macroSurfaceRayBudget_.stats.drawFailures;
            macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::InvalidCommand);
            currentPipe_={};lastItem_=nullptr;return false;
        }
        ++macroSurfaceRayBudget_.stats.directDraws;
        if(count>1){++macroSurfaceRayBudget_.stats.instancedDraws;macroSurfaceRayBudget_.stats.batchMembers+=count;}
        if(it.model->hasPortableImageAlias())++macroSurfaceRayBudget_.stats.portableDraws;
    }else {
        bool encoded=false;
        if (phase==1 && !virtualReceiver && !gpuInstances && !it.sunVsmResidentPacket &&
            it.model->hasPortableImageAlias() &&
            dev_->info().backend==gfx::Backend::Metal && (count==1 || (count>1 && (it.flags&kDrawStatic))) &&
            instData_.size()>=36) {
            struct MeshDraw { float instance[36]; mat4 view; ModelMaterialUniforms material; };
            static_assert(sizeof(MeshDraw)==368);
            MeshDraw draw{};
            std::copy_n(instData_.data(),36,draw.instance);
            draw.view=viewProj_;
            draw.material=packModelMaterialU2(mt);
            const auto groups=it.prim && it.firstIndex==it.prim->firstIndex && it.indexCount==it.prim->indexCount
                ? it.prim->meshletRange : gfx::MeshletRange{};
            const auto first=it.firstIndex+it.model->gpuFirstIndex;
            const auto base=int32_t(it.model->gpuBaseVertex);
            if (count==1)
                encoded=dev_->drawMeshTriangles(it.indexCount,first,base,&draw,sizeof(draw),groups);
#if defined(__APPLE__)
            else if (groups.buffer.valid() && groups.count && count<=instanceLimit_ &&
                     std::all_of(items,items+count,[&](uint32_t slot) {
                         const auto& member=modelItems_[slot];
                         return (member.flags&kDrawStatic) && member.model==it.model && member.prim==it.prim;
                     })) {
                if (auto* metal=dynamic_cast<gfx::MetalIndirectEncoder*>(dev_))
                    encoded=metal->drawCookedMeshInstances(it.indexCount,first,base,&draw,sizeof(draw),groups,
                                                           instData_.data(),instData_.size()*sizeof(float),count);
            }
#endif
        }
        if (!encoded && canonicalVulkan)
            dev_->drawIndexedCanonical(it.indexCount,it.firstIndex+it.model->gpuFirstIndex,
                                       int32_t(it.model->gpuBaseVertex),count);
        else if (!encoded)
            dev_->drawIndexed(it.indexCount, it.firstIndex + it.model->gpuFirstIndex,
                              int32_t(it.model->gpuBaseVertex), count);
    }
    if(residentSplit){
        const auto pass=sunVsmResidentRasterPass(phase,geometryMainView_,auxiliaryModelPass_,farShadowPass_,
            probeBakePass_,planarMirrorPass_,lumaMaterialCapture_,lumaSurfaceCapture_);
        modelStats_.sunVsmResidentRaster.record(it.sunVsmResidentRasterRole,pass,it.indexCount/3u);
        if(pass==SunVsmResidentRasterPass::Camera&&
           it.sunVsmResidentRasterRole==SunVsmResidentRasterRole::CameraReceiver){
            if(virtualReceiver&&coarseResidentReceiver)++sunVsmLightingStats_.coarseResidentVirtualDraws;
            else ++sunVsmLightingStats_.coarseResidentConventionalDraws;
        }
    }
    if(localSurfaceReceiver){
        ++localVsmSurfaceStats_.modelDraws;
        if(animatedVsmBatch){++localVsmSurfaceStats_.animatedInstancedDraws;
            localVsmSurfaceStats_.animatedInstanceMembers+=count;}
        if(virtualReceiver)++localVsmSurfaceStats_.combinedModelDraws;
        if(dynamicGi)++localVsmSurfaceStats_.dynamicGiModelDraws;
        if(modelEnvironment_.valid())++localVsmSurfaceStats_.environmentModelDraws;
        if(it.sunVsmCertifiedVertexStream)++localVsmSurfaceStats_.predeformedModelDraws;
        if(it.mat->alpha==AlphaMode::Mask)++localVsmSurfaceStats_.animatedMaskModelDraws;
        if(it.sunVsmCertifiedWind)++localVsmSurfaceStats_.windModelDraws;
        if(it.sunVsmCertifiedShaderPose){++localVsmSurfaceStats_.animatedModelDraws;
            if(it.baked)++localVsmSurfaceStats_.bakedModelDraws;}
    }
    if(sunVsmColourPass_&&phase==1){
        if(virtualReceiver){
            ++sunVsmLightingStats_.modelDraws;
            if(exactResidentReceiver)++sunVsmLightingStats_.residentStrataModelDraws;
            if(animatedVsmBatch){++sunVsmLightingStats_.animatedInstancedDraws;
                sunVsmLightingStats_.animatedInstanceMembers+=count;}
            if(it.sunVsmCertifiedVertexStream)++sunVsmLightingStats_.predeformedModelDraws;
            if(it.mat->alpha==AlphaMode::Mask)++sunVsmLightingStats_.animatedMaskModelDraws;
            if(it.sunVsmCertifiedWind)++sunVsmLightingStats_.windModelDraws;
            if(it.sunVsmCertifiedShaderPose){++sunVsmLightingStats_.animatedModelDraws;
                if(it.baked)++sunVsmLightingStats_.bakedModelDraws;}
        }
        else ++sunVsmLightingStats_.conventionalModelDraws;
    }
    // Capture the actual indexed batch and source range for exact replay.
    if(aoReplayCapture_&&phase==1)recordAoReplay(items,count);
    // Replay is a separate GPU cost, not a second visible model submission.
    // A real gfx indexed draw was encoded, not merely staged/warmed.
    if(slabApplied)++macroSlabDraws_;
    if(!aoReplayExecuting_)for(uint32_t n=0;n<count;++n){
        const auto& submittedItem=modelItems_[items[n]];
        if(macroSelectedCommands_.active()&&phase==1){
            macro::SelectedOpaqueCommand cmd;
            cmd.kind=canonicalVulkan?macro::SelectedOpaqueKind::ModelCanonical:macro::SelectedOpaqueKind::ModelDirect;
            cmd.pipeline=ph;cmd.vertex=it.vertexOverride.valid()?it.vertexOverride:it.model->vb;cmd.index=it.model->ib;
            cmd.cpu={it.indexCount,count,it.firstIndex+it.model->gpuFirstIndex,int32_t(it.model->gpuBaseVertex),0};
            cmd.instanceOrdinal=n;cmd.macroMode=macroApplied;cmd.instancePalette=instancePalette;
            if(surfaceRayBound){cmd.surfaceRay=graphMembers[n];cmd.surfaceRaySource=surfaceRaySource;}
            recordMacroSelectedModel(items[n],phase,cmd);
        }
        noteMacroTileDemand(submittedItem,phase,macroApplied,false,surfaceRayBound);
        recordModelSubmission(submittedItem,phase,
                              count==1u?ModelSubmissionKind::Direct:
                                  ModelSubmissionKind::DirectInstanced,ph);
    }
    if(appliedMacro)*appliedMacro=macroApplied;
    lastItem_ = &it;
    modelStats_.triangles += uint64_t(it.indexCount / 3) * count;
    if (count > 1) { ++modelStats_.instancedDraws; modelStats_.drawnInstances += count; }
    ++drawCalls_;
    ++profile_.draws[size_t(phase)];profile_.instances[size_t(phase)]+=count;
    profile_.triangles[size_t(phase)]+=it.indexCount/3*count;
    return true;
}

// Shared threshold for both the cheap preflight and actual indirect encoding.
// Tune with AIVERSE_METAL_MDI_MIN_COMMANDS=2..32; never let the two paths disagree.
// The 16-command default avoids Metal CPU-ICB overhead for undersized groups.
// macOS fixed-camera A/B (110 vs 68 calls) showed 8-command batches slower
// on both CPU and GPU; keep the threshold overridable for different devices.
static size_t indirectCommandThreshold() {
    static const size_t value = [] {
        const size_t fallback = 16u;
        const char* raw = std::getenv("AIVERSE_METAL_MDI_MIN_COMMANDS");
        if (!raw || !*raw) return fallback;
        char* end = nullptr;
        const long parsed = std::strtol(raw, &end, 10);
        return end != raw && *end == '\0' && parsed >= 2 && parsed <= 32
            ? size_t(parsed) : fallback;
    }();
    return value;
}

// A single command buffer submission for multiple rigid primitives that share
// ALL shader data, vertex/index buffers, transform and pipeline. The ordinary
// pipeline remains the automatic fallback on platforms lacking indirect draws.
// Shared ordered run packer for ordinary cache misses and native receiver
// MDI. No visibility decision, no rebasing, and no expanded instance draws.
uint64_t Renderer3D::packModelIndirectCommands(const uint32_t* items,uint32_t count,
        std::vector<gfx::DrawIndexedIndirectCommand>& out) const {
    uint64_t triangles=0;
    out.clear();if(out.capacity()<count)out.reserve(count);
    for(uint32_t n=0;n<count;){
        const auto& part=modelItems_[items[n]];
        uint32_t end=n+1;
        while(end<count&&modelItems_[items[end]].prim==part.prim)++end;
        out.push_back({part.indexCount,end-n,part.firstIndex+part.model->gpuFirstIndex,
            int32_t(part.model->gpuBaseVertex),n});
        triangles+=uint64_t(part.indexCount/3u)*(end-n);n=end;
    }
    return triangles;
}

bool Renderer3D::drawModelIndirectBatch(const uint32_t* items, uint32_t count, int phase,
                                        bool instancePalette) {
    if (count < 2 || !dev_->supportsMultiDrawIndirect()) return false;
    // One Metal/CPU indirect command group inherits one fragment material
    // state. Permit VT only when ALL commands use the exact same pair of
    // atlas/page-table handles, layer and gutter. Never virtualize the
    // per-instance material palette: its command layout lacks VT identity.
    if (phase == 1 && modelVirtualTextureResolver_) {
        ModelVirtualTextureBinding first;
        const auto& firstItem = modelItems_[items[0]];
        const bool firstVt = resolveModelVirtualTexture(
            *firstItem.model,*firstItem.mat,first);
        if (firstVt && instancePalette) return false;
        for (uint32_t n = 1; n < count; ++n) {
            const auto& candidate = modelItems_[items[n]];
            ModelVirtualTextureBinding binding;
            const bool vt = resolveModelVirtualTexture(
                *candidate.model,*candidate.mat,binding);
            if (!compatibleModelVirtualTextureBinding(
                    firstVt,first,vt,binding))
                return false;
        }
    }
    const bool profileMdiCpu = profiling_ && !auxiliaryModelPass_ &&
        (phase == 0 || (phase == 1 && geometryMainView_));
    auto* cpuStages = profileMdiCpu ? &modelStats_.mdiCpuStages[size_t(phase)] : nullptr;
    if (instancePalette) {
        // Fixed 64-entry shader palette: avoid transient heap allocations in
        // this preflight, and preserve its exact material-pointer semantics.
        std::array<const Material*, kMaxMaterialPalette> unique{};
        size_t uniqueCount = 0;
        for (uint32_t n = 0; n < count; ++n) {
            const Material* m = modelItems_[items[n]].mat;
            if (std::find(unique.begin(), unique.begin() + uniqueCount, m) !=
                unique.begin() + uniqueCount) continue;
            if (uniqueCount == kMaxMaterialPalette) return false;
            unique[uniqueCount++] = m;
        }
    }
    // Vulkan's ordinary direct indexed draw uses a legacy VB binding offset
    // and cannot match a nonzero indirect vertexOffset. For explicitly opted-in
    // static pooled rigid items, drawModelBatch selects drawIndexedCanonical,
    // giving both paths the same Vulkan vertex-index semantics. Other models
    // keep the old safe fallback, including all nonpooled/deformed callers.
    if (dev_->info().backend == gfx::Backend::Vulkan) {
        for (uint32_t n = 0; n < count; ++n) {
            const auto& part = modelItems_[items[n]];
            if (!part.model->gpuBaseVertex) continue;
            if (!vulkanPooledMdiAddressingEnabled() ||
                !part.model->geometryPoolPage || !part.rigid ||
                !(part.flags & kDrawStatic) || part.joints >= 0 ||
                part.morph >= 0 || part.baked || !part.mat ||
                part.mat->shaderGraph)
                return false;
        }
    }
    // Start after preflight rejection checks: pack covers exact cache
    // signature validation and building the ordered CPU indexed commands.
    const auto packStart = cpuStages
        ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    if (cpuStages) ++cpuStages->indirectAttempts;
    const bool traceIndirect = std::getenv("AIVERSE_ICB_PROFILE") != nullptr;
    const auto indirectStart = std::chrono::steady_clock::now();
    // Exact-signature validation makes this safe across changing visibility,
    // model reloads and mixed geometry pages. Static scenes reuse layouts
    // almost every frame; avoid rebuilding the command list each time.
    // Per-view policy was resolved at beginScene. Disable caching without
    // disabling CPU MDI submission or mutating previously cached layouts.
    const bool layoutCaching = mdiLayoutCacheEnabled_;
    // A signature hit can use the already retained immutable command vector
    // directly until this synchronous drawIndexedIndirect returns. It does not
    // need a second CPU-to-CPU copy into indirectCommandScratch_.
    uint64_t triangles = 0;
    bool cacheHit = false;
    IndirectLayoutEntry* cacheEntry = nullptr;
    if (layoutCaching && count <= kMaxMdiCachedItems) {
        auto& entries = indirectLayoutCache_[size_t(phase)];
        const size_t cursor = indirectLayoutCursor_[size_t(phase)]++;
        if (cursor < kMaxMdiLayoutsPerPhase) {
            if (cursor == entries.size()) entries.emplace_back();
            cacheEntry = &entries[cursor];
            cacheEntry->lastUsedScene = indirectLayoutSceneEpoch_;
        }
    }
    if (layoutCaching && !cacheEntry)
        ++modelStats_.mdiLayoutCacheBypassed;
    if (cacheEntry) {
        // Compare exact model, revision, GPU handles and primitive geometry.
        // Unloaded assets are explicitly retired before pointers can recycle.
        cacheHit = cacheEntry->signature.size() == count;
        if (cacheHit) for (uint32_t n = 0; n < count; ++n) {
            const auto& part = modelItems_[items[n]];
            const IndirectLayoutItem current{
                part.model, part.model->geometryRevision,
                part.model->vb.id, part.model->ib.id,
                part.prim, part.indexCount, part.firstIndex,
                part.model->gpuFirstIndex, uint32_t(part.model->gpuBaseVertex)};
            if (!(cacheEntry->signature[n] == current)) {
                cacheHit = false;
                break;
            }
        }
        if (cacheHit) {
            triangles = cacheEntry->triangles;
        }
        if (traceIndirect) {
            static uint64_t cacheHits = 0, cacheMisses = 0;
            if (cacheHit) ++cacheHits; else ++cacheMisses;
            if (cacheHits + cacheMisses == 600)
                std::fprintf(stderr, "[mdi-layout] hits=%llu misses=%llu hit-rate=%.1f%% /600 submissions\n",
                    (unsigned long long)cacheHits, (unsigned long long)cacheMisses,
                    100.0 * double(cacheHits) / double(cacheHits + cacheMisses));
            if (cacheHits + cacheMisses == 600) cacheHits = cacheMisses = 0;
        }
    }
    if (!cacheHit) {
        auto& scratch = indirectCommandScratch_;
        triangles=packModelIndirectCommands(items,count,scratch);
        if (cacheEntry) {
            cacheEntry->signature.clear();
            cacheEntry->signature.reserve(count);
            for (uint32_t n = 0; n < count; ++n) {
                const auto& part = modelItems_[items[n]];
                cacheEntry->signature.push_back({
                    part.model, part.model->geometryRevision,
                    part.model->vb.id, part.model->ib.id,
                    part.prim, part.indexCount, part.firstIndex,
                    part.model->gpuFirstIndex, uint32_t(part.model->gpuBaseVertex)});
            }
            cacheEntry->commands = scratch;
            cacheEntry->triangles = triangles;
        }
    }
    // Cache hits own a stable per-entry command vector; misses build only in
    // reusable scratch. Do not mutate either source during GPU submission.
    const auto& commands = cacheHit
        ? cacheEntry->commands : indirectCommandScratch_;
    // Building CPU ICB commands on Metal has a measurable setup cost.
    // Avoid switching to indirect for tiny groups where indexed draws win.
    const size_t minimumCommands = dev_->info().backend == gfx::Backend::Metal ? indirectCommandThreshold() : 4u;
    if (commands.size() < minimumCommands) {
        if (cpuStages) {
            cpuStages->commandPackingMs += std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - packStart).count();
            ++cpuStages->underThreshold;
        }
        return false;
    }
    const auto afterGrouping = std::chrono::steady_clock::now();
    if (cpuStages) {
        cpuStages->commandPackingMs += std::chrono::duration<double, std::milli>(
            afterGrouping - packStart).count();
    }
    macro::SurfaceRayBatchReceipt graphBatch;
    if(macroSurfaceRayMainPass_&&phase==1&&!instancePalette&&count<=macro::maxSurfaceRayRasterDraws&&
       std::any_of(items,items+count,[&](uint32_t slot){
           const auto* material=modelItems_[slot].mat;return material&&bool(material->macroSurfaceRay);
       })){
        uint64_t indices=0;
        bool exact=macro::surfaceRayMdiIndexCount(commands,count,indices);
        for(const auto& c:commands){
            if(!exact)break;
            for(uint32_t n=0;n<c.instanceCount;++n){
                const auto& item=modelItems_[items[c.firstInstance+n]];
                if(c.indexCount!=item.indexCount||c.firstIndex!=uint64_t(item.firstIndex)+item.model->gpuFirstIndex||
                   c.baseVertex!=int32_t(item.model->gpuBaseVertex)){exact=false;break;}
            }
        }
        if(exact)graphBatch.requestedIndices=indices;
    }
    uint8_t appliedMacro=0;
    if (!drawModelBatch(items, count, phase, false, false, instancePalette,&appliedMacro,
            nullptr,0,-1,nullptr,{},0,nullptr,graphBatch.requestedIndices?&graphBatch:nullptr)) {
        if (cpuStages) {
            cpuStages->pipelineSetupMs += std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - afterGrouping).count();
            ++cpuStages->pipelineWarmups;
        }
        return true; // pipeline warming: no fallback draw
    }
    const auto afterPipeline = std::chrono::steady_clock::now();
    if (cpuStages) {
        cpuStages->pipelineSetupMs += std::chrono::duration<double, std::milli>(
            afterPipeline - afterGrouping).count();
    }
    const bool existingIndirectBuffer = indirectCommands_.valid();
    if (!existingIndirectBuffer) {
        gfx::BufferDesc d;
        d.type = gfx::BufferType::Indirect;
        d.usage = gfx::Usage::Dynamic;
        d.snapshotUpdates = true;
        // Every call writes a complete ordered command prefix and executes
        // exactly commands.size() draws. No draw reads the previous tail.
        // Backends still create isolated in-flight snapshots/versions.
        d.discardOnUpdate = true;
        d.size = commands.size() * sizeof(commands[0]);
        d.data = commands.data();
        d.label = "model indexed indirect commands";
        indirectCommands_ = dev_->createBuffer(d);
    } else dev_->updateBuffer(indirectCommands_, commands.data(), commands.size() * sizeof(commands[0]));
    const auto afterUpload = std::chrono::steady_clock::now();
    if (cpuStages) {
        cpuStages->bufferUploadMs += std::chrono::duration<double, std::milli>(
            afterUpload - afterPipeline).count();
    }
    bool indirectSubmitted = indirectCommands_.valid() &&
        dev_->drawIndexedIndirect(indirectCommands_, 0, uint32_t(commands.size()));
    if(!indirectSubmitted&&graphBatch.source&&dev_->gpuHealthy()){
        // The RHI rejected this optional indirect permutation before an
        // encoded submission. Retry the identical ordinary MDI once, not
        // a graph/geometry re-selection or an expanded duplicate draw.
        ++macroSurfaceRayBudget_.stats.indirectFallbacks;graphBatch.clearBound();
        currentPipe_={};lastItem_=nullptr;
        indirectSubmitted=indirectCommands_.valid()&&
            drawModelBatch(items,count,phase,false,false,instancePalette,&appliedMacro)&&
            dev_->drawIndexedIndirect(indirectCommands_,0,uint32_t(commands.size()));
    }
    if (!indirectSubmitted) {
        if(graphBatch.source){++macroSurfaceRayBudget_.stats.drawFailures;graphBatch.clearBound();}
        if(!dev_->gpuHealthy()){macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::InvalidCommand);return true;}
        if (cpuStages) {
            cpuStages->backendSubmitMs += std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - afterUpload).count();
            ++cpuStages->backendFallbacks;
        }
        for (uint32_t n = 0; n < count; ++n)
            drawModelBatch(items + n, 1, phase);
        return true;
    }
    if(graphBatch.source){++macroSurfaceRayBudget_.stats.cpuMdiDraws;macroSurfaceRayBudget_.stats.batchMembers+=count;}
    if(macroSelectedCommands_.active()&&phase==1&&geometryMainView_&&!auxiliaryModelPass_&&!modelSubmissionMainEncoded_){
        // Consume the ACTUAL packed command vector (including a cache hit),
        // not each item's guessed range. Every command preserves firstInstance.
        const auto& bound=modelItems_[items[0]];
        uint32_t nextInstance=0;
        for(const auto& actual:commands){
            if(actual.firstInstance!=nextInstance||actual.firstInstance>count||
               !actual.instanceCount||actual.instanceCount>count-actual.firstInstance){
                macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::InvalidCommand);break;
            }
            for(uint32_t member=0;member<actual.instanceCount;++member){
                macro::SelectedOpaqueCommand cmd;
                cmd.kind=macro::SelectedOpaqueKind::CpuMdi;cmd.pipeline=currentPipe_;
                cmd.vertex=bound.vertexOverride.valid()?bound.vertexOverride:bound.model->vb;cmd.index=bound.model->ib;
                cmd.cpu=actual;cmd.instanceOrdinal=member;cmd.macroMode=appliedMacro;cmd.instancePalette=instancePalette;
                if(graphBatch.source){cmd.surfaceRay=graphBatch.members[actual.firstInstance+member];cmd.surfaceRaySource=graphBatch.source;}
                recordMacroSelectedModel(items[actual.firstInstance+member],phase,cmd);
            }
            nextInstance+=actual.instanceCount;
        }
        if(nextInstance!=count)macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::InvalidCommand);
    }
    for(uint32_t n=0;n<count;++n){
        const auto& submittedItem=modelItems_[items[n]];
        noteMacroTileDemand(submittedItem,phase,appliedMacro,false,bool(graphBatch.source));
        recordModelSubmission(submittedItem,phase,
                              ModelSubmissionKind::IndexedIndirect,currentPipe_);
    }
    const auto afterSubmit = std::chrono::steady_clock::now();
    if (cpuStages) {
        cpuStages->backendSubmitMs += std::chrono::duration<double, std::milli>(
            afterSubmit - afterUpload).count();
        ++cpuStages->submitted;
    }
    modelStats_.mdiIndirectCommandBytes +=
        commands.size() * sizeof(gfx::DrawIndexedIndirectCommand);
    if (existingIndirectBuffer) ++modelStats_.mdiIndirectPrefixOverwrites;
    if (traceIndirect) {
        static uint32_t samples = 0;
        static double sums[4] = {};
        const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        sums[0] += ms(indirectStart, afterGrouping);
        sums[1] += ms(afterGrouping, afterPipeline);
        sums[2] += ms(afterPipeline, afterUpload);
        sums[3] += ms(afterUpload, afterSubmit);
        if (++samples == 600) {
            std::fprintf(stderr,
                "[render-indirect] avg/600 grouping=%.4f pipeline=%.4f upload=%.4f backend=%.4f ms\n",
                sums[0]/samples, sums[1]/samples, sums[2]/samples, sums[3]/samples);
            samples = 0;
            for (double& v : sums) v = 0.0;
        }
    }
    if (cacheHit) {
        // Only count genuinely submitted draws. The old warm path copied
        // this complete command vector into scratch before each upload.
        ++modelStats_.mdiLayoutZeroCopySubmissions;
        modelStats_.mdiLayoutCopyAvoidedBytes +=
            commands.size() * sizeof(gfx::DrawIndexedIndirectCommand);
    }
    // U2 / texture bindings come from items[0] for the whole indirect
    // submission. In per-instance palette mode the final command may use
    // different PBR factors, so pretending its state is still bound would
    // incorrectly skip the U2 upload for the next ordinary draw.
    lastItem_ = &modelItems_[items[instancePalette ? 0u : count - 1u]];
    modelStats_.triangles += triangles;
    for (const auto& c : commands) if (c.instanceCount > 1) {
        ++modelStats_.instancedDraws;
        modelStats_.drawnInstances += c.instanceCount;
    }
    ++modelStats_.multiDrawSubmissions;
    modelStats_.indirectCommands += commands.size();
    // Count only *successful* mixed-Model CPU MDI submissions. All models
    // must share the same GPU geometry page and retain their per-instance
    // source geometry ranges; a same-model instanced batch is not cross-model.
    if (staticCrossModelBatchesEnabled_ && phase <= 1 && count > 1) {
        const Model* anchor = modelItems_[items[0]].model;
        bool differentModels = false, compatiblePage = anchor != nullptr;
        for (uint32_t n = 0; n < count && compatiblePage; ++n) {
            const auto& part = modelItems_[items[n]];
            if (!part.model || !part.rigid ||
                !(part.flags & kDrawStatic) || !part.model->geometryPoolPage ||
                part.joints >= 0 || part.morph >= 0 || part.baked ||
                part.gi != 0 || part.materialRole || part.shadowRole ||
                part.paletteMaterials || part.lodThreshold < 1.0f ||
                part.lodInvert) {
                compatiblePage = false;
                break;
            }
            if (part.model != anchor) {
                differentModels = true;
                if (!staticCrossModelPageCompatible(*anchor, *part.model))
                    compatiblePage = false;
            }
        }
        if (differentModels && compatiblePage) {
            ++modelStats_.staticCrossModelSubmissions;
            modelStats_.staticCrossModelCommands += commands.size();
            modelStats_.staticCrossModelItems += count;
        }
    }
    if (instancePalette) {
        ++modelStats_.mdiPaletteSubmissions;
        modelStats_.mdiPaletteCommands += commands.size();
    }
    ++drawCalls_;
    ++profile_.draws[size_t(phase)];
    profile_.instances[size_t(phase)] += count;
    profile_.triangles[size_t(phase)] += uint32_t(triangles);
    return true;
}

bool Renderer3D::queueStrataMetalIcbProbe(strata::StrataMetalIcbProbe& probe,
        const strata::GpuClusterCulling& selector,const strata::GpuMetadataScene& owner,
        const std::string& sourceKey,const Model& source,const strata::ModelAsset& asset,
        const strata::GpuSceneInstance& instance,const strata::GpuPassConfig& pass,
        const strata::GpuSelectionSubmission& selection,bool selectionVerified,
        bool rasterVerified,bool costVerified){
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    if(!selectionVerified||!rasterVerified||!costVerified||!dev_||
       strataMetalIcbRequests_.size()>=strata::kMetalIcbMaxRoster||modelSubmissionMainEncoded_||
       dev_->info().backend!=gfx::Backend::Metal||!dev_->supportsGpuEncodedIcb()||
       dev_->info().executionKind!=gfx::GpuExecutionKind::Physical||
       strataDiagnosticViewFrame_!=dev_->frameSerial()||modelItems_.empty()||modelItems_.size()>strata::kMetalIcbMaxRoster||
       !asset.sourceSeamsCertified||
       asset.primitives.size()!=1||!asset.primitives[0].geometry.seamCertified||
       !selector.ownsVerifiedMetalSelection(*dev_,selection,
           owner.findCasterMetadata(sourceKey,source,asset),instance,pass))return false;
    auto q=std::make_shared<strata::StrataMetalRendererRequest>();
    q->probe=&probe;q->selector=&selector;q->owner=&owner;q->model=&source;q->asset=&asset;
    q->key=sourceKey;q->instance=instance;q->view=pass;q->selection=selection;
    // Match an unambiguous original renderer item; coincident instances
    // cannot be distinguished by a source/transform receipt alone.
    q->item=strata::uniqueMetalIcbItem(modelItems_.size(),&source,instance.objectToWorld,
        [&](uint32_t i){const auto& it=modelItems_[i];return strata::MetalIcbRosterEntry{it.model,it.world.m};});
    q->rosterSize=modelItems_.size();
    if(!strata::canQueueMetalIcbKey(q->rosterSize,strataMetalIcbRequests_.size(),
        {q->item,q->probe,instance.instanceToken},[&](size_t i){
            const auto& old=*strataMetalIcbRequests_[i];
            return strata::MetalIcbRequestKey{old.item,old.probe,old.instance.instanceToken};
        })||!strataMetalIcbItemEligible(q->item,*q))return false;
    strataMetalIcbRequests_.push_back(std::move(q));
    return true;
#else
    (void)probe;(void)selector;(void)owner;(void)sourceKey;(void)source;(void)asset;
    (void)instance;(void)pass;(void)selection;(void)selectionVerified;(void)rasterVerified;(void)costVerified;
    return false;
#endif
}

strata::StrataMetalRendererRequest* Renderer3D::findStrataMetalIcbRequest(uint32_t item)const{
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    for(const auto& q:strataMetalIcbRequests_)if(q->item==item)return q.get();
#else
    (void)item;
#endif
    return nullptr;
}

bool Renderer3D::strataMetalIcbItemEligible(uint32_t item,const strata::StrataMetalRendererRequest& q)const{
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    if(!dev_||!dev_->gpuHealthy()||
       !dev_->supportsGpuEncodedIcb()||dev_->info().backend!=gfx::Backend::Metal||
       item!=q.item||item>=modelItems_.size()||modelItems_.size()!=q.rosterSize||
       !geometryMainView_||auxiliaryModelPass_||macroReceiverMrtPass_||
       quality_!=ShadowQuality::Off||lights.reflectionsWanted()||reflectionProbesBound()||
       modelEnvironment_.valid()||dynamicGiAtlas_.valid()||modelVirtualTextureResolver_||
       drawCallDebug_||studioDebugMode_||lumaMaterialCapture_||lumaSurfaceCapture_||
       surfaceGBufferRequested_||surfaceGBufferPass_||sceneSelectionOutline_||selectionMaskPass_||
       rtReflectionsFrame_||macroSurfaceRayEnabled_||macroTemporalTracking_||macroOpaqueTilePass_||
       macroSurfaceRayMainPass_||macroSelectedCommands_.active()||
       aoReplayCapture_||aoReplayExecuting_||aoMotionRasterPass_||aoMotionDeformedRasterPass_||
       !strataDiagnosticViewFrame_||strataDiagnosticViewFrame_!=dev_->frameSerial())return false;
    const auto& it=modelItems_[item];
    return it.model&&it.model==q.model&&it.prim&&it.mat&&it.inView&&it.rigid&&
        it.nodeIndex==0&&it.meshIndex==0&&it.primitiveIndex==0&&
        it.model->meshes.size()==1&&it.model->meshes[0].primitives.size()==1&&
        it.prim==&it.model->meshes[0].primitives[0]&&it.prim->material>=0&&
        size_t(it.prim->material)<it.model->materials.size()&&
        it.mat==&it.model->materials[size_t(it.prim->material)]&&
        it.firstIndex==it.prim->firstIndex&&it.indexCount==it.prim->indexCount&&
        it.joints<0&&it.morph<0&&!it.baked&&!it.gi&&!it.paletteMaterials&&
        !it.materialRole&&!it.shadowRole&&!it.particleSide&&!it.gpuLodAvailable&&
        !it.vertexOverride.valid()&&!it.displacedVertexSource&&!it.geometry.occlusion&&
        !it.gpuIndexed.valid()&&!it.gpuShadowIndexed.valid()&&
        it.mat->shading==ShadingModel::Pbr&&it.mat->alpha==AlphaMode::Opaque&&
        !it.mat->transparent&&!it.mat->shaderGraph&&!it.mat->macroSurfaceRay&&
        !macro::fusedMacroMaterialEnabled(*it.mat)&&!subsurfaceShaderActive(*it.mat)&&
        !transparentItem(it.flags)&&!(it.flags&(kDrawUnlit|kDrawFadeDepth|kDrawActorReveal))&&
        it.tint.w>=.99f&&it.outline.w==0.f&&it.dissolve<=0.f&&
        it.lodThreshold>=1.f&&!it.lodInvert&&q.view.width==sceneW_&&q.view.height==sceneH_&&
        q.view.clipDepthZeroToOne==dev_->info().clipDepthZeroToOne&&
        !std::memcmp(q.view.viewProjection.m,viewProj_.m,sizeof(viewProj_.m))&&
        !std::memcmp(q.instance.objectToWorld,it.world.m,sizeof(it.world.m));
#else
    (void)item;(void)q;return false;
#endif
}

bool Renderer3D::prepareStrataMetalIcbProbe(){
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    bool any=false;
    for(const auto& request:strataMetalIcbRequests_){
        auto& q=*request;
        if(!strataMetalIcbItemEligible(q.item,q))continue;
        if(!q.prepared){
            packModelInstance(modelItems_[q.item],1,{1,1,1,1},q.row.data());
            q.prepared=q.probe->prepare(*dev_,*q.selector,*q.owner,q.key,*q.model,*q.asset,
                q.instance,q.view,q.selection,q.row);
            if(q.prepared)++modelStats_.strataMetalIcbPrepared;
        }
        any=any||q.prepared;
        if(!dev_->gpuHealthy())break;
    }
    return any;
#else
    return false;
#endif
}

bool Renderer3D::submitStrataMetalIcbProbe(uint32_t item,int phase){
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    if(phase!=1||!geometryMainView_||auxiliaryModelPass_)return false;
    auto* request=findStrataMetalIcbRequest(item);
    if(!request)return false;
    auto& q=*request;
    const auto previousError=modelError_;
    bool ok=false;
    if(q.prepared&&strataMetalIcbItemEligible(item,q)){
        strata::MetalIcbInstanceRow current{};
        packModelInstance(modelItems_[item],1,{1,1,1,1},current.data());
        if(q.probe->matches(*dev_,*q.owner,q.key,*q.model,*q.asset,q.instance,q.view,current)){
            // Existing PBR path binds the real pipeline, textures, samplers,
            // U1..U7 and pooled geometry. The ICB owns only instance rows
            // and selected index commands. Do not issue a CPU draw here.
            struct UniformBinding {gfx::Device& d;~UniformBinding(){d.setGpuIcbUniformBinding(false);}} binding{*dev_};
            dev_->setGpuIcbUniformBinding(true);
            currentPipe_={};lastItem_=nullptr;
            uint8_t appliedMacro=0;
            const bool bound=drawModelBatch(&item,1,phase,false,true,false,&appliedMacro,
                nullptr,0,-1,nullptr,{},0,nullptr,nullptr,false,true);
            if(bound&&!appliedMacro&&dev_->gpuHealthy())
                ok=q.probe->execute(*dev_,*q.owner,q.key,*q.model,*q.asset,q.instance,q.view,current);
        }
    }
    if(!ok){
        ++modelStats_.strataMetalIcbFallbacks;currentPipe_={};lastItem_=nullptr;
        if(dev_->gpuHealthy())modelError_=previousError;
        return false;
    }
    ++modelStats_.strataMetalIcbSubmitted;
    recordModelSubmission(modelItems_[item],phase,ModelSubmissionKind::GpuIcb,currentPipe_);
    // Native ICB may change pipeline/argument-buffer state. Force the
    // next ordinary draw to rebind rather than inherit that state.
    currentPipe_={};lastItem_=nullptr;
    ++drawCalls_;++profile_.draws[size_t(phase)];++profile_.instances[size_t(phase)];
    return true;
#else
    (void)item;(void)phase;return false;
#endif
}

void Renderer3D::prepareGpuModelDraws() {
    gpuModelCommandsReady_ = false;
    gpuModelFrame_ = 0;
    gpuModelSubmission_ = 0;
    gpuModelEligible_ = gpuModelDrawn_ = gpuModelDynamicEligible_ = gpuModelLodEligible_ = 0;
    gpuEncodedDrawCalls_ = gpuEncodedCommands_ = 0;
    gpuIcbCandidates_ = gpuIcbPrepared_ = 0;
    gpuIcbRejected_ = gpuIcbExecuteFailed_ = 0;
    gpuIcbPerCommandVtExecuted_ = gpuIcbMixedVtExecuted_ = 0;
    gpuIcbPerCommandPbrSubmitted_ = gpuIcbMixedPbrSubmitted_ = 0;
    gpuIcbGraphSubmitted_ = gpuIcbMixedGraphSubmitted_ = 0;
    gpuEncodedBatches_.clear();
    gpuEncodedCovered_.clear();
    // Invalidate previous-frame resource indices even when GPU ICB is off.
    // No table resource is owned and this never retires GPU texture handles.
    gpuMaterialResources_.beginFrame(dev_ ? dev_->frameSerial() : 0);
    gpuIcbPerCommandMaterialSubmit_ = false;
    gpuAdaptiveInstancingFallback_ = false;
    gpuPreflightGroups_ = gpuBatchCacheHits_ = gpuBatchCacheMisses_ = 0;
    gpuModelSlots_.clear();
    gpuModelRecords_.clear();
    // Keep the existing default exclusive experiment. The additional
    // mixed-generic tier is explicit, stateless and non-adaptive; no HiZ,
    // LOD fade, auxiliary or temporal receiver contract is widened here.
    const bool spatialPrepared=prepareStrataMetalIcbProbe();
    strata::MetalIcbReservations spatialReserved;
    if(spatialPrepared){
        const auto on=[](const char* name){
            const char* flag=std::getenv(name);return flag&&std::strcmp(flag,"1")==0;
        };
        if(!on("AIVERSE_SPATIUM_METAL_MIXED_GENERIC")||
           !on("AIVERSE_GPU_ENCODED_ICB")||!GpuDrawPolicy::current().explicitAuthored||
           gpuHiZEnabled_||on("AIVERSE_BATCH_AUTO")||on("AIVERSE_GPU_ICB_ADAPTIVE")||
           on("AIVERSE_ADAPTIVE_DRAW_GROUPS")||
           std::any_of(modelItems_.begin(),modelItems_.end(),[](const ModelItem& it){
               return it.gpuLodAvailable||it.gpuLodFadeWidth>0;
           }))return;
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
        for(const auto& q:strataMetalIcbRequests_)spatialReserved.reserve(q->item);
#endif
    }
    if(!dev_||!dev_->gpuHealthy())return;
    // Dynamic probe GI uses the ICB argument-buffer tex13 and inherited U6.
    // Baked lightmaps/probes and deforming/graph models keep their own fallback.

    // Feedback from the previous completed pass, sampled before counters reset.
    // This is CPU submission feedback, not measured GPU busy-time.
    static const bool autoBatch = [] {
        const char* flag = std::getenv("AIVERSE_BATCH_AUTO");
        return flag && std::strcmp(flag, "1") == 0;
    }();
    if (modelEnvironment_.valid() || reflectionProbesBound() || !gpuAuthoredDrawEnabled_ ||
        !modelMultiDrawEnabled_ || !dev_ || !GpuDrawPolicy::current().available(*dev_) || !dev_->frameSerial()) return;

    // The original static-only GPU route was useful for validating Metal
    // ICB but covered very few unit objects. Rigid non-static primitives can
    // use the same code: draw records and uniforms are refreshed each frame.
    static const bool includeRigidDynamic = [] {
        const char* value = std::getenv("AIVERSE_GPU_ICB_RIGID");
        return value && std::strcmp(value, "1") == 0;
    }();
    static const bool graphIcbEnabled=[] {
        const char* flag=std::getenv("AIVERSE_EXPERIMENTAL_ICB_SHADER_GRAPH");
        return flag && std::strcmp(flag,"1")==0;
    }();
    const bool automatic=!GpuDrawPolicy::current().explicitAuthored;
    std::vector<uint32_t> eligibleIndices;
    eligibleIndices.reserve(modelItems_.size());
    const ModelItem* approvedLod=nullptr;
    for (uint32_t i = 0; i < modelItems_.size(); ++i) {
        if(spatialReserved.contains(i))continue;
        const ModelItem& it = modelItems_[i];
        // Consecutive rigid LOD owners often share immutable mesh, material
        // and flag policy. Reuse that verdict only within this scan. Visibility,
        // motion and per-owner draw restrictions remain independent.
        if (approvedLod && it.gpuLodFadeWidth>0 && it.model==approvedLod->model &&
            it.mat==approvedLod->mat && it.flags==approvedLod->flags &&
            it.inView && !it.particleSide && it.rigid && it.prim && it.indexCount &&
            !it.gpuIndexed.valid() && !it.vertexOverride.valid() &&
            it.joints<0 && it.morph<0 && !it.baked && !it.gi && !it.materialRole &&
            !it.shadowRole && !it.paletteMaterials && !it.geometry.occlusion &&
            it.tint.w>=.99f && !it.outline.w && it.dissolve<=0) {
            eligibleIndices.push_back(i);
            continue;
        }
        // This path is deliberately conservative: only opaque rigid static
        // primitives without deformation, GI or material batching.
        // Shadows/transparent/outline passes remain on the CPU renderer.
        if (it.particleSide || !it.inView || !it.rigid || !it.prim || !it.model || !it.mat ||
            it.model->hasPortableImageAlias() || it.gpuIndexed.valid() ||
            (automatic && (!(it.flags & kDrawStatic) || it.mat->alpha!=AlphaMode::Opaque ||
              it.dissolve>0 || it.outline.w || it.mat->shaderGraph || macro::fusedMacroMaterialEnabled(*it.mat))) ||
            (macro::fusedMacroMaterialEnabled(*it.mat)&&!macroGpuIcbMaterialEligible(it)) ||
            (!includeRigidDynamic && !(it.flags & kDrawStatic)) ||
            (it.flags & (kDrawTransparent | kDrawFadeDepth | kDrawActorReveal)) ||
            it.tint.w < .99f || it.mat->transparent ||
            (it.mat->shaderGraph &&
             (!graphIcbEnabled || dynamicGiAtlas_.valid() ||
              int(matQuality_)<it.mat->shaderGraph->minQuality ||
              !gpuIcbFragmentGraphEligible(*it.mat) ||
              !supportsModelGraphSourceTextures(
                  *dev_,it.mat->shaderGraph->textures.size()) ||
              (it.mat->shaderGraph->usesVirtualTexture &&
               14+int(it.mat->shaderGraph->textures.size()) >=
                   dev_->maxFragmentTextureSlots()))) ||
            it.joints >= 0 || it.morph >= 0 || it.baked || it.vertexOverride.valid() ||
            // VIVID human shading (skin/eye/hair) uses the regular U2 with eyeOptics.
            (it.mat->shading != ShadingModel::Pbr && it.mat->shading != ShadingModel::Unlit) ||
            // Subsurface rows (U2 rows 11..15) and the SUBSURFACE permutation stay on regular draws.
            subsurfaceShaderActive(*it.mat) ||
            it.gi != 0 || it.materialRole || it.shadowRole || it.paletteMaterials ||
            // Explicit CPU occlusion policy retains its existing owner
            // regardless of the optional GPU Hi-Z path.
            it.geometry.occlusion ||
            it.model->geometry ||
            ((it.lodThreshold < 1.0f || it.lodInvert) && !(it.gpuLodFadeWidth>0)) ||
            (it.gpuLodFadeWidth>0 && (it.mat->shaderGraph || macro::fusedMacroMaterialEnabled(*it.mat))) ||
            !it.model->vb.valid() || !it.model->ib.valid() || !it.indexCount)
            continue;
        // GPU PBR ICB supports opaque models and masked models whose
        // exact R8 alpha is bound at tex15 in the argument buffer.
        // Other alpha materials keep their ordinary CPU path.
        if (it.mat->alpha != AlphaMode::Opaque &&
            !(it.mat->alpha == AlphaMode::Mask && resolvedMaterialAlphaCoverage(*it.model,*it.mat).valid()))
            continue;
        eligibleIndices.push_back(i);
        if (it.gpuLodFadeWidth>0 && it.mat->alpha==AlphaMode::Opaque)approvedLod=&it;
    }
    if (eligibleIndices.empty()) return;
    // Resolve once for this scene/viewport so the preflight, cache key,
    // exact equivalence and command encoding observe the SAME VT domain.
    // Revision changes between frames invalidate GPU batch signatures.
    static const bool gpuIcb = [] {
        const char* flag = std::getenv("AIVERSE_GPU_ENCODED_ICB");
        return flag && std::strcmp(flag, "1") == 0;
    }();
    const size_t vtCount=gpuIcb || modelVirtualTextureResolver_ ? modelItems_.size() : 0;
    std::vector<ModelVirtualTextureBinding> vtBindings(vtCount);
    std::vector<uint8_t> vtEnabled(vtCount, uint8_t(0));
    size_t acceptedCount=0;
    for (uint32_t index : eligibleIndices) {
        const auto& item=modelItems_[index];
        if (vtCount && resolveModelVirtualTexture(*item.model,*item.mat,vtBindings[index])) {
            if(macro::fusedMacroMaterialEnabled(*item.mat))continue;
            // The Metal ICB material ABI carries only the legacy 16-byte VT
            // parameters. Indexed sampling needs the 48-byte U6 contract and
            // has no ICB shader permutation. Exclude it before preflight/cache
            // construction instead of attempting an unsupported draw each frame.
            if (vtBindings[index].indexedMipTable || dynamicGiAtlas_.valid()) continue;
            vtEnabled[index] = 1;
        }
        eligibleIndices[acceptedCount++]=index;
        if (!(item.flags & kDrawStatic)) ++gpuModelDynamicEligible_;
        if (item.gpuLodAvailable) ++gpuModelLodEligible_;
    }
    eligibleIndices.resize(acceptedCount);
    gpuModelEligible_=uint32_t(acceptedCount);
    if (!gpuModelEligible_) return;
    // An additional explicit opt-in allows different VT archives for the
    // same GPU-equivalent non-graph material. It requires the actual
    // per-command Metal fragment ABI, never the ordinary homogeneous ICB.
    static const bool mixedVtGroups = [] {
        const char* mixed = std::getenv("AIVERSE_EXPERIMENTAL_ICB_MIXED_VT");
        const char* perCommand =
            std::getenv("AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_VT");
        return mixed && std::strcmp(mixed,"1")==0 &&
               perCommand && std::strcmp(perCommand,"1")==0;
    }();
    // Mixed PBR is independently opt-in for ordinary opaque
    // materials. A separate VT flag remains mandatory for virtual
    // materials. Source Shader Graph/alpha blending is still excluded.
    static const bool mixedPbrGroups = [] {
        const char* mixed=std::getenv("AIVERSE_EXPERIMENTAL_ICB_MIXED_PBR");
        const char* command=std::getenv("AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_PBR");
        return mixed && std::strcmp(mixed,"1")==0 &&
               command && std::strcmp(command,"1")==0;
    }();
    static const bool pbrVtAvailable=[] {
        const char* command=std::getenv("AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_VT");
        return command && std::strcmp(command,"1")==0;
    }();
    const auto mayMixPbr = [&](uint32_t index) {
        const auto& material=*modelItems_[index].mat;
        if (!mixedPbrGroups || (vtEnabled[index] && !pbrVtAvailable)||
            macro::fusedMacroMaterialEnabled(material))
            return false;
        if (material.shaderGraph)
            return graphIcbEnabled && gpuIcbFragmentGraphEligible(material) &&
                int(matQuality_)>=material.shaderGraph->minQuality;
        return equivalentGpuIcbPbrPipelineMaterial(material,material);
    };
    const auto pipelineMaterialCompatible=[&](const Material& a,
                                               const Material& b) {
        if (a.shaderGraph || b.shaderGraph)
            return graphIcbEnabled &&
                   equivalentGpuIcbGraphPipelineMaterial(a,b);
        return equivalentGpuIcbPbrPipelineMaterial(a,b);
    };
    const auto vtCompatible = [&](uint32_t left, uint32_t right) {
        if (mixedVtGroups && vtEnabled[left] && vtEnabled[right])
            return true; // only when both commands can use per-command VT
        return compatibleModelVirtualTextureBinding(
            vtEnabled[left]!=0,vtBindings[left],
            vtEnabled[right]!=0,vtBindings[right]);
    };
    const auto materialCompatible=[&](uint32_t left,uint32_t right) {
        const auto& a=modelItems_[left];
        const auto& b=modelItems_[right];
        const bool macroA=macro::fusedMacroMaterialEnabled(*a.mat),macroB=macro::fusedMacroMaterialEnabled(*b.mat);
        if(macroA||macroB)
            return macroA&&macroB&&a.model==b.model&&
                equivalentGpuMaterial(*a.model,*a.mat,*b.model,*b.mat);
        if (vtEnabled[left] == vtEnabled[right] &&
            mayMixPbr(left) && mayMixPbr(right))
            return pipelineMaterialCompatible(*a.mat,*b.mat);
        return equivalentGpuMaterial(*a.model,*a.mat,*b.model,*b.mat);
    };
    const auto externalMaterialHash = [&](uint32_t index) {
        const auto& item=modelItems_[index];
        uint64_t hash=mayMixPbr(index) ?
            (item.mat->shaderGraph ?
                gpuIcbGraphPipelineHash(*item.mat) :
                gpuIcbPbrPipelineHash(*item.mat)) :
            gpuMaterialStateHash(*item.model,*item.mat);
        // Exact comparison below remains authoritative, even on a hash
        // collision. The special no-VT tag distinguishes the two modes.
        const uint64_t vtHash=(vtEnabled[index] && !mixedVtGroups) ?
            modelVirtualTextureBindingHash(vtBindings[index]) : 0;
        hash ^= vtHash + 0x9e3779b97f4a7c15ULL +
                (hash << 6) + (hash >> 2);
        hash ^= vtEnabled[index] ? 0x5654524849414c4FULL : 0ULL;
        return hash;
    };
    // Prototype the actual Metal per-command argument-buffer ABI without
    // broadening group equivalence yet. It is OFF by default, and
    // heterogeneous VT grouping is a separately gated feature stage.
    static const bool perCommandVt = [] {
        const char* flag = std::getenv("AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_VT");
        return flag && std::strcmp(flag,"1")==0;
    }();
    static const bool adaptiveGpuIcb = [] {
        const char* flag = std::getenv("AIVERSE_GPU_ICB_ADAPTIVE");
        return flag && std::strcmp(flag, "1") == 0;
    }() || autoBatch;
    static const uint32_t minGpuIcbCommands = [] {
        const char* raw = std::getenv("AIVERSE_GPU_ICB_MIN_COMMANDS");
        if (!raw || !*raw) return 2u;
        char* end = nullptr;
        const long value = std::strtol(raw, &end, 10);
        return end != raw && *end == '\0' && value >= 2 && value <= 256
            ? uint32_t(value) : 2u;
    }();
    const uint32_t groupCapacity = std::max(2u, instanceLimit_);
    const uint32_t effectiveMinimum = autoBatch
        ? std::max(minGpuIcbCommands, gpuIcbAutoMinimum_)
        : gpuIcbMinimumCommands(
            gpuModelEligible_, minGpuIcbCommands, adaptiveGpuIcb);
    // In auto mode avoid costly grouping/compute for small eligible workloads.
    // Existing CPU MDI / instancing still handles every item.
    if (autoBatch && gpuIcb && gpuModelEligible_ < effectiveMinimum) return;
    if (adaptiveGpuIcb && gpuIcb && modelInstancingEnabled_ &&
        dev_->supportsGpuEncodedIcb()) {
        // First eliminate impossible groups using only resource handles and
        // draw flags. This avoids hashing material data when each compatible
        // geometry pool has fewer objects than the ICB threshold.
        std::map<std::tuple<uint32_t, uint32_t, uint32_t>, uint32_t> cheapCounts;
        for (uint32_t idx : eligibleIndices) {
            const auto& x = modelItems_[idx];
            auto& count = cheapCounts[{x.model->vb.id, x.model->ib.id, x.flags}];
            if (count < groupCapacity) ++count;
        }
        bool possible = false;
        for (const auto& [key, count] : cheapCounts)
            if (count >= effectiveMinimum) { possible = true; break; }
        if (!possible) {
            gpuAdaptiveInstancingFallback_ = true;
            return;
        }
        // GPU-state hashes are also only a necessary condition. Collisions
        // cause extra grouping, never unsafe rendering, because grouping
        // still calls equivalentGpuMaterial for exact compatibility.
        std::map<std::pair<const Model*, const Material*>, uint64_t> hashes;
        std::map<std::tuple<uint32_t, uint32_t, uint32_t, uint64_t>, uint32_t> counts;
        for (uint32_t i : eligibleIndices) {
            const auto& x = modelItems_[i];
            auto [it, fresh] = hashes.try_emplace(std::make_pair(x.model, x.mat), 0);
            if (fresh) it->second = externalMaterialHash(i);
            auto& count = counts[{x.model->vb.id, x.model->ib.id, x.flags, it->second}];
            if (count < groupCapacity) ++count;
        }
        for (const auto& [key, count] : counts)
            if (count >= effectiveMinimum) ++gpuPreflightGroups_;
        if (gpuIcbShouldFallbackToInstancing(adaptiveGpuIcb, gpuPreflightGroups_)) {
            gpuAdaptiveInstancingFallback_ = true;
            return;
        }
    }
    gpuModelSlots_.assign(modelItems_.size(), UINT32_MAX);
    gpuModelRecords_.reserve(eligibleIndices.size()+size_t(gpuModelLodEligible_));
    std::vector<GpuLodLevel> lodLevels;
    std::unordered_map<const MeshDef*,uint32_t> chainBases;
    for (uint32_t i : eligibleIndices) {
        const ModelItem& it = modelItems_[i];
        gpuModelSlots_[i]=uint32_t(gpuModelRecords_.size());
        if (it.gpuLodPart==2 && i && modelItems_[i-1].gpuLodPart==1 &&
            modelItems_[i-1].drawInvocation==it.drawInvocation &&
            modelItems_[i-1].nodeIndex==it.nodeIndex && gpuModelSlots_[i-1]!=UINT32_MAX) {
            gpuModelRecords_.push_back(gpuModelRecords_[gpuModelSlots_[i-1]]);
            auto& far=gpuModelRecords_.back();
            far.lodPart=2;
            // Both halves keep the same row even when the CPU starts a fade.
            continue;
        }
        auto& record=gpuModelRecords_.emplace_back();
        std::memcpy(record.world, it.world.m, sizeof(record.world));
        if (it.gpuLodAvailable) {
            record.command = it.gpuLodNear;
            const auto& base=it.model->meshes[it.gpuLodBaseMesh];
            const auto& meshes=it.model->meshes;
            if (base.lods.size()==1) {
                const auto& far=meshes[size_t(base.lods.front().mesh)].primitives.front();
                record.lodAlternate={far.indexCount,1u,far.firstIndex+it.model->gpuFirstIndex,
                                     record.command.baseVertex,0};
            } else {
                // Both slots and all instances reference the same immutable
                // model ranges. No geometry is generated during submission.
                auto [pos,inserted]=chainBases.try_emplace(&base,uint32_t(lodLevels.size()));
                if (inserted) {
                    if (base.lods.size()>UINT32_MAX-lodLevels.size()) return;
                    for (const auto& lod:base.lods) {
                        const auto& prim=meshes[size_t(lod.mesh)].primitives.front();
                        lodLevels.push_back({prim.firstIndex+it.model->gpuFirstIndex,prim.indexCount,lod.maxPixels});
                    }
                }
                record.lodFirst=pos->second;
                record.lodCount=uint32_t(base.lods.size());
            }
            record.lodMaxPixels = it.gpuLodMaxPixels;
            record.lodError = it.gpuLodError;
            record.lodEnabled = 1;
            record.lodScale = modelLodScale_;
            record.lodShadowPixels = it.gpuLodShadowPixels;
            record.lodFadeWidth = it.gpuLodFadeWidth;
            if (record.lodFadeWidth>0) {
                record.lodPart = it.gpuLodPart ? it.gpuLodPart : 1u;
                record.command.firstInstance=256u+(((gpuModelSlots_[i]/2)%instanceLimit_)<<6u);
            }
            // Culling and projected size must use the common base-mesh bounds,
            // not the primitive bounds of the CPU-selected LOD.
            record.boundsMin[0] = it.gpuLodBoundsMin.x;
            record.boundsMin[1] = it.gpuLodBoundsMin.y;
            record.boundsMin[2] = it.gpuLodBoundsMin.z;
            record.boundsMax[0] = it.gpuLodBoundsMax.x;
            record.boundsMax[1] = it.gpuLodBoundsMax.y;
            record.boundsMax[2] = it.gpuLodBoundsMax.z;
        } else {
            record.boundsMin[0] = it.prim->boundsMin.x;
            record.boundsMin[1] = it.prim->boundsMin.y;
            record.boundsMin[2] = it.prim->boundsMin.z;
            record.boundsMax[0] = it.prim->boundsMax.x;
            record.boundsMax[1] = it.prim->boundsMax.y;
            record.boundsMax[2] = it.prim->boundsMax.z;
            record.command.indexCount = it.indexCount;
            record.command.instanceCount = 1;
            record.command.firstIndex = it.firstIndex + it.model->gpuFirstIndex;
            record.command.baseVertex = int32_t(it.model->gpuBaseVertex);
            record.command.firstInstance = 0;
        }
        record.enabled = 1;
        // A settled CPU fallback has a single item. Still submit both GPU
        // candidates, so the compute pass alone controls the transition.
        // During a CPU fade each fallback item already supplies one slot.
        if (record.lodFadeWidth>0 && !it.gpuLodPart) {
            gpuModelRecords_.push_back(record);
            gpuModelRecords_.back().lodPart=2;
        }
    }
    auto prepareGpuCommands = [&]() {
        gpuModelFrame_ = dev_->frameSerial();
        gpuModelCommandsReady_ = gpuModelCommands_.prepare(
            *dev_, gpuModelRecords_, viewProj_, gpuModelFrame_,
            &gpuModelSubmission_, uint32_t(std::max(sceneW_, 0)),
            uint32_t(std::max(sceneH_, 0)), lodLevels);
        return gpuModelCommandsReady_;
    };
    // The original single-draw experiment can still be tested separately,
    // but adaptive mode must never pay its compute cost when no ICB group
    // is large enough to justify GPU execution.
    if (!gpuIcb) {
        if (!adaptiveGpuIcb) prepareGpuCommands();
        return;
    }
    // Requesting GPU ICB without the explicit safety gate falls back
    // directly to CPU instancing/MDI, not extra GPU single-draw compute.
    if (!dev_->supportsGpuEncodedIcb()) return;
    if (!modelInstancingEnabled_) return;

    // Pooling means different Model/Material objects can share the same GPU
    // vertex/index buffers and exact material state. Group by *GPU state*,
    // not pointer identity, otherwise static scene props never reach 2 draws.
    // Hash is only a prefilter: exact equivalence is required to avoid
    // mixing samplers, textures, material params, or shader variants.
    struct Group {
        uint64_t materialHash = 0;
        std::vector<uint32_t> items;
    };
    // The stable plan stores ONLY model-item indices and GPU-state signatures.
    // Transforms/instance payloads are never cached here. A new viewport,
    // reordered scene, asset reload or material mutation invalidates the plan.
    std::vector<GpuBatchPlanItem> signature;
    signature.reserve(eligibleIndices.size());
    std::map<std::pair<const Model*, const Material*>, uint64_t> cachedMaterialHashes;
    std::vector<uint64_t> hashes(modelItems_.size(), 0);
    for (uint32_t item : eligibleIndices) {
        const auto& m = modelItems_[item];
        const auto key = std::make_pair(m.model, m.mat);
        auto [cached, fresh] = cachedMaterialHashes.try_emplace(key, 0);
        if (fresh) cached->second = externalMaterialHash(item);
        const uint64_t hash = cached->second;
        hashes[item] = hash;
        signature.push_back({m.model, m.mat, item, m.flags,
            m.model->vb.id, m.model->ib.id,
            m.model->baked.tex.id, m.model->morphTex.id, hash});
    }
    std::vector<Group> groups;
    bool cacheValid = gpuBatchPlan_.signature == signature;
    if (cacheValid) {
        // Hashes are a prefilter, not a correctness guarantee. Revalidate the
        // material equivalence of every cached group before using it.
        size_t verified = 0;
        for (const auto& members : gpuBatchPlan_.groups) {
            if (members.empty()) { cacheValid = false; break; }
            const auto& first = modelItems_[members.front()];
            for (uint32_t member : members) {
                if (member >= modelItems_.size()||spatialReserved.contains(member)) { cacheValid = false; break; }
                const auto& candidate = modelItems_[member];
                if (first.model->vb != candidate.model->vb ||
                    first.model->ib != candidate.model->ib ||
                    first.flags != candidate.flags ||
                    !vtCompatible(members.front(),member) ||
                    !materialCompatible(members.front(),member)) {
                    cacheValid = false;
                    break;
                }
                ++verified;
            }
            if (!cacheValid) break;
        }
        if (verified != eligibleIndices.size()) cacheValid = false;
    }
    if (cacheValid) {
        ++gpuBatchCacheHits_;
        groups.reserve(gpuBatchPlan_.groups.size());
        for (const auto& members : gpuBatchPlan_.groups)
            groups.push_back({hashes[members.front()], members});
    } else {
        ++gpuBatchCacheMisses_;
        groups.reserve(eligibleIndices.size() / 2 + 1);
        std::unordered_map<uint64_t, std::vector<size_t>> groupsByHash;
        groupsByHash.reserve(eligibleIndices.size() / 4 + 1);
        for (uint32_t item : eligibleIndices) {
            const auto& m = modelItems_[item];
            const uint64_t hash = hashes[item];
            bool found = false;
            auto& bucket = groupsByHash[hash];
            for (size_t groupIndex : bucket) {
                auto& group = groups[groupIndex];
                const auto& first = modelItems_[group.items.front()];
                if (first.model->vb != m.model->vb ||
                    first.model->ib != m.model->ib ||
                    first.model->baked.tex != m.model->baked.tex ||
                    first.model->morphTex != m.model->morphTex ||
                    first.flags != m.flags ||
                    !vtCompatible(group.items.front(),item) ||
                    !materialCompatible(group.items.front(),item))
                    continue;
                group.items.push_back(item);
                found = true;
                break;
            }
            if (!found) {
                bucket.push_back(groups.size());
                groups.push_back({hash, {item}});
            }
        }
        gpuBatchPlan_.signature = std::move(signature);
        gpuBatchPlan_.groups.clear();
        gpuBatchPlan_.groups.reserve(groups.size());
        for (const auto& group : groups)
            gpuBatchPlan_.groups.push_back(group.items);
    }
    gpuEncodedCovered_.assign(modelItems_.size(), 0);
    // GPU encoding has a compute-dispatch cost per batch, unlike CPU MDI.
    // Keep this threshold separately tunable; default 2 preserves the
    // previously validated path and permits a controlled 4/8/16 sweep.
    // Decide the entire GPU stage before uploading any draw-record buffers.
    // The previous implementation always ran compute even if adaptive policy
    // selected zero ICB groups, wasting work for the CPU fallback.
    static const bool groupAdaptive = [] {
        const char* flag = std::getenv("AIVERSE_ADAPTIVE_DRAW_GROUPS");
        return flag && std::strcmp(flag, "1") == 0;
    }();
    // Reuse a tiny CPU scratch array instead of allocating an unordered_set
    // for every batch. Stop as soon as the group reaches the ICB threshold.
    std::vector<const Primitive*> uniquePrimitives;
    uniquePrimitives.reserve(effectiveMinimum);
    auto gpuGroupRuns = [&](const std::vector<uint32_t>& indices,
                            size_t begin, size_t end) {
        uniquePrimitives.clear();
        for (size_t j = begin; j < end; ++j) {
            const Primitive* prim = modelItems_[indices[j]].prim;
            if (std::find(uniquePrimitives.begin(), uniquePrimitives.end(), prim) ==
                uniquePrimitives.end()) {
                uniquePrimitives.push_back(prim);
                if (uniquePrimitives.size() >= effectiveMinimum) break;
            }
        }
        return uint32_t(uniquePrimitives.size());
    };
    bool hasSuitableGroup = false;
    for (const auto& group : groups) {
        const size_t count = std::min(group.items.size(), size_t(groupCapacity));
        if (count < size_t(effectiveMinimum)) continue;
        if (groupAdaptive && !shouldUseGpuIcb(uint32_t(count),
                gpuGroupRuns(group.items, 0, count), effectiveMinimum)) continue;
        hasSuitableGroup = true;
        break;
    }
    if (gpuIcbShouldFallbackToInstancing(adaptiveGpuIcb, hasSuitableGroup ? 1u : 0u)) {
        gpuAdaptiveInstancingFallback_ = true;
        return;
    }
    if (!prepareGpuCommands()) return;
    for (auto& group : groups) {
        const auto& indices = group.items;
        for (size_t first = 0; first < indices.size();) {
            const size_t end = std::min(indices.size(), first + groupCapacity);
            // Do not spend a GPU compute dispatch for undersized groups.
            // Remaining items fall back to conventional instancing.
            if (end - first < effectiveMinimum) break;
            if (groupAdaptive && !shouldUseGpuIcb(uint32_t(end - first),
                    gpuGroupRuns(indices, first, end), effectiveMinimum)) {
                first = end; // leave these models for CPU instancing/MDI
                continue;
            }
            gpuIcbSourceSlotsScratch_.clear();
            gpuIcbSourceSlotsScratch_.reserve(end - first);
            for (size_t j = first; j < end; ++j)
                gpuIcbSourceSlotsScratch_.push_back(gpuModelSlots_[indices[j]]);
            ++gpuIcbCandidates_;
            // One contiguous GPU Instance record per command. The Metal vertex
            // shader fetches it by baseInstance, so no per-batch U0 upload is
            // necessary when binding the GPU_INSTANCE_BUFFER permutation.
            gpuIcbInstancesScratch_.resize((end - first) * 36u);
            std::fill(gpuIcbInstancesScratch_.begin(), gpuIcbInstancesScratch_.end(), 0.0f);
            // Preparation precedes PRISMA scene admission. Populate the
            // otherwise-unused lod.z lane only for bounded opt-in views;
            // ordinary non-palette GPU shaders never consume this lane.
            const char* receiverFlag=std::getenv("AIVERSE_MACRO_TEMPORAL_RECEIVERS");
            const char* mrtFlag=std::getenv("AIVERSE_MACRO_TEMPORAL_MRT");
            const bool receiverOwners=receiverFlag&&std::strcmp(receiverFlag,"1")==0&&
                mrtFlag&&std::strcmp(mrtFlag,"1")==0&&
                macro::temporalReceiverBudget(sceneW_,sceneH_,modelItems_.size());
            for (size_t j = first; j < end; ++j)
                packModelInstance(modelItems_[indices[j]], 1, {1, 1, 1, 1},
                                  gpuIcbInstancesScratch_.data() + (j - first) * 36u,
                                  receiverOwners?macro::selectedOpaqueOwner(false,indices[j]):0u);
            static_assert(macro::maxTemporalReceiverSources==gfx::maxCompactIcbReceiverOwners);
            const uint32_t receiverOwnerMask=receiverOwners?
                gfx::compactIcbReceiverOwnerMask(gpuIcbInstancesScratch_.data(),
                    gpuIcbInstancesScratch_.size()*sizeof(float),uint32_t(end-first)):0;
            // With two independent opt-ins a GPU group may contain
            // different VT archive bindings, but never different
            // source PBR materials or shader permutations. Exact per-item
            // ticket validation below remains mandatory at execution.
            const bool materialMode = perCommandVt && vtEnabled[indices[first]];
            const bool pbrMode = mayMixPbr(indices[first]) &&
                pipelineMaterialCompatible(
                    *modelItems_[indices[first]].mat,
                    *modelItems_[indices[first]].mat);
            std::vector<gfx::GpuIcbVirtualMaterial> commandMaterials;
            std::vector<gfx::GpuIcbPbrMaterial> ordinaryPbrMaterials;
            std::vector<GpuMaterialResourceTicket> commandTickets;
            bool materialSnapshotValid=true;
            if (materialMode || pbrMode) {
                commandMaterials.reserve(materialMode ? end-first : 0);
                ordinaryPbrMaterials.reserve(!materialMode ? end-first : 0);
                commandTickets.reserve(end-first);
                for (size_t j=first;j<end;++j) {
                    const uint32_t index=indices[j];
                    const auto& item=modelItems_[index];
                    const auto& binding=vtBindings[index];
                    if (vtEnabled[index] != uint8_t(materialMode) ||
                        (materialMode && !binding.valid()) ||
                        (pbrMode &&
                         !pipelineMaterialCompatible(
                             *modelItems_[indices[first]].mat,*item.mat))) {
                        materialSnapshotValid=false;
                        break;
                    }
                    gfx::GpuIcbVirtualMaterial virtualDescriptor;
                    if (materialMode) {
                        virtualDescriptor.physicalAtlas=binding.physicalAtlas;
                        virtualDescriptor.pageTable=binding.pageTable;
                        virtualDescriptor.params[0]=float(binding.layer);
                        virtualDescriptor.params[1]=binding.gutterPixels;
                        virtualDescriptor.params[2]=float(uint32_t(binding.addressU));
                        virtualDescriptor.params[3]=float(uint32_t(binding.addressV));
                        if(item.mat->alpha==AlphaMode::Mask)
                            virtualDescriptor.alphaCoverage=resolvedMaterialAlphaCoverage(*item.model,*item.mat);
                    }
                    gfx::GpuIcbPbrMaterial ordinaryDescriptor;
                    if (pbrMode) {
                        const auto textures=gpuPbrSourceTextures(
                            *item.model,*item.mat,white_,black_,flatNormal_);
                        const auto u2=packGpuPbrMaterialU2(*item.mat,resolvedLinearEmissive(*item.model,*item.mat),resolvedLinearBaseColor(*item.model,*item.mat),resolvedBc5Normal(*item.model,*item.mat));
                        std::memcpy(ordinaryDescriptor.u2.data(),&u2,sizeof(u2));
                        ordinaryDescriptor.textures=textures;
                        if (item.mat->shaderGraph) {
                            ordinaryDescriptor.graphTextureCount=uint32_t(
                                item.mat->shaderGraph->textures.size());
                            ordinaryDescriptor.graphTextures=gpuGraphSourceTextures(
                                *item.model,*item.mat,white_);
                        }
                        if (materialMode) {
                            virtualDescriptor.hasPbr=true;
                            virtualDescriptor.pbrTextures=textures;
                            virtualDescriptor.pbrU2=ordinaryDescriptor.u2;
                            virtualDescriptor.graphTextureCount=
                                ordinaryDescriptor.graphTextureCount;
                            virtualDescriptor.graphTextures=
                                ordinaryDescriptor.graphTextures;
                        }
                    }
                    GpuMaterialResourceBinding snapshot;
                    snapshot.virtualTextureEnabled=materialMode;
                    if (materialMode) {
                        snapshot.virtualTexture=binding;
                        snapshot.alphaCoverage=virtualDescriptor.alphaCoverage;
                    }
                    snapshot.pbrEnabled=pbrMode;
                    if (pbrMode) {
                        snapshot.pbrTextures=ordinaryDescriptor.textures;
                        snapshot.pbrU2=ordinaryDescriptor.u2;
                        snapshot.graphTextureCount=ordinaryDescriptor.graphTextureCount;
                        snapshot.graphTextures=ordinaryDescriptor.graphTextures;
                    }
                    const auto ticket=gpuMaterialResources_.intern(snapshot);
                    if (!ticket.valid() ||
                        (materialMode && !virtualDescriptor.valid()) ||
                        (pbrMode && !ordinaryDescriptor.valid())) {
                        materialSnapshotValid=false;
                        break;
                    }
                    if (materialMode) commandMaterials.push_back(virtualDescriptor);
                    else ordinaryPbrMaterials.push_back(ordinaryDescriptor);
                    commandTickets.push_back(ticket);
                }
            }
            if (!materialSnapshotValid) {
                ++gpuIcbRejected_;
                first=end; // preserve all items for normal CPU fallback
                continue;
            }
            const auto output=gpuModelCommands_.output(
                gpuModelFrame_,gpuModelSubmission_);
            const auto vb=modelItems_[indices[first]].model->vb;
            const auto ib=modelItems_[indices[first]].model->ib;
            const uint32_t token=materialMode ?
                dev_->prepareGpuEncodedIndexedIcbWithVirtualMaterials(
                    output,vb,ib,gpuIcbSourceSlotsScratch_.data(),uint32_t(gpuIcbSourceSlotsScratch_.size()),
                    gpuIcbInstancesScratch_.data(),gpuIcbInstancesScratch_.size()*sizeof(float),
                    commandMaterials.data()) :
                pbrMode ?
                dev_->prepareGpuEncodedIndexedIcbWithPbrMaterials(
                    output,vb,ib,gpuIcbSourceSlotsScratch_.data(),uint32_t(gpuIcbSourceSlotsScratch_.size()),
                    gpuIcbInstancesScratch_.data(),gpuIcbInstancesScratch_.size()*sizeof(float),
                    ordinaryPbrMaterials.data()) :
                dev_->prepareGpuEncodedIndexedIcb(
                    output,vb,ib,gpuIcbSourceSlotsScratch_.data(),uint32_t(gpuIcbSourceSlotsScratch_.size()),
                    gpuIcbInstancesScratch_.data(),gpuIcbInstancesScratch_.size()*sizeof(float));
            if (token) {
                GpuEncodedBatch group;
                group.items.assign(indices.begin() + first, indices.begin() + end);
                group.token = token;
                group.macroReceiverOwnerMask=receiverOwnerMask;
                group.perCommandVt = materialMode;
                group.perCommandPbr = pbrMode;
                group.shaderGraph = pbrMode &&
                    modelItems_[indices[first]].mat->shaderGraph != nullptr;
                const auto& macroLeader=modelItems_[indices[first]];
                group.fusedMacro=macro::fusedMacroMaterialEnabled(*macroLeader.mat);
                if(pbrMode||group.fusedMacro)group.pbrPipelineSnapshot=*macroLeader.mat;
                if(group.fusedMacro){
                    group.macroNormalTexture=resolvedMaterialTexture(*macroLeader.model,*macroLeader.mat,&Material::normalTex);
                    group.macroHeightTexture=macro::residentHeightReliefTexture(*dev_,*macroLeader.model,*macroLeader.mat);
                    group.macroGeometryRevision=macroLeader.model->geometryRevision;
                    group.macroMaterialRevision=macroLeader.model->materialRevision;
                }
                if (materialMode) {
                    const auto& reference=vtBindings[indices[first]];
                    for (size_t j=first+1;j<end;++j)
                        if (!(reference == vtBindings[indices[j]])) {
                            group.mixedVtResources = true;
                            break;
                        }
                }
                if (pbrMode && commandTickets.size()>1) {
                    GpuMaterialResourceBinding firstSignature;
                    gpuMaterialResources_.resolve(commandTickets.front(),firstSignature);
                    for (size_t j=1;j<commandTickets.size();++j) {
                        GpuMaterialResourceBinding candidate;
                        if (!gpuMaterialResources_.resolve(commandTickets[j],candidate) ||
                            firstSignature.pbrTextures != candidate.pbrTextures ||
                            firstSignature.pbrU2 != candidate.pbrU2 ||
                            firstSignature.graphTextureCount != candidate.graphTextureCount ||
                            firstSignature.graphTextures != candidate.graphTextures) {
                            group.mixedPbrResources=true;
                            if (firstSignature.graphTextureCount != candidate.graphTextureCount ||
                                firstSignature.graphTextures != candidate.graphTextures)
                                group.mixedGraphSources=true;
                        }
                    }
                }
                group.perCommandTickets = std::move(commandTickets);
                group.usesVirtualTexture = vtEnabled[indices[first]] != 0;
                group.virtualTexture = vtBindings[indices[first]];
                const auto& firstModel = modelItems_[indices[first]];
                if(firstModel.mat->alpha==AlphaMode::Mask)
                    group.alphaCoverage=resolvedMaterialAlphaCoverage(*firstModel.model,*firstModel.mat);
                if (materialMode || pbrMode) {
                    // First ticket is retained for legacy introspection;
                    // execution validates every per-item resource snapshot.
                    group.materialResources = group.perCommandTickets.front();
                } else {
                    GpuMaterialResourceBinding snapshot;
                    snapshot.alphaCoverage = group.alphaCoverage;
                    snapshot.virtualTextureEnabled = group.usesVirtualTexture;
                    if (group.usesVirtualTexture)
                        snapshot.virtualTexture = group.virtualTexture;
                    group.materialResources = gpuMaterialResources_.intern(snapshot);
                }
                if (!group.materialResources.valid()) {
                    // ICB was encoded but will not be submitted. A full or
                    // invalid staging table must never weaken batch checks.
                    ++gpuIcbRejected_;
                } else {
                    ++gpuIcbPrepared_;
                    gpuEncodedBatches_.push_back(std::move(group));
                }
            } else ++gpuIcbRejected_;
            first = end;
        }
    }
    // A single command-encoder end creates the compute->render dependency
    // for all groups, instead of opening/closing one encoder per ICB batch.
    dev_->finishGpuEncodedIcbPreparation();
    if (autoBatch) {
        // Hysteresis: favour the CPU for sustained failed prepares and only
        // probe GPU encoding again after workload grows. Never disable
        // ordinary draw fallback or bypass material/geometry validation.
        if (gpuIcbPrepared_ && !gpuIcbRejected_) {
            gpuIcbAutoMisses_ = 0;
            if (gpuIcbAutoMinimum_ > 64)
                gpuIcbAutoMinimum_ = std::max(64u, gpuIcbAutoMinimum_ / 2u);
        } else if (gpuIcbCandidates_) {
            if (++gpuIcbAutoMisses_ >= 3) {
                gpuIcbAutoMinimum_ = std::min(256u, gpuIcbAutoMinimum_ * 2u);
                gpuIcbAutoMisses_ = 0;
            }
        }
    }
}

void Renderer3D::prepareStrataAuxiliaryGpuPackets(
        GpuIndexedPass pass,const mat4& projection,int width,int height) {
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    if(!dev_ || !dev_->gpuHealthy() ||
       dev_->info().backend!=gfx::Backend::Vulkan ||
       !dev_->supportsCompute() || !dev_->supportsMultiDrawIndirect() ||
       !dev_->frameSerial() || width<=0 || height<=0 ||
       (pass!=GpuIndexedPass::SpotShadow &&
        pass!=GpuIndexedPass::PlanarReflection))return;
    // This is called before renderSpotShadow()/beginReflection() starts a
    // graphics pass. Compute cannot be encoded during an active Vulkan
    // render pass; all dependent draw commands remain owned by Renderer3D.
    for(auto& item:modelItems_){
        auto& destination=pass==GpuIndexedPass::SpotShadow
            ? item.gpuSpotShadowIndexed:item.gpuReflectionIndexed;
        destination={};
        const auto& source=item.gpuIndexed;
        if(!source.valid() || source.spatialBatch || !source.metadata.valid() ||
           !source.selector ||
           (pass==GpuIndexedPass::SpotShadow &&
            (!source.allowSpotShadow || !item.castShadow)) ||
           (pass==GpuIndexedPass::PlanarReflection &&
            !source.allowReflection) ||
           !item.model || !item.prim || !item.mat ||
           item.model->vb!=source.vertex ||
           item.model->ib!=source.index ||
           item.model->geometryRevision!=source.geometryRevision ||
           item.model->materialRevision!=source.materialRevision ||
           source.sourceMesh!=0 ||
           item.model->meshes.size()!=1 ||
           source.sourcePrimitive>=item.model->meshes[0].primitives.size() ||
           item.prim!=&item.model->meshes[0].primitives[
               source.sourcePrimitive] ||
           source.expectedMaterial>=item.model->materials.size() ||
           item.mat!=&item.model->materials[source.expectedMaterial] ||
           !item.rigid || item.joints>=0 || item.morph>=0 ||
           item.baked || item.mat->shaderGraph ||
           item.mat->alpha!=AlphaMode::Opaque ||
           item.mat->transparent || item.gi!=0 ||
           item.materialRole || item.paletteMaterials ||
           !(item.flags&kDrawStatic) || transparentItem(item.flags) ||
           item.dissolve>0.f || item.tint.w<.99f ||
           std::memcmp(item.world.m,source.selectedWorld.m,
                       sizeof(source.selectedWorld.m))!=0)
            continue;
        const uint64_t originalFirstIndex=
            uint64_t(item.model->gpuFirstIndex)+source.sourceFirstIndex;
        if(originalFirstIndex>UINT32_MAX || !source.sourceIndexCount)
            continue;
        strata::GpuPassConfig config{};
        config.viewProjection=projection;
        config.width=width;
        config.height=height;
        config.clipDepthZeroToOne=dev_->info().clipDepthZeroToOne;
        config.frustumCull=true;
        config.errorThresholdPixels=source.errorThresholdPixels;
        config.maxOutputClusters=source.commandCapacity;
        if(source.lodHysteresisFraction>0.f){
            config.hysteresisFraction=source.lodHysteresisFraction;
            config.temporalNodeCount=source.temporalNodeCount;
            config.temporalRevision=source.temporalRevision;
            config.temporalPassId=pass==GpuIndexedPass::SpotShadow
                ? 3u : 4u; // separate spot and mirrored-camera masks
        }
        config.baseVertex=source.sourceBaseVertex;
        config.gpuFallbackEnabled=true;
        config.gpuFallbackFirstIndex=uint32_t(originalFirstIndex);
        config.gpuFallbackIndexCount=source.sourceIndexCount;
        config.gpuFallbackBaseVertex=source.sourceBaseVertex;
        const auto instance=strata::makeGpuSceneInstance(
            item.world,source.sourcePrimitive,source.instanceToken,true);
        strata::GpuSelectionSubmission selected{};
        if(!source.selector->dispatch(*dev_,source.metadata,{instance},
                                     config,dev_->frameSerial(),selected) ||
           !selected.gpuIndirectPrepared() ||
           selected.submittedInstances!=1 ||
           selected.capacity!=source.commandCapacity ||
           selected.frameSerial!=dev_->frameSerial())
            continue;
        destination=source;
        destination.commands=selected.indirect;
        destination.pass=pass;
        destination.viewProjection=projection;
        destination.viewWidth=width;
        destination.viewHeight=height;
        if(pass==GpuIndexedPass::SpotShadow)
            ++modelStats_.strataGpuSpotShadowPrepared;
        else ++modelStats_.strataGpuReflectionPrepared;
    }
#else
    (void)pass;(void)projection;(void)width;(void)height;
#endif
}

// The checked direct path deliberately uses the renderer's actual
// selected ModelItem, not another traversal of model nodes or ECS.
bool Renderer3D::modelMacroReceiverCandidate(const ModelItem& it)noexcept{
    return it.sunVsmResidentRasterRole==SunVsmResidentRasterRole::Ordinary&&
        it.mat&&it.shadowRole!=2&&it.materialRole!=1&&
        (macro::analyticSurfaceEnabled(it.mat->macro)||macro::heightReliefProfileEnabled(it.mat->macro));
}

void Renderer3D::cancelCheckedModelMacroReceivers()noexcept{
    checkedModelMacroPlan_={};checkedModelMacroItems_.clear();
    checkedModelMacroFrame_=checkedModelMacroFence_=0;
}

bool Renderer3D::prepareCheckedModelMacroReceivers(CheckedSurfaceReceiverPlan plan,
        const std::function<bool(const Model&,const Material&)>& retainedSource){
    if(checkedModelMacroPlan_.valid()||!plan.valid()||!retainedSource||
       !checkedMacroReliefVisibilityAvailable()||!dev_->canUpdateSharedBuffers()||
       !dev_->frameSerial()||!dev_->gpuSubmissionFence()||modelSubmissionMainEncoded_||
       checkedReceiverFrame_.plan().valid()||macroOpaqueTilePass_||modelItems_.size()>65536||
       lumaMaterialCapture_||lumaSurfaceCapture_||auxiliaryModelPass_||!geometryMainView_)return false;
    const auto cameraView=cam_.view();
    const float3 toward=normalize(float3{cameraView.at(2,0),cameraView.at(2,1),cameraView.at(2,2)});
    const auto frame=dev_->frameSerial(),fence=dev_->gpuSubmissionFence();
    std::vector<CheckedModelMacroItem> next;
    // At most the existing procedural triangle budget in selected
    // primitives. Only the opted-in view pays this validation/prewarm.
    constexpr size_t maxItems=8192;
    constexpr std::array<int Material::*,6> sampled{&Material::baseTex,&Material::mrTex,&Material::normalTex,
        &Material::occlusionTex,&Material::emissiveTex,&Material::teamTex};
    struct CaptureScope{
        bool& material;bool& surface;
        ~CaptureScope(){material=false;surface=false;}
    } capture{lumaMaterialCapture_,lumaSurfaceCapture_};
    try{
        for(uint32_t i=0;i<modelItems_.size();++i){
            const auto& it=modelItems_[i];
            if(!modelMacroReceiverCandidate(it))continue;
            if(next.size()>=maxItems||!it.model||!it.prim||!it.mat||!it.rigid||!it.castShadow||
               it.displacedVertexSource||it.vertexOverride.valid()||it.joints>=0||it.baked||it.morph>=0||it.gi||
               it.paletteMaterials||it.materialRole||it.lodThreshold<1.f||it.lodInvert||it.gpuLodAvailable||
               it.gpuIndexed.valid()||it.tint.w!=1.f||it.dissolve>0.f||it.outline.w>0.f||
               (it.flags&(kDrawUnlit|kDrawActorReveal))||transparentItem(it.flags)||
               it.nodeIndex>=it.model->nodes.size()||it.meshIndex>=it.model->meshes.size()||
               it.model->nodes[it.nodeIndex].mesh!=int(it.meshIndex)||
               it.primitiveIndex>=it.model->meshes[it.meshIndex].primitives.size()||
               it.prim!=&it.model->meshes[it.meshIndex].primitives[it.primitiveIndex]||
               it.firstIndex!=it.prim->firstIndex||it.indexCount!=it.prim->indexCount||
               !it.indexCount||it.indexCount%3||!retainedSource(*it.model,*it.mat))return false;
            const auto& mat=*it.mat;
            if(mat.shading!=ShadingModel::Pbr||mat.alpha!=AlphaMode::Opaque||mat.transparent||
               mat.doubleSided||mat.coverageFringe||mat.shaderGraph||mat.team!=TeamMode::None||
               mat.baseColor.w!=1.f||subsurfaceShaderActive(mat)||mat.sssStrength!=0.f||mat.thinTransmission!=0.f)return false;
            CheckedModelMacroItem item;item.slot=i;item.selected=it;item.material=mat;
            item.geometryRevision=it.model->geometryRevision;item.materialRevision=it.model->materialRevision;
            item.vb=it.model->vb;item.ib=it.model->ib;
            item.gpuFirstIndex=it.model->gpuFirstIndex;item.gpuBaseVertex=it.model->gpuBaseVertex;
            for(size_t t=0;t<sampled.size();++t)item.textures[t]=resolvedMaterialTexture(*it.model,mat,sampled[t]);
            if(!item.textures[2].valid()||!item.vb.valid()||!item.ib.valid())return false;
            const bool grain=macro::analyticSurfaceEnabled(mat.macro);
            const bool height=macro::heightReliefMaterialEnabled(mat);
            if(height){
                const auto* image=resolveMaterialImageIndex(*it.model,macro::heightReliefImageIndex(mat));
                if(!image||!macro::uploadedMacroHeightCurrent(*dev_,*image,image->uploadedMacroHeightVisibility)||
                   macro::residentHeightReliefTexture(*dev_,*it.model,mat)!=image->tex)return false;
                item.height=image->uploadedMacroHeightVisibility;
            }else if(!grain)return false;
            item.mode=height?(grain?4u:3u):2u;
            const bool packed=item.mode==4?macro::packCompositeReliefGpu(mat.macro,toward,cam_.ortho,clipDepthZeroToOne(),item.params):
                item.mode==3?macro::packHeightReliefGpu(mat.macro,toward,cam_.ortho,clipDepthZeroToOne(),item.params):
                             macro::packAnalyticGpu(mat.macro,toward,cam_.ortho,clipDepthZeroToOne(),item.params);
            if(!packed)return false;
            if(it.inView)for(unsigned pass=0;pass<3;++pass){
                lumaMaterialCapture_=pass==1;lumaSurfaceCapture_=pass==2;
                uint8_t applied=0;
                const auto pipeline=modelPipeline(it,1,false,false,false,true,&applied,true,0,item.mode,macro::screenDetailAll,nullptr,{},true);
                const auto status=pipeline.valid()?dev_->warmPipelineColorStatus(pipeline,gfx::PixelFormat::RGBA16F):gfx::Device::PipelineColorWarmStatus::Pending;
                if(!pipeline.valid()||applied!=item.mode||status!=gfx::Device::PipelineColorWarmStatus::Ready){
                    modelError_="receiver mode="+std::to_string(item.mode)+" pass="+std::to_string(pass)+
                        " actual="+std::to_string(applied)+" pipeline="+std::to_string(pipeline.id)+" status="+std::to_string(int(status))+" last="+dev_->lastError();return false;
                }
            }
            next.push_back(std::move(item));
        }
        if(next.empty()||frame!=dev_->frameSerial()||fence!=dev_->gpuSubmissionFence()||
           !dev_->gpuHealthy())return false;
        checkedModelMacroItems_=std::move(next);checkedModelMacroPlan_=plan;
        checkedModelMacroFrame_=frame;checkedModelMacroFence_=fence;
        checkedModelMacroVP_=viewProj_;checkedModelMacroEye_=camPos_;
        checkedModelMacroToward_=toward;checkedModelMacroOrtho_=cam_.ortho;
        checkedModelMacroQuality_=int(matQuality_);
        return true;
    }catch(const std::exception&){return false;}
}

bool Renderer3D::checkedModelMacroItemCurrent(const CheckedModelMacroItem& entry)const{
    if(entry.slot>=modelItems_.size())return false;
    const auto& it=modelItems_[entry.slot];const auto& old=entry.selected;
    if(!it.model||!it.mat||!it.prim||it.model!=old.model||it.prim!=old.prim||it.mat!=old.mat||
       it.model->geometryRevision!=entry.geometryRevision||it.model->materialRevision!=entry.materialRevision||
       it.model->vb!=entry.vb||it.model->ib!=entry.ib||it.model->gpuFirstIndex!=entry.gpuFirstIndex||
       it.model->gpuBaseVertex!=entry.gpuBaseVertex||it.nodeIndex!=old.nodeIndex||
       it.meshIndex!=old.meshIndex||it.primitiveIndex!=old.primitiveIndex||it.drawInvocation!=old.drawInvocation||
       it.firstIndex!=old.firstIndex||it.indexCount!=old.indexCount||it.inView!=old.inView||
       it.castShadow!=old.castShadow||it.flags!=old.flags||it.rigid!=old.rigid||
       it.vertexOverride!=old.vertexOverride||it.displacedVertexSource!=old.displacedVertexSource||
       it.joints!=old.joints||it.baked!=old.baked||it.morph!=old.morph||it.gi!=old.gi||
       it.lodThreshold!=old.lodThreshold||it.lodInvert!=old.lodInvert||it.gpuIndexed.valid()||
       it.gpuLodAvailable||it.materialRole!=old.materialRole||it.shadowRole!=old.shadowRole||
       it.paletteMaterials!=old.paletteMaterials||it.dissolve!=old.dissolve||
       std::memcmp(it.world.m,old.world.m,sizeof it.world.m)!=0||
       std::memcmp(&it.tint,&old.tint,sizeof it.tint)!=0||
       std::memcmp(&it.team,&old.team,sizeof it.team)!=0||
       it.flash!=old.flash||it.flashColor!=old.flashColor||it.teamGlow!=old.teamGlow||
       !equivalentGpuMaterial(*it.model,*it.mat,*it.model,entry.material))return false;
    constexpr std::array<int Material::*,6> sampled{&Material::baseTex,&Material::mrTex,&Material::normalTex,
        &Material::occlusionTex,&Material::emissiveTex,&Material::teamTex};
    for(size_t i=0;i<sampled.size();++i){
        const auto handle=resolvedMaterialTexture(*it.model,*it.mat,sampled[i]);
        gfx::TextureInfo info{};
        if(handle!=entry.textures[i]||(handle.valid()&&!dev_->textureInfo(handle,info)))return false;
    }
    if(entry.height){
        const auto* image=resolveMaterialImageIndex(*it.model,macro::heightReliefImageIndex(*it.mat));
        if(!image||!macro::uploadedMacroHeightCurrent(*dev_,*image,entry.height)||
           macro::residentHeightReliefTexture(*dev_,*it.model,*it.mat)!=entry.height->texture)return false;
    }
    macro::AnalyticGpuParams params{};
    const auto& p=it.mat->macro;
    const bool packed=entry.mode==4?macro::packCompositeReliefGpu(p,checkedModelMacroToward_,cam_.ortho,clipDepthZeroToOne(),params):
        entry.mode==3?macro::packHeightReliefGpu(p,checkedModelMacroToward_,cam_.ortho,clipDepthZeroToOne(),params):
                      macro::packAnalyticGpu(p,checkedModelMacroToward_,cam_.ortho,clipDepthZeroToOne(),params);
    return packed&&std::memcmp(&params,&entry.params,sizeof params)==0;
}

bool Renderer3D::checkedModelMacroViewCurrent()const{
    if(!checkedModelMacroPlan_.valid()||checkedReceiverFrame_.plan()!=checkedModelMacroPlan_||
       !dev_||!checkedMacroReliefVisibilityAvailable()||!hdrFrame_||macroOpaqueTilePass_||post_!=checkedReceiverPost_||
       checkedModelMacroFrame_!=dev_->frameSerial()||checkedModelMacroFence_!=dev_->gpuSubmissionFence()||
       checkedModelMacroQuality_!=int(matQuality_)||checkedModelMacroOrtho_!=cam_.ortho||
       std::memcmp(checkedModelMacroVP_.m,viewProj_.m,sizeof viewProj_.m)!=0||
       std::memcmp(&checkedModelMacroEye_,&camPos_,sizeof camPos_)!=0)return false;
    const auto cameraView=cam_.view();
    const auto toward=normalize(float3{cameraView.at(2,0),cameraView.at(2,1),cameraView.at(2,2)});
    return toward.x==checkedModelMacroToward_.x&&toward.y==checkedModelMacroToward_.y&&toward.z==checkedModelMacroToward_.z;
}

bool Renderer3D::checkedModelMacroReceiversComplete()const noexcept{
    if(!checkedModelMacroPlan_.valid())return true;
    return checkedReceiverFrame_.plan()==checkedModelMacroPlan_&&
        std::all_of(checkedModelMacroItems_.begin(),checkedModelMacroItems_.end(),[](const auto& item){
            return item.seen==(item.selected.inView?7u:0u);
        });
}

bool Renderer3D::encodeCheckedModelMacroReceivers(){
    // Return false only before the first checked draw, so the ordinary
    // path may preserve scene coverage with the checked group poisoned.
    if(!checkedModelMacroViewCurrent()){
        checkedReceiverFrame_.invalidate();++modelStats_.macroReceiverRefusals;return false;
    }
    for(const auto& item:checkedModelMacroItems_)if(!checkedModelMacroItemCurrent(item)){
        checkedReceiverFrame_.invalidate();++modelStats_.macroReceiverRefusals;return false;
    }
    const uint8_t bit=lumaSurfaceCapture_?4u:lumaMaterialCapture_?2u:1u;
    currentPipe_={};lastItem_=nullptr;
    for(auto& item:checkedModelMacroItems_){
        if(!item.selected.inView)continue;
        uint8_t applied=0;
        if((item.seen&bit)||!drawModelBatch(&item.slot,1,1,true,false,false,&applied,nullptr,0,item.mode,nullptr,{},0,nullptr,nullptr,true)||
           applied!=item.mode){
            checkedReceiverFrame_.invalidate();++modelStats_.macroReceiverRefusals;
            continue; // never retry a potentially partially encoded draw
        }
        item.seen|=bit;
        if(bit==1u)++modelStats_.macroReceiverColourDraws;
        else if(bit==2u)++modelStats_.macroMaterialReceiverDraws;
        else ++modelStats_.macroSurfaceReceiverDraws;
    }
    currentPipe_={};lastItem_=nullptr;return true;
}

void Renderer3D::renderModels(int phase) {
    if (modelItems_.empty()) return;
    // Explicit test-only isolation. Leave Metal pass begin/end and all
    // non-model draws unchanged; never change production rendering by default.
    if ((phase == 0 && !(diagnosticModelPassMask_ & 1u)) ||
        (phase == 1 && geometryMainView_ && !auxiliaryModelPass_ &&
         !(diagnosticModelPassMask_ & 2u))) return;
    // Unsupported backends and unarmed Metal counters ignore this marker.
    // Marks bracket GPU commands emitted by renderModels (shadow/main only).
    const bool sampleModelGpu = !auxiliaryModelPass_ && !depthPrepass_ &&
        (phase == 0 || (phase == 1 && geometryMainView_));
    if (sampleModelGpu) (void)dev_->sampleModelGpuCounter(phase, true);
    // Capture labels have no runtime effect without explicit Metal trace.
    // Scope the pop so an early return cannot leave the render encoder
    // with an unbalanced debug group.
    if (sampleModelGpu)
        dev_->pushGpuDebugGroup(phase == 0 ? "AIVERSE Shadow Models"
                                           : "AIVERSE Opaque Models");
    struct ScopedModelGpuGroup {
        gfx::Device* device = nullptr;
        ~ScopedModelGpuGroup() { if (device) device->popGpuDebugGroup(); }
    } gpuGroup{sampleModelGpu ? dev_ : nullptr};
    // Read the same dynamic indirect-buffer handle at both boundaries.
    // Reflection and other auxiliary view replays are intentionally excluded
    // from the main-camera opaque metric; phases 2..4 are not shadow/opaque.
    // A buffer first created *during* this pass has no previous counters,
    // so its initial versions and CPU creation-time copies belong here.
    const bool sampleMdiTransfers = !auxiliaryModelPass_ &&
        (phase == 0 || (phase == 1 && geometryMainView_));
    const gfx::BufferHandle transferHandleBefore = sampleMdiTransfers
        ? indirectCommands_ : gfx::BufferHandle{};
    const gfx::BufferUpdateStats transferBefore = sampleMdiTransfers
        ? indirectBufferUpdateStats() : gfx::BufferUpdateStats{};
    // A renderModels invocation is one independent visibility/ordering epoch.
    // Reset the per-phase cache cursor, but retain validated layouts across frames.
    indirectLayoutCursor_[size_t(phase)] = 0;
    const bool traceModelPass = std::getenv("AIVERSE_MODEL_BATCH_PROFILE") != nullptr;
    const bool profileMdiCpu = profiling_ && sampleMdiTransfers;
    auto* cpuStages = profileMdiCpu ? &modelStats_.mdiCpuStages[size_t(phase)] : nullptr;
    // Stage 30 aggregates within beginScene. Snapshot before incrementing
    // pass counters so each Stage 31 ring sample is an independent invocation.
    const ModelRenderStats::CpuMdiStageProfile cpuBefore =
        cpuStages ? *cpuStages : ModelRenderStats::CpuMdiStageProfile{};
    const auto passBegin = std::chrono::steady_clock::now();
    if (cpuStages) ++cpuStages->passes;
    uint64_t mdiCandidates = 0, mdiAccepted = 0, mdiRejected = 0, mdiShort = 0;
    uint64_t submittedBatches = 0, submittedInstanced = 0, submittedItems = 0;
    double mdiScanMs = 0.0, mdiAttemptMs = 0.0, mdiAcceptedMs = 0.0, mdiRejectedMs = 0.0;
    uint64_t mdiBelowThreshold = 0;
    order_.clear();
    bool submittedParticlePair=false;
    const bool wantsCheckedMacro=phase==1&&!depthPrepass_&&geometryMainView_&&checkedModelMacroPlan_.valid()&&
        checkedReceiverFrame_.plan()==checkedModelMacroPlan_&&
        (!auxiliaryModelPass_||lumaMaterialCapture_||lumaSurfaceCapture_);
    const bool encodedCheckedMacro=wantsCheckedMacro&&encodeCheckedModelMacroReceivers();
    size_t macroCursor=0;
    auto started=profiling_?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
    for (uint32_t i = 0; i < modelItems_.size(); ++i) {
        const ModelItem& it = modelItems_[i];
        // Re-culling and reflection can overwrite inView/inShadow. Reject
        // a disallowed split role before those paths or any batch selection.
        if(!sunVsmResidentRasterAllowed(it.sunVsmResidentRasterRole,phase,
             geometryMainView_,auxiliaryModelPass_,lumaMaterialCapture_||lumaSurfaceCapture_))continue;
        if(wantsCheckedMacro){
            const bool prepared=macroCursor<checkedModelMacroItems_.size()&&checkedModelMacroItems_[macroCursor].slot==i;
            if(prepared){++macroCursor;if(encodedCheckedMacro)continue;}
            else if(modelMacroReceiverCandidate(it)){
                // Late unrepresented MACRO primitive (e.g. a fallback
                // owner) cannot become a checked receiver implicitly.
                checkedReceiverFrame_.invalidate();++modelStats_.macroReceiverRefusals;
            }
        }
        const bool blended = alphaBlended(it.mat->alpha) || it.tint.w < 0.99f || transparentItem(it.flags);
        bool visible = it.inView, shadow = it.inShadow;
        // The far sun cascade widens submit-time caster culling: each sun pass re-culls to its own map.
        if ((auxiliaryModelPass_ || (phase == 0 && farRenderThisFrame_)) && it.rigid && modelCullingEnabled_) {
            visible = modelBoxVisible(viewProj_ * it.world, it.prim->boundsMin, it.prim->boundsMax);
            shadow = it.castShadow && modelBoxVisible(lightViewProj_ * it.world, it.prim->boundsMin, it.prim->boundsMax);
        }
        // Receiver passes (Luma material / surface): models outside the producer's bounded light
        // volume can receive no light from it; the kernel finds no receiver there and writes none.
        if (visible && phase == 1 && !receiverBoxes_.empty() && (lumaMaterialCapture_ || lumaSurfaceCapture_)) {
            const float3 c = (it.prim->boundsMin + it.prim->boundsMax) * 0.5f;
            const float3 e = (it.prim->boundsMax - it.prim->boundsMin) * 0.5f;
            const float* m = it.world.m;
            const float3 wc = it.world.transformPoint(c);
            const float3 we{std::fabs(m[0]) * e.x + std::fabs(m[4]) * e.y + std::fabs(m[8]) * e.z,
                            std::fabs(m[1]) * e.x + std::fabs(m[5]) * e.y + std::fabs(m[9]) * e.z,
                            std::fabs(m[2]) * e.x + std::fabs(m[6]) * e.y + std::fabs(m[10]) * e.z};
            const float margin = it.rigid ? 0.0f : 1.0f;   // skinned: bind-pose bounds, keep a metre
            bool inside = false;
            for (const auto& [mn, mx] : receiverBoxes_)
                if (!(wc.x + we.x + margin < mn.x || wc.x - we.x - margin > mx.x ||
                      wc.y + we.y + margin < mn.y || wc.y - we.y - margin > mx.y ||
                      wc.z + we.z + margin < mn.z || wc.z - we.z - margin > mx.z)) { inside = true; break; }
            if (!inside) visible = false;
        }
        if (shadow && farShadowPass_) {   // far cascade: casters under ~3 far texels add cost, not shadow
            const float3 e = it.prim->boundsMax - it.prim->boundsMin;
            const float scale = length(float3{it.world.m[0], it.world.m[1], it.world.m[2]});
            if (length(e) * scale < farShadowTexelWorld_ * 3.0f) shadow = false;
        }
        bool take = phase == 0 ? shadow : phase == 3 ? visible && it.outline.w > 0 : phase == 4 ? visible && transparentItem(it.flags) :
                    visible && (phase == 2) == blended;
        if (phase != 0 && it.tint.w <= 0.f) take = false;
        if (it.shadowRole == (phase == 0 ? 1 : 2)) take = false;   // batched parts cast through their shadow batch
        if(take&&phase==0&&!it.mat->shaderGraph&&it.joints<0&&!it.baked&&it.morph<0&&!it.vertexOverride.valid())
            take=geometryBoxVisible(lightViewProj_*it.world,it.prim->boundsMin,it.prim->boundsMax);
        // Reflection has its own view, never consume main-view occlusion there.
        if (phase == 1 && !geometryMainView_) take = it.shadowRole != 2 && !blended && (it.vertexOverride.valid() || it.mat->shaderGraph || geometryBoxVisible(viewProj_ * it.world, it.prim->boundsMin, it.prim->boundsMax));
        // Reflection size cull (game.json "lod.reflectionCullPixels"): the
        // mirror is low-res and rippled, small rigid parts are not visible.
        if (take && phase == 1 && !geometryMainView_ && !planarMirrorPass_ && reflectionCullPixels_ > 0.f && it.rigid &&
            it.joints < 0 && !it.vertexOverride.valid()) {
            const float diag = length(it.prim->boundsMax - it.prim->boundsMin);
            const float px = geometryErrorPixels(viewProj_ * it.world, it.prim->boundsMin, it.prim->boundsMax, diag,
                                                 sceneW_, sceneH_, dev_->info().clipDepthZeroToOne);
            if (px < reflectionCullPixels_) take = false;
        }
        // mirrored water: ground models must not cover the mirrored city.
        // This flat city puts the rainwater at y=.045. Fully submerged primitives
        // are omitted only from the reflection, retaining normal and shadow draws.
        // Planar mirrors (any orientation) clip at their own plane instead.
        if (take && phase == 1 && !geometryMainView_ && !planarMirrorPass_) {
            const auto center=(it.prim->boundsMin+it.prim->boundsMax)*.5f;
            const auto extent=(it.prim->boundsMax-it.prim->boundsMin)*.5f;
            const float top=it.world.transformPoint(center).y + std::abs(it.world.at(1,0))*extent.x + std::abs(it.world.at(1,1))*extent.y + std::abs(it.world.at(1,2))*extent.z;
            if(top<=.055f)take=false;
        }
        if ((it.materialRole == 1 && phase == 1) || (it.materialRole == 2 && phase != 1)) take = false;
        // Probe capture: rigid geometry only (skinned / morphing / custom streams are dynamic), optionally static only.
        if (take && probeBakePass_ && (!it.rigid || it.joints >= 0 || it.morph >= 0 || it.baked || it.vertexOverride.valid() ||
                                       (probeStaticOnly_ && !(it.flags & kDrawStatic))))
            take = false;
        if (take && phase != 0 && geometryMainView_ && it.geometry.occlusion && !it.vertexOverride.valid() && !it.mat->shaderGraph && it.joints < 0 && !it.baked && it.morph < 0 && it.outline.w == 0 &&
            geometryOcclusion_.hidden(viewProj_ * it.world, it.prim->boundsMin, it.prim->boundsMax)) {
            if (phase == 1 || phase == 2) ++geometryStats_.occluded;
            take = false;
        }
        if(take&&depthPrepass_)take=phase==1&&it.mat->alpha==AlphaMode::Opaque&&!blended&&!it.particleSide&&
            (it.mat->doubleSided||subsurfaceShaderActive(*it.mat));
        if(it.particleSide==1)particleOwnerMode_=0;
        if(it.particleSide==2&&phase!=1)take=false;
        if(take&&phase==1&&it.particleSide){
            // Preserve source order for each pair. The secondary uses the exact same mesh and
            // depth at fractionally covered pixels, including the unresolved far field.
            if(!submittedParticlePair){currentPipe_={};lastItem_=nullptr;submittedParticlePair=true;}
            drawModelBatch(&i,1,phase);
        }else if (take) order_.push_back(i);
    }
    if(profiling_){auto now=std::chrono::steady_clock::now();profile_.selectMs[size_t(phase)]+=std::chrono::duration<double,std::milli>(now-started).count();started=now;}
    const auto afterSelect = std::chrono::steady_clock::now();
    if (cpuStages) {
        cpuStages->selectionMs += std::chrono::duration<double, std::milli>(
            afterSelect - passBegin).count();
    }
    if (order_.empty()) {
        if (cpuStages) {
            cpuStages->totalMs += std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - passBegin).count();
            recordCpuMdiStageSample(size_t(phase), cpuBefore);
        }
        return;
    }
    // Material identity is NOT a batching key. Editor/game code routinely
    // creates per-entity copies with identical GPU state. Each new material
    // must still pass the exact GPU-state comparison (hash is only a prefilter).
    //
    // The same immutable ModelItem material pointers are submitted to shadow,
    // opaque, reflection and outline passes within one beginScene()/render().
    // Resolve their equivalence once, then reuse group IDs across those passes.
    // This saves repeated GPU material hashes/string comparisons and map
    // allocation while retaining byte-identical grouping. Disable the cache
    // with AIVERSE_FRAME_MATERIAL_GROUP_CACHE=off for controlled A/B testing.
    static const bool frameCacheEnabled = [] {
        const char* value = std::getenv("AIVERSE_FRAME_MATERIAL_GROUP_CACHE");
        return !value || (std::strcmp(value, "off") != 0 &&
                          std::strcmp(value, "0") != 0);
    }();
    std::vector<uint32_t> localItemIds, localRepresentatives;
    std::unordered_map<MaterialStatePointer, uint32_t, MaterialStatePointerHash> localIdentities;
    std::unordered_map<uint64_t, std::vector<uint32_t>> localCandidates;
    auto& materialGroup = frameCacheEnabled ? materialItemIds_ : localItemIds;
    auto& representatives = frameCacheEnabled ? materialRepresentatives_ : localRepresentatives;
    auto& identities = frameCacheEnabled ? materialStateIds_ : localIdentities;
    auto& candidatesByHash = frameCacheEnabled ? materialHashCandidates_ : localCandidates;
    if (materialGroup.size() < modelItems_.size())
        materialGroup.resize(modelItems_.size(), UINT32_MAX);
    // retain hashtable capacity across phases and frames; reserve only
    // when the current visible set would exceed the existing bucket budget.
    const size_t identityBudget = std::min<size_t>(order_.size(), 4096);
    const size_t hashBudget = std::min<size_t>(order_.size(), 512);
    if (identities.bucket_count() < identityBudget) identities.reserve(identityBudget);
    if (candidatesByHash.bucket_count() < hashBudget) candidatesByHash.reserve(hashBudget);
    uint32_t reusedGroups = 0, resolvedGroups = 0;
    for (uint32_t i : order_) {
        if (materialGroup[i] != UINT32_MAX) {
            ++reusedGroups;
            continue; // Already resolved in an earlier pass of this scene.
        }
        const auto& item = modelItems_[i];
        const MaterialStatePointer materialKey{item.mat, item.model};
        const auto cached = identities.find(materialKey);
        if (cached != identities.end()) {
            materialGroup[i] = cached->second;
            ++reusedGroups;
            continue;
        }
        const uint64_t key = gpuMaterialStateHash(*item.model, *item.mat);
        auto& candidates = candidatesByHash[key];
        uint32_t id = uint32_t(representatives.size());
        for (uint32_t j : candidates) {
            const ModelItem& known = modelItems_[representatives[j]];
            if (equivalentGpuMaterial(*item.model, *item.mat,
                                      *known.model, *known.mat)) {
                id = j;
                break;
            }
        }
        if (id == representatives.size()) {
            representatives.push_back(i);
            candidates.push_back(id);
        }
        identities.emplace(materialKey, id);
        materialGroup[i] = id;
        ++resolvedGroups;
    }
    modelStats_.materialGroupsReused += reusedGroups;
    modelStats_.materialGroupsResolved += resolvedGroups;
    if (traceModelPass) {
        static uint64_t counts[2] = {};
        static uint32_t samples = 0;
        counts[0] += reusedGroups;
        counts[1] += resolvedGroups;
        if (++samples == 600) {
            std::fprintf(stderr,
                "[model-material-cache] enabled=%d avg/600 reused=%.1f resolved=%.1f unique-last=%zu\n",
                int(frameCacheEnabled), double(counts[0]) / samples,
                double(counts[1]) / samples, representatives.size());
            samples = 0;
            counts[0] = counts[1] = 0;
        }
    }
    // Opt-in vehicle experiment: separate node/primitive geometry stays
    // intact, while base colour + metallic + roughness are selected from
    // a shared per-command palette in the colour shader.
    // All other material state (including texture handles and emissive)
    // must still compare exactly.
    static const bool instancePaletteRequested = [] {
        const char* flag = std::getenv("AIVERSE_MDI_INSTANCE_PALETTE");
        return flag && std::strcmp(flag, "1") == 0;
    }();
    const char* paletteSafe = std::getenv("AIVERSE_RENDER_SAFE");
    const char* paletteIndirectOff = std::getenv("AIVERSE_MULTI_DRAW_INDIRECT");
    const bool paletteSort = instancePaletteRequested && phase == 1 && !aoMotionRasterPass_ && !aoReplayCapture_ &&
        modelMultiDrawEnabled_ && dev_->supportsMultiDrawIndirect() &&
        !gpuAdaptiveInstancingFallback_ &&
        !(paletteSafe && std::strcmp(paletteSafe, "1") == 0) &&
        !(paletteIndirectOff && std::strcmp(paletteIndirectOff, "off") == 0);
    std::vector<uint32_t> paletteGroup;
    if (paletteSort) {
        paletteGroup.resize(modelItems_.size(), UINT32_MAX);
        std::vector<uint32_t> byExactGroup(representatives.size(), UINT32_MAX);
        std::unordered_map<uint64_t, std::vector<uint32_t>> paletteCandidates;
        std::vector<uint32_t> paletteRepresentatives;
        for (uint32_t index : order_) {
            const uint32_t exact = materialGroup[index];
            uint32_t group = byExactGroup[exact];
            if (group == UINT32_MAX) {
                const ModelItem& item = modelItems_[index];
                const uint64_t hash = gpuPaletteStateHash(*item.model, *item.mat);
                auto& candidates = paletteCandidates[hash];
                group = uint32_t(paletteRepresentatives.size());
                for (uint32_t other : candidates) {
                    const ModelItem& known = modelItems_[paletteRepresentatives[other]];
                    if (equivalentGpuPaletteState(*item.model, *item.mat,
                                                  *known.model, *known.mat)) {
                        group = other;
                        break;
                    }
                }
                if (group == paletteRepresentatives.size()) {
                    paletteRepresentatives.push_back(index);
                    candidates.push_back(group);
                }
                byExactGroup[exact] = group;
            }
            paletteGroup[index] = group;
        }
    }
    // Sort by shared GPU buffers only when requested (or for the palette
    // experiment). It helps heterogeneous primitives on shared buffers.
    static const bool groupAdaptive = [] {
        const char* flag = std::getenv("AIVERSE_ADAPTIVE_DRAW_GROUPS");
        return flag && std::strcmp(flag, "1") == 0;
    }();
    // Keep the independent material-palette sort rules. A renderer caller
    // may opt into geometry sorting without touching process env flags.
    const bool geometrySortRequested = mdiGeometrySortRequested_;
    const bool mdiGeometrySort = modelMultiDrawEnabled_ &&
        dev_->supportsMultiDrawIndirect() &&
        (!gpuAdaptiveInstancingFallback_ || groupAdaptive) &&
        phase <= 1 && (geometrySortRequested || paletteSort);
    // Opt-in specifically for opaque/shadow static rigid primitives from
    // different source models resident in ONE GPU geometry page. Visibility,
    // sun-shadow culling and per-node LOD were already calculated before the
    // pass order is built. This only changes the safe opaque grouping order.
    const char* crossSafe = std::getenv("AIVERSE_RENDER_SAFE");
    const char* crossIndirect = std::getenv("AIVERSE_MULTI_DRAW_INDIRECT");
    bool staticCrossModelSort = staticCrossModelBatchesEnabled_ &&
        modelMultiDrawEnabled_ && dev_->supportsMultiDrawIndirect() &&
        !gpuAdaptiveInstancingFallback_ && !gpuModelCommandsReady_ &&
        geometryMainView_ && !auxiliaryModelPass_ && !drawCallDebug_ &&
        phase <= 1 && !paletteSort &&
        !(crossSafe && std::strcmp(crossSafe, "1") == 0) &&
        !(crossIndirect && std::strcmp(crossIndirect, "off") == 0);
    const auto eligibleStaticPage = [&](const ModelItem& item) {
        return item.model && item.prim && item.mat &&
            item.model->geometryPoolPage && !item.model->geometry &&
            item.model->vb.valid() && item.model->ib.valid() &&
            (item.flags & kDrawStatic) && item.rigid &&
            !(item.flags & (kDrawTransparent | kDrawFadeDepth | kDrawActorReveal)) &&
            item.tint.w >= .99f && item.dissolve <= 0 &&
            !item.baked && item.joints < 0 && item.morph < 0 &&
            item.gi == 0 && !item.materialRole && !item.shadowRole &&
            !item.paletteMaterials && !item.gpuLodAvailable &&
            item.lodThreshold >= 1.0f && !item.lodInvert &&
            item.mat->alpha == AlphaMode::Opaque && !item.mat->transparent &&
            !item.mat->shaderGraph &&
            // The optional canonical direct indexed path matches Vulkan's
            // nonzero indirect vertexOffset for immutable rigid pooled models.
            // With the opt-in OFF, retain the exact old direct fallback.
            (dev_->info().backend != gfx::Backend::Vulkan ||
             item.model->gpuBaseVertex == 0 ||
             vulkanPooledMdiAddressingEnabled());
    };
    // Page-aware preflight operates on *already visible* ModelItems. Only
    // groups with distinct source Models AND enough unique primitives to
    // meet the backend's indirect-command threshold trigger special sorting.
    // Everything else retains the original material/primitive sort order.
    // GPU-state materialGroup IDs were resolved with exact comparisons above.
    // Workspace memory and group slots persist across shadow/main passes,
    // but a beginPass epoch prevents leaking any visibility or stale pointer
    // decisions from the preceding camera or model asset revision.
    staticCrossPreflight_.clearModes();
    if (staticCrossModelSort) {
        const size_t threshold = dev_->info().backend == gfx::Backend::Metal
            ? indirectCommandThreshold() : size_t{4};
        if (order_.size() < threshold || size_t(instanceLimit_) < threshold) {
            staticCrossModelSort = false;
        } else {
            auto& workspace = staticCrossPreflight_;
            workspace.beginPass(modelItems_.size());
            // A fixed open-addressed directory and bounded vector of groups
            // replace the per-pass unordered_map/node allocations. The
            // item->group index is retained only for this render pass, so
            // the promotion scan does not repeat a material/page hash lookup.
            bool budgetExceeded = false;
            for (uint32_t itemIndex : order_) {
                const ModelItem& item = modelItems_[itemIndex];
                if (!eligibleStaticPage(item)) continue;
                const StaticCrossModelPreflightKey key{
                    item.model->geometryPoolPage.get(),
                    materialGroup[itemIndex], item.flags,
                    item.model->vb.id, item.model->ib.id};
                const uint16_t groupIndex = workspace.findOrCreate(key);
                if (groupIndex == StaticCrossModelPreflightWorkspace::kInvalidGroup) {
                    budgetExceeded = true;
                    break;
                }
                workspace.groups()[groupIndex].group.observe(
                    item.model, item.prim, threshold);
                workspace.rememberItem(itemIndex, groupIndex);
            }
            modelStats_.staticCrossModelPreflightGroups += workspace.groups().size();
            size_t readyGroupsThisPass = 0;
            if (!budgetExceeded) for (auto& record : workspace.groups()) {
                auto& group = record.group;
                group.ready = group.opportunity(threshold, instanceLimit_);
                if (group.ready) {
                    ++readyGroupsThisPass;
                    ++modelStats_.staticCrossModelPreflightReady;
                } else {
                    ++modelStats_.staticCrossModelPreflightRejected;
                }
            }
            if (budgetExceeded) {
                modelStats_.staticCrossModelPreflightRejected += workspace.groups().size();
                staticCrossModelSort = false;
            } else if (readyGroupsThisPass == 0) {
                staticCrossModelSort = false;
            } else {
                // Each live GPU page has its own shadow/opaque CPU cost.
                // One decision per page, scene epoch and pass, regardless
                // of how many material groups on that page qualified.
                size_t permittedGroups = 0;
                bool skippedThisPass = false, probedThisPass = false;
                for (auto& record : workspace.groups()) {
                    auto& group = record.group;
                    if (!group.ready) continue;
                    if (cpuMdiAdaptiveEnabled_) {
                        CpuMdiPageEntry* entry = cpuMdiPageEntry(*group.firstModel);
                        if (entry) {
                            const size_t pass = size_t(phase);
                            if (entry->decisionEpoch[pass] != cpuMdiPageEpoch_) {
                                auto& feedback = entry->byPass[pass];
                                const bool overBudget = feedback.samples >= 8 &&
                                    feedback.avgUsPerCommand >
                                        cpuMdiAdaptiveBudgetUs_;
                                entry->permitted[pass] =
                                    feedback.permit(cpuMdiAdaptiveBudgetUs_);
                                entry->decisionEpoch[pass] = cpuMdiPageEpoch_;
                                if (overBudget && entry->permitted[pass]) {
                                    ++modelStats_.staticCrossModelAdaptiveProbeGroups;
                                    probedThisPass = true;
                                }
                            }
                            group.permitted = entry->permitted[pass];
                        }
                    }
                    if (group.permitted) {
                        ++permittedGroups;
                    } else {
                        ++modelStats_.staticCrossModelAdaptiveSkippedGroups;
                        skippedThisPass = true;
                    }
                }
                if (skippedThisPass)
                    ++modelStats_.staticCrossModelAdaptiveSkippedPasses;
                if (probedThisPass)
                    ++modelStats_.staticCrossModelAdaptiveProbePasses;
                // The group index was captured during this same visibility
                // epoch. No second GPU-material/page hash lookup or redundant
                // eligibleStaticPage call is needed when assigning draw modes.
                workspace.activateModes(modelItems_.size());
                for (uint32_t itemIndex : order_) {
                    const uint16_t groupIndex = workspace.groupForItem(itemIndex);
                    if (groupIndex == StaticCrossModelPreflightWorkspace::kInvalidGroup)
                        continue;
                    const auto& group = workspace.groups()[groupIndex].group;
                    if (!group.ready) continue;
                    const uint8_t mode = group.permitted ? 1u : 2u;
                    workspace.rememberMode(itemIndex, mode);
                    if (mode == 1u)
                        ++modelStats_.staticCrossModelPreflightItems;
                }
                staticCrossModelSort = permittedGroups > 0;
                if (staticCrossModelSort)
                    modelStats_.staticCrossModelRankedGroups +=
                        workspace.prepareSortRanks();
            }
        }
    }
    if (phase == 2) { // transparent: preserve original back-to-front order
        std::sort(order_.begin(), order_.end(), [&](uint32_t a, uint32_t b) {
            return modelItems_[a].depth > modelItems_[b].depth;
        });
    } else {
        // The existing static cross-model comparator puts all admitted items
        // before ordinary items. Partition that same set once; then avoid
        // comparing a candidate to every ordinary item during a global sort.
        // mode 2 (adaptive fallback) always follows the legacy sorter.
        auto ordinaryBegin = order_.begin();
        if (staticCrossModelSort) {
            ordinaryBegin = std::partition(order_.begin(), order_.end(),
                [&](uint32_t index) {
                    return staticCrossPreflight_.modeOf(index) == 1u;
                });
            const size_t permittedCount = size_t(ordinaryBegin - order_.begin());
            const auto withinGroupLess = [&](uint32_t a, uint32_t b) {
                const ModelItem &x = modelItems_[a], &y = modelItems_[b];
                if (x.lmPage != y.lmPage) return x.lmPage < y.lmPage;
                if (x.prim != y.prim)
                    return std::less<const Primitive*>{}(x.prim, y.prim);
                return a < b;
            };
            // For small candidate sets the counting pass and bucket scratch
            // can cost more than one comparison sort; use a conservative
            // CPU-only threshold without changing GPU MDI eligibility.
            if (permittedCount >= 64u &&
                staticCrossPreflight_.bucketizePermittedPrefix(
                    order_, permittedCount, withinGroupLess)) {
                modelStats_.staticCrossModelBucketedItems += permittedCount;
                modelStats_.staticCrossModelBucketedGroups +=
                    staticCrossPreflight_.rankedGroupCount();
            } else {
                // The earlier ranked comparator is the safe fallback for
                // tiny groups or unexpected stale/missing rank records.
                std::sort(order_.begin(), ordinaryBegin,
                    [&](uint32_t a, uint32_t b) {
                        const uint16_t ra =
                            staticCrossPreflight_.sortRankForPermittedItem(a);
                        const uint16_t rb =
                            staticCrossPreflight_.sortRankForPermittedItem(b);
                        if (ra != rb) return ra < rb;
                        return withinGroupLess(a, b);
                    });
            }
        }
        // Non-admitted objects retain the exact legacy order: this includes
        // per-page adaptive instancing, nonstatic, nonpooled and GI items.
        const auto ordinaryLess = [&](uint32_t a, uint32_t b) {
            const ModelItem &x = modelItems_[a], &y = modelItems_[b];
            if ((x.joints >= 0) != (y.joints >= 0)) return x.joints < y.joints;
            if (x.baked != y.baked) return x.baked < y.baked;
            if (paletteSort && paletteGroup[a] != paletteGroup[b])
                return paletteGroup[a] < paletteGroup[b];
            if (!paletteSort && materialGroup[a] != materialGroup[b])
                return materialGroup[a] < materialGroup[b];
            if (mdiGeometrySort) {
                if (x.model->vb.id != y.model->vb.id) return x.model->vb.id < y.model->vb.id;
                if (x.model->ib.id != y.model->ib.id) return x.model->ib.id < y.model->ib.id;
                // Keep non-MDI-eligible material variants in their own runs.
                if (x.flags != y.flags) return x.flags < y.flags;
                if (x.gi != y.gi) return x.gi < y.gi;
                if (x.lmPage != y.lmPage) return x.lmPage < y.lmPage;
            }
            // Keep identical primitives together for cheap conventional
            // instancing when an indirect group is too small.
            if (paletteSort && materialGroup[a] != materialGroup[b])
                return materialGroup[a] < materialGroup[b];
            if (x.prim != y.prim) return x.prim < y.prim;
            // sameBatch splits on these: group them, or LOD-fading and
            // settled copies of one primitive alternate and every switch
            // costs a draw call.
            {
                const bool fx = x.lodThreshold < 1 || x.lodInvert, fy = y.lodThreshold < 1 || y.lodInvert;
                if (fx != fy) return fx < fy;
                const bool bx = x.tint.w < 0.99f, by = y.tint.w < 0.99f;
                if (bx != by) return bx < by;
                constexpr uint32_t kSplit = kDrawFadeDepth | kDrawTransparent | kDrawActorReveal;
                if ((x.flags & kSplit) != (y.flags & kSplit)) return (x.flags & kSplit) < (y.flags & kSplit);
            }
            if (x.gi != y.gi) return x.gi < y.gi;
            if (x.lmPage != y.lmPage) return x.lmPage < y.lmPage;
            return a < b;
        };
        // Large repeated rigid sets have very few distinct sort keys. Bucket
        // identical keys in source order, then sort only the representatives.
        // Fall back before touching order_ for mixed or high-cardinality sets.
        auto bucketLod=[&] {
            if (phase!=1 || staticCrossModelSort || paletteSort || !gpuModelCommandsReady_ ||
                gpuModelLodEligible_<64 || order_.size()<64) return false;
            struct Bucket {
                const Primitive* prim;
                uint32_t material, first, last;
                bool fade;
            };
            std::array<Bucket,32> buckets;
            size_t used=0;
            auto& next=gpuIcbSourceSlotsScratch_;
            next.resize(modelItems_.size());
            uint32_t previous=0;
            for (const uint32_t index:order_) {
                if (index>=gpuModelSlots_.size() || gpuModelSlots_[index]==UINT32_MAX ||
                    (used && index<=previous)) return false;
                previous=index;
                const auto& x=modelItems_[index];
                const bool fade=x.lodThreshold<1 || x.lodInvert;
                size_t n=0;
                for (;n<used;++n)
                    if (buckets[n].prim==x.prim && buckets[n].fade==fade &&
                        buckets[n].material==materialGroup[index]) break;
                if (n==used) {
                    if (used==buckets.size()) return false;
                    buckets[used++]={x.prim,materialGroup[index],index,index,fade};
                } else {
                    auto& bucket=buckets[n];
                    const auto& first=modelItems_[bucket.first];
                    // The GPU eligibility gate already excludes skinning,
                    // baking, transparency, GI and all three split flags.
                    if (x.lmPage!=first.lmPage || (mdiGeometrySort &&
                        (x.model!=first.model || x.flags!=first.flags))) return false;
                    next[bucket.last]=index;
                    bucket.last=index;
                }
            }
            std::sort(buckets.begin(),buckets.begin()+used,[&](const Bucket& a,const Bucket& b) {
                return ordinaryLess(a.first,b.first);
            });
            auto out=order_.begin();
            for (size_t n=0;n<used;++n) {
                const auto& bucket=buckets[n];
                for (uint32_t i=bucket.first;;i=next[i]) {
                    *out++=i;
                    if (i==bucket.last) break;
                }
            }
            return true;
        };
        if (!bucketLod()) {
            // Scene submission often consists of long, already ordered runs.
            // The index tie-breaker makes their final permutation unique. Two
            // reversed, disjoint ranges need just one allocation-free rotation.
            const auto end = order_.end();
            auto split = std::is_sorted_until(ordinaryBegin, end, ordinaryLess);
            if (split != end) {
                if (ordinaryLess(*(end - 1), *ordinaryBegin) &&
                    std::is_sorted(split, end, ordinaryLess))
                    std::rotate(ordinaryBegin, split, end);
                else
                    std::sort(ordinaryBegin, end, ordinaryLess);
            }
        }
    }
    modelStats_.staticCrossModelPreflightWorkspaceBytes = std::max(
        modelStats_.staticCrossModelPreflightWorkspaceBytes,
        staticCrossPreflight_.retainedBytes());
    if(profiling_)profile_.sortMs[size_t(phase)]+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
    const auto afterSort = std::chrono::steady_clock::now();
    if (cpuStages) {
        // Material-group resolution and preflight are included here, not
        // just the final std::sort/order_ operation.
        cpuStages->groupingSortMs += std::chrono::duration<double, std::milli>(
            afterSort - afterSelect).count();
    }
    ProfileTimer timer(profiling_?&profile_.drawMs[size_t(phase)]:nullptr);
    currentPipe_ = {};
    lastItem_ = nullptr;
    auto batchable = [&](const ModelItem& x) { return modelInstancingEnabled_ &&
        !(phase==1 && gpuModelCommandsReady_ && x.gpuLodFadeWidth>0) && !x.vertexOverride.valid() && x.joints < 0 && x.morph < 0 &&
        !((aoMotionDeformedRasterPass_||(aoReplayCapture_&&aoReplayDeformed_))&&x.baked) &&
        !(phase==2&&macroSlabCaptureReady_&&macro::transmissionEnabled(x.mat->macro)); };
    auto sameBatch = [&](uint32_t xIndex, uint32_t yIndex) {
        const ModelItem& x = modelItems_[xIndex];
        const ModelItem& y = modelItems_[yIndex];
        if((x.lodThreshold<1 || x.lodInvert)!=(y.lodThreshold<1 || y.lodInvert))return false;
        const bool bx = alphaBlended(x.mat->alpha) || x.tint.w < 0.99f, by = alphaBlended(y.mat->alpha) || y.tint.w < 0.99f;
        return x.paletteMaterials == y.paletteMaterials && x.prim == y.prim &&
               materialGroup[xIndex] == materialGroup[yIndex] && x.baked == y.baked && bx == by && x.gi == y.gi && x.lmPage == y.lmPage &&
               (x.flags & (kDrawFadeDepth | kDrawTransparent | kDrawActorReveal)) == (y.flags & (kDrawFadeDepth | kDrawTransparent | kDrawActorReveal));
    };
    // Reserve queued originals in the actual main opaque pass only. This
    // does not change order_, source identities or any auxiliary passes.
    strata::MetalIcbReservations strataReservations;
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    if(phase==1&&geometryMainView_&&!auxiliaryModelPass_&&!aoReplayCapture_&&!aoReplayExecuting_)
        for(const auto& q:strataMetalIcbRequests_)strataReservations.reserve(q->item);
#endif
    // The mixed experiment also has an already-encoded generic prefix.
    // Coverage changes only after successful native submission. Ordinary
    // batches must not cross a covered item, even when it sorts mid-run.
    const auto coveredByMixedGeneric=[&](uint32_t item){
        return strataReservations.mask&&item<gpuEncodedCovered_.size()&&gpuEncodedCovered_[item]!=0;
    };
    // Share exact ordinary CPU instance grouping, including the original
    // sorted order and hardware instance limit, with the native MRT path.
    auto directBatchEnd=[&](size_t i){
        size_t j=i+1;
        if(!strataReservations.contains(order_[i])&&!coveredByMixedGeneric(order_[i])&&batchable(modelItems_[order_[i]]))
            while(j<order_.size()&&j-i<size_t(instanceLimit_)&&batchable(modelItems_[order_[j]])&&
                  !coveredByMixedGeneric(order_[j])&&strataReservations.canGroup(order_[i],order_[j])&&
                  sameBatch(order_[i],order_[j]))++j;
        return j;
    };
    // Invariant across all model batches in this pass. Avoid environment
    // queries and backend capability dispatch for every small group.
    const char* renderSafe = std::getenv("AIVERSE_RENDER_SAFE");
    const char* indirectToggle = std::getenv("AIVERSE_MULTI_DRAW_INDIRECT");
    // When the adaptive GPU plan cannot amortize ICB setup, choose ordinary
    // instancing for this frame (including shadow/opaque model submissions),
    // not the more expensive CPU MDI path. Existing A/B modes remain distinct.

    // AUTO is a three-path policy: when neither indirect encoder can
    // amortize setup, use the ordinary direct/instancing renderer. This
    // conservative admission gate is per pass, after visibility/culling,
    // and never affects explicit manual batching modes.
    static const bool autoBatchCpu = [] {
        const char* flag = std::getenv("AIVERSE_BATCH_AUTO");
        return flag && std::strcmp(flag, "1") == 0;
    }();
    static const size_t autoCpuMdiMinimum = [] {
        const char* raw = std::getenv("AIVERSE_BATCH_AUTO_CPU_MIN_ITEMS");
        if (!raw || !*raw) return size_t(64);
        char* end = nullptr;
        const long n = std::strtol(raw, &end, 10);
        return end != raw && *end == '\0' && n >= 16 && n <= 4096
            ? size_t(n) : size_t(64);
    }();
    // Learn only from unambiguous CPU-only passes. A successful GPU ICB
    // in the opaque pass would contaminate a Direct-vs-MDI CPU comparison.
    // Workloads below the conservative threshold keep the guaranteed direct
    // path; larger buckets independently explore both CPU alternatives.
    const bool autoCpuLearn = autoBatchCpu && phase <= 1 &&
        !auxiliaryModelPass_ && geometryMainView_ &&
        // GPU ICB covers opaque only; shadow CPU samples remain valid.
        (phase == 0 || (gpuEncodedBatches_.empty()&&!strataReservations.mask)) &&
        modelMultiDrawEnabled_ &&
        order_.size() >= autoCpuMdiMinimum;
    // Non-learning passes (auxiliary/non-main views, opaque next to GPU
    // ICB) must not lose CPU MDI; only the small-workload gate forces direct.
    const bool autoCpuPermit = autoCpuMdiPermit(autoCpuBatch_, autoBatchCpu,
        autoCpuLearn, size_t(phase), order_.size(), autoCpuMdiMinimum);
    const uint64_t cpuMdiBefore = modelStats_.multiDrawSubmissions;
    const bool allowIndirect = autoCpuPermit && modelMultiDrawEnabled_ && !aoMotionRasterPass_ && !aoReplayCapture_ &&
        (!gpuAdaptiveInstancingFallback_ || groupAdaptive) &&
        !(renderSafe && std::strcmp(renderSafe, "1") == 0) &&
        !(indirectToggle && std::strcmp(indirectToggle, "off") == 0) &&
        dev_->supportsMultiDrawIndirect() && phase <= 1;
    const size_t minIndirectCommands = dev_->info().backend == gfx::Backend::Metal ? indirectCommandThreshold() : 4u;
    // One compatibility predicate for ordinary and certified receiver
    // scans. The optional native transaction does not mutate sort order
    // or teach adaptive policies with speculative groups.
    const auto mdiFirstEligible=[&](uint32_t firstIndex){
        const auto& first=modelItems_[firstIndex];
        return !strataReservations.contains(firstIndex)&&!coveredByMixedGeneric(firstIndex)&&
                !first.vertexOverride.valid() && !first.model->geometry &&
                first.gi == 0 && !first.materialRole && !first.shadowRole &&
                !first.baked && first.joints < 0 && first.morph < 0 &&
                !first.paletteMaterials && first.tint.w >= .99f&&
            (phase==0||(first.mat->alpha==AlphaMode::Opaque&&!transparentItem(first.flags)));
    };
    const auto mdiCompatible=[&](uint32_t firstIndex,uint32_t candidateIndex,bool pooledStatic){
        const auto& first=modelItems_[firstIndex];const auto& y=modelItems_[candidateIndex];
        return strataReservations.canGroup(firstIndex,candidateIndex)&&
            !coveredByMixedGeneric(firstIndex)&&!coveredByMixedGeneric(candidateIndex)&&(!pooledStatic ||
            (staticCrossPreflight_.modeOf(candidateIndex) == 1u &&
             eligibleStaticPage(y) &&
             (first.model == y.model ||
              staticCrossModelPageCompatible(*first.model, *y.model)))) &&
            first.model->vb == y.model->vb &&
            first.model->ib == y.model->ib &&
            !first.model->geometry && !y.model->geometry &&
            first.gi == 0 && y.gi == 0 &&
            !first.materialRole && !y.materialRole &&
            !first.shadowRole && !y.shadowRole &&
            !first.baked && !y.baked &&
            !first.vertexOverride.valid() && !y.vertexOverride.valid() &&
            first.joints < 0 && y.joints < 0 &&
            first.morph < 0 && y.morph < 0 &&
            !first.paletteMaterials && !y.paletteMaterials &&
            (first.lodThreshold < 1 || first.lodInvert) ==
               (y.lodThreshold < 1 || y.lodInvert) &&
            first.flags == y.flags &&
            first.tint.w >= .99f && y.tint.w >= .99f &&
            (paletteSort ? paletteGroup[firstIndex] == paletteGroup[candidateIndex]
                         : materialGroup[firstIndex] == materialGroup[candidateIndex]);
    };
    const size_t mdiGroupLimit=diagnosticCpuMdiGroupCap_?
        std::min(size_t(instanceLimit_),size_t(diagnosticCpuMdiGroupCap_)):size_t(instanceLimit_);
    if(phase==1&&macroReceiverMrtPass_&&geometryMainView_&&!auxiliaryModelPass_){
        std::vector<MacroReceiverBatch> batches;
        std::vector<uint32_t> nativeOrder;
        std::array<bool,macro::maxTemporalReceiverSources> icbCovered{};
        bool hasMdi=false,hasStrata=false,hasIcb=false,valid=true;
        const bool stableMdi=allowIndirect&&!autoBatchCpu&&!cpuMdiAdaptiveEnabled_&&!groupAdaptive&&
            !paletteSort&&!staticCrossModelSort&&!modelVirtualTextureResolver_;
        if(macro::temporalReceiverBudget(sceneW_,sceneH_,order_.size())&&
           order_.size()==modelItems_.size()&&(!modelMultiDrawEnabled_||stableMdi)){
            if(gpuModelCommandsReady_){
                // The ordinary pass executes prepared groups BEFORE its
                // sorted CPU loop. Keep exactly that prefix/order; never
                // compact, repartition or replace an encoded GPU group.
                valid=!gpuEncodedBatches_.empty()&&gpuEncodedCovered_.size()==modelItems_.size()&&
                    std::none_of(gpuEncodedCovered_.begin(),gpuEncodedCovered_.end(),[](uint8_t v){return v!=0;});
                for(uint32_t ordinal=0;valid&&ordinal<gpuEncodedBatches_.size();++ordinal){
                    const auto& group=gpuEncodedBatches_[ordinal];
                    if(!canSubmitHomogeneousGpuIcbGroup(ordinal,group.items,true)){valid=false;break;}
                    for(uint32_t slot:group.items){
                        if(icbCovered[slot]){valid=false;break;}
                        icbCovered[slot]=true;
                    }
                    if(!valid)break;
                    nativeOrder.insert(nativeOrder.end(),group.items.begin(),group.items.end());
                    batches.push_back({uint32_t(group.items.size()),false,false,ordinal});
                    hasIcb=true;
                }
            }else if(!gpuEncodedCovered_.empty())valid=false;
            const auto append=[&](size_t begin,size_t end,MacroReceiverBatch batch){
                for(size_t k=begin;k<end;++k){
                    const uint32_t slot=order_[k];
                    // Do not change ordinary candidate boundaries to get
                    // around an already-covered or GPU-single item.
                    if(icbCovered[slot]||(gpuModelCommandsReady_&&slot<gpuModelSlots_.size()&&
                        gpuModelSlots_[slot]!=UINT32_MAX))return false;
                }
                nativeOrder.insert(nativeOrder.end(),order_.begin()+begin,order_.begin()+end);
                batches.push_back(batch);return true;
            };
            for(size_t i=0;valid&&i<order_.size();){
                const uint32_t firstIndex=order_[i];
                if(icbCovered[firstIndex]){++i;continue;}
                const auto& item=modelItems_[firstIndex];
                if(item.gpuIndexed.valid()){
                    if(!canSubmitStrataGpuPacket(item,item.gpuIndexed,1)||
                       !append(i,i+1,{1,false,true})){valid=false;break;}
                    hasStrata=true;++i;continue;
                }
                if(stableMdi&&order_.size()-i>=minIndirectCommands&&mdiFirstEligible(firstIndex)){
                    size_t end=i+1;
                    while(end<order_.size()&&end-i<mdiGroupLimit&&
                          mdiCompatible(firstIndex,order_[end],false))++end;
                    size_t runs=1;
                    for(size_t k=i+1;k<end&&runs<minIndirectCommands;++k)
                        if(modelItems_[order_[k-1]].prim!=modelItems_[order_[k]].prim)++runs;
                    if(end-i>=2&&runs>=minIndirectCommands){
                        if(!append(i,end,{uint32_t(end-i),true})){valid=false;break;}
                        hasMdi=true;i=end;continue;
                    }
                }
                const size_t j=directBatchEnd(i);
                if(!append(i,j,{uint32_t(j-i),false})){valid=false;break;}
                i=j;
            }
        }else valid=false;
        if(valid&&!batches.empty()&&nativeOrder.size()==order_.size()&&
           (!modelMultiDrawEnabled_||hasMdi||hasStrata||hasIcb)){
            // Never carry an encoder-local debug group across the optional
            // transaction's endPass/beginRenderTargets boundary.
            if(gpuGroup.device){gpuGroup.device->popGpuDebugGroup();gpuGroup.device=nullptr;}
            if(renderMacroReceiverMrt(*macroReceiverMrtPass_,sceneW_,sceneH_,nativeOrder,batches)){
                if(cpuStages){
                    cpuStages->totalMs+=std::chrono::duration<double,std::milli>(
                        std::chrono::steady_clock::now()-passBegin).count();
                    recordCpuMdiStageSample(size_t(phase),cpuBefore);
                }
                if(sampleModelGpu)(void)dev_->sampleModelGpuCounter(phase,false);
                return;
            }
            if(sampleModelGpu){dev_->pushGpuDebugGroup("AIVERSE Opaque Models");gpuGroup.device=dev_;}
        }
    }
    // Opt-in short diagnostic. Trace MDI training probes, not every object.
    // A missing candidate scan means one of the gates below rejected the
    // whole pass; no amount of command-packing optimization can fix that.
    static const bool traceAutoCpu = [] {
        const char* value = std::getenv("AIVERSE_BATCH_AUTO_TRACE");
        return value && std::strcmp(value, "1") == 0;
    }();
    if (traceAutoCpu && autoBatchCpu && autoCpuLearn && phase <= 1) {
        static uint32_t probes[2]{};
        const size_t lane = size_t(phase);
        if (autoCpuPermit && probes[lane]++ < 12) {
            std::fprintf(stderr,
                "[auto-cpu-gate] phase=%d items=%zu permit=%d allowed=%d "
                "multiDraw=%d adaptiveGpuFallback=%d groupAdaptive=%d "
                "renderSafe=%d indirectOff=%d supported=%d "
                "minCommands=%zu instanceLimit=%u gpuGroups=%zu\n",
                phase, order_.size(), int(autoCpuPermit), int(allowIndirect),
                int(modelMultiDrawEnabled_), int(gpuAdaptiveInstancingFallback_),
                int(groupAdaptive),
                int(renderSafe && std::strcmp(renderSafe, "1") == 0),
                int(indirectToggle && std::strcmp(indirectToggle, "off") == 0),
                int(dev_->supportsMultiDrawIndirect()), minIndirectCommands,
                instanceLimit_, gpuEncodedBatches_.size());
        }
    }
    if (traceModelPass) {
        // candidates=0 is otherwise ambiguous: it could mean no GPU MDI
        // support, an explicit safety toggle, or an adaptive ICB fallback.
        // Report the gating conditions rather than treating a sorting A/B
        // comparison as evidence of improved multi-draw submission.
        static unsigned gateSamples[5] = {};
        if (++gateSamples[size_t(phase)] == 120) {
            std::fprintf(stderr,
                "[model-mdi-gate] phase=%d allowed=%d supported=%d enabled=%d adaptive-fallback=%d render-safe=%d indirect-off=%d debug-drawcalls=%d geometry-sort=%d min-commands=%zu order=%zu\n",
                phase, int(allowIndirect), int(dev_->supportsMultiDrawIndirect()),
                int(modelMultiDrawEnabled_), int(gpuAdaptiveInstancingFallback_),
                int(renderSafe && std::strcmp(renderSafe, "1") == 0),
                int(indirectToggle && std::strcmp(indirectToggle, "off") == 0),
                int(drawCallDebug_), int(mdiGeometrySort), minIndirectCommands, order_.size());
            gateSamples[size_t(phase)] = 0;
        }
    }
    if (phase == 1 && geometryMainView_ && !auxiliaryModelPass_ &&
        !drawCallDebug_ && gpuModelCommandsReady_ && !surfaceGBufferPass_) {
        for (uint32_t ordinal=0;ordinal<gpuEncodedBatches_.size();++ordinal) {
            auto& group=gpuEncodedBatches_[ordinal];
            if (group.items.size() < 2) continue;
            if(group.fusedMacro&&!canSubmitHomogeneousGpuIcbGroup(ordinal,group.items,false)){
                ++gpuIcbRejected_;continue;
            }
            // A region/atlas revision may have swapped after compute
            // prepared this ICB. Never bind a new texture table to old
            // encoded command uniforms: fall back to per-item CPU draws.
            bool stable = group.materialResources.valid() &&
                (!(group.perCommandVt || group.perCommandPbr) ||
                 group.perCommandTickets.size() == group.items.size());
            for (size_t itemOrdinal=0;itemOrdinal<group.items.size();++itemOrdinal) {
                if (!stable) break;
                const uint32_t index=group.items[itemOrdinal];
                if (index >= modelItems_.size()||strataReservations.contains(index)) { stable=false; break; }
                const auto& item = modelItems_[index];
                if(macro::fusedMacroMaterialEnabled(*item.mat)!=group.fusedMacro){stable=false;break;}
                ModelVirtualTextureBinding current;
                const bool usesVt=resolveModelVirtualTexture(
                    *item.model,*item.mat,current);
                gfx::TextureHandle alpha;
                if(item.mat->alpha==AlphaMode::Mask)
                    alpha=resolvedMaterialAlphaCoverage(*item.model,*item.mat);
                GpuMaterialResourceBinding live;
                live.virtualTextureEnabled = usesVt;
                if (usesVt) live.virtualTexture = current;
                live.alphaCoverage = alpha;
                if (group.perCommandPbr) {
                    // prepareGpuModelDraws() has a local grouping lambda.
                    // Submission runs in a different method: repeat its
                    // exact pipeline-only contract here before using an
                    // encoded ICB with potentially changed materials.
                    const Material& frozen = group.pbrPipelineSnapshot;
                    const bool compatible = (frozen.shaderGraph ||
                                             item.mat->shaderGraph)
                        ? equivalentGpuIcbGraphPipelineMaterial(frozen,*item.mat)
                        : equivalentGpuIcbPbrPipelineMaterial(frozen,*item.mat);
                    if (!compatible) {
                        stable=false;
                        break;
                    }
                    live.pbrEnabled=true;
                    live.pbrTextures=gpuPbrSourceTextures(
                        *item.model,*item.mat,white_,black_,flatNormal_);
                    const auto u2=packGpuPbrMaterialU2(*item.mat,resolvedLinearEmissive(*item.model,*item.mat),resolvedLinearBaseColor(*item.model,*item.mat),resolvedBc5Normal(*item.model,*item.mat));
                    std::memcpy(live.pbrU2.data(),&u2,sizeof(u2));
                    if (item.mat->shaderGraph) {
                        live.graphTextureCount=uint32_t(
                            item.mat->shaderGraph->textures.size());
                        live.graphTextures=gpuGraphSourceTextures(
                            *item.model,*item.mat,white_);
                    }
                }
                const auto ticket = (group.perCommandVt || group.perCommandPbr) ?
                    group.perCommandTickets[itemOrdinal] : group.materialResources;
                if (!gpuMaterialResources_.matches(ticket,live) ||
                    (!group.perCommandVt &&
                     (!compatibleModelVirtualTextureBinding(
                          group.usesVirtualTexture,group.virtualTexture,usesVt,current) ||
                      !(alpha == group.alphaCoverage)))) {
                    stable = false;
                    break;
                }
            }
            if (!stable) { ++gpuIcbRejected_; continue; }
            // Force all inherited parent state to be bound from this group.
            // Previous direct draws may have used transient setBytes blocks.
            currentPipe_ = {};
            lastItem_ = nullptr;
            dev_->setGpuIcbUniformBinding(true);
            gpuIcbPerCommandMaterialSubmit_ = group.perCommandVt;
            macro::SurfaceRayBatchReceipt graphBatch;graphBatch.icbGroup=ordinal;
            if(macroSurfaceRayMainPass_)graphBatch.requestedIndices=macroIcbRayIndices(ordinal,group.items);
            uint8_t appliedMacro=0,screenDetail=macro::screenDetailAll;
            bool submitted = drawModelBatch(
                group.items.data(), uint32_t(group.items.size()), phase,
                false,true,false,&appliedMacro,nullptr,0,-1,&screenDetail,{},0,nullptr,
                graphBatch.requestedIndices?&graphBatch:nullptr);
            gpuIcbPerCommandMaterialSubmit_ = false;
            // Base is a valid fused ICB permutation ONLY for deliberate
            // screen-scale retreat, not after a detail shader failure.
            bool executed = submitted&&macro::gpuIcbScreenModeAllowed(
                group.fusedMacro,macroAutoDetail_,screenDetail,appliedMacro)&&
                dev_->executeGpuEncodedIndexedIcb(group.token);
            if(!executed&&graphBatch.source&&dev_->gpuHealthy()){
                // Metal's checked execute returns false before encoding the
                // token. The original, unconsumed homogeneous ICB may be
                // retried with its existing baked PBR argument permutation.
                ++macroSurfaceRayBudget_.stats.indirectFallbacks;graphBatch.clearBound();
                currentPipe_={};lastItem_=nullptr;
                submitted=drawModelBatch(group.items.data(),uint32_t(group.items.size()),phase,
                    false,true,false,&appliedMacro,nullptr,0,-1,&screenDetail);
                executed=submitted&&macro::gpuIcbScreenModeAllowed(group.fusedMacro,macroAutoDetail_,screenDetail,appliedMacro)&&
                    dev_->executeGpuEncodedIndexedIcb(group.token);
            }
            dev_->setGpuIcbUniformBinding(false);
            if (!executed) {
                if(graphBatch.source)++macroSurfaceRayBudget_.stats.drawFailures;
                ++gpuIcbExecuteFailed_;currentPipe_={};lastItem_=nullptr;
                if(!dev_->gpuHealthy()){macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::InvalidCommand);return;}
                continue;
            }
            if(graphBatch.source){++macroSurfaceRayBudget_.stats.gpuIcbDraws;macroSurfaceRayBudget_.stats.batchMembers+=uint32_t(group.items.size());}
            for(size_t member=0;member<group.items.size();++member){
                const uint32_t idx=group.items[member];
                if(macroSelectedCommands_.active()){
                    const auto& item=modelItems_[idx];
                    macro::SelectedOpaqueCommand cmd;
                    cmd.kind=macro::SelectedOpaqueKind::GpuIcb;cmd.pipeline=currentPipe_;
                    cmd.vertex=item.vertexOverride.valid()?item.vertexOverride:item.model->vb;cmd.index=item.model->ib;
                    cmd.icbToken=group.token;cmd.instanceOrdinal=uint32_t(member);
                    cmd.sourceSlot=idx;cmd.owner=macro::selectedOpaqueOwner(false,idx);
                    cmd.macroMode=appliedMacro;
                    // The ICB itself cannot inherit a different tile PSO/U7.
                    // Ordinary homogeneous members may reuse their exact
                    // original GPU-selected command through a single draw.
                    // Do not guess coverage for unsupported material ABIs.
                    const auto& parent=modelItems_[group.items.front()];
                    if(!group.perCommandVt&&!group.perCommandPbr&&!group.usesVirtualTexture&&
                       !group.shaderGraph&&!group.alphaCoverage.valid()&&
                       !item.mat->shaderGraph&&item.mat->alpha==AlphaMode::Opaque&&
                       !item.displacedVertexSource&&
                       (!group.fusedMacro||macroGpuIcbMaterialEligible(item))&&
                       equivalentGpuMaterial(*parent.model,*parent.mat,*item.model,*item.mat)&&
                       idx<gpuModelSlots_.size()&&gpuModelFrame_==dev_->frameSerial()){
                        const uint32_t source=gpuModelSlots_[idx];
                        if(source<gpuModelRecords_.size()){
                            const auto& record=gpuModelRecords_[source];
                            const std::array<gfx::DrawIndexedIndirectCommand,2> alternatives{
                                record.command,record.lodAlternate};
                            if(record.enabled)
                                macro::attachIcbSourceReplay(*dev_,cmd,
                                    gpuModelCommands_.output(gpuModelFrame_,gpuModelSubmission_),
                                    source,std::span<const gfx::DrawIndexedIndirectCommand>(
                                        alternatives.data(),record.lodEnabled?2u:1u),sizeof(ModelVertex),group.fusedMacro);
                        }
                    }
                    if(graphBatch.source){
                        // attachIcbSourceReplay must validate the original
                        // argument BEFORE graph pins are published.
                        if(cmd.icbSourceReplay){
                            cmd.surfaceRay=graphBatch.members[member];cmd.surfaceRaySource=graphBatch.source;
                            cmd.surfaceRayIndexBound=gpuModelRecords_[gpuModelSlots_[idx]].command.indexCount;
                        }else macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::InvalidCommand);
                    }
                    recordMacroSelectedModel(idx,phase,cmd);
                }
                // An ICB-selected occluder must also conservatively
                // invalidate the global canonical fallback stamp.
                noteMacroTileDemand(modelItems_[idx],phase,appliedMacro,true,bool(graphBatch.source));
                recordModelSubmission(modelItems_[idx],phase,
                                      ModelSubmissionKind::GpuIcb,
                                      currentPipe_);
            }
            lastItem_ = &modelItems_[group.items.back()];
            if (group.perCommandVt) ++gpuIcbPerCommandVtExecuted_;
            if (group.perCommandVt && group.mixedVtResources)
                ++gpuIcbMixedVtExecuted_;
            if (group.perCommandPbr) ++gpuIcbPerCommandPbrSubmitted_;
            if (group.perCommandPbr && group.mixedPbrResources)
                ++gpuIcbMixedPbrSubmitted_;
            if (group.shaderGraph) ++gpuIcbGraphSubmitted_;
            if (group.shaderGraph && group.mixedGraphSources)
                ++gpuIcbMixedGraphSubmitted_;
            ++gpuEncodedDrawCalls_;
            gpuEncodedCommands_ += uint32_t(group.items.size());
            ++drawCalls_;
            ++profile_.draws[size_t(phase)];
            profile_.instances[size_t(phase)] += uint32_t(group.items.size());
            for (uint32_t idx : group.items) {
                gpuEncodedCovered_[idx] = 1;
                const auto& item = modelItems_[idx];
                const uint32_t triangles = item.indexCount / 3;
                modelStats_.triangles += triangles;
                profile_.triangles[size_t(phase)] += triangles;
            }
        }
    }
    for (size_t i = 0; i < order_.size();) {
        if (phase == 1 && !aoReplayCapture_ && !gpuEncodedCovered_.empty() &&
            gpuEncodedCovered_[order_[i]]) { ++i; continue; }
        // STRATA Stage 16.3: the ONLY production source of Vulkan GPU
        // indexed cluster draws is Renderer3D, after its own model pipeline,
        // textures, lighting and single-world instance U0 are bound. A
        // successful indirect submission REPLACES (does not duplicate)
        // this exact original draw. No other pass is eligible.
        const ModelItem& strataItem=modelItems_[order_[i]];
        if(phase==1&&!strataMetalIcbRequests_.empty()&&geometryMainView_&&!auxiliaryModelPass_){
            if(submitStrataMetalIcbProbe(order_[i],phase)){++i;continue;}
            if(!dev_->gpuHealthy())return;
        }
        const auto& packet=phase==0
            ? (auxiliaryModelPass_ ? strataItem.gpuSpotShadowIndexed
                                   : strataItem.gpuShadowIndexed)
            : ((phase==1 && !geometryMainView_)
                ? strataItem.gpuReflectionIndexed
                : strataItem.gpuIndexed);
        if(packet.valid()&&!aoReplayCapture_){
            ++modelStats_.strataGpuCandidates;
            const bool eligible=canSubmitStrataGpuPacket(strataItem,packet,phase);
            uint8_t strataMacro=0;
            macro::SelectedOpaqueCommand cmd;
            const uint32_t graphBound=eligible&&macroSurfaceRayMainPass_&&strataItem.mat&&strataItem.mat->macroSurfaceRay?
                macroStrataRayBound(strataItem,packet):0;
            if(eligible && drawModelBatch(&order_[i],1,phase,false,false,false,&strataMacro,
                    nullptr,0,-1,nullptr,{},graphBound,&cmd)){
                if(dev_->drawIndexedIndirect(packet.commands,0,
                        packet.commandCapacity,
                        sizeof(gfx::DrawIndexedIndirectCommand))){
                    // GPU selected cluster count is unknown until completion;
                    // the source primitive bound is only a conservative demand.
                    if(cmd.surfaceRay)++macroSurfaceRayBudget_.stats.strataGpuDraws;
                    if(macroSelectedCommands_.active()){
                        cmd.kind=macro::SelectedOpaqueKind::StrataIndirect;cmd.pipeline=currentPipe_;
                        cmd.vertex=strataItem.vertexOverride.valid()?strataItem.vertexOverride:strataItem.model->vb;
                        cmd.index=strataItem.model->ib;cmd.gpuArguments=packet.commands;
                        cmd.gpuDrawCount=packet.commandCapacity;cmd.gpuStride=sizeof(gfx::DrawIndexedIndirectCommand);
                        cmd.macroMode=strataMacro;
                        recordMacroSelectedModel(order_[i],phase,cmd);
                    }
                    noteMacroTileDemand(strataItem,phase,strataMacro,true,bool(cmd.surfaceRay));
                    recordModelSubmission(strataItem,phase,ModelSubmissionKind::GpuIndirect,currentPipe_);
                    lastItem_=&strataItem;
                    ++modelStats_.strataGpuSubmitted;
                    if(packet.pass==GpuIndexedPass::SunShadow)++modelStats_.strataGpuSunShadowSubmitted;
                    if(packet.pass==GpuIndexedPass::SpotShadow)++modelStats_.strataGpuSpotShadowSubmitted;
                    if(packet.pass==GpuIndexedPass::PlanarReflection)++modelStats_.strataGpuReflectionSubmitted;
                    ++drawCalls_;
                    ++profile_.draws[size_t(phase)];
                    ++profile_.instances[size_t(phase)];
                    // GPU culling has an unknown number of triangles until
                    // completion. Do not claim a CPU triangle count here.
                    ++i;
                    continue; // exclusive: original Legacy draw skipped
                }
                if(cmd.surfaceRay){
                    ++macroSurfaceRayBudget_.stats.drawFailures;currentPipe_={};lastItem_=nullptr;
                }
            }
            ++modelStats_.strataGpuRejected;
            ++modelStats_.strataGpuFallbackDraws;
            // The original source item is still in order_ and reaches the
            // ordinary Renderer3D path below, with identical material state.
        }
        // Keep one-draw-per-primitive GPU-authoring limited to the legacy
        // static path. Dynamic rigid models only use GPU ICB in batches of 2+;
        // otherwise conventional instancing remains cheaper and preserves
        // the original fallback behavior.
        const uint32_t modelIndex = order_[i];
        // Adaptive GPU ICB is a whole-path decision: never replace
        // undersized ICB groups with GPU single draws, otherwise the supposedly
        // disabled GPU path still incurs compute+per-draw API overhead.
        static const bool adaptiveGpuIcbFallback = [] {
            const char* flag = std::getenv("AIVERSE_GPU_ICB_ADAPTIVE");
            const char* autoFlag = std::getenv("AIVERSE_BATCH_AUTO");
            return (flag && std::strcmp(flag, "1") == 0) ||
                   (autoFlag && std::strcmp(autoFlag, "1") == 0);
        }();
        const auto& lodItem=modelItems_[modelIndex];
        if (lodItem.gpuLodFadeWidth>0 && !adaptiveGpuIcbFallback && !aoMotionRasterPass_ &&
            !aoReplayCapture_ && phase==1 && geometryMainView_ && !auxiliaryModelPass_ &&
            gpuModelCommandsReady_ && !drawCallDebug_ && !macroSelectedCommands_.active() &&
            modelIndex<gpuModelSlots_.size() && gpuModelSlots_[modelIndex]!=UINT32_MAX) {
            const size_t slot=gpuModelSlots_[modelIndex];
            const size_t commands=lodItem.gpuLodPart ? 1 : 2;
            const auto args=gpuModelCommands_.output(gpuModelFrame_,gpuModelSubmission_);
            if(gpuHiZEarly_.valid()){
                auto* runs=gpuModelCommands_.lodRuns(gpuModelFrame_,gpuModelSubmission_);
                if(runs && runs->early){
                    size_t consumed=0;
                    for(uint32_t page=0;page<runs->pages.size();++page){
                        const auto& range=runs->pages[page];
                        if(runs->items[range.begin]!=modelIndex)continue;
                        const auto size=range.end-range.begin;
                        if(size<=order_.size()-i &&
                           std::equal(runs->items.begin()+range.begin,runs->items.begin()+range.end,order_.begin()+i) &&
                           drawOrderedLod(*runs,page,false))consumed=size;
                        break;
                    }
                    if(consumed){i+=consumed;continue;}
                }
            }
            if (const size_t run=submitGpuLodRun(std::span(order_).subspan(i),{},gpuHiZEarly_,args)) {
                i+=run;
                continue;
            }
            if (slot+commands<=gpuModelRecords_.size() && args.valid() &&
                drawModelBatch(&modelIndex,1,phase,false)) {
                const bool partition=lodItem.mat->alpha==AlphaMode::Opaque && !lodItem.outline.w;
                const GpuOcclusionSpan span{modelIndex,uint32_t(slot),commands==2 ? 3u : 1u};
                const auto result=span.submit(partition?gpuHiZEarly_:gfx::BufferHandle{},args,
                    [&](auto buffer,size_t offset){return dev_->drawIndexedGpuIndirect(buffer,offset);});
                const auto encoded=GpuOcclusionSpan::count(result.issued);
                drawCalls_+=encoded;
                profile_.draws[size_t(phase)]+=encoded;
                if (result.issued==span.mask) {
                    if (result.partitioned)
                        gpuHiZReplay_.push_back({modelIndex,span.slot,result.partitioned});
                    recordModelSubmission(lodItem,phase,ModelSubmissionKind::GpuIndirect,currentPipe_);
                    lastItem_=&lodItem;
                    ++gpuModelDrawn_;
                    ++i;
                    continue;
                }
                // Failed original indirect draw: rebind the CPU fallback,
                // which covers the whole settled object or this fade half.
                currentPipe_={};lastItem_=nullptr;
            }
        }
        // The compact stream has the original slot order. Only consume a
        // complete, homogeneous block when sorting retained that same order.
        constexpr uint32_t batch=GpuOcclusionSpan::batchSize;
        if(gpuHiZEarly_.valid() && phase==1 && !adaptiveGpuIcbFallback && !aoMotionRasterPass_ &&
           !aoReplayCapture_ && geometryMainView_ && !auxiliaryModelPass_ && modelMultiDrawEnabled_ &&
           !macroSelectedCommands_.active() && modelIndex<gpuModelSlots_.size() &&
           gpuHiZ_.packed(gpuModelSlots_[modelIndex]) && i+batch<=order_.size() &&
           !lodItem.mat->shaderGraph && lodItem.mat->alpha==AlphaMode::Opaque &&
           !macro::fusedMacroMaterialEnabled(*lodItem.mat)){
            const uint32_t slot=gpuModelSlots_[modelIndex];
            bool compatible=true;
            for(uint32_t k=0;k<batch;++k){
                const auto idx=order_[i+k];
                const auto& item=modelItems_[idx];
                if(idx!=modelIndex+k || gpuModelSlots_[idx]!=slot+k || item.gpuLodAvailable ||
                   item.gpuLodFadeWidth>0 || !(item.flags&kDrawStatic) || item.outline.w ||
                   item.mat!=lodItem.mat || item.model!=lodItem.model || item.prim!=lodItem.prim ||
                   item.firstIndex!=lodItem.firstIndex || item.indexCount!=lodItem.indexCount ||
                   !sameBatch(modelIndex,idx)){compatible=false;break;}
            }
            uint8_t mode=0;
            if(compatible && drawModelBatch(order_.data()+i,batch,1,false,true,false,&mode) &&
               !mode && gpuHiZ_.drawPacked(*dev_,gpuHiZEarly_,slot)){
                gpuHiZReplay_.push_back({modelIndex,slot,GpuOcclusionSpan::batchMask});
                for(uint32_t k=0;k<batch;++k){
                    const auto& item=modelItems_[modelIndex+k];
                    noteMacroTileDemand(item,phase,0,true);
                    recordModelSubmission(item,phase,ModelSubmissionKind::GpuIndirect,currentPipe_);
                }
                lastItem_=&lodItem;
                gpuModelDrawn_+=batch;
                ++drawCalls_;++profile_.draws[1];
                profile_.instances[1]+=batch;
                const auto triangles=batch*(lodItem.indexCount/3);
                profile_.triangles[1]+=triangles;modelStats_.triangles+=triangles;
                i+=batch;
                continue;
            }
        }
        uint8_t gpuIndirectMacro=0;
        if (lodItem.gpuLodFadeWidth<=0 && !adaptiveGpuIcbFallback && !aoMotionRasterPass_ && !aoReplayCapture_ &&
            phase == 1 && modelMultiDrawEnabled_ && geometryMainView_ &&
            !auxiliaryModelPass_ && gpuModelCommandsReady_ && !drawCallDebug_ &&
            modelIndex < gpuModelSlots_.size() &&
            gpuModelSlots_[modelIndex] != UINT32_MAX &&
            (modelItems_[modelIndex].flags & kDrawStatic) &&
            drawModelBatch(&modelIndex, 1, phase, false,false,false,&gpuIndirectMacro)) {
            const auto& candidate=modelItems_[modelIndex];
            const bool partition=gpuHiZEarly_.valid() && !gpuIndirectMacro &&
                !candidate.mat->shaderGraph &&
                candidate.mat->alpha==AlphaMode::Opaque && !candidate.outline.w;
            if (dev_->drawIndexedGpuIndirect(
                    partition ? gpuHiZEarly_ : gpuModelCommands_.output(gpuModelFrame_, gpuModelSubmission_),
                    size_t(gpuModelSlots_[modelIndex]) * sizeof(gfx::DrawIndexedIndirectCommand))) {
                if(partition)gpuHiZReplay_.push_back({modelIndex,gpuModelSlots_[modelIndex],1u});
                const ModelItem& item = modelItems_[modelIndex];
                if(macroSelectedCommands_.active()){
                    macro::SelectedOpaqueCommand cmd;
                    cmd.kind=macro::SelectedOpaqueKind::GpuIndirect;cmd.pipeline=currentPipe_;
                    cmd.vertex=item.vertexOverride.valid()?item.vertexOverride:item.model->vb;cmd.index=item.model->ib;
                    cmd.gpuArguments=gpuModelCommands_.output(gpuModelFrame_,gpuModelSubmission_);
                    cmd.gpuOffset=size_t(gpuModelSlots_[modelIndex])*sizeof(gfx::DrawIndexedIndirectCommand);
                    cmd.gpuDrawCount=1;cmd.gpuStride=sizeof(gfx::DrawIndexedIndirectCommand);
                    cmd.macroMode=gpuIndirectMacro;
                    recordMacroSelectedModel(modelIndex,phase,cmd);
                }
                noteMacroTileDemand(item,phase,gpuIndirectMacro,true);
                recordModelSubmission(item,phase,
                    ModelSubmissionKind::GpuIndirect,currentPipe_);
                lastItem_ = &item;
                ++gpuModelDrawn_;
                ++drawCalls_;
                ++profile_.draws[size_t(phase)];
                ++profile_.instances[size_t(phase)];
                const uint32_t triangles = item.indexCount / 3;
                profile_.triangles[size_t(phase)] += triangles;
                modelStats_.triangles += triangles;
                ++i;
                continue;
            }
        }
        // Try MDI before conventional instancing, only when every command can
        // legally inherit the SAME uniforms/textures and rigid transform.
        // Draw-call colour mode uses one colour per indirect submission.
        // Adaptive fallback only changes the static pooled subgroup. Other
        // ordinary MDI candidates (including dynamic and nonpooled models)
        // retain their existing selection logic.
        const bool preferInstancing = cpuMdiAdaptiveEnabled_ &&
            staticCrossPreflight_.modeOf(order_[i]) == 2u;
        if (allowIndirect && !preferInstancing &&
            order_.size() - i >= minIndirectCommands) {
            ++modelStats_.mdiScans;
            const auto scanBegin = std::chrono::steady_clock::now();
            bool cpuScanRecorded = false;
            if (cpuStages) ++cpuStages->candidateScans;
            ++mdiCandidates;
            const uint32_t firstIndex = order_[i];
            const auto& first = modelItems_[firstIndex];
            const bool firstEligible=mdiFirstEligible(firstIndex);
            const bool pooledStatic=staticCrossModelSort&&staticCrossPreflight_.modeOf(firstIndex)==1u;
            // Do not reorder translucent parts or geometry-cluster selections.
            if (firstEligible) {
                size_t end = i + 1;
                while (end < order_.size() && end - i < mdiGroupLimit) {
                    const uint32_t candidate = order_[end];
                    if (!mdiCompatible(firstIndex,candidate,pooledStatic)) {
                        const auto& y = modelItems_[candidate];
                        if (first.model->vb != y.model->vb ||
                            first.model->ib != y.model->ib)
                            ++modelStats_.mdiGeometryBreaks;
                        else if (paletteSort
                            ? paletteGroup[firstIndex] != paletteGroup[candidate]
                            : materialGroup[firstIndex] != materialGroup[candidate])
                            ++modelStats_.mdiMaterialBreaks;
                        else ++modelStats_.mdiStateBreaks;
                        break;
                    }
                    ++end;
                }
                if (traceModelPass)
                    mdiScanMs += std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - scanBegin).count();
                if (end - i >= 2) {
                    // Count consecutive primitive runs before allocating a command
                    // vector or preparing a pipeline. Repeated instances of one
                    // primitive are only ONE indirect command.
                    const bool measureAdaptive = cpuMdiAdaptiveEnabled_ && pooledStatic;
                    size_t runs = 1;
                    for (size_t k = i + 1;
                         k < end && (measureAdaptive || runs < minIndirectCommands);
                         ++k)
                        if (modelItems_[order_[k - 1]].prim != modelItems_[order_[k]].prim)
                            ++runs;
                    // With group-adaptive selection, reject MDI groups
                    // consisting mostly of repeated identical primitives.
                    // Instancing then avoids ICB setup and GPU command work.
                    if (runs >= minIndirectCommands &&
                        (!groupAdaptive || shouldUseCpuMultiDraw(
                            uint32_t(end - i), uint32_t(runs),
                            uint32_t(minIndirectCommands)))) {
                        // The run search and threshold decision are selection
                        // work, never part of indirect command packing time.
                        if (cpuStages) {
                            cpuStages->candidateScanMs += std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - scanBegin).count();
                            cpuScanRecorded = true;
                        }
                        const auto attemptBegin = std::chrono::steady_clock::now();
                        const uint64_t submissionsBefore =
                            measureAdaptive ? modelStats_.multiDrawSubmissions : 0;
                        const bool accepted = drawModelIndirectBatch(
                            order_.data() + i, uint32_t(end - i), phase, paletteSort);
                        if (measureAdaptive) {
                            // CPU wall-clock includes compatible-run scan,
                            // command packing, pipeline bindings and the GPU
                            // submission API, not actual GPU elapsed time.
                            // Failed submissions still teach the policy that
                            // costly attempts should be avoided on most frames.
                            const auto elapsedUs =
                                std::chrono::duration<double, std::micro>(
                                    std::chrono::steady_clock::now() - scanBegin).count();
                            const bool submitted =
                                modelStats_.multiDrawSubmissions > submissionsBefore;
                            // The pass-wide aggregate is diagnostic only.
                            // Admission is controlled by the source page's
                            // own shadow/opaque EMA, never another page.
                            cpuMdiAdaptive_[size_t(phase)].observe(
                                elapsedUs, uint32_t(runs), submitted);
                            if (CpuMdiPageEntry* entry =
                                    cpuMdiPageEntry(*first.model))
                                entry->byPass[size_t(phase)].observe(
                                    elapsedUs, uint32_t(runs), submitted);
                            ++modelStats_.staticCrossModelAdaptiveMeasuredAttempts;
                        }
                        if (traceModelPass) {
                            const double elapsed = std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - attemptBegin).count();
                            mdiAttemptMs += elapsed;
                            if (accepted) mdiAcceptedMs += elapsed;
                            else mdiRejectedMs += elapsed;
                        }
                        if (accepted) {
                            ++mdiAccepted;
                            ++submittedBatches;
                            ++submittedInstanced;
                            submittedItems += end - i;
                            i = end; continue;
                        }
                        ++mdiRejected;
                        ++modelStats_.mdiFailed;
                    } else {
                        ++mdiBelowThreshold;
                        ++modelStats_.mdiBelowThreshold;
                    }
                } else {
                    ++mdiShort;
                    ++modelStats_.mdiShort;
                }
            } else {
                ++modelStats_.mdiIneligible;
                // Exclusive attribution for the first rejected candidate
                // in this run. These count scan attempts, not unique models.
                if (first.model->geometry) ++modelStats_.mdiIneligibleGeometry;
                else if (first.gi != 0 || first.baked) ++modelStats_.mdiIneligibleLighting;
                else if (first.materialRole || first.shadowRole || first.paletteMaterials)
                    ++modelStats_.mdiIneligibleMaterial;
                else if (first.joints >= 0 || first.morph >= 0)
                    ++modelStats_.mdiIneligibleDeform;
                else ++modelStats_.mdiIneligibleAlpha;
            }
            if (cpuStages && !cpuScanRecorded) {
                cpuStages->candidateScanMs += std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - scanBegin).count();
            }
        }
        const size_t j=directBatchEnd(i);
        drawGeometryBatch(order_.data() + i, uint32_t(j - i), phase);
        ++submittedBatches;
        submittedInstanced += j - i > 1 ? 1u : 0u;
        submittedItems += j - i;
        i = j;
    }
    if (autoCpuLearn) {
        // One sample per completed phase. Only credit MDI if the backend
        // actually submitted it; otherwise fallbacks must not teach the
        // scheduler that indirect encoding was the measured path.
        const bool mdiSubmitted = modelStats_.multiDrawSubmissions > cpuMdiBefore;
        if (autoCpuPermit && !mdiSubmitted) {
            autoCpuBatch_.recordNoSubmission(size_t(phase), order_.size());
        } else {
            const double cpuMs = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - passBegin).count();
            autoCpuBatch_.observe(size_t(phase), order_.size(),
                                  autoCpuPermit, cpuMs);
            // Explicitly opt-in cost audit: record comparable wall boundaries
            // for CPU AUTO decisions, not GPU time or actor. Existing stage
            // profiling already accounts for the same passBegin boundary.
            static const bool traceAutoCosts = [] {
                const char* flag = std::getenv("AIVERSE_BATCH_AUTO_COST_TRACE");
                return flag && std::strcmp(flag, "1") == 0;
            }();
            if (traceAutoCosts) {
                static uint32_t printed[2][2]{};
                const size_t lane = size_t(phase);
                const size_t mode = mdiSubmitted ? 1u : 0u;
                if (lane < 2 && printed[lane][mode]++ < 24) {
                    const auto& learned =
                        autoCpuBatch_.lanes[lane][AutoCpuBatchPolicy::bucket(order_.size())];
                    std::fprintf(stderr,
                        "[auto-cpu-cost] phase=%zu mode=%s items=%zu "
                        "wall_ms=%.5f "
                        "submissions=%llu direct_ewma_ms=%.5f mdi_ewma_ms=%.5f "
                        "direct_samples=%u mdi_samples=%u opportunities=%u\n",
                        lane, mdiSubmitted ? "mdi" : "direct", order_.size(),
                        cpuMs,
                        (unsigned long long)(modelStats_.multiDrawSubmissions-cpuMdiBefore),
                        learned.directMs, learned.mdiMs,
                        learned.directSamples, learned.mdiSamples, learned.opportunities);
                }
            }
        }
    }
    if (cpuStages) {
        cpuStages->totalMs += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - passBegin).count();
        recordCpuMdiStageSample(size_t(phase), cpuBefore);
    }
    if (sampleMdiTransfers) {
        const size_t pass = size_t(phase); // only 0 (shadow) or 1 (main opaque)
        const gfx::BufferUpdateStats transferAfter = indirectBufferUpdateStats();
        // A replaced buffer cannot be compared with the previous handle's
        // lifetime stats. No GPU readback is needed for this identity guard.
        if ((!transferHandleBefore.valid() ||
             transferHandleBefore == indirectCommands_) &&
            transferAfter.available) {
            const auto delta = gfx::bufferUpdateCounterDelta(
                transferBefore, transferAfter);
            if (delta.available) {
                gfx::accumulateBufferUpdateCounters(
                    modelStats_.mdiBackendPassTransfers[pass], delta);
                ++modelStats_.mdiBackendPassSamples[pass];
            }
        }
    }
    if (traceModelPass) {
        struct Totals {
            uint32_t passes = 0;
            double select = 0, sort = 0, draw = 0, scan = 0, attempt = 0, acceptedMs = 0, rejectedMs = 0;
            uint64_t candidates = 0, accepted = 0, rejected = 0, shortGroups = 0, belowThreshold = 0;
        };
        static Totals totals[2][5] = {};
        struct SubmissionTotals {
            uint64_t batches = 0, instanced = 0, items = 0;
        };
        static SubmissionTotals submissions[2][5] = {};
        const int mode = modelMultiDrawEnabled_ ? 1 : 0;
        auto& t = totals[mode][phase];
        auto& st = submissions[mode][phase];
        st.batches += submittedBatches;
        st.instanced += submittedInstanced;
        st.items += submittedItems;
        const auto ms = [](auto a, auto b) {
            return std::chrono::duration<double, std::milli>(b - a).count();
        };
        t.select += ms(passBegin, afterSelect);
        t.sort += ms(afterSelect, afterSort);
        t.draw += ms(afterSort, std::chrono::steady_clock::now());
        t.scan += mdiScanMs;
        t.attempt += mdiAttemptMs;
        t.acceptedMs += mdiAcceptedMs;
        t.rejectedMs += mdiRejectedMs;
        t.belowThreshold += mdiBelowThreshold;
        t.candidates += mdiCandidates;
        t.accepted += mdiAccepted;
        t.rejected += mdiRejected;
        t.shortGroups += mdiShort;
        if (++t.passes == 120) {
            std::fprintf(stderr,
                "[model-batch] mode=%s phase=%d avg/120 select=%.4f sort=%.4f draw=%.4f scan=%.4f attempt=%.4f acceptedMs=%.4f rejectedMs=%.4f ms candidates=%.1f accepted=%.1f rejected=%.1f belowThreshold=%.1f short=%.1f /pass\n",
                mode ? "ON" : "OFF", phase,
                t.select / t.passes, t.sort / t.passes, t.draw / t.passes,
                t.scan / t.passes, t.attempt / t.passes,
                t.acceptedMs / t.passes, t.rejectedMs / t.passes,
                double(t.candidates) / t.passes, double(t.accepted) / t.passes,
                double(t.rejected) / t.passes, double(t.belowThreshold) / t.passes,
                double(t.shortGroups) / t.passes);
            std::fprintf(stderr,
                "[model-batch-submissions] mode=%s phase=%d avg/120 batches=%.1f instanced=%.1f items=%.1f avg-items-per-batch=%.2f\n",
                mode ? "ON" : "OFF", phase,
                double(st.batches) / t.passes, double(st.instanced) / t.passes,
                double(st.items) / t.passes,
                st.batches ? double(st.items) / double(st.batches) : 0.0);
            st = {};
            t = {};
        }
    }
    if (sampleModelGpu) (void)dev_->sampleModelGpuCounter(phase, false);
}

void Renderer3D::prepareOcclusion() {
    ProfileTimer timer(profiling_?&profile_.occlusionMs:nullptr);
    geometryOcclusion_.clear(dev_->info().clipDepthZeroToOne);
    uint32_t budget = 8192;
    for (const auto& it : modelItems_) {
        if (!budget) break;
        if (actorReveal.w > 0 && (it.flags & kDrawActorReveal)) continue; // cutaway cannot occlude the actor on CPU
        if (!it.inView || !it.geometry.occluder || !it.model->geometry || it.joints >= 0 || it.baked || it.morph >= 0 ||
            it.mat->alpha != AlphaMode::Opaque || it.mat->transparent || it.mat->shaderGraph ||
            it.tint.w < 1 || it.dissolve > 0 || transparentItem(it.flags)) continue;
        const auto clip=viewProj_*it.world;
        for (const auto& t : it.model->geometry->occluders[it.geometryPrimitive]) {
            geometryOcclusion_.triangle(clip, t, it.mat->doubleSided);
            ++geometryStats_.occluderTriangles;
            if (!--budget) break;
        }
    }
}
void Renderer3D::drawGeometryBatch(const uint32_t* items, uint32_t count, int phase) {
    auto& it = modelItems_[items[0]];
    const bool shadow=phase==0;
    const bool selected=shadow?it.geometry.shadowClusters:(phase==1&&geometryMainView_&&it.geometry.clusters);
    const bool eligible = count == 1 && !it.vertexOverride.valid() && selected && it.indexCount >= 6144 && !it.mat->shaderGraph && it.model->geometry &&
        it.joints < 0 && !it.baked && it.morph < 0 && it.outline.w == 0 && it.dissolve == 0;
    if (!eligible) { drawModelBatch(items,count,phase); return; }
    const auto& clusters = it.model->geometry->primitives[it.geometryPrimitive];
    if (clusters.empty() || clusters.size() > 8192 || geometryStats_.clustersTested + clusters.size() > 16384) { drawModelBatch(items,count,phase); return; }
    const mat4 clip = (shadow?lightViewProj_:viewProj_) * it.world;
    const auto first = it.firstIndex, indices = it.indexCount;
    auto& runs=geometryRuns_;runs.clear();
    uint32_t culled = 0, reduced = 0;
    for (const auto& c : clusters) {
        ++geometryStats_.clustersTested;
        if (!geometryBoxVisible(clip,c.min,c.max) || (!shadow && it.geometry.occlusion && geometryOcclusion_.hidden(clip,c.min,c.max))) {
            ++culled; continue;
        }
        // The occlusion buffer contains source triangles, so an occluder must render exact geometry.
        const bool coarse = (!it.geometry.occluder||shadow) && (!shadow||it.mat->alpha==AlphaMode::Opaque) && c.coarseCount <= c.indexCount &&
            geometryErrorPixels(clip,c.min,c.max,c.error,shadow?geometryShadowSize_:sceneW_,shadow?geometryShadowSize_:sceneH_,dev_->info().clipDepthZeroToOne) <= (shadow?it.geometry.shadowErrorPixels:it.geometry.errorPixels);
        if (coarse&&c.coarseCount<c.indexCount) ++reduced;
        const auto begin = coarse ? c.coarseFirst : c.firstIndex, length = coarse ? c.coarseCount : c.indexCount;
        if (!runs.empty() && runs.back().first + runs.back().second == begin) runs.back().second += length;
        else runs.push_back({begin,length});
    }
    // CPU-driven splits must save enough vertex work to pay for additional draws.
    uint64_t selectedIndices=0;for(auto run:runs)selectedIndices+=run.second;
    const uint64_t extraDrawCost=runs.empty()?0:uint64_t(runs.size()-1)*12288;
    if (runs.size()>4 || (!culled&&!reduced) || (!runs.empty()&&selectedIndices+extraDrawCost>=indices)) { drawModelBatch(items,count,phase); return; }
    geometryStats_.clustersCulled += culled; geometryStats_.coarseClusters += reduced;
    for (auto [begin,length] : runs) { it.firstIndex = begin; it.indexCount = length; drawModelBatch(items,count,phase); }
    it.firstIndex = first; it.indexCount = indices;
}

} // namespace aiverse::render
