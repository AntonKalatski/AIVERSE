#include "Renderer3D.h"
#include "MacroTileMeshShaders.h"
#include "Shaders.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::render {

bool Renderer3D::canBindMacroTileMesh(const macro::SelectedOpaqueCommand& cmd)const {
    if(cmd.kind!=macro::SelectedOpaqueKind::Mesh||!macro::validSelectedOpaqueCommand(cmd)||
       cmd.sourceSlot>=items_.size()||cmd.macroMode||cmd.instancePalette||
       cmd.pipeline!=litPipe_||cmd.cpu.instanceCount!=1||cmd.cpu.firstInstance||cmd.cpu.baseVertex)return false;
    const auto& it=items_[cmd.sourceSlot];
    return it.mesh&&it.color.w>=.99f&&!(it.flags&kDrawWaterSurface)&&
        !it.waterFlow.available()&&it.waterFlow.validForReplay()&&
        cmd.vertex==it.mesh->vb&&cmd.index==it.mesh->ib&&
        cmd.cpu.firstIndex==it.waterFirstIndex&&
        cmd.cpu.indexCount==(it.waterIndexCount?it.waterIndexCount:it.mesh->indexCount);
}

bool Renderer3D::initMacroTileMeshPipelines(){
    if(macroTileMeshAttempted_)
        return std::all_of(macroTileMeshPipes_.begin(),macroTileMeshPipes_.end(),[](auto p){return p.valid();});
    macroTileMeshAttempted_=true;
    for(unsigned i=0;i<3;++i){
        const auto pass=static_cast<macro::TileModelPass>(i+1);
        std::string vs=shaders::kLitVS,fs=shaders::kLitFS,msl=shaders::kLitMSL;
        if(!macro::injectTileMeshShaders(vs,fs,msl,pass))return false;
        gfx::ShaderDesc sd;
        sd.glslVertex=vs.c_str();sd.glslFragment=fs.c_str();sd.msl=msl.c_str();
        sd.uniformSlots=8;sd.textureSlots=7;sd.linearTarget=true;sd.label="MACRO tile lit mesh";
        const auto shader=dev_->createShader(sd);
        if(!shader.valid())return false;
        macroTileMeshShaders_[i]=shader;
        gfx::PipelineDesc pd;
        pd.shader=shader;pd.attrs[0]={0,gfx::VertexFormat::Float3,0};
        pd.attrs[1]={1,gfx::VertexFormat::Float3,12};
        pd.attrs[2]={2,gfx::VertexFormat::UByte4N,24};pd.attrCount=3;
        pd.stride=sizeof(MeshVertex);pd.indexType=gfx::IndexType::UInt32;
        pd.colorFormat=gfx::PixelFormat::RGBA32F;
        pd.colorAttachmentCount=i==0?1:2;pd.additionalColorFormats[0]=gfx::PixelFormat::RGBA32F;
        pd.label="MACRO tile lit mesh";
        const auto pipe=dev_->createPipeline(pd);
        if(!pipe.valid())return false;
        macroTileMeshPipes_[i]=pipe;
    }
    return true;
}

bool Renderer3D::bindMacroTileMesh(const macro::TileReplayContext& ctx,
                                  const macro::SelectedOpaqueCommand& cmd){
    if(!dev_||!macroTileActiveViewEpoch_||ctx.key.viewEpoch!=macroTileActiveViewEpoch_||
       ctx.key.fence!=dev_->gpuSubmissionFence()||!ctx.key.valid()||
       ctx.key.viewportWidth!=uint32_t(sceneW_)||ctx.key.viewportHeight!=uint32_t(sceneH_)||
       !macroSelectedCommands_.complete()||!hdrFrame_||!dev_->gpuHealthy()||
       drawCallDebug_||studioDebugMode_!=0||!canBindMacroTileMesh(cmd))return false;
    const bool native=ctx.phase==macro::TileReplayPhase::NativeCentre;
    const unsigned i=native?0u:ctx.phase==macro::TileReplayPhase::Base?1u:
        ctx.phase==macro::TileReplayPhase::Candidate?2u:3u;
    if(i>=3||(ctx.key.samplesPerAxis!=2&&ctx.key.samplesPerAxis!=4))return false;
    const uint32_t rate=native?1u:ctx.key.samplesPerAxis;
    macro::ScreenGrid grid;macro::ScreenTile tile;macro::ScreenTileRasterView raster;
    if(!macro::makeTileScreenGrid(ctx.key.viewportWidth,ctx.key.viewportHeight,rate,clipDepthZeroToOne(),grid)||
       !macro::makeScreenTile(grid.width,grid.height,ctx.key.tileId,rate,tile)||
       !macro::makeScreenTileRasterView(grid,tile,raster)||
       ctx.raster.tile.id!=tile.id||ctx.raster.tile.samplesPerAxis!=rate||
       ctx.raster.tile.x!=tile.x||ctx.raster.tile.y!=tile.y||
       ctx.raster.rasterWidth!=raster.rasterWidth||ctx.raster.rasterHeight!=raster.rasterHeight||
       !macroTileMeshPipes_[i].valid()||!dev_->setPipelineChecked(macroTileMeshPipes_[i]))return false;
    macro::TileModelUniforms u;
    u.crop[0]=raster.scaleBias.x;u.crop[1]=raster.scaleBias.y;
    u.crop[2]=raster.scaleBias.z;u.crop[3]=raster.scaleBias.w;
    u.screen[0]=float(tile.x);
    u.screen[1]=float(dev_->info().backend==gfx::Backend::Metal?tile.y:grid.height-tile.y-tile.height);
    u.screen[2]=1.f/float(rate);
    u.owner[0]=float(cmd.owner&65535u);u.owner[1]=float(cmd.owner>>16u);
    dev_->setUniforms(7,&u,sizeof u);
    const auto seed=ssrFrameSeed_;
    uploadFrameUniforms(false);ssrFrameSeed_=seed;
    bindShadowMap(0);lights.bind(2,1,2);bindTraceTextures();
    const bool ok=bindMeshDrawState(items_[cmd.sourceSlot]);
    currentPipe_={};lastItem_=nullptr;
    return ok&&dev_->gpuHealthy();
}

