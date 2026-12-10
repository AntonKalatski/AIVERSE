// STRATA Stage 16 Vulkan GLSL/SPIR-V contract and optional real GPU parity.
// The test is authored in the feature branch; execution is deferred to the
// owner's final native driver-enabled build. No success is presumed here.
#include "engine/render/StrataGpuCulling.h"
#include "engine/render/StrataSpatialAdaptive.h"
#include "engine/render/StrataSpatialIndirectProbe.h"
#include "engine/render/StrataSpatialBatchMask.h"
#include "engine/render/StrataSpatialBatchCalibration.h"
#include "engine/render/StrataVulkanCullingShaders.h"
#include "engine/render/StrataGpuCasterFrontier.h"
#include "engine/render/GiGpuCasterRefitMetal.h"
#include "engine/render/LumaWeaveVulkanShaders.h"
#include "engine/render/Geometry.h"
#include "engine/gfx/vulkan/VkShaderCompiler.h"
#include "engine/gfx/vulkan/Vulkan.h"

#include <array>
#include "../AlwaysCheck.h"
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include <iostream>
using namespace aiverse;
using namespace aiverse::render;
using namespace aiverse::render::strata;
using namespace aiverse::gfx;

// Both public Vulkan resource ABIs must coexist on one device and frame.
static void testComputeLayouts(gfx::Device& device) {
    const char* textureAbi=R"(
layout(set=0,binding=12,std430) buffer Output { uint value; } outputData;
layout(set=0,binding=16,std140) uniform Params { uint value; } params;
void main() { if(gl_GlobalInvocationID.x==0) outputData.value=params.value; }
)";
    const char* bufferAbi=R"(#version 450
layout(local_size_x=64,local_size_y=1,local_size_z=1) in;
layout(set=0,binding=0,std430) buffer Output { uint value; } outputData;
layout(push_constant) uniform Params { uint value; } params;
void main() { if(gl_GlobalInvocationID.x==0) outputData.value+=params.value; }
)";
    auto texture=device.createCompute({nullptr,textureAbi,"texture resource ABI"});
    auto buffer=device.createCompute({nullptr,bufferAbi,"buffer resource ABI",
                                      VulkanComputeLayout::BufferPushConstants});
    AIVERSE_TEST_CHECK(texture.valid() && buffer.valid());
    BufferDesc desc{};
    desc.type=BufferType::Storage;desc.usage=Usage::Dynamic;desc.size=16;
    const auto output=device.createBuffer(desc);
    AIVERSE_TEST_CHECK(output.valid());
    device.beginFrame(64,64);
    AIVERSE_TEST_CHECK(device.beginCompute(texture));
    device.setComputeBuffer(0,output);
    const std::array<uint32_t,4> initial{{37,0,0,0}};
    device.setComputeUniforms(initial.data(),sizeof(initial));
    AIVERSE_TEST_CHECK(device.dispatchChecked(1,1));
    device.endCompute();
    AIVERSE_TEST_CHECK(device.beginCompute(buffer));
    device.setComputeBuffer(0,output);
    const uint32_t increment=5;
    device.setComputeUniforms(&increment,sizeof(increment));
    AIVERSE_TEST_CHECK(device.dispatchChecked(1,1));
    // A rejected binding must prevent submission, not silently reuse slot zero.
    device.setComputeBuffer(8,output);
    AIVERSE_TEST_CHECK(!device.dispatchChecked(1,1));
    device.endCompute();
    bool ready=false;
    AIVERSE_TEST_CHECK(device.readBufferAsync(output,4,[&](std::vector<uint8_t> bytes) {
        AIVERSE_TEST_CHECK(bytes.size()==4);
        uint32_t value=0;std::memcpy(&value,bytes.data(),4);
        AIVERSE_TEST_CHECK(value==42);ready=true;
    }));
    device.endFrame();
    for(int i=0;i<12 && !ready;++i) {
        device.beginFrame(64,64);device.endFrame();
    }
    AIVERSE_TEST_CHECK(ready);
    device.destroyBuffer(output);
    device.destroyCompute(texture);device.destroyCompute(buffer);
}

static ModelAsset sample() {
    ModelAsset out;
    ModelPrimitiveAsset p{};
    p.mesh=0;p.primitive=0;p.material=2;
    p.geometry.indices={0,1,2};
    p.geometry.roots={0};
    ClusterNode node{};
    node.resident=true;
    node.materialGroup=2;
    node.firstIndex=0;
    node.indexCount=3;
    p.geometry.nodes.push_back(node);
    p.geometry.bounds.push_back({{-0.2f,-0.2f,0.2f},{0.2f,0.2f,0.8f}});
    out.primitives.push_back(std::move(p));
    return out;
}

static ModelAsset temporalFixture() {
    ModelAsset source;
    ModelPrimitiveAsset primitive{};
    primitive.mesh=0;primitive.primitive=0;primitive.material=3;
    auto& g=primitive.geometry;
    g.indices={0,1,2,1,3,2,0,1,2,1,3,2};
    g.roots={0};
    g.nodes.resize(3);
    g.bounds.resize(3);
    g.nodes[0].firstChild=1;
    g.nodes[0].childCount=2;
    g.nodes[0].firstIndex=0;
    g.nodes[0].indexCount=6;
    g.nodes[0].geometricError=.25f;
    g.nodes[1].firstIndex=6;g.nodes[1].indexCount=3;
    g.nodes[2].firstIndex=9;g.nodes[2].indexCount=3;
    for(auto& node:g.nodes){node.resident=true;node.materialGroup=3;}
    for(auto& bounds:g.bounds)
        bounds={{-.5f,-.5f,.2f},{.5f,.5f,.8f}};
    source.primitives.push_back(std::move(primitive));
    return source;
}

// This tests ACTUAL GPU-computed refinement history, not a recording-RHI
// simulation. All reads are asynchronous diagnostic-only and are never
// involved in normal Renderer3D raster command submission.
static void testVulkanTemporalParity(gfx::Device& device) {
    const ModelAsset model=temporalFixture();
    std::string error;
    std::vector<uint8_t> bytes;
    AIVERSE_TEST_CHECK(packGpuMetadata(model,bytes,&error));
    GpuMetadataHeader header{};
    std::memcpy(&header,bytes.data(),sizeof(header));
    header.version=2;
    std::memcpy(bytes.data(),&header,sizeof(header));
    GpuPrimitive gpuPrimitive{};
    std::memcpy(&gpuPrimitive,
        bytes.data()+header.primitivesByteOffset,sizeof(gpuPrimitive));
    gpuPrimitive.gpuFirstIndex=400;
    std::memcpy(bytes.data()+header.primitivesByteOffset,
        &gpuPrimitive,sizeof(gpuPrimitive));
    gfx::BufferDesc description{};
    description.type=gfx::BufferType::Storage;
    description.usage=gfx::Usage::Immutable;
    description.size=bytes.size();
    description.data=bytes.data();
    const auto metadata=device.createBuffer(description);
    AIVERSE_TEST_CHECK(metadata.valid());

    const auto instance=makeGpuSceneInstance(mat4::identity(),0,919);
    GpuPassConfig pass{};
    pass.viewProjection=mat4::identity();
    pass.width=800;pass.height=600;
    pass.maxOutputClusters=16;
    pass.hysteresisFraction=.2f;
    pass.temporalNodeCount=3;
    pass.temporalPassId=1; // main camera
    pass.temporalRevision=77;
    pass.frustumCull=false;
    const auto& bounds=model.primitives[0].geometry.bounds[0];
    const float errorPixels=geometryErrorPixels(pass.viewProjection,
        {bounds.min[0],bounds.min[1],bounds.min[2]},
        {bounds.max[0],bounds.max[1],bounds.max[2]},
        model.primitives[0].geometry.nodes[0].geometricError,
        pass.width,pass.height,pass.clipDepthZeroToOne);
    AIVERSE_TEST_CHECK(std::isfinite(errorPixels) && errorPixels>0.f);

    // The GPU must see four CONSECUTIVE frame serials to retain history.
    // Never block between frames to read the previous temporal state; all
    // four RHI reads are queued and delivered after GPU completion.
    struct FrameResult {
        GpuPassConfig config{};
        GpuSelectionReadback clusters{};
        std::vector<uint8_t> historyBytes;
        std::vector<uint8_t> previousCpuHistory;
        std::vector<uint8_t> expectedCpuHistory;
        bool clustersReady=false, historyReady=false;
    };
    std::array<FrameResult,4> frames{};
    GpuClusterCulling culling;
    std::vector<uint8_t> previous;
    const float factors[]{.95f,1.08f,1.30f,.70f};
    const uint32_t expectedRanges[]{2,2,1,2};
    for(size_t index=0;index<frames.size();++index){
        FrameResult& target=frames[index];
        target.config=pass;
        target.config.errorThresholdPixels=errorPixels*factors[index];
        target.previousCpuHistory=previous;
        ViewConfig cpuView=cpuReferenceView(target.config,instance);
        if(!previous.empty())cpuView.previousRefined=&previous;
        ViewPlan reference{};
        AIVERSE_TEST_CHECK(planView(model.primitives[0].geometry,cpuView,reference,&error));
        AIVERSE_TEST_CHECK(reference.refinedNodes.size()==3);
        AIVERSE_TEST_CHECK(reference.ranges.size()==expectedRanges[index]);
        target.expectedCpuHistory=reference.refinedNodes;
        previous=reference.refinedNodes;

        device.beginFrame(64,64);
        GpuSelectionSubmission selection{};
        AIVERSE_TEST_CHECK(culling.dispatch(device,metadata,{instance},target.config,
                               device.frameSerial(),selection));
        AIVERSE_TEST_CHECK(selection.temporalApplied && selection.temporalState.valid());
        AIVERSE_TEST_CHECK(culling.requestReadback(device,selection,
            [&,index](GpuSelectionReadback read) {
                frames[index].clusters=std::move(read);
                frames[index].clustersReady=true;
            }));
        AIVERSE_TEST_CHECK(device.readBufferAsync(selection.temporalState,
            3*sizeof(uint32_t),
            [&,index](std::vector<uint8_t> data) {
                frames[index].historyBytes=std::move(data);
                frames[index].historyReady=true;
            }));
        device.endFrame();
    }
    for(int n=0;n<5;++n){
        bool all=true;
        for(const auto& frame:frames)
            all &= frame.clustersReady && frame.historyReady;
        if(all)break;
        device.beginFrame(64,64);
        device.endFrame();
    }
    for(size_t i=0;i<frames.size();++i){
        const auto& frame=frames[i];
        AIVERSE_TEST_CHECK(frame.clustersReady && frame.clusters.valid());
        AIVERSE_TEST_CHECK(frame.historyReady &&
               frame.historyBytes.size()==3*sizeof(uint32_t));
        AIVERSE_TEST_CHECK(frame.clusters.ranges.size()==expectedRanges[i]);
        AIVERSE_TEST_CHECK(compareGpuSelection(model,{instance},frame.config,400,
            frame.clusters,&error,
            frame.previousCpuHistory.empty()
                ? nullptr:&frame.previousCpuHistory));
        std::vector<uint8_t> observed(3,0);
        for(size_t node=0;node<3;++node){
            uint32_t flag=0;
            std::memcpy(&flag,
                frame.historyBytes.data()+node*sizeof(flag),sizeof(flag));
            AIVERSE_TEST_CHECK(flag<=1);
            observed[node]=uint8_t(flag);
        }
        AIVERSE_TEST_CHECK(observed==frame.expectedCpuHistory);
    }
    culling.shutdown(device);
    device.destroyBuffer(metadata);
}

