// Real native Renderer3D -> PRISMA scene depth -> VT feedback -> rigid
// caster atlas. This is a pipeline/diagnostic acceptance fixture, not a
// VSM lighting sampling or performance claim.
#include "engine/render/Renderer3D.h"
#include "engine/render/GeometryScene.h"
#include "engine/world/TerraWeaveTerrainRuntime.h"
#if defined(AIVERSE_SUN_VSM_TEST_STRATA)
#include "engine/render/StrataModelAdapter.h"
#include "engine/render/StrataCooked.h"
#include "engine/render/StrataDiskPages.h"
#include "engine/render/StrataPortableRender.h"
#endif
#include "engine/render/Prisma.h"
#include "engine/render/SunShadowReceiverFeedback.h"
#include "engine/render/CameraSunVsmFeedbackPool.h"
#include "engine/render/SunShadowCasterPages.h"
#include "engine/render/SunShadowActorSource.h"
#include "engine/render/SunShadowRigidPose.h"
#include "engine/render/VirtualShadowLocalCasterPages.h"
#include "engine/render/GiMainCpuBridge.h"
#include "engine/render/ModelVertexStreamOverride.h"
#include "engine/render/TerraWeaveForestAdapter.h"
#include "engine/world/TerraWeaveForestScene.h"
#include "engine/world/WorldScene.h"
#include "engine/pack/Sha256.h"
#include "engine/character/vivid/GpuActorStream.h"
#include "engine/render/Animation.h"
#include "engine/render/LumaWeaveShadowGpuUpload.h"
#include "engine/render/LumaWeaveScreenMetal.h"
#include "engine/render/VirtualShadowLightRegistry.h"
#include "engine/render/LumaWeaveLights.h"
#include "engine/render/SunShadowSampling.h"
#if defined(AIVERSE_SUN_VSM_TEST_VULKAN)
#include "engine/gfx/vulkan/Vulkan.h"
#endif
#include "tests/AlwaysCheck.h"
#include <cstdio>
#include <chrono>
#include <thread>
#include <filesystem>
#include <array>
#include <cstring>
#include <cmath>
#include <map>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <vector>

using namespace aiverse;
using namespace aiverse::render;
namespace {
constexpr int W=128,H=128;
static_assert(!std::is_copy_constructible_v<SunVsmPagePublication>);
static_assert(!std::is_copy_assignable_v<SunVsmPagePublication>);
static_assert(!std::is_move_constructible_v<SunVsmPagePublication>);
static_assert(!std::is_move_assignable_v<SunVsmPagePublication>);
struct Fixture {
    explicit Fixture(gfx::Device& d):gpu(d),lifetime(d){}
    gfx::Device& gpu;
    RenderDeviceLifetime lifetime;
    Renderer3D renderer;
    LumaVsmGpuUpload localShadowUpload;
    GiMainCpuBridge localSurfaceGi;
    gfx::TextureHandle localSurfaceEnvironment{};
    LocalShadowDepthAtlas hybridProbeAtlas;
    LumaWeaveScreenMetal hybridProbeProducer;
    std::array<gfx::TextureHandle,4> hybridProbeTextures{};
    Prisma prisma;
    std::unique_ptr<Model> model,maskModel,predeformedModel,shaderAnimatedModel,windModel;
    std::array<gfx::BufferHandle,2> predeformedBuffers{};
    std::unique_ptr<Model> combinedVividModel;
    std::unique_ptr<terraweave::ArborForestAdapter> finiteWindForest;
    std::unique_ptr<terraweave::TerraWeaveForestScene> finiteForestScene,finiteAsyncForestScene;
    std::unique_ptr<world::WorldScene> finiteForestWorld,partialForestWorld;
    vivid::GpuActorStream combinedVividActor;
    std::unique_ptr<GeometryScene> residentScene;
#if defined(AIVERSE_SUN_VSM_TEST_STRATA)
    std::unique_ptr<Model> exactStrataModel;
    strata::ModelAsset exactStrataAsset;
    strata::PortableSource exactStrataSource;
    std::vector<std::unique_ptr<const strata::ResidentViewPacket>> exactStrataPackets;
#endif
    std::unique_ptr<terraweave::EarthworksLayer> terrainEarth;
    std::unique_ptr<terraweave::TerrainMutationCoordinator> terrain;
    world::SpatialWorld terrainSpatial;
    gfx::TextureHandle maskTexture{};
    Mesh floor{};
    gfx::PassDesc output;
    bool rendererReady=false,prismaReady=false;
    Camera camera;
    std::vector<Material> masked;
    std::vector<uint8_t> image;
    bool imageDone=false,imageFailed=false;
    std::vector<uint8_t> atlasDepth;
    std::array<std::vector<uint8_t>,kSunVsmLevels> atlasTable;
    SunVsmAtlasLayout capturedLayout{};
    int atlasReads=0;
    bool atlasFailed=false;
    using Coverage=std::map<int,size_t>; // virtual layer and wrapped page -> occupied depth texels

