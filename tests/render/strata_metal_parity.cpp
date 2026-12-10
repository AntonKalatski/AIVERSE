// Real Metal Strata diagnostic culling against the CPU planView oracle.
// The normal Renderer3D remains the sole production draw owner.
// Opt-in native test; requires a macOS Metal layer, NOT a recording RHI.
#include "engine/render/StrataGpuCulling.h"
#include "engine/render/StrataSpatialAdaptive.h"
#include "engine/render/StrataMetalIcbArguments.h"
#include "engine/render/StrataMetalIcbProbe.h"
#include "engine/render/StrataSpatialIndirectProbe.h"
#include "engine/render/StrataGpuScene.h"
#include "engine/render/GlobalGeometryPool.h"
#include "engine/platform/Platform.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace aiverse;
using namespace aiverse::render;
using namespace aiverse::render::strata;

namespace {
struct Fixture {
    gfx::Device* device = nullptr;
    Model model;
    ModelAsset source;
    GpuMetadataScene gpu;
    GpuClusterCulling culling;
    SpatialSnapshotGpu ownedSpatial{SpatialSnapshotGpuLimits{16,8u*1024u*1024u,UINT64_MAX}};
    bool ownedReuseSubmitted=false;
    uint32_t verifiedStep=0,icbStep=0;
    MetalIcbArguments icbArguments;
    StrataMetalIcbProbe icbProbe;
    bool requireIcbExecution=false;
    uint32_t rasterStep=0;
    gfx::ShaderHandle icbShader{};
    gfx::PipelineHandle icbPipeline{};
    gfx::TextureHandle icbColor{},icbDepth{};
    std::array<std::vector<uint8_t>,4> rasterCaptures{};
    gfx::BufferHandle icbCommands{},icbStatus{};
    SpatialDiagnosticInput verifiedInput{};
    std::vector<gfx::BufferHandle> spatialScratch;
    SpatialDiagnosticInput persistentInput{};
    std::array<spatial::GpuBounds,16> persistentBounds{};
    uint32_t persistentStep=0;
    uint64_t spatialFence=0;
    uint32_t frameCount = 0;
    int requested = 0, received = 0;
    uint32_t pooledIndexBase = 0;
    bool failed = false, submitted = false;
    std::string failure;

    void fail(const std::string& reason) {
        if (failed) return;
        failed = true;
        failure = reason;
        std::fprintf(stderr, "[strata-metal] FAIL: %s\n", reason.c_str());
    }

    bool initialize(gfx::Device& dev) {
        device = &dev;
        if (dev.info().backend != gfx::Backend::Metal || !dev.supportsCompute()) {
            fail("Metal compute unavailable");
            return false;
        }

        // Source positions and indices are ordinary immutable model data.
        // Upload through the original GlobalGeometryPool, not a Strata pool.
        model.vertices.resize(4);
        model.vertices[0].pos = {-0.5f, -0.5f, 0.4f};
        model.vertices[1].pos = { 0.5f, -0.5f, 0.4f};
        model.vertices[2].pos = {-0.5f,  0.5f, 0.4f};
        model.vertices[3].pos = { 0.5f,  0.5f, 0.4f};
        model.indices = {0, 1, 2, 1, 3, 2};
        model.nodes.resize(1);model.nodes[0].mesh=0;
        model.order={0};model.bindWorld={mat4::identity()};
        model.meshes.resize(1);model.materials.resize(1);
        aiverse::render::Primitive original;original.indexCount=6;original.vertexCount=4;original.material=0;
        model.meshes[0].primitives.push_back(original);
        if (!uploadModelToGeometryPool(dev, model)) {
            fail("shared pool upload failed (set AIVERSE_METAL_CPU_MDI=1)");
            return false;
        }

        ModelPrimitiveAsset primitive;
        primitive.mesh = 0;
        primitive.primitive = 0;
        primitive.material = 0;
        Asset& asset = primitive.geometry;
        // Parent first; its two leaf children represent the same surface.
        // Projected error 0.25 produces two leaves with a small threshold,
        // while a large threshold selects the resident parent.
        asset.indices = {0, 1, 2, 0, 1, 2, 1, 3, 2};
        asset.roots = {0};
        asset.nodes.resize(3);
        asset.bounds.resize(3);
        for (uint32_t i = 0; i != 3; ++i) {
            auto& n = asset.nodes[i];
            n.resident = true;
            n.materialGroup = 0;
            n.indexCount = 3;
            n.firstIndex = 3 * i;
        }
        asset.nodes[0].firstChild = 1;
        asset.nodes[0].childCount = 2;
        asset.nodes[0].geometricError = 0.25f;
        asset.bounds[0] = {{-0.5f, -0.5f, 0.2f}, {0.5f, 0.5f, 0.8f}};
        asset.bounds[1] = {{-0.5f, -0.5f, 0.2f}, {0.0f, 0.5f, 0.8f}};
        asset.bounds[2] = {{0.0f, -0.5f, 0.2f}, {0.5f, 0.5f, 0.8f}};
        source.primitives.push_back(std::move(primitive));
        if (!gpu.stage(dev, "fixture", model, source) ||
            !gpu.find("fixture", model).valid()) {
            fail("version-2 shared-pool metadata staging failed");
            return false;
        }
        GpuMetadataScene::IndexBinding binding;
        if (!gpu.indexBinding("fixture", model, binding) ||
            !binding.valid()) {
            fail("no pooled auxiliary Strata index binding");
            return false;
        }
        pooledIndexBase = binding.firstIndex;
        return true;
    }