static void testCheckedCasterVulkan(gfx::Device& dev){
    if(!dev.supportsBufferPushConstantCompute(6)||!dev.supportsStorageBufferCopy()||
       !dev.supportsMultiDrawIndirect()){
        std::cout<<"[strata-vulkan] checked caster route SKIP: required pooled/compute caps unavailable\n";
        return;
    }
    Model model;model.vertices.resize(3);model.indices={0,1,2};
    model.vertices[0].pos={0,0,2};model.vertices[1].pos={2,0,2};model.vertices[2].pos={0,2,2};
    model.nodes.resize(1);model.nodes[0].mesh=0;model.bindWorld={mat4::identity()};
    model.order={0};model.meshes.resize(1);model.materials.resize(1);
    aiverse::render::Primitive p;p.indexCount=p.vertexCount=3;model.meshes[0].primitives.push_back(p);
    auto asset=sample();auto& a=asset.primitives[0];
    a.material=0;a.geometry.nodes[0].materialGroup=0;a.geometry.seamCertified=true;
    a.geometry.bounds[0]={{0,0,2},{2,2,2}};asset.sourceSeamsCertified=true;
    GpuMetadataScene metadata;GpuClusterCulling selector;
    dev.beginFrame(64,64);
    AIVERSE_TEST_CHECK(uploadModelToGeometryPool(dev,model));
    AIVERSE_TEST_CHECK(metadata.stage(dev,"vk-caster",model,asset));
    GpuPassConfig view;view.viewProjection=mat4::identity();view.width=640;view.height=480;view.maxOutputClusters=8;
    GpuCasterFrontier frontier;
    AIVERSE_TEST_CHECK(prepareGpuCasterFrontier(dev,selector,metadata,"vk-caster",model,asset,0,
                                   mat4::translate({100,0,0}),view,1,5,42,7,frontier));
    const std::array<GiGpuClusterCasterBatch,1> clusters{frontier.clusterCasterBatch()};
    const std::array<GiGpuBvhTri,1> prefix{{{{20,0,1,0},{21,0,1,0},{20,1,1,0},{}}}};
    GiGpuCasterRefitTopology topology;AIVERSE_TEST_CHECK(makeGiGpuCasterRefitTopology(6,topology));
    GiGpuCasterStatusTail tail;AIVERSE_TEST_CHECK(giGpuCasterStatusTail(topology.nodes.size(),sizeof(GiGpuBvhNode),offsetof(GiGpuBvhNode,meta),tail));
    auto allocate=[&](size_t bytes){BufferDesc d{};d.type=BufferType::Storage;d.size=bytes;return dev.createBuffer(d);};
    GiGpuCasterCandidateBuffers dst{allocate(6*sizeof(GiGpuBvhTri)),allocate(tail.physicalNodes*sizeof(GiGpuBvhNode)),allocate(4)};
    const auto scan=dev.createCompute({nullptr,kGiGpuClusterCasterScanGlsl,"caster scan",VulkanComputeLayout::BufferPushConstants});
    const auto expand=dev.createCompute({nullptr,kGiGpuClusterCasterExpandGlsl,"caster expansion",VulkanComputeLayout::BufferPushConstants});
    const auto refit=dev.createCompute({nullptr,kGiGpuCasterRefitGlsl,"caster refit",VulkanComputeLayout::BufferPushConstants});
    const auto pbr=dev.createCompute({nullptr,luma_vk::kDirectPbrStatus,"caster status PBR"});
    AIVERSE_TEST_CHECK(scan.valid()&&expand.valid()&&refit.valid()&&pbr.valid());
    GiGpuCasterCandidateReceipt receipt;
    AIVERSE_TEST_CHECK(encodeGiGpuMixedCasterCandidate(dev,{{},refit,scan,expand},prefix,{},clusters,42,7,dst,receipt));
    AIVERSE_TEST_CHECK(receipt.encoded&&receipt.triangles==6&&receipt.nodes==topology.nodes.size());
    std::vector<uint8_t> triBytes,nodeBytes,statusBytes;
    AIVERSE_TEST_CHECK(dev.readBufferAsync(dst.triangles,6*sizeof(GiGpuBvhTri),[&](auto v){triBytes=std::move(v);}));
    AIVERSE_TEST_CHECK(dev.readBufferAsync(dst.nodes,tail.physicalNodes*sizeof(GiGpuBvhNode),[&](auto v){nodeBytes=std::move(v);}));
    AIVERSE_TEST_CHECK(dev.readBufferAsync(dst.status,4,[&](auto v){statusBytes=std::move(v);}));
    dev.endFrame();
    for(int i=0;i<12&&(triBytes.empty()||nodeBytes.empty()||statusBytes.empty());++i){dev.beginFrame(64,64);dev.endFrame();}
    AIVERSE_TEST_CHECK(triBytes.size()==6*sizeof(GiGpuBvhTri)&&nodeBytes.size()==tail.physicalNodes*sizeof(GiGpuBvhNode)&&statusBytes.size()==4);
    uint32_t status=0,mirror=0;std::memcpy(&status,statusBytes.data(),4);
    std::memcpy(&mirror,nodeBytes.data()+tail.statusOffset,4);
    AIVERSE_TEST_CHECK(giGpuCasterStatusAccepted(status)&&mirror==status);
    GiGpuBvhTri triangle{};std::memcpy(&triangle,triBytes.data()+sizeof(GiGpuBvhTri),sizeof(triangle));
    AIVERSE_TEST_CHECK(triangle.a.x==100.f&&triangle.b.x==102.f&&triangle.c.y==2.f&&triangle.a.z==2.f);
    GiGpuBvhNode root{};std::memcpy(&root,nodeBytes.data(),sizeof(root));
    AIVERSE_TEST_CHECK(root.lo.x==20.f&&root.hi.x==102.f); // padding cannot inflate to world zero
    for(auto h:{scan,expand,refit,pbr})dev.destroyCompute(h);
    for(auto h:{dst.triangles,dst.nodes,dst.status})dev.destroyBuffer(h);
    selector.shutdown(dev);metadata.shutdown(dev);releaseModelGeometryPool(dev,model);
    std::cout<<"[strata-vulkan] checked caster GPU expansion/refit/status PASS\n";
}