bool Renderer3D::enableMacroLocalTiles(uint64_t sampleBudget,uint32_t maxJobs){
    if(!dev_||!gpuDeviceLease_.validFor(*dev_)||macroOpaqueTilePass_||checkedModelMacroPlan_.valid()||
       !maxJobs||maxJobs>macro::maxTileScratchSlots||
       !dev_->supportsCompute()||!dev_->supportsRenderTargetPasses()||
       !dev_->supportsStorageTexture(gfx::PixelFormat::RGBA16F,gfx::TextureDimension::Texture2D))return false;
    const auto backend=dev_->info().backend;
    if(backend!=gfx::Backend::Metal&&backend!=gfx::Backend::Vulkan)return false;
    macroLocalTilesRequested_=setMacroOpaqueTilePass(sampleBudget,maxJobs,[this](gfx::Device&,const MacroOpaqueTileContext& ctx){
        runMacroLocalTiles(ctx);
    },macro::ScreenTileOrder::CentreFirst,gfx::PixelFormat::RGBA32F);
    return macroLocalTilesRequested_;
}

void Renderer3D::runMacroLocalTiles(const MacroOpaqueTileContext& ctx){
    macroLocalTileStats_.planned=uint32_t(ctx.plan.tiles.size());
    macroLocalTileStats_.retainedTiles=ctx.plan.retainedTiles;
    macroLocalTileStats_.deferredPromotions=ctx.plan.deferredPromotions;
    uint64_t drawCost=0;
    if(!dev_||ctx.viewEpoch!=macroTileActiveViewEpoch_||
       dynamicGiAtlas_.valid()||modelEnvironment_.valid()||rtReflectionsFrame_||
       !macro::selectedOpaqueReplayCost(*dev_,ctx.selectedCommands,drawCost)||
       !std::all_of(ctx.selectedCommands.begin(),ctx.selectedCommands.end(),
                    [this](const auto& c){
                        if(c.kind==macro::SelectedOpaqueKind::CustomOpaque)return canBindMacroTileCustom(c);
                        return c.kind==macro::SelectedOpaqueKind::Mesh?
                            canBindMacroTileMesh(c):canBindMacroTileModel(c);
                    })){
        macroLocalTileStats_.unsupportedScene=true;return;
    }
    if(std::any_of(ctx.selectedCommands.begin(),ctx.selectedCommands.end(),
          [](const auto& c){return c.kind==macro::SelectedOpaqueKind::Mesh;})&&
       !initMacroTileMeshPipelines()){
        macroLocalTileStats_.unsupportedScene=true;return;
    }
    // Each graph-pinned inventory member consumes its own ray work in
    // native-centre and candidate. GPU sources contribute their certified
    // aggregate/fixed index bound, never guessed geometry. The base phase
    // is ordinary. Compute once, before allocating scratch for any tile.
    uint64_t graphIndices=0;uint32_t graphMembers=0;
    for(const auto& command:ctx.selectedCommands)if(command.surfaceRay){
        const uint32_t count=command.surfaceRayIndexBound?command.surfaceRayIndexBound:command.cpu.indexCount;
        if(!count||count%3u||graphIndices>UINT64_MAX-count||graphMembers==UINT32_MAX){
            macroLocalTileStats_.unsupportedScene=true;return;
        }
        graphIndices+=count;++graphMembers;
    }
    uint64_t sites=0,nativePixels=0;
    for(const auto& t:ctx.plan.tiles){sites+=2*t.sampleCount()+t.pixelCount();nativePixels+=t.pixelCount();}
    macro::TileReplayBudget raster{sites,3u*macroLocalTileStats_.planned};
    macro::GpuScreenBudget compute{sites+nativePixels,4u*macroLocalTileStats_.planned};
    macro::SelectedOpaqueReplayBudget draws{macro::maxSelectedOpaqueReplayDraws,true};
    bool scratchInitialized=false;
    for(const auto& tile:ctx.plan.tiles){
        if(drawCost>draws.remainingDraws/3u||!dev_->gpuHealthy())break;
        if(!macroSurfaceRayBudget_.admitReplay(tile.pixelCount(),tile.sampleCount(),graphIndices,graphMembers)){
            ++macroLocalTileStats_.surfaceRayBudgetSkipped;continue;
        }
        if(!scratchInitialized){
            if(!macroTileScratch_.init(*dev_,gpuDeviceLease_)){
                macroLocalTileStats_.scratchUnavailable=macroLocalTileStats_.planned-macroLocalTileStats_.surfaceRayBudgetSkipped;
                return;
            }
            scratchInitialized=true;
        }
        macro::ScreenGrid grid;
        if(!macro::makeTileScreenGrid(ctx.plan.width,ctx.plan.height,tile.samplesPerAxis,
                                     ctx.clipDepthZeroToOne,grid)){++macroLocalTileStats_.failed;break;}
        const auto* scratch=macroTileScratch_.acquire(*dev_,grid,tile,&macroLocalTileStats_.scratch);
        if(!scratch){++macroLocalTileStats_.scratchUnavailable;continue;}
        const macro::TileCaptureKey key{ctx.fence,ctx.viewEpoch,grid.width,grid.height,tile.id,tile.samplesPerAxis};
        const bool ok=macro::replaySelectedMacroTile(*dev_,macroTileScratch_.evaluator(),grid,tile,key,
            ctx.sceneColor,ctx.sceneDepth,*scratch,ctx.sceneClear,raster,compute,draws,ctx.selectedCommands,
            [this](gfx::Device&,const macro::TileReplayContext& pass,const macro::SelectedOpaqueCommand& command){
                return command.kind==macro::SelectedOpaqueKind::Mesh?
                    bindMacroTileMesh(pass,command):bindMacroTileModel(pass,command);
            },macro::defaultTileFeatherPixels);
        if(!ok){++macroLocalTileStats_.failed;break;}
        ++macroLocalTileStats_.encoded;
        macroLocalTileStats_.encodedSamples+=tile.sampleCount();
        macroLocalTileStats_.encodedPixels+=tile.pixelCount();
        if(ctx.schedulingHistory)ctx.schedulingHistory->encoded(tile);
    }
    macroLocalTileStats_.drawAttempts=macro::maxSelectedOpaqueReplayDraws-draws.remainingDraws;
}