    void submitCase(const char* name, const GpuPassConfig& pass,
                    const std::vector<GpuSceneInstance>& instances,
                    uint32_t expectedProduced, bool expectOverflow = false) {
        if (failed || !device) return;
        GpuSelectionSubmission submission;
        const gfx::BufferHandle metadata = gpu.find("fixture", model);
        if (!culling.dispatch(*device, metadata, instances, pass,
                              device->frameSerial(), submission)) {
            fail(std::string(name) + ": GPU dispatch / MSL compile failed: " +
                 device->lastError());
            return;
        }
        ++requested;
        const bool accepted = culling.requestReadback(*device, submission,
            [this, name = std::string(name), pass, instances,
             expectedProduced, expectOverflow](GpuSelectionReadback readback) {
                ++received;
                if (failed) return;
                if (expectOverflow) {
                    if (readback.status != GpuSelectionReadback::Status::Overflow)
                        fail(name + ": expected GPU overflow flag");
                    else
                        std::printf("[strata-metal] PASS: %s overflow correctly rejected\n",
                                    name.c_str());
                    return;
                }
                if (!readback.valid() ||
                    readback.counters.produced != expectedProduced) {
                    fail(name + ": GPU status invalid or unexpected cluster count " +
                         std::to_string(readback.counters.produced));
                    return;
                }
                std::string reason;
                if (!compareGpuSelection(source, instances, pass,
                        pooledIndexBase, readback, &reason)) {
                    fail(name + ": GPU/CPU mismatch: " + reason);
                    return;
                }
                std::printf("[strata-metal] PASS: %s selected=%u examined=%u\n",
                            name.c_str(), readback.counters.produced,
                            readback.counters.examined);
            });
        if (!accepted) fail(std::string(name) + ": async readback scheduling failed");
    }

    void submitSpatialCase(const GpuPassConfig& pass) {
        if(failed||!device)return;
        auto& dev=*device;
        const std::vector<GpuSceneInstance> instances{
            makeGpuSceneInstance(mat4::identity(),0,2001),
            makeGpuSceneInstance(mat4::translate({12,0,0}),0,2002)};
        const std::array<spatial::GpuBounds,2> bounds{{
            {{-.5f,-.5f,.2f,0},{.5f,.5f,.8f,0}},
            {{11.5f,-.5f,.2f,0},{12.5f,.5f,.8f,0}}}};
        const auto plan=spatial::planMortonBvh(2);
        auto allocate=[&](size_t size,const void* initial=nullptr){
            gfx::BufferDesc desc{};
            desc.type=gfx::BufferType::Storage;desc.size=size;desc.data=initial;
            auto h=dev.createBuffer(desc);if(h.valid())spatialScratch.push_back(h);
            return h;
        };
        SpatialDiagnosticInput input{};
        input.metadata=gpu.find("fixture",model);
        input.build={allocate(sizeof(bounds),bounds.data()),
            allocate(2*sizeof(spatial::MortonKey)),allocate(2*sizeof(spatial::MortonKey)),
            allocate(plan.leaves*sizeof(spatial::GpuWideNode)),
            allocate(2*sizeof(spatial::GpuGridEntry)),allocate(plan.nodes*sizeof(spatial::GpuWideNode))};
        input.indices=allocate(2*sizeof(uint32_t));
        input.counters=allocate(sizeof(spatial::GpuQueryCounters));
        input.mask=allocate(3*sizeof(uint32_t));
        input.domain={{-1,-1,-1,0},{13,1,1,0}};
        input.query.info={2,uint32_t(spatial::QueryMode::Frustum),6,0};
        input.query.planes={{{1,0,0,1},{-1,0,0,1},{0,1,0,1},
                            {0,-1,0,1},{0,0,1,1},{0,0,-1,1}}};
        input.frameSerial=dev.frameSerial();input.topologyRevision=1;
        input.maxLogicalBytes=spatialDiagnosticLogicalBytes(plan);input.maxBuildWork=plan.buildWork;
        GpuSelectionSubmission selection;
        if(culling.dispatchSpatialDiagnostic(dev,input.metadata,instances,pass,input,selection)){
            fail("uncertified spatial diagnostic accepted");return;
        }
        // Hand-authored source and identity view certify the exact union of
        // all selectable nodes and legacy six-plane clip volume.
        input.certified=true;
        if(!culling.dispatchSpatialDiagnostic(dev,input.metadata,instances,pass,input,selection)||
           !selection.spatialPrefilterApplied||selection.indirect.valid()){
            fail("spatial diagnostic dispatch failed: "+dev.lastError());return;
        }
        spatialFence=dev.gpuSubmissionFence();
        ++requested;
        if(!culling.requestReadback(dev,selection,[this,instances,pass](GpuSelectionReadback readback){
            ++received;
            std::string reason;
            if(!compareGpuSelection(source,instances,pass,pooledIndexBase,readback,&reason)||
               readback.counters.produced!=2||readback.counters.examined!=3)
                fail("spatial diagnostic cluster parity: "+reason);
            else std::printf("[strata-metal] PASS: Morton spatial prefilter cluster parity\n");
        }))fail("spatial diagnostic readback scheduling failed");
        ++requested;
        if(!dev.readBufferAsync(input.mask,3*sizeof(uint32_t),[this](std::vector<uint8_t> bytes){
            ++received;
            std::array<uint32_t,3> mask{};
            if(bytes.size()!=sizeof(mask)){fail("spatial mask readback size");return;}
            std::memcpy(mask.data(),bytes.data(),sizeof(mask));
            if(mask!=std::array<uint32_t,3>{0,1,0})fail("spatial mask membership");
        }))fail("spatial mask readback scheduling failed");
    }