// Owner-backed diagnostic parity: unlike the synthetic metadata fixture,
// these bounds and metadata are derived from the same staged pooled asset.
// Deliberately wrong world-space bounds give the prefilter a false-negative
// candidate mask for visible legacy geometry. This is diagnostic fault
// injection only; ordinary source producers must never certify such bounds.
static void testVerifiedSpatialNegative(gfx::Device& dev,const GpuMetadataScene& owner,
        const Model& model,const ModelAsset& asset,uint32_t firstIndex){
    const auto metadata=owner.findCasterMetadata("vk-spatial",model,asset);
    const auto plan=spatial::planMortonBvh(1);
    const spatial::GpuBounds wrong{{11.f,-.2f,.2f,0},{12.f,.2f,.8f,0}};
    std::vector<gfx::BufferHandle> owned;
    auto allocate=[&](size_t bytes,const void* initial=nullptr){
        BufferDesc desc{};desc.type=BufferType::Storage;
        desc.size=bytes;desc.data=initial;
        auto h=dev.createBuffer(desc);AIVERSE_TEST_CHECK(h.valid());owned.push_back(h);return h;
    };
    GpuClusterCulling culling;
    SpatialDiagnosticInput input{};
    GpuPassConfig view{};view.viewProjection=mat4::identity();
    view.width=640;view.height=480;view.maxOutputClusters=8;
    view.clipDepthZeroToOne=dev.info().clipDepthZeroToOne;
    std::vector<GpuSceneInstance> instances{makeGpuSceneInstance(mat4::identity(),0,7001)};
    dev.beginFrame(64,64);
    input.metadata=metadata;input.certified=true;input.verifyNegativeMask=true;
    input.frameSerial=dev.frameSerial();input.topologyRevision=1;
    input.domain=wrong;input.maxLogicalBytes=spatialDiagnosticLogicalBytes(plan);
    input.maxBuildWork=plan.buildWork;
    input.build={allocate(sizeof(wrong),&wrong),allocate(sizeof(spatial::MortonKey)),
        allocate(sizeof(spatial::MortonKey)),allocate(plan.leaves*sizeof(spatial::GpuWideNode)),
        allocate(sizeof(spatial::GpuGridEntry)),allocate(plan.nodes*sizeof(spatial::GpuWideNode))};
    input.indices=allocate(4);input.counters=allocate(sizeof(spatial::GpuQueryCounters));input.mask=allocate(8);
    spatial::LegacyClipInstance clip{};clip.local=wrong;
    const auto identity=mat4::identity();
    std::memcpy(clip.objectToWorld,identity.m,sizeof(clip.objectToWorld));
    AIVERSE_TEST_CHECK(spatial::legacyClipEnvelope(view.viewProjection.m,std::span(&clip,1),input.query));
    GpuSelectionSubmission result;
    GpuPassConfig guarded{};
    AIVERSE_TEST_CHECK(dispatchSpatialIndirectProbe(dev,culling,owner,"vk-spatial",model,asset,
        instances[0],view,false,input,guarded,result));
    AIVERSE_TEST_CHECK(result.valid()&&result.spatialPrefilterApplied&&!result.indirect.valid());
    bool selected=false,maskReady=false,commandsReady=false;
    GpuSelectionReadback selectedResult;
    std::vector<uint8_t> commands;
    AIVERSE_TEST_CHECK(culling.requestVerifiedSpatialIndirectReadback(dev,result,[&](auto bytes){
        commands=std::move(bytes);commandsReady=true;
    }));
    auto forged=result;forged.capacity+=1;
    bool refusedCallback=false;
    AIVERSE_TEST_CHECK(!culling.requestVerifiedSpatialIndirectReadback(dev,forged,[&](auto bytes){
        AIVERSE_TEST_CHECK(bytes.empty()&&!refusedCallback);refusedCallback=true;
    }));
    AIVERSE_TEST_CHECK(refusedCallback);
    AIVERSE_TEST_CHECK(culling.requestReadback(dev,result,[&](GpuSelectionReadback read){
        AIVERSE_TEST_CHECK(compareGpuSelection(asset,instances,view,firstIndex,read));
        AIVERSE_TEST_CHECK(read.counters.produced==1&&read.counters.examined==1);
        selectedResult=std::move(read);selected=true;
    }));
    AIVERSE_TEST_CHECK(dev.readBufferAsync(input.mask,8,[&](auto bytes){
        std::array<uint32_t,2> mask{};
        AIVERSE_TEST_CHECK(bytes.size()==sizeof(mask));std::memcpy(mask.data(),bytes.data(),sizeof(mask));
        AIVERSE_TEST_CHECK(mask[0]==0&&mask[1]==0);
        maskReady=true;
    }));
    dev.endFrame();
    for(int i=0;i<16&&(!selected||!maskReady||!commandsReady);++i){dev.beginFrame(64,64);dev.endFrame();}
    AIVERSE_TEST_CHECK(selected&&maskReady&&commandsReady&&dev.waitForSubmittedGpuWork());
    AIVERSE_TEST_CHECK(validateSpatialIndirectBytes(commands,selectedResult,guarded));
    // Same negative candidate, but now the actual instance is outside.
    // The verified branch may skip the terminal root with no legacy visits.
    instances[0]=makeGpuSceneInstance(mat4::translate({11.5f,0,0}),0,7001);
    selected=false;commandsReady=false;commands.clear();
    dev.beginFrame(64,64);input.frameSerial=dev.frameSerial();
    AIVERSE_TEST_CHECK(dispatchSpatialIndirectProbe(dev,culling,owner,"vk-spatial",model,asset,
        instances[0],view,false,input,guarded,result));
    AIVERSE_TEST_CHECK(culling.requestVerifiedSpatialIndirectReadback(dev,result,[&](auto bytes){
        commands=std::move(bytes);commandsReady=true;
    }));
    AIVERSE_TEST_CHECK(culling.requestReadback(dev,result,[&](GpuSelectionReadback read){
        AIVERSE_TEST_CHECK(compareGpuSelection(asset,instances,view,firstIndex,read));
        AIVERSE_TEST_CHECK(read.counters.produced==0&&read.counters.examined==0);
        selectedResult=std::move(read);selected=true;
    }));
    dev.endFrame();
    for(int i=0;i<16&&(!selected||!commandsReady);++i){dev.beginFrame(64,64);dev.endFrame();}
    AIVERSE_TEST_CHECK(selected&&commandsReady&&dev.waitForSubmittedGpuWork());
    AIVERSE_TEST_CHECK(validateSpatialIndirectBytes(commands,selectedResult,guarded));
    culling.shutdown(dev);for(auto h:owned)dev.destroyBuffer(h);
    std::cout<<"[strata-vulkan] verified negative mask recovery and rejection PASS\n";
}

// Actual GPU overflow through the guarded spatial selector. The three
// visible leaves exceed two command slots; the safety shader must replace
// partial commands with the original primitive and disable the tail.
static void testVerifiedSpatialOverflow(gfx::Device& dev){
    Model model;model.vertices.resize(5);
    model.vertices[0].pos={0,0,.4f};model.vertices[1].pos={-.4f,-.4f,.4f};
    model.vertices[2].pos={.4f,-.4f,.4f};model.vertices[3].pos={.4f,.4f,.4f};
    model.vertices[4].pos={-.4f,.4f,.4f};
    model.indices={0,1,2,0,2,3,0,3,4};
    model.nodes.resize(1);model.nodes[0].mesh=0;model.bindWorld={mat4::identity()};
    model.order={0};model.meshes.resize(1);model.materials.resize(1);
    aiverse::render::Primitive p;p.indexCount=9;p.vertexCount=5;
    model.meshes[0].primitives.push_back(p);
    auto asset=temporalFixture();
    auto& primitive=asset.primitives[0];primitive.material=0;
    auto& g=primitive.geometry;
    g.indices={0,1,2,0,2,3,0,3,4,0,1,2,0,2,3,0,3,4};
    g.nodes.resize(4);g.bounds.resize(4);
    g.nodes[0].childCount=3;g.nodes[0].indexCount=9;
    for(uint32_t i=0;i<4;++i){
        auto& n=g.nodes[i];n.resident=true;n.materialGroup=0;
        if(i){n.firstIndex=9+(i-1)*3;n.indexCount=3;}
        g.bounds[i]={{-.4f,-.4f,.4f},{.4f,.4f,.4f}};
    }
    GpuMetadataScene owner;
    GpuClusterCulling culling;
    std::vector<gfx::BufferHandle> owned;
    auto allocate=[&](size_t size,const void* initial=nullptr){
        BufferDesc desc{};desc.type=BufferType::Storage;desc.size=size;desc.data=initial;
        auto h=dev.createBuffer(desc);AIVERSE_TEST_CHECK(h.valid());owned.push_back(h);return h;
    };
    dev.beginFrame(64,64);
    AIVERSE_TEST_CHECK(uploadModelToGeometryPool(dev,model));
    AIVERSE_TEST_CHECK(owner.stage(dev,"vk-overflow",model,asset));
    const auto plan=spatial::planMortonBvh(1);
    // Negative mask forces the verified branch to check the refining root.
    const spatial::GpuBounds wrong{{11,-.4f,.4f,0},{12,.4f,.4f,0}};
    SpatialDiagnosticInput input{};
    input.metadata=owner.findCasterMetadata("vk-overflow",model,asset);
    input.certified=true;input.verifyNegativeMask=true;input.domain=wrong;
    input.frameSerial=dev.frameSerial();input.topologyRevision=1;
    input.maxLogicalBytes=spatialDiagnosticLogicalBytes(plan);input.maxBuildWork=plan.buildWork;
    input.build={allocate(sizeof(wrong),&wrong),allocate(sizeof(spatial::MortonKey)),
        allocate(sizeof(spatial::MortonKey)),allocate(plan.leaves*sizeof(spatial::GpuWideNode)),
        allocate(sizeof(spatial::GpuGridEntry)),allocate(plan.nodes*sizeof(spatial::GpuWideNode))};
    input.indices=allocate(4);input.counters=allocate(sizeof(spatial::GpuQueryCounters));input.mask=allocate(8);
    input.query.info={1,uint32_t(spatial::QueryMode::Frustum),6,0};
    input.query.planes={{{1,0,0,1},{-1,0,0,1},{0,1,0,1},
                        {0,-1,0,1},{0,0,1,1},{0,0,-1,1}}};
    GpuPassConfig view{};view.viewProjection=mat4::identity();
    view.width=640;view.height=480;view.maxOutputClusters=2;view.errorThresholdPixels=1.f;
    view.clipDepthZeroToOne=dev.info().clipDepthZeroToOne;
    const auto instance=makeGpuSceneInstance(mat4::identity(),0,7101);
    GpuPassConfig guarded{};GpuSelectionSubmission result;
    AIVERSE_TEST_CHECK(dispatchSpatialIndirectProbe(dev,culling,owner,"vk-overflow",model,asset,
        instance,view,false,input,guarded,result));
    AIVERSE_TEST_CHECK(result.valid()&&result.spatialPrefilterApplied&&!result.indirect.valid());
    bool selected=false,commandsReady=false,maskReady=false;
    GpuSelectionReadback readback;std::vector<uint8_t> commands;
    AIVERSE_TEST_CHECK(culling.requestReadback(dev,result,[&](GpuSelectionReadback r){
        readback=std::move(r);selected=true;
    }));
    AIVERSE_TEST_CHECK(culling.requestVerifiedSpatialIndirectReadback(dev,result,[&](auto bytes){
        commands=std::move(bytes);commandsReady=true;
    }));
    AIVERSE_TEST_CHECK(dev.readBufferAsync(input.mask,8,[&](auto bytes){
        std::array<uint32_t,2> mask{};
        AIVERSE_TEST_CHECK(bytes.size()==sizeof(mask));std::memcpy(mask.data(),bytes.data(),sizeof(mask));
        AIVERSE_TEST_CHECK(mask[0]==0&&mask[1]==0);maskReady=true;
    }));
    dev.endFrame();
    for(int i=0;i<16&&(!selected||!commandsReady||!maskReady);++i){dev.beginFrame(64,64);dev.endFrame();}
    AIVERSE_TEST_CHECK(selected&&commandsReady&&maskReady&&dev.waitForSubmittedGpuWork());
    AIVERSE_TEST_CHECK(readback.status==GpuSelectionReadback::Status::Overflow&&
        readback.counters.produced==3&&readback.counters.overflow!=0&&readback.counters.invalid==0&&
        readback.counters.examined==4);
    AIVERSE_TEST_CHECK(guarded.gpuFallbackFirstIndex==model.gpuFirstIndex&&
        guarded.gpuFallbackIndexCount==9&&validateSpatialIndirectBytes(commands,readback,guarded));
    culling.shutdown(dev);for(auto h:owned)dev.destroyBuffer(h);
    owner.shutdown(dev);releaseModelGeometryPool(dev,model);
    std::cout<<"[strata-vulkan] verified spatial GPU overflow fallback PASS\n";
}

