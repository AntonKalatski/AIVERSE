// Opt-in RHI clipmap geometry and bounded, fence-safe atlas owner.
// No backend-specific API calls, no ownership of terrain or the graphics device.
#pragma once
#include "engine/render/GeometryClipmapMaskedCoverage.h"
#include "engine/render/GeometryClipmapBakedMorph.h"
#include "engine/render/GeometryClipmapGpuShaders.h"
#include "engine/render/GeometryClipmapHeightRhi.h"
#include "engine/render/GeometryClipmapMacroGrainDetailShaders.h"
#include "engine/render/GeometryClipmapReceiverShaders.h"
#include "engine/render/GeometryClipmapMacroReceiverShaders.h"
#include "engine/render/GeometryClipmapLocalLighting.h"
#include "engine/render/TerrainControlDisplacement.h"
#include <cassert>
#include <memory>
#include <string>

namespace aiverse::render {

enum class GeometryClipmapGpuPass { Colour, DepthOnly, VirtualFeedback, MaterialReceiver, SurfaceReceiver, SpotShadow, MirrorColour, StaticColour, LocalLightsColour, ReceiverColour };
struct GeometryClipmapAuxiliaryPasses {
    bool spotCaster=false;
    bool planarMirror=false;
    constexpr bool any()const noexcept{return spotCaster||planarMirror;}
};
inline constexpr bool geometryClipmapIsDepth(GeometryClipmapGpuPass pass) {
    return pass==GeometryClipmapGpuPass::DepthOnly||pass==GeometryClipmapGpuPass::SpotShadow;
}
inline constexpr bool geometryClipmapIsAuxiliary(GeometryClipmapGpuPass pass) {
    return pass==GeometryClipmapGpuPass::SpotShadow||pass==GeometryClipmapGpuPass::MirrorColour||
        pass==GeometryClipmapGpuPass::StaticColour||pass==GeometryClipmapGpuPass::LocalLightsColour||
        pass==GeometryClipmapGpuPass::ReceiverColour;
}
inline constexpr bool geometryClipmapMirrorFormat(gfx::PixelFormat f) {
    return f==gfx::PixelFormat::RGBA8||f==gfx::PixelFormat::RGBA16F;
}
inline constexpr bool geometryClipmapIsReceiver(GeometryClipmapGpuPass pass) {
    return pass==GeometryClipmapGpuPass::MaterialReceiver||pass==GeometryClipmapGpuPass::SurfaceReceiver;
}
inline bool geometryClipmapReceiverRouteStable(const TerrainControlPbrLease& material) {
    // Auto with a VT lease can switch to direct on a late pin refusal;
    // don't independently choose different routes for the two receivers.
    if(!material||!material->assets)return false;
    const auto mode=material->assets->textureMode;
    return material->virtualTexture?mode==TerrainControlTextureMode::Virtual:
        mode==TerrainControlTextureMode::Direct||mode==TerrainControlTextureMode::Auto;
}
struct GeometryClipmapGpuStats {
    uint64_t immutableBufferBytes=0, atlasBytes=0, uploadBytes=0;
    uint64_t uploadRectangles=0, drawCalls=0, triangles=0, deferred=0;
    uint32_t residentAtlases=0;
    uint64_t blockTests=0,blocksOmitted=0;
    uint64_t transitionBytes=0,transitionUploads=0,transitionDraws=0;
    uint64_t pbrDraws=0,virtualDraws=0,feedbackDraws=0,farControlDraws=0;
    uint64_t displacementUploads=0,displacementDraws=0,macroAppearanceDraws=0;
    uint64_t residualReferenceUploads=0;
    uint64_t macroReplayBinds=0,macroGrainDraws=0,macroGrainReplayBinds=0;
    uint64_t materialReceiverDraws=0,surfaceReceiverDraws=0;
    uint64_t macroReceiverColourDraws=0,macroMaterialReceiverDraws=0,macroSurfaceReceiverDraws=0;
    uint64_t spotShadowDraws=0,mirrorDraws=0,staticColourDraws=0,localLightDraws=0,receiverColourDraws=0;
    uint64_t bakedMorphUploads=0,bakedMorphDraws=0;
};

// A capture can retain this immutable token but cannot edit the backing atlas.
// The same owner must execute every draw that uses the token, so every read
// is associated with the actual current GPU submission fence.
struct GeometryClipmapGpuView {
    GeometryClipmapHeightWindow window;
    uint64_t observerId=0;
    GeometryClipmapDisplacementLease displacement;
    // The extra R32F slice in the SAME pinned atlas contains the original
    // finest-lattice heights before CPU displacement, not a second mesh.
    bool residualReference=false;
    GeometryClipmapBakedMorphLease bakedMorph; // exact uploaded R32F heights, masked route only
};
using GeometryClipmapGpuLease=std::shared_ptr<const GeometryClipmapGpuView>;

// Immutable, submission-local grain publication. Only the actual prepared
// view/material and projection may use this U6 in the main and tile passes.
class GeometryClipmapGpuRenderer;
struct GeometryClipmapMacroGrainView {
    const GeometryClipmapGpuRenderer* owner=nullptr;
    GeometryClipmapGpuLease geometry;
    TerrainControlPbrLease material;
    std::array<float,16> projection{};
    float3 towardCamera{};
    bool orthographic=false;
    TerrainControlMacroGrainGpuUniforms uniforms{};
    TerrainMacroReliefLease relief; // optional exact asset publication
    TerrainDisplacementResidualLease residual; // exact displaced-base proof
    gfx::PixelFormat sampleColorFormat=gfx::PixelFormat::RGBA16F;
    uint64_t fence=0;
};
using GeometryClipmapMacroGrainLease=std::shared_ptr<const GeometryClipmapMacroGrainView>;

// Captured ONLY after an actual main opaque indexed draw. These are
// borrowed buffer identities and exact U0, not another geometry selection.
struct GeometryClipmapReplayDraw {
    gfx::PipelineHandle pipeline{};
    gfx::BufferHandle vertex{},index{};
    GeometryClipmapDrawUniforms uniforms{};
    uint32_t firstIndex=0,indexCount=0;
    bool transition=false,virtualColor=false,far=false,appearance=false,grains=false;
};
using GeometryClipmapDrawRecorder=std::function<void(const GeometryClipmapReplayDraw&)>;

class GeometryClipmapGpuRenderer final {
    struct Slot {
        gfx::TextureHandle texture{};
        std::optional<GeometryClipmapHeightWindow> window;
        GeometryClipmapGpuLease view;
        uint64_t fence=0,observerId=0;
        size_t bytes=0;
        bool referenceStorage=false;
    };
    struct TransitionSlot {
        gfx::BufferHandle vertex{},index{};
        std::shared_ptr<const GeometryClipmapMaskedPlan> mask;
        uint64_t fence=0;
        size_t bytes=0;
    };
public:
    explicit GeometryClipmapGpuRenderer(GeometryClipmapSettings settings={},uint32_t capacity=6)
        : settings_(settings) {
        validateGeometryClipmapSettings(settings_);
        if(!capacity||capacity>32)
            throw std::invalid_argument("GeometryClipmap GPU atlas capacity");
        slots_.resize(capacity);transitionSlots_.resize(capacity);
    }
    GeometryClipmapGpuRenderer(const GeometryClipmapGpuRenderer&)=delete;
    GeometryClipmapGpuRenderer& operator=(const GeometryClipmapGpuRenderer&)=delete;
    // GPU handles never implicitly outlive their Device or a capture callback.
    // The host must successfully shut down on the graphics owner thread.
    ~GeometryClipmapGpuRenderer() {assert(!device_ && "GeometryClipmap explicit shutdown required");}

    const GeometryClipmapSettings& settings() const noexcept {return settings_;}
    const GeometryClipmapGpuStats& stats() const noexcept {return stats_;}
    bool initialized() const noexcept {return ready_;}
    gfx::PixelFormat colourFormat() const noexcept {return colourFormat_;}
    const void* sourceIdentity()const noexcept{return sourceIdentity_;}
    bool ownsHeightSource(const GeometryClipmapHeightPages& pages)const noexcept{return source_==&pages;}
    const GeometryClipmapBlockTemplates* blockTemplates()const noexcept{return ready_?blockTemplates_.get():nullptr;}
    bool owns(const GeometryClipmapGpuLease& view) const noexcept {
        if(!view||!ready_)return false;
        return std::any_of(slots_.begin(),slots_.end(),[&](const auto& slot){
            return slot.view==view&&slot.window&&*slot.window==view->window&&slot.texture.valid();
        });
    }

    // Inside a recording frame but before any render pass. Failed partial
    // initialization retains its allocations until safe explicit shutdown.
    // No implicit retry, GPU idle wait or backend-specific resource escape.
    bool initialize(gfx::Device& d,gfx::PixelFormat format=gfx::PixelFormat::RGBA8) {
        if(device_)return device_==&d && ready_ && colourFormat_==format;
        const auto fence=d.gpuSubmissionFence();
        if(!fence||!d.gpuHealthy()||!d.canUpdateSharedBuffers()||
           !d.supports(gfx::PixelFormat::R32F)||
           !d.supportsTextureDimension(gfx::TextureDimension::Texture2DArray)||
           (format!=gfx::PixelFormat::RGBA8&&format!=gfx::PixelFormat::RGBA8_sRGB&&
            format!=gfx::PixelFormat::RGBA16F)||!d.supports(format))
            return false;
        auto topology=std::make_unique<GeometryClipmapBlockTemplates>(settings_.quarterCells);
        std::vector<std::array<float,2>> verts;
        const uint32_t side=4*settings_.quarterCells+1;
        verts.reserve(size_t(side)*side);
        for(uint32_t i=0;i<side*side;++i) {
            const auto v=topology->vertex(i);
            verts.push_back({float(v.x),float(v.z)});
        }
        size_t bytes=verts.size()*sizeof(verts[0]);
        for(uint32_t i=0;i<5;++i)
            bytes+=topology->indices(static_cast<GeometryClipmapTopology>(i)).size_bytes();
        auto budget=d.acquireGpuAllocationBudget();
        if(!budget||!budget->reserve(bytes))return false;
        budget_=std::move(budget);meshCharge_=bytes;device_=&d;
        colourFormat_=format;lastFence_=fence;
        gfx::BufferDesc bd{};
        bd.type=gfx::BufferType::Vertex;
        bd.usage=gfx::Usage::Immutable;
        bd.size=verts.size()*sizeof(verts[0]);bd.data=verts.data();
        bd.label="GeometryClipmap immutable lattice";
        vertex_=d.createBuffer(bd);
        if(!vertex_.valid())return false;
        bd.type=gfx::BufferType::Index;bd.label="GeometryClipmap immutable topology";
        for(uint32_t i=0;i<5;++i) {
            const auto idx=topology->indices(static_cast<GeometryClipmapTopology>(i));
            bd.size=idx.size_bytes();bd.data=idx.data();
            index_[i]=d.createBuffer(bd);
            counts_[i]=uint32_t(idx.size());
            if(!index_[i].valid())return false;
        }
        blockTemplates_=std::move(topology);
        stats_.immutableBufferBytes=bytes;
        gfx::ShaderDesc sd{};
        sd.glslVertex=shaders::kGeometryClipmapVS;
        sd.glslFragment=shaders::kGeometryClipmapFS;
        sd.msl=shaders::kGeometryClipmapMSL;
        sd.textureSlots=1;sd.uniformSlots=1;sd.label="GeometryClipmap surface";
        sd.linearTarget=format==gfx::PixelFormat::RGBA16F;
        colourShader_=d.createShader(sd);
        if(!colourShader_.valid())return false;
#if defined(__EMSCRIPTEN__)
        depthSource_.clear(); // GLSL depth shader is independent of Metal.
#else
        depthSource_=std::string("#define AIVERSE_CLIPMAP_DEPTH_ONLY 1\n")+shaders::kGeometryClipmapMSL;
#endif
        sd.glslFragment=shaders::kGeometryClipmapDepthFS;
        sd.msl=depthSource_.c_str();sd.label="GeometryClipmap depth";
        sd.linearTarget=false;
        depthShader_=d.createShader(sd);
        if(!depthShader_.valid())return false;
        gfx::PipelineDesc pd{};
        pd.shader=colourShader_;pd.attrCount=1;
        pd.attrs[0]={0,gfx::VertexFormat::Float2,0};
        pd.stride=sizeof(std::array<float,2>);
        pd.indexType=gfx::IndexType::UInt32;
        // Diagnostic geometry uses both sides, independent of backend winding.
        // Production raster policy can tighten culling after parity testing.
        pd.cull=gfx::CullMode::None;
        pd.colorFormat=format;pd.label="GeometryClipmap surface";
        colourPipeline_=d.createPipeline(pd);
        if(!colourPipeline_.valid())return false;
        pd.shader=depthShader_;pd.colorWrite=false;pd.depthOnly=true;
        pd.colorFormat=gfx::PixelFormat::RGBA8;pd.label="GeometryClipmap depth";
        depthPipeline_=d.createPipeline(pd);
        ready_=depthPipeline_.valid();
        return ready_;
    }