    void submitPersistentCase(gfx::Device& dev) {
        using Route=spatial::MortonSnapshotRoute;
        const auto plan=spatial::planMortonBvh(16);
        auto allocate=[&](size_t size,const void* initial=nullptr){
            gfx::BufferDesc desc{};
            desc.type=gfx::BufferType::Storage;desc.size=size;desc.data=initial;
            auto h=dev.createBuffer(desc);if(h.valid())spatialScratch.push_back(h);
            return h;
        };
        auto& input=persistentInput;
        auto& update=input.persistent;
        auto bound=[&](uint32_t i,float x){
            persistentBounds[i]={{x-.5f,-.5f,.2f,0},{x+.5f,.5f,.8f,0}};
        };
        Route expected=Route::Reuse;
        update.dirtyCount=0;update.completeDirty=false;
        if(persistentStep==0){
            for(uint32_t i=0;i<16;++i)bound(i,i?12.f+2.f*i:0.f);
            input.metadata=gpu.find("fixture",model);
            input.build={allocate(sizeof(persistentBounds),persistentBounds.data()),
                allocate(16*sizeof(spatial::MortonKey)),allocate(16*sizeof(spatial::MortonKey)),
                allocate(plan.leaves*sizeof(spatial::GpuWideNode)),
                allocate(16*sizeof(spatial::GpuGridEntry)),allocate(plan.nodes*sizeof(spatial::GpuWideNode))};
            input.indices=allocate(16*4);input.counters=allocate(sizeof(spatial::GpuQueryCounters));
            input.mask=allocate(17*4);input.inverse=allocate(16*4);input.dirtyOrdinals=allocate(16*4);
            input.dirtyFlags=allocate((plan.leaves+1)*4);
            input.domain={{-1,-1,-1,0},{50,1,1,0}};
            input.query.info={16,uint32_t(spatial::QueryMode::Frustum),6,0};
            input.topologyRevision=1;input.certified=true;
            input.maxLogicalBytes=spatialPersistentLogicalBytes(plan);
            input.maxBuildWork=plan.buildWork+16;
            update.stamp={17,1,1,1,0,16};expected=Route::Rebuild;
        }else if(persistentStep==2){
            bound(1,.25f);
            const uint32_t dirty=1;
            if(!dev.updateStorageBufferChecked(input.build.source,persistentBounds.data(),sizeof(persistentBounds))||
               !dev.updateStorageBufferChecked(input.dirtyOrdinals,&dirty,sizeof(dirty))){
                fail("persistent dirty upload");return;
            }
            update.stamp.previousGeometry=1;update.stamp.geometry=2;
            update.completeDirty=true;update.dirtyCount=1;expected=Route::DirtyRefit;
        }else if(persistentStep==3){
            bound(0,12.f);
            if(!dev.updateStorageBufferChecked(input.build.source,persistentBounds.data(),sizeof(persistentBounds))){
                fail("persistent full refit upload");return;
            }
            update.stamp.previousGeometry=3;update.stamp.geometry=4;expected=Route::FullRefit;
        }else if(persistentStep==4){
            ++update.stamp.storage;expected=Route::Rebuild;
        }
        GpuPassConfig pass{};
        const float cameraX=persistentStep==5?12.f:0.f;
        pass.viewProjection=mat4::translate({-cameraX,0,0});
        pass.width=800;pass.height=600;pass.clipDepthZeroToOne=dev.info().clipDepthZeroToOne;
        pass.errorThresholdPixels=1.f;pass.maxOutputClusters=16;
        input.query.planes={{{1,0,0,1-cameraX},{-1,0,0,1+cameraX},{0,1,0,1},
                            {0,-1,0,1},{0,0,1,1},{0,0,-1,1}}};
        input.frameSerial=dev.frameSerial();
        std::vector<GpuSceneInstance> instances;
        std::array<uint32_t,17> expectedMask{};
        uint32_t visible=0;
        for(uint32_t i=0;i<16;++i){
            const auto& b=persistentBounds[i];
            const float x=(b.lo[0]+b.hi[0])*.5f;
            instances.push_back(makeGpuSceneInstance(mat4::translate({x,0,0}),0,3000+i));
            if(spatial::gpuQueryVisible(b,input.query)){expectedMask[i+1]=1;++visible;}
        }
        GpuSelectionSubmission selection;
        if(!culling.dispatchSpatialDiagnostic(dev,input.metadata,instances,pass,input,selection)||
           !selection.spatialPrefilterApplied||selection.spatialMaintenance!=expected||selection.indirect.valid()){
            fail("persistent spatial route/dispatch failed: "+dev.lastError());return;
        }
        spatialFence=dev.gpuSubmissionFence();
        ++requested;
        if(!culling.requestReadback(dev,selection,[this,instances,pass,visible](GpuSelectionReadback readback){
            ++received;
            std::string reason;
            if(!compareGpuSelection(source,instances,pass,pooledIndexBase,readback,&reason)||
               readback.counters.produced!=2*visible||readback.counters.examined!=3*visible)
                fail("persistent cluster parity: "+reason);
        }))fail("persistent cluster readback");
        ++requested;
        if(!dev.readBufferAsync(input.mask,sizeof(expectedMask),[this,expectedMask](std::vector<uint8_t> bytes){
            ++received;
            std::array<uint32_t,17> mask{};
            if(bytes.size()!=sizeof(mask)){fail("persistent mask readback size");return;}
            std::memcpy(mask.data(),bytes.data(),sizeof(mask));
            if(mask!=expectedMask)fail("persistent mask parity");
        }))fail("persistent mask readback");
        ++persistentStep;
    }