    bool init(){
        const auto lease=lifetime.lease();
        renderer.setGpuDeviceLease(lease);prisma.setGpuDeviceLease(lease);
        rendererReady=renderer.init(gpu);if(!rendererReady)return false;
        prismaReady=prisma.init(gpu);if(!prismaReady)return false;
        renderer.setShadowQuality(ShadowQuality::High);
        renderer.setModelInstancingEnabled(false);
        renderer.setModelMultiDrawEnabled(false);
        renderer.setGpuAuthoredDrawEnabled(false);
        renderer.setModelLodEnabled(false);
        renderer.setModelReflectionsEnabled(false);
        renderer.setTraceEnabled(false);
        // A small conventional map makes the filtering A/B observable;
        // this is not the 4096 campus quality acceptance.
        if(!renderer.setShadowMapSize(512))return false;
        renderer.lighting.sunDir=normalize(float3{.4f,1,.3f});renderer.lighting.fogDensity=0;
        renderer.setPresentationTime(0);
        prisma.setFixedSamplingSeed(true);
        renderer.setShadowBounds({-12,-4,-12},{12,8,12});
        PrismaSettings settings;settings.hdr=HdrMode::On;settings.effects.clear();
        prisma.setQuality(PrismaQuality::High);prisma.setSettings(settings);
        if(!prisma.active())return false;
        MeshBuilder box;box.box({0,.5f,0},{.5f,1,.5f});
        Material mat;mat.doubleSided=true;
        ModelPart part{"box",&box,mat,mat4{}};
        model=modelFromParts("sun-vsm-caster-test",{part});
        if(!model)return false;
        model->batching.autoLod=false;
        if(!uploadModel(gpu,*model))return false;
        // A single horizontal quad with an explicit UV chart: no back
        // face or closed volume can fill its cutout in light space.
        MeshBuilder card;
        card.quad({-.5f,1,-.5f},{-.5f,1,.5f},{.5f,1,.5f},{.5f,1,-.5f});
        maskModel=modelFromParts("sun-vsm-alpha-card",{{"card",&card,mat,mat4{}}});
        if(!maskModel)return false;
        maskModel->batching.autoLod=false;
        for(auto& v:maskModel->vertices)v.uv={v.pos.x+.5f,v.pos.z+.5f};
        if(!uploadModel(gpu,*maskModel))return false;
        std::array<uint8_t,64> pixels;pixels.fill(255);
        gfx::TextureDesc maskDesc;maskDesc.width=maskDesc.height=4;
        maskDesc.filter=gfx::Filter::Nearest;maskDesc.data=pixels.data();
        maskTexture=gpu.createTexture(maskDesc);if(!maskTexture.valid())return false;
        auto& alphaImage=maskModel->images.emplace_back();
        alphaImage.width=alphaImage.height=4;alphaImage.tex=maskTexture;alphaImage.borrowedTexture=true;
        masked=maskModel->materials;
        for(auto& m:masked){m.alpha=AlphaMode::Mask;m.baseTex=int(maskModel->images.size()-1);}

        floor=MeshBuilder().box({0,-.08f,0},{5,.1f,5}).upload(gpu);
        if(!floor.vb.valid()||!floor.ib.valid())return false;
        gfx::TextureDesc td;td.width=W;td.height=H;td.renderTarget=true;
        td.format=gfx::PixelFormat::RGBA8;output.colorTarget=gpu.createTexture(td);
        td.format=gfx::PixelFormat::Depth;output.depthTarget=gpu.createTexture(td);
        camera.target={0,0,0};camera.distance=8;camera.pitch=.95f;
        camera.zNear=.1f;camera.zFar=100;
        return output.colorTarget.valid()&&output.depthTarget.valid();
    }
    SunVsmCasterPageStats frame(float x,bool remove=false,bool unsupported=false,
                                 bool lighting=true,bool readColour=false,uint64_t alphaEpoch=0,
                                 bool readAtlas=false,bool split=false,int pageJobs=kSunVsmMaxPageJobs,
                                 bool resident=false,bool rejectSource=false,bool poseMotion=false){
        AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
        struct End {gfx::Device& d;~End(){d.endFrame();}} end{gpu};
        renderer.beginScene(camera,W,H);
        AIVERSE_TEST_CHECK(renderer.setSunVsmAudience({1,3,1,UINT32_MAX,0}));
        if(resident){
            SunVsmEnvelopeBuilder proof;SunVsmWorldBounds envelope;
            AIVERSE_TEST_CHECK(residentScene&&proof.append({{-12,-4,-12},{12,8,12}})&&
                residentScene->appendSunVsmResidentBounds(proof,2)&&proof.finish(envelope));
            AIVERSE_TEST_CHECK(envelope.hi.x>20&&renderer.setSunVsmSourceBounds(envelope.lo,envelope.hi));
            AIVERSE_TEST_CHECK(renderer.shadowBoundsState().hi.x==12);
        }
        if(lighting)AIVERSE_TEST_CHECK(renderer.requestSunVsmLighting(1,alphaEpoch,split,pageJobs));
        else AIVERSE_TEST_CHECK(renderer.requestSunVsmCasterPages(1,alphaEpoch,split,pageJobs));
        renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawNoCastShadow);
        ModelDraw fixed;fixed.model=model.get();fixed.world=mat4::translate({-1,0,0});
        fixed.persistentId=1;fixed.flags=kDrawStatic;
        renderer.drawModel(fixed);
        std::vector<mat4> currentPose;
        if(!remove){
            ModelDraw moving;moving.model=unsupported?maskModel.get():model.get();moving.persistentId=2;
            moving.world=mat4::translate({x,0,0});
            if(poseMotion&&!unsupported){
                currentPose=model->bindWorld;
                for(auto& node:currentPose)node=moving.world*node;
                moving.world=mat4{};moving.nodeWorld=&currentPose;
            }
            if(unsupported)moving.materials=&masked;
            renderer.drawModel(moving);
        }
        if(resident)residentScene->draw(renderer);
        if(rejectSource)renderer.rejectSunVsmCasterSource();
        renderer.render(output,&prisma);
        const auto* owner=renderer.sunVsmCasterPages();
        AIVERSE_TEST_CHECK(owner!=nullptr);
        const auto stats=owner->stats();
        renderer.resolvePrisma();
        gpu.endPass();
        if(readColour){
            image.clear();imageDone=imageFailed=false;
            AIVERSE_TEST_CHECK(gpu.readTextureAsync(output.colorTarget,{},
                [this](gfx::TextureReadbackResult r){
                    imageFailed=r.width!=W||r.height!=H||r.format!=gfx::PixelFormat::RGBA8||
                                r.pixels.size()!=size_t(W)*H*4;
                    if(!imageFailed)image=std::move(r.pixels);
                    imageDone=true;
                }));
        }
        if(readAtlas){
            if(lighting&&renderer.sunVsmLightingStats().admitted){
                const auto lease=renderer.publishSunVsmForViews(71).lock();
                AIVERSE_TEST_CHECK(lease&&lease->readable(gpu,{1,4,1,UINT32_MAX,0},71,1));
                AIVERSE_TEST_CHECK(!lease->readable(gpu,{1,4,1,UINT32_MAX,0},72,1));
                AIVERSE_TEST_CHECK(!lease->readable(gpu,{1,4,1,UINT32_MAX,0},71,2));
                AIVERSE_TEST_CHECK(!lease->readable(gpu,{2,4,1,UINT32_MAX,0},71,1));
            }
            const auto binding=owner->bindingForFrame(gpu.gpuSubmissionFence());
            AIVERSE_TEST_CHECK(binding.valid()&&stats.depth.pendingPages==0&&stats.depth.requestMisses==0);
            capturedLayout=binding.layout;atlasDepth.clear();atlasReads=0;atlasFailed=false;
            for(auto& layer:atlasTable)layer.clear();
            AIVERSE_TEST_CHECK(gpu.readDepthTextureAsync(binding.atlas,[this](int w,int h,std::vector<uint8_t> bytes){
                if(w!=capturedLayout.width()||h!=capturedLayout.height()||
                   bytes.size()!=size_t(w)*h*sizeof(float))atlasFailed=true;
                else atlasDepth=std::move(bytes);
                ++atlasReads;
            }));
            for(int l=0;l<kSunVsmLevels;++l){
                gfx::TextureReadbackDesc request;request.arrayLayer=l;
                AIVERSE_TEST_CHECK(gpu.readTextureAsync(binding.table,request,[this,l](gfx::TextureReadbackResult result){
                    if(result.width!=128||result.height!=128||result.format!=gfx::PixelFormat::RGBA8||
                       result.pixels.size()!=128u*128u*4u)atlasFailed=true;
                    else atlasTable[size_t(l)]=std::move(result.pixels);
                    ++atlasReads;
                }));
            }
        }
        AIVERSE_TEST_CHECK(renderer.modelError().empty()&&gpu.gpuHealthy());
        return stats;
    }
    // Real same-device, same-fence primary/secondary renderer replay.
    // The test submits an identical caster cohort for both view identities.
    void borrowedReceiver(){
        const SunVsmAudience primary{1,3,1,UINT32_MAX,0},secondary{1,4,1,UINT32_MAX,0};
        auto submit=[&](){
            renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawNoCastShadow);
            ModelDraw fixed;fixed.model=model.get();fixed.world=mat4::translate({-1,0,0});
            fixed.persistentId=1;fixed.flags=kDrawStatic;renderer.drawModel(fixed);
            ModelDraw moving;moving.model=model.get();moving.persistentId=2;
            moving.world=mat4::translate({2,0,0});renderer.drawModel(moving);
        };
        struct Capture{std::vector<uint8_t> pixels;bool done=false,failed=false;};
        auto read=[&](const std::shared_ptr<Capture>& dst){
            AIVERSE_TEST_CHECK(gpu.readTextureAsync(output.colorTarget,{},[dst](gfx::TextureReadbackResult r){
                dst->failed=r.width!=W||r.height!=H||r.format!=gfx::PixelFormat::RGBA8||
                    r.pixels.size()!=size_t(W)*H*4;
                if(!dst->failed)dst->pixels=std::move(r.pixels);
                dst->done=true;
            }));
        };
        for(bool split:{false,true}){
            auto primaryPixels=std::make_shared<Capture>(),sameViewPixels=std::make_shared<Capture>();
            auto rejectedPixels=std::make_shared<Capture>(),conventionalPixels=std::make_shared<Capture>();
            settle(2,false,false,0,split);
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            {
                struct End {gfx::Device& d;~End(){d.endFrame();}} end{gpu};
                renderer.beginScene(camera,W,H);
                AIVERSE_TEST_CHECK(renderer.setSunVsmAudience(primary));
                AIVERSE_TEST_CHECK(renderer.requestSunVsmLighting(1,0,split));
                submit();renderer.render(output,&prisma);
                AIVERSE_TEST_CHECK(renderer.sunVsmLightingStats().admitted);
                const auto weak=renderer.publishSunVsmForViews(71);
                const auto lease=weak.lock();
                AIVERSE_TEST_CHECK(lease&&lease->binding.split()==split&&lease->readable(gpu,secondary,71,1));
                AIVERSE_TEST_CHECK(!lease->readable(gpu,primary,71,1));
                renderer.resolvePrisma();gpu.endPass();read(primaryPixels);

                // Identical camera transform, different audience view ID.
                // This directly compares primary and checked borrowed shading.
                renderer.beginScene(camera,W,H);
                AIVERSE_TEST_CHECK(renderer.requestCheckedBorrowedSunVsmLighting(weak,secondary,71,1));
                submit();renderer.render(output,&prisma);
                AIVERSE_TEST_CHECK(renderer.sunVsmLightingStats().borrowedPages);
                renderer.resolvePrisma();gpu.endPass();read(sameViewPixels);

                Camera shifted=camera;shifted.target.x+=.25f;
                renderer.beginScene(shifted,W,H);
                AIVERSE_TEST_CHECK(lease->readable(gpu,secondary,71,1));
                AIVERSE_TEST_CHECK(!renderer.requestBorrowedSunVsmLighting(weak,secondary,72,1));
                AIVERSE_TEST_CHECK(!renderer.requestBorrowedSunVsmLighting(weak,secondary,71,2));
                AIVERSE_TEST_CHECK(renderer.requestCheckedBorrowedSunVsmLighting(weak,secondary,71,1));
                AIVERSE_TEST_CHECK(!renderer.requestSunVsmCasterPages(1,0,split));
                submit();renderer.render(output,&prisma);
                const auto stats=renderer.sunVsmLightingStats();
                AIVERSE_TEST_CHECK(stats.admitted&&stats.borrowedPages&&stats.meshDraws>0&&stats.modelDraws>0&&
                    stats.borrowCohortChecked&&stats.borrowCohortMatched&&
                    stats.borrowCohortResult==uint8_t(SunVsmCohortComparison::Match)&&
                    stats.borrowCohortRecords>0&&stats.borrowCohortCpuBytes>0);
                const auto* owner=renderer.sunVsmCasterPages();
                AIVERSE_TEST_CHECK(owner&&owner->stats().depth.pagesRendered==0&&
                    owner->stats().dynamicDepth.pagesRendered==0);
                AIVERSE_TEST_CHECK(lease->readable(gpu,secondary,71,1));
                AIVERSE_TEST_CHECK(renderer.publishSunVsmForViews(71).expired());
                renderer.resolvePrisma();gpu.endPass();

                // An extra actual caster changes the exact depth cohort.
                // The same lease stays live, but this consumer must fall back.
                renderer.beginScene(shifted,W,H);
                AIVERSE_TEST_CHECK(renderer.requestCheckedBorrowedSunVsmLighting(weak,secondary,71,1));
                submit();
                ModelDraw extra;extra.model=model.get();extra.persistentId=9;
                extra.world=mat4::translate({0,0,2});renderer.drawModel(extra);
                renderer.render(output,&prisma);
                const auto mismatch=renderer.sunVsmLightingStats();
                AIVERSE_TEST_CHECK(mismatch.borrowCohortChecked&&!mismatch.borrowCohortMatched&&
                    !mismatch.admitted&&!mismatch.borrowedPages&&
                    mismatch.borrowCohortResult==uint8_t(SunVsmCohortComparison::Count));
                renderer.resolvePrisma();gpu.endPass();read(rejectedPixels);
                AIVERSE_TEST_CHECK(lease->readable(gpu,secondary,71,1));

                // Revocation must reach even a retained strong reference.
                renderer.beginScene(camera,W,H);renderer.discardSceneSubmission();
                AIVERSE_TEST_CHECK(!lease->readable(gpu,secondary,71,1));
                renderer.beginScene(shifted,W,H);
                AIVERSE_TEST_CHECK(!renderer.requestBorrowedSunVsmLighting(weak,secondary,71,1));
                submit();renderer.drawModel(extra);renderer.render(output,&prisma);
                AIVERSE_TEST_CHECK(!renderer.sunVsmLightingStats().admitted&&
                    !renderer.sunVsmLightingStats().borrowedPages);
                renderer.resolvePrisma();gpu.endPass();read(conventionalPixels);
                AIVERSE_TEST_CHECK(gpu.gpuHealthy());
            }
            complete();
            const auto done=[&](){return primaryPixels->done&&sameViewPixels->done&&
                rejectedPixels->done&&conventionalPixels->done;};
            for(int i=0;i<16&&!done();++i){
                AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());gpu.endFrame();complete();
            }
            AIVERSE_TEST_CHECK(done());
            for(const auto& capture:{primaryPixels,sameViewPixels,rejectedPixels,conventionalPixels})
                AIVERSE_TEST_CHECK(!capture->failed&&capture->pixels.size()==size_t(W)*H*4);
            // Fixed sampling seed, no temporal effects. Allow one RGBA8
            // quantization step per channel, not a blanket average tolerance.
            const auto parity=[](const Capture& a,const Capture& b){
                for(size_t i=0;i<a.pixels.size();++i)
                    if(std::abs(int(a.pixels[i])-int(b.pixels[i]))>1)return false;
                return true;
            };
            AIVERSE_TEST_CHECK(parity(*primaryPixels,*sameViewPixels));
            AIVERSE_TEST_CHECK(parity(*rejectedPixels,*conventionalPixels));
        }
    }
    void independentSecondaryFeedback(){
        CameraSunVsmFeedbackPool pool(1);
        AIVERSE_TEST_CHECK(pool.init(gpu));
        const SunVsmAudience primary{1,3,1,UINT32_MAX,0},secondary{1,4,1,UINT32_MAX,0};
        const SunVsmWorldBounds bounds{{-12,-4,-12},{12,8,12}};
        SunVsmProjectionTracker tracker;
        AIVERSE_TEST_CHECK(tracker.update(renderer.lighting.sunDir,bounds,111,primary));
        const auto projection=tracker.projection();
        bool ready=false;
        for(int i=0;i<32&&!ready;++i){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            {
                struct End {gfx::Device& d;~End(){d.endFrame();}} end{gpu};
                const auto demand=pool.collect(projection);
                if(!demand.views.empty()){
                    AIVERSE_TEST_CHECK(demand.views.size()==1&&demand.views[0].sourceDevice==&gpu&&
                        demand.views[0].projection.audience==secondary&&
                        demand.views[0].capturedFence<gpu.gpuSubmissionFence());
                    // Feed the actual secondary demand back to the primary
                    // owner, without widening the caster/page budget.
                    renderer.beginScene(camera,W,H);
                    AIVERSE_TEST_CHECK(renderer.setSunVsmAudience(primary));
                    AIVERSE_TEST_CHECK(renderer.setSunVsmSourceBounds(bounds.lo,bounds.hi));
                    AIVERSE_TEST_CHECK(renderer.requestSunVsmLighting(111,0,false,2));
                    auto wrongDevice=demand;wrongDevice.views[0].sourceDevice=nullptr;
                    AIVERSE_TEST_CHECK(!renderer.setSunVsmSecondaryDemand(wrongDevice));
                    AIVERSE_TEST_CHECK(renderer.setSunVsmSecondaryDemand(demand));
                    renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawNoCastShadow);
                    ModelDraw fixed;fixed.model=model.get();fixed.persistentId=1;fixed.flags=kDrawStatic;
                    renderer.drawModel(fixed);
                    renderer.render(output,&prisma);
                    AIVERSE_TEST_CHECK(renderer.sunVsmLightingStats().secondaryDemandViews==1);
                    const auto* owner=renderer.sunVsmCasterPages();
                    AIVERSE_TEST_CHECK(owner&&owner->stats().depth.jobsScheduled<=2);
                    renderer.resolvePrisma();gpu.endPass();
                    ready=true;
                }
                pool.beginReplay();renderer.beginScene(camera,W,H);
                AIVERSE_TEST_CHECK(pool.attach(renderer,secondary,bounds,111));
                AIVERSE_TEST_CHECK(!pool.attach(renderer,secondary,bounds,111));
                renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawNoCastShadow);
                ModelDraw fixed;fixed.model=model.get();fixed.persistentId=1;fixed.flags=kDrawStatic;
                renderer.drawModel(fixed);
                renderer.render(output,&prisma);
                AIVERSE_TEST_CHECK(!renderer.sunVsmLightingStats().requested);
                if(ready)AIVERSE_TEST_CHECK(renderer.sunVsmLightingStats().secondaryFeedbackPreservedPrimary);
                renderer.resolvePrisma();gpu.endPass();
                AIVERSE_TEST_CHECK(gpu.gpuHealthy());
            }
            complete();
        }
        AIVERSE_TEST_CHECK(ready&&pool.ownerCount()==1);
        pool.beginReplay();
        AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
        AIVERSE_TEST_CHECK(pool.collect(projection).views.empty());
        gpu.endFrame();complete();
        // Wait using test-only completed frames, not a production GPU stall.
        for(uint64_t i=0;i<kSunVsmMaxFeedbackAgeFences+1;++i){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());gpu.endFrame();complete();
        }
        AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
        renderer.beginScene(camera,W,H);
        const SunVsmAudience replacement{1,8,1,UINT32_MAX,0};
        AIVERSE_TEST_CHECK(pool.attach(renderer,replacement,bounds,111));
        AIVERSE_TEST_CHECK(pool.ownerCount()==1&&pool.reusedOwnerCount()==1);
        renderer.discardSceneSubmission();gpu.endFrame();complete();
        pool.shutdownAfterGpuIdle();
        AIVERSE_TEST_CHECK(pool.ownerCount()==0);
    }
    void waterReceiver(){
        for(bool split:{false,true}){
            bool ready=false;
            for(int i=0;i<50&&!ready;++i){
                AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
                renderer.beginScene(camera,W,H);
                AIVERSE_TEST_CHECK(renderer.requestSunVsmLighting(901,0,split));
                renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawNoCastShadow);
                ModelDraw d;d.model=model.get();d.persistentId=1;d.flags=kDrawStatic;
                renderer.drawModel(d);
                renderer.drawNereidRippleMesh(floor,mat4::translate({0,.25f,0}),{.1f,.2f,.3f,.6f},.5f,.2f,{});
                renderer.render(output,&prisma);
                const auto stats=renderer.sunVsmLightingStats();
                const auto* owner=renderer.sunVsmCasterPages();
                const bool completeRoster=owner&&owner->stats().roster.complete;
                ready=stats.waterDraws>0;
                renderer.resolvePrisma();gpu.endPass();gpu.endFrame();complete();
                AIVERSE_TEST_CHECK(completeRoster&&gpu.gpuHealthy());
            }
            AIVERSE_TEST_CHECK(ready);
        }
    }
    void complete(){
        // Only the acceptance fixture explicitly drains submitted work.
        // The production page owner relies on normal asynchronous fences.
        AIVERSE_TEST_CHECK(gpu.waitForResourceIdle());
    }
    SunVsmCasterPageStats settle(float x,bool remove=false,bool mask=false,uint64_t epoch=0,bool split=false){
        for(int i=0;i<50;++i){
            auto s=frame(x,remove,mask,true,false,epoch,false,split);complete();
            if(mask&&s.roster.refusal==SunVsmCasterRefusal::Pipeline)continue;
            AIVERSE_TEST_CHECK(s.roster.complete&&s.refusal==SunVsmCasterRefusal::None);
            AIVERSE_TEST_CHECK(s.depth.pagesFailed==0&&(!split||s.dynamicDepth.pagesFailed==0));
            const auto& lighting=renderer.sunVsmLightingStats();
            if(s.sampleBindingReady&&s.depth.residentPages>0&&s.depth.pendingPages==0&&
               s.depth.requests>0&&s.depth.requestMisses==0&&s.depth.pagesRendered==0&&
               (!split||(s.dynamicDepth.residentPages>0&&s.dynamicDepth.pendingPages==0&&
                         s.dynamicDepth.requestMisses==0&&s.dynamicDepth.pagesRendered==0))&&
               lighting.requested&&lighting.admitted&&lighting.meshDraws>0&&lighting.modelDraws>0)
                return s;
        }
        throw std::runtime_error("VSM receiver/caster atlas did not converge");
    }
    std::vector<uint8_t> readFrame(float x,bool unsupported,bool lighting,bool split=false){
        frame(x,false,unsupported,lighting,true,0,false,split);complete();
        for(int i=0;i<16&&!imageDone;++i){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            gpu.endFrame();complete();
        }
        AIVERSE_TEST_CHECK(imageDone&&!imageFailed&&image.size()==size_t(W)*H*4);
        return image;
    }
    Coverage readCoverage(uint64_t epoch){
        settle(2,false,true,epoch);
        frame(2,false,true,true,false,epoch,true);complete();
        for(int i=0;i<16&&atlasReads<kSunVsmLevels+1;++i){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());gpu.endFrame();complete();
        }
        AIVERSE_TEST_CHECK(!atlasFailed&&atlasReads==kSunVsmLevels+1);
        Coverage result;
        for(int l=0;l<kSunVsmLevels;++l){
            const auto& table=atlasTable[size_t(l)];
            for(int p=0;p<128*128;++p){
                const auto* entry=table.data()+size_t(p)*4;
                if(entry[3]<128||entry[2]!=0)continue;
                const auto rect=capturedLayout.pageRect(int(entry[0])+256*int(entry[1]));
                AIVERSE_TEST_CHECK(rect.w==128);
                size_t covered=0;
                for(int y=rect.y;y<rect.y+rect.h;++y)for(int x=rect.x;x<rect.x+rect.w;++x){
                    float depth=0;
                    std::memcpy(&depth,atlasDepth.data()+
                        (size_t(y)*capturedLayout.width()+size_t(x))*sizeof(float),sizeof depth);
                    AIVERSE_TEST_CHECK(std::isfinite(depth)&&depth>=0&&depth<=1);
                    covered+=depth<.999999f;
                }
                result[l*128*128+p]=covered;
            }
        }
        atlasDepth.clear();
        AIVERSE_TEST_CHECK(!result.empty());return result;
    }
    void requireRemovedCoverage(const Coverage& before,const Coverage& after){
        size_t smaller=0;
        for(const auto& [page,count]:before){
            const auto it=after.find(page);
            if(it==after.end())continue; // feedback may change; compare same virtual page
            AIVERSE_TEST_CHECK(it->second<=count);
            smaller+=it->second<count;
        }
        AIVERSE_TEST_CHECK(smaller>0);
    }
    void cutMaskTexture(){
        std::array<uint8_t,64> pixels;pixels.fill(255);
        for(int y=0;y<4;++y)for(int x=0;x<2;++x)pixels[size_t(y*4+x)*4+3]=0;
        AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
        struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
        gfx::TextureUploadDesc upload;upload.width=upload.height=4;
        upload.rowPitchBytes=16;upload.data=pixels.data();
        AIVERSE_TEST_CHECK(gpu.updateTextureRegion(maskTexture,upload));
    }
    void rigidPoseMotion(){
        if(gpu.maxFragmentTextureSlots()<=kSunVsmDynamicTableSlot)return;
        const auto stable=settle(2,false,false,0,true);
        const auto same=frame(2,false,false,true,false,0,false,true,32,false,false,true);complete();
        AIVERSE_TEST_CHECK(same.roster.complete&&same.roster.unchanged==stable.roster.casters&&
            same.roster.staticDirtyRegions==0&&same.roster.dynamicDirtyRegions==0);
        const auto moved=frame(3,false,false,true,false,0,false,true,32,false,false,true);complete();
        AIVERSE_TEST_CHECK(moved.roster.complete&&!moved.roster.fullInvalidation&&
            moved.roster.staticDirtyRegions==0&&moved.roster.dynamicDirtyRegions>0&&
            moved.encodedStaticCasters==0&&moved.dynamicDepth.jobsScheduled>0);
        settle(3,false,false,0,true);
        settle(2);
    }
    // Deliberately different atlas/BVH sentinel values distinguish actual
    // kernel selection and missing-page fallback. This fixture is NOT a
    // claim that these two diagnostic caster domains are geometrically equal.
    void hybridShadowKernelProbe(){
        constexpr int side=8;
        LumaWeaveRegistry sources;
        LumaLight lamp;lamp.key=(uint64_t(19)<<32)|11;
        lamp.kind=LumaLightKind::Spot;lamp.position={0,0,0};lamp.direction={0,0,-1};
        lamp.radius=20;lamp.intensity=8;lamp.cosOuter=.70710678f;lamp.cosInner=.9f;
        lamp.virtualShadowLifetime=9;lamp.shadowMode=ShadowVisibilityMode::Hybrid;
        sources.publish({lamp});
        LumaWeaveClusters clusters;clusters.rebuild(sources,{});
        const auto packet=packLumaSources(sources,clusters);
        VirtualShadowLightRegistry registry;
        AIVERSE_TEST_CHECK(registry.prepare(sources,{},71,1));
        const auto set=registry.projections();
        const auto page=set.frame.pageAt(0,.50390625,.50390625);
        AIVERSE_TEST_CHECK(page.valid());
        const std::array<LocalShadowRequest,1> requests{{{page,100}}};
        AIVERSE_TEST_CHECK(hybridProbeAtlas.initialize(gpu,1));
        LumaScreenSettings settings;settings.exact=true;
        AIVERSE_TEST_CHECK(hybridProbeProducer.initialize(gpu,settings)&&hybridProbeProducer.pbrAvailable());
        hybridProbeProducer.setVirtualShadowDiagnostics(true);
        const auto wall=GiGpuBvh::fromPackedTriangles({
            {{-5,-5,-1.5f,0},{5,-5,-1.5f,0},{5,5,-1.5f,0},{}},
            {{-5,-5,-1.5f,0},{5,5,-1.5f,0},{-5,5,-1.5f,0},{}}});
        AIVERSE_TEST_CHECK(hybridProbeProducer.setSources(packet)&&hybridProbeProducer.setGeometry(wall,91));
        gfx::TextureDesc t;t.width=side;t.height=side;t.mipLevels=1;t.filter=gfx::Filter::Nearest;
        t.format=gfx::PixelFormat::RGBA8;t.renderTarget=true;
        hybridProbeTextures[0]=gpu.createTexture(t);
        t.format=gfx::PixelFormat::Depth;hybridProbeTextures[1]=gpu.createTexture(t);
        std::array<uint8_t,side*side*4> pixels{};
        for(int i=0;i<side*side;++i){pixels[i*4]=pixels[i*4+1]=pixels[i*4+2]=255;}
        t.format=gfx::PixelFormat::RGBA8;t.renderTarget=false;t.data=pixels.data();
        hybridProbeTextures[2]=gpu.createTexture(t);
        for(int i=0;i<side*side;++i){pixels[i*4]=pixels[i*4+1]=0;pixels[i*4+2]=255;pixels[i*4+3]=128;}
        hybridProbeTextures[3]=gpu.createTexture(t);
        for(auto h:hybridProbeTextures)AIVERSE_TEST_CHECK(h.valid());
        auto clearDepth=[&](){
            gfx::RenderTargetPassDesc pass;
            pass.colorCount=1;pass.colors[0].texture=hybridProbeTextures[0];
            pass.depth.texture=hybridProbeTextures[1];pass.depth.clear=true;pass.clearDepth=.5f;
            AIVERSE_TEST_CHECK(gpu.beginRenderTargets(pass));gpu.endPass();
        };
        bool ready=false;
        for(int i=0;i<16&&!ready;++i){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            {
                struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
                const auto b=hybridProbeAtlas.update(set.frame,requests,1,{},false,
                    [](gfx::Device&,const LocalShadowDepthAtlas::RasterPage&){return true;});
                ready=b.valid();
            }
            complete();
        }
        AIVERSE_TEST_CHECK(ready);
        auto probe=[&](bool pbr,uint32_t samples,bool hit,bool hybrid){
            auto read=std::make_shared<gfx::TextureReadbackResult>();
            auto done=std::make_shared<bool>(false);
            uint64_t counterSerial=0;
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            {
                struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
                hybridProbeProducer.poll();
                AIVERSE_TEST_CHECK(!hybridProbeProducer.busy()&&hybridProbeProducer.resize(side,side));
                const auto b=hybridProbeAtlas.update(set.frame,requests,0,{},false,
                    [](gfx::Device&,const LocalShadowDepthAtlas::RasterPage&){return true;});
                AIVERSE_TEST_CHECK(b.valid());
                LumaVsmGpuPacket shadows;
                AIVERSE_TEST_CHECK(packLumaVsmGpuPacket(sources,packet,b,set,
                    {71,91,sources.revision(),gpu.gpuSubmissionFence()},shadows));
                if(hybrid)AIVERSE_TEST_CHECK(hybridProbeProducer.stageVirtualShadowPacket(shadows));
                else hybridProbeProducer.revokeVirtualShadowPacket();
                clearDepth();
                const float center=hit?.0234375f:.8f;
                const float z=gpu.info().clipDepthZeroToOne?-3.5f:-3.f;
                const auto inv=mat4::translate({center,center,z})*mat4::scale({.03f,.03f,1});
                LumaWeaveScreenMetal::SurfaceInputs surface{};
                if(pbr)surface={hybridProbeTextures[2],hybridProbeTextures[3],hybridProbeTextures[1]};
                const auto submission=hybridProbeProducer.dispatch(hybridProbeTextures[1],side,side,
                    inv,inv.inverse(),{0,0,0},samples,123,surface);
                AIVERSE_TEST_CHECK(submission.encoded&&submission.virtualShadows==hybrid&&submission.materialShaded==pbr);
                AIVERSE_TEST_CHECK(submission.shadowCountersQueued==hybrid);
                if(hybrid)counterSerial=submission.serial;
                const auto out=hybridProbeProducer.encodedOutput(submission.serial);
                AIVERSE_TEST_CHECK(out.valid()&&gpu.readTextureAsync(out,{},[read,done](gfx::TextureReadbackResult r){
                    *read=std::move(r);*done=true;
                }));
            }
            complete();
            for(int i=0;i<16&&(!*done||hybridProbeProducer.busy()||
                (hybrid&&hybridProbeProducer.virtualShadowCounters().serial!=counterSerial));++i){
                AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
                hybridProbeProducer.poll();gpu.endFrame();complete();
            }
            AIVERSE_TEST_CHECK(*done&&!hybridProbeProducer.busy()&&read->success()&&
                read->format==gfx::PixelFormat::RGBA16F&&read->pixels.size()==side*side*8u);
            uint16_t red=0;
            std::memcpy(&red,read->pixels.data()+(size_t(3)*side+3)*8,2);
            if(hybrid){
                AIVERSE_TEST_CHECK(!hybridProbeProducer.confirmedOutput().valid());
                const auto& measured=hybridProbeProducer.virtualShadowCounters();
                const auto& c=measured.counters;
                AIVERSE_TEST_CHECK(measured.available&&measured.serial==counterSerial&&
                    measured.stamp.geometryRevision==91&&c.evaluations()>0&&c.rayOnly==0&&c.unshadowed==0&&
                    c.rayQueries==c.mapMisses);
                if(hit)AIVERSE_TEST_CHECK(c.mapHits>0);
                else AIVERSE_TEST_CHECK(c.mapHits==0&&c.mapMisses>0&&c.rayQueries>0);
            }
            return red;
        };
        for(bool pbr:{false,true})for(uint32_t samples:{0u,1u}){
            const auto mapped=probe(pbr,samples,true,true);
            const auto missing=probe(pbr,samples,false,true);
            const auto ray=probe(pbr,samples,true,false);
            AIVERSE_TEST_CHECK(mapped>0x2000u&&mapped<0x7c00u&&missing==0&&ray==0);
        }
        AIVERSE_TEST_CHECK(hybridProbeProducer.drainRetiredAfterGpuIdle()&&hybridProbeProducer.shutdown());
        hybridProbeAtlas.releaseAfterIdle();
    }

    void legacyLocalLightMap(){
        renderer.lights.setQuality(LightQuality::High);
        struct Capture{gfx::TextureReadbackResult image;bool done=false;};
        auto submit=[&](bool vsm,bool refuse,bool off,std::shared_ptr<Capture> read={}){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            renderer.beginScene(camera,W,H);
            if(vsm)AIVERSE_TEST_CHECK(renderer.requestLocalVsmCasterPages(201,0,7,32));
            PointLight spot;spot.key=901;spot.virtualShadowLifetime=1;
            spot.pos={0,6,0};spot.radius=16;spot.intensity=2;spot.groundY=0;
            spot.makeSpot({0,-1,0},80);spot.shadowMode=off?ShadowVisibilityMode::Off:ShadowVisibilityMode::Hybrid;
            PointLight point;point.key=902;point.virtualShadowLifetime=1;
            point.pos={2,4,0};point.radius=12;point.intensity=2;point.groundY=0;
            point.shadowMode=off?ShadowVisibilityMode::Off:ShadowVisibilityMode::Hybrid;
            renderer.lights.add(spot);renderer.lights.add(point);
            renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawNoCastShadow);
            ModelDraw draw;draw.model=model.get();draw.world=mat4::translate({1,0,0});renderer.drawModel(draw);
            if(refuse)renderer.rejectSunVsmCasterSource();
            renderer.render(output,&prisma);
            const auto stats=renderer.lights.stats();
            AIVERSE_TEST_CHECK(stats.lights==2&&stats.mapQuads==2);
            if(!vsm||refuse||off)AIVERSE_TEST_CHECK(stats.localVsmMapDraws==0);
            if(stats.localVsmMapDraws==2)AIVERSE_TEST_CHECK(stats.perPixel==0);
            renderer.resolvePrisma();gpu.endPass();
            if(read){
                LightUniforms uniforms{};gfx::TextureHandle map{};
                AIVERSE_TEST_CHECK(renderer.lights.rasterSurfaceSnapshot(gpu,uniforms,map)&&map.valid());
                AIVERSE_TEST_CHECK(gpu.readTextureAsync(map,{},[read](gfx::TextureReadbackResult r){
                    read->image=std::move(r);read->done=true;
                }));
            }
            AIVERSE_TEST_CHECK(gpu.gpuHealthy()&&renderer.modelError().empty());
            return stats;
        };
        bool ready=false;
        for(int i=0;i<60&&!ready;++i){
            const auto stats=submit(true,false,false);complete();
            ready=stats.localVsmMapDraws==2;
        }
        AIVERSE_TEST_CHECK(ready);
        auto rejectedMap=std::make_shared<Capture>(),ordinaryMap=std::make_shared<Capture>();
        const auto rejected=submit(true,true,false,rejectedMap);complete();
        AIVERSE_TEST_CHECK(rejected.localVsmMapDraws==0&&rejected.perPixel==1);
        const auto ordinary=submit(false,false,false,ordinaryMap);complete();
        AIVERSE_TEST_CHECK(ordinary.localVsmMapDraws==0&&ordinary.perPixel==1);
        for(int i=0;i<16&&(!rejectedMap->done||!ordinaryMap->done);++i){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());gpu.endFrame();complete();
        }
        AIVERSE_TEST_CHECK(rejectedMap->done&&ordinaryMap->done&&rejectedMap->image.success()&&
            ordinaryMap->image.success()&&rejectedMap->image.format==gfx::PixelFormat::RGBA8&&
            rejectedMap->image.pixels==ordinaryMap->image.pixels&&!ordinaryMap->image.pixels.empty());
        const auto unshadowed=submit(true,false,true);complete();
        AIVERSE_TEST_CHECK(unshadowed.localVsmMapDraws==0&&unshadowed.perPixel==2);
    }

    void legacyLocalSurface(){
        renderer.lights.setQuality(LightQuality::High);
        auto submit=[&](bool vsm,bool refused,int count,bool directional=false,bool split=false,int indirect=0){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            renderer.beginScene(camera,W,H);
            if(indirect==1)AIVERSE_TEST_CHECK(renderer.setDynamicGiOverlay(localSurfaceGi));
            AIVERSE_TEST_CHECK(renderer.setModelEnvironment(indirect==2?localSurfaceEnvironment:gfx::TextureHandle{}));
            if(directional)AIVERSE_TEST_CHECK(renderer.requestSunVsmLighting(202,0,split,32));
            if(vsm)AIVERSE_TEST_CHECK(renderer.requestLocalVsmSurfaceLighting(202,0,7,32));
            PointLight spot;spot.key=911;spot.virtualShadowLifetime=1;
            spot.pos={0,6,0};spot.radius=16;spot.intensity=2;spot.makeSpot({0,-1,0},80);
            PointLight point;point.key=912;point.virtualShadowLifetime=1;
            point.pos={2,4,0};point.radius=12;point.intensity=2;
            renderer.lights.add(spot);renderer.lights.add(point);
            for(int i=2;i<count;++i)renderer.lights.add({float(i)*.1f,2,1},3,{1,1,1},.1f);
            renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawNoCastShadow);
            // Same XZ footprint, a second receiver at a different height.
            renderer.drawMesh(floor,mat4::translate({0,1.3f,0})*mat4::scale({.35f,1,.35f}),
                {.7f,.7f,.7f,1},kDrawNoCastShadow);
            ModelDraw draw;draw.model=model.get();draw.world=mat4::translate({1,0,0});renderer.drawModel(draw);
            if(refused)renderer.rejectSunVsmCasterSource();
            renderer.render(output,&prisma);
            const auto stats=renderer.localVsmSurfaceStats();
            AIVERSE_TEST_CHECK(stats.requested==vsm&&renderer.lights.stats().mapQuads==count&&
                renderer.lights.stats().localVsmMapDraws==0);
            if(!vsm||refused||count>8)AIVERSE_TEST_CHECK(!stats.admitted&&stats.meshDraws==0&&stats.modelDraws==0);
            if(stats.admitted)AIVERSE_TEST_CHECK(stats.bindingFence==gpu.gpuSubmissionFence()&&
                stats.lights==size_t(count)&&stats.mapLights==2);
            if(!directional)AIVERSE_TEST_CHECK(stats.combinedMeshDraws==0&&stats.combinedModelDraws==0);
            renderer.resolvePrisma();gpu.endPass();
            AIVERSE_TEST_CHECK(gpu.gpuHealthy()&&renderer.modelError().empty());
            return stats;
        };
        bool ready=false;
        for(int i=0;i<60&&!ready;++i){
            const auto st=submit(true,false,2);complete();ready=st.meshDraws==2&&st.modelDraws==1;
        }
        AIVERSE_TEST_CHECK(ready);
        submit(true,false,9);complete();
        submit(true,true,2);complete();
        submit(false,false,2);complete();
        if(gpu.maxFragmentTextureSlots()>=32){
            for(bool split:{false,true}){
                bool both=false;
                for(int i=0;i<90&&!both;++i){
                    const auto st=submit(true,false,2,true,split);complete();
                    both=st.combinedMeshDraws==2&&st.combinedModelDraws==1;
                }
                AIVERSE_TEST_CHECK(both);
                const auto refused=submit(true,true,2,true,split);complete();
                AIVERSE_TEST_CHECK(!refused.combinedMeshDraws&&!refused.combinedModelDraws);
            }
        }else std::puts("SKIP combined sun/local VSM: requires 32 fragment texture slots");
        // Exercise the real GI owner's independent atlas and U6 bindings,
        // not a fake direct-light packet or a second light solver.
        GiMainCpuConfig cfg;cfg.origin={-2,-2,-2};cfg.nx=cfg.ny=cfg.nz=4;
        if(localSurfaceGi.initialize(gpu,cfg)){
            GiChunkedGeometryBuilder builder;
            builder.replace(1,{{{-8,-8,2},{8,-8,2},{8,8,2},0},
                               {{-8,-8,2},{8,8,2},{-8,8,2},0}},{{1,1,1}});
            AIVERSE_TEST_CHECK(localSurfaceGi.publishGeometry(
                std::make_shared<GiChunkedGeometrySnapshot>(builder.publish()),1));
            bool readyGi=false;
            const bool combined=gpu.maxFragmentTextureSlots()>=32;
            for(int i=0;i<90&&!readyGi;++i){
                const auto st=submit(true,false,2,combined,false,1);complete();
                readyGi=st.dynamicGiModelDraws==1&&(!combined||st.combinedModelDraws==1);
            }
            AIVERSE_TEST_CHECK(readyGi);
            renderer.clearDynamicGiOverlay();
        }else std::puts("SKIP local VSM indirect GI fixture: GI atlas unavailable");
        // A zero-initialized valid HDR IBL atlas is sufficient for ABI
        // routing; nonzero radiance/pixel equivalence is a separate gate.
        std::vector<uint16_t> black(size_t(130)*330*4,0);
        gfx::TextureDesc env;env.width=130;env.height=330;env.format=gfx::PixelFormat::RGBA16F;
        env.data=black.data();env.filter=gfx::Filter::Linear;
        localSurfaceEnvironment=gpu.createTexture(env);
        if(localSurfaceEnvironment.valid()){
            bool readyEnv=false;
            const bool combined=gpu.maxFragmentTextureSlots()>=32;
            for(int i=0;i<90&&!readyEnv;++i){
                const auto st=submit(true,false,2,combined,false,2);complete();
                readyEnv=st.environmentModelDraws==1&&(!combined||st.combinedModelDraws==1);
            }
            AIVERSE_TEST_CHECK(readyEnv);
            AIVERSE_TEST_CHECK(renderer.setModelEnvironment({}));
        }else std::puts("SKIP local VSM HDR IBL fixture: texture unavailable");
    }

    void certifiedPredeformedReceiver(){
        if(!modelVertexOverrideBackendSupported(gpu)){
            std::puts("SKIP VSM dedicated predeformed stream: backend unavailable");return;
        }
        MeshBuilder box;box.box({0,.5f,0},{.5f,1,.5f});
        Material mat;mat.doubleSided=true;
        predeformedModel=modelFromParts("vsm-predeformed-receiver",{{"box",&box,mat,mat4{}}});
        AIVERSE_TEST_CHECK(predeformedModel!=nullptr);
        predeformedModel->batching.autoLod=false;
        predeformedModel->batching.allowGeometryPool=false;   // a vertex override needs the model's own VB/IB (not a pool page)
        AIVERSE_TEST_CHECK(uploadModel(gpu,*predeformedModel,true));
        const auto count=uint32_t(predeformedModel->vertices.size());
        AIVERSE_TEST_CHECK(count!=0);
        for(size_t pose=0;pose<2;++pose){
            auto vertices=predeformedModel->vertices;
            for(auto& v:vertices)v.pos.x+=pose?.35f:.1f;
            // Vulkan certifies only immutable compute-authored streams (Storage buffers carry vertex usage,
            // VulkanDevice::computeVertexStreamReadable); Metal keeps its established Vertex buffer.
            gfx::BufferDesc bd;
            bd.type=gpu.info().backend==gfx::Backend::Vulkan?gfx::BufferType::Storage:gfx::BufferType::Vertex;
            bd.data=vertices.data();bd.size=vertices.size()*sizeof(ModelVertex);
            bd.label="VSM certified deformed vertex stream";
            predeformedBuffers[pose]=gpu.createBuffer(bd);
            AIVERSE_TEST_CHECK(predeformedBuffers[pose].valid());
        }
        renderer.lights.setQuality(LightQuality::High);
        auto submit=[&](size_t pose,bool certified,bool directional,bool local){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            renderer.beginScene(camera,W,H);
            AIVERSE_TEST_CHECK(modelVertexOverrideGpuReady(gpu,*predeformedModel,predeformedBuffers[pose],count));
            if(directional)AIVERSE_TEST_CHECK(renderer.requestSunVsmLighting(205,0,false,32));
            if(local)AIVERSE_TEST_CHECK(renderer.requestLocalVsmSurfaceLighting(205,0,1,32));
            PointLight spot;spot.key=951;spot.virtualShadowLifetime=1;
            spot.pos={0,6,0};spot.radius=16;spot.intensity=2;spot.makeSpot({0,-1,0},80);
            renderer.lights.add(spot);
            renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawStatic);
            ModelDraw draw;draw.model=predeformedModel.get();draw.world=mat4::translate({1,0,0});
            draw.persistentId=205;draw.vertexOverride=predeformedBuffers[pose];draw.vertexOverrideCount=count;
            draw.sunVsmSourceGeneration=1;draw.sunVsmVertexStreamRevision=certified?pose+1:0;
            draw.sunVsmVertexStreamLocalOffset=.4f;
            renderer.drawModel(draw);
            renderer.render(output,&prisma);
            const auto sun=renderer.sunVsmLightingStats();const auto ls=renderer.localVsmSurfaceStats();
            if(!certified)AIVERSE_TEST_CHECK(!sun.predeformedModelDraws&&!ls.predeformedModelDraws);
            renderer.resolvePrisma();gpu.endPass();
            AIVERSE_TEST_CHECK(gpu.gpuHealthy()&&renderer.modelError().empty());
            return (!directional||sun.predeformedModelDraws==1)&&(!local||ls.predeformedModelDraws==1);
        };
        const bool combined=gpu.maxFragmentTextureSlots()>=32;
        for(bool local:{false,true}){
            const bool directional=!local||combined;
            bool ready=false;
            for(int i=0;i<90&&!ready;++i){ready=submit(0,true,directional,local);complete();}
            AIVERSE_TEST_CHECK(ready);
            submit(1,true,directional,local);complete();
            submit(1,false,directional,local);complete();
        }
    }

    // Real sparse CSR gather and 60B packing, not a CPU-created substitute
    // vertex buffer. The same imported morph texture is an independent
    // raster reference: the override must suppress it even at a nonzero
    // legacy weight, while ordinary palette skinning runs exactly once.
    void certifiedCombinedVividReceiver(){
        if(!modelVertexOverrideBackendSupported(gpu)||!gpu.supportsCompute()||
           (gpu.info().backend==gfx::Backend::Vulkan&&
            (!gpu.supportsBufferPushConstantCompute(6)||!gpu.supportsStorageBufferCopy()))){
            std::puts("SKIP combined VIVID VSM: native compute geometry unavailable");return;
        }
        MeshBuilder box;box.box({0,.5f,0},{.5f,1,.5f});
        Material mat;mat.doubleSided=true;
        combinedVividModel=modelFromParts("vsm-vivid-palette",{{"box",&box,mat,mat4{}}});
        AIVERSE_TEST_CHECK(combinedVividModel!=nullptr);
        auto& m=*combinedVividModel;m.batching.autoLod=false;
        size_t node=0;while(node<m.nodes.size()&&m.nodes[node].mesh<0)++node;
        AIVERSE_TEST_CHECK(node<m.nodes.size());
        auto& mesh=m.meshes[size_t(m.nodes[node].mesh)];mesh.deformable=true;
        for(auto& p:mesh.primitives){
            p.jointPalette={0};p.morphTargets=1;
            p.morphDeltas.assign(size_t(p.vertexCount)*6,0.f);
            for(size_t v=0;v<p.vertexCount;++v)p.morphDeltas[v*6]=.5f;
        }
        for(auto& v:m.vertices){v.joints[0]=0;v.weights[0]=255;}
        const int joint=int(m.nodes.size());m.nodes.emplace_back();
        Skin skin;skin.joints={joint};skin.inverseBind={mat4{}};
        m.skins.push_back(std::move(skin));m.nodes[node].skin=0;
        m.finalize();AIVERSE_TEST_CHECK(uploadModel(gpu,m,true)&&m.morphTex.valid());
        vivid::MorphTargetInput target;target.name="jaw";
        for(uint32_t i=0;i<m.vertices.size();++i){
            vivid::MorphDelta d;d.vertex=i;d.position={.5f,0,0};target.deltas.push_back(d);
        }
        const auto library=vivid::SparseMorphLibrary::compile(m.vertices.size(),{target});
        const std::array<vivid::ShapeRoute,1> routes{{{vivid::Channel::JawOpen,"jaw",1.f}}};
        const auto mapping=vivid::FaceShapeBinding::compile(library,routes);
        AIVERSE_TEST_CHECK(combinedVividActor.initialize(gpu,m,library,m.vertices));
        renderer.lights.setQuality(LightQuality::High);
        const bool local=gpu.maxFragmentTextureSlots()>=32;
        struct Result {bool ready=false;SunVsmCasterPageStats pages{};uint64_t revision=0;};
        auto submit=[&](float weight,float bone,float legacyWeight,bool reference,bool request,bool certified,bool read,bool readDepth=false){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            vivid::FaceFrame face{};face.values[static_cast<size_t>(vivid::Channel::JawOpen)]=weight;
            AIVERSE_TEST_CHECK(combinedVividActor.dispatch(face,mapping));
            renderer.beginScene(camera,W,H);
            if(request){
                AIVERSE_TEST_CHECK(renderer.requestSunVsmLighting(209,0,false,32));
                if(local)AIVERSE_TEST_CHECK(renderer.requestLocalVsmSurfaceLighting(209,0,1,32));
            }
            PointLight spot;spot.key=954;spot.virtualShadowLifetime=1;
            spot.pos={0,6,0};spot.radius=16;spot.intensity=2;spot.makeSpot({0,-1,0},80);
            renderer.lights.add(spot);
            renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawNoCastShadow);
            ModelDraw fixed;fixed.model=model.get();fixed.world=mat4::translate({-1,0,0});
            fixed.flags=kDrawStatic;fixed.persistentId=210;renderer.drawModel(fixed);
            auto world=m.bindWorld;world[size_t(joint)]=mat4::translate({0,bone,0});
            std::vector<NodePose> pose(m.nodes.size());pose[node].w[0]=legacyWeight;
            ModelDraw d;d.model=&m;d.nodeWorld=&world;d.pose=&pose;
            d.world=mat4::translate({1,0,0});d.persistentId=209;
            SunVsmWorldBounds actorBounds;
            AIVERSE_TEST_CHECK(combinedVividActor.attachSunVsm(d,actorBounds)&&d.sunVsmSourceGeneration&&
                               d.sunVsmVertexStreamRevision&&d.sunVsmAnimationRevision);
            AIVERSE_TEST_CHECK(actorBounds.valid()&&d.sunVsmVertexStreamFrame==gpu.frameSerial()&&
                               d.sunVsmVertexStreamFence==gpu.gpuSubmissionFence());
            auto changedPose=world;
            AIVERSE_TEST_CHECK(!changedPose.empty());
            changedPose[0].m[12]+=100.f;
            ModelDraw changed=d;changed.nodeWorld=&changedPose;
            SunVsmWorldBounds rejectedBounds=actorBounds;
            AIVERSE_TEST_CHECK(!sunVsmVertexStreamFrameCurrent(gpu,changed,true));
            AIVERSE_TEST_CHECK(!sunVsmPredeformedActorDrawBounds(changed,gpu,rejectedBounds));
            ModelDraw stale=d;stale.vertexOverride={};stale.vertexOverrideCount=0;
            AIVERSE_TEST_CHECK(!combinedVividActor.attachSunVsm(stale,rejectedBounds));
            AIVERSE_TEST_CHECK(!stale.vertexOverride.valid()&&stale.vertexOverrideCount==0);
            SunVsmActorRoster actorRoster;
            AIVERSE_TEST_CHECK(actorRoster.begin({209},actorBounds)&&
                               actorRoster.consume(209,actorBounds)&&actorRoster.complete());
            const auto revision=d.sunVsmVertexStreamRevision;
            if(reference){
                // Independent ordinary shader morph + skin uses the same
                // exact translation and a stable conservative envelope.
                d.vertexOverride={};d.vertexOverrideCount=0;d.sunVsmVertexStreamRevision=0;
                d.sunVsmVertexStreamLocalOffset=0;d.sunVsmSourceGeneration=209;
                d.sunVsmVertexStreamFrame=d.sunVsmVertexStreamFence=0;
                d.sunVsmVertexStreamGeometryRevision=0;d.sunVsmVertexStreamSkinPose.reset();
                d.sunVsmAnimationRevision=1;
            }
            if(!certified){d.sunVsmSourceGeneration=0;d.sunVsmVertexStreamRevision=0;d.sunVsmAnimationRevision=0;}
            renderer.drawModel(d);
            renderer.render(output,&prisma);
            Result result;result.revision=revision;
            const auto sun=renderer.sunVsmLightingStats();const auto ls=renderer.localVsmSurfaceStats();
            if(request){
                const auto* owner=renderer.sunVsmCasterPages();AIVERSE_TEST_CHECK(owner!=nullptr);
                result.pages=owner->stats();
                if(!certified)AIVERSE_TEST_CHECK(!sun.admitted&&!sun.predeformedModelDraws&&
                    !ls.predeformedModelDraws&&!ls.animatedModelDraws);
                if(certified&&result.pages.roster.complete){
                    bool found=false;
                    for(const auto& record:owner->roster().draws())if(record.instance==209){
                        found=true;AIVERSE_TEST_CHECK(record.animation&&record.animation->skin&&
                            record.animation->morph==reference&&bool(record.vertexStreamRevision)==!reference);
                    }
                    AIVERSE_TEST_CHECK(found);
                }
                result.ready=certified&&result.pages.roster.complete&&result.pages.sampleBindingReady&&
                    result.pages.depth.pendingPages==0&&result.pages.depth.requestMisses==0&&
                    result.pages.depth.residentPages>0&&sun.animatedModelDraws==1&&
                    sun.predeformedModelDraws==size_t(!reference)&&
                    (!local||(ls.animatedModelDraws==1&&ls.predeformedModelDraws==size_t(!reference)));
            }
            renderer.resolvePrisma();gpu.endPass();
            if(read){
                image.clear();imageDone=imageFailed=false;
                AIVERSE_TEST_CHECK(gpu.readTextureAsync(output.colorTarget,{},[this](gfx::TextureReadbackResult r){
                    imageFailed=r.width!=W||r.height!=H||r.format!=gfx::PixelFormat::RGBA8||
                        r.pixels.size()!=size_t(W)*H*4;
                    if(!imageFailed)image=std::move(r.pixels);imageDone=true;
                }));
            }
            if(readDepth){
                AIVERSE_TEST_CHECK(result.ready);
                const auto binding=renderer.sunVsmCasterPages()->bindingForFrame(gpu.gpuSubmissionFence());
                AIVERSE_TEST_CHECK(binding.valid());
                capturedLayout=binding.layout;atlasDepth.clear();atlasReads=0;atlasFailed=false;
                for(auto& layer:atlasTable)layer.clear();
                AIVERSE_TEST_CHECK(gpu.readDepthTextureAsync(binding.atlas,[this](int w,int h,std::vector<uint8_t> bytes){
                    if(w!=capturedLayout.width()||h!=capturedLayout.height()||
                       bytes.size()!=size_t(w)*h*sizeof(float))atlasFailed=true;
                    else atlasDepth=std::move(bytes);
                    ++atlasReads;
                }));
                for(int l=0;l<kSunVsmLevels;++l){
                    gfx::TextureReadbackDesc req;req.arrayLayer=l;
                    AIVERSE_TEST_CHECK(gpu.readTextureAsync(binding.table,req,[this,l](gfx::TextureReadbackResult r){
                        if(r.width!=128||r.height!=128||r.format!=gfx::PixelFormat::RGBA8||
                           r.pixels.size()!=128u*128u*4u)atlasFailed=true;
                        else atlasTable[size_t(l)]=std::move(r.pixels);
                        ++atlasReads;
                    }));
                }
            }
            AIVERSE_TEST_CHECK(gpu.gpuHealthy()&&renderer.modelError().empty());return result;
        };
        auto settleCombined=[&](float weight,float bone,bool reference){
            for(int i=0;i<90;++i){
                auto s=submit(weight,bone,reference?weight:1.f,reference,true,true,false);complete();
                // The spot's local VSM fills its pages over several frames
                // (32 jobs a frame) after the sun converges; pixels change
                // until it stops rendering too.
                const auto* localPages=renderer.localVsmCasterPages();
                const bool localSettled=!local||(localPages&&localPages->stats().complete&&
                    localPages->stats().depth.pagesRendered==0&&localPages->stats().depth.pendingPages==0);
                if(s.ready&&s.pages.depth.pagesRendered==0&&localSettled)return s;
            }
            throw std::runtime_error("combined VIVID VSM did not converge");
        };
        auto pixels=[&](float weight,float bone,float legacy,bool reference,bool request,bool certified){
            const auto s=submit(weight,bone,legacy,reference,request,certified,true);complete();
            if(request&&certified)AIVERSE_TEST_CHECK(s.ready);
            for(int i=0;i<16&&!imageDone;++i){
                AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());gpu.endFrame();complete();
            }
            AIVERSE_TEST_CHECK(imageDone&&!imageFailed);return image;
        };
        // Compare by virtual page rather than physical allocation index.
        // Store only nonempty pages (at most the existing physical pool).
        using DepthPages=std::map<int,std::vector<float>>;
        auto depthPages=[&](bool reference){
            auto s=submit(.5f,.25f,reference?.5f:1.f,reference,true,true,false,true);complete();
            AIVERSE_TEST_CHECK(s.ready);
            for(int i=0;i<16&&atlasReads<kSunVsmLevels+1;++i){
                AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());gpu.endFrame();complete();
            }
            AIVERSE_TEST_CHECK(!atlasFailed&&atlasReads==kSunVsmLevels+1);
            DepthPages result;
            for(int l=0;l<kSunVsmLevels;++l)for(int p=0;p<128*128;++p){
                const auto* entry=atlasTable[size_t(l)].data()+size_t(p)*4;
                if(entry[3]<128||entry[2]!=0)continue;
                const auto rect=capturedLayout.pageRect(int(entry[0])+256*int(entry[1]));
                AIVERSE_TEST_CHECK(rect.w==128&&rect.h==128&&rect.x>=0&&rect.y>=0&&
                    rect.x+rect.w<=capturedLayout.width()&&rect.y+rect.h<=capturedLayout.height());
                std::vector<float> depth(size_t(rect.w)*rect.h);
                bool nonempty=false;
                for(int y=0;y<rect.h;++y){
                    std::memcpy(depth.data()+size_t(y)*rect.w,
                        atlasDepth.data()+(size_t(rect.y+y)*capturedLayout.width()+rect.x)*sizeof(float),
                        size_t(rect.w)*sizeof(float));
                }
                for(float d:depth){AIVERSE_TEST_CHECK(std::isfinite(d)&&d>=0&&d<=1);nonempty|=d<.999999f;}
                if(nonempty)result.emplace(l*128*128+p,std::move(depth));
            }
            atlasDepth.clear();AIVERSE_TEST_CHECK(!result.empty());return result;
        };
        const auto stable=settleCombined(.5f,.25f,false);
        const auto combinedDepth=depthPages(false);
        const auto combined=pixels(.5f,.25f,1.f,false,true,true);
        const auto unchanged=submit(.5f,.25f,0.f,false,true,true,false);complete();
        AIVERSE_TEST_CHECK(unchanged.ready&&unchanged.revision==stable.revision&&
                           unchanged.pages.roster.dirtyRegions==0);
        const auto noLegacy=pixels(.5f,.25f,0.f,false,true,true);
        AIVERSE_TEST_CHECK(combined==noLegacy);
        // Change only the palette: stream identity stays fixed, exact pose
        // changes must still dirty only the dynamic caster's old/new bounds.
        const auto moved=submit(.5f,.5f,1.f,false,true,true,false);complete();
        AIVERSE_TEST_CHECK(moved.revision==stable.revision&&moved.pages.roster.complete&&
            moved.pages.roster.dynamicDirtyRegions>0&&moved.pages.roster.staticDirtyRegions==0);
        const auto movedStable=settleCombined(.5f,.5f,false);
        const auto morph=submit(.75f,.5f,1.f,false,true,true,false);complete();
        AIVERSE_TEST_CHECK(morph.revision!=movedStable.revision&&morph.pages.roster.complete&&
            morph.pages.roster.dynamicDirtyRegions>0&&morph.pages.roster.staticDirtyRegions==0);
        settleCombined(.5f,.25f,true);
        const auto ordinaryShader=pixels(.5f,.25f,.5f,true,true,true);
        const auto referenceDepth=depthPages(true);
        // Same stabilized receiver demand and world-space pose. Require
        // actual occupied depth samples from both GPU routes, not just
        // matching draw counts. Small raster edge differences are tolerated.
        size_t compared=0,covered=0,errors=0;
        for(const auto& [key,depth]:combinedDepth){
            const auto it=referenceDepth.find(key);
            AIVERSE_TEST_CHECK(it!=referenceDepth.end()&&it->second.size()==depth.size());
            for(size_t i=0;i<depth.size();++i){
                if(depth[i]>=.999999f&&it->second[i]>=.999999f)continue;
                ++covered;
                if(std::abs(depth[i]-it->second[i])>2e-5f)++errors;
            }
            ++compared;
        }
        AIVERSE_TEST_CHECK(compared>0&&covered>0&&combinedDepth.size()==referenceDepth.size()&&
            errors<=std::max(size_t(4),covered/1000));
        AIVERSE_TEST_CHECK(ordinaryShader.size()==combined.size());
        for(size_t i=0;i<combined.size();++i)
            AIVERSE_TEST_CHECK(std::abs(int(combined[i])-int(ordinaryShader[i]))<=2);
        // Refusing either certificate leaves the normal rendering intact.
        const auto fallback=pixels(.5f,.25f,1.f,false,true,false);
        const auto baseline=pixels(.5f,.25f,1.f,false,false,false);
        AIVERSE_TEST_CHECK(fallback==baseline);
    }

    void certifiedShaderAnimationReceiver(){
        MeshBuilder box;box.box({0,.5f,0},{.5f,1,.5f});
        Material mat;mat.doubleSided=true;
        shaderAnimatedModel=modelFromParts("vsm-shader-animation",{{"box",&box,mat,mat4{}}});
        AIVERSE_TEST_CHECK(shaderAnimatedModel!=nullptr);
        auto& model=*shaderAnimatedModel;model.batching.autoLod=false;
        // Real original mesh with one-joint skin and one morph channel.
        // No predeformed override buffer is supplied.
        size_t meshNode=0;
        while(meshNode<model.nodes.size()&&model.nodes[meshNode].mesh<0)++meshNode;
        AIVERSE_TEST_CHECK(meshNode<model.nodes.size());
        const int meshIndex=model.nodes[meshNode].mesh;
        auto& mesh=model.meshes[size_t(meshIndex)];mesh.deformable=true;
        for(auto& prim:mesh.primitives){
            prim.jointPalette={0};prim.morphTargets=1;
            prim.morphDeltas.assign(size_t(prim.vertexCount)*6,0.f);
            for(size_t v=0;v<prim.vertexCount;++v)prim.morphDeltas[v*6+1]=.25f;
        }
        for(auto& v:model.vertices){v.joints[0]=0;v.weights[0]=255;}
        const int joint=int(model.nodes.size());model.nodes.emplace_back();
        Skin skin;skin.joints={joint};skin.inverseBind={mat4{}};
        model.skins.push_back(std::move(skin));model.nodes[meshNode].skin=0;
        model.finalize();
        AIVERSE_TEST_CHECK(uploadModel(gpu,model,true)&&model.morphTex.valid());
        // Bake an actual translated bone clip through the engine owner.
        AnimClip clip;clip.name="vsm-baked-translation";clip.duration=1.f;
        AnimChannel channel;channel.node=joint;channel.path=AnimChannel::Translation;
        channel.times={0,1};channel.values={0,0,0,.25f,0,0};
        clip.channels.push_back(std::move(channel));model.clips.push_back(std::move(clip));
        AIVERSE_TEST_CHECK(bakeAnimations(gpu,model,4.f,32));
        renderer.lights.setQuality(LightQuality::High);
        // Borrow the fixture's existing authored mask texture. Its owner
        // outlives these draws. Use the same PBR material for both passes.
        const int maskImage=int(model.images.size());
        auto& image=model.images.emplace_back();
        image.width=image.height=4;image.tex=maskTexture;image.borrowedTexture=true;
        auto cutout=model.materials;
        for(auto& material:cutout){
            material.alpha=AlphaMode::Mask;material.baseTex=maskImage;
            material.vertexColors=false;material.alphaCutoff=.5f;
        }
        size_t bakedPageBatches=0,localBakedPageBatches=0;
        auto submit=[&](float weight,bool certified,bool baked=false,bool masked=false,uint64_t alphaEpoch=1,bool crowd=false,bool mixed=false){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            renderer.beginScene(camera,W,H);
            const bool local=gpu.maxFragmentTextureSlots()>=32;
            AIVERSE_TEST_CHECK(renderer.requestSunVsmLighting(206,masked?alphaEpoch:0,false,32));
            if(local)AIVERSE_TEST_CHECK(renderer.requestLocalVsmSurfaceLighting(206,masked?alphaEpoch:0,1,32));
            PointLight spot;spot.key=952;spot.virtualShadowLifetime=1;
            spot.pos={0,6,0};spot.radius=16;spot.intensity=2;spot.makeSpot({0,-1,0},80);
            renderer.lights.add(spot);
            renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawStatic);
            auto world=model.bindWorld;world[size_t(joint)]=mat4::translate({weight*.25f,0,0});
            std::vector<NodePose> pose(model.nodes.size());pose[meshNode].w[0]=crowd?0.f:weight;
            BakedSample sample;sample.clipA=-1;sample.clipB=0;
            sample.timeB=weight;sample.loopB=false;sample.mix=weight;
            ModelDraw draw;draw.model=&model;draw.nodeWorld=&world;draw.pose=&pose;
            if(baked)draw.baked=&sample;
            if(masked)draw.materials=&cutout;
            draw.world=mat4::translate({1,0,0});draw.persistentId=206;
            draw.sunVsmSourceGeneration=1;draw.sunVsmAnimationRevision=certified?1:0;
            draw.sunVsmAnimationBoundsMin={-2,-2,-2};draw.sunVsmAnimationBoundsMax={2,3,2};
            renderer.drawModel(draw);
            if(crowd){
                auto second=draw;auto other=sample;other.timeB=1.f-weight;other.mix=1.f-weight;
                second.baked=&other;second.world=mat4::translate({-1,0,0});second.persistentId=208;
                if(mixed){second.sunVsmAnimationRevision=0;second.flags|=kDrawNoCastShadow;}
                renderer.drawModel(second);
            }
            renderer.render(output,&prisma);
            const auto stats=renderer.sunVsmLightingStats();
            const auto ls=renderer.localVsmSurfaceStats();
            if(crowd&&!mixed){
                bakedPageBatches+=renderer.sunVsmCasterPages()->stats().animationBatches.draws;
                if(local&&renderer.localVsmCasterPages())
                    localBakedPageBatches+=renderer.localVsmCasterPages()->stats().animationBatches.draws;
            }
            if(mixed)AIVERSE_TEST_CHECK(!stats.animatedInstancedDraws&&!ls.animatedInstancedDraws);
            if(!certified||(masked&&!alphaEpoch))AIVERSE_TEST_CHECK(!stats.animatedModelDraws&&!ls.animatedModelDraws);
            renderer.resolvePrisma();gpu.endPass();
            AIVERSE_TEST_CHECK(gpu.gpuHealthy()&&renderer.modelError().empty());
            return stats.animatedModelDraws==1&&(!local||ls.animatedModelDraws==1)&&
                (!baked||(stats.bakedModelDraws==1&&(!local||ls.bakedModelDraws==1)))&&
                (!masked||(stats.animatedMaskModelDraws==1&&(!local||ls.animatedMaskModelDraws==1)))&&
                (!crowd||(stats.animatedInstancedDraws==1&&stats.animatedInstanceMembers==2&&
                    (!local||(ls.animatedInstancedDraws==1&&ls.animatedInstanceMembers==2))));
        };
        for(bool baked:{false,true})for(bool masked:{false,true}){
            bool ready=false;
            for(int i=0;i<90&&!ready;++i){ready=submit(.25f,true,baked,masked);complete();}
            AIVERSE_TEST_CHECK(ready);
            submit(.75f,true,baked,masked);complete();
            if(masked){
                for(auto& material:cutout)material.alphaCutoff=.75f;
                submit(.75f,true,baked,true,2);complete();
                submit(.75f,true,baked,true,0);complete();
            }
            submit(.75f,false,baked,masked);complete();
        }
        renderer.setModelInstancingEnabled(true);
        for(bool masked:{false,true}){
            bool ready=false;
            for(int i=0;i<90&&!ready;++i){ready=submit(.25f,true,true,masked,1,true);complete();}
            AIVERSE_TEST_CHECK(ready);
            submit(.75f,true,true,masked,1,true);complete();
            submit(.75f,true,true,masked,1,true,true);complete();
        }
        AIVERSE_TEST_CHECK(bakedPageBatches>0);
        if(gpu.maxFragmentTextureSlots()>=32)AIVERSE_TEST_CHECK(localBakedPageBatches>0);
        renderer.setModelInstancingEnabled(false);
    }

    // Real Arbor/Flora prototype publication; no hand-authored ModelDraw
    // certificate and no second forest or wind solver.
    void finiteForestWindReceiver(){
        finiteWindForest=std::make_unique<terraweave::ArborForestAdapter>();
        auto& forest=*finiteWindForest;
        forest.enableHierarchicalWind();
        forest.configureHostRigidLod(true,true);
        forest.configureLumaImpostorCasters(true);
        forest.setImpostorFromNearModel(false);
        terraweave::TreeProfile profile;
        profile.speciesId=773;profile.primaryBranches=4;
        profile.minHeightCm=240;profile.maxHeightCm=260;
        profile.trunkRadiusCm=12;profile.leafRadiusCm=35;
        forest.addPrototype(profile,771);
        AIVERSE_TEST_CHECK(forest.uploadModels(gpu));
        terraweave::FoliageInstance first;first.key=1;first.speciesId=profile.speciesId;
        first.xCm=-100;first.scalePermille=1000;first.foliagePermille=1000;
        auto second=first;second.key=2;second.xCm=100;
        std::vector<terraweave::FloraBatch> high{{profile.speciesId,terraweave::TreeLOD::High,{first,second}}};
        auto medium=high;medium[0].lod=terraweave::TreeLOD::Medium;
        auto low=high;low[0].lod=terraweave::TreeLOD::Low;
        auto mixed=high;mixed[0].instances.resize(1);
        mixed.push_back({profile.speciesId,terraweave::TreeLOD::Low,{second}});
        auto impostor=high;impostor[0].lod=terraweave::TreeLOD::Impostor;
        auto mixedCard=high;mixedCard[0].instances.resize(1);
        mixedCard.push_back({profile.speciesId,terraweave::TreeLOD::Impostor,{second}});
        using terraweave::forestSunVsmOmittedBounds;
        terraweave::ForestSunVsmCoverage coverage;
        coverage.publication=1;
        coverage.occupied={
            {11,{{-8,-2,-8},{0,10,8}},{{profile.speciesId,first.key}}},
            {12,{{-8,-2,-8},{8,10,8}},{{profile.speciesId,second.key}}}};
        coverage.residentChunks={11,12};
        auto oneCard=impostor;oneCard[0].instances.resize(1);
        auto allBounds=forestSunVsmOmittedBounds(coverage,1,{},impostor);
        AIVERSE_TEST_CHECK(allBounds&&allBounds->empty());
        AIVERSE_TEST_CHECK(!forestSunVsmOmittedBounds(coverage,1,{},oneCard));
        AIVERSE_TEST_CHECK(!forestSunVsmOmittedBounds(coverage,2,{},impostor));
        AIVERSE_TEST_CHECK(!forestSunVsmOmittedBounds(coverage,1,{1,0,0},impostor));
        coverage.residentChunks={11};coverage.publication=2;
        auto omitted=forestSunVsmOmittedBounds(coverage,2,{},oneCard);
        AIVERSE_TEST_CHECK(omitted&&omitted->size()==1&&(*omitted)[0].lo.x==-8);
        AIVERSE_TEST_CHECK(!forestSunVsmOmittedBounds(coverage,2,{},impostor));
        auto duplicate=coverage;duplicate.occupied[1].placements[0]=duplicate.occupied[0].placements[0];
        AIVERSE_TEST_CHECK(!forestSunVsmOmittedBounds(duplicate,2,{},oneCard));
        auto unknown=coverage;unknown.residentChunks.push_back(99);
        AIVERSE_TEST_CHECK(!forestSunVsmOmittedBounds(unknown,2,{},oneCard));
        auto malformed=coverage;malformed.occupied[1].bounds.lo.x=9;
        AIVERSE_TEST_CHECK(!forestSunVsmOmittedBounds(malformed,2,{},oneCard));
        auto tooMany=coverage;tooMany.occupied.resize(terraweave::kForestSunVsmMaxChunks+1);
        AIVERSE_TEST_CHECK(!forestSunVsmOmittedBounds(tooMany,2,{},oneCard));
        auto repeated=oneCard;repeated[0].instances.push_back(first);
        AIVERSE_TEST_CHECK(!forestSunVsmOmittedBounds(coverage,2,{},repeated));
        auto wrongSpecies=oneCard;wrongSpecies[0].speciesId++;
        AIVERSE_TEST_CHECK(!forestSunVsmOmittedBounds(coverage,2,{},wrongSpecies));
        terraweave::ForestWindState wind;wind.xCmPerSec=100;wind.gustPermille=200;
        forest.setWind(wind);
        renderer.setSceneWind({});
        renderer.lights.setQuality(LightQuality::High);
        const bool local=gpu.maxFragmentTextureSlots()>=32;
        struct Result{SunVsmCasterPageStats pages{};bool ready=false;uint64_t generation=0,cardGeneration=0;
            size_t cards=0,canopy=0;std::array<float,40> cardUv{};std::array<float,16> cardWorld{};};
        auto submit=[&](uint64_t tick,bool completeAuthored,const std::vector<terraweave::FloraBatch>& batches,bool stale=false,uint64_t alphaEpoch=1,
                        const terraweave::ForestSunVsmCoverage* covered=nullptr,uint64_t publication=0){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            renderer.beginScene(camera,W,H);
            if(covered)AIVERSE_TEST_CHECK(renderer.setSunVsmSourceBounds({-100,-100,-100},{100,100,100}));
            AIVERSE_TEST_CHECK(renderer.requestSunVsmLighting(213,alphaEpoch,false,32));
            if(local)AIVERSE_TEST_CHECK(renderer.requestLocalVsmSurfaceLighting(213,alphaEpoch,1,32));
            PointLight spot;spot.key=956;spot.virtualShadowLifetime=1;
            spot.pos={0,6,0};spot.radius=16;spot.intensity=2;spot.makeSpot({0,-1,0},80);
            renderer.lights.add(spot);
            renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawNoCastShadow);
            ModelDraw fixed;fixed.model=model.get();fixed.world=mat4::translate({0,0,-2});
            fixed.flags=kDrawStatic;fixed.persistentId=214;renderer.drawModel(fixed);
            forest.setPresentationTick(tick);
            const bool admitted=covered?
                forest.submitSunVsmCovered(renderer,gpu,batches,{},*covered,publication):
                forest.submitSunVsmFinite(renderer,gpu,batches,{},completeAuthored);
            AIVERSE_TEST_CHECK(admitted==(completeAuthored&&!stale));
            renderer.render(output,&prisma);
            Result result;
            const auto* owner=renderer.sunVsmCasterPages();AIVERSE_TEST_CHECK(owner);
            result.pages=owner->stats();
            const auto sun=renderer.sunVsmLightingStats();const auto ls=renderer.localVsmSurfaceStats();
            if(admitted&&result.pages.roster.complete){
                size_t windy=0;
                std::map<uint64_t,std::vector<std::pair<uint32_t,uint32_t>>> expected;
                forest.forEachDraw(batches,{},[&](const ModelDraw& d){
                    const auto& node=d.model->nodes[0];
                    const int selected=d.lodLevel<0?node.mesh:hostRigidLodMesh(*d.model,node,d.lodLevel);
                    AIVERSE_TEST_CHECK(selected>=0);
                    const auto& mats=d.materials?*d.materials:d.model->materials;
                    for(const auto& p:d.model->meshes[size_t(selected)].primitives)
                        if(p.indexCount&&mats[size_t(p.material)].castShadow&&
                           (d.primitiveMaterialFilter<0||p.material==d.primitiveMaterialFilter))
                            expected[d.persistentId].emplace_back(p.firstIndex,p.indexCount);
                });
                const auto* cardModel=forest.billboardPrototype(profile.speciesId);
                // Vulkan pools small models into one shared VB: the static fixed caster (214) can share the
                // card's vertex buffer, so a card is a non-static roster draw on that buffer.
                for(const auto& r:owner->roster().draws())if((r.animation&&r.animation->windRig)||(r.vertex==cardModel->vb&&!r.staticCaster)){
                    auto i=expected.find(r.instance);AIVERSE_TEST_CHECK(i!=expected.end());
                    auto range=std::find(i->second.begin(),i->second.end(),std::make_pair(r.firstIndex,r.indexCount));
                    AIVERSE_TEST_CHECK(range!=i->second.end());i->second.erase(range);
                    ++windy;AIVERSE_TEST_CHECK(!r.staticCaster&&r.sourceGeneration);
                    if(r.vertex==cardModel->vb){
                        ++result.cards;AIVERSE_TEST_CHECK(r.alphaEpoch==alphaEpoch&&r.alphaBase.valid());
                        if(result.cardGeneration)AIVERSE_TEST_CHECK(result.cardGeneration==r.sourceGeneration);
                        result.cardGeneration=r.sourceGeneration;
                        if(r.animation){
                            AIVERSE_TEST_CHECK(r.animation->canopyWind&&!r.animation->windRig);
                            ++result.canopy;result.cardUv=r.alphaU2;result.cardWorld=r.world;
                        }
                    }else{
                        if(result.generation)AIVERSE_TEST_CHECK(result.generation==r.sourceGeneration);
                        result.generation=r.sourceGeneration;
                    }
                }
                for(const auto& [id,ranges]:expected){(void)id;AIVERSE_TEST_CHECK(ranges.empty());}
                AIVERSE_TEST_CHECK(windy>=2&&result.pages.roster.staticCasters==1);
            }
            result.ready=admitted&&result.pages.roster.complete&&result.pages.sampleBindingReady&&
                result.pages.depth.pendingPages==0&&result.pages.depth.requestMisses==0&&
                sun.windModelDraws>0&&(!local||ls.windModelDraws>0);
            if(!admitted||!alphaEpoch)AIVERSE_TEST_CHECK(!sun.admitted&&!sun.windModelDraws&&!ls.windModelDraws);
            renderer.resolvePrisma();gpu.endPass();
            AIVERSE_TEST_CHECK(gpu.gpuHealthy()&&renderer.modelError().empty());return result;
        };
        Result stable;
        for(int i=0;i<90;++i){
            stable=submit(1,true,high);complete();
            if(stable.ready&&stable.pages.depth.pagesRendered==0)break;
        }
        AIVERSE_TEST_CHECK(stable.ready&&stable.generation);
        const auto same=submit(1,true,high);complete();
        AIVERSE_TEST_CHECK(same.ready&&same.generation==stable.generation&&same.pages.roster.dirtyRegions==0);
        const auto moved=submit(13,true,high);complete();
        AIVERSE_TEST_CHECK(moved.pages.roster.complete&&moved.generation==stable.generation&&
            moved.pages.roster.dynamicDirtyRegions>0&&moved.pages.roster.staticDirtyRegions==0);
        const auto switched=submit(13,true,medium);complete();
        AIVERSE_TEST_CHECK(switched.pages.roster.complete&&switched.generation==stable.generation&&
            switched.pages.roster.dynamicDirtyRegions>0&&switched.pages.roster.staticDirtyRegions==0);
        const auto reduced=submit(13,true,low);complete();
        AIVERSE_TEST_CHECK(reduced.pages.roster.complete&&reduced.pages.roster.dynamicDirtyRegions>0);
        Result mixedStable;
        for(int i=0;i<90;++i){
            mixedStable=submit(13,true,mixed);complete();
            if(mixedStable.ready&&mixedStable.pages.depth.pagesRendered==0)break;
        }
        AIVERSE_TEST_CHECK(mixedStable.ready&&mixedStable.generation==stable.generation);
        const auto mixedAgain=submit(13,true,mixed);complete();
        AIVERSE_TEST_CHECK(mixedAgain.ready&&mixedAgain.pages.roster.dirtyRegions==0);
        auto settleCards=[&](const std::vector<terraweave::FloraBatch>& batches){
            Result stableCard;
            for(int i=0;i<90;++i){
                stableCard=submit(13,true,batches);complete();
                if(stableCard.ready&&stableCard.pages.depth.pagesRendered==0)break;
            }
            AIVERSE_TEST_CHECK(stableCard.ready&&stableCard.cardGeneration&&stableCard.cards&&stableCard.canopy);
            return stableCard;
        };
        const auto transition=submit(13,true,mixedCard);complete();
        AIVERSE_TEST_CHECK(transition.pages.roster.complete&&transition.pages.roster.dynamicDirtyRegions>0&&
            transition.pages.roster.staticDirtyRegions==0);
        const auto mixedCardStable=settleCards(mixedCard);
        AIVERSE_TEST_CHECK(mixedCardStable.cards==2&&mixedCardStable.canopy==1&&
            mixedCardStable.cardGeneration!=mixedCardStable.generation);
        const auto cardStable=settleCards(impostor);
        AIVERSE_TEST_CHECK(cardStable.cards==4&&cardStable.canopy==2&&
            cardStable.cardGeneration==mixedCardStable.cardGeneration);
        const auto cardSame=submit(13,true,impostor);complete();
        AIVERSE_TEST_CHECK(cardSame.ready&&cardSame.pages.roster.dirtyRegions==0);
        const float oldYaw=camera.yaw;camera.yaw+=1.5707963f;
        const auto turned=submit(13,true,impostor);complete();
        AIVERSE_TEST_CHECK(turned.pages.roster.complete&&turned.cardGeneration==cardStable.cardGeneration&&
            turned.cardWorld!=cardStable.cardWorld&&turned.cardUv!=cardStable.cardUv&&
            turned.pages.roster.dynamicDirtyRegions>0&&turned.pages.roster.staticDirtyRegions==0);
        camera.yaw=oldYaw;
        const auto missing=submit(13,true,oneCard,false,1,&coverage,2);complete();
        AIVERSE_TEST_CHECK(missing.pages.roster.complete&&missing.pages.roster.excludedSources==1);
        submit(13,false,oneCard,false,1,&coverage,3);complete(); // stale publication
        coverage.residentChunks={11,12};coverage.publication=3;
        submit(13,false,oneCard,false,1,&coverage,3);complete(); // resident but camera-thinned
        const auto restored=submit(13,true,impostor,false,1,&coverage,3);complete();
        AIVERSE_TEST_CHECK(restored.pages.roster.complete&&restored.pages.roster.excludedSources==0);
        submit(13,true,impostor,false,0);complete(); // missing alpha epoch
        submit(13,false,high);complete();
        forest.billboardPrototype(profile.speciesId)->markMaterialChanged();
        AIVERSE_TEST_CHECK(forest.uploadModels(gpu));
        submit(13,true,impostor,true);complete();
        // A CPU revision change without a new actual upload cannot refresh
        // the cached proof, even if uploadModels is called again.
        forest.prototype(profile.speciesId)->markMaterialChanged();
        AIVERSE_TEST_CHECK(forest.uploadModels(gpu));
        submit(13,true,high,true);complete();
    }

    // Real ForestScene owns both complete authored scatter and current
    // resident patch cache. No hand-authored occupancy or missing bounds.
    void finiteForestSceneOwner(bool asynchronous=false){
        terraweave::ForestSceneSettings settings;
        settings.asynchronous=asynchronous;
        settings.chunkSizeCm=400;settings.radiusChunks=0;settings.maxResidentChunks=1;
        settings.terrain.reliefCm=0;settings.biomes.variation=0;
        settings.scatter.spacingCm=200;settings.scatter.densityPermille=1000;
        settings.hierarchicalWind=true;settings.retainLumaCasterGeometry=true;
        settings.explicitRigidLod=true;settings.lumaImpostorCasters=true;
        auto& storage=asynchronous?finiteAsyncForestScene:finiteForestScene;
        storage=std::make_unique<terraweave::TerraWeaveForestScene>(settings);
        auto& forest=*storage;
        terraweave::TreeProfile profile;profile.speciesId=774;profile.primaryBranches=4;
        profile.minHeightCm=240;profile.maxHeightCm=260;profile.trunkRadiusCm=12;profile.leafRadiusCm=35;
        terraweave::FoliageSpecies species;species.id=profile.speciesId;
        species.biomeMask=~uint32_t(0);species.scaleMinPermille=species.scaleMaxPermille=1000;
        forest.addSpecies(profile,species,772);
        AIVERSE_TEST_CHECK(!forest.configureSunVsmFiniteDomain({{0,0},{0,0}}));
        AIVERSE_TEST_CHECK(!forest.configureSunVsmFiniteDomain({{std::numeric_limits<int64_t>::max(),0}}));
        AIVERSE_TEST_CHECK(forest.configureSunVsmFiniteDomain({{0,0},{1,0}}));
        AIVERSE_TEST_CHECK(forest.uploadModels(gpu));
        auto streamResident=[&](terraweave::ForestCameraCm observer){
            for(int i=0;i<500;++i){
                forest.streamAt(observer);
                if(forest.stats().chunks==1&&forest.stats().instances==4)return;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            AIVERSE_TEST_CHECK(false);
        };
        streamResident({200,200});
        renderer.setSceneWind({});
        auto submit=[&](bool admittedExpected,bool mutateAfterBounds=false){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            renderer.beginScene(camera,W,H);
            SunVsmEnvelopeBuilder forestEnvelope,envelope;
            AIVERSE_TEST_CHECK(envelope.append({{-20,-20,-20},{20,20,20}}));
            const bool bounded=forest.appendSunVsmFiniteBounds(forestEnvelope,gpu,renderer.sceneWind(),{},.05f);
            AIVERSE_TEST_CHECK(bounded==(admittedExpected||mutateAfterBounds));
            SunVsmWorldBounds bounds;
            if(bounded){
                AIVERSE_TEST_CHECK(forestEnvelope.finish(bounds)&&envelope.append(bounds));
                SunVsmWorldBounds full;
                AIVERSE_TEST_CHECK(envelope.finish(full));
                AIVERSE_TEST_CHECK(renderer.setSunVsmSourceBounds(full.lo,full.hi));
            }
            if(mutateAfterBounds)forest.setPresentationTick(forest.presentationTick()+1);
            AIVERSE_TEST_CHECK(renderer.requestSunVsmLighting(asynchronous?314:312,1,false,32));
            renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawNoCastShadow);
            ModelDraw fixed;fixed.model=model.get();fixed.world=mat4::translate({0,0,-2});
            fixed.flags=kDrawStatic;fixed.persistentId=313;renderer.drawModel(fixed);
            const bool admitted=forest.submitSunVsmFinite(renderer,gpu,{},.05f);
            AIVERSE_TEST_CHECK(admitted==admittedExpected);
            renderer.render(output,&prisma);
            const auto* pages=renderer.sunVsmCasterPages();AIVERSE_TEST_CHECK(pages);
            const auto stats=pages->stats().roster;
            AIVERSE_TEST_CHECK(stats.complete==admittedExpected);
            renderer.resolvePrisma();gpu.endPass();
            AIVERSE_TEST_CHECK(gpu.gpuHealthy()&&renderer.modelError().empty());
            return std::make_pair(bounds,stats.excludedSources);
        };
        const auto first=submit(true);complete();
        AIVERSE_TEST_CHECK(first.second==1);
        streamResident({600,200});
        const auto moved=submit(true);complete();
        AIVERSE_TEST_CHECK(moved.second==1&&sunVsmSamePoint(first.first.lo,moved.first.lo)&&
            sunVsmSamePoint(first.first.hi,moved.first.hi));
        terraweave::ForestWindState gentle;gentle.xCmPerSec=20;
        forest.setWind(gentle);forest.setPresentationTick(19);
        const auto windy=submit(true);complete();
        AIVERSE_TEST_CHECK(windy.second==1&&sunVsmSamePoint(first.first.lo,windy.first.lo)&&
            sunVsmSamePoint(first.first.hi,windy.first.hi));
        // A mutation between envelope and submission must not silently
        // rebuild a different snapshot behind the certified envelope.
        submit(false,true);complete();
        auto field=std::make_shared<terraweave::ForestWindField>();
        field->spacingCm=400;field->columns=2;field->rows=2;
        field->samples={{20,0,350},{-20,10,350},{0,-20,350},{10,20,350}};
        forest.setWindField(field);
        const auto spatial=submit(true);complete();
        AIVERSE_TEST_CHECK(spatial.second==1&&sunVsmSamePoint(first.first.lo,spatial.first.lo)&&
            sunVsmSamePoint(first.first.hi,spatial.first.hi));
        forest.streamAt({1000,200}); // outside explicit finite domain
        AIVERSE_TEST_CHECK(forest.stats().chunks==0);
        const auto omitted=submit(true);complete();
        AIVERSE_TEST_CHECK(omitted.second==2);
        // The global field maximum also covers unavailable cells and
        // macro blending even when the strongest node is off camera.
        auto strongField=std::make_shared<terraweave::ForestWindField>(*field);
        strongField->samples[0].xCmPerSec=5000;
        forest.setWindField(strongField);
        submit(false);complete();
        forest.setWindField({});
        terraweave::ForestWindState strong;strong.xCmPerSec=5000;
        forest.setWind(strong);
        streamResident({200,200});
        submit(false);complete();
        forest.setWind({});
        forest.invalidate();
        streamResident({200,200});
        submit(false);complete(); // stale authored catalog
        forest.invalidate();
        AIVERSE_TEST_CHECK(forest.refreshSunVsmFiniteDomain());
        streamResident({200,200});
        const auto restored=submit(true);complete();
        AIVERSE_TEST_CHECK(restored.second==1);
    }

    // Real hashed WorldScene asset stream. All authored terrain and
    // obstacles must be published before the independent forest residency
    // is eligible for partial-page exclusion.
    void finiteWorldForestOwner(bool partial=false){
        const std::string first=R"({"terrain":{"resolution":2,"heights":[0,0,0,0]}})";
        const std::string second=R"({"terrain":{"resolution":2,"heights":[1,1,1,1]}})";
        const auto digest=[](const std::string& bytes){
            const auto h=pack::sha256(bytes.data(),bytes.size());
            return pack::toHex(h.data(),h.size());
        };
        auto manifest=Json::parse(R"({"async":true,"cellSize":16,"maxResidentChunks":2,
            "maxResidentBytes":2097152,"maxStagingBytes":2097152,
            "chunks":[{"cell":[0,0,0],"file":"a.json","reservedBytes":524288},
                      {"cell":[1,0,0],"file":"b.json","reservedBytes":524288}],
            "terraweaveForest":{"hierarchicalWind":true,"retainLumaCasterGeometry":true,
                "explicitRigidLod":true,"lumaImpostorCasters":true,"asynchronous":false,
                "chunkSizeCm":400,"radiusChunks":0,"maxResidentChunks":1,
                "spacingCm":200,"densityPermille":1000,"reliefCm":0,
                "sunVsmFinite":{"cells":[[0,0],[4,0]],"maxLocalWindPermille":50},
                "species":[{"id":775,"branches":4,"minHeightCm":240,"maxHeightCm":260,
                            "trunkRadiusCm":12,"leafRadiusCm":35,"biomeMask":127}]
            }})");
        manifest.set("assets",Json::parse(std::string("{\"a.json\":\"")+digest(first)+
            "\",\"b.json\":\""+digest(second)+"\"}"));
        manifest.set("sunVsmPartialWorld",Json::fromBool(partial));
        auto reader=[first,second](const std::string& path,std::string& bytes){
            if(path=="a.json"){bytes=first;return true;}
            if(path=="b.json"){bytes=second;return true;}
            return false;
        };
        if(partial){
            // A missing distant asset must fail the independent catalogue,
            // not quietly become an empty omitted chunk.
            bool refused=false;
            try{
                world::WorldScene invalid(manifest,[&](const std::string& path,std::string& bytes){
                    if(path=="b.json"){bytes="corrupt";return true;}
                    return reader(path,bytes);
                });
            }catch(const JsonError&){refused=true;}
            AIVERSE_TEST_CHECK(refused);
        }
        auto& storage=partial?partialForestWorld:finiteForestWorld;
        storage=std::make_unique<world::WorldScene>(manifest,reader);
        auto& world=*storage;
        auto& forest=*world.forestScene();
        const Vec3 left{2_fx,{},2_fx},right{18_fx,{},2_fx};
        auto load=[&](Vec3 observer,int radius,size_t count){
            for(int i=0;i<500;++i){
                AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
                try{world.update(gpu,std::span<const Vec3>(&observer,1),radius);}
                catch(...){gpu.endFrame();throw;}
                gpu.endFrame();complete();
                if(world.status().ready==count)return;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            AIVERSE_TEST_CHECK(false);
        };
        renderer.setSceneWind({});
        auto submit=[&](bool expected,bool stale=false){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            renderer.beginScene(camera,W,H);
            SunVsmEnvelopeBuilder proof;
            const bool bounded=world.appendSunVsmResidentBounds(proof,{},16,gpu,renderer.sceneWind());
            AIVERSE_TEST_CHECK(bounded==(expected||stale));
            SunVsmWorldBounds bounds;
            if(bounded){
                AIVERSE_TEST_CHECK(proof.finish(bounds));
                AIVERSE_TEST_CHECK(renderer.setSunVsmSourceBounds(bounds.lo,bounds.hi));
            }
            if(stale)world.setVegetationPresentationTick(forest.presentationTick()+1);
            AIVERSE_TEST_CHECK(renderer.requestSunVsmLighting(partial?451:400+world.lumaAuthoredGeometryRevision(),1,false,32));
            world.draw(renderer,{},16);
            renderer.render(output,&prisma);
            const auto* pages=renderer.sunVsmCasterPages();AIVERSE_TEST_CHECK(pages);
            const auto stats=pages->stats().roster;
            AIVERSE_TEST_CHECK(stats.complete==expected);
            renderer.resolvePrisma();gpu.endPass();
            AIVERSE_TEST_CHECK(gpu.gpuHealthy()&&renderer.modelError().empty());
            return std::make_pair(bounds,stats.excludedSources);
        };
        load(left,0,1);
        AIVERSE_TEST_CHECK(world.sunVsmForestLandscapeReady()==partial);
        const auto firstPartial=submit(partial);complete();
        if(partial)AIVERSE_TEST_CHECK(firstPartial.second==2);
        const auto forestGeneration=forest.generationRevision();
        load(left,1,2);
        AIVERSE_TEST_CHECK(world.sunVsmForestLandscapeReady());
        AIVERSE_TEST_CHECK(!world.completeHybridAoCoverage(1024));
        SunVsmEnvelopeBuilder vertical;
        AIVERSE_TEST_CHECK(!world.appendSunVsmResidentBounds(vertical,{0,1,0},16,gpu,renderer.sceneWind()));
        const auto initial=submit(true);complete();
        AIVERSE_TEST_CHECK(initial.second==1);
        if(partial){
            AIVERSE_TEST_CHECK(forest.generationRevision()==forestGeneration&&
                sunVsmSamePoint(firstPartial.first.lo,initial.first.lo)&&
                sunVsmSamePoint(firstPartial.first.hi,initial.first.hi));
        }
        submit(false,true);complete(); // stale owner frame
        load(right,1,2); // authored terrain unchanged, forest residency changes
        AIVERSE_TEST_CHECK(world.sunVsmForestLandscapeReady());
        AIVERSE_TEST_CHECK(forest.stats().instances==4);
        for(const auto& batch:forest.visibleBatches())
            for(const auto& v:batch.instances)AIVERSE_TEST_CHECK(v.heightCm==100);
        const auto moved=submit(true);complete();
        AIVERSE_TEST_CHECK(moved.second==1&&sunVsmSamePoint(initial.first.lo,moved.first.lo)&&
            sunVsmSamePoint(initial.first.hi,moved.first.hi));
        load(right,0,1); // loss of an authored geometry source
        AIVERSE_TEST_CHECK(world.sunVsmForestLandscapeReady()==partial);
        const auto evicted=submit(partial);complete();
        if(partial){
            AIVERSE_TEST_CHECK(evicted.second==2&&forest.generationRevision()==forestGeneration&&
                sunVsmSamePoint(initial.first.lo,evicted.first.lo)&&
                sunVsmSamePoint(initial.first.hi,evicted.first.hi));
        }
        load(right,1,2);
        AIVERSE_TEST_CHECK(world.sunVsmForestLandscapeReady());
        const auto restored=submit(true);complete();
        AIVERSE_TEST_CHECK(restored.second==1&&sunVsmSamePoint(initial.first.lo,restored.first.lo)&&
            sunVsmSamePoint(initial.first.hi,restored.first.hi));
    }

    // The Studio clean preview uses this exact native model/epoch route,
    // with an explicit finite envelope and no alpha certificate.
    void opaquePreviewOwner(){
        SunVsmWorldBounds bounds;
        AIVERSE_TEST_CHECK(sunVsmOpaqueRigidPreviewBounds(*model,bounds));
        for(bool split:{false,true}){
            if(split&&gpu.maxFragmentTextureSlots()<=kSunVsmDynamicTableSlot)continue;
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            renderer.beginScene(camera,W,H);
            auto policy=renderer.modelRenderPolicyOverrides();
            policy.multiDraw=policy.gpuAuthored=policy.lod=false;
            Renderer3D::ScopedModelRenderPolicyOverride scoped(renderer,policy);
            AIVERSE_TEST_CHECK(renderer.setSunVsmSourceBounds(bounds.lo,bounds.hi));
            AIVERSE_TEST_CHECK(renderer.requestSunVsmLighting(split?510:509,0,split,32));
            ModelDraw draw;draw.model=model.get();draw.sunVsmStaticCaster=true;
            renderer.drawModel(draw);
            renderer.render(output,&prisma);
            const auto* pages=renderer.sunVsmCasterPages();AIVERSE_TEST_CHECK(pages);
            AIVERSE_TEST_CHECK(pages->stats().roster.complete&&pages->stats().roster.staticCasters>0);
            renderer.resolvePrisma();gpu.endPass();
            AIVERSE_TEST_CHECK(gpu.gpuHealthy()&&renderer.modelError().empty());
        }
        complete();
    }

    void certifiedWindReceiver(){
        MeshBuilder box;box.box({0,.5f,0},{.5f,1,.5f});
        Material mat;mat.doubleSided=true;mat.vertexColors=false;
        windModel=modelFromParts("vsm-wind-receiver",{{"box",&box,mat,mat4{}}});
        AIVERSE_TEST_CHECK(windModel!=nullptr);
        auto& model=*windModel;model.batching.autoLod=false;
        // The VSM wind certificate refuses shared geometry-pool pages (Vulkan pools small models; Metal did not).
        model.batching.allowGeometryPool=false;
        for(auto& v:model.vertices)v.color=0xff000000u; // node 0, no flutter
        AIVERSE_TEST_CHECK(uploadModel(gpu,model,true));
        wind::WindMaskLibrary masks;wind::WindRig rig;rig.nodes.emplace_back();
        rig.nodes[0].mask=masks.require("uniform");
        auto table=[&](const std::vector<uint8_t>& bytes,int width,int height){
            gfx::TextureDesc td;td.width=width;td.height=height;td.format=gfx::PixelFormat::RGBA8;
            td.filter=gfx::Filter::Nearest;td.data=bytes.data();
            const auto tex=gpu.createTexture(td);AIVERSE_TEST_CHECK(tex.valid());
            const int index=int(model.images.size());auto& img=model.images.emplace_back();
            img.width=width;img.height=height;img.tex=tex;return index;
        };
        std::vector<uint8_t> bytes;int width=0,height=0;
        wind::packWindRig(rig,bytes,width,height);const int rigImage=table(bytes,width,height);
        masks.packAtlas(bytes,width,height);const int masksImage=table(bytes,width,height);
        for(auto& material:model.materials){
            material.shaderGraph=wind::windRigGraph();
            material.graphTextures[0]=rigImage;material.graphTextures[1]=masksImage;
        }
        auto cutout=model.materials;
        for(auto& material:cutout){material.alpha=AlphaMode::Mask;material.alphaCutoff=.5f;}
        renderer.lights.setQuality(LightQuality::High);
        auto submit=[&](float seconds,bool certified,bool masked,bool crowd=false,bool mixed=false){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            renderer.beginScene(camera,W,H);
            const bool local=gpu.maxFragmentTextureSlots()>=32;
            AIVERSE_TEST_CHECK(renderer.requestSunVsmLighting(207,masked?1:0,false,32));
            if(local)AIVERSE_TEST_CHECK(renderer.requestLocalVsmSurfaceLighting(207,masked?1:0,1,32));
            renderer.setSceneWind({2,1,seconds,.3f,.035f});
            PointLight spot;spot.key=953;spot.virtualShadowLifetime=1;
            spot.pos={0,6,0};spot.radius=16;spot.intensity=2;spot.makeSpot({0,-1,0},80);
            renderer.lights.add(spot);
            renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawStatic);
            ModelDraw draw;draw.model=&model;draw.world=mat4::translate({1,0,0});draw.persistentId=207;
            if(masked)draw.materials=&cutout;
            draw.sunVsmSourceGeneration=1;draw.sunVsmAnimationRevision=certified?1:0;
            draw.sunVsmAnimationBoundsMin={-2,-2,-2};draw.sunVsmAnimationBoundsMax={2,3,2};
            renderer.drawModel(draw);
            if(crowd){
                auto second=draw;second.world=mat4::translate({-1,0,0});second.persistentId=209;
                renderer.setSceneWind({2,1,seconds+.5f,.3f,.035f});
                if(mixed){second.sunVsmAnimationRevision=0;second.flags|=kDrawNoCastShadow;}
                renderer.drawModel(second);
            }
            renderer.render(output,&prisma);
            const auto stats=renderer.sunVsmLightingStats();const auto ls=renderer.localVsmSurfaceStats();
            if(mixed)AIVERSE_TEST_CHECK(!stats.animatedInstancedDraws&&!ls.animatedInstancedDraws);
            if(!certified)AIVERSE_TEST_CHECK(!stats.windModelDraws&&!ls.windModelDraws);
            renderer.resolvePrisma();gpu.endPass();
            AIVERSE_TEST_CHECK(gpu.gpuHealthy()&&renderer.modelError().empty());
            return stats.windModelDraws==1&&(!local||ls.windModelDraws==1)&&
                (!crowd||(stats.animatedInstancedDraws==1&&stats.animatedInstanceMembers==2&&
                    (!local||(ls.animatedInstancedDraws==1&&ls.animatedInstanceMembers==2))));
        };
        for(bool masked:{false,true}){
            bool ready=false;
            for(int i=0;i<90&&!ready;++i){ready=submit(1,true,masked);complete();}
            AIVERSE_TEST_CHECK(ready);
            submit(2,true,masked);complete();
            submit(2,false,masked);complete();
        }
        renderer.setModelInstancingEnabled(true);
        for(bool masked:{false,true}){
            bool ready=false;
            for(int i=0;i<90&&!ready;++i){ready=submit(1,true,masked,true);complete();}
            AIVERSE_TEST_CHECK(ready);
            submit(2,true,masked,true);complete();
            submit(2,true,masked,true,true);complete();
        }
        renderer.setModelInstancingEnabled(false);
        renderer.setSceneWind({});
    }

    void sharedLocalCasterPages(){
        LumaWeaveRegistry sources;
        LumaLight lamp;lamp.key=(uint64_t(9)<<32)|7;lamp.kind=LumaLightKind::Spot;
        lamp.position={0,6,0};lamp.direction={0,-1,0};lamp.radius=16;
        lamp.cosOuter=.5f;lamp.cosInner=.8f;lamp.virtualShadowLifetime=1;
        lamp.shadowMode=ShadowVisibilityMode::Hybrid;
        sources.publish({lamp});
        LumaWeaveClusters clusters;clusters.rebuild(sources,{});
        const auto gpuPacket=packLumaSources(sources,clusters);
        auto bytes=std::make_shared<std::vector<uint8_t>>();
        std::vector<uint8_t> expectedBytes;
        bool queued=false;
        auto submit=[&](bool directional,float x,int jobs,bool refuse){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            renderer.beginScene(camera,W,H);
            const float3 lo{-12,-4,-12},hi{12,8,12};
            AIVERSE_TEST_CHECK(renderer.setSunVsmSourceBounds(lo,hi));
            if(directional){
                AIVERSE_TEST_CHECK(renderer.requestSunVsmLighting(17,0,false,jobs));
                AIVERSE_TEST_CHECK(!renderer.setSunVsmSourceBounds(lo,{13,8,12}));
                AIVERSE_TEST_CHECK(renderer.setSunVsmSourceBounds(lo,hi));
                AIVERSE_TEST_CHECK(!renderer.requestLocalVsmLumaCasterPages(sources,18,0,16,jobs,81));
            }
            AIVERSE_TEST_CHECK(renderer.requestLocalVsmLumaCasterPages(sources,17,0,16,jobs,81));
            AIVERSE_TEST_CHECK(!renderer.requestLocalVsmSurfaceLighting(17,0,16,jobs));
            AIVERSE_TEST_CHECK(renderer.lights.count()==0);
            renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawStatic);
            ModelDraw moving;moving.model=model.get();moving.persistentId=2;
            moving.world=mat4::translate({x,0,0});renderer.drawModel(moving);
            if(refuse)renderer.rejectSunVsmCasterSource();
            renderer.render(output,&prisma);
            const auto* local=renderer.localVsmCasterPages();
            AIVERSE_TEST_CHECK(local!=nullptr);
            const auto st=local->stats();
            AIVERSE_TEST_CHECK(!renderer.localVsmSurfaceStats().admitted&&renderer.lights.stats().localVsmMapDraws==0);
            const auto fence=gpu.gpuSubmissionFence();
            AIVERSE_TEST_CHECK(!local->bindingForFrame(fence+1).valid());
            AIVERSE_TEST_CHECK(st.sampleBindingReady==local->bindingForFrame(fence).valid());
            size_t spent=st.depth.frameFence==fence?st.depth.jobsScheduled:0;
            const auto* sun=renderer.sunVsmCasterPages();
            if(sun&&sun->stats().depth.frameFence==fence)spent+=sun->stats().depth.jobsScheduled;
            AIVERSE_TEST_CHECK(spent<=size_t(jobs));
            renderer.resolvePrisma();gpu.endPass();
            LumaVsmGpuPacket sidecar;
            const bool packed=renderer.buildLumaVsmGpuPacket(gpuPacket,81,sidecar);
            AIVERSE_TEST_CHECK(packed==st.sampleBindingReady);
            LumaVsmGpuPacket wrong;
            AIVERSE_TEST_CHECK(!renderer.buildLumaVsmGpuPacket(gpuPacket,82,wrong));
            if(packed&&!queued){
                AIVERSE_TEST_CHECK(localShadowUpload.publish(gpu,sidecar,gpuPacket,81));
                const auto binding=localShadowUpload.bindingForFrame(gpu,gpuPacket.sourceRevision,gpuPacket.clusterGeneration,81);
                AIVERSE_TEST_CHECK(binding.valid()&&binding.sourceCount==1&&binding.mapCount==1);
                AIVERSE_TEST_CHECK(!localShadowUpload.bindingForFrame(gpu,gpuPacket.sourceRevision,gpuPacket.clusterGeneration,82).valid());
                expectedBytes=sidecar.serialize();
                AIVERSE_TEST_CHECK(gpu.readBufferAsync(binding.sidecar,binding.bytes,[bytes](std::vector<uint8_t> value){*bytes=std::move(value);}));
                queued=true;
            }
            AIVERSE_TEST_CHECK(gpu.gpuHealthy()&&renderer.modelError().empty());
            return st;
        };
        bool ready=false;
        for(int i=0;i<60&&!ready;++i){
            const auto st=submit(false,1,16,false);complete();
            AIVERSE_TEST_CHECK(st.complete&&st.casters>=2&&st.depth.pagesFailed==0);
            ready=st.sampleBindingReady&&st.depth.residentPages>0;
        }
        AIVERSE_TEST_CHECK(ready&&queued);
        for(int i=0;i<16&&bytes->empty();++i){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());gpu.endFrame();complete();
        }
        AIVERSE_TEST_CHECK(*bytes==expectedBytes&&!expectedBytes.empty());
        AIVERSE_TEST_CHECK(localShadowUpload.shutdown());
        const auto both=submit(true,1,16,false);complete();
        AIVERSE_TEST_CHECK(both.complete&&both.depth.poolCapacity==kLocalVsmReferencePhysicalPages);
        const auto move=submit(true,2,0,false);complete();
        AIVERSE_TEST_CHECK(move.complete&&!move.fullInvalidation&&move.changedCasters>0&&
            move.depth.jobsScheduled==0);
        const auto rejected=submit(false,2,16,true);complete();
        AIVERSE_TEST_CHECK(!rejected.sampleBindingReady&&!rejected.complete);
    }
    // Real resident owner (ordinary or STRATA original) independently
    // enumerates the same complete cohort, including offscreen instances.
    void checkedResidentSceneReplay(bool expectCache,bool exactPackets=false){
        AIVERSE_TEST_CHECK(residentScene&&residentScene->instanceCount()==2);
        const SunVsmAudience primary{1,3,1,UINT32_MAX,0},secondary{1,4,1,UINT32_MAX,0};
        auto submit=[&](){
            renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawNoCastShadow);
            ModelDraw fixed;fixed.model=model.get();fixed.world=mat4::translate({-1,0,0});
            fixed.persistentId=1;fixed.flags=kDrawStatic;renderer.drawModel(fixed);
            ModelDraw moving;moving.model=model.get();moving.persistentId=2;
            moving.world=mat4::translate({2,0,0});renderer.drawModel(moving);
        };
        AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
        {
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            renderer.beginScene(camera,W,H);
            SunVsmEnvelopeBuilder proof;SunVsmWorldBounds envelope;
            AIVERSE_TEST_CHECK(proof.append({{-12,-4,-12},{12,8,12}})&&
                residentScene->appendSunVsmResidentBounds(proof,2)&&proof.finish(envelope));
            AIVERSE_TEST_CHECK(renderer.setSunVsmAudience(primary)&&
                renderer.setSunVsmSourceBounds(envelope.lo,envelope.hi)&&
                renderer.requestSunVsmLighting(1,0,false,32));
            submit();residentScene->draw(renderer);renderer.render(output,&prisma);
            AIVERSE_TEST_CHECK(renderer.sunVsmLightingStats().admitted);
            const auto lease=renderer.publishSunVsmForViews(82);
            AIVERSE_TEST_CHECK(!lease.expired());
            renderer.resolvePrisma();gpu.endPass();

            Camera shifted=camera;shifted.target.x+=.25f;
            renderer.beginScene(shifted,W,H);
            AIVERSE_TEST_CHECK(renderer.requestCheckedBorrowedSunVsmLighting(lease,secondary,82,1));
            submit();
            // A preflight refusal must not emit any owner colour packets.
            size_t refusedPackets=0;
            renderer.setModelPacketTap([&](const ModelDraw&){++refusedPackets;});
            const bool wrongCount=residentScene->submitCheckedSunVsmReplay(renderer,1);
            renderer.setModelPacketTap({});
            AIVERSE_TEST_CHECK(!wrongCount&&refusedPackets==0);
            renderer.render(output,&prisma);
            const auto refused=renderer.sunVsmLightingStats();
            AIVERSE_TEST_CHECK(refused.borrowCohortChecked&&!refused.borrowCohortMatched&&!refused.admitted);
            renderer.resolvePrisma();gpu.endPass();

            renderer.beginScene(shifted,W,H);
            AIVERSE_TEST_CHECK(renderer.requestCheckedBorrowedSunVsmLighting(lease,secondary,82,1));
            submit();
            size_t acceptedPackets=0,taggedPackets=0,cachedPackets=0;
            const auto cachedBefore=renderer.profile().cachedModels;
            renderer.setModelPacketTap([&](const ModelDraw& d){
                ++acceptedPackets;if(d.cameraSceneGeometryPacket)++taggedPackets;
                if(d.staticCache)++cachedPackets;
            });
            const bool replayed=residentScene->submitCheckedSunVsmReplay(renderer,2);
            renderer.setModelPacketTap({});
            AIVERSE_TEST_CHECK(replayed&&acceptedPackets==2&&taggedPackets==2);
            AIVERSE_TEST_CHECK(cachedPackets==(expectCache?2u:0u));
            AIVERSE_TEST_CHECK(renderer.profile().cachedModels-cachedBefore==(expectCache?2u:0u));
            renderer.render(output,&prisma);
            const auto accepted=renderer.sunVsmLightingStats();
            AIVERSE_TEST_CHECK(accepted.borrowCohortChecked&&accepted.borrowCohortMatched&&
                accepted.admitted&&accepted.borrowedPages&&accepted.modelDraws>0);
            const auto* owner=renderer.sunVsmCasterPages();
            AIVERSE_TEST_CHECK(owner&&owner->stats().depth.pagesRendered==0&&
                owner->stats().dynamicDepth.pagesRendered==0);
            renderer.resolvePrisma();gpu.endPass();
            AIVERSE_TEST_CHECK(gpu.gpuHealthy());
            if(exactPackets){
                renderer.beginScene(shifted,W,H);
                AIVERSE_TEST_CHECK(renderer.requestCheckedBorrowedSunVsmLighting(lease,secondary,82,1));
                submit();
                using Selection=GeometryScene::SunVsmResidentSelection;
                const auto pendingBefore=residentScene->pendingCheckedSunVsmResidentPackets();
                AIVERSE_TEST_CHECK(!residentScene->submitCheckedSunVsmResidentReplay(renderer,2,secondary.view,
                    Selection::PreferCoarseDirectional,0.f)&&
                    !residentScene->submitCheckedSunVsmResidentReplay(renderer,2,secondary.view,
                        Selection::PreferCoarseDirectional,65.f)&&
                    residentScene->pendingCheckedSunVsmResidentPackets()==pendingBefore);
                AIVERSE_TEST_CHECK(residentScene->submitCheckedSunVsmResidentReplay(renderer,2,secondary.view));
                const auto exactOwner=residentScene->sunVsmResidentReplayStats();
                AIVERSE_TEST_CHECK(exactOwner.exactPackets==2&&!exactOwner.coarsePackets&&!exactOwner.originalFallbacks);
                AIVERSE_TEST_CHECK(residentScene->pendingCheckedSunVsmResidentPackets()==2);
                AIVERSE_TEST_CHECK(!residentScene->finishCheckedSunVsmResidentReplay(renderer));
                renderer.render(output,&prisma);
                const auto& exact=renderer.sunVsmLightingStats();
                AIVERSE_TEST_CHECK(exact.admitted&&exact.borrowCohortMatched&&exact.residentStrataModelDraws>0);
                AIVERSE_TEST_CHECK(owner->stats().depth.pagesRendered==0);
                renderer.resolvePrisma();gpu.endPass();
                AIVERSE_TEST_CHECK(residentScene->finishCheckedSunVsmResidentReplay(renderer));
                const auto published=lease.lock();
                AIVERSE_TEST_CHECK(published&&published->readable(gpu,secondary,82,1));
                // A later camera must still match and borrow the same
                // publication after the previous packet CPU roots detach.
                const SunVsmAudience third{1,5,1,UINT32_MAX,0};
                renderer.beginScene(shifted,W,H);
                AIVERSE_TEST_CHECK(renderer.requestCheckedBorrowedSunVsmLighting(lease,third,82,1));
                submit();
                AIVERSE_TEST_CHECK(residentScene->submitCheckedSunVsmResidentReplay(renderer,2,third.view));
                renderer.render(output,&prisma);
                const auto& next=renderer.sunVsmLightingStats();
                AIVERSE_TEST_CHECK(next.admitted&&next.borrowCohortMatched&&next.residentStrataModelDraws>0);
                AIVERSE_TEST_CHECK(owner->stats().depth.pagesRendered==0);
                renderer.resolvePrisma();gpu.endPass();
                AIVERSE_TEST_CHECK(residentScene->finishCheckedSunVsmResidentReplay(renderer));
                AIVERSE_TEST_CHECK(published->readable(gpu,third,82,1));

                // Explicit coarse preference uses the same bounded owner.
                // This cooked asset need not have a certified reduced cut;
                // either exact or full original must cover every refusal.
                const SunVsmAudience fourth{1,6,1,UINT32_MAX,0};
                renderer.beginScene(shifted,W,H);
                AIVERSE_TEST_CHECK(renderer.requestCheckedBorrowedSunVsmLighting(lease,fourth,82,1));
                submit();
                AIVERSE_TEST_CHECK(residentScene->submitCheckedSunVsmResidentReplay(renderer,2,fourth.view,
                    Selection::PreferCoarseDirectional,16.f));
                const auto chosen=residentScene->sunVsmResidentReplayStats();
                AIVERSE_TEST_CHECK(chosen.coarsePackets+chosen.exactPackets+chosen.originalFallbacks==2&&
                    chosen.coarsePackets+chosen.coarseRefusals==2);
                if(chosen.coarsePackets)AIVERSE_TEST_CHECK(chosen.coarseSelectedTriangles<chosen.coarseOriginalTriangles);
                if(chosen.coarsePackets+chosen.exactPackets)
                    AIVERSE_TEST_CHECK(!residentScene->finishCheckedSunVsmResidentReplay(renderer));
                renderer.render(output,&prisma);
                const auto& coarseOwner=renderer.sunVsmLightingStats();
                AIVERSE_TEST_CHECK(coarseOwner.admitted&&coarseOwner.borrowCohortMatched&&owner->stats().depth.pagesRendered==0);
                renderer.resolvePrisma();gpu.endPass();
                AIVERSE_TEST_CHECK(residentScene->finishCheckedSunVsmResidentReplay(renderer));
                AIVERSE_TEST_CHECK(published->readable(gpu,fourth,82,1));
            }
        }
        complete();
        if(exactPackets){
            AIVERSE_TEST_CHECK(residentScene->collectRetired(gpu));
            AIVERSE_TEST_CHECK(residentScene->pendingCheckedSunVsmResidentPackets()==0);
        }
    }
    void residentSources(){
        MeshBuilder box;box.box({0,.5f,0},{.5f,1,.5f});
        Material material;material.doubleSided=true;
        std::map<std::string,std::unique_ptr<Model>> sources;
        auto source=modelFromParts("vsm-resident",{{"box",&box,material,mat4{}}});
        AIVERSE_TEST_CHECK(source!=nullptr);source->batching.autoLod=false;
        sources.emplace("vsm-resident",std::move(source));
        residentScene=std::make_unique<GeometryScene>();
        residentScene->loadPrepared(gpu,Json::parse(R"({"version":1,"instances":[
            {"id":"near","model":"vsm-resident","position":[0,0,1]},
            {"id":"offscreen","model":"vsm-resident","position":[24,0,0]}]})"),std::move(sources));
        SunVsmEnvelopeBuilder mismatch;
        AIVERSE_TEST_CHECK(!residentScene->appendSunVsmResidentBounds(mismatch,1));
        const auto base=settle(2);
        bool ready=false;
        for(int i=0;i<60;++i){
            const auto stats=frame(2,false,false,true,false,0,false,false,32,true);complete();
            AIVERSE_TEST_CHECK(stats.roster.complete&&stats.roster.staticCasters==base.roster.staticCasters+2);
            AIVERSE_TEST_CHECK(residentScene->stats().submitted==2&&residentScene->stats().sunVsmOriginalInstances==2);
            if(stats.sampleBindingReady&&stats.depth.requests>0&&stats.depth.pendingPages==0&&
               stats.depth.requestMisses==0){ready=true;break;}
        }
        AIVERSE_TEST_CHECK(ready);
        checkedResidentSceneReplay(true);
        const auto refusal=frame(2,false,false,true,false,0,false,false,32,true,true);complete();
        AIVERSE_TEST_CHECK(!refusal.roster.complete&&!refusal.sampleBindingReady&&
            refusal.roster.refusal==SunVsmCasterRefusal::Incomplete&&refusal.depth.residentPages==0&&
            !renderer.sunVsmLightingStats().admitted);
        const auto recovery=frame(2,false,false,true,false,0,false,false,32,true);complete();
        AIVERSE_TEST_CHECK(recovery.roster.complete&&recovery.roster.fullInvalidation);
        settle(2);
    }