    // One world cache per renderer/config; pass the same world source on all
    // calls. A new source or rollback must change its presentation epoch.
    // Exact already-published snapshots may be shared even while in flight.
    // Dirty uploads only mutate slots with no capture leases AND completed GPU
    // use. At capacity, return no lease rather than stall or reuse live memory.
    GeometryClipmapGpuLease prepare(gfx::Device& d,GeometryClipmapHeightPages& pages,
            uint64_t observerId,const GeometryClipmapPlan& plan,
            size_t maxTexels=kGeometryClipmapMaxHeightTexels,
            const GeometryClipmapDisplacementLease& displacement={},
            std::optional<GeometryClipmapBakedMorphSettings> bakedMorph={}) {
        if(!usable(d)||!observerId||!d.canUpdateSharedBuffers())return defer();
        if(plan.count!=settings_.levels||plan.quarterCells!=settings_.quarterCells||
           plan.levels[0].spacingCm!=settings_.baseSpacingCm)
            throw std::invalid_argument("GeometryClipmap GPU plan/config mismatch");
        validateGeometryClipmapHeightPlan(plan,pages.worldLimitCm());
        if(displacement&&!geometryClipmapDisplacementCurrent(displacement,plan,observerId))return defer();
        if(bakedMorph&&(displacement||!validGeometryClipmapBakedMorphSettings(plan,*bakedMorph)))return defer();
        if(source_ && source_!=&pages)
            throw std::invalid_argument("GeometryClipmap GPU renderer belongs to another world cache");
        source_=&pages;sourceIdentity_=pages.sourceIdentity();
        const auto stamp=pages.stamp();
        if(d.warmPipelineColorStatus(colourPipeline_,colourFormat_)!=
           gfx::Device::PipelineColorWarmStatus::Ready)return defer();
        for(auto& slot:slots_)
            if(slot.view && slot.view->observerId==observerId &&
               slot.window && slot.window->plan==plan && slot.window->stamp==stamp&&
               slot.view->displacement==displacement&&
               ((!bakedMorph&&!slot.view->bakedMorph)||(bakedMorph&&slot.view->bakedMorph&&
                 slot.view->bakedMorph->settings==*bakedMorph)))
                return slot.view;
        const auto completed=d.gpuCompletedFence();
        Slot* chosen=nullptr;
        int best=-1;
        for(auto& slot:slots_) {
            if(slot.view&&slot.view.use_count()>1)continue;
            if(slot.fence&&slot.fence>completed)continue;
            // Keep scrolling history where possible. A fresh slot may need
            // a full initial fill; don't allocate it if the texel budget fails.
            const int score=slot.window&&slot.observerId==observerId&&
                !displacement&&!bakedMorph&&(!slot.view||(!slot.view->displacement&&!slot.view->bakedMorph))&&
                pages.canReuse(slot.window->stamp)?3:slot.texture.valid()?2:1;
            if(score>best){best=score;chosen=&slot;}
        }
        if(!chosen)return defer();
        auto& slot=*chosen;
        // Displacement is plan/material dependent. Never reuse a
        // height-only scroll delta over displaced contents, or vice versa.
        const bool fullRefresh=displacement||bakedMorph||(slot.view&&(slot.view->displacement||slot.view->bakedMorph));
        auto batch=prepareGeometryClipmapHeights(pages,plan,
            fullRefresh?std::optional<GeometryClipmapHeightWindow>{}:slot.window,maxTexels);
        if(!batch)return defer();
        GeometryClipmapBakedMorphLease baked;
        if(bakedMorph){
            baked=bakeGeometryClipmapMorph(pages,*batch,*bakedMorph);
            if(!baked)return defer();
        }
        const uint32_t side=4*plan.quarterCells+1;
        const size_t referenceCount=size_t(side)*side;
        // The extra reference transfer shares the caller's existing
        // upload work budget. Missing optional storage never suppresses
        // ordinary displaced geometry.
        bool wantReference=displacement&&displacement->residual&&
            d.maxFragmentTextureSlots()>=kTerrainMacroReliefTextureSlots&&
            batch->metres.size()>=referenceCount&&
            referenceCount<=maxTexels-batch->metres.size()&&
            (d.info().backend==gfx::Backend::Metal||d.info().backend==gfx::Backend::Vulkan);
        std::vector<float> originalReference;
        if(wantReference)originalReference.assign(batch->metres.begin(),batch->metres.begin()+referenceCount);
        if(displacement&&!combineGeometryClipmapDisplacement(*batch,*displacement))return defer();
        const auto fence=d.gpuSubmissionFence();
        const auto allocateAtlas=[&](bool reference){
            auto desc=geometryClipmapHeightTextureDesc(settings_);
            if(reference)++desc.arrayLayers; // slice levels: original finest lattice
            const size_t bytes=size_t(desc.width)*desc.height*desc.arrayLayers*sizeof(float);
            if(!budget_->reserve(bytes))return false;
            gfx::TextureHandle texture{};
            try {texture=d.createTexture(desc);}
            catch(...) {budget_->retire(bytes,0);throw;}
            if(!texture.valid()){budget_->retire(bytes,0);return false;}
            // chosen slot has no retained readers and its fence is complete.
            // Keep the old atlas untouched until replacement allocation succeeds.
            if(slot.texture.valid()){
                d.destroyTexture(slot.texture);
                budget_->retire(slot.bytes,0);stats_.atlasBytes-=slot.bytes;
            }else ++stats_.residentAtlases;
            slot.texture=texture;slot.bytes=bytes;slot.referenceStorage=reference;
            slot.view.reset();slot.window.reset();stats_.atlasBytes+=bytes;
            slot.fence=fence;lastFence_=std::max(lastFence_,fence);
            return true;
        };
        if(wantReference&&!slot.referenceStorage&&!allocateAtlas(true))wantReference=false;
        if(!slot.texture.valid()&&!allocateAtlas(false))return defer();
        batch->before=slot.window; // publication CAS, even after full rebuild
        slot.view.reset();
        // Track transfers even on partial failure; successful submission
        // does not imply completion. Do not retain an invalid publication.
        slot.fence=fence;lastFence_=std::max(lastFence_,fence);
        bool ok=false,referenceReady=false;
        try {
            ok=publishGeometryClipmapHeightTexture(d,slot.texture,settings_,pages,
                                                   *batch,slot.window,true);
            if(ok&&wantReference&&slot.referenceStorage&&d.gpuHealthy()){
                gfx::TextureUploadDesc u{};
                u.arrayLayer=int(plan.count);u.width=u.height=int(side);
                u.rowPitchBytes=int(side*sizeof(float));u.slicePitchBytes=int(referenceCount*sizeof(float));
                u.data=originalReference.data();
                referenceReady=d.updateTextureRegion(slot.texture,u);
            }
        } catch(...) {slot.window.reset();throw;}
        if(!ok||!d.gpuHealthy()){slot.window.reset();return defer();}
        slot.observerId=observerId;
        slot.view=std::make_shared<const GeometryClipmapGpuView>(
            GeometryClipmapGpuView{batch->after,observerId,displacement,referenceReady,baked});
        stats_.uploadBytes+=batch->metres.size()*sizeof(float);
        stats_.uploadRectangles+=batch->uploads.size();
        if(referenceReady){
            stats_.uploadBytes+=referenceCount*sizeof(float);++stats_.uploadRectangles;
            ++stats_.residualReferenceUploads;
        }
        if(displacement)++stats_.displacementUploads;
        if(baked)++stats_.bakedMorphUploads;
        return slot.view;
    }

    // Preflight material resources and all requested color variants BEFORE
    // registering callbacks/suppressing fallback. Source revision is checked
    // at this barrier; a captured immutable frame may replay its old lease.
    bool preparePbr(const GeometryClipmapGpuLease& view,const TerrainControlPbrLease& material,
                    GeometryClipmapRenderOriginCm origin,bool transition=false) {
        if(!device_||!usable(*device_)||!device_->canUpdateSharedBuffers()||!owns(view)||
           !terrainControlPbrMatches(material,origin,view->observerId)||
           (view->displacement&&(transition||view->displacement->material.lock()!=material||
             !geometryClipmapDisplacementCurrent(view->displacement,view->window.plan,view->observerId)))||
           !material->atlas->window.source||
           material->atlas->window.source->stamp()!=material->atlas->window.stamp||
           device_->maxFragmentTextureSlots()<7||
           device_->maxUniformBytes()<sizeof(TerrainControlPbrUniforms))
            return false;
        auto& d=*device_;
        const bool far=bool(material->farControl),macroAppearance=bool(material->macroAppearance);
        const size_t variant=(far?2:0)+(macroAppearance?4:0);
        if(macroAppearance&&d.maxUniformBytes()<sizeof(TerrainControlMacroGpuUniforms))return false;
        if(d.maxFragmentTextureSlots()<(far?8:7))return false;
        pbrReady_[variant]=ensurePbrPipeline(d,false,far,macroAppearance)&&
            d.warmPipelineColorStatus(pbrPipelines_[variant],colourFormat_)==gfx::Device::PipelineColorWarmStatus::Ready;
        if(!pbrReady_[variant])return false;
        if(transition) {
            pbrReady_[variant+1]=ensurePbrPipeline(d,true,far,macroAppearance)&&
                d.warmPipelineColorStatus(pbrPipelines_[variant+1],colourFormat_)==gfx::Device::PipelineColorWarmStatus::Ready;
            if(!pbrReady_[variant+1])return false;
        }
        if(!pinTerrainControlPbr(d,material))return false;
        if(material->virtualTexture) {
            const bool vt=prepareVirtualVariants(d,transition,false,far,macroAppearance)&&pinTerrainControlVirtual(d,material->virtualTexture);
            if(!vt&&material->assets->textureMode==TerrainControlTextureMode::Virtual)return false;
        }else if(material->assets->textureMode==TerrainControlTextureMode::Virtual)return false;
        return true;
    }

    // Prewarm exact receiver permutations before the host may suppress any
    // fallback tiles. RGBA16F signed surface data, same vertex/atlas owner.
    bool prepareReceivers(const GeometryClipmapGpuLease& view,const TerrainControlPbrLease& material,
            GeometryClipmapRenderOriginCm origin,uint8_t mask,bool transition=false) {
        if(!validGeometryClipmapReceivers(mask)||!geometryClipmapReceiverRouteStable(material)||
           !device_||!device_->supports(gfx::PixelFormat::RGBA16F)||
           !preparePbr(view,material,origin,transition))return false;
        auto& d=*device_;
        const bool vt=bool(material->virtualTexture),far=bool(material->farControl),appearance=bool(material->macroAppearance);
        for(bool surface:{false,true}) {
            if(!(mask&(surface?kGeometryClipmapSurfaceReceiver:kGeometryClipmapMaterialReceiver)))continue;
            if(!prepareReceiverPipeline(d,surface,false,vt,far,appearance)||
               (transition&&!prepareReceiverPipeline(d,surface,true,vt,far,appearance)))return false;
        }
        return true;
    }

    // Strict Luma receiver group: all three ordinary HDR passes, same
    // material route and geometry, no analytic fragment depth.
    bool prepareCheckedReceivers(const GeometryClipmapGpuLease& view,const TerrainControlPbrLease& material,
            GeometryClipmapRenderOriginCm origin,bool transition=false) {
        if(!device_||colourFormat_!=gfx::PixelFormat::RGBA16F)return false;
        const auto backend=device_->info().backend;
        return (backend==gfx::Backend::Metal||backend==gfx::Backend::Vulkan)&&
            prepareReceivers(view,material,origin,kGeometryClipmapReceivers,transition);
    }

    // Explicit selected masked MACRO receiver group. Direct near terrain
    // on an undisplaced base only; no residual/VT or far-control inference.
    bool prepareCheckedMacroReceivers(const GeometryClipmapGpuLease& view,
            const TerrainControlPbrLease& material,GeometryClipmapRenderOriginCm origin,
            const GeometryClipmapMacroGrainLease& grain,bool transition=false){
        if(!device_||!device_->canUpdateSharedBuffers()||!view||view->displacement||
           !material||!material->assets||material->virtualTexture||material->farControl||
           material->assets->textureMode!=TerrainControlTextureMode::Direct||
           !grain||grain->residual||grain->sampleColorFormat!=gfx::PixelFormat::RGBA16F||
           !macroRaySourceCurrent(*device_,view,material,grain)||
           !prepareCheckedReceivers(view,material,origin,transition))return false;
        auto& d=*device_;
        for(bool seam:{false,true}){
            if(seam&&!transition)continue;
            if(!prepareGrainPipeline(d,seam,false,false,macro::TileModelPass::None,bool(grain->relief),
                                     gfx::PixelFormat::RGBA16F,false))return false;
            for(bool surface:{false,true})
                if(!prepareMacroReceiverPipeline(d,surface,seam,bool(grain->relief)))return false;
        }
        return true;
    }

    // Optional auxiliary preflight, using the existing depth and colour
    // pipelines. The checked raster contract is available on Metal/Vulkan.
    // A mirror is only supported when its target matches the main colour
    // format, with a generation-stable ordinary PBR material route.
    bool prepareAuxiliary(const GeometryClipmapGpuLease& view,const TerrainControlPbrLease& material,
            GeometryClipmapRenderOriginCm origin,GeometryClipmapAuxiliaryPasses passes,
            bool transition=false) {
        if(!passes.any()||!device_||!usable(*device_)||!owns(view)||
           !device_->canUpdateSharedBuffers())return false;
        const auto backend=device_->info().backend;
        if(backend!=gfx::Backend::Metal&&backend!=gfx::Backend::Vulkan)return false;
        if(passes.spotCaster&&(!depthPipeline_.valid()||
           (transition&&!transitionDepthPipeline_.valid())))return false;
        if(passes.planarMirror&&(!geometryClipmapMirrorFormat(colourFormat_)||
           !geometryClipmapReceiverRouteStable(material)||!preparePbr(view,material,origin,transition)))return false;
        return true;
    }

    bool prepareStaticTemporal(const GeometryClipmapGpuLease& view,const TerrainControlPbrLease& material,
            GeometryClipmapRenderOriginCm origin,bool transition=false) {
        if(!device_||colourFormat_!=gfx::PixelFormat::RGBA16F||
           !geometryClipmapReceiverRouteStable(material)||material->virtualTexture)return false;
        const auto backend=device_->info().backend;
        return (backend==gfx::Backend::Metal||backend==gfx::Backend::Vulkan)&&
            preparePbr(view,material,origin,transition);
    }