    // Three independent acceleration snapshots in one GPU frame. Fourth
    // request must refuse rather than overwrite any leased slot.
    // The small immutable fixture is an explicit test-only certification.
    void submitOwnedCase(gfx::Device& dev,bool reuse) {
        GpuPassConfig pass{};
        pass.viewProjection=mat4::identity();
        pass.width=800;pass.height=600;
        pass.clipDepthZeroToOne=dev.info().clipDepthZeroToOne;
        pass.errorThresholdPixels=1.f;pass.maxOutputClusters=64;
        std::vector<GpuSceneInstance> instances;
        for(uint32_t i=0;i<16;++i)
            instances.push_back(makeGpuSceneInstance(mat4::translate(
                {i<8?0.f:12.f,0.f,0.f}),0,2000+i));
        const auto expected=reuse?spatial::MortonSnapshotRoute::Reuse:
            spatial::MortonSnapshotRoute::Rebuild;
        for(uint32_t i=0;i<(reuse?1u:3u);++i){
            GpuSelectionSubmission selection;
            if(!ownedSpatial.dispatch(dev,gpu,"fixture",model,source,instances,pass,
                1,1,true,selection)||!selection.spatialPrefilterApplied||
                selection.indirect.valid()||selection.spatialMaintenance!=expected){
                fail("owned spatial route/dispatch");return;
            }
            ++requested;
            if(!ownedSpatial.requestReadback(dev,selection,[this,instances,pass](GpuSelectionReadback result){
                ++received;
                std::string reason;
                if(!compareGpuSelection(source,instances,pass,pooledIndexBase,result,&reason)||
                    result.counters.produced!=16||result.counters.examined!=24)
                    fail("owned spatial parity: "+reason);
            })) {fail("owned spatial readback");return;}
        }
        if(!reuse){
            GpuSelectionSubmission refused;
            if(ownedSpatial.dispatch(dev,gpu,"fixture",model,source,instances,pass,1,1,true,refused)||
                refused.valid()||!ownedSpatial.accelerationLogicalBytes()||
                ownedSpatial.accelerationLogicalBytes()>8u*1024u*1024u)
                fail("owned spatial busy slot or budget admission");
        }
    }