// One persistent spatial query per source/view; independent per-primitive
// diagnostic consumers must address the original batch ordinal rather than
// their local dispatch index. The geometry is moved between frames.
static void testSharedSpatialBatch(gfx::Device& dev,const GpuMetadataScene& owner,
    const Model& model,const ModelAsset& asset,uint32_t firstIndex){
    StrataSpatialBatchMask batch{SpatialSnapshotGpuLimits{16,8u*1024u*1024u,UINT64_MAX,true}};
    std::vector<GpuSceneInstance> instances;
    for(uint32_t i=0;i<16;++i)
        instances.push_back(makeGpuSceneInstance(mat4::translate({i<8?0.f:12.f,0,0}),0,9000+i));
    GpuPassConfig view{};view.viewProjection=mat4::identity();
    view.width=640;view.height=480;view.maxOutputClusters=8;
    view.clipDepthZeroToOne=dev.info().clipDepthZeroToOne;
    for(uint32_t step=0;step<5;++step){
        if(step==3)instances[0]=makeGpuSceneInstance(mat4::translate({12.f,0,0}),0,9000);
        if(step==4)view.viewProjection=mat4::translate({-12.f,0,0});
        dev.beginFrame(64,64);
        AIVERSE_TEST_CHECK(batch.prepare(dev,owner,"vk-spatial",model,asset,instances,view,1,1,true));
        AIVERSE_TEST_CHECK(!batch.prepare(dev,owner,"vk-spatial",model,asset,instances,view,1,1,true));
        GpuSelectionSubmission refused;
        AIVERSE_TEST_CHECK(!batch.dispatchOrdinal(dev,owner,"vk-spatial",model,asset,16,
            instances[0],view,refused)&&!refused.valid());
        AIVERSE_TEST_CHECK(!batch.dispatchOrdinal(dev,owner,"vk-spatial",model,asset,8,
            instances[0],view,refused)&&!refused.valid());
        auto otherView=view;otherView.errorThresholdPixels*=2;
        AIVERSE_TEST_CHECK(!batch.dispatchOrdinal(dev,owner,"vk-spatial",model,asset,0,
            instances[0],otherView,refused)&&!refused.valid());
        GpuClusterCulling* commandOwner=nullptr;
        AIVERSE_TEST_CHECK(!batch.dispatchProductionOrdinal(dev,owner,"vk-spatial",model,asset,0,
            instances[0],view,true,true,false,refused,commandOwner)&&!refused.valid()&&!commandOwner);
        uint32_t ready=0;
        bool productionReady=false,productionCommandsReady=false;
        GpuSelectionReadback productionRead;
        std::vector<uint8_t> productionCommands;
        GpuSelectionSubmission production;
        const bool physical=dev.info().executionKind==gfx::GpuExecutionKind::Physical;
        // Test-only gates exercise publication/receipt, NOT actual raster
        // acceptance or measured benefit. Software must decline publication.
        const bool published=batch.dispatchProductionOrdinal(dev,owner,"vk-spatial",model,asset,0,
            instances[0],view,true,true,true,production,commandOwner);
        AIVERSE_TEST_CHECK(published==physical);
        GpuPassConfig guarded{};
        if(published){
            GpuMetadataScene::IndexBinding binding;
            VulkanIndirectContract contract;
            AIVERSE_TEST_CHECK(owner.indexBinding("vk-spatial",model,binding));
            AIVERSE_TEST_CHECK(prepareVulkanIndirectContract(dev,model,asset,binding,view,false,contract,guarded));
            AIVERSE_TEST_CHECK(commandOwner&&production.gpuIndirectPrepared()&&production.spatialPrefilterApplied);
            mat4 world{};std::memcpy(world.m,instances[0].objectToWorld,sizeof(world.m));
            auto owns=[&](uint32_t token,const mat4& projection){
                return commandOwner->ownsSpatialBatchIndirect(dev,production.indirect,production.valid()
                    ?owner.findCasterMetadata("vk-spatial",model,asset):gfx::BufferHandle{},
                    production.capacity,0,token,contract.originalFirstIndex,contract.originalIndexCount,
                    contract.pooledBaseVertex,world,projection,view.width,view.height);
            };
            AIVERSE_TEST_CHECK(owns(instances[0].instanceToken,view.viewProjection));
            AIVERSE_TEST_CHECK(!owns(instances[0].instanceToken+1,view.viewProjection));
            AIVERSE_TEST_CHECK(!owns(instances[0].instanceToken,mat4::translate({.25f,0,0})*view.viewProjection));
            AIVERSE_TEST_CHECK(!validateVulkanIndirectSubmission(dev,model,contract,production));
            AIVERSE_TEST_CHECK(batch.requestReadback(dev,production,[&](GpuSelectionReadback r){
                AIVERSE_TEST_CHECK(compareGpuSelection(asset,{instances[0]},view,firstIndex,r));
                productionRead=std::move(r);productionReady=true;
            }));
            AIVERSE_TEST_CHECK(dev.readBufferAsync(production.indirect,
                size_t(production.capacity)*sizeof(gfx::DrawIndexedIndirectCommand),[&](auto bytes){
                    productionCommands=std::move(bytes);productionCommandsReady=true;
                }));
        }else AIVERSE_TEST_CHECK(!production.valid()&&!commandOwner);
        for(uint32_t ordinal:{15u,0u,8u,7u}){
            GpuSelectionSubmission s;
            AIVERSE_TEST_CHECK(batch.dispatchOrdinal(dev,owner,"vk-spatial",model,asset,
                ordinal,instances[ordinal],view,s));
            AIVERSE_TEST_CHECK(s.valid()&&s.spatialPrefilterApplied&&!s.indirect.valid());
            const bool inside=step==4?(ordinal>=8||ordinal==0):(ordinal<8&&!(step>=3&&ordinal==0));
            AIVERSE_TEST_CHECK(batch.requestReadback(dev,s,[&,ordinal,inside](GpuSelectionReadback r){
                AIVERSE_TEST_CHECK(compareGpuSelection(asset,{instances[ordinal]},view,firstIndex,r));
                AIVERSE_TEST_CHECK(r.counters.produced==uint32_t(inside)&&r.counters.examined==uint32_t(inside));
                ++ready;
            }));
        }
        dev.endFrame();
        for(int i=0;i<16&&(ready<4||(published&&(!productionReady||!productionCommandsReady)));++i){
            dev.beginFrame(64,64);dev.endFrame();
        }
        AIVERSE_TEST_CHECK(ready==4&&dev.waitForSubmittedGpuWork());
        if(published){
            AIVERSE_TEST_CHECK(productionReady&&productionCommandsReady&&
                validateSpatialIndirectBytes(productionCommands,productionRead,guarded));
            mat4 world{};std::memcpy(world.m,instances[0].objectToWorld,sizeof(world.m));
            AIVERSE_TEST_CHECK(!commandOwner->ownsSpatialBatchIndirect(dev,production.indirect,
                owner.findCasterMetadata("vk-spatial",model,asset),production.capacity,0,
                instances[0].instanceToken,guarded.gpuFallbackFirstIndex,guarded.gpuFallbackIndexCount,
                guarded.baseVertex,world,view.viewProjection,view.width,view.height));
        }
        AIVERSE_TEST_CHECK(!batch.dispatchOrdinal(dev,owner,"vk-spatial",model,asset,0,
            instances[0],view,refused));
    }
    AIVERSE_TEST_CHECK(batch.accelerationLogicalBytes()>0&&batch.accelerationLogicalBytes()<=8u*1024u*1024u);
    AIVERSE_TEST_CHECK(batch.shutdown(dev));
    std::cout<<"[strata-vulkan] shared batch mask diagnostic parity PASS cases=20\n";
}