    bool prepareLocalLighting(const GeometryClipmapGpuLease& view,const TerrainControlPbrLease& material,
            GeometryClipmapRenderOriginCm origin,bool transition=false) {
        if(!device_||!geometryClipmapMirrorFormat(colourFormat_)||
           !geometryClipmapReceiverRouteStable(material))return false;
        auto& d=*device_;
        if(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan)return false;
        const bool vt=bool(material->virtualTexture),far=bool(material->farControl),appearance=bool(material->macroAppearance);
        if(d.maxFragmentTextureSlots()<=geometryClipmapLocalLightTextureSlot(vt,far)||
           d.maxUniformBytes()<sizeof(LightUniforms)||!preparePbr(view,material,origin,transition))return false;
        return prepareLocalLightPipeline(d,false,vt,far,appearance)&&
            (!transition||prepareLocalLightPipeline(d,true,vt,far,appearance));
    }

    // Prepare the exact same geometry and a linear RGBA8 feedback variant
    // outside a pass. Never compile/allocate inside the feedback callback.
    bool prepareVirtualFeedback(const GeometryClipmapGpuLease& view,
            const TerrainControlPbrLease& material,GeometryClipmapRenderOriginCm origin,
            bool transition=false) {
        if(!device_||!usable(*device_)||!device_->canUpdateSharedBuffers()||!owns(view)||
           !terrainControlPbrMatches(material,origin,view->observerId)||
           (view->displacement&&(transition||view->displacement->material.lock()!=material||
             !geometryClipmapDisplacementCurrent(view->displacement,view->window.plan,view->observerId)))||
           !material->virtualTexture||!material->atlas->window.source||
           material->atlas->window.source->stamp()!=material->atlas->window.stamp||
           !terrainControlVirtualCurrent(material->virtualTexture))return false;
        auto& d=*device_;
        return prepareVirtualVariants(d,transition,true,bool(material->farControl))&&bool(pinTerrainControlPbr(d,material))&&
               pinTerrainControlVirtual(d,material->virtualTexture);
    }

    // Borrowed lease pins the atlas and its immutable window across captures.
    // The caller supplies the pass-specific matrix in the same rebased
    // coordinate system and matching target format/sample count (currently 1).
    // No allocations, uploads or GPU waits inside the draw callback.
    bool draw(gfx::Device& d,const GeometryClipmapGpuLease& view,
            const std::array<float,16>& vp,GeometryClipmapRenderOriginCm origin,
            GeometryClipmapGpuPass pass=GeometryClipmapGpuPass::Colour,
            float morphCells=2.f,std::array<float,3> colour={0.28f,0.36f,0.19f},
            const TerrainControlPbrLease& material={},const std::function<void()>& bindSunFrame={},
            const TerrainControlFeedbackSelection* feedbackSelection=nullptr,
            const GeometryClipmapDrawRecorder& record={},const GeometryClipmapMacroGrainLease& grain={},
            const GeometryClipmapLocalLighting* localLighting=nullptr) {
        if(!usable(d)||!view||view->bakedMorph)return false; // baked route is masked only
        Slot* slot=nullptr;
        for(auto& candidate:slots_)
            if(candidate.view==view){slot=&candidate;break;}
        if(!slot||!slot->texture.valid()||!slot->window||*slot->window!=view->window)
            return false;
        if(pass!=GeometryClipmapGpuPass::Colour&&pass!=GeometryClipmapGpuPass::DepthOnly&&
           pass!=GeometryClipmapGpuPass::VirtualFeedback&&!geometryClipmapIsReceiver(pass)&&!geometryClipmapIsAuxiliary(pass))return false;
        if(view->displacement&&!geometryClipmapIsDepth(pass)&&
           (!material||view->displacement->material.lock()!=material))return false;
        const auto& p=view->window.plan;
        // Validate ALL uniforms/topologies before encoding the first draw.
        std::array<GeometryClipmapDrawUniforms,kGeometryClipmapMaxLevels> uniforms{};
        for(uint32_t i=0;i<p.count;++i) {
            const auto variant=static_cast<uint32_t>(p.levels[i].topology);
            if(variant>=index_.size()||!index_[variant].valid())return false;
            uniforms[i]=makeGeometryClipmapDrawUniforms(p,i,vp,origin,view->displacement?0.f:morphCells,colour);
            setResidualReferenceUniforms(*view,i,uniforms[i]);
        }
        const bool receiver=geometryClipmapIsReceiver(pass);
        const bool surfaceReceiver=pass==GeometryClipmapGpuPass::SurfaceReceiver;
        const bool mirror=pass==GeometryClipmapGpuPass::MirrorColour;
        const bool spot=pass==GeometryClipmapGpuPass::SpotShadow;
        const bool staticColour=pass==GeometryClipmapGpuPass::StaticColour;
        const bool local=pass==GeometryClipmapGpuPass::LocalLightsColour;
        const bool receiverColour=pass==GeometryClipmapGpuPass::ReceiverColour;
        const bool checked=receiver||mirror||spot||staticColour||local||receiverColour;
        if((receiver||mirror||staticColour||local||receiverColour)&&(!geometryClipmapReceiverRouteStable(material)||record||grain))return false;
        if(receiverColour&&colourFormat_!=gfx::PixelFormat::RGBA16F)return false;
        if(local!=bool(localLighting)||(local&&(!geometryClipmapMirrorFormat(colourFormat_)||
            !validGeometryClipmapLocalLighting(d,*localLighting))))return false;
        if(staticColour&&(material->virtualTexture||colourFormat_!=gfx::PixelFormat::RGBA16F))return false;
        if(mirror&&!geometryClipmapMirrorFormat(colourFormat_))return false;
        if(spot&&(material||record||grain||bindSunFrame))return false;
        if(geometryClipmapIsAuxiliary(pass)&&d.info().backend!=gfx::Backend::Metal&&
           d.info().backend!=gfx::Backend::Vulkan)return false;
        const bool feedback=pass==GeometryClipmapGpuPass::VirtualFeedback;
        const bool pbr=bool(material)&&!feedback;
        const bool far=material&&bool(material->farControl);
        const bool macroAppearance=pbr&&bool(material->macroAppearance);
        const size_t variant=(far?2:0)+(macroAppearance?4:0);
        if(feedback!=bool(feedbackSelection)||((feedback||pbr)&&
           !terrainControlPbrMatches(material,origin,view->observerId)))return false;
        bool virtualColor=false;
        std::optional<TerrainControlPbrDrawTextures> materialTextures;
        std::optional<TerrainControlVirtualUniforms> feedbackUniforms;
        if(feedback) {
            if(!material||!feedbackReady_[variant])
                return false;
            feedbackUniforms=terrainControlFeedbackUniforms(material->virtualTexture,*feedbackSelection);
            if(!feedbackUniforms||!pinTerrainControlVirtual(d,material->virtualTexture))return false;
        }
        if(pbr) {
            if((pass!=GeometryClipmapGpuPass::Colour&&!receiver&&!mirror&&!staticColour&&!local&&!receiverColour)||!bindSunFrame||!pbrReady_[variant])
                return false;
            virtualColor=material->virtualTexture&&virtualReady_[variant]&&
                         pinTerrainControlVirtual(d,material->virtualTexture);
            if(!virtualColor&&material->assets->textureMode==TerrainControlTextureMode::Virtual)return false;
        }
        if(pbr||feedback) {
            materialTextures=pinTerrainControlPbr(d,material);
            if(!materialTextures)return false;
        }
        if((mirror||local||receiverColour)&&virtualColor!=bool(material->virtualTexture))return false;
        const auto localKey=geometryClipmapLocalLightKey(false,virtualColor,far,macroAppearance);
        const auto receiverKey=geometryClipmapReceiverIndex(surfaceReceiver,false,virtualColor,far,macroAppearance);
        if(receiver&&(virtualColor!=bool(material->virtualTexture)||!receiverReady_[receiverKey]))return false;
        if(local&&(!localLightReady_[localKey]||d.maxUniformBytes()<sizeof(LightUniforms)||
           d.maxFragmentTextureSlots()<=geometryClipmapLocalLightTextureSlot(virtualColor,far)))return false;
        bool grains=pbr&&!receiver&&!mirror&&!staticColour&&!local&&!receiverColour&&grainMatches(d,view,material,vp,grain)&&
            grainRouteReady(false,virtualColor,far,bool(grain->relief),grain->sampleColorFormat,bool(grain->residual));
        auto mainPipeline=local?localLightPipelines_[localKey]:receiver?receiverPipelines_[receiverKey]:feedback?feedbackPipelines_[variant]:pbr?
            (grains?grainPipelines_[grainKey(false,virtualColor,far,macro::TileModelPass::None,bool(grain->relief),grain->sampleColorFormat,bool(grain->residual))]:
                (virtualColor?virtualPipelines_[variant]:pbrPipelines_[variant])):
            pass==GeometryClipmapGpuPass::Colour?colourPipeline_:depthPipeline_;
        const auto fence=d.gpuSubmissionFence();
        slot->fence=std::max(slot->fence,fence);lastFence_=std::max(lastFence_,fence);
        // Only record commands for which the backend confirms actual
        // main-pass binding/encoding. Optional grain binding can still
        // fall back to ordinary PBR before any terrain draw is emitted.
        if(record&&pbr){
            if(!d.setPipelineChecked(mainPipeline)){
                if(!grains)return false;
                grains=false;mainPipeline=virtualColor?virtualPipelines_[variant]:pbrPipelines_[variant];
                if(!d.setPipelineChecked(mainPipeline))return false;
            }
        }else if(checked){if(!d.setPipelineChecked(mainPipeline))return false;}
        else d.setPipeline(mainPipeline);
        d.setVertexBuffer(vertex_);
        if(pbr||feedback) {
            if(pbr)bindSunFrame();
            bindTerrainControlPbr(d,*material,*materialTextures,virtualColor);
            if(macroAppearance)bindTerrainControlMacroAppearance(d,*material);
            if(grains){
                d.setUniforms(6,&grain->uniforms,sizeof grain->uniforms);
                if(grain->relief)d.setTexture(kTerrainMacroReliefTextureSlot,grain->relief->texture);
            }
            if(virtualColor)bindTerrainControlVirtual(d,*material->virtualTexture);
            if(local)bindGeometryClipmapLocalLighting(d,*localLighting,virtualColor,far);
            if(feedback) {
                d.setUniforms(3,&*feedbackUniforms,sizeof *feedbackUniforms);
                d.setTexture(0,slot->texture); // reserved slot, not sampled
            }
            d.setTexture(1,slot->texture);
        }else d.setTexture(0,slot->texture);
        for(uint32_t i=0;i<p.count;++i) {
            const auto variant=static_cast<uint32_t>(p.levels[i].topology);
            d.setIndexBuffer(index_[variant]);
            d.setUniforms(0,&uniforms[i],sizeof uniforms[i]);
            if((record&&pbr)||checked){
                if(!d.drawIndexedChecked(counts_[variant],0,0,1,false))return false;
            }else d.drawIndexed(counts_[variant]);
            if(record&&pbr) {
                record({mainPipeline,vertex_,index_[variant],uniforms[i],0,counts_[variant],
                    false,virtualColor,far,macroAppearance,grains});
            }
            ++stats_.drawCalls;if(spot)++stats_.spotShadowDraws;else if(mirror)++stats_.mirrorDraws;else if(staticColour)++stats_.staticColourDraws;else if(local)++stats_.localLightDraws;else if(receiverColour)++stats_.receiverColourDraws;else if(receiver){if(surfaceReceiver)++stats_.surfaceReceiverDraws;else ++stats_.materialReceiverDraws;}else if(pbr)++stats_.pbrDraws;if(virtualColor)++stats_.virtualDraws;if(feedback)++stats_.feedbackDraws;if(far)++stats_.farControlDraws;if(view->displacement)++stats_.displacementDraws;if(macroAppearance)++stats_.macroAppearanceDraws;if(grains)++stats_.macroGrainDraws;stats_.triangles+=counts_[variant]/3;
        }
        return d.gpuHealthy(); // encode status, not GPU execution proof
    }

    // Validate the immutable range selection before scene submission. The
    // planner/host is responsible for matching this mask to its suppressed
    // terrain cells and the canonical sample snapshot. Not a public wire ABI.
    bool ownsMasked(const GeometryClipmapGpuLease& view,
                    const GeometryClipmapMaskedPlan& mask)const {
        if(!owns(view)||!blockTemplates_||!mask.selected()||mask.window!=view->window||
           (mask.blocks.empty()&&mask.transition.empty())||
           mask.suppressed.empty()||!mask.coverageVersion||
           mask.tileSpanCm<=0||mask.tileSpanCm>409600||
           !std::isfinite(mask.morphCells)||mask.morphCells<0||
           mask.morphCells>float(settings_.quarterCells-1)||
           (mask.transition.empty()!=mask.transition.vertices.empty())||
           (!mask.transition.empty()&&mask.morphCells!=0.f)||
           (view->displacement&&(!mask.transition.empty()||mask.tileSpanCm!=view->displacement->terrainTileSpanCm))||
           (view->bakedMorph&&(!mask.transition.empty()||view->displacement||
             !geometryClipmapBakedMorphMatches(*view->bakedMorph,view->window,{mask.morphCells,mask.tileSpanCm}))))return false;
        const auto& p=view->window.plan;
        std::optional<std::pair<uint32_t,uint32_t>> previous;
        for(const auto& draw:mask.blocks) {
            if(draw.level>=p.count||draw.minHeightCm>draw.maxHeightCm||
               !clipmap_coverage_detail::validHeight(draw.minHeightCm)||
               !clipmap_coverage_detail::validHeight(draw.maxHeightCm)||
               draw.block>=blockTemplates_->blocks(p.levels[draw.level].topology).size())
                return false;
            const auto key=std::pair{draw.level,draw.block};
            if(previous&&*previous>=key)return false;
            previous=key;
        }
        return true;
    }