    // Fault injection: all three probes have the same negative spatial
    // mask. Fine visible and fine outside both require legacy refinement;
    // only coarse outside can skip its root after the exact GPU check.
    void submitVerifiedCase(gfx::Device& dev){
        const auto plan=spatial::planMortonBvh(1);
        auto& input=verifiedInput;
        if(!verifiedStep){
            const spatial::GpuBounds wrong{{11.5f,-.5f,.2f,0},{12.5f,.5f,.8f,0}};
            auto allocate=[&](size_t size,const void* initial=nullptr){
                gfx::BufferDesc desc{};desc.type=gfx::BufferType::Storage;
                desc.size=size;desc.data=initial;
                auto h=dev.createBuffer(desc);if(h.valid())spatialScratch.push_back(h);return h;
            };
            input.metadata=gpu.find("fixture",model);
            input.build={allocate(sizeof(wrong),&wrong),allocate(sizeof(spatial::MortonKey)),
                allocate(sizeof(spatial::MortonKey)),allocate(plan.leaves*sizeof(spatial::GpuWideNode)),
                allocate(sizeof(spatial::GpuGridEntry)),allocate(plan.nodes*sizeof(spatial::GpuWideNode))};
            input.indices=allocate(4);input.counters=allocate(sizeof(spatial::GpuQueryCounters));
            input.mask=allocate(8);input.domain=wrong;
            input.query.info={1,uint32_t(spatial::QueryMode::Frustum),6,0};
            input.query.planes={{{1,0,0,1},{-1,0,0,1},{0,1,0,1},
                                {0,-1,0,1},{0,0,1,1},{0,0,-1,1}}};
            input.topologyRevision=1;input.certified=true;input.verifyNegativeMask=true;
            input.maxLogicalBytes=spatialDiagnosticLogicalBytes(plan);
            input.maxBuildWork=plan.buildWork;
        }
        input.frameSerial=dev.frameSerial();
        GpuPassConfig pass{};
        pass.viewProjection=mat4::identity();pass.width=800;pass.height=600;
        pass.clipDepthZeroToOne=dev.info().clipDepthZeroToOne;
        pass.errorThresholdPixels=verifiedStep==2?5000.f:1.f;
        pass.maxOutputClusters=8;
        const std::vector<GpuSceneInstance> instances{makeGpuSceneInstance(
            mat4::translate({verifiedStep?12.f:0.f,0,0}),0,8001)};
        GpuSelectionSubmission selection;
        if(!culling.dispatchSpatialDiagnostic(dev,input.metadata,instances,pass,input,selection)||
           !selection.spatialPrefilterApplied||selection.indirect.valid()){
            fail("verified negative Metal dispatch: "+dev.lastError());return;
        }
        spatialFence=dev.gpuSubmissionFence();
        const uint32_t produced=verifiedStep?0u:2u,examined=verifiedStep==2?0u:3u;
        ++requested;
        if(!culling.requestReadback(dev,selection,[this,instances,pass,produced,examined](GpuSelectionReadback read){
            ++received;std::string reason;
            if(!compareGpuSelection(source,instances,pass,pooledIndexBase,read,&reason)||
               read.counters.produced!=produced||read.counters.examined!=examined)
                fail("verified negative Metal selection parity: "+reason);
        }))fail("verified negative Metal readback");
        ++requested;
        if(!dev.readBufferAsync(input.mask,8,[this](std::vector<uint8_t> bytes){
            ++received;std::array<uint32_t,2> mask{};
            if(bytes.size()!=sizeof(mask)){fail("verified Metal mask size");return;}
            std::memcpy(mask.data(),bytes.data(),sizeof(mask));
            if(mask!=std::array<uint32_t,2>{0,0})fail("expected negative Metal mask");
        }))fail("verified Metal mask readback");
        ++verifiedStep;
    }