#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
void Renderer3D::captureMarkupOpaque(const gfx::PassDesc& mainPass,int w,int h) {
    const auto request=std::exchange(markupOpaqueRequest_,{});
    if(!dev_||!targetRetirement_||!request.epoch||!request.world||
       request.width!=w||request.height!=h||w<=0||h<=0||
       std::size_t(w)*h>markup::OpaqueMetadataReadback::MaxCapturePixels||
       !macroSelectedCommands_.complete())return;
    const auto serial=dev_->frameSerial();
    if(!serial||!dev_->gpuSubmissionFence())return;
    const auto commands=macroSelectedCommands_.commands();
    uint64_t cost=0;
    if(!macro::selectedOpaqueReplayCost(*dev_,commands,cost)||cost>8192)return;
    std::vector<markup::PixelOwner> owners;
    std::vector<std::uint32_t> draws;
    std::map<std::uint64_t,std::uint32_t> tokens;
    const auto identity=[&](const auto& item)->std::optional<std::uint64_t>{
        if(request.domain==markup::PixelOwnerDomain::AuthoredScene) {
            if(item.markupAuthoredToken&&*item.markupAuthoredToken)return std::uint64_t(*item.markupAuthoredToken);
            return {};
        }
        return item.markupEntity;
    };
    bool meshes=false;
    for(const auto& command:commands) {
        if(command.kind==macro::SelectedOpaqueKind::Mesh) {
            if(!canBindMacroTileMesh(command))return;
            meshes=true;continue;
        }
        // Every opaque occluder must have a certified binder. Do not
        // publish hidden model owners when a custom/deformed draw is absent.
        if(command.macroMode>=2||command.surfaceRay||!canBindMacroTileModel(command))return;
        const auto& item=modelItems_[command.sourceSlot];
        const auto id=identity(item);
        if(!id)continue;
        if(std::uint32_t(*id)==UINT32_MAX)return;
        if(auto t=tokens.find(*id);t!=tokens.end()){++draws[t->second-1];continue;}
        if(owners.size()>=markup::PixelOwnership::MaxOwners)return;
        owners.push_back({request.world,*id});draws.push_back(1);
        tokens.emplace(*id,std::uint32_t(owners.size()));
    }
    if(owners.empty())return;
    gfx::TextureInfo depth{};
    if(!dev_->textureInfo(mainPass.depthTarget,depth)||depth.width!=w||depth.height!=h||
       depth.format!=gfx::PixelFormat::Depth||depth.sampleCount!=1||!depth.depthReplay)return;

    // Pause the already encoded opaque pass only, then resume its actual
    // colour/depth targets without clearing. The optional pass has its own
    // depth and metadata; it never composites into gameplay.
    dev_->endPass();
    struct Resume {
        Renderer3D& r;gfx::PassDesc pass;int w,h;
        ~Resume(){
            r.currentPipe_={};r.lastItem_=nullptr;
            pass.clearColorEnabled=false;pass.clearDepthEnabled=false;
            r.dev_->beginPass(pass);r.dev_->setViewport({0,0,w,h});
        }
    } resume{*this,mainPass,w,h};
    if(meshes&&!initMacroTileMeshPipelines())return;
    gfx::TextureDesc desc;
    desc.width=w;desc.height=h;desc.format=gfx::PixelFormat::RGBA32F;
    desc.filter=gfx::Filter::Nearest;desc.renderTarget=true;desc.label="MARKUP opaque metadata";
    auto meta=dev_->createTexture(desc);
    desc.format=gfx::PixelFormat::Depth;desc.label="MARKUP opaque replay depth";
    auto replayDepth=dev_->createTexture(desc);
    struct Retire {
        Renderer3D& r;gfx::TextureHandle meta,depth;
        ~Retire(){r.retireRenderTargets(meta,depth);}
    } retire{*this,meta,replayDepth};
    if(!meta.valid()||!replayDepth.valid())return;
    gfx::RenderTargetPassDesc pass;
    pass.colorCount=1;pass.colors[0].texture=meta;
    pass.colors[0].clearColor[0]=1.f;pass.colors[0].clearColor[1]=65535.f;
    pass.colors[0].clearColor[2]=65535.f;pass.colors[0].clearColor[3]=1.f;
    pass.depth.texture=replayDepth;pass.clearDepth=1.f;
    if(!dev_->beginRenderTargets(pass))return;
    bool encoded=false;
    {
        struct End {gfx::Device& d;~End(){d.endPass();}} end{*dev_};
        dev_->setViewport({0,0,w,h});
        macro::SelectedOpaqueReplayBudget budget{8192,true};
        encoded=macro::replaySelectedOpaqueCommands(*dev_,commands,budget,
            [&](gfx::Device&,const macro::SelectedOpaqueCommand& command) {
                if(command.kind==macro::SelectedOpaqueKind::Mesh) {
                    if(!macroTileMeshPipes_[0].valid()||!dev_->setPipelineChecked(macroTileMeshPipes_[0]))return false;
                    macro::TileModelUniforms u;
                    u.crop[0]=u.crop[1]=1.f;u.screen[2]=1.f;
                    u.owner[0]=u.owner[1]=65535.f; // no certified ECS owner
                    dev_->setUniforms(7,&u,sizeof u);
                    const auto seed=ssrFrameSeed_;uploadFrameUniforms(false);ssrFrameSeed_=seed;
                    bindShadowMap(0);lights.bind(2,1,2);bindTraceTextures();
                    const bool ok=bindMeshDrawState(items_[command.sourceSlot]);
                    currentPipe_={};lastItem_=nullptr;return ok&&dev_->gpuHealthy();
                }
                const auto& item=modelItems_[command.sourceSlot];
                const auto id=identity(item);
                const auto token=id?tokens.find(*id):tokens.end();
                return bindMarkupOpaqueModel(command,token==tokens.end()?UINT32_MAX:token->second);
            });
    }
    if(encoded)markupOpaqueResult_=markup::OpaqueMetadataReadback::schedule(*dev_,
        {request.epoch,serial,std::uint32_t(w),std::uint32_t(h)},std::move(owners),meta,mainPass.depthTarget,
        std::move(draws),request.domain);
}
#endif

} // namespace aiverse::render