    // Upgrade the actual selected mask, not the caller's requested width.
    // The original immutable view remains pinned during preparation; it
    // must not be overwritten even if another observer is still using it.
    // No parent-bearing selected block or zero effective morph needs no
    // extra upload. Explicit positive morph cannot replace displacement.
    // source_ has the same owner-thread lifetime contract as prepare().
    GeometryClipmapGpuLease prepareSelectedBakedMorph(const GeometryClipmapGpuLease& base,
            const GeometryClipmapMaskedPlan& mask,size_t maxTexels=kGeometryClipmapMaxHeightTexels) {
        if(!device_||!usable(*device_)||!device_->canUpdateSharedBuffers()||
           !source_||maxTexels>kGeometryClipmapMaxHeightTexels||!ownsMasked(base,mask)||
           source_->stamp()!=mask.window.stamp)return {};
        if(base->bakedMorph)return base;
        if(mask.morphCells==0.f||std::none_of(mask.blocks.begin(),mask.blocks.end(),
                [&](const auto& b){return b.level+1<mask.window.plan.count;}))return base;
        if(base->displacement||!mask.transition.empty())return {};
        const GeometryClipmapBakedMorphSettings settings{mask.morphCells,mask.tileSpanCm};
        auto selected=prepare(*device_,*source_,base->observerId,base->window.plan,maxTexels,{},settings);
        if(!selected||!selected->bakedMorph||selected->observerId!=base->observerId||
           !ownsMasked(selected,mask)||source_->stamp()!=mask.window.stamp)return {};
        return selected;
    }

    // Called at the same owner-thread pre-pass barrier as prepare().
    // Transition meshes are immutable snapshots. A bounded slot owns a
    // CPU mask lease and its GPU allocation, so captured callbacks and
    // GPU-in-flight work cannot be overwritten. No allocations in draws.
    // The mask must not be modified after publication.
    bool prepareMasked(const GeometryClipmapGpuLease& view,
                       const std::shared_ptr<const GeometryClipmapMaskedPlan>& mask) {
        if(!device_||!usable(*device_)||!device_->canUpdateSharedBuffers()||
           !mask||!ownsMasked(view,*mask))return false;
        if(mask->transition.empty())return true;
        auto& d=*device_;
        if(!validTransitionMesh(mask->transition)||!ensureTransitionPipelines(d)||
           d.warmPipelineColorStatus(transitionColourPipeline_,colourFormat_)!=
             gfx::Device::PipelineColorWarmStatus::Ready) {
            ++stats_.deferred;return false;
        }
        for(auto& slot:transitionSlots_) {
            if(slot.mask==mask)return true;
            // Identical immutable geometry can retain its GPU allocation;
            // replacing the CPU mask identity must not invalidate a reader.
            if(slot.mask&&slot.mask.use_count()==1&&slot.mask->transition==mask->transition) {
                slot.mask=mask;return true;
            }
        }
        TransitionSlot* chosen=nullptr;
        const auto completed=d.gpuCompletedFence();
        for(auto& slot:transitionSlots_) {
            if(slot.mask&&slot.mask.use_count()>1)continue;
            if(slot.fence&&slot.fence>completed)continue;
            if(!chosen||!slot.bytes){chosen=&slot;if(!slot.bytes)break;}
        }
        if(!chosen){++stats_.deferred;return false;}
        auto& slot=*chosen;
        releaseTransitionSlot(d,slot);
        const auto& mesh=mask->transition;
        const size_t vbBytes=mesh.vertices.size()*sizeof(GeometryClipmapTransitionVertex);
        const size_t ibBytes=mesh.indices.size()*sizeof(uint32_t);
        const size_t bytes=vbBytes+ibBytes;
        if(!budget_->reserve(bytes)){++stats_.deferred;return false;}
        slot.bytes=bytes;stats_.transitionBytes+=bytes;
        slot.fence=d.gpuSubmissionFence();lastFence_=std::max(lastFence_,slot.fence);
        gfx::BufferDesc bd{};
        bd.type=gfx::BufferType::Vertex;bd.usage=gfx::Usage::Immutable;
        bd.size=vbBytes;bd.data=mesh.vertices.data();bd.label="GeometryClipmap transition vertices";
        slot.vertex=d.createBuffer(bd);
        if(!slot.vertex.valid()){++stats_.deferred;return false;}
        bd.type=gfx::BufferType::Index;bd.size=ibBytes;bd.data=mesh.indices.data();
        bd.label="GeometryClipmap transition indices";
        slot.index=d.createBuffer(bd);
        if(!slot.index.valid()||!d.gpuHealthy()){++stats_.deferred;return false;}
        slot.mask=mask;++stats_.transitionUploads;
        return true;
    }

    // Same immutable VB/IB and atlas as the full path, no new uploads.
    // Masked spatial morph is pinned at tile boundaries; transition meshes
    // currently use unmorphed lattice heights. Coalesce each
    // contiguous run; trim invisible leading/trailing blocks independently
    // for the active view/light matrix. Interior invisible blocks may remain
    // in the run deliberately to avoid increasing the draw-call count.
    bool drawMasked(gfx::Device& d,const GeometryClipmapGpuLease& view,
            const GeometryClipmapMaskedPlan& mask,
            const std::array<float,16>& vp,GeometryClipmapRenderOriginCm origin,
            GeometryClipmapGpuPass pass=GeometryClipmapGpuPass::Colour,
            std::array<float,3> colour={0.28f,0.36f,0.19f},
            const TerrainControlPbrLease& material={},const std::function<void()>& bindSunFrame={},
            const TerrainControlFeedbackSelection* feedbackSelection=nullptr,
            const GeometryClipmapDrawRecorder& record={},const GeometryClipmapMacroGrainLease& grain={},
            const GeometryClipmapLocalLighting* localLighting=nullptr) {
        if(!usable(d)||!ownsMasked(view,mask)||
           (pass!=GeometryClipmapGpuPass::Colour&&pass!=GeometryClipmapGpuPass::DepthOnly&&
            pass!=GeometryClipmapGpuPass::VirtualFeedback&&!geometryClipmapIsReceiver(pass)&&!geometryClipmapIsAuxiliary(pass)))
            return false;
        Slot* slot=nullptr;
        for(auto& candidate:slots_)if(candidate.view==view){slot=&candidate;break;}
        if(!slot)return false;
        TransitionSlot* transition=nullptr;
        if(!mask.transition.empty()) {
            for(auto& candidate:transitionSlots_)if(candidate.mask.get()==&mask) {
                transition=&candidate;break;
            }
            if(!transition||!transition->vertex.valid()||!transition->index.valid()||
               !transitionColourPipeline_.valid()||!transitionDepthPipeline_.valid())
                return false; // no partial lattice draw without its replacement
        }
        if(view->displacement&&!geometryClipmapIsDepth(pass)&&
           (!material||view->displacement->material.lock()!=material))return false;
        const auto& p=view->window.plan;
        std::array<GeometryClipmapDrawUniforms,kGeometryClipmapMaxLevels> uniforms{};
        for(uint32_t i=0;i<p.count;++i){
            uniforms[i]=makeGeometryClipmapDrawUniforms(p,i,vp,origin,
                (view->displacement||view->bakedMorph)?0.f:mask.morphCells,colour,mask.tileSpanCm);
            setResidualReferenceUniforms(*view,i,uniforms[i]);
        }
        const bool receiver=geometryClipmapIsReceiver(pass);
        const bool surfaceReceiver=pass==GeometryClipmapGpuPass::SurfaceReceiver;
        const bool mirror=pass==GeometryClipmapGpuPass::MirrorColour;
        const bool spot=pass==GeometryClipmapGpuPass::SpotShadow;
        const bool staticColour=pass==GeometryClipmapGpuPass::StaticColour;
        const bool local=pass==GeometryClipmapGpuPass::LocalLightsColour;
        const bool receiverColour=pass==GeometryClipmapGpuPass::ReceiverColour;
        const bool checked=receiver||mirror||spot||staticColour||local||receiverColour;
        const bool checkedGrains=bool(grain)&&(receiver||receiverColour);
        if((receiver||mirror||staticColour||local||receiverColour)&&
           (!geometryClipmapReceiverRouteStable(material)||record||(grain&&!checkedGrains)))return false;
        if(checkedGrains&&(view->displacement||grain->residual||material->virtualTexture||material->farControl||
           material->assets->textureMode!=TerrainControlTextureMode::Direct||
           grain->sampleColorFormat!=gfx::PixelFormat::RGBA16F||
           !grainMatches(d,view,material,vp,grain)||!macroRaySourceCurrent(d,view,material,grain)))return false;
        if(receiverColour&&colourFormat_!=gfx::PixelFormat::RGBA16F)return false;
        if(local!=bool(localLighting)||(local&&(!geometryClipmapMirrorFormat(colourFormat_)||
            !validGeometryClipmapLocalLighting(d,*localLighting))))return false;
        if(staticColour&&(material->virtualTexture||colourFormat_!=gfx::PixelFormat::RGBA16F))return false;
        if(mirror&&!geometryClipmapMirrorFormat(colourFormat_))return false;
        if(spot&&(material||record||grain||bindSunFrame))return false;
        if(geometryClipmapIsAuxiliary(pass)&&d.info().backend!=gfx::Backend::Metal&&
           d.info().backend!=gfx::Backend::Vulkan)return false;
        const bool feedback=pass==GeometryClipmapGpuPass::VirtualFeedback;
        const bool pbr=bool(material)&&!feedback;
        const bool far=material&&bool(material->farControl);
        const bool macroAppearance=pbr&&bool(material->macroAppearance);
        const size_t variant=(far?2:0)+(macroAppearance?4:0);
        if(feedback!=bool(feedbackSelection)||((feedback||pbr)&&
           !terrainControlPbrMatches(material,origin,view->observerId)))return false;
        bool virtualColor=false;
        std::optional<TerrainControlPbrDrawTextures> materialTextures;
        std::optional<TerrainControlVirtualUniforms> feedbackUniforms;
        if(feedback) {
            if(!material||!feedbackReady_[variant]||(transition&&!feedbackReady_[variant+1]))
                return false;
            feedbackUniforms=terrainControlFeedbackUniforms(material->virtualTexture,*feedbackSelection);
            if(!feedbackUniforms||!pinTerrainControlVirtual(d,material->virtualTexture))return false;
        }
        if(pbr) {
            if((pass!=GeometryClipmapGpuPass::Colour&&!receiver&&!mirror&&!staticColour&&!local&&!receiverColour)||!bindSunFrame||!pbrReady_[variant]||(transition&&!pbrReady_[variant+1]))
                return false;
            virtualColor=material->virtualTexture&&virtualReady_[variant]&&(!transition||virtualReady_[variant+1])&&
                         pinTerrainControlVirtual(d,material->virtualTexture);
            if(!virtualColor&&material->assets->textureMode==TerrainControlTextureMode::Virtual)return false;
        }
        if(pbr||feedback) {
            materialTextures=pinTerrainControlPbr(d,material);
            if(!materialTextures)return false;
        }
        if((mirror||local||receiverColour)&&virtualColor!=bool(material->virtualTexture))return false;
        const auto localKey=geometryClipmapLocalLightKey(false,virtualColor,far,macroAppearance);
        const auto receiverKey=geometryClipmapReceiverIndex(surfaceReceiver,false,virtualColor,far,macroAppearance);
        if(receiver&&(virtualColor!=bool(material->virtualTexture)||!receiverReady_[receiverKey]||
           (transition&&!receiverReady_[receiverKey+1])))return false;
        if(local&&(!localLightReady_[localKey]||(transition&&!localLightReady_[localKey+1])||
           d.maxUniformBytes()<sizeof(LightUniforms)||d.maxFragmentTextureSlots()<=geometryClipmapLocalLightTextureSlot(virtualColor,far)))return false;
        const auto checkedMacroPipeline=[&](bool seam)->gfx::PipelineHandle{
            if(!checkedGrains)return {};
            if(receiver){
                const auto key=geometryClipmapMacroReceiverIndex(surfaceReceiver,seam,bool(grain->relief));
                return macroReceiverReady_[key]?macroReceiverPipelines_[key]:gfx::PipelineHandle{};
            }
            const auto key=grainKey(seam,false,false,macro::TileModelPass::None,bool(grain->relief),
                                    gfx::PixelFormat::RGBA16F,false);
            return grainReady_[key]?grainPipelines_[key]:gfx::PipelineHandle{};
        };
        // Refuse the whole group rather than choosing an ordinary shader.
        if(checkedGrains&&(!checkedMacroPipeline(false).valid()||
                           (transition&&!checkedMacroPipeline(true).valid())))return false;
        bool grains=checkedGrains||(pbr&&!receiver&&!mirror&&!staticColour&&!local&&!receiverColour&&grainMatches(d,view,material,vp,grain)&&
            grainRouteReady(false,virtualColor,far,bool(grain->relief),grain->sampleColorFormat,bool(grain->residual))&&
            (!transition||grainRouteReady(true,virtualColor,far,bool(grain->relief),grain->sampleColorFormat,bool(grain->residual))));
        auto mainPipeline=checkedGrains?checkedMacroPipeline(false):local?localLightPipelines_[localKey]:receiver?receiverPipelines_[receiverKey]:feedback?feedbackPipelines_[variant]:pbr?
            (grains?grainPipelines_[grainKey(false,virtualColor,far,macro::TileModelPass::None,bool(grain->relief),grain->sampleColorFormat,bool(grain->residual))]:
                (virtualColor?virtualPipelines_[variant]:pbrPipelines_[variant])):
            pass==GeometryClipmapGpuPass::Colour?colourPipeline_:depthPipeline_;
        const auto fence=d.gpuSubmissionFence();
        slot->fence=std::max(slot->fence,fence);lastFence_=std::max(lastFence_,fence);
        if(transition)transition->fence=std::max(transition->fence,fence);
        // Only record commands for which the backend confirms actual
        // main-pass binding/encoding. Optional grain binding can still
        // fall back to ordinary PBR before any terrain draw is emitted.
        if(record&&pbr){
            if(!d.setPipelineChecked(mainPipeline)){
                if(!grains)return false;
                grains=false;mainPipeline=virtualColor?virtualPipelines_[variant]:pbrPipelines_[variant];
                if(!d.setPipelineChecked(mainPipeline))return false;
            }
        }else if(checked){if(!d.setPipelineChecked(mainPipeline))return false;}
        else d.setPipeline(mainPipeline);
        d.setVertexBuffer(vertex_);
        if(pbr||feedback) {
            if(pbr)bindSunFrame();
            bindTerrainControlPbr(d,*material,*materialTextures,virtualColor);
            if(macroAppearance)bindTerrainControlMacroAppearance(d,*material);
            if(grains){
                d.setUniforms(6,&grain->uniforms,sizeof grain->uniforms);
                if(grain->relief)d.setTexture(kTerrainMacroReliefTextureSlot,grain->relief->texture);
            }
            if(virtualColor)bindTerrainControlVirtual(d,*material->virtualTexture);
            if(local)bindGeometryClipmapLocalLighting(d,*localLighting,virtualColor,far);
            if(feedback) {
                d.setUniforms(3,&*feedbackUniforms,sizeof *feedbackUniforms);
                d.setTexture(0,slot->texture); // reserved slot, not sampled
            }
            d.setTexture(1,slot->texture);
        }else d.setTexture(0,slot->texture);
        uint32_t boundLevel=std::numeric_limits<uint32_t>::max();
        for(size_t begin=0;begin<mask.blocks.size();) {
            size_t end=begin+1;
            const uint32_t level=mask.blocks[begin].level;
            while(end<mask.blocks.size()&&mask.blocks[end].level==level&&
                  mask.blocks[end].block==mask.blocks[end-1].block+1)++end;
            const auto& l=p.levels[level];
            const auto blocks=blockTemplates_->blocks(l.topology);
            size_t firstVisible=end,lastVisible=end;
            for(size_t i=begin;i<end;++i) {
                ++stats_.blockTests;
                auto item=mask.blocks[i];
                if(view->displacement) {
                    const int32_t expand=int32_t(std::ceil(view->displacement->maxOffsetMetres*100.f))+2;
                    item.minHeightCm-=expand;item.maxHeightCm+=expand;
                }
                if(view->bakedMorph){
                    // Do not assume a planner/reference rounding bound is
                    // exact. Retained atlas extrema are conservative for all blocks.
                    item.minHeightCm=std::min(item.minHeightCm,view->bakedMorph->minHeightCm);
                    item.maxHeightCm=std::max(item.maxHeightCm,view->bakedMorph->maxHeightCm);
                }
                if(geometryClipmapBlockVisible(l,blocks[item.block],item,vp,origin,d.info().clipDepthZeroToOne)) {
                    if(firstVisible==end)firstVisible=i;
                    lastVisible=i;
                }
            }
            if(firstVisible==end)stats_.blocksOmitted+=end-begin;
            else {
                stats_.blocksOmitted+=(firstVisible-begin)+(end-1-lastVisible);
                const auto& first=blocks[mask.blocks[firstVisible].block];
                const auto& last=blocks[mask.blocks[lastVisible].block];
                const uint32_t count=last.firstIndex+last.indexCount-first.firstIndex;
                if(boundLevel!=level) {
                    const auto variant=static_cast<uint32_t>(l.topology);
                    d.setIndexBuffer(index_[variant]);
                    d.setUniforms(0,&uniforms[level],sizeof uniforms[level]);
                    boundLevel=level;
                }
                if((record&&pbr)||checked){
                    if(!d.drawIndexedChecked(count,first.firstIndex,0,1,false))return false;
                }else d.drawIndexed(count,first.firstIndex);
                if(record&&pbr)record({mainPipeline,
                    vertex_,index_[uint32_t(l.topology)],uniforms[level],first.firstIndex,count,
                    false,virtualColor,far,macroAppearance,grains});
                if(view->bakedMorph)++stats_.bakedMorphDraws;
                ++stats_.drawCalls;if(spot)++stats_.spotShadowDraws;else if(mirror)++stats_.mirrorDraws;else if(staticColour)++stats_.staticColourDraws;else if(local)++stats_.localLightDraws;else if(receiverColour)++stats_.receiverColourDraws;else if(receiver){if(surfaceReceiver)++stats_.surfaceReceiverDraws;else ++stats_.materialReceiverDraws;}else if(pbr)++stats_.pbrDraws;if(virtualColor)++stats_.virtualDraws;if(feedback)++stats_.feedbackDraws;if(far)++stats_.farControlDraws;if(view->displacement)++stats_.displacementDraws;if(macroAppearance)++stats_.macroAppearanceDraws;if(grains&&!receiver)++stats_.macroGrainDraws;stats_.triangles+=count/3;
                if(checkedGrains){
                    if(receiverColour)++stats_.macroReceiverColourDraws;
                    else if(surfaceReceiver)++stats_.macroSurfaceReceiverDraws;
                    else ++stats_.macroMaterialReceiverDraws;
                }
            }
            begin=end;
        }
        if(transition) {
            auto u=makeGeometryClipmapDrawUniforms(p,0,vp,origin,0,colour);
            u.level[0]=int32_t(origin.x);u.level[1]=int32_t(origin.z);
            auto seamPipeline=checkedGrains?checkedMacroPipeline(true):local?localLightPipelines_[localKey+1]:receiver?receiverPipelines_[receiverKey+1]:feedback?feedbackPipelines_[variant+1]:pbr?
                (grains?grainPipelines_[grainKey(true,virtualColor,far,macro::TileModelPass::None,bool(grain->relief),grain->sampleColorFormat,bool(grain->residual))]:
                    (virtualColor?virtualPipelines_[variant+1]:pbrPipelines_[variant+1])):
                pass==GeometryClipmapGpuPass::Colour?transitionColourPipeline_:transitionDepthPipeline_;
            if(record&&pbr){
                if(!d.setPipelineChecked(seamPipeline)){
                    if(!grains)return false;
                    grains=false;seamPipeline=virtualColor?virtualPipelines_[variant+1]:pbrPipelines_[variant+1];
                    if(!d.setPipelineChecked(seamPipeline))return false;
                }
            }else if(checked){if(!d.setPipelineChecked(seamPipeline))return false;}
            else d.setPipeline(seamPipeline);
            if(pbr||feedback) {
                if(pbr)bindSunFrame();
                bindTerrainControlPbr(d,*material,*materialTextures,virtualColor);
                if(macroAppearance)bindTerrainControlMacroAppearance(d,*material);
                if(grains){
                d.setUniforms(6,&grain->uniforms,sizeof grain->uniforms);
                if(grain->relief)d.setTexture(kTerrainMacroReliefTextureSlot,grain->relief->texture);
            }
                if(virtualColor)bindTerrainControlVirtual(d,*material->virtualTexture);
                if(local)bindGeometryClipmapLocalLighting(d,*localLighting,virtualColor,far);
                if(feedback) {
                    d.setUniforms(3,&*feedbackUniforms,sizeof *feedbackUniforms);
                    d.setTexture(0,slot->texture);
                }
                d.setTexture(1,slot->texture);
            }
            d.setVertexBuffer(transition->vertex);d.setIndexBuffer(transition->index);
            d.setUniforms(0,&u,sizeof u);
            const uint32_t count=uint32_t(mask.transition.indices.size());
            if((record&&pbr)||checked){
                if(!d.drawIndexedChecked(count,0,0,1,false))return false;
            }else d.drawIndexed(count);
            if(record&&pbr)record({seamPipeline,
                transition->vertex,transition->index,u,0,count,true,virtualColor,far,macroAppearance,grains});
            ++stats_.drawCalls;++stats_.transitionDraws;if(spot)++stats_.spotShadowDraws;else if(mirror)++stats_.mirrorDraws;else if(staticColour)++stats_.staticColourDraws;else if(local)++stats_.localLightDraws;else if(receiverColour)++stats_.receiverColourDraws;else if(receiver){if(surfaceReceiver)++stats_.surfaceReceiverDraws;else ++stats_.materialReceiverDraws;}else if(pbr)++stats_.pbrDraws;if(virtualColor)++stats_.virtualDraws;if(feedback)++stats_.feedbackDraws;if(far)++stats_.farControlDraws;if(view->displacement)++stats_.displacementDraws;if(macroAppearance)++stats_.macroAppearanceDraws;if(grains&&!receiver)++stats_.macroGrainDraws;stats_.triangles+=count/3;
            if(checkedGrains){
                if(receiverColour)++stats_.macroReceiverColourDraws;
                else if(surfaceReceiver)++stats_.macroSurfaceReceiverDraws;
                else ++stats_.macroMaterialReceiverDraws;
            }
        }
        return d.gpuHealthy();
    }