    // Real Metal conversion of verified selection ranges into the existing
    // 20-byte ICB argument ABI. No ICB execution and no new raster owner.
    void submitIcbArgumentCase(gfx::Device& dev){
        if(!icbCommands.valid()){
            gfx::BufferDesc desc{};desc.type=gfx::BufferType::Storage;
            desc.usage=gfx::Usage::Immutable;
            desc.size=8*sizeof(gfx::DrawIndexedIndirectCommand);
            icbCommands=dev.createBuffer(desc);desc.size=sizeof(uint32_t);
            icbStatus=dev.createBuffer(desc);
            if(!icbCommands.valid()||!icbStatus.valid()){fail("Metal ICB scratch allocation");return;}
        }
        auto& input=verifiedInput;input.frameSerial=dev.frameSerial();
        GpuPassConfig pass{};
        pass.viewProjection=mat4::identity();pass.width=800;pass.height=600;
        pass.clipDepthZeroToOne=dev.info().clipDepthZeroToOne;
        pass.errorThresholdPixels=1.f;pass.maxOutputClusters=icbStep==2?1u:8u;
        const std::vector<GpuSceneInstance> instances{makeGpuSceneInstance(
            mat4::translate({icbStep==1?12.f:0.f,0,0}),0,8101)};
        GpuMetadataScene::IndexBinding binding;
        VulkanIndirectContract contract;GpuPassConfig guarded{};
        if(!gpu.indexBinding("fixture",model,binding)||
           !prepareMetalIcbProbeContract(dev,model,source,binding,pass,contract,guarded)){
            fail("Metal ICB pooled preflight");return;
        }
        GpuSelectionSubmission selection;
        if(!culling.dispatchSpatialDiagnostic(dev,input.metadata,instances,pass,input,selection)){
            fail("Metal ICB verified selection");return;
        }
        spatialFence=dev.gpuSubmissionFence();
        MetalIcbArgumentParams params{selection.capacity,8,binding.firstIndex,binding.indexCount,
            contract.originalFirstIndex,contract.originalIndexCount,uint32_t(contract.pooledBaseVertex),
            instances[0].instanceToken,contract.primitiveOrdinal,contract.expectedMaterial};
        // Test-only wrong owner token: the GPU must replace even a valid
        // selected frontier with the original primitive, never a partial draw.
        const bool wrongToken=icbStep==3;
        if(wrongToken)++params.token;
        if(!icbArguments.dispatch(dev,selection,params,icbCommands,icbStatus)){
            fail("Metal ICB argument conversion");return;
        }
        struct Reads{GpuSelectionReadback selection;std::vector<uint8_t> bytes;uint32_t status=UINT32_MAX;uint32_t ready=0;};
        auto reads=std::make_shared<Reads>();
        const bool overflow=icbStep==2;
        const uint32_t expected=icbStep==1?0u:2u;
        guarded.maxOutputClusters=params.commandCapacity;
        const auto check=[this,reads,instances,pass,guarded,overflow,wrongToken,expected](){
            ++received;
            if(++reads->ready!=3)return;
            auto commandOracle=reads->selection;
            if(wrongToken){
                commandOracle.status=GpuSelectionReadback::Status::Invalid;
                commandOracle.counters.invalid=1;
            }
            if(reads->status!=uint32_t(overflow||wrongToken)||
               reads->selection.counters.produced!=expected||
               (overflow?reads->selection.status!=GpuSelectionReadback::Status::Overflow:
                !compareGpuSelection(source,instances,pass,pooledIndexBase,reads->selection))||
               !validateSpatialIndirectBytes(reads->bytes,commandOracle,guarded))
                fail("Metal ICB selection/command/fallback mismatch");
        };
        ++requested;
        if(!culling.requestReadback(dev,selection,[reads,check](GpuSelectionReadback r){
            reads->selection=std::move(r);check();
        })){fail("Metal ICB selection readback");return;}
        ++requested;
        if(!dev.readBufferAsync(icbCommands,8*sizeof(gfx::DrawIndexedIndirectCommand),
            [reads,check](std::vector<uint8_t> b){reads->bytes=std::move(b);check();})){
            fail("Metal ICB command readback");return;
        }
        ++requested;
        if(!dev.readBufferAsync(icbStatus,sizeof(uint32_t),[reads,check](std::vector<uint8_t> b){
            if(b.size()==sizeof(uint32_t))std::memcpy(&reads->status,b.data(),sizeof(uint32_t));
            check();
        })){fail("Metal ICB status readback");return;}
        ++icbStep;
    }