#if defined(AIVERSE_SUN_VSM_TEST_STRATA)
    void exactStrataReceiver(){
        // A manually staged, exact rigid leaf frontier. Keep all resources
        // as fixture members until native idle and renderer shutdown.
        exactStrataModel=std::make_unique<Model>();
        auto& m=*exactStrataModel;m.path="vsm-exact-resident-receiver";
        m.batching.autoLod=false;m.vertices.resize(5);
        for(size_t i=0;i<4;++i){
            auto& v=m.vertices[i];v.pos={(i&1)?1.f:-1.f,(i&2)?2.f:0.f,0.f};
            v.nrm={0,0,1};v.uv={(i&1)?1.f:0.f,(i&2)?1.f:0.f};
        }
        auto& centre=m.vertices[4];centre.pos={0,1,0};centre.nrm={0,0,1};centre.uv={.5f,.5f};
        m.indices={0,1,4,1,3,4,3,2,4,2,0,4};
        m.materials.emplace_back();m.materials[0].doubleSided=true;
        Primitive p{};p.material=0;p.indexCount=12;p.vertexCount=5;
        p.boundsMin={-1,0,0};p.boundsMax={1,2,0};
        MeshDef mesh;mesh.boundsMin=p.boundsMin;mesh.boundsMax=p.boundsMax;
        mesh.primitives.push_back(p);m.meshes.push_back(std::move(mesh));
        Node node;node.mesh=0;m.nodes.push_back(node);m.finalize();
        strata::prepareStrataOnlySource(m);
        AIVERSE_TEST_CHECK(m.nodes.size()==1&&m.nodes[0].mesh==0&&m.meshes[0].primitives.size()==1);
        const auto& original=m.meshes[0].primitives[0];
        AIVERSE_TEST_CHECK(original.indexCount==12&&original.vertexCount==5&&
            original.firstIndex<=m.indices.size()&&original.indexCount<=m.indices.size()-original.firstIndex);
        strata::ModelPrimitiveAsset part{};
        part.mesh=0;part.primitive=0;part.material=uint32_t(original.material);
        auto& g=part.geometry;
        // One two-triangle parent over the four exact oriented leaves.
        // Resolve corners by their prepared positions, not index order.
        const auto* idx=m.indices.data()+original.firstIndex;
        std::array<uint32_t,4> corners{UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX};
        for(size_t n=0;n<12;++n){
            AIVERSE_TEST_CHECK(idx[n]<m.vertices.size());
            const auto v=m.vertices[idx[n]].pos;
            if((v.x==-1.f||v.x==1.f)&&(v.y==0.f||v.y==2.f)&&v.z==0.f)
                corners[(v.x==1.f?1u:0u)|(v.y==2.f?2u:0u)]=idx[n];
        }
        for(const auto corner:corners)AIVERSE_TEST_CHECK(corner!=UINT32_MAX);
        g.indices={corners[0],corners[1],corners[2],corners[1],corners[3],corners[2]};
        g.indices.insert(g.indices.end(),idx,idx+12);
        g.roots={0};g.nodes.resize(3);g.bounds.resize(3);
        g.nodes[0].firstChild=1;g.nodes[0].childCount=2;g.nodes[0].geometricError=.25f;
        g.nodes[0].indexCount=6;
        g.nodes[1].firstIndex=6;g.nodes[1].indexCount=6;
        g.nodes[2].firstIndex=12;g.nodes[2].indexCount=6;
        for(size_t n=0;n<3;++n){
            g.nodes[n].resident=true;g.nodes[n].materialGroup=part.material;
            g.bounds[n]={{-1,0,-.01f},{1,2,.01f}};
        }
        exactStrataAsset.primitives.push_back(std::move(part));
        exactStrataSource.prepareSunVsmLeafProof(m,exactStrataAsset);
        AIVERSE_TEST_CHECK(uploadModel(gpu,m,true));
        std::string error;AIVERSE_TEST_CHECK(exactStrataSource.stage(gpu,m,exactStrataAsset,&error));
        const auto world=mat4::translate({0,0,1});
        const SunVsmAudience primary{1,3,1,UINT32_MAX,0},secondary{1,4,1,UINT32_MAX,0};
        const auto ground=[&](){renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawNoCastShadow);};
        const auto originalDraw=[&](){
            ModelDraw draw;draw.model=&m;draw.world=world;
            draw.flags=kDrawStatic;draw.sunVsmStaticCaster=true;renderer.drawModel(draw);
        };
        bool ready=false;
        for(int i=0;i<50&&!ready;++i){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            {
                struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
                renderer.beginScene(camera,W,H);
                AIVERSE_TEST_CHECK(renderer.setSunVsmAudience(primary)&&renderer.requestSunVsmLighting(602,0,false,32));
                ground();originalDraw();renderer.render(output,&prisma);
                const auto* owner=renderer.sunVsmCasterPages();AIVERSE_TEST_CHECK(owner);
                const auto& st=owner->stats();
                ready=renderer.sunVsmLightingStats().admitted&&renderer.sunVsmLightingStats().modelDraws>0&&
                    st.depth.pendingPages==0&&st.depth.requestMisses==0;
                renderer.resolvePrisma();gpu.endPass();
            }
            complete();
        }
        AIVERSE_TEST_CHECK(ready);
        struct Capture{std::vector<uint8_t> pixels;bool done=false,failed=false;};
        auto primaryPixels=std::make_shared<Capture>(),aliasPixels=std::make_shared<Capture>(),
            refusedPixels=std::make_shared<Capture>(),ordinaryPixels=std::make_shared<Capture>(),
            coarsePixels=std::make_shared<Capture>(),coarseVirtualPixels=std::make_shared<Capture>();
        uint32_t coarseShadowTriangles=0,ordinaryShadowTriangles=0;
        auto coarseDepth=std::make_shared<Capture>(),ordinaryDepth=std::make_shared<Capture>();
        auto readShadowDepth=[&](const std::shared_ptr<Capture>& dst){
            const int size=renderer.shadowMapSize();
            AIVERSE_TEST_CHECK(renderer.requestSunShadowDepthReadback(
                [dst,size](int w,int h,std::vector<uint8_t> bytes){
                    dst->failed=w!=size||h!=size||bytes.size()!=size_t(size)*size*sizeof(float);
                    if(!dst->failed)dst->pixels=std::move(bytes);
                    dst->done=true;
                }));
        };
        auto finish=[&](const std::shared_ptr<Capture>& dst){
            renderer.resolvePrisma();gpu.endPass();
            AIVERSE_TEST_CHECK(gpu.readTextureAsync(output.colorTarget,{},[dst](gfx::TextureReadbackResult r){
                dst->failed=r.width!=W||r.height!=H||r.format!=gfx::PixelFormat::RGBA8||
                    r.pixels.size()!=size_t(W)*H*4;
                if(!dst->failed)dst->pixels=std::move(r.pixels);
                dst->done=true;
            }));
        };
        AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
        {
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            renderer.beginScene(camera,W,H);
            AIVERSE_TEST_CHECK(renderer.setSunVsmAudience(primary)&&renderer.requestSunVsmLighting(602,0,false,32));
            ground();originalDraw();renderer.render(output,&prisma);
            AIVERSE_TEST_CHECK(renderer.sunVsmLightingStats().admitted);
            const auto lease=renderer.publishSunVsmForViews(603);
            AIVERSE_TEST_CHECK(!lease.expired());finish(primaryPixels);
            auto checked=[&](bool refuse,const std::shared_ptr<Capture>& dst){
                renderer.beginScene(camera,W,H);
                AIVERSE_TEST_CHECK(renderer.requestCheckedBorrowedSunVsmLighting(lease,secondary,603,602));
                ground();
                const std::vector<strata::PortablePassView> views{{renderer.viewProj(),W,H,renderer.clipDepthZeroToOne(),1.f}};
                auto coarse=exactStrataSource.prepareResidentViewPacket(secondary.view,world,views,false,&error);
                AIVERSE_TEST_CHECK(coarse&&!renderer.submitCheckedSunVsmResidentPacket(*coarse,m,world));
                auto packet=exactStrataSource.prepareResidentViewPacket(secondary.view,world,views,true,&error);
                AIVERSE_TEST_CHECK(packet&&packet->matchesExactReceiver(gpu,m,secondary.view,world,
                    renderer.viewProj(),W,H,renderer.clipDepthZeroToOne()));
                exactStrataPackets.push_back(std::move(packet));
                AIVERSE_TEST_CHECK(!renderer.submitCheckedSunVsmResidentPacket(*exactStrataPackets.back(),m,mat4{}));
                AIVERSE_TEST_CHECK(renderer.submitCheckedSunVsmResidentPacket(*exactStrataPackets.back(),m,world));
                if(refuse)renderer.rejectSunVsmCasterSource();
                renderer.render(output,&prisma);
                const auto& st=renderer.sunVsmLightingStats();
                AIVERSE_TEST_CHECK(st.borrowCohortChecked&&st.borrowCohortMatched==!refuse&&st.admitted==!refuse);
                AIVERSE_TEST_CHECK(refuse?st.residentStrataModelDraws==0:st.residentStrataModelDraws>0);
                const auto* owner=renderer.sunVsmCasterPages();
                AIVERSE_TEST_CHECK(owner&&owner->stats().depth.pagesRendered==0);
                finish(dst);
            };
            checked(false,aliasPixels);
            auto checkedCoarse=[&](bool refuse,SunVsmCoarseReceiverMode mode){
                renderer.beginScene(camera,W,H);
                AIVERSE_TEST_CHECK(renderer.requestCheckedBorrowedSunVsmLighting(lease,secondary,603,602));
                ground();
                const std::vector<strata::PortablePassView> coarseViews{{renderer.viewProj(),W,H,renderer.clipDepthZeroToOne(),10000.f}};
                auto coarse=exactStrataSource.prepareResidentViewPacket(secondary.view,world,coarseViews,false,&error);
                AIVERSE_TEST_CHECK(coarse&&coarse->matchesCoarseReceiver(gpu,m,secondary.view,world,
                    renderer.viewProj(),W,H,renderer.clipDepthZeroToOne()));
                AIVERSE_TEST_CHECK(coarse->originalTriangles()==4&&coarse->selectedTriangles()==2);
                exactStrataPackets.push_back(std::move(coarse));
                const auto& coarsePacket=*exactStrataPackets.back();
                renderer.trackModelSubmissions(&m,&coarsePacket.model());
                AIVERSE_TEST_CHECK(!renderer.submitDiagnosticSunVsmCoarseResidentPacket(coarsePacket,m,mat4{}));
                AIVERSE_TEST_CHECK(!renderer.submitDiagnosticSunVsmCoarseResidentPacket(coarsePacket,m,world,1,
                    static_cast<SunVsmCoarseReceiverMode>(255)));
                AIVERSE_TEST_CHECK(renderer.submitDiagnosticSunVsmCoarseResidentPacket(coarsePacket,m,world,1,mode));
                // Compare the unmodified original cohort independently of
                // the selected receiver. Also exercise explicit refusal.
                if(refuse)renderer.rejectSunVsmCasterSource();
                renderer.render(output,&prisma);
                const auto splitOriginal=renderer.modelSubmissionProvenance(m);
                const auto splitCoarse=renderer.modelSubmissionProvenance(coarsePacket.model());
                AIVERSE_TEST_CHECK(splitOriginal.mainPassEncoded&&!splitOriginal.truncated&&splitOriginal.commands.empty());
                AIVERSE_TEST_CHECK(splitCoarse.mainPassEncoded&&!splitCoarse.truncated&&splitCoarse.commands.size()==1&&
                    splitCoarse.commands[0].phase==1&&splitCoarse.commands[0].source.indexCount==6);
                const auto& st=renderer.sunVsmLightingStats();
                AIVERSE_TEST_CHECK(st.borrowCohortChecked&&st.borrowCohortMatched==!refuse&&st.admitted==!refuse&&
                    st.residentStrataModelDraws==0);
                const bool virtualExpected=!refuse&&mode==SunVsmCoarseReceiverMode::DiagnosticDirectional;
                AIVERSE_TEST_CHECK(st.coarseResidentVirtualDraws==(virtualExpected?1u:0u)&&
                    st.coarseResidentConventionalDraws==(virtualExpected?0u:1u));
                using Pass=SunVsmResidentRasterPass;
                const auto& raster=renderer.modelStats().sunVsmResidentRaster;
                AIVERSE_TEST_CHECK(!raster.checkedDrawFailures&&!raster.unexpectedPasses&&
                    raster.originalTriangles[size_t(Pass::Camera)]==0&&
                    raster.receiverTriangles[size_t(Pass::Camera)]==2&&
                    raster.originalTriangles[size_t(Pass::SunNear)]==4);
                for(size_t n=0;n<raster.kPasses;++n)
                    if(n!=size_t(Pass::Camera))AIVERSE_TEST_CHECK(raster.receiverTriangles[n]==0);
                const auto* owner=renderer.sunVsmCasterPages();
                AIVERSE_TEST_CHECK(owner&&owner->stats().depth.pagesRendered==0);
                if(refuse){
                    coarseShadowTriangles=renderer.profile().triangles[0];
                    finish(coarsePixels);
                    readShadowDepth(coarseDepth);
                }else if(virtualExpected)finish(coarseVirtualPixels);
                else{renderer.resolvePrisma();gpu.endPass();}
            };
            checkedCoarse(false,SunVsmCoarseReceiverMode::Conventional);
            checkedCoarse(false,SunVsmCoarseReceiverMode::DiagnosticDirectional);
            checked(true,refusedPixels);
            checkedCoarse(true,SunVsmCoarseReceiverMode::DiagnosticDirectional);
            renderer.beginScene(camera,W,H);ground();renderer.trackModelSubmissions(&m);originalDraw();
            renderer.render(output,&prisma);
            const auto baseline=renderer.modelSubmissionProvenance(m);
            AIVERSE_TEST_CHECK(baseline.mainPassEncoded&&!baseline.truncated&&baseline.commands.size()==1&&
                baseline.commands[0].source.indexCount==12);
            ordinaryShadowTriangles=renderer.profile().triangles[0];
            AIVERSE_TEST_CHECK(ordinaryShadowTriangles>=4&&coarseShadowTriangles==ordinaryShadowTriangles);
            finish(ordinaryPixels);
            readShadowDepth(ordinaryDepth);
        }
        complete();
        const auto done=[&](){return primaryPixels->done&&aliasPixels->done&&refusedPixels->done&&ordinaryPixels->done&&coarsePixels->done&&coarseVirtualPixels->done&&
            coarseDepth->done&&ordinaryDepth->done;};
        for(int i=0;i<16&&!done();++i){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());gpu.endFrame();complete();
        }
        AIVERSE_TEST_CHECK(done());
        AIVERSE_TEST_CHECK(!coarseDepth->failed&&!ordinaryDepth->failed&&
            !ordinaryDepth->pixels.empty()&&coarseDepth->pixels==ordinaryDepth->pixels);
        // Reject an all-clear comparison: real original geometry must
        // contribute varying, finite depth in the ordinary map.
        float minDepth=1.f,maxDepth=0.f;
        for(size_t offset=0;offset<ordinaryDepth->pixels.size();offset+=sizeof(float)){
            float depth;std::memcpy(&depth,ordinaryDepth->pixels.data()+offset,sizeof(depth));
            AIVERSE_TEST_CHECK(std::isfinite(depth)&&depth>=0.f&&depth<=1.f);
            minDepth=std::min(minDepth,depth);maxDepth=std::max(maxDepth,depth);
        }
        AIVERSE_TEST_CHECK(minDepth<maxDepth);
        for(const auto& cap:{primaryPixels,aliasPixels,refusedPixels,ordinaryPixels,coarsePixels,coarseVirtualPixels})
            AIVERSE_TEST_CHECK(!cap->failed&&cap->pixels.size()==size_t(W)*H*4);
        for(size_t i=0;i<primaryPixels->pixels.size();++i){
            AIVERSE_TEST_CHECK(std::abs(int(primaryPixels->pixels[i])-int(aliasPixels->pixels[i]))<=1);
            AIVERSE_TEST_CHECK(std::abs(int(refusedPixels->pixels[i])-int(ordinaryPixels->pixels[i]))<=1);
            AIVERSE_TEST_CHECK(std::abs(int(coarsePixels->pixels[i])-int(ordinaryPixels->pixels[i]))<=1);
            // Planar fixture only: the approximate receiver happens to
            // describe the same plane. This does not certify arbitrary LODs.
            AIVERSE_TEST_CHECK(std::abs(int(coarseVirtualPixels->pixels[i])-int(primaryPixels->pixels[i]))<=1);
        }
        // Real auxiliary readback A/B. Use LDR for the water RTT diagnostic,
        // which intentionally refuses HDR targets instead of converting them.
        const auto priorLightQuality=renderer.lights.quality();
        const bool priorWater=renderer.lights.waterReflections();
        const auto priorPolicy=renderer.modelRenderPolicyOverrides();
        const auto priorCascade=renderer.sunShadowCascadeRadius();
        const auto priorCascadeSize=renderer.farShadowMapSize();
        const auto priorRefresh=renderer.sunShadowCascadeRefresh();
        renderer.lights.setQuality(LightQuality::High);
        renderer.lights.setWaterReflections(true);
        const bool farSupported=gpu.maxFragmentTextureSlots()>Renderer3D::kSunFarShadowSlot;
        if(farSupported)AIVERSE_TEST_CHECK(renderer.setSunShadowCascade(20.f,512));
        else std::puts("[vsm-coarse] auxiliary far-depth lane unavailable: fragment slots");
        renderer.setSunShadowCascadeRefresh(1);
        for(bool cull:{true,false}){
            renderer.setModelCullingEnabled(cull);
            // The water is translucent and explicitly no-cast.
            const auto auxiliary=[&](){
                ground();
                renderer.drawMesh(floor,mat4::translate({0,.12f,0}),{.16f,.27f,.44f,.58f},
                    kDrawWaterSurface|kDrawNoCastShadow,.98f);
                PointLight spot;spot.pos={0,5,4};spot.radius=15;spot.intensity=2;spot.key=1001;
                spot.makeSpot({0,-4,-3},100.f);renderer.lights.add(spot);
            };
            auto splitReflection=std::make_shared<Capture>(),originalReflection=std::make_shared<Capture>(),
                emptyReflection=std::make_shared<Capture>(),splitSpot=std::make_shared<Capture>(),
                originalSpot=std::make_shared<Capture>(),splitFar=std::make_shared<Capture>(),
                originalFar=std::make_shared<Capture>();
            const auto readReflection=[&](const std::shared_ptr<Capture>& dst){
                const auto& stats=renderer.lights.stats();
                const int w=stats.reflW,h=stats.reflH;
                AIVERSE_TEST_CHECK(stats.reflection&&w>0&&h>0);
                AIVERSE_TEST_CHECK(renderer.requestPlanarReflectionColorReadback(
                    [dst,w,h](int rw,int rh,std::vector<uint8_t> bytes){
                        dst->failed=rw!=w||rh!=h||bytes.size()!=size_t(w)*h*4u;
                        if(!dst->failed)dst->pixels=std::move(bytes);
                        dst->done=true;
                    }));
            };
            const auto depthCallback=[](const std::shared_ptr<Capture>& dst,int size){
                return [dst,size](int w,int h,std::vector<uint8_t> bytes){
                    dst->failed=w!=size||h!=size||bytes.size()!=size_t(size)*size*sizeof(float);
                    if(!dst->failed)dst->pixels=std::move(bytes);
                    dst->done=true;
                };
            };
            const auto readAuxDepth=[&](const std::shared_ptr<Capture>& spot,const std::shared_ptr<Capture>& far){
                AIVERSE_TEST_CHECK(renderer.lights.requestSpotShadowDepthReadback(
                    depthCallback(spot,renderer.lights.spotShadowSize())));
                if(farSupported)AIVERSE_TEST_CHECK(renderer.requestFarSunShadowDepthReadback(
                    depthCallback(far,renderer.farShadowMapSize())));
            };
            // An intervening ordinary view may suspend the atlas. Wait for
            // an actual readable same-fence primary publication; never keep
            // a weak lease across the covering GPU completion boundary.
            bool rendered=false;
            for(int attempt=0;attempt<50&&!rendered;++attempt){
                AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
                {
                    struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
                    renderer.beginScene(camera,W,H);
                    AIVERSE_TEST_CHECK(renderer.setSunVsmAudience(primary)&&renderer.requestSunVsmLighting(602,0,false,32));
                    ground();originalDraw();renderer.render(output,&prisma);
                    const auto lease=renderer.publishSunVsmForViews(603);
                    renderer.resolvePrisma();gpu.endPass();
                    if(!lease.expired()){
                        renderer.beginScene(camera,W,H);
                        AIVERSE_TEST_CHECK(renderer.requestCheckedBorrowedSunVsmLighting(lease,secondary,603,602));
                        auxiliary();
                        const std::vector<strata::PortablePassView> views{{renderer.viewProj(),W,H,renderer.clipDepthZeroToOne(),10000.f}};
                        auto packet=exactStrataSource.prepareResidentViewPacket(secondary.view,world,views,false,&error);
                        AIVERSE_TEST_CHECK(packet&&packet->matchesCoarseReceiver(gpu,m,secondary.view,world,
                            renderer.viewProj(),W,H,renderer.clipDepthZeroToOne()));
                        exactStrataPackets.push_back(std::move(packet));
                        AIVERSE_TEST_CHECK(renderer.submitDiagnosticSunVsmCoarseResidentPacket(*exactStrataPackets.back(),m,world));
                        renderer.rejectSunVsmCasterSource();
                        renderer.render(output); // genuine LDR water RTT
                        using Pass=SunVsmResidentRasterPass;
                        const auto& raster=renderer.modelStats().sunVsmResidentRaster;
                        const auto original=[&](Pass p){return raster.originalTriangles[size_t(p)];};
                        AIVERSE_TEST_CHECK(!raster.checkedDrawFailures&&!raster.unexpectedPasses&&
                            original(Pass::SunNear)==4&&original(Pass::Spot)==4&&
                            original(Pass::WaterReflection)>=4&&original(Pass::Camera)==0&&
                            raster.receiverTriangles[size_t(Pass::Camera)]==2);
                        if(farSupported)AIVERSE_TEST_CHECK(original(Pass::SunFar)==4);
                        for(size_t n=0;n<raster.kPasses;++n)
                            if(n!=size_t(Pass::Camera))AIVERSE_TEST_CHECK(raster.receiverTriangles[n]==0);
                        gpu.endPass();
                        readReflection(splitReflection);readAuxDepth(splitSpot,splitFar);

                        // Independent real mirror/probe capture on the same
                        // borrowed view. Keep it outside the water/depth A/B:
                        // a baked probe changes the lighting of the baseline.
                        const auto savedProbes=renderer.reflectionProbes();
                        const bool savedProbeEnabled=renderer.reflectionProbesEnabled();
                        const auto savedMirrors=renderer.planarMirrors();
                        ReflectionProbe probe;probe.id="vsm-coarse-probe";
                        probe.position={0,1,3};probe.boxMin={-4,-1,-4};
                        probe.boxMax={4,4,4};probe.resolution=32;
                        renderer.setReflectionProbes({probe});
                        renderer.setReflectionProbesEnabled(true);
                        renderer.rebakeReflectionProbes(0);
                        PlanarMirror mirror;mirror.id="vsm-coarse-mirror";
                        mirror.center={0,.04f,0};mirror.normal={0,1,0};mirror.up={0,0,1};
                        mirror.halfWidth=3;mirror.halfHeight=3;mirror.minScreenFraction=0;
                        renderer.setPlanarMirrors({mirror});
                        renderer.beginScene(camera,W,H);
                        AIVERSE_TEST_CHECK(renderer.requestCheckedBorrowedSunVsmLighting(lease,secondary,603,602));
                        ground();
                        auto probePacket=exactStrataSource.prepareResidentViewPacket(secondary.view,world,views,false,&error);
                        AIVERSE_TEST_CHECK(probePacket&&probePacket->matchesCoarseReceiver(gpu,m,secondary.view,world,
                            renderer.viewProj(),W,H,renderer.clipDepthZeroToOne()));
                        exactStrataPackets.push_back(std::move(probePacket));
                        AIVERSE_TEST_CHECK(renderer.submitDiagnosticSunVsmCoarseResidentPacket(*exactStrataPackets.back(),m,world));
                        renderer.rejectSunVsmCasterSource();
                        renderer.render(output);gpu.endPass();
                        const auto& extra=renderer.modelStats().sunVsmResidentRaster;
                        AIVERSE_TEST_CHECK(renderer.reflectionProbeStats().bakedThisFrame==1&&
                            renderer.reflectionProbeStats().baked==1&&renderer.planarMirrorStats().active==0);
                        AIVERSE_TEST_CHECK(!extra.checkedDrawFailures&&!extra.unexpectedPasses&&
                            extra.originalTriangles[size_t(Pass::ProbeShadow)]==4&&
                            extra.originalTriangles[size_t(Pass::ProbeColour)]>=4&&
                            extra.originalTriangles[size_t(Pass::PlanarMirror)]==4&&
                            extra.originalTriangles[size_t(Pass::Camera)]==0&&
                            extra.receiverTriangles[size_t(Pass::Camera)]==2);
                        for(size_t n=0;n<extra.kPasses;++n)
                            if(n!=size_t(Pass::Camera))AIVERSE_TEST_CHECK(extra.receiverTriangles[n]==0);
                        renderer.setReflectionProbes(savedProbes);
                        renderer.setReflectionProbesEnabled(savedProbeEnabled);
                        renderer.setPlanarMirrors(savedMirrors);

                        renderer.beginScene(camera,W,H);auxiliary();originalDraw();
                        renderer.render(output);gpu.endPass();
                        readReflection(originalReflection);readAuxDepth(originalSpot,originalFar);

                        renderer.beginScene(camera,W,H);auxiliary(); // empty-model control
                        renderer.render(output);gpu.endPass();
                        readReflection(emptyReflection);
                        rendered=true;
                    }
                }
                complete();
            }
            AIVERSE_TEST_CHECK(rendered);
            const auto done=[&](){
                return splitReflection->done&&originalReflection->done&&emptyReflection->done&&
                    splitSpot->done&&originalSpot->done&&(!farSupported||(splitFar->done&&originalFar->done));
            };
            for(int n=0;n<16&&!done();++n){
                AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());gpu.endFrame();complete();
            }
            AIVERSE_TEST_CHECK(done());
            const auto compareDepth=[](const std::shared_ptr<Capture>& split,const std::shared_ptr<Capture>& original){
                AIVERSE_TEST_CHECK(!split->failed&&!original->failed&&!original->pixels.empty()&&
                    split->pixels==original->pixels);
                float lo=1.f,hi=0.f;
                for(size_t offset=0;offset<original->pixels.size();offset+=sizeof(float)){
                    float d;std::memcpy(&d,original->pixels.data()+offset,sizeof(d));
                    AIVERSE_TEST_CHECK(std::isfinite(d)&&d>=0.f&&d<=1.f);
                    lo=std::min(lo,d);hi=std::max(hi,d);
                }
                AIVERSE_TEST_CHECK(lo<hi); // not two identical cleared maps
            };
            AIVERSE_TEST_CHECK(!splitReflection->failed&&!originalReflection->failed&&!emptyReflection->failed&&
                splitReflection->pixels.size()==originalReflection->pixels.size()&&
                originalReflection->pixels.size()==emptyReflection->pixels.size()&&
                !originalReflection->pixels.empty());
            size_t changed=0;
            for(size_t n=0;n<originalReflection->pixels.size();++n){
                AIVERSE_TEST_CHECK(std::abs(int(splitReflection->pixels[n])-int(originalReflection->pixels[n]))<=1);
                if(std::abs(int(originalReflection->pixels[n])-int(emptyReflection->pixels[n]))>1)++changed;
            }
            AIVERSE_TEST_CHECK(changed>0); // real model visible in the RTT
            compareDepth(splitSpot,originalSpot);
            if(farSupported)compareDepth(splitFar,originalFar);
            std::printf("[vsm-coarse] auxiliary culling=%d reflection changed=%zu spot depth bytes=%zu far depth bytes=%zu\n",
                int(cull),changed,originalSpot->pixels.size(),farSupported?originalFar->pixels.size():size_t(0));
        }
        renderer.setModelRenderPolicyOverrides(priorPolicy);
        renderer.lights.setQuality(priorLightQuality);
        renderer.lights.setWaterReflections(priorWater);
        AIVERSE_TEST_CHECK(renderer.setSunShadowCascade(priorCascade,priorCascadeSize));
        renderer.setSunShadowCascadeRefresh(priorRefresh);
    }
    void guaranteedCoarseSceneOwner(){
        // Deterministic two-triangle parent over four exact oriented leaves,
        // loaded through the real cooked archive and GeometryScene pre-upload
        // proof path. No dependency on a simplifier choosing a particular cut.
        complete();
        if(residentScene){residentScene->detachRenderer(renderer);residentScene->shutdown(gpu);}
        residentScene=std::make_unique<GeometryScene>();
        auto source=std::make_unique<Model>();source->path="vsm-coarse-owner";
        source->batching.autoLod=false;
        source->vertices.resize(5);
        for(size_t n=0;n<4;++n){
            auto& v=source->vertices[n];v.pos={(n&1)?1.f:-1.f,(n&2)?2.f:0.f,0.f};
            v.nrm={0,0,1};v.uv={(n&1)?1.f:0.f,(n&2)?1.f:0.f};
        }
        auto& centre=source->vertices[4];centre.pos={0,1,0};centre.nrm={0,0,1};centre.uv={.5f,.5f};
        source->indices={0,1,4,1,3,4,3,2,4,2,0,4};
        source->materials.emplace_back();source->materials[0].doubleSided=true;
        Primitive p{};p.material=0;p.indexCount=12;p.vertexCount=5;
        p.boundsMin={-1,0,0};p.boundsMax={1,2,0};
        MeshDef mesh;mesh.boundsMin=p.boundsMin;mesh.boundsMax=p.boundsMax;
        mesh.primitives.push_back(p);source->meshes.push_back(std::move(mesh));
        Node node;node.mesh=0;source->nodes.push_back(node);source->finalize();
        strata::prepareStrataOnlySource(*source);
        const auto& original=source->meshes[0].primitives[0];
        AIVERSE_TEST_CHECK(original.indexCount==12&&original.firstIndex<=source->indices.size()&&
            original.indexCount<=source->indices.size()-original.firstIndex);
        const auto* idx=source->indices.data()+original.firstIndex;
        std::array<uint32_t,4> corners{UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX};
        for(size_t n=0;n<12;++n){
            AIVERSE_TEST_CHECK(idx[n]<source->vertices.size());
            const auto v=source->vertices[idx[n]].pos;
            if((v.x==-1.f||v.x==1.f)&&(v.y==0.f||v.y==2.f)&&v.z==0.f)
                corners[(v.x==1.f?1u:0u)|(v.y==2.f?2u:0u)]=idx[n];
        }
        for(const auto corner:corners)AIVERSE_TEST_CHECK(corner!=UINT32_MAX);
        strata::ModelAsset cooked;
        // Synthetic single-primitive planar chart: parent and leaves share
        // exactly the four boundary edges, with no cross-material seams.
        // This is a fixture certificate only; production staging unchanged.
        cooked.sourceSeamsCertified=true;
        auto& part=cooked.primitives.emplace_back();
        part.mesh=0;part.primitive=0;part.material=uint32_t(original.material);
        auto& g=part.geometry;g.seamCertified=true;
        g.indices={corners[0],corners[1],corners[2],corners[1],corners[3],corners[2]};
        g.indices.insert(g.indices.end(),idx,idx+12);
        g.roots={0};g.nodes.resize(3);g.bounds.resize(3);
        g.nodes[0].firstChild=1;g.nodes[0].childCount=2;g.nodes[0].geometricError=.001f;
        g.nodes[0].indexCount=6;
        g.nodes[1].firstIndex=6;g.nodes[1].indexCount=6;
        g.nodes[2].firstIndex=12;g.nodes[2].indexCount=6;
        for(size_t n=0;n<3;++n){
            g.nodes[n].resident=true;g.nodes[n].materialGroup=part.material;
            g.bounds[n]={{-1,0,-.01f},{1,2,.01f}};
        }
        strata::BuildOptions options;
        const auto bytes=strata::encodeCookedAsset(cooked,strata::cookKey(*source,options,true,true));
        AIVERSE_TEST_CHECK(!bytes.empty());
        auto staging=std::make_shared<strata::SceneStaging>(options);
        staging->setAllowPreparedRootLods(true);staging->setTolerateSourceSeamDefects(true);
        strata::CookIo io;io.cookedOnly=true;
        io.read=[&](const std::string& name,std::string& out){
            if(name!=strata::cookedFilename("coarse"))return false;
            out=bytes;return true;
        };
        staging->setCookIo(std::move(io));
        AIVERSE_TEST_CHECK(staging->stage("coarse",*source)&&staging->stats().cookedLoadedSources==1);
        staging->setCookIo({});
        std::map<std::string,std::unique_ptr<Model>> sources;
        sources.emplace("coarse",std::move(source));
        residentScene->setSunVsmStrataLeafSelectionEnabled(true);
        residentScene->loadPrepared(gpu,Json::parse(R"({"version":1,"strata":{"enabled":true,"select":"all","mergeClusters":false},
            "instances":[{"id":"left","model":"coarse","position":[-1.2,0,1]},
            {"id":"right","model":"coarse","position":[1.2,0,1]}]})"),std::move(sources),2000000,{},std::move(staging));
        residentScene->setRuntimeOptions(false,false,false,false);
        AIVERSE_TEST_CHECK(residentScene->stats().strataPortableSources==1&&residentScene->instanceCount()==2);
        AIVERSE_TEST_CHECK(!residentScene->setSunVsmResidentPacketLimit(0)&&
            !residentScene->setSunVsmResidentPacketLimit(129)&&residentScene->setSunVsmResidentPacketLimit(1));
        using Selection=GeometryScene::SunVsmResidentSelection;
        const SunVsmAudience primary{1,3,1,UINT32_MAX,0},secondary{1,4,1,UINT32_MAX,0},third{1,5,1,UINT32_MAX,0};
        const auto ground=[&](){renderer.drawMesh(floor,{}, {.7f,.7f,.7f,1},kDrawNoCastShadow);};
        // Repeat on two actual submission fences: prove capacity is reused
        // only after explicit CPU detachment AND covering GPU completion.
        for(int round=0;round<2;++round){
            bool ready=false;
            for(int n=0;n<60&&!ready;++n){
                AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
                {
                    struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
                    renderer.beginScene(camera,W,H);
                    SunVsmEnvelopeBuilder proof;SunVsmWorldBounds envelope;
                    AIVERSE_TEST_CHECK(proof.append({{-12,-4,-12},{12,8,12}})&&
                        residentScene->appendSunVsmResidentBounds(proof,2)&&proof.finish(envelope));
                    AIVERSE_TEST_CHECK(renderer.setSunVsmAudience(primary)&&
                        renderer.setSunVsmSourceBounds(envelope.lo,envelope.hi)&&
                        renderer.requestSunVsmLighting(701,0,false,32));
                    ground();residentScene->draw(renderer);renderer.render(output,&prisma);
                    const auto lease=renderer.publishSunVsmForViews(702);
                    renderer.resolvePrisma();gpu.endPass();
                    if(!lease.expired()){
                        renderer.beginScene(camera,W,H);
                        AIVERSE_TEST_CHECK(renderer.requestCheckedBorrowedSunVsmLighting(lease,secondary,702,701));
                        ground();
                        AIVERSE_TEST_CHECK(residentScene->submitCheckedSunVsmResidentReplay(renderer,2,secondary.view,
                            Selection::PreferCoarseDirectional,16.f));
                        const auto chosen=residentScene->sunVsmResidentReplayStats();
                        AIVERSE_TEST_CHECK(chosen.coarsePackets==1&&chosen.exactPackets==0&&chosen.originalFallbacks==1&&
                            chosen.coarseRefusals==1&&chosen.poolExhaustedInstances==1&&
                            chosen.coarseOriginalTriangles==4&&chosen.coarseSelectedTriangles==2&&
                            residentScene->pendingCheckedSunVsmResidentPackets()==1);
                        AIVERSE_TEST_CHECK(!residentScene->setSunVsmResidentPacketLimit(2)&&
                            !residentScene->finishCheckedSunVsmResidentReplay(renderer));
                        renderer.render(output,&prisma);
                        const auto& lighting=renderer.sunVsmLightingStats();
                        const auto& raster=renderer.modelStats().sunVsmResidentRaster;
                        using Pass=SunVsmResidentRasterPass;
                        AIVERSE_TEST_CHECK(lighting.admitted&&lighting.borrowCohortMatched&&
                            lighting.coarseResidentVirtualDraws==1&&
                            raster.receiverTriangles[size_t(Pass::Camera)]==2&&
                            raster.originalTriangles[size_t(Pass::Camera)]==0&&
                            raster.originalTriangles[size_t(Pass::SunNear)]==4&&
                            !raster.checkedDrawFailures&&!raster.unexpectedPasses);
                        const auto* owner=renderer.sunVsmCasterPages();
                        AIVERSE_TEST_CHECK(owner&&owner->stats().depth.pagesRendered==0);
                        renderer.resolvePrisma();gpu.endPass();
                        AIVERSE_TEST_CHECK(residentScene->finishCheckedSunVsmResidentReplay(renderer)&&
                            residentScene->pendingCheckedSunVsmResidentPackets()==1);
                        renderer.beginScene(camera,W,H);
                        AIVERSE_TEST_CHECK(renderer.requestCheckedBorrowedSunVsmLighting(lease,third,702,701));
                        ground();
                        AIVERSE_TEST_CHECK(residentScene->submitCheckedSunVsmResidentReplay(renderer,2,third.view,
                            Selection::PreferCoarseDirectional,16.f));
                        const auto exhausted=residentScene->sunVsmResidentReplayStats();
                        AIVERSE_TEST_CHECK(exhausted.coarsePackets==0&&exhausted.exactPackets==0&&
                            exhausted.originalFallbacks==2&&exhausted.coarseRefusals==2&&
                            exhausted.poolExhaustedInstances==2);
                        renderer.render(output,&prisma);
                        AIVERSE_TEST_CHECK(renderer.sunVsmLightingStats().admitted&&renderer.sunVsmLightingStats().borrowCohortMatched&&
                            renderer.sunVsmLightingStats().coarseResidentVirtualDraws==0&&owner->stats().depth.pagesRendered==0);
                        renderer.resolvePrisma();gpu.endPass();
                        AIVERSE_TEST_CHECK(residentScene->finishCheckedSunVsmResidentReplay(renderer));
                        ready=true;
                    }
                }
                complete();
            }
            AIVERSE_TEST_CHECK(ready&&residentScene->collectRetired(gpu)&&
                residentScene->pendingCheckedSunVsmResidentPackets()==0);
        }
        residentScene->detachRenderer(renderer);residentScene->shutdown(gpu);residentScene.reset();
    }
    void residentStrataSources(bool disk=false){
        if(disk&&!gpu.canUpdateSharedBuffers())return;
        // This fixture owns the synthetic CPU source. Stage in-memory
        // before publication, just like the native mixed-scene test.
        complete();
        if(residentScene){residentScene->detachRenderer(renderer);residentScene->shutdown(gpu);}
        residentScene=std::make_unique<GeometryScene>();
        auto source=std::make_unique<Model>();source->path="vsm-strata-quad";
        source->batching.autoLod=false;
        source->vertices.resize(8);
        for(size_t i=0;i<8;++i){
            // Offset the second quad diagonally: STRATA orders leaf triangles by
            // per-axis normalised Morton keys, and an x-only offset on a 5x1 mesh
            // interleaves both quads' triangles into every 2-triangle leaf.
            auto& v=source->vertices[i];v.pos={(i&4?4.f:0.f)+(i&1?1.f:0.f),(i&4?4.f:0.f)+((i&2)?1.f:0.f),0.f};
            v.nrm={0,0,1};v.uv={(i&1)?1.f:0.f,(i&2)?1.f:0.f};
        }
        source->indices={0,1,2,1,3,2,4,5,6,5,7,6};
        source->materials.emplace_back();source->materials[0].doubleSided=true;
        Primitive p{};p.material=0;p.indexCount=12;p.vertexCount=8;
        p.boundsMin={0,0,0};p.boundsMax={5,5,0};
        MeshDef mesh;mesh.boundsMin=p.boundsMin;mesh.boundsMax=p.boundsMax;
        mesh.primitives.push_back(p);source->meshes.push_back(std::move(mesh));
        Node node;node.mesh=0;source->nodes.push_back(node);source->finalize();
        strata::BuildOptions buildOptions;buildOptions.maxTriangles=2;
        auto staging=std::make_shared<strata::SceneStaging>(buildOptions);
        staging->setAllowPreparedRootLods(true);staging->setTolerateSourceSeamDefects(true);
        strata::prepareStrataOnlySource(*source);
        AIVERSE_TEST_CHECK(staging->stage("probe",*source));
        struct TemporaryArchive {
            std::filesystem::path folder;
            ~TemporaryArchive(){if(!folder.empty()){std::error_code ec;std::filesystem::remove_all(folder,ec);}}
        } archive;
        if(disk){
            const auto stamp=std::chrono::steady_clock::now().time_since_epoch().count();
            const auto folder=std::filesystem::temp_directory_path()/("aiverse-vsm-strata-"+std::to_string(stamp));
            AIVERSE_TEST_CHECK(std::filesystem::create_directory(folder));
            archive.folder=folder;
            const auto* asset=staging->find("probe");
            AIVERSE_TEST_CHECK(asset&&strata::DiskIndexPages::writeArchive(
                (folder/strata::DiskIndexPages::archiveFilename("probe")).string(),*asset));
            residentScene->setStrataStreamingIndexBudgetBytes(1024*1024);
            residentScene->setStrataIncrementalIndexStreamingEnabled(true);
            residentScene->setStrataDiskPageDirectory(folder.string());
            residentScene->setStrataDropArchivedCpuIndicesEnabled(true);
        }
        std::map<std::string,std::unique_ptr<Model>> sources;
        sources.emplace("probe",std::move(source));
        residentScene->setSunVsmStrataLeafSelectionEnabled(true);
        residentScene->loadPrepared(gpu,Json::parse(R"({"version":1,"strata":{"enabled":true,"select":"all","mergeClusters":false},
            "instances":[{"id":"near","model":"probe","position":[0,0,1]},
            {"id":"offscreen","model":"probe","position":[24,0,0]}]})"),std::move(sources),2000000,{},std::move(staging));
        residentScene->setRuntimeOptions(false,false,false,false);
        AIVERSE_TEST_CHECK(residentScene->stats().strataPortableSources==1);
        if(disk){
            const auto& st=residentScene->stats();
            AIVERSE_TEST_CHECK(st.strataDiskArchiveSources==1&&st.sunVsmDiskReferenceBytes>0&&
                st.sunVsmDiskReferenceBytes<=16u*1024u*1024u&&st.strataArchivedCpuIndexBytesFreed==0);
        }
        const auto base=settle(2);
        bool ready=false;
        uint64_t avoided=0;size_t selectedPages=0,streamedSelections=0,rangeDraws=0;
        for(int i=0;i<60;++i){
            const auto stats=frame(2,false,false,true,false,0,false,false,32,true);complete();
            avoided+=stats.strataTrianglesAvoided;selectedPages+=stats.strataPageSelections;
            streamedSelections+=stats.strataStreamedSelections;rangeDraws+=stats.strataRangeDraws;
            AIVERSE_TEST_CHECK(stats.roster.complete&&stats.roster.casters==base.roster.casters+2&&
                stats.roster.staticCasters==base.roster.staticCasters+2&&residentScene->stats().sunVsmOriginalInstances==2&&
                residentScene->stats().submitted==2);
            if(stats.sampleBindingReady&&stats.depth.residentPages>0&&stats.depth.pendingPages==0&&
               stats.depth.requestMisses==0&&stats.depth.pagesRendered==0){ready=true;break;}
        }
        AIVERSE_TEST_CHECK(ready&&residentScene->stats().strataPortableDraws>0);
        AIVERSE_TEST_CHECK(avoided>0&&selectedPages>0);
        if(disk)AIVERSE_TEST_CHECK(streamedSelections>0&&rangeDraws>0);
        // In-memory STRATA checks the original CPU-cache fast path; the
        // archived case keeps the explicitly disabled-cache control.
        residentScene->setRuntimeOptions(false,false,false,!disk);
        checkedResidentSceneReplay(!disk);
        residentScene->setRuntimeOptions(false,false,false,false);
        const auto saved=camera;camera.distance*=2;camera.yaw+=.3f;
        const auto movedView=frame(2,false,false,true,false,0,false,false,32,true);complete();
        AIVERSE_TEST_CHECK(movedView.roster.complete&&movedView.roster.unchanged==movedView.roster.casters&&
            !movedView.roster.fullInvalidation&&movedView.roster.dirtyRegions==0);
        camera=saved;
        if(!disk){
            // Re-establish the resident projection at the original camera
            // before the independent native packet owner test.
            bool settled=false;
            for(int i=0;i<60&&!settled;++i){
                const auto st=frame(2,false,false,true,false,0,false,false,32,true);complete();
                settled=st.sampleBindingReady&&st.depth.pendingPages==0&&st.depth.requestMisses==0;
            }
            AIVERSE_TEST_CHECK(settled);
            checkedResidentSceneReplay(false,true);
        }
        SunVsmEnvelopeBuilder denied;
        residentScene->setStrataGpuCullingEnabled(true);
        AIVERSE_TEST_CHECK(!residentScene->appendSunVsmResidentBounds(denied,2));
        residentScene->setStrataGpuCullingEnabled(false);
        settle(2);
        if(disk){
            complete();residentScene->detachRenderer(renderer);residentScene->shutdown(gpu);
            residentScene.reset(); // close the worker before deleting its archive
        }
    }