    // Optional native MACRO replay admission. Prepare BOTH original color
    // routes that can be selected in Auto, before any scratch encoder.
    // Failure leaves the ordinary terrain draw unchanged and unrepresented
    // custom opaque geometry still blocks composition.
    bool prepareMacroReplay(const GeometryClipmapGpuLease& view,
            const TerrainControlPbrLease& material,GeometryClipmapRenderOriginCm origin,
            bool transition=false,gfx::PixelFormat sampleFormat=gfx::PixelFormat::RGBA16F) {
        if(!validMacroSampleFormat(sampleFormat)||!device_||!usable(*device_)||!device_->canUpdateSharedBuffers()||
           colourFormat_!=gfx::PixelFormat::RGBA16F||!owns(view)||
           !terrainControlPbrMatches(material,origin,view->observerId)||
           !material->atlas->window.source||
           material->atlas->window.source->stamp()!=material->atlas->window.stamp||
           !device_->supportsRenderTargetPasses()||device_->maxUniformBytes()<sizeof(macro::TileModelUniforms))
            return false;
        auto& d=*device_;
        if(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan)return false;
        const bool far=bool(material->farControl),appearance=bool(material->macroAppearance);
        const size_t i=(far?2:0)+(appearance?4:0);
        if(!pbrReady_[i]||(transition&&!pbrReady_[i+1]))return false;
        const bool mayVirtual=material->virtualTexture&&virtualReady_[i]&&
                              (!transition||virtualReady_[i+1]);
        for(bool vt:{false,true}) {
            if(vt&&!mayVirtual)continue;
            for(bool seam:{false,true}) {
                if(seam&&!transition)continue;
                for(bool native:{false,true})
                    if(!prepareMacroReplayPipeline(d,seam,vt,far,appearance,native,sampleFormat))return false;
            }
        }
        return true;
    }

    // Prepare all phases before opening any main/scratch encoder. The
    // ordinary PBR/replay routes were prewarmed by the caller and remain
    // available on any optional grain failure. No new geometry resources.
    GeometryClipmapMacroGrainLease prepareMacroGrains(const GeometryClipmapGpuLease& view,
            const TerrainControlPbrLease& material,GeometryClipmapRenderOriginCm origin,
            const std::array<float,16>& vp,float3 towardCamera,bool orthographic,
            bool transition=false,gfx::PixelFormat sampleFormat=gfx::PixelFormat::RGBA16F) {
        if(!validMacroSampleFormat(sampleFormat)||!device_||!usable(*device_)||!device_->canUpdateSharedBuffers()||!owns(view)||
           colourFormat_!=gfx::PixelFormat::RGBA16F||
           !terrainControlPbrMatches(material,origin,view->observerId)||
           !material->macroAppearance||!material->assets||!material->assets->macroPalette||
           !material->atlas->window.source||
           material->atlas->window.source->stamp()!=material->atlas->window.stamp||
           !device_->supportsRenderTargetPasses()||
           device_->maxUniformBytes()<sizeof(TerrainControlMacroGrainGpuUniforms))return {};
        auto& d=*device_;
        if(d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan)return {};
        for(float x:vp)if(!std::isfinite(x))return {};
        const auto displacement=view->displacement;
        TerrainDisplacementResidualLease residual;
        if(displacement){
            if(transition||!view->residualReference||displacement->material.lock()!=material||
               !geometryClipmapDisplacementCurrent(displacement,view->window.plan,view->observerId)||
               !terrainDisplacementResidualMatches(displacement->residual,displacement->assets,material)||
               !displacement->seamFadeCells||displacement->seamFadeCells>8||
               !(displacement->strength>0.f&&displacement->strength<=1.f))return {};
            residual=displacement->residual;
        }
        const auto grainOnly=packTerrainControlMacroGrains(*material->assets->macroPalette,
            material->macroDetailCap,bool(displacement),towardCamera,orthographic,d.info().clipDepthZeroToOne,origin);
        auto packed=grainOnly.value_or(TerrainControlMacroGrainGpuUniforms{});
        TerrainMacroReliefLease relief;
        const auto& publication=material->assets->macroRelief;
        if(publication&&material->macroDetailCap>=2&&
           d.maxFragmentTextureSlots()>=kTerrainMacroReliefTextureSlots&&
           terrainMacroReliefPublicationMatches(publication,material->assets->macroPalette,
                                               material->assets->arrays,d.textureResources())){
            bool anyRelief=false;
            const float blendExtent=terrainControlMacroBlendExtent(*material->assets,d.textureResources());
            for(uint32_t slot=0;slot<32;++slot){
                if(residual&&!(residual->slots()&(uint32_t(1)<<slot)))continue;
                macro::AnalyticGpuParams q;
                if(packTerrainMacroReliefSlot(publication->layout,slot,material->macroDetailCap,
                    towardCamera,orthographic,d.info().clipDepthZeroToOne,q)){
                    const auto& slope=publication->slopeUv[slot];
                    if(std::isfinite(slope[0])&&std::isfinite(slope[1])&&slope[0]>0.f&&slope[1]>0.f){
                        q.grain[1]=slope[0];q.grain[2]=slope[1];
                        q.shape[3]=blendExtent;
                    }
                    if(residual){
                        // This ABI is reserved for the exact displaced-base
                        // shader; no grain-only or full substrate trace.
                        if(!(q.grain[1]>0.f&&q.grain[2]>0.f))continue;
                        q.pigment[2]=2.f;q.pigment[3]=displacement->strength;
                        q.shape[3]=float(displacement->seamFadeCells);
                    }else {
                        // Only eligible granular Macro3 profiles become a
                        // composite; every other slot retains continuous relief.
                        (void)promoteTerrainMacroCompositeSlot(publication->layout,slot,
                            material->macroDetailCap,towardCamera,orthographic,d.info().clipDepthZeroToOne,q);
                    }
                    packed.slots[slot]=q;anyRelief=true;
                }
            }
            if(anyRelief)relief=publication;
        }
        if(!relief&&!grainOnly)return {};
        if(!packTerrainMacroGrainCharts(packed,*material->assets->macroPalette,origin))return {};
        const bool far=bool(material->farControl);
        const size_t i=(far?2:0)+4;
        if(!pbrReady_[i]||(transition&&!pbrReady_[i+1]))return {};
        const bool mayVirtual=material->virtualTexture&&virtualReady_[i]&&
                              (!transition||virtualReady_[i+1]);
        using Phase=macro::TileModelPass;
        const auto warmRoutes=[&](bool withRelief){
            for(bool vt:{false,true}){
                if(vt&&!mayVirtual)continue;
                for(bool seam:{false,true}){
                    if(seam&&!transition)continue;
                    for(Phase phase:{Phase::None,Phase::NativeCentre,Phase::Base,Phase::Candidate})
                        if(!prepareGrainPipeline(d,seam,vt,far,phase,withRelief,sampleFormat,bool(residual)))return false;
                }
            }
            return true;
        };
        // Failure of the optional relief permutations does not disable a
        // previously supported grain-only chart or ordinary terrain.
        if(relief&&!warmRoutes(true)){
            relief.reset();if(!grainOnly)return {};
            packed=*grainOnly;
        }
        if(!relief&&!warmRoutes(false))return {};
        auto next=std::make_shared<GeometryClipmapMacroGrainView>();
        next->owner=this;next->geometry=view;next->material=material;
        next->projection=vp;next->towardCamera=towardCamera;next->orthographic=orthographic;
        next->uniforms=packed;next->relief=relief;next->residual=residual;next->fence=d.gpuSubmissionFence();
        next->sampleColorFormat=sampleFormat;
        return next;
    }