    // Dedicated RHI acceptance: ordinary source, selected ICB, overflow
    // ICB, empty ICB. A simple texture-free shader consumes the actual
    // 36-float row ABI and pooled vertex/index buffers. Not PBR parity.
    void submitIcbRasterCase(gfx::Device& dev){
        constexpr int extent=64;
        if(!icbPipeline.valid()){
            if(!dev.supportsGpuEncodedIcb()){fail("required Metal GPU ICB unavailable");return;}
            gfx::ShaderDesc sh{};
            sh.msl=R"MSL(
#define GPU_INSTANCE_BUFFER 1
#include <metal_stdlib>
using namespace metal;
struct In{float3 pos [[attribute(0)]];};
struct Row{float4x4 world;float4 tint;float4 rest[4];};
struct Out{float4 position [[position]];float4 color;};
vertex Out vs_main(In v [[stage_in]],device const Row* rows [[buffer(1)]],uint i [[instance_id]]){
    Out o;o.position=rows[i].world*float4(v.pos,1);o.color=rows[i].tint;return o;
}
fragment float4 fs_main(Out o [[stage_in]]){return o.color;}
)MSL";
            sh.uniformSlots=8;sh.label="STRATA ICB row parity";
            icbShader=dev.createShader(sh);
            gfx::PipelineDesc pd{};pd.shader=icbShader;
            pd.attrCount=1;pd.attrs[0]={0,gfx::VertexFormat::Float3,uint32_t(offsetof(ModelVertex,pos))};
            pd.stride=sizeof(ModelVertex);pd.indexType=gfx::IndexType::UInt32;
            pd.cull=gfx::CullMode::None;pd.depthTest=false;pd.depthWrite=false;
            pd.colorFormat=gfx::PixelFormat::RGBA8;pd.label="STRATA ICB probe";
            icbPipeline=dev.createPipeline(pd);
            gfx::TextureDesc rt{};rt.width=rt.height=extent;rt.renderTarget=true;rt.mipLevels=1;
            icbColor=dev.createTexture(rt);rt.format=gfx::PixelFormat::Depth;icbDepth=dev.createTexture(rt);
            if(!icbShader.valid()||!icbPipeline.valid()||!icbColor.valid()||!icbDepth.valid()){
                fail("ICB raster fixture allocation");return;
            }
        }
        GpuPassConfig pass{};pass.viewProjection=mat4::identity();
        pass.width=pass.height=extent;pass.clipDepthZeroToOne=dev.info().clipDepthZeroToOne;
        pass.errorThresholdPixels=.01f;pass.maxOutputClusters=rasterStep==2?1u:8u;
        const auto instance=makeGpuSceneInstance(mat4::translate({rasterStep==3?12.f:.125f,0,0}),0,8201);
        MetalIcbInstanceRow row{};
        std::memcpy(row.data(),instance.objectToWorld,sizeof(instance.objectToWorld));
        row[16]=1.f;row[17]=.5f;row[18]=.25f;row[19]=1.f;
        if(rasterStep){
            auto& input=verifiedInput;input.frameSerial=dev.frameSerial();
            GpuSelectionSubmission selection;
            if(!culling.dispatchSpatialDiagnostic(dev,input.metadata,{instance},pass,input,selection)){
                fail("ICB raster selection");return;
            }
            spatialFence=dev.gpuSubmissionFence();
            auto forged=selection;++forged.capacity;
            auto badRow=row;badRow[12]+=.25f;
            if(icbProbe.prepare(dev,culling,gpu,"fixture",model,source,instance,pass,forged,row)||
               icbProbe.prepare(dev,culling,gpu,"fixture",model,source,instance,pass,selection,badRow)||
               !icbProbe.prepare(dev,culling,gpu,"fixture",model,source,instance,pass,selection,row)||
               !icbProbe.matches(dev,gpu,"fixture",model,source,instance,pass,row)||
               icbProbe.matches(dev,gpu,"fixture",model,source,instance,pass,badRow)){
                fail("ICB receipt admission");return;
            }
            auto otherView=pass;otherView.errorThresholdPixels*=2;
            if(icbProbe.matches(dev,gpu,"fixture",model,source,instance,otherView,row)){
                fail("ICB accepted changed view");return;
            }
        }
        gfx::RenderTargetPassDesc target{};target.colorCount=1;target.colors[0].texture=icbColor;
        target.colors[0].clear=true;target.colors[0].clearColor[3]=1.f;
        target.depth.texture=icbDepth;target.depth.clear=true;
        if(!dev.beginRenderTargets(target)){fail("ICB raster render target");return;}
        dev.setViewport({0,0,extent,extent});dev.setPipeline(icbPipeline);
        dev.setVertexBuffer(model.vb);dev.setIndexBuffer(model.ib);
        std::array<float,36> uniform{};
        dev.setGpuIcbUniformBinding(true);
        for(int i=1;i<8;++i)dev.setUniforms(i,uniform.data(),sizeof(uniform));
        bool ok=true;
        if(!rasterStep){
            dev.setUniforms(0,row.data(),sizeof(row));
            ok=dev.drawIndexedChecked(6,model.gpuFirstIndex,int32_t(model.gpuBaseVertex),1,true);
        }else{
            ok=icbProbe.execute(dev,gpu,"fixture",model,source,instance,pass,row)&&
               !icbProbe.execute(dev,gpu,"fixture",model,source,instance,pass,row);
        }
        dev.setGpuIcbUniformBinding(false);dev.endPass();
        if(!ok){fail("ICB raster execution: "+dev.lastError());return;}
        spatialFence=dev.gpuSubmissionFence();
        const uint32_t step=rasterStep++;
        ++requested;
        if(!dev.readTextureAsync(icbColor,{},[this,step](gfx::TextureReadbackResult r){
            ++received;
            if(!r.success()||r.width!=64||r.height!=64||r.format!=gfx::PixelFormat::RGBA8||
               r.pixels.size()!=64u*64u*4u){fail("ICB raster readback");return;}
            rasterCaptures[step]=std::move(r.pixels);
            if(step==3){
                const auto& base=rasterCaptures[0];const auto& empty=rasterCaptures[3];
                if(base==empty||rasterCaptures[1]!=base||rasterCaptures[2]!=base)
                    fail("Metal ICB native pixel parity");
                else std::puts("[strata-metal] ICB selected/fallback/empty pixel parity PASS");
            }
        }))fail("ICB raster capture scheduling");
    }