#endif
    void mutableTerrainSources(){
        using namespace aiverse::terraweave;
        complete();
        terrainEarth=std::make_unique<EarthworksLayer>(100,[](int64_t,int64_t){return int32_t(0);});
        terrain=std::make_unique<TerrainMutationCoordinator>(*terrainEarth,16,3);
        const std::vector<world::Cell> expected{{0,0,0},{2,0,0}};
        const auto ids=[](world::Cell c){return uint32_t(1000+c.x*100);};
        auto publish=[&](size_t budget){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            return terrain->publishVisible(gpu,terrainSpatial,expected,budget,ids);
        };
        AIVERSE_TEST_CHECK(publish(1)==1);complete();
        SunVsmEnvelopeBuilder partial;
        AIVERSE_TEST_CHECK(!terrain->appendSunVsmResidentBounds(partial,expected));
        AIVERSE_TEST_CHECK(publish(2)==1);complete();
        SunVsmEnvelopeBuilder full;SunVsmWorldBounds actual;
        const SunVsmWorldBounds stableBounds{{-1,-8,-1},{49,8,17}};
        AIVERSE_TEST_CHECK(terrain->appendSunVsmResidentBounds(full,expected)&&full.finish(actual)&&
            sunVsmContainsBounds(stableBounds,actual));
        SparseTerrainAuthoring authored(*terrainEarth,16);
        authored.restore(expected);
        std::vector<TerrainMutationCoordinator::SunVsmStreamCell> generated;
        uint64_t generatedSoil=0;
        AIVERSE_TEST_CHECK(terrain->buildSunVsmStreamManifest(authored,generated,generatedSoil));
        AIVERSE_TEST_CHECK(generated.size()==2&&generatedSoil==terrain->soilRevision());
        const auto initialSamples=terrain->sunVsmManifestHeightSamples();
        // Exercise the pure owner journal on a detached copy; the live
        // terrain's GPU publication and authoritative soil stay unchanged.
        auto journal=*terrainEarth;
        const auto initialCursor=journal.mutationCursor();
        const auto initialSnapshot=journal.snapshot();
        journal.setHeight({8,8},100);
        size_t dirtyRegions=0;
        AIVERSE_TEST_CHECK(journal.visitMutationRegionsSince(initialCursor,
            [&](const RectCm& dirty){
                ++dirtyRegions;
                AIVERSE_TEST_CHECK(dirty.minX==800&&dirty.minZ==800);
            })&&dirtyRegions==1);
        const auto editedCursor=journal.mutationCursor();
        journal.setSnapshot(initialSnapshot);
        AIVERSE_TEST_CHECK(journal.mutationCursor()!=editedCursor&&
            !journal.visitMutationRegionsSince(editedCursor,[](const RectCm&){}));
        const auto oldCursor=journal.mutationCursor();
        for(int i=0;i<65;++i)journal.setHeight({8,8},i+1);
        AIVERSE_TEST_CHECK(!journal.visitMutationRegionsSince(oldCursor,[](const RectCm&){}));

        AIVERSE_TEST_CHECK(initialSamples>0);
        AIVERSE_TEST_CHECK(terrain->buildSunVsmStreamManifest(authored,generated,generatedSoil));
        AIVERSE_TEST_CHECK(terrain->sunVsmManifestHeightSamples()==0);
        AIVERSE_TEST_CHECK(terrain->buildSunVsmStreamManifest(authored,generated,generatedSoil,{100,0,100}));
        AIVERSE_TEST_CHECK(terrain->sunVsmManifestHeightSamples()==0);
        AIVERSE_TEST_CHECK(terrain->buildSunVsmStreamManifest(authored,generated,generatedSoil));

        TerrainMutationCoordinator::SunVsmStreamCertificate certificate;
        SunVsmEnvelopeBuilder certificateProof;
        AIVERSE_TEST_CHECK(terrain->prepareSunVsmStreamCertificate(authored,certificateProof,certificate));
        AIVERSE_TEST_CHECK(certificate.cellCount()==2&&
            terrain->sunVsmStreamCertificateCurrent(authored,certificate));
        AIVERSE_TEST_CHECK(!terrain->sunVsmStreamCertificateCurrent(authored,certificate,{100,0,0}));
        const std::vector<world::Cell> changedOccupancy{{0,0,0},{3,0,0}};
        authored.restore(changedOccupancy);
        AIVERSE_TEST_CHECK(!terrain->sunVsmStreamCertificateCurrent(authored,certificate));
        authored.restore(expected);
        AIVERSE_TEST_CHECK(terrain->sunVsmStreamCertificateCurrent(authored,certificate));
        SunVsmEnvelopeBuilder generatedProof;
        AIVERSE_TEST_CHECK(terrain->appendSunVsmStreamedBounds(generatedProof,generated,generatedSoil));
        using StreamCell=TerrainMutationCoordinator::SunVsmStreamCell;
        const std::vector<StreamCell> manifest{
            {expected[0],{{-.5f,-7,-.5f},{16.5f,7,16.5f}}},
            {expected[1],{{31.5f,-7,-.5f},{48.5f,7,16.5f}}}};
        SunVsmEnvelopeBuilder streamed;
        AIVERSE_TEST_CHECK(terrain->appendSunVsmStreamedBounds(streamed,manifest,terrain->soilRevision()));
        SunVsmEnvelopeBuilder incomplete;
        AIVERSE_TEST_CHECK(!terrain->appendSunVsmStreamedBounds(incomplete,
            std::span<const StreamCell>(manifest.data(),1),terrain->soilRevision()));
        auto bad=manifest;bad[0].bounds.hi.x=1;
        SunVsmEnvelopeBuilder narrow;
        AIVERSE_TEST_CHECK(!terrain->appendSunVsmStreamedBounds(narrow,bad,terrain->soilRevision()));
        const auto oldFirst=terrain->clipmapResident(expected[0])->sunVsmPublicationGeneration();
        const auto oldSecond=terrain->clipmapResident(expected[1])->sunVsmPublicationGeneration();
        AIVERSE_TEST_CHECK(oldFirst&&oldSecond&&oldFirst!=oldSecond);
        const auto savedCamera=camera;camera.target={8,0,8};
        auto draw=[&](uint64_t publication){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            renderer.beginScene(camera,W,H);
            AIVERSE_TEST_CHECK(renderer.setSunVsmSourceBounds(stableBounds.lo,stableBounds.hi));
            AIVERSE_TEST_CHECK(renderer.requestSunVsmLighting(2));
            terrain->drawSunVsmFinite(renderer,expected,publication);
            renderer.render(output,&prisma);
            const auto stats=renderer.sunVsmCasterPages()->stats();
            renderer.resolvePrisma();gpu.endPass();
            AIVERSE_TEST_CHECK(gpu.gpuHealthy());return stats;
        };
        bool ready=false;
        for(int i=0;i<60;++i){
            const auto s=draw(terrain->sunVsmPresentationRevision());complete();
            AIVERSE_TEST_CHECK(s.roster.complete&&s.roster.casters==2&&s.roster.staticCasters==2);
            if(s.sampleBindingReady&&s.depth.residentPages>0&&s.depth.pendingPages==0&&
               s.depth.requestMisses==0&&s.depth.pagesRendered==0){ready=true;break;}
        }
        AIVERSE_TEST_CHECK(ready);
        const auto before=terrain->sunVsmPresentationRevision();
        EarthworkBrush brush;brush.centerXcm=800;brush.centerZcm=800;brush.radiusCm=200;brush.depthCm=100;
        AIVERSE_TEST_CHECK(!terrain->excavate(brush,1).earth.vertices.empty());
        SunVsmEnvelopeBuilder pending;
        AIVERSE_TEST_CHECK(!terrain->appendSunVsmResidentBounds(pending,expected));
        // Complete the replacement at this owner barrier before the next
        // rendered frame. The unchanged tile must keep its exact identity.
        AIVERSE_TEST_CHECK(publish(2)==1);complete();
        AIVERSE_TEST_CHECK(terrain->sunVsmPresentationRevision()!=before&&
            terrain->clipmapResident(expected[0])->sunVsmPublicationGeneration()!=oldFirst&&
            terrain->clipmapResident(expected[1])->sunVsmPublicationGeneration()==oldSecond);
        AIVERSE_TEST_CHECK(!terrain->sunVsmStreamCertificateCurrent(authored,certificate));
        SunVsmEnvelopeBuilder staleManifest;
        AIVERSE_TEST_CHECK(!terrain->appendSunVsmStreamedBounds(staleManifest,generated,generatedSoil));
        AIVERSE_TEST_CHECK(terrain->buildSunVsmStreamManifest(authored,generated,generatedSoil));
        AIVERSE_TEST_CHECK(generated[0].bounds.lo.y<-.5f);
        AIVERSE_TEST_CHECK(terrain->sunVsmManifestHeightSamples()>0&&
            terrain->sunVsmManifestHeightSamples()<=initialSamples);
        AIVERSE_TEST_CHECK(terrain->buildSunVsmStreamManifest(authored,generated,generatedSoil));
        AIVERSE_TEST_CHECK(terrain->sunVsmManifestHeightSamples()==0);

        SunVsmEnvelopeBuilder editedManifest;
        AIVERSE_TEST_CHECK(terrain->appendSunVsmStreamedBounds(editedManifest,generated,generatedSoil));
        const auto edited=draw(terrain->sunVsmPresentationRevision());complete();
        AIVERSE_TEST_CHECK(edited.roster.complete&&!edited.roster.fullInvalidation&&
            edited.roster.unchanged==1&&edited.roster.added==1&&edited.roster.removed==1&&
            edited.roster.staticDirtyRegions==2&&edited.roster.dynamicDirtyRegions==0);
        const auto refused=draw(before);complete();
        AIVERSE_TEST_CHECK(!refused.roster.complete&&!refused.sampleBindingReady&&
            refused.roster.refusal==SunVsmCasterRefusal::Incomplete);
        const auto recovered=draw(terrain->sunVsmPresentationRevision());complete();
        AIVERSE_TEST_CHECK(recovered.roster.complete&&recovered.roster.fullInvalidation);
        // Real owner residency transitions, with a fixed authored envelope.
        // Frame both cells so the readback has nonvacuous affected pages.
        camera.target={24,0,8};camera.distance=56;
        struct StreamTables {
            SunVsmFrame frame{};
            std::vector<SunVsmBounds> excluded;
            std::array<std::array<std::vector<uint8_t>,kSunVsmLevels>,2> bytes;
            size_t reads=0;
            bool failed=false;
        };
        auto streamDraw=[&](bool split,int pageJobs=kSunVsmMaxPageJobs,
                const std::shared_ptr<StreamTables>& capture={}){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            renderer.beginScene(camera,W,H);
            TerrainMutationCoordinator::SunVsmStreamCertificate cert;
            SunVsmEnvelopeBuilder proof;SunVsmWorldBounds actualBounds;
            AIVERSE_TEST_CHECK(terrain->prepareSunVsmStreamCertificate(authored,proof,cert)&&
                proof.finish(actualBounds)&&sunVsmContainsBounds(stableBounds,actualBounds));
            AIVERSE_TEST_CHECK(renderer.setSunVsmSourceBounds(stableBounds.lo,stableBounds.hi));
            AIVERSE_TEST_CHECK(renderer.requestSunVsmLighting(2,0,split,pageJobs));
            terrain->drawSunVsmStreamed(renderer,authored,cert);
            renderer.render(output,&prisma);
            const auto* owner=renderer.sunVsmCasterPages();
            AIVERSE_TEST_CHECK(owner!=nullptr);
            const auto stats=owner->stats();
            renderer.resolvePrisma();gpu.endPass();
            if(capture&&stats.sampleBindingReady&&stats.depth.pendingPages==0&&
               (!split||stats.dynamicDepth.pendingPages==0)){
                const auto binding=owner->bindingForFrame(gpu.gpuSubmissionFence());
                AIVERSE_TEST_CHECK(binding.valid()&&binding.split()==split);
                capture->frame=binding.frame;
                const auto excluded=owner->roster().excludedLightBounds();
                capture->excluded.assign(excluded.begin(),excluded.end());
                for(int domain=0;domain<(split?2:1);++domain)
                    for(int l=0;l<kSunVsmLevels;++l){
                        gfx::TextureReadbackDesc desc;desc.arrayLayer=l;
                        const auto table=domain==0?binding.table:binding.dynamicTable;
                        AIVERSE_TEST_CHECK(gpu.readTextureAsync(table,desc,
                            [capture,domain,l](gfx::TextureReadbackResult image){
                                if(image.width!=128||image.height!=128||
                                   image.format!=gfx::PixelFormat::RGBA8||
                                   image.pixels.size()!=128u*128u*4u)capture->failed=true;
                                else capture->bytes[size_t(domain)][size_t(l)]=std::move(image.pixels);
                                ++capture->reads;
                            }));
                    }
            }
            AIVERSE_TEST_CHECK(gpu.gpuHealthy());return stats;
        };
        auto waitTables=[&](const std::shared_ptr<StreamTables>& tables,bool split){
            const size_t count=size_t(split?2:1)*kSunVsmLevels;
            for(int i=0;i<16&&tables->reads<count;++i){
                AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());gpu.endFrame();complete();
            }
            AIVERSE_TEST_CHECK(!tables->failed&&tables->reads==count&&tables->frame.valid());
        };
        auto settledTables=[&](bool split){
            for(int i=0;i<90;++i){
                auto tables=std::make_shared<StreamTables>();
                const auto st=streamDraw(split,kSunVsmMaxPageJobs,tables);complete();
                AIVERSE_TEST_CHECK(st.roster.complete&&st.depth.pagesFailed==0&&
                    (!split||st.dynamicDepth.pagesFailed==0));
                if(tables->frame.valid()){
                    waitTables(tables,split);
                    if(st.depth.requestMisses==0&&st.depth.jobsScheduled==0&&
                       (!split||(st.dynamicDepth.requestMisses==0&&st.dynamicDepth.jobsScheduled==0)))
                        return tables;
                }
            }
            throw std::runtime_error("VSM streamed page tables did not settle");
        };
        auto pin=[&](std::span<const world::Cell> cells){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            return terrain->publishVisible(gpu,terrainSpatial,cells,2,ids);
        };
        auto validEntry=[](const uint8_t* v){return v[3]>=128&&v[2]==0;};
        auto sameFrame=[](const SunVsmFrame& a,const SunVsmFrame& b){
            if(a.spaceRevision!=b.spaceRevision)return false;
            for(int l=0;l<kSunVsmLevels;++l)
                if(a.windows[size_t(l)].minX!=b.windows[size_t(l)].minX||
                   a.windows[size_t(l)].minY!=b.windows[size_t(l)].minY)return false;
            return true;
        };
        for(bool split:{false,true}){
            if(split&&gpu.maxFragmentTextureSlots()<=kSunVsmDynamicTableSlot)continue;
            const auto all=streamDraw(split);complete();
            AIVERSE_TEST_CHECK(all.roster.complete&&all.roster.casters==2&&all.roster.excludedSources==0);
            const auto initial=settledTables(split);
            const auto kept=terrain->clipmapResident(expected[0])->sunVsmPublicationGeneration();
            pin(std::span<const world::Cell>(expected.data(),1));complete();
            AIVERSE_TEST_CHECK(terrain->residentTiles()==1);
            // Zero new jobs isolates table invalidation from cache eviction.
            auto blocked=std::make_shared<StreamTables>();
            const auto missing=streamDraw(split,0,blocked);complete();waitTables(blocked,split);
            AIVERSE_TEST_CHECK(missing.roster.complete&&missing.roster.casters==1&&
                missing.roster.excludedSources==1&&!missing.roster.fullInvalidation&&missing.roster.unchanged==1);
            AIVERSE_TEST_CHECK(blocked->excluded.size()==1&&sameFrame(initial->frame,blocked->frame));
            AIVERSE_TEST_CHECK(pin(expected)==1);complete();
            AIVERSE_TEST_CHECK(terrain->clipmapResident(expected[0])->sunVsmPublicationGeneration()==kept);
            const auto restored=streamDraw(split,0);complete();
            AIVERSE_TEST_CHECK(restored.roster.complete&&restored.roster.casters==2&&
                restored.roster.excludedSources==0&&!restored.roster.fullInvalidation&&restored.roster.unchanged==1);
            const auto final=settledTables(split);
            AIVERSE_TEST_CHECK(final->excluded.empty()&&sameFrame(initial->frame,final->frame));
            for(int domain=0;domain<(split?2:1);++domain){
                size_t removed=0,preserved=0,recoveredPages=0;
                for(int l=0;l<kSunVsmLevels;++l)for(int y=0;y<128;++y)for(int x=0;x<128;++x){
                    const auto page=blocked->frame.fromKey({0,x,y,l});
                    const size_t offset=(size_t(y)*128+size_t(x))*4;
                    const auto* old=initial->bytes[size_t(domain)][size_t(l)].data()+offset;
                    const auto* now=blocked->bytes[size_t(domain)][size_t(l)].data()+offset;
                    const auto* end=final->bytes[size_t(domain)][size_t(l)].data()+offset;
                    if(sunVsmPageExcluded(page,blocked->excluded)){
                        AIVERSE_TEST_CHECK(!validEntry(now));
                        if(validEntry(old)){++removed;if(validEntry(end))++recoveredPages;}
                    }else if(validEntry(old)&&std::memcmp(old,now,4)==0)++preserved;
                }
                AIVERSE_TEST_CHECK(removed>0&&preserved>0&&recoveredPages>0);
            }
        }
        camera=savedCamera;
    }
    void budgetPolicy(bool split){
        if(split&&gpu.maxFragmentTextureSlots()<=kSunVsmDynamicTableSlot)return;
        settle(2,false,false,0,split);
        QualityGovernor governor;governor.reset(3,2,-1,0);
        const auto frozen=frame(3,false,false,true,false,0,false,split,governor.sunVsmPageJobs());complete();
        AIVERSE_TEST_CHECK(frozen.roster.complete&&!frozen.roster.fullInvalidation&&
            frozen.roster.dirtyRegions>0&&frozen.totalPageBudget==0&&
            frozen.depth.jobsScheduled==0&&frozen.dynamicDepth.jobsScheduled==0);
        const auto& dirty=split?frozen.dynamicDepth:frozen.depth;
        AIVERSE_TEST_CHECK(dirty.requestMisses>0&&dirty.pagesRendered==0);
        governor.reset(3,2,-1,8);
        size_t jobs=0;
        for(int i=0;i<4;++i){
            const auto limited=frame(3,false,false,true,false,0,false,split,governor.sunVsmPageJobs());complete();
            AIVERSE_TEST_CHECK(limited.roster.complete&&limited.totalPageBudget==8&&
                limited.depth.jobsScheduled+limited.dynamicDepth.jobsScheduled<=8&&
                limited.depth.pagesFailed==0&&limited.dynamicDepth.pagesFailed==0);
            jobs+=limited.depth.jobsScheduled+limited.dynamicDepth.jobsScheduled;
        }
        AIVERSE_TEST_CHECK(jobs>0);
        const auto recovered=settle(3,false,false,0,split);
        AIVERSE_TEST_CHECK(recovered.totalPageBudget==kSunVsmReferencePageBudget&&recovered.sampleBindingReady);
        settle(2,false,false,0,false);
        std::printf("PASS VSM page cap: %s zero-budget invalidation, 8-job cap and recovery\n",
            split?"split":"combined");
    }
    void splitCache(){
        if(gpu.maxFragmentTextureSlots()<=kSunVsmDynamicTableSlot){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{gfx::Device& d;~End(){d.endFrame();}} end{gpu};
            renderer.beginScene(camera,W,H);
            AIVERSE_TEST_CHECK(!renderer.requestSunVsmLighting(1,0,true));
            renderer.discardSceneSubmission();
            std::puts("SKIP split VSM colour: native device has fewer than 29 fragment texture slots");
            return;
        }
        // Mode switches must invalidate the old combined/static interpretation.
        const auto first=frame(2,false,false,true,false,0,false,true);complete();
        AIVERSE_TEST_CHECK(first.splitRequested&&first.roster.complete&&
            first.roster.staticFullInvalidation&&first.roster.dynamicFullInvalidation);
        const auto stable=settle(2,false,false,0,true);
        AIVERSE_TEST_CHECK(stable.splitRequested&&stable.sampleBindingReady&&
            stable.depth.depthBytesEstimate==size_t(64)*1024*1024&&
            stable.dynamicDepth.depthBytesEstimate==stable.depth.depthBytesEstimate);
        const auto splitImage=readFrame(2,false,true,true);
        // Previous stable receiver demand is consumed on the first moved frame.
        // Old/new dynamic bounds dirty only the dynamic atlas.
        const auto moved=frame(3,false,false,true,false,0,false,true);complete();
        AIVERSE_TEST_CHECK(moved.roster.complete&&!moved.roster.staticFullInvalidation&&
            moved.roster.staticDirtyRegions==0&&moved.roster.dynamicDirtyRegions>0&&
            moved.depth.pagesRendered==0&&moved.encodedStaticCasters==0&&
            moved.dynamicDepth.pagesRendered>0&&moved.dynamicDepth.pagesFailed==0&&
            moved.dynamicPageBudget==kSunVsmReferencePageBudget&&
            moved.depth.jobsScheduled+moved.dynamicDepth.jobsScheduled<=kSunVsmReferencePageBudget);
        settle(3,false,false,0,true);
        const auto removed=frame(3,true,false,true,false,0,false,true);complete();
        AIVERSE_TEST_CHECK(removed.roster.complete&&removed.roster.staticDirtyRegions==0&&
            removed.roster.dynamicDirtyRegions>0&&removed.roster.dynamicCasters==0&&
            removed.encodedStaticCasters==0&&removed.encodedDynamicCasters==0&&
            removed.dynamicDepth.pagesRendered>0);
        settle(3,true,false,0,true);
        // Incomplete masked domain refuses BOTH caches.
        const auto refused=frame(3,false,true,true,false,0,false,true);complete();
        AIVERSE_TEST_CHECK(!refused.roster.complete&&!refused.sampleBindingReady&&
            !renderer.sunVsmLightingStats().admitted&&
            refused.depth.residentPages==0&&refused.dynamicDepth.residentPages==0);
        settle(2,false,false,0,true);
        const auto reset=frame(2);complete();
        AIVERSE_TEST_CHECK(!reset.splitRequested&&reset.roster.fullInvalidation);
        settle(2);
        const auto combinedImage=readFrame(2,false,true);
        AIVERSE_TEST_CHECK(splitImage.size()==combinedImage.size());
        for(size_t i=0;i<splitImage.size();++i)
            AIVERSE_TEST_CHECK(std::abs(int(splitImage[i])-int(combinedImage[i]))<=1);
        std::puts("PASS split VSM: static cache reuse, dynamic move/remove, refusal, mode switch and RGBA8 parity");
    }
    void run(){
        const auto stable=settle(1);
        AIVERSE_TEST_CHECK(stable.roster.staticCasters>0&&stable.roster.dynamicCasters>0&&
                           stable.roster.unchanged==stable.roster.casters);
        AIVERSE_TEST_CHECK(stable.depth.depthBytesEstimate==size_t(64)*1024*1024);
        const auto* feedback=renderer.sunVsmReceiverFeedback();
        AIVERSE_TEST_CHECK(feedback&&feedback->stats().receiverRequests>0&&
                           feedback->stats().consumedFence>0&&
                           feedback->stats().readbackBytesPerCapture==960u*540u*4u&&
                           feedback->stats().targetBytesEstimate==960u*540u*8u&&
                           feedback->stats().feedbackWidth==W&&feedback->stats().feedbackHeight==H&&
                           !feedback->stats().downsampled&&!feedback->stats().expired);
        const auto baseline=readFrame(1,false,false);
        AIVERSE_TEST_CHECK(!renderer.sunVsmLightingStats().requested&&
                           renderer.sunVsmLightingStats().meshDraws==0&&renderer.sunVsmLightingStats().modelDraws==0);
        const auto virtualImage=readFrame(1,false,true);
        const auto virtualStats=renderer.sunVsmLightingStats();
        AIVERSE_TEST_CHECK(virtualStats.admitted&&virtualStats.meshDraws>0&&virtualStats.modelDraws>0);
        // Actual native colour, not just selected pipeline counters. The
        // small reference map and angled light should change shadow pixels.
        size_t changed=0,opaque=0;
        for(size_t i=0;i<baseline.size();i+=4){
            bool different=false;
            for(size_t c=0;c<3;++c)different|=std::abs(int(baseline[i+c])-int(virtualImage[i+c]))>2;
            changed+=different;opaque+=virtualImage[i+3]==255;
        }
        AIVERSE_TEST_CHECK(changed>0&&opaque==size_t(W)*H);
        const auto moved=frame(2);complete();
        AIVERSE_TEST_CHECK(moved.roster.complete&&!moved.roster.fullInvalidation&&
                           moved.roster.added>0&&moved.roster.removed>0&&
                           moved.roster.dirtyRegions>0&&moved.roster.unchanged>0);
        AIVERSE_TEST_CHECK(moved.depth.pagesRendered>0&&moved.depth.pagesFailed==0);
        const auto afterMove=settle(2);
        AIVERSE_TEST_CHECK(afterMove.depth.depthBytesEstimate==stable.depth.depthBytesEstimate);
        const auto removed=frame(2,true);complete();
        AIVERSE_TEST_CHECK(removed.roster.complete&&removed.roster.removed>0&&
                           removed.roster.added==0&&removed.roster.dynamicCasters==0);
        const auto afterRemoval=settle(2,true);
        AIVERSE_TEST_CHECK(afterRemoval.depth.pagesRendered==0);
        const auto refused=frame(2,false,true);complete();
        AIVERSE_TEST_CHECK(!refused.roster.complete&&!refused.sampleBindingReady&&
                           refused.roster.refusal==SunVsmCasterRefusal::UnsupportedMaterial);
        AIVERSE_TEST_CHECK(refused.depth.residentPages==0);
        const auto refusedStats=renderer.sunVsmLightingStats();
        AIVERSE_TEST_CHECK(refusedStats.requested&&!refusedStats.admitted&&
                           refusedStats.meshDraws==0&&refusedStats.modelDraws==0);
        const auto refusedOrdinary=readFrame(2,true,false);
        const auto refusedVirtual=readFrame(2,true,true);
        AIVERSE_TEST_CHECK(refusedOrdinary==refusedVirtual);
        const auto solid=readCoverage(1);
        cutMaskTexture();complete();
        const auto textureEdit=frame(2,false,true,true,false,2);complete();
        AIVERSE_TEST_CHECK(textureEdit.roster.complete&&!textureEdit.roster.fullInvalidation&&
                           textureEdit.roster.dirtyRegions>0&&textureEdit.roster.unchanged>0);
        const auto cut=readCoverage(2);
        requireRemovedCoverage(solid,cut);
        // Same texture handle and epoch, exact live U2 change still dirties
        // every affected page. Fully rejected card leaves only fixed casters.
        for(auto& m:masked)m.baseColor.w=0;
        const auto factorEdit=frame(2,false,true,true,false,2);complete();
        AIVERSE_TEST_CHECK(factorEdit.roster.complete&&!factorEdit.roster.fullInvalidation&&
                           factorEdit.roster.dirtyRegions>0);
        const auto empty=readCoverage(2);
        requireRemovedCoverage(cut,empty);
        const auto recovered=settle(2);
        AIVERSE_TEST_CHECK(recovered.roster.complete&&recovered.sampleBindingReady);
        borrowedReceiver();
        independentSecondaryFeedback();
        waterReceiver();
        splitCache();
        budgetPolicy(false);budgetPolicy(true);
        rigidPoseMotion();
        sharedLocalCasterPages();
        legacyLocalLightMap();
        legacyLocalSurface();
        certifiedPredeformedReceiver();
        certifiedCombinedVividReceiver();
        certifiedShaderAnimationReceiver();
        certifiedWindReceiver();
        finiteForestWindReceiver();
        finiteForestSceneOwner();
        finiteForestSceneOwner(true);
        finiteWorldForestOwner();
        finiteWorldForestOwner(true);
        opaquePreviewOwner();
        hybridShadowKernelProbe();
        residentSources();
#if defined(AIVERSE_SUN_VSM_TEST_STRATA)
        residentStrataSources();
        residentStrataSources(true);
        exactStrataReceiver();
        guaranteedCoarseSceneOwner();
#endif
        mutableTerrainSources();
        std::printf("PASS Renderer3D VSM caster pages %s: static=%zu, moved=%zu, removed=%zu, resident=%zu\n",
            gpu.info().name.c_str(),stable.roster.staticCasters,moved.roster.dirtyRegions,
            removed.roster.dirtyRegions,recovered.depth.residentPages);
    }
    void release(){
        if(!gpu.waitForResourceIdle())throw std::runtime_error("native device idle failed");
        if(residentScene&&rendererReady)residentScene->detachRenderer(renderer);
        AIVERSE_TEST_CHECK(localShadowUpload.shutdown());
        hybridProbeProducer.poll();
        AIVERSE_TEST_CHECK(hybridProbeProducer.drainRetiredAfterGpuIdle()&&hybridProbeProducer.shutdown());
        hybridProbeAtlas.releaseAfterIdle();
        for(auto& h:hybridProbeTextures)if(h.valid()){gpu.destroyTexture(h);h={};}
        if(rendererReady){renderer.clearDynamicGiOverlay();renderer.setModelEnvironment({});}
        if(localSurfaceGi.ready())AIVERSE_TEST_CHECK(localSurfaceGi.shutdownAfterGpuIdle());
        if(localSurfaceEnvironment.valid()){gpu.destroyTexture(localSurfaceEnvironment);localSurfaceEnvironment={};}
        if(rendererReady)renderer.shutdown();
#if defined(AIVERSE_SUN_VSM_TEST_STRATA)
        exactStrataPackets.clear();
        exactStrataSource.shutdown(gpu);
        if(exactStrataModel)releaseModel(gpu,*exactStrataModel);
#endif
        if(residentScene)residentScene->shutdown(gpu);
        if(terrain)terrain->shutdown(gpu,terrainSpatial);
        if(prismaReady)prisma.shutdown();
        if(model)releaseModel(gpu,*model);
        if(maskModel)releaseModel(gpu,*maskModel);
        for(auto& b:predeformedBuffers)if(b.valid())gpu.destroyBuffer(b);
        if(predeformedModel)releaseModel(gpu,*predeformedModel);
        AIVERSE_TEST_CHECK(combinedVividActor.shutdownAfterIdle());
        if(combinedVividModel)releaseModel(gpu,*combinedVividModel);
        if(shaderAnimatedModel)releaseModel(gpu,*shaderAnimatedModel);
        if(windModel)releaseModel(gpu,*windModel);
        if(finiteWindForest)finiteWindForest->releaseModels(gpu);
        if(finiteForestScene)finiteForestScene->releaseModels(gpu);
        if(finiteAsyncForestScene){finiteAsyncForestScene->shutdownAsync();finiteAsyncForestScene->releaseModels(gpu);}
        if(finiteForestWorld)finiteForestWorld->shutdown(gpu);
        if(partialForestWorld)partialForestWorld->shutdown(gpu);
        if(maskTexture.valid())gpu.destroyTexture(maskTexture);
        if(floor.vb.valid())gpu.destroyBuffer(floor.vb);
        if(floor.ib.valid())gpu.destroyBuffer(floor.ib);
        if(output.colorTarget.valid())gpu.destroyTexture(output.colorTarget);
        if(output.depthTarget.valid())gpu.destroyTexture(output.depthTarget);
        lifetime.retire();
    }
};
}
#if defined(AIVERSE_SUN_VSM_TEST_METAL) && defined(__APPLE__)
// aiverse_client_runtime brings PlatformMac.mm, whose main() calls aiverseMain: the test body becomes aiverseMain.
#define main() aiverseMain(int,char**)
#endif
int main(){
    {
        using namespace aiverse::render;
        const SunVsmAudience a{1,3,1,UINT32_MAX,0},b{1,4,1,UINT32_MAX,0};
        const SunVsmAudience restricted{1,4,1,1u,2};
        AIVERSE_TEST_CHECK(a.unrestricted()&&b.unrestricted()&&!restricted.unrestricted());
        AIVERSE_TEST_CHECK(a!=b&&a.sameAudience(b));
        AIVERSE_TEST_CHECK(sunVsmMayShareCasterPublication(a,b,10,10,2,2));
        AIVERSE_TEST_CHECK(!sunVsmMayShareCasterPublication(a,b,10,11,2,2));
        AIVERSE_TEST_CHECK(!sunVsmMayShareCasterPublication(a,restricted,10,10,2,2));
        AIVERSE_TEST_CHECK(!sunVsmMayShareCasterPublication({},b,10,10,2,2));
        SunVsmProjectionTracker tracker;
        const SunVsmWorldBounds bounds{{-10,-10,-10},{10,10,10}};
        AIVERSE_TEST_CHECK(tracker.update({0,1,0},bounds,1,a));
        const auto first=tracker.projection().spaceRevision;
        AIVERSE_TEST_CHECK(tracker.update({0,1,0},bounds,1,a)&&tracker.projection().spaceRevision==first);
        AIVERSE_TEST_CHECK(tracker.update({0,1,0},bounds,1,b)&&tracker.projection().spaceRevision!=first);
        const auto second=tracker.projection().spaceRevision;
        AIVERSE_TEST_CHECK(tracker.update({0,1,0},bounds,1,a)&&tracker.projection().spaceRevision!=second);
    }
    AIVERSE_TEST_CHECK(aiverse::render::sunVsmFullAudience(0,false,UINT32_MAX));
    AIVERSE_TEST_CHECK(!aiverse::render::sunVsmFullAudience(1,false,UINT32_MAX));
    AIVERSE_TEST_CHECK(!aiverse::render::sunVsmFullAudience(0,true,UINT32_MAX));
    AIVERSE_TEST_CHECK(!aiverse::render::sunVsmFullAudience(0,false,1u));
    AIVERSE_TEST_CHECK(aiverse::render::sunVsmFiniteOutline({.25f,.6f,1.f,.03f}));
    AIVERSE_TEST_CHECK(!aiverse::render::sunVsmFiniteOutline({1.f,1.f,1.f,-1.f}));
    std::unique_ptr<gfx::Device> device;
#if defined(AIVERSE_SUN_VSM_TEST_METAL)
    device=gfx::createMetalDevice(nullptr);
#elif defined(AIVERSE_SUN_VSM_TEST_VULKAN)
    std::string error;device=gfx::createVulkanDevice({},&error);
    if(!device){std::printf("SKIP Vulkan: %s\n",error.c_str());return 77;}
#else
#error "explicit native VSM test backend required"
#endif
    if(!device||!device->supportsPersistentDepthAtlas())return 1;
    Fixture fixture(*device);bool passed=false;
    try{AIVERSE_TEST_CHECK(fixture.init());fixture.run();passed=true;}
    catch(const std::exception& e){std::fprintf(stderr,"VSM renderer fixture: %s: %s\n",e.what(),device->lastError().c_str());}
    try{fixture.release();}
    catch(const std::exception& e){std::fprintf(stderr,"VSM renderer fixture release: %s\n",e.what());passed=false;}
    return passed?0:1;
}