static void testCompleteBatchCalibration(gfx::Device& dev,const GpuMetadataScene& owner,
    const Model& model,const ModelAsset& asset){
    using Route=spatial::MortonCostRoute;
    using Maintenance=spatial::MortonSnapshotRoute;
    StrataSpatialBatchCalibration calibration{SpatialSnapshotGpuLimits{4,8u*1024u*1024u,UINT64_MAX,true}};
    std::vector<GpuSceneInstance> instances;
    for(uint32_t i=0;i<4;++i)
        instances.push_back(makeGpuSceneInstance(mat4::translate({i<2?0.f:12.f,0,0}),0,9500+i));
    GpuPassConfig view{};view.viewProjection=mat4::identity();
    view.width=640;view.height=480;view.maxOutputClusters=8;
    view.clipDepthZeroToOne=dev.info().clipDepthZeroToOne;
    dev.beginFrame(64,64);
    AIVERSE_TEST_CHECK(!calibration.prefer(dev,owner,"vk-spatial",model,asset,instances,view,1,1,Maintenance::Reuse));
    dev.endFrame();
    AIVERSE_TEST_CHECK(dev.info().executionKind==gfx::GpuExecutionKind::Physical);
    bool enough=false;
    for(int frame=0;frame<100&&!enough;++frame){
        dev.beginFrame(64,64);
        calibration.step(dev,owner,"vk-spatial",model,asset,instances,view,1,1);
        enough=calibration.estimate(Route::Legacy).samples>=3&&
            calibration.estimate(Route::Rebuild).samples>=3&&calibration.estimate(Route::Reuse).samples>=3;
        dev.endFrame();
    }
    AIVERSE_TEST_CHECK(enough);
    for(int i=0;i<16&&calibration.pending();++i){
        dev.beginFrame(64,64);
        calibration.pollCompleted(dev,owner,"vk-spatial",model,asset,instances,view,1,1);
        dev.endFrame();
    }
    AIVERSE_TEST_CHECK(!calibration.pending()&&dev.waitForSubmittedGpuWork());
    dev.beginFrame(64,64);
    auto changed=instances;changed[0].objectToWorld[12]+=.25f;
    AIVERSE_TEST_CHECK(!calibration.prefer(dev,owner,"vk-spatial",model,asset,changed,view,1,1,Maintenance::Reuse));
    AIVERSE_TEST_CHECK(!calibration.prefer(dev,owner,"vk-spatial",model,asset,instances,view,1,2,Maintenance::Reuse));
    for(auto route:{Route::Legacy,Route::Rebuild,Route::Reuse}){
        const auto e=calibration.estimate(route);
        AIVERSE_TEST_CHECK(e.samples>=3&&e.gpuMs>0&&e.cpuMs>=0);
        std::cout<<"[strata-vulkan] batch calibration route="<<int(route)
            <<" samples="<<e.samples<<" cpu_ms="<<e.cpuMs<<" gpu_ms="<<e.gpuMs<<'\n';
    }
    dev.endFrame();
    AIVERSE_TEST_CHECK(dev.waitForSubmittedGpuWork()&&calibration.shutdown(dev));
    // No speedup assertion: a small batch may legitimately favor legacy.
    std::cout<<"[strata-vulkan] complete-group calibration evidence PASS\n";
}

// Explicit physical calibration with a changing exact capture. Both
// camera positions have the same cost class but see different tokens.
// Polling must validate the original trial, not the current transforms.
static void testDynamicBatchCalibration(gfx::Device& dev,const GpuMetadataScene& owner,
    const Model& model,const ModelAsset& asset){
    using Route=spatial::MortonCostRoute;
    StrataSpatialBatchCalibration calibration{SpatialSnapshotGpuLimits{4,8u*1024u*1024u,UINT64_MAX,true}};
    calibration.setDynamicWorkloads(dev,true);
    std::vector<GpuSceneInstance> instances;
    for(uint32_t i=0;i<4;++i)
        instances.push_back(makeGpuSceneInstance(mat4::translate({i<2?0.f:12.f,0,0}),0,9700+i));
    GpuPassConfig view{};view.viewProjection=mat4::identity();
    view.width=640;view.height=480;view.maxOutputClusters=8;
    view.clipDepthZeroToOne=dev.info().clipDepthZeroToOne;
    bool enough=false;
    for(int frame=0;frame<100&&!enough;++frame){
        instances[0].objectToWorld[12]=.001f*float(frame);
        view.viewProjection=mat4::translate({frame%2?-12.f:0.f,0,0});
        dev.beginFrame(64,64);
        calibration.step(dev,owner,"vk-spatial",model,asset,instances,view,1,1);
        enough=calibration.estimate(Route::Legacy).samples>=3&&
            calibration.estimate(Route::Rebuild).samples>=3&&
            calibration.estimate(Route::FullRefit).samples>=3;
        dev.endFrame();
    }
    AIVERSE_TEST_CHECK(enough);
    for(int i=0;i<16&&calibration.pending();++i){
        view.viewProjection=mat4::translate({i%2?-12.f:0.f,0,0});
        dev.beginFrame(64,64);
        calibration.pollCompleted(dev,owner,"vk-spatial",model,asset,instances,view,1,1);
        dev.endFrame();
    }
    AIVERSE_TEST_CHECK(!calibration.pending()&&dev.waitForSubmittedGpuWork());
    dev.beginFrame(64,64);
    view.viewProjection=mat4::identity();
    const auto baseline=calibration.estimateFor(dev,owner,"vk-spatial",model,asset,
        instances,view,1,1,Route::Legacy);
    AIVERSE_TEST_CHECK(baseline.samples>=3);
    auto movedView=view;movedView.viewProjection=mat4::translate({-12.f,0,0});
    AIVERSE_TEST_CHECK(calibration.estimateFor(dev,owner,"vk-spatial",model,asset,
        instances,movedView,1,1,Route::Legacy).samples==baseline.samples);
    auto different=instances;different[0].objectToWorld[12]=6.f;
    AIVERSE_TEST_CHECK(calibration.estimateFor(dev,owner,"vk-spatial",model,asset,
        different,view,1,1,Route::Legacy).samples==0);
    different=instances;++different[0].instanceToken;
    AIVERSE_TEST_CHECK(calibration.estimateFor(dev,owner,"vk-spatial",model,asset,
        different,view,1,1,Route::Legacy).samples==0);
    AIVERSE_TEST_CHECK(calibration.estimateFor(dev,owner,"vk-spatial",model,asset,
        instances,view,1,2,Route::Legacy).samples==0);
    calibration.setDynamicWorkloads(dev,false);
    AIVERSE_TEST_CHECK(calibration.estimateFor(dev,owner,"vk-spatial",model,asset,
        instances,view,1,1,Route::Legacy).samples==0);
    dev.endFrame();
    AIVERSE_TEST_CHECK(dev.waitForSubmittedGpuWork()&&calibration.shutdown(dev));
    std::cout<<"[strata-vulkan] dynamic whole-group calibration evidence PASS\n";
}