    void frame(gfx::Device& dev) {
        ++frameCount;
        if (failed || (submitted && persistentStep==6 && ownedReuseSubmitted && verifiedStep==3 && icbStep==4 && (!requireIcbExecution||rasterStep==4) && received == requested)) {
            platform::requestQuit();
            return;
        }
        if (frameCount > 120) {
            fail("GPU readback timeout");
            platform::requestQuit();
            return;
        }
        if (submitted){
            if(persistentStep<6&&received==requested&&dev.gpuCompletedFence()>=spatialFence)
                submitPersistentCase(dev);
            else if(persistentStep==6&&!ownedReuseSubmitted&&received==requested&&
                dev.gpuCompletedFence()>=spatialFence){
                ownedReuseSubmitted=true;submitOwnedCase(dev,true);
            }else if(persistentStep==6&&ownedReuseSubmitted&&verifiedStep<3&&
                received==requested&&dev.gpuCompletedFence()>=spatialFence){
                submitVerifiedCase(dev);
            }else if(verifiedStep==3&&icbStep<4&&received==requested&&
                dev.gpuCompletedFence()>=spatialFence){
                submitIcbArgumentCase(dev);
            }else if(requireIcbExecution&&icbStep==4&&rasterStep<4&&received==requested&&
                dev.gpuCompletedFence()>=spatialFence){
                submitIcbRasterCase(dev);
            }
            return;
        }
        submitted = true;

        const auto a = makeGpuSceneInstance(mat4::identity(), 0, 1001);
        const auto b = makeGpuSceneInstance(mat4::translate({0.1f, 0, 0}),
                                            0, 1002);
        GpuPassConfig fine{};
        fine.viewProjection = mat4::identity();
        fine.width = 800; fine.height = 600;
        fine.clipDepthZeroToOne = dev.info().clipDepthZeroToOne;
        fine.errorThresholdPixels = 1.0f;
        fine.maxOutputClusters = 16;
        submitCase("fine-LOD-two-instances", fine, {a,b}, 4);
        GpuPassConfig coarse = fine;
        coarse.errorThresholdPixels = 5000.f;
        submitCase("coarse-LOD", coarse, {a,b}, 2);
        GpuPassConfig invisible = fine;
        invisible.viewProjection = mat4::translate({12, 0, 0});
        submitCase("frustum-rejection", invisible, {a,b}, 0);
        auto disabled = makeGpuSceneInstance(mat4::identity(), 0, 1003, false);
        submitCase("disabled-instance", fine, {a,disabled}, 2);
        GpuPassConfig overflow = fine;
        overflow.maxOutputClusters = 1;
        submitCase("bounded-output", overflow, {a,b}, 4, true);
        submitSpatialCase(fine);
        if(!failed)submitOwnedCase(dev,false);
    }

    void shutdown() {
        if (!device) return;
        if(!spatialScratch.empty()&&!device->waitForSubmittedGpuWork()){
            fail("spatial scratch fence wait failed");
            return; // retain resources until device teardown; no unsafe early release
        }
        if(!ownedSpatial.shutdown(*device)){fail("owned spatial shutdown before fence");return;}
        if(!icbProbe.shutdown(*device)){fail("ICB probe shutdown before fence");return;}
        if(icbPipeline.valid())device->destroyPipeline(icbPipeline);
        if(icbShader.valid())device->destroyShader(icbShader);
        if(icbColor.valid())device->destroyTexture(icbColor);
        if(icbDepth.valid())device->destroyTexture(icbDepth);
        icbArguments.shutdown(*device);
        if(icbCommands.valid())device->destroyBuffer(icbCommands);
        if(icbStatus.valid())device->destroyBuffer(icbStatus);
        culling.shutdown(*device);
        for(auto h:spatialScratch)device->destroyBuffer(h);
        spatialScratch.clear();
        gpu.shutdown(*device);
        releaseModelGeometryPool(*device, model);
        std::printf("[strata-metal] cases=%d/%d status=%s\n",
                    received, requested, failed ? "FAILED" : "PASSED");
    }
};
} // namespace

int aiverseMain(int, char**) {
    // This only enables the pre-existing *CPU* shared-pool admission path;
    // it does NOT turn on GPU-encoded ICB or Strata draw submission.
    if (setenv("AIVERSE_METAL_CPU_MDI", "1", 1) != 0) return 2;
    Fixture fixture;
    if(const char* flag=std::getenv("AIVERSE_SPATIUM_METAL_ICB_PROBE"))
        fixture.requireIcbExecution=std::strcmp(flag,"1")==0;
    platform::AppConfig cfg;
    cfg.title = "Strata Metal GPU/CPU selection parity (diagnostic)";
    cfg.width = 800; cfg.height = 600; cfg.highDpi = false;
    platform::AppCallbacks callbacks;
    callbacks.init = [&](gfx::Device& dev) {
        if (!fixture.initialize(dev))
            platform::requestQuit();
    };
    callbacks.frame = [&](gfx::Device& dev, double) { fixture.frame(dev); };
    callbacks.shutdown = [&] { fixture.shutdown(); };
    platform::run(cfg, callbacks);
    const int expected=fixture.requireIcbExecution?45:41;
    if (fixture.failed || fixture.requested != expected || fixture.received != expected)
        return 1;
    return 0;
}