    // CPU ray-only diagnostic admission; no shader/depth parity claim.
    // The host retains the exact prepared view/material and freezes both
    // authoritative maps until the synchronous diagnostic is complete.
    bool macroRaySourceCurrent(const gfx::Device& d,const GeometryClipmapGpuLease& view,
            const TerrainControlPbrLease& material,const GeometryClipmapMacroGrainLease& grain)const{
        return usable(d)&&owns(view)&&source_&&source_->stamp()==view->window.stamp&&
            grain&&grainMatches(d,view,material,grain->projection,grain)&&
            terrainControlPbrMatches(material,material->renderOrigin,view->observerId)&&
            material->atlas->window.source&&
            material->atlas->window.source->stamp()==material->atlas->window.stamp;
    }

    // Only the canonical replay helper issues indexed draws. Bind the exact
    // captured main-pass resource/variant and U0; never recull or choose a
    // different VT route. Ordinary sources retain 6c1 metadata; grain
    // sources use phase-specific variants and the original immutable U6.
    bool bindMacroReplay(gfx::Device& d,const GeometryClipmapGpuLease& view,
            const std::shared_ptr<const GeometryClipmapMaskedPlan>& mask,
            const TerrainControlPbrLease& material,const GeometryClipmapReplayDraw& draw,
            const macro::TileModelUniforms& tile,bool nativeCentre,
            const std::function<bool()>& bindSunFrame,const GeometryClipmapMacroGrainLease& grain={},
            gfx::PixelFormat sampleFormat=gfx::PixelFormat::RGBA16F) {
        if(!validMacroSampleFormat(sampleFormat)||!usable(d)||!owns(view)||!material||!bindSunFrame||
           !terrainControlPbrMatches(material,material->renderOrigin,view->observerId)||
           draw.far!=bool(material->farControl)||draw.appearance!=bool(material->macroAppearance)||
           (view->displacement&&view->displacement->material.lock()!=material)||
           (mask&&!ownsMasked(view,*mask))||!draw.indexCount||draw.indexCount%3||draw.firstIndex%3||
           tile.owner[2]!=0.f||(tile.owner[3]!=0.f&&tile.owner[3]!=1.f)||
           (nativeCentre&&tile.owner[3]!=1.f))return false;
        const size_t i=(draw.far?2:0)+(draw.appearance?4:0)+(draw.transition?1:0);
        const size_t key=i+(draw.virtualColor?8:0)+(nativeCentre?16:0)+
            (!nativeCentre&&sampleFormat==gfx::PixelFormat::RGBA32F?32:0);
        gfx::PipelineHandle replay{};
        if(draw.grains){
            using Phase=macro::TileModelPass;
            const auto phase=nativeCentre?Phase::NativeCentre:tile.owner[3]==0.f?Phase::Candidate:Phase::Base;
            if(!grainMatches(d,view,material,draw.uniforms.viewProjection,grain)||!draw.appearance||
               grain->sampleColorFormat!=sampleFormat)return false;
            const bool withRelief=bool(grain->relief);
            const bool withResidual=bool(grain->residual);
            if(withResidual){
                if(draw.transition)return false;
                auto expected=draw.uniforms;
                expected.mask[3]=0;
                if(draw.uniforms.level[3]==0)setResidualReferenceUniforms(*view,0,expected);
                if(expected.mask!=draw.uniforms.mask)return false;
            }
            const auto mainKey=grainKey(draw.transition,draw.virtualColor,draw.far,Phase::None,withRelief,sampleFormat,withResidual);
            const auto phaseKey=grainKey(draw.transition,draw.virtualColor,draw.far,phase,withRelief,sampleFormat,withResidual);
            if(!grainRouteReady(draw.transition,draw.virtualColor,draw.far,withRelief,sampleFormat,withResidual)||
               draw.pipeline!=grainPipelines_[mainKey]||!grainReady_[phaseKey])return false;
            replay=grainPipelines_[phaseKey];
        }else {
            if(!replayReady_[key]||draw.pipeline!=(draw.virtualColor?virtualPipelines_[i]:pbrPipelines_[i]))
                return false;
            replay=replayPipelines_[key];
        }
        Slot* slot=nullptr;
        for(auto& x:slots_)if(x.view==view){slot=&x;break;}
        if(!slot)return false;
        TransitionSlot* seam=nullptr;
        if(draw.transition) {
            if(!mask||mask->transition.empty()||draw.firstIndex||
               draw.indexCount!=mask->transition.indices.size())return false;
            for(auto& x:transitionSlots_)if(x.mask==mask){seam=&x;break;}
            if(!seam||draw.vertex!=seam->vertex||draw.index!=seam->index)return false;
        }else {
            const int32_t level=draw.uniforms.level[3];
            if(level<0||uint32_t(level)>=view->window.plan.count)return false;
            const size_t topology=size_t(view->window.plan.levels[size_t(level)].topology);
            if(topology>=counts_.size()||draw.vertex!=vertex_||draw.index!=index_[topology]||
               draw.firstIndex>counts_[topology]||draw.indexCount>counts_[topology]-draw.firstIndex)
                return false;
        }
        const auto textures=pinTerrainControlPbr(d,material);
        if(!textures||(draw.virtualColor&&!pinTerrainControlVirtual(d,material->virtualTexture)))return false;
        const auto fence=d.gpuSubmissionFence();
        slot->fence=std::max(slot->fence,fence);lastFence_=std::max(lastFence_,fence);
        if(seam)seam->fence=std::max(seam->fence,fence);
        if(!d.setPipelineChecked(replay))return false;
        if(!bindSunFrame())return false;
        bindTerrainControlPbr(d,*material,*textures,draw.virtualColor);
        if(draw.appearance)bindTerrainControlMacroAppearance(d,*material);
        if(draw.grains){
            d.setUniforms(6,&grain->uniforms,sizeof grain->uniforms);
            if(grain->relief)d.setTexture(kTerrainMacroReliefTextureSlot,grain->relief->texture);
        }
        if(draw.virtualColor)bindTerrainControlVirtual(d,*material->virtualTexture);
        d.setTexture(1,slot->texture);
        d.setUniforms(0,&draw.uniforms,sizeof draw.uniforms);
        d.setUniforms(7,&tile,sizeof tile);
        ++stats_.macroReplayBinds;if(draw.grains)++stats_.macroGrainReplayBinds;return d.gpuHealthy();
    }