// Strict physical automatic scheduling acceptance. Small explicit
// window budget is deliberately exhausted; no speedup is required.
static void testAutomaticBatchCalibration(gfx::Device& dev,const GpuMetadataScene& owner,
    const Model& model,const ModelAsset& asset){
    using Auto=StrataSpatialBatchCalibration::AutoResult;
    using Route=spatial::MortonCostRoute;
    StrataSpatialBatchCalibration calibration{SpatialSnapshotGpuLimits{4,8u*1024u*1024u,UINT64_MAX,true}};
    StrataSpatialBatchCalibration competingScene{SpatialSnapshotGpuLimits{4,8u*1024u*1024u,UINT64_MAX,true}};
    const auto acceptedBefore=dev.gpuBackgroundWorkBudget().stats().accepted;
    spatial::MortonBatchTrialLimits limits;
    limits.minFrameGap=4;limits.maxAttemptsPerWindow=2;limits.windowFrames=128;
    std::vector<GpuSceneInstance> instances;
    for(uint32_t i=0;i<4;++i)
        instances.push_back(makeGpuSceneInstance(mat4::translate({i<2?0.f:12.f,0,0}),0,9900+i));
    GpuPassConfig view{};view.viewProjection=mat4::identity();
    view.width=640;view.height=480;view.maxOutputClusters=8;
    view.clipDepthZeroToOne=dev.info().clipDepthZeroToOne;
    uint32_t scheduled=0,polled=0,denied=0;
    for(int i=0;i<48;++i){
        dev.beginFrame(64,64);
        const auto result=calibration.automaticTick(dev,owner,"vk-spatial",model,asset,instances,view,1,1,limits);
        if(result==Auto::Scheduled){
            ++scheduled;
            // Another independent scene with its own local budget must
            // not encode a trial on this device while the fence is live.
            AIVERSE_TEST_CHECK(competingScene.automaticTick(dev,owner,"vk-spatial",
                model,asset,instances,view,2,1,limits)==Auto::DeviceBudgetDenied);
            AIVERSE_TEST_CHECK(!competingScene.pending());
        }
        if(result==Auto::Polled)++polled;
        if(result==Auto::BudgetDenied)++denied;
        AIVERSE_TEST_CHECK(result!=Auto::Refused);
        AIVERSE_TEST_CHECK(calibration.automaticTick(dev,owner,"vk-spatial",model,asset,
            instances,view,1,1,limits)==Auto::Refused);
        dev.endFrame();
    }
    AIVERSE_TEST_CHECK(scheduled==2&&polled==2&&denied>0&&!calibration.pending());
    AIVERSE_TEST_CHECK(calibration.estimate(Route::Legacy).samples==1&&
        calibration.estimate(Route::Rebuild).samples==1);
    AIVERSE_TEST_CHECK(dev.gpuBackgroundWorkBudget().stats().accepted==acceptedBefore+2);
    AIVERSE_TEST_CHECK(dev.waitForSubmittedGpuWork()&&competingScene.shutdown(dev)&&calibration.shutdown(dev));
    std::cout<<"[strata-vulkan] automatic batch trial budget PASS\n";
}

static bool testOwnedSpatialVulkan(gfx::Device& dev,bool requireCalibration=false){
    using Route=spatial::MortonSnapshotRoute;
    if(!dev.supportsBufferPushConstantCompute(8)||!dev.supportsStorageUniformCompute(9)||
       !dev.supportsMultiDrawIndirect()){
        std::cout<<"[strata-vulkan] owned SPATIUM SKIP: required RHI caps unavailable\n";
        return false;
    }
    Model model;model.vertices.resize(3);model.indices={0,1,2};
    model.vertices[0].pos={-.2f,-.2f,.4f};
    model.vertices[1].pos={.2f,-.2f,.4f};
    model.vertices[2].pos={0,.2f,.4f};
    model.nodes.resize(1);model.nodes[0].mesh=0;model.bindWorld={mat4::identity()};
    model.order={0};model.meshes.resize(1);model.materials.resize(1);
    aiverse::render::Primitive p;p.indexCount=p.vertexCount=3;
    model.meshes[0].primitives.push_back(p);
    auto asset=sample();asset.primitives[0].material=0;
    asset.primitives[0].geometry.nodes[0].materialGroup=0;
    asset.sourceSeamsCertified=true;asset.primitives[0].geometry.seamCertified=true;
    GpuMetadataScene owner;
    SpatialSnapshotGpu spatialOwner{SpatialSnapshotGpuLimits{16,8u*1024u*1024u,UINT64_MAX}};
    SpatialSnapshotGpu noBudget{SpatialSnapshotGpuLimits{16,1,UINT64_MAX}};
    StrataSpatialAdaptive adaptive{SpatialSnapshotGpuLimits{16,8u*1024u*1024u,UINT64_MAX}};
    dev.beginFrame(64,64);
    AIVERSE_TEST_CHECK(uploadModelToGeometryPool(dev,model));
    AIVERSE_TEST_CHECK(owner.stage(dev,"vk-spatial",model,asset));
    GpuMetadataScene::IndexBinding binding;
    AIVERSE_TEST_CHECK(owner.indexBinding("vk-spatial",model,binding));
    GpuPassConfig view{};view.viewProjection=mat4::identity();
    view.width=640;view.height=480;view.maxOutputClusters=32;
    view.clipDepthZeroToOne=dev.info().clipDepthZeroToOne;
    std::vector<GpuSceneInstance> instances;
    for(uint32_t i=0;i<16;++i)
        instances.push_back(makeGpuSceneInstance(mat4::translate({i<8?0.f:12.f,0,0}),0,3000+i));
    unsigned requested=0,received=0;
    auto read=[&](const GpuSelectionSubmission& result,const auto& request){
        ++requested;
        AIVERSE_TEST_CHECK(request(result,[&,snapshot=instances,pass=view](GpuSelectionReadback data){
            std::string reason;
            AIVERSE_TEST_CHECK(compareGpuSelection(asset,snapshot,pass,binding.firstIndex,data,&reason));
            AIVERSE_TEST_CHECK(data.counters.produced==8);
            ++received;
        }));
    };
    auto submit=[&](Route expected,uint64_t epoch=1){
        GpuSelectionSubmission result;
        AIVERSE_TEST_CHECK(spatialOwner.dispatch(dev,owner,"vk-spatial",model,asset,
            instances,view,1,epoch,true,result));
        AIVERSE_TEST_CHECK(result.valid()&&result.spatialPrefilterApplied&&
            !result.indirect.valid()&&result.spatialMaintenance==expected);
        read(result,[&](const auto& s,auto cb){return spatialOwner.requestReadback(dev,s,std::move(cb));});
    };
    auto drain=[&](){
        dev.endFrame();
        for(int i=0;i<12&&received!=requested;++i){dev.beginFrame(64,64);dev.endFrame();}
        AIVERSE_TEST_CHECK(received==requested);
        AIVERSE_TEST_CHECK(dev.waitForSubmittedGpuWork());
    };
    GpuSelectionSubmission refused;
    AIVERSE_TEST_CHECK(!noBudget.dispatch(dev,owner,"vk-spatial",model,asset,
        instances,view,1,1,true,refused)&&!refused.valid()&&noBudget.accelerationLogicalBytes()==0);
    for(int i=0;i<3;++i)submit(Route::Rebuild);
    AIVERSE_TEST_CHECK(!spatialOwner.dispatch(dev,owner,"vk-spatial",model,asset,
        instances,view,1,1,true,refused)&&!refused.valid());
    AIVERSE_TEST_CHECK(!spatialOwner.shutdown(dev));
    AIVERSE_TEST_CHECK(spatialOwner.accelerationLogicalBytes()<=8u*1024u*1024u);
    drain();
    dev.beginFrame(64,64);submit(Route::Reuse);drain();
    instances[0]=makeGpuSceneInstance(mat4::translate({.1f,0,0}),0,3000);
    dev.beginFrame(64,64);submit(Route::DirtyRefit);drain();
    for(uint32_t i=1;i<4;++i)
        instances[i]=makeGpuSceneInstance(mat4::translate({.1f,0,0}),0,3000+i);
    dev.beginFrame(64,64);submit(Route::FullRefit);drain();
    dev.beginFrame(64,64);submit(Route::Rebuild,2);drain();
    // Without independent parity evidence the adaptive adapter must use
    // legacy, even if diagnostic trials are enabled.
    dev.beginFrame(64,64);
    GpuSelectionSubmission baseline;
    AIVERSE_TEST_CHECK(adaptive.dispatch(dev,owner,"vk-spatial",model,asset,
        instances,view,1,2,{1,2,16},false,true,baseline));
    AIVERSE_TEST_CHECK(baseline.valid()&&!baseline.spatialPrefilterApplied&&!baseline.indirect.valid());
    read(baseline,[&](const auto& s,auto cb){return adaptive.requestReadback(dev,s,std::move(cb));});
    drain();
    AIVERSE_TEST_CHECK(requested==8&&received==8);
    // Independent A/B probe: compare both GPU readbacks and the CPU oracle.
    dev.beginFrame(64,64);
    AIVERSE_TEST_CHECK(adaptive.beginParityProbe(dev,owner,"vk-spatial",model,asset,
        instances,view,1,2));
    AIVERSE_TEST_CHECK(adaptive.parityProbePending());
    dev.endFrame();
    SpatialParityReport parity{};
    for(int i=0;i<16;++i){
        dev.beginFrame(64,64);
        parity=adaptive.pollParityProbe(dev,owner,"vk-spatial",model,asset,1,2);
        dev.endFrame();
        if(parity.status!=SpatialParityStatus::Pending)break;
    }
    AIVERSE_TEST_CHECK(parity.status==SpatialParityStatus::Matched&&
        parity.legacyRanges==8&&parity.spatialRanges==8&&
        parity.spatialExamined<parity.legacyExamined&&
        parity.instanceCount==16&&parity.sourceKey=="vk-spatial"&&
        !adaptive.parityProbePending());
    AIVERSE_TEST_CHECK(adaptive.pollParityProbe(dev,owner,"vk-spatial",model,asset,1,3)
        .status==SpatialParityStatus::None);
    AIVERSE_TEST_CHECK(adaptive.hasExactParity(dev,owner,"vk-spatial",model,asset,instances,view,1,2));
    AIVERSE_TEST_CHECK(!adaptive.hasExactParity(dev,owner,"vk-spatial",model,asset,instances,view,1,3));
    auto changedView=view;
    changedView.errorThresholdPixels*=2;
    AIVERSE_TEST_CHECK(!adaptive.hasExactParity(dev,owner,"vk-spatial",model,asset,instances,changedView,1,2));
    changedView=view;changedView.viewProjection=mat4::translate({.1f,0,0});
    AIVERSE_TEST_CHECK(!adaptive.hasExactParity(dev,owner,"vk-spatial",model,asset,instances,changedView,1,2));
    auto changedInstances=instances;
    std::swap(changedInstances[0],changedInstances[1]);
    AIVERSE_TEST_CHECK(!adaptive.hasExactParity(dev,owner,"vk-spatial",model,asset,changedInstances,view,1,2));
    changedInstances=instances;
    changedInstances[0]=makeGpuSceneInstance(mat4::translate({.2f,0,0}),0,3000);
    AIVERSE_TEST_CHECK(!adaptive.hasExactParity(dev,owner,"vk-spatial",model,asset,changedInstances,view,1,2));
    testSharedSpatialBatch(dev,owner,model,asset,binding.firstIndex);
    if(requireCalibration){
        testCompleteBatchCalibration(dev,owner,model,asset);
        testDynamicBatchCalibration(dev,owner,model,asset);
        testAutomaticBatchCalibration(dev,owner,model,asset);
    }
    testVerifiedSpatialNegative(dev,owner,model,asset,binding.firstIndex);
    testVerifiedSpatialOverflow(dev);
    model.markMaterialChanged();
    AIVERSE_TEST_CHECK(!adaptive.hasExactParity(dev,owner,"vk-spatial",model,asset,instances,view,1,2));
    AIVERSE_TEST_CHECK(dev.waitForSubmittedGpuWork());
    std::cout<<"[strata-vulkan] owned SPATIUM independent A/B probe PASS\n";
    AIVERSE_TEST_CHECK(adaptive.shutdown(dev)&&spatialOwner.shutdown(dev)&&noBudget.shutdown(dev));
    owner.shutdown(dev);releaseModelGeometryPool(dev,model);
    std::cout<<"[strata-vulkan] owned SPATIUM parity PASS cases=8\n";
    return true;
}

static void testSpatialIndirectBytes(){
    GpuPassConfig view{};view.maxOutputClusters=2;view.baseVertex=7;
    view.gpuFallbackEnabled=true;view.gpuFallbackFirstIndex=12;
    view.gpuFallbackIndexCount=6;view.gpuFallbackBaseVertex=7;
    using Command=gfx::DrawIndexedIndirectCommand;
    std::array<Command,2> commands{{{3,1,400,7,0},{0,0,0,0,0}}};
    auto bytes=[&](){return std::span(reinterpret_cast<const uint8_t*>(commands.data()),sizeof(commands));};
    GpuSelectionReadback read;
    read.status=GpuSelectionReadback::Status::Valid;read.counters.produced=1;
    read.ranges={{1,400,3,0,0,0,0,0}};
    AIVERSE_TEST_CHECK(validateSpatialIndirectBytes(bytes(),read,view));
    commands[0].baseVertex=8;AIVERSE_TEST_CHECK(!validateSpatialIndirectBytes(bytes(),read,view));
    commands[0].baseVertex=7;commands[1].instanceCount=1;
    AIVERSE_TEST_CHECK(!validateSpatialIndirectBytes(bytes(),read,view));
    commands[1]={0,0,0,0,0};commands[0]={6,1,12,7,0};
    read.status=GpuSelectionReadback::Status::Overflow;read.counters.overflow=1;
    AIVERSE_TEST_CHECK(validateSpatialIndirectBytes(bytes(),read,view));
    commands[1].indexCount=3;AIVERSE_TEST_CHECK(!validateSpatialIndirectBytes(bytes(),read,view));
    commands[1].indexCount=0;commands[0].firstIndex=13;
    AIVERSE_TEST_CHECK(!validateSpatialIndirectBytes(bytes(),read,view));
    commands[0].firstIndex=12;read.status=GpuSelectionReadback::Status::ReadbackFailed;
    AIVERSE_TEST_CHECK(!validateSpatialIndirectBytes(bytes(),read,view));
}

static void testSpatialParityComparison(){
    GpuSelectionReadback a,b;
    a.status=b.status=GpuSelectionReadback::Status::Valid;
    a.ranges={{1,400,3,0,0,0,0,0},{2,403,3,0,1,0,3,0}};
    a.counters.produced=2;b=a;
    std::swap(b.ranges[0],b.ranges[1]);b.counters.examined=10;
    AIVERSE_TEST_CHECK(equalSpatialSelection(a,b));
    b.ranges[0].materialGroup=7;
    AIVERSE_TEST_CHECK(!equalSpatialSelection(a,b));
    b=a;b.counters.overflow=1;AIVERSE_TEST_CHECK(!equalSpatialSelection(a,b));
    b=a;b.counters.invalid=1;AIVERSE_TEST_CHECK(!equalSpatialSelection(a,b));
    b=a;b.counters.produced=1;AIVERSE_TEST_CHECK(!equalSpatialSelection(a,b));
    b=a;b.ranges[0].reserved=1;AIVERSE_TEST_CHECK(!equalSpatialSelection(a,b));
    b=a;b.ranges[0].indexCount=0;AIVERSE_TEST_CHECK(!equalSpatialSelection(a,b));
    b=a;b.status=GpuSelectionReadback::Status::ReadbackFailed;
    AIVERSE_TEST_CHECK(!equalSpatialSelection(a,b));
    a.ranges[1]=a.ranges[0];b=a;AIVERSE_TEST_CHECK(!equalSpatialSelection(a,b));
    a.ranges.clear();a.counters.produced=0;b=a;
    AIVERSE_TEST_CHECK(equalSpatialSelection(a,b));
}