    // Between frames. A nonblocking release is possible once all recorded
    // use is completed. Explicit allowIdle is for host shutdown only.
    // A surviving capture lease always blocks destruction, even after idle.
    bool shutdown(gfx::Device& d,bool allowIdle=false) {
        if(!device_)return true;
        if(device_!=&d||d.gpuSubmissionFence())return false;
        for(const auto& slot:slots_)if(slot.view&&slot.view.use_count()>1)return false;
        for(const auto& slot:transitionSlots_)if(slot.mask&&slot.mask.use_count()>1)return false;
        if(lastFence_>d.gpuCompletedFence()&&(!allowIdle||!d.waitForResourceIdle()))return false;
        for(auto& slot:slots_) {
            if(slot.texture.valid())d.destroyTexture(slot.texture);
            if(slot.bytes)budget_->retire(slot.bytes,0);
            slot={};
        }
        for(auto& slot:transitionSlots_)releaseTransitionSlot(d,slot);
        for(auto& p:replayPipelines_)if(p.valid())d.destroyPipeline(p);
        for(auto& sh:replayShaders_)if(sh.valid())d.destroyShader(sh);
        replayPipelines_={};replayShaders_={};replayAttempted_={};replayReady_={};replaySources_={};
        for(auto& p:grainPipelines_)if(p.valid())d.destroyPipeline(p);
        for(auto& sh:grainShaders_)if(sh.valid())d.destroyShader(sh);
        grainPipelines_={};grainShaders_={};grainAttempted_={};grainReady_={};grainSources_={};
        for(auto& p:localLightPipelines_)if(p.valid())d.destroyPipeline(p);
        for(auto& sh:localLightShaders_)if(sh.valid())d.destroyShader(sh);
        localLightPipelines_={};localLightShaders_={};localLightAttempted_={};localLightReady_={};localLightSources_={};
        for(auto& p:macroReceiverPipelines_)if(p.valid())d.destroyPipeline(p);
        for(auto& sh:macroReceiverShaders_)if(sh.valid())d.destroyShader(sh);
        macroReceiverPipelines_={};macroReceiverShaders_={};macroReceiverAttempted_={};macroReceiverReady_={};macroReceiverSources_={};
        for(auto& p:receiverPipelines_)if(p.valid())d.destroyPipeline(p);
        for(auto& sh:receiverShaders_)if(sh.valid())d.destroyShader(sh);
        receiverPipelines_={};receiverShaders_={};receiverAttempted_={};receiverReady_={};receiverSources_={};
        for(auto& p:pbrPipelines_)if(p.valid())d.destroyPipeline(p);
        for(auto& shader:pbrShaders_)if(shader.valid())d.destroyShader(shader);
        pbrPipelines_={};pbrShaders_={};pbrAttempted_={};pbrReady_={};pbrSources_={};
        for(auto& p:virtualPipelines_)if(p.valid())d.destroyPipeline(p);
        for(auto& p:feedbackPipelines_)if(p.valid())d.destroyPipeline(p);
        for(auto& sh:virtualShaders_)if(sh.valid())d.destroyShader(sh);
        for(auto& sh:feedbackShaders_)if(sh.valid())d.destroyShader(sh);
        virtualPipelines_={};feedbackPipelines_={};virtualShaders_={};feedbackShaders_={};
        virtualAttempted_={};feedbackAttempted_={};virtualSources_={};feedbackSources_={};
        virtualReady_={};feedbackReady_={};
        if(transitionColourPipeline_.valid())d.destroyPipeline(transitionColourPipeline_);
        if(transitionDepthPipeline_.valid())d.destroyPipeline(transitionDepthPipeline_);
        if(transitionColourShader_.valid())d.destroyShader(transitionColourShader_);
        if(transitionDepthShader_.valid())d.destroyShader(transitionDepthShader_);
        transitionColourPipeline_={};transitionDepthPipeline_={};
        transitionColourShader_={};transitionDepthShader_={};
        transitionAttempted_=false;transitionDepthSource_.clear();
        if(colourPipeline_.valid())d.destroyPipeline(colourPipeline_);
        if(depthPipeline_.valid())d.destroyPipeline(depthPipeline_);
        if(colourShader_.valid())d.destroyShader(colourShader_);
        if(depthShader_.valid())d.destroyShader(depthShader_);
        if(vertex_.valid())d.destroyBuffer(vertex_);
        for(auto& handle:index_)if(handle.valid())d.destroyBuffer(handle);
        if(meshCharge_)budget_->retire(meshCharge_,0);
        budget_.reset();meshCharge_=0;lastFence_=0;
        colourPipeline_={};depthPipeline_={};colourShader_={};depthShader_={};
        vertex_={};index_={};counts_={};source_=nullptr;sourceIdentity_=nullptr;device_=nullptr;ready_=false;
        stats_={};depthSource_.clear();blockTemplates_.reset();
        return true;
    }
private:
    static bool validTransitionMesh(const GeometryClipmapTransitionMesh& mesh) {
        if(mesh.indices.empty()||mesh.indices.size()%3||mesh.indices.size()/3>262144||
           mesh.vertices.empty()||mesh.vertices.size()>mesh.indices.size())return false;
        const auto part=[](float v,float limit){
            return std::isfinite(v)&&std::abs(v)<=limit&&std::trunc(v)==v;
        };
        for(const auto& v:mesh.vertices) {
            if(!part(v.xHigh,15259.f)||!part(v.zHigh,15259.f)||
               !part(v.xLow,65535.f)||!part(v.zLow,65535.f)||
               !std::isfinite(v.heightMetres)||std::abs(v.heightMetres)>10000.f||
               !std::isfinite(v.padding))return false;
            const int64_t x=int64_t(v.xHigh)*65536+int64_t(v.xLow);
            const int64_t z=int64_t(v.zHigh)*65536+int64_t(v.zLow);
            if(x< -kGeometryClipmapLimitCm||x>kGeometryClipmapLimitCm||
               z< -kGeometryClipmapLimitCm||z>kGeometryClipmapLimitCm)return false;
        }
        return std::all_of(mesh.indices.begin(),mesh.indices.end(),[&](uint32_t i){
            return i<mesh.vertices.size();
        });
    }
    void releaseTransitionSlot(gfx::Device& d,TransitionSlot& slot) {
        if(slot.vertex.valid())d.destroyBuffer(slot.vertex);
        if(slot.index.valid())d.destroyBuffer(slot.index);
        if(slot.bytes){budget_->retire(slot.bytes,0);stats_.transitionBytes-=slot.bytes;}
        slot={};
    }
    bool ensureTransitionPipelines(gfx::Device& d) {
        if(transitionAttempted_)return transitionColourPipeline_.valid()&&transitionDepthPipeline_.valid();
        transitionAttempted_=true;
        lastFence_=std::max(lastFence_,d.gpuSubmissionFence());
        gfx::ShaderDesc sd{};
        sd.glslVertex=shaders::kGeometryClipmapTransitionVS;
        sd.glslFragment=shaders::kGeometryClipmapFS;
        sd.msl=shaders::kGeometryClipmapTransitionMSL;
        sd.textureSlots=0;sd.uniformSlots=1;sd.label="GeometryClipmap transition surface";
        sd.linearTarget=colourFormat_==gfx::PixelFormat::RGBA16F;
        transitionColourShader_=d.createShader(sd);
        if(!transitionColourShader_.valid())return false;
#if defined(__EMSCRIPTEN__)
        transitionDepthSource_.clear();
#else
        transitionDepthSource_=std::string("#define AIVERSE_CLIPMAP_DEPTH_ONLY 1\n")+
            shaders::kGeometryClipmapTransitionMSL;
#endif
        sd.glslFragment=shaders::kGeometryClipmapDepthFS;
        sd.msl=transitionDepthSource_.c_str();sd.label="GeometryClipmap transition depth";
        sd.linearTarget=false;
        transitionDepthShader_=d.createShader(sd);
        if(!transitionDepthShader_.valid())return false;
        gfx::PipelineDesc pd{};
        pd.shader=transitionColourShader_;pd.attrCount=2;
        pd.attrs[0]={0,gfx::VertexFormat::Float4,0};
        pd.attrs[1]={1,gfx::VertexFormat::Float2,16};
        pd.stride=sizeof(GeometryClipmapTransitionVertex);
        pd.indexType=gfx::IndexType::UInt32;pd.cull=gfx::CullMode::None;
        pd.colorFormat=colourFormat_;pd.label="GeometryClipmap transition surface";
        transitionColourPipeline_=d.createPipeline(pd);
        if(!transitionColourPipeline_.valid())return false;
        pd.shader=transitionDepthShader_;pd.colorWrite=false;pd.depthOnly=true;
        pd.colorFormat=gfx::PixelFormat::RGBA8;pd.label="GeometryClipmap transition depth";
        transitionDepthPipeline_=d.createPipeline(pd);
        return transitionDepthPipeline_.valid();
    }
    bool ensurePbrPipeline(gfx::Device& d,bool transition,bool far,bool macroAppearance) {
        const size_t i=(far?2:0)+(transition?1:0)+(macroAppearance?4:0);
        if(pbrAttempted_[i])return pbrPipelines_[i].valid();
        pbrAttempted_[i]=true;
        lastFence_=std::max(lastFence_,d.gpuSubmissionFence());
        auto& source=pbrSources_[i];source=macroAppearance?shaders::geometryClipmapMacroShaderSource(transition,false,far):
                                                far?shaders::geometryClipmapFarControlShaderSource(transition):
                                                shaders::geometryClipmapPbrShaderSource(transition);
        gfx::ShaderDesc sd{};
        sd.glslVertex=source.vertex.c_str();sd.glslFragment=source.fragment.c_str();
        sd.msl=source.metal.c_str();sd.textureSlots=far?8:7;sd.uniformSlots=macroAppearance?6:far?5:3;
        sd.label=transition?"GeometryClipmap PBR seam":"GeometryClipmap PBR surface";
        sd.linearTarget=colourFormat_==gfx::PixelFormat::RGBA16F;
        pbrShaders_[i]=d.createShader(sd);if(!pbrShaders_[i].valid())return false;
        gfx::PipelineDesc pd{};pd.shader=pbrShaders_[i];pd.indexType=gfx::IndexType::UInt32;
        pd.cull=gfx::CullMode::None;pd.colorFormat=colourFormat_;pd.label=sd.label;
        if(transition) {
            pd.attrCount=2;pd.attrs[0]={0,gfx::VertexFormat::Float4,0};
            pd.attrs[1]={1,gfx::VertexFormat::Float2,16};pd.stride=sizeof(GeometryClipmapTransitionVertex);
        }else {
            pd.attrCount=1;pd.attrs[0]={0,gfx::VertexFormat::Float2,0};
            pd.stride=sizeof(std::array<float,2>);
        }
        pbrPipelines_[i]=d.createPipeline(pd);return pbrPipelines_[i].valid();
    }
    bool prepareVirtualVariants(gfx::Device& d,bool transition,bool feedback,bool far,bool macroAppearance=false) {
        if(feedback&&macroAppearance)return false;
        if(d.maxFragmentTextureSlots()<(feedback?7:kTerrainControlVirtualTextureSlots)+(far?1:0)||
           d.maxUniformBytes()<sizeof(TerrainControlVirtualUniforms))return false;
        auto& pipelines=feedback?feedbackPipelines_:virtualPipelines_;
        auto& ready=feedback?feedbackReady_:virtualReady_;
        const auto format=feedback?gfx::PixelFormat::RGBA8:colourFormat_;
        const size_t i=(far?2:0)+(macroAppearance?4:0);
        ready[i]=ensureVirtualPipeline(d,false,feedback,far,macroAppearance)&&
            d.warmPipelineColorStatus(pipelines[i],format)==gfx::Device::PipelineColorWarmStatus::Ready;
        if(!ready[i])return false;
        if(!transition)return true;
        ready[i+1]=ensureVirtualPipeline(d,true,feedback,far,macroAppearance)&&
            d.warmPipelineColorStatus(pipelines[i+1],format)==gfx::Device::PipelineColorWarmStatus::Ready;
        return ready[i+1];
    }
    bool ensureVirtualPipeline(gfx::Device& d,bool transition,bool feedback,bool far,bool macroAppearance) {
        const size_t i=(far?2:0)+(transition?1:0)+(macroAppearance?4:0);
        auto& attempted=feedback?feedbackAttempted_:virtualAttempted_;
        auto& pipelines=feedback?feedbackPipelines_:virtualPipelines_;
        auto& shaders=feedback?feedbackShaders_:virtualShaders_;
        auto& sources=feedback?feedbackSources_:virtualSources_;
        if(attempted[i])return pipelines[i].valid();
        attempted[i]=true;lastFence_=std::max(lastFence_,d.gpuSubmissionFence());
        auto& source=sources[i];source=macroAppearance?shaders::geometryClipmapMacroShaderSource(transition,true,far):
                                            far?shaders::geometryClipmapFarControlShaderSource(transition,!feedback,feedback):
                                            shaders::geometryClipmapVirtualShaderSource(transition,feedback);
        gfx::ShaderDesc sd{};
        sd.glslVertex=source.vertex.c_str();sd.glslFragment=source.fragment.c_str();sd.msl=source.metal.c_str();
        sd.textureSlots=(feedback?7:kTerrainControlVirtualTextureSlots)+(far?1:0);sd.uniformSlots=macroAppearance?6:far?5:4;
        sd.label=feedback?"GeometryClipmap VT feedback":"GeometryClipmap VT PBR";
        sd.linearTarget=!feedback&&colourFormat_==gfx::PixelFormat::RGBA16F;
        shaders[i]=d.createShader(sd);if(!shaders[i].valid())return false;
        gfx::PipelineDesc pd=feedback?gfx::virtualTextureFeedbackPipelineDesc(shaders[i],true):gfx::PipelineDesc{};
        pd.shader=shaders[i];pd.indexType=gfx::IndexType::UInt32;pd.cull=gfx::CullMode::None;
        pd.colorFormat=feedback?gfx::PixelFormat::RGBA8:colourFormat_;pd.label=sd.label;
        if(transition) {
            pd.attrCount=2;pd.attrs[0]={0,gfx::VertexFormat::Float4,0};
            pd.attrs[1]={1,gfx::VertexFormat::Float2,16};pd.stride=sizeof(GeometryClipmapTransitionVertex);
        }else {
            pd.attrCount=1;pd.attrs[0]={0,gfx::VertexFormat::Float2,0};
            pd.stride=sizeof(std::array<float,2>);
        }
        pipelines[i]=d.createPipeline(pd);return pipelines[i].valid();
    }
    bool prepareLocalLightPipeline(gfx::Device& d,bool transition,bool vt,bool far,bool appearance) {
        const auto i=geometryClipmapLocalLightKey(transition,vt,far,appearance);
        const int slots=geometryClipmapLocalLightTextureSlot(vt,far)+1;
        if(d.maxFragmentTextureSlots()<slots||d.maxUniformBytes()<sizeof(LightUniforms))return false;
        if(!localLightAttempted_[i]){
            localLightAttempted_[i]=true;lastFence_=std::max(lastFence_,d.gpuSubmissionFence());
            auto& src=localLightSources_[i];
            try{src=shaders::geometryClipmapLocalLightShaderSource(transition,vt,far,appearance);}
            catch(const std::logic_error&){return false;}
            gfx::ShaderDesc sd{};
            sd.glslVertex=src.vertex.c_str();sd.glslFragment=src.fragment.c_str();sd.msl=src.metal.c_str();
            sd.textureSlots=slots;sd.uniformSlots=7;
            sd.label="GeometryClipmap local lights";sd.linearTarget=colourFormat_==gfx::PixelFormat::RGBA16F;
            localLightShaders_[i]=d.createShader(sd);if(!localLightShaders_[i].valid())return false;
            gfx::PipelineDesc pd{};pd.shader=localLightShaders_[i];pd.indexType=gfx::IndexType::UInt32;
            pd.cull=gfx::CullMode::None;pd.colorFormat=colourFormat_;pd.label=sd.label;
            if(transition){
                pd.attrCount=2;pd.attrs[0]={0,gfx::VertexFormat::Float4,0};
                pd.attrs[1]={1,gfx::VertexFormat::Float2,16};pd.stride=sizeof(GeometryClipmapTransitionVertex);
            }else{
                pd.attrCount=1;pd.attrs[0]={0,gfx::VertexFormat::Float2,0};
                pd.stride=sizeof(std::array<float,2>);
            }
            localLightPipelines_[i]=d.createPipeline(pd);
        }
        localLightReady_[i]=localLightPipelines_[i].valid()&&
            d.warmPipelineColorStatus(localLightPipelines_[i],colourFormat_)==gfx::Device::PipelineColorWarmStatus::Ready;
        return localLightReady_[i];
    }
    bool prepareReceiverPipeline(gfx::Device& d,bool surface,bool transition,bool vt,bool far,bool appearance) {
        const auto i=geometryClipmapReceiverIndex(surface,transition,vt,far,appearance);
        const int slots=(vt?kTerrainControlVirtualTextureSlots:7)+(far?1:0);
        const auto format=gfx::PixelFormat::RGBA16F;
        if(d.maxFragmentTextureSlots()<slots||!d.supports(format))return false;
        if(!receiverAttempted_[i]) {
            receiverAttempted_[i]=true;lastFence_=std::max(lastFence_,d.gpuSubmissionFence());
            auto& src=receiverSources_[i];
            try{src=shaders::geometryClipmapReceiverShaderSource(surface,transition,vt,far,appearance);}
            catch(const std::logic_error&){return false;}
            gfx::ShaderDesc sd{};
            sd.glslVertex=src.vertex.c_str();sd.glslFragment=src.fragment.c_str();sd.msl=src.metal.c_str();
            sd.textureSlots=slots;sd.uniformSlots=appearance?6:far?5:vt?4:3;
            sd.label=surface?"GeometryClipmap surface receiver":"GeometryClipmap material receiver";
            sd.linearTarget=true;
            receiverShaders_[i]=d.createShader(sd);if(!receiverShaders_[i].valid())return false;
            gfx::PipelineDesc pd{};pd.shader=receiverShaders_[i];pd.indexType=gfx::IndexType::UInt32;
            pd.cull=gfx::CullMode::None;pd.colorFormat=format;pd.label=sd.label;
            if(transition){
                pd.attrCount=2;pd.attrs[0]={0,gfx::VertexFormat::Float4,0};
                pd.attrs[1]={1,gfx::VertexFormat::Float2,16};pd.stride=sizeof(GeometryClipmapTransitionVertex);
            }else{
                pd.attrCount=1;pd.attrs[0]={0,gfx::VertexFormat::Float2,0};
                pd.stride=sizeof(std::array<float,2>);
            }
            receiverPipelines_[i]=d.createPipeline(pd);
        }
        receiverReady_[i]=receiverPipelines_[i].valid()&&
            d.warmPipelineColorStatus(receiverPipelines_[i],format)==gfx::Device::PipelineColorWarmStatus::Ready;
        return receiverReady_[i];
    }
    bool prepareMacroReceiverPipeline(gfx::Device& d,bool surface,bool transition,bool relief){
        const auto i=geometryClipmapMacroReceiverIndex(surface,transition,relief);
        const auto format=gfx::PixelFormat::RGBA16F;
        const int slots=relief?kTerrainMacroReliefTextureSlots:7;
        if(d.maxFragmentTextureSlots()<slots||!d.supports(format)||
           d.maxUniformBytes()<sizeof(TerrainControlMacroGrainGpuUniforms))return false;
        if(!macroReceiverAttempted_[i]){
            macroReceiverAttempted_[i]=true;lastFence_=std::max(lastFence_,d.gpuSubmissionFence());
            auto& src=macroReceiverSources_[i];
            try{src=shaders::geometryClipmapMacroReceiverShaderSource(surface,transition,relief);}
            catch(const std::logic_error&){return false;}
            gfx::ShaderDesc sd{};
            sd.glslVertex=src.vertex.c_str();sd.glslFragment=src.fragment.c_str();sd.msl=src.metal.c_str();
            sd.textureSlots=slots;sd.uniformSlots=7;sd.linearTarget=true;
            sd.label=surface?"GeometryClipmap MACRO surface receiver":"GeometryClipmap MACRO material receiver";
            macroReceiverShaders_[i]=d.createShader(sd);if(!macroReceiverShaders_[i].valid())return false;
            gfx::PipelineDesc pd{};pd.shader=macroReceiverShaders_[i];pd.indexType=gfx::IndexType::UInt32;
            pd.cull=gfx::CullMode::None;pd.colorFormat=format;pd.label=sd.label;
            if(transition){
                pd.attrCount=2;pd.attrs[0]={0,gfx::VertexFormat::Float4,0};
                pd.attrs[1]={1,gfx::VertexFormat::Float2,16};pd.stride=sizeof(GeometryClipmapTransitionVertex);
            }else{
                pd.attrCount=1;pd.attrs[0]={0,gfx::VertexFormat::Float2,0};
                pd.stride=sizeof(std::array<float,2>);
            }
            macroReceiverPipelines_[i]=d.createPipeline(pd);
        }
        macroReceiverReady_[i]=macroReceiverPipelines_[i].valid()&&
            d.warmPipelineColorStatus(macroReceiverPipelines_[i],format)==gfx::Device::PipelineColorWarmStatus::Ready;
        return macroReceiverReady_[i];
    }
    static bool validMacroSampleFormat(gfx::PixelFormat f) {
        return f==gfx::PixelFormat::RGBA16F||f==gfx::PixelFormat::RGBA32F;
    }
    bool prepareMacroReplayPipeline(gfx::Device& d,bool transition,bool vt,bool far,
                                   bool appearance,bool native,gfx::PixelFormat sampleFormat) {
        const size_t i=(far?2:0)+(appearance?4:0)+(transition?1:0)+(vt?8:0)+(native?16:0)+
            (!native&&sampleFormat==gfx::PixelFormat::RGBA32F?32:0);
        const auto format=native?gfx::PixelFormat::RGBA32F:sampleFormat;
        const int slots=(vt?kTerrainControlVirtualTextureSlots:7)+(far?1:0);
        if(d.maxFragmentTextureSlots()<slots||!d.supports(format))return false;
        if(!replayAttempted_[i]) {
            replayAttempted_[i]=true;lastFence_=std::max(lastFence_,d.gpuSubmissionFence());
            auto& src=replaySources_[i];
            src=shaders::geometryClipmapMacroReplayShaderSource(transition,vt,far,appearance,native);
            gfx::ShaderDesc sd{};
            sd.glslVertex=src.vertex.c_str();sd.glslFragment=src.fragment.c_str();sd.msl=src.metal.c_str();
            sd.textureSlots=slots;sd.uniformSlots=8;sd.linearTarget=true;sd.label="Clipmap MACRO occluder replay";
            replayShaders_[i]=d.createShader(sd);if(!replayShaders_[i].valid())return false;
            gfx::PipelineDesc pd{};pd.shader=replayShaders_[i];pd.indexType=gfx::IndexType::UInt32;
            pd.cull=gfx::CullMode::None;pd.colorFormat=format;pd.label=sd.label;
            pd.colorAttachmentCount=native?1:2;pd.additionalColorFormats[0]=gfx::PixelFormat::RGBA32F;
            if(transition){
                pd.attrCount=2;pd.attrs[0]={0,gfx::VertexFormat::Float4,0};
                pd.attrs[1]={1,gfx::VertexFormat::Float2,16};pd.stride=sizeof(GeometryClipmapTransitionVertex);
            }else{
                pd.attrCount=1;pd.attrs[0]={0,gfx::VertexFormat::Float2,0};
                pd.stride=sizeof(std::array<float,2>);
            }
            replayPipelines_[i]=d.createPipeline(pd);
        }
        replayReady_[i]=replayPipelines_[i].valid()&&
            d.warmPipelineColorStatus(replayPipelines_[i],format)==gfx::Device::PipelineColorWarmStatus::Ready;
        return replayReady_[i];
    }
    // Reference slice is the extra layer of this exact view's existing
    // atlas. Ordinary shaders ignore mask.w; displacement disables morph.
    static void setResidualReferenceUniforms(const GeometryClipmapGpuView& view,uint32_t level,
            GeometryClipmapDrawUniforms& u) {
        if(!view.residualReference||!view.displacement||level!=0)return;
        const auto& l=view.window.plan.levels[0];
        const auto span=view.displacement->terrainTileSpanCm;
        u.mask={int32_t(span),int32_t(geometryClipmapPositiveMod(l.originXcm,uint32_t(span))),
            int32_t(geometryClipmapPositiveMod(l.originZcm,uint32_t(span))),int32_t(view.window.plan.count)};
    }
    static size_t grainKey(bool transition,bool vt,bool far,macro::TileModelPass phase,bool withRelief,
                           gfx::PixelFormat sampleFormat=gfx::PixelFormat::RGBA16F,bool residual=false) {
        const bool fp32Sample=(phase==macro::TileModelPass::Base||phase==macro::TileModelPass::Candidate)&&
            sampleFormat==gfx::PixelFormat::RGBA32F;
        return (transition?1u:0u)+(far?2u:0u)+(vt?4u:0u)+8u*size_t(phase)+(withRelief?32u:0u)+
            (fp32Sample?64u:0u)+(residual?128u:0u);
    }
    bool grainRouteReady(bool seam,bool vt,bool far,bool withRelief,gfx::PixelFormat sampleFormat,bool residual=false)const {
        using Phase=macro::TileModelPass;
        for(Phase phase:{Phase::None,Phase::NativeCentre,Phase::Base,Phase::Candidate})
            if(!grainReady_[grainKey(seam,vt,far,phase,withRelief,sampleFormat,residual)])return false;
        return true;
    }
    bool grainMatches(const gfx::Device& d,const GeometryClipmapGpuLease& view,
            const TerrainControlPbrLease& material,const std::array<float,16>& vp,
            const GeometryClipmapMacroGrainLease& grain)const {
        return grain&&grain->owner==this&&grain->geometry==view&&grain->material==material&&
            grain->fence&&grain->fence==d.gpuSubmissionFence()&&grain->projection==vp&&
            view&&material&&material->macroAppearance&&material->assets&&
            (view->displacement?(view->residualReference&&grain->residual==view->displacement->residual&&
                terrainDisplacementResidualMatches(grain->residual,view->displacement->assets,material)&&
                view->displacement->material.lock()==material&&grain->relief==grain->residual->relief()):
                !grain->residual)&&
            (!grain->relief||(grain->relief==material->assets->macroRelief&&
                             d.maxFragmentTextureSlots()>=kTerrainMacroReliefTextureSlots))&&
            d.maxUniformBytes()>=sizeof(TerrainControlMacroGrainGpuUniforms);
    }
    bool prepareGrainPipeline(gfx::Device& d,bool transition,bool vt,bool far,
                              macro::TileModelPass phase,bool withRelief,gfx::PixelFormat sampleFormat,bool residual=false) {
        if(residual&&(!withRelief||transition))return false;
        const auto i=grainKey(transition,vt,far,phase,withRelief,sampleFormat,residual);
        const bool main=phase==macro::TileModelPass::None;
        const bool native=phase==macro::TileModelPass::NativeCentre;
        const auto format=main?gfx::PixelFormat::RGBA16F:
            native?gfx::PixelFormat::RGBA32F:sampleFormat;
        const int slots=withRelief?kTerrainMacroReliefTextureSlots:
            (vt?kTerrainControlVirtualTextureSlots:7)+(far?1:0);
        if(d.maxFragmentTextureSlots()<slots||!d.supports(format)||
           (!main&&!d.supports(gfx::PixelFormat::RGBA32F)))return false;
        if(!grainAttempted_[i]){
            grainAttempted_[i]=true;lastFence_=std::max(lastFence_,d.gpuSubmissionFence());
            auto& src=grainSources_[i];
            try {src=shaders::geometryClipmapMacroDetailShaderSource(transition,vt,far,phase,withRelief,residual);}
            catch(const std::logic_error&){return false;}
            gfx::ShaderDesc sd{};
            sd.glslVertex=src.vertex.c_str();sd.glslFragment=src.fragment.c_str();sd.msl=src.metal.c_str();
            sd.textureSlots=slots;sd.uniformSlots=main?7:8;sd.linearTarget=true;
            sd.label=residual?"Clipmap MACRO displaced residual":
                withRelief?"Clipmap MACRO canonical relief":"Clipmap MACRO canonical grain";
            grainShaders_[i]=d.createShader(sd);if(!grainShaders_[i].valid())return false;
            gfx::PipelineDesc pd{};pd.shader=grainShaders_[i];pd.indexType=gfx::IndexType::UInt32;
            pd.cull=gfx::CullMode::None;pd.colorFormat=format;pd.label=sd.label;
            pd.colorAttachmentCount=(main||native)?1:2;
            if(!main&&!native)pd.additionalColorFormats[0]=gfx::PixelFormat::RGBA32F;
            if(transition){
                pd.attrCount=2;pd.attrs[0]={0,gfx::VertexFormat::Float4,0};
                pd.attrs[1]={1,gfx::VertexFormat::Float2,16};pd.stride=sizeof(GeometryClipmapTransitionVertex);
            }else{
                pd.attrCount=1;pd.attrs[0]={0,gfx::VertexFormat::Float2,0};
                pd.stride=sizeof(std::array<float,2>);
            }
            grainPipelines_[i]=d.createPipeline(pd);
        }
        grainReady_[i]=grainPipelines_[i].valid()&&
            d.warmPipelineColorStatus(grainPipelines_[i],format)==gfx::Device::PipelineColorWarmStatus::Ready;
        return grainReady_[i];
    }
    bool usable(const gfx::Device& d)const {
        return ready_&&device_==&d&&d.gpuHealthy()&&d.gpuSubmissionFence()!=0;
    }
    GeometryClipmapGpuLease defer(){++stats_.deferred;return {};}
    GeometryClipmapSettings settings_;
    std::unique_ptr<GeometryClipmapBlockTemplates> blockTemplates_;
    gfx::Device* device_=nullptr;
    GeometryClipmapHeightPages* source_=nullptr;
    const void* sourceIdentity_=nullptr;
    std::shared_ptr<gfx::GpuAllocationBudget> budget_;
    gfx::PixelFormat colourFormat_=gfx::PixelFormat::RGBA8;
    gfx::BufferHandle vertex_{};
    std::array<gfx::BufferHandle,5> index_{};
    std::array<uint32_t,5> counts_{};
    gfx::ShaderHandle colourShader_{},depthShader_{};
    gfx::PipelineHandle colourPipeline_{},depthPipeline_{};
    std::string depthSource_;
    std::vector<Slot> slots_;
    std::vector<TransitionSlot> transitionSlots_;
    gfx::ShaderHandle transitionColourShader_{},transitionDepthShader_{};
    gfx::PipelineHandle transitionColourPipeline_{},transitionDepthPipeline_{};
    std::string transitionDepthSource_;
    bool transitionAttempted_=false;
    std::array<gfx::ShaderHandle,8> pbrShaders_{};
    std::array<gfx::PipelineHandle,8> pbrPipelines_{};
    std::array<bool,8> pbrAttempted_{},pbrReady_{};
    std::array<shaders::GeometryClipmapPbrShaderSource,8> pbrSources_{};
    std::array<gfx::ShaderHandle,8> virtualShaders_{},feedbackShaders_{};
    std::array<gfx::PipelineHandle,8> virtualPipelines_{},feedbackPipelines_{};
    std::array<bool,8> virtualAttempted_{},feedbackAttempted_{},virtualReady_{},feedbackReady_{};
    std::array<shaders::GeometryClipmapPbrShaderSource,8> virtualSources_{},feedbackSources_{};
    std::array<gfx::ShaderHandle,16> localLightShaders_{};
    std::array<gfx::PipelineHandle,16> localLightPipelines_{};
    std::array<bool,16> localLightAttempted_{},localLightReady_{};
    std::array<shaders::GeometryClipmapPbrShaderSource,16> localLightSources_{};
    std::array<gfx::ShaderHandle,32> receiverShaders_{};
    std::array<gfx::PipelineHandle,32> receiverPipelines_{};
    std::array<bool,32> receiverAttempted_{},receiverReady_{};
    std::array<shaders::GeometryClipmapPbrShaderSource,32> receiverSources_{};
    std::array<gfx::ShaderHandle,8> macroReceiverShaders_{};
    std::array<gfx::PipelineHandle,8> macroReceiverPipelines_{};
    std::array<bool,8> macroReceiverAttempted_{},macroReceiverReady_{};
    std::array<shaders::GeometryClipmapPbrShaderSource,8> macroReceiverSources_{};
    std::array<gfx::ShaderHandle,64> replayShaders_{};
    std::array<gfx::PipelineHandle,64> replayPipelines_{};
    std::array<bool,64> replayAttempted_{},replayReady_{};
    std::array<shaders::GeometryClipmapPbrShaderSource,64> replaySources_{};
    std::array<gfx::ShaderHandle,256> grainShaders_{};
    std::array<gfx::PipelineHandle,256> grainPipelines_{};
    std::array<bool,256> grainAttempted_{},grainReady_{};
    std::array<shaders::GeometryClipmapPbrShaderSource,256> grainSources_{};
    size_t meshCharge_=0;
    uint64_t lastFence_=0;
    bool ready_=false;
    GeometryClipmapGpuStats stats_{};
};

} // namespace aiverse::render