int main(int argc,char** argv) {
    const bool compileOnly=argc==2 && std::string(argv[1])=="--compile-only";
    const bool requireCalibration=argc==2 && std::string(argv[1])=="--require-spatium-calibration";
    const bool requireSpatial=requireCalibration||(argc==2 && std::string(argv[1])=="--require-spatium");
    const bool requireDevice=requireSpatial||(argc==2 && std::string(argv[1])=="--require-device");
    if(argc>2 || (argc==2 && !compileOnly && !requireDevice)) {
        std::cerr<<"usage: strata_vulkan_kernel [--compile-only|--require-device|--require-spatium|--require-spatium-calibration]\n";
        return 2;
    }
    testSpatialParityComparison();
    testSpatialIndirectBytes();
    std::string error;
    std::vector<uint32_t> spirv;
    AIVERSE_TEST_CHECK(aiverse::gfx::vk::compileComputeProgram(
        kVulkanGpuCulling,spirv,&error));
    AIVERSE_TEST_CHECK(error.empty() && spirv.size()>20);
    AIVERSE_TEST_CHECK(spirv.front()==0x07230203u); // SPIR-V magic
    const auto saved=spirv;
    AIVERSE_TEST_CHECK(!aiverse::gfx::vk::compileComputeProgram(
        "#version 450\nvoid main(){missing_function();}",spirv,&error));
    AIVERSE_TEST_CHECK(!error.empty() && spirv==saved);
    std::cout<<"[strata-vulkan] GLSL/SPIR-V compiler contract PASS\n";
    for(const auto* source:{vulkanCompleteCasterCullingShader(),vulkanSpatialCullingShader(),vulkanSpatialVerifiedCullingShader(),kGiGpuClusterCasterScanGlsl,
                             kGiGpuClusterCasterExpandGlsl,kGiGpuCasterRefitGlsl}){
        AIVERSE_TEST_CHECK(aiverse::gfx::vk::compileComputeProgram(source,spirv,&error));
        AIVERSE_TEST_CHECK(!spirv.empty()&&spirv.front()==0x07230203u);
    }
    AIVERSE_TEST_CHECK(aiverse::gfx::vk::compileComputeProgram(luma_vk::kDirectPbrStatus,spirv,error));
    if(compileOnly)return 0;

    auto device=createVulkanDevice(VulkanWindow{},&error);
    if(!device) {
        std::cout<<"[strata-vulkan] "<<(requireDevice ? "FAIL" : "SKIP")
                 <<" no device: "<<error<<"\n";
        return requireDevice ? 1 : 77;
    }
    if(!device->supportsCompute()) {
        std::cout<<"[strata-vulkan] "<<(requireDevice ? "FAIL" : "SKIP")
                 <<" compute unsupported\n";
        return requireDevice ? 1 : 77;
    }
    if(requireSpatial)return testOwnedSpatialVulkan(*device,requireCalibration)?0:1;
    testComputeLayouts(*device);
    const auto asset=sample();
    std::vector<uint8_t> metadata;
    AIVERSE_TEST_CHECK(packGpuMetadata(asset,metadata,&error));
    GpuMetadataHeader header{};
    std::memcpy(&header,metadata.data(),sizeof(header));
    header.version=2;
    std::memcpy(metadata.data(),&header,sizeof(header));
    GpuPrimitive primitive{};
    std::memcpy(&primitive,metadata.data()+header.primitivesByteOffset,
                sizeof(primitive));
    primitive.gpuFirstIndex=400;
    std::memcpy(metadata.data()+header.primitivesByteOffset,
                &primitive,sizeof(primitive));
    gfx::BufferDesc desc{};
    desc.type=gfx::BufferType::Storage;
    desc.usage=gfx::Usage::Immutable;
    desc.data=metadata.data();
    desc.size=metadata.size();
    desc.label="strata Vulkan metadata validation fixture";
    const auto gpuMetadata=device->createBuffer(desc);
    AIVERSE_TEST_CHECK(gpuMetadata.valid());

    GpuClusterCulling culling;
    auto instance=makeGpuSceneInstance(mat4::identity(),0,121);
    GpuPassConfig view;
    view.viewProjection=mat4::identity();
    view.width=640;view.height=480;
    view.maxOutputClusters=16;
    view.errorThresholdPixels=1.0f;
    view.baseVertex=7; // verify indexed Vulkan vertexOffset propagation
    bool callbackCalled=false;
    GpuSelectionReadback result;
    device->beginFrame(64,64);
    GpuSelectionSubmission submission;
    const uint64_t serial=device->frameSerial();
    AIVERSE_TEST_CHECK(culling.dispatch(*device,gpuMetadata,{instance},
                            view,serial,submission));
    AIVERSE_TEST_CHECK(submission.valid() && submission.gpuIndirectPrepared());
    AIVERSE_TEST_CHECK(culling.requestReadback(*device,submission,
        [&](GpuSelectionReadback read){
            callbackCalled=true;
            result=std::move(read);
        }));
    bool commandsReady=false;
    std::vector<uint8_t> commands;
    AIVERSE_TEST_CHECK(device->readBufferAsync(submission.indirect,
        sizeof(gfx::DrawIndexedIndirectCommand)*view.maxOutputClusters,
        [&](std::vector<uint8_t> bytes){
            commands=std::move(bytes);
            commandsReady=true;
        }));
    AIVERSE_TEST_CHECK(!callbackCalled && !commandsReady);
    device->endFrame();
    // Frame slots are fence-guarded. Two subsequent submissions allow
    // async Vulkan readback callback to arrive when the originating slot
    // has completed, with no explicit CPU GPU-wait in the render path.
    for(int frame=0;frame<3 && (!callbackCalled || !commandsReady);++frame){
        device->beginFrame(64,64);
        device->endFrame();
    }
    AIVERSE_TEST_CHECK(callbackCalled && result.valid());
    AIVERSE_TEST_CHECK(result.counters.invalid==0 && result.counters.overflow==0);
    AIVERSE_TEST_CHECK(compareGpuSelection(asset,{instance},view,400,result,&error));
    // Stage16.4c: real headless GPU selection on two *different* cameras
    // (spot-depth projection and mirrored planar view). No main-view
    // range or indirect buffer may be treated as their valid output.
    const mat4 auxiliaryCameras[]={
        mat4::scale({.75f,.65f,1.f}),
        mat4::scale({-1.f,1.f,1.f})
    };
    for(const auto& projection:auxiliaryCameras){
        auto perPass=view;
        perPass.viewProjection=projection;
        bool passReady=false;
        GpuSelectionReadback selected{};
        device->beginFrame(64,64);
        GpuSelectionSubmission submitted{};
        AIVERSE_TEST_CHECK(culling.dispatch(*device,gpuMetadata,{instance},perPass,
                                device->frameSerial(),submitted));
        AIVERSE_TEST_CHECK(submitted.gpuIndirectPrepared());
        AIVERSE_TEST_CHECK(culling.requestReadback(*device,submitted,
            [&](GpuSelectionReadback read){
                selected=std::move(read);
                passReady=true;
            }));
        device->endFrame();
        for(int n=0;n<3 && !passReady;++n){
            device->beginFrame(64,64);
            device->endFrame();
        }
        AIVERSE_TEST_CHECK(passReady && selected.valid());
        AIVERSE_TEST_CHECK(compareGpuSelection(asset,{instance},perPass,400,
                                   selected,&error));
    }
    AIVERSE_TEST_CHECK(commandsReady && commands.size()==
           sizeof(gfx::DrawIndexedIndirectCommand)*view.maxOutputClusters);
    gfx::DrawIndexedIndirectCommand first{};
    std::memcpy(&first,commands.data(),sizeof(first));
    AIVERSE_TEST_CHECK(first.indexCount==3 && first.instanceCount==1);
    AIVERSE_TEST_CHECK(first.firstIndex==400 && first.baseVertex==7);
    AIVERSE_TEST_CHECK(first.firstInstance==0);
    for(uint32_t i=1;i<view.maxOutputClusters;++i){
        gfx::DrawIndexedIndirectCommand zero{};
        std::memcpy(&zero,commands.data()+
                    size_t(i)*sizeof(zero),sizeof(zero));
        AIVERSE_TEST_CHECK(zero.indexCount==0 && zero.instanceCount==0);
    }
    // GPU-side overflow/invalid guard is independent of CPU readback:
    // malformed primitive references must zero every indirect command.
    const auto invalidInstance=makeGpuSceneInstance(mat4::identity(),99,121);
    device->beginFrame(64,64);
    GpuSelectionSubmission rejected;
    AIVERSE_TEST_CHECK(culling.dispatch(*device,gpuMetadata,{invalidInstance},view,
                            device->frameSerial(),rejected));
    AIVERSE_TEST_CHECK(rejected.gpuIndirectPrepared());
    std::vector<uint8_t> rejectedCommands;
    bool rejectedReady=false;
    AIVERSE_TEST_CHECK(device->readBufferAsync(rejected.indirect,
        sizeof(gfx::DrawIndexedIndirectCommand)*view.maxOutputClusters,
        [&](std::vector<uint8_t> bytes){
            rejectedCommands=std::move(bytes);
            rejectedReady=true;
        }));
    device->endFrame();
    for(int frame=0;frame<3 && !rejectedReady;++frame){
        device->beginFrame(64,64);
        device->endFrame();
    }
    AIVERSE_TEST_CHECK(rejectedReady);
    for(uint32_t i=0;i<view.maxOutputClusters;++i){
        gfx::DrawIndexedIndirectCommand command{};
        std::memcpy(&command,rejectedCommands.data()+
                    size_t(i)*sizeof(command),sizeof(command));
        AIVERSE_TEST_CHECK(command.indexCount==0);
    }
    // With a strictly validated full-primitive fallback contract, invalid
    // GPU selection must submit ONE original source command instead of
    // leaving an empty frame. This test only checks GPU command bytes; the
    // material and transform gate is tested independently by the router.
    auto guarded=view;
    guarded.gpuFallbackEnabled=true;
    guarded.gpuFallbackFirstIndex=123;
    guarded.gpuFallbackIndexCount=3;
    guarded.gpuFallbackBaseVertex=7;
    device->beginFrame(64,64);
    GpuSelectionSubmission fallback;
    AIVERSE_TEST_CHECK(culling.dispatch(*device,gpuMetadata,{invalidInstance},guarded,
                            device->frameSerial(),fallback));
    AIVERSE_TEST_CHECK(fallback.gpuIndirectPrepared());
    bool fallbackReady=false;
    std::vector<uint8_t> fallbackCommands;
    AIVERSE_TEST_CHECK(device->readBufferAsync(fallback.indirect,
        sizeof(gfx::DrawIndexedIndirectCommand)*guarded.maxOutputClusters,
        [&](std::vector<uint8_t> bytes){
            fallbackReady=true;
            fallbackCommands=std::move(bytes);
        }));
    device->endFrame();
    for(int frame=0;frame<3 && !fallbackReady;++frame){
        device->beginFrame(64,64);
        device->endFrame();
    }
    AIVERSE_TEST_CHECK(fallbackReady && fallbackCommands.size()==
           guarded.maxOutputClusters*sizeof(gfx::DrawIndexedIndirectCommand));
    gfx::DrawIndexedIndirectCommand original{};
    std::memcpy(&original,fallbackCommands.data(),sizeof(original));
    AIVERSE_TEST_CHECK(original.indexCount==3 && original.instanceCount==1);
    AIVERSE_TEST_CHECK(original.firstIndex==123 && original.baseVertex==7);
    for(uint32_t i=1;i<guarded.maxOutputClusters;++i){
        gfx::DrawIndexedIndirectCommand empty{};
        std::memcpy(&empty,fallbackCommands.data()+
                    size_t(i)*sizeof(empty),sizeof(empty));
        AIVERSE_TEST_CHECK(empty.indexCount==0 && empty.instanceCount==0);
    }

    culling.shutdown(*device);
    device->destroyBuffer(gpuMetadata);
    testVulkanTemporalParity(*device);
    testCheckedCasterVulkan(*device);
    testOwnedSpatialVulkan(*device);
    std::cout<<"[strata-vulkan] compute GPU selection parity PASS\n";
    return 0;
}
