// Stage 11: Real Metal raster parity for the SAME pooled source vertex
// allocation. This test does not change production Renderer3D routing.
// Captures are taken in separate frames (NEVER double-draw the same source).
#include "engine/render/Renderer3D.h"
#include "engine/render/StrataRenderRouting.h"
#include "engine/render/StrataSpatialBatchMask.h"
#include "engine/render/StrataMetalIcbProbe.h"
#include "engine/render/StrataMetalFrameCost.h"
#include <chrono>
#include "engine/render/GlobalGeometryPool.h"
#include "engine/platform/Platform.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

using namespace aiverse;
using namespace aiverse::render;

namespace {
constexpr int kWidth = 800, kHeight = 600;
enum class Mode : size_t { Empty=0, Legacy=1, Fine=2, Coarse=3 };
const char* modeName(Mode m) {
    switch (m) {
        case Mode::Empty: return "empty";
        case Mode::Legacy: return "legacy";
        case Mode::Fine: return "strata-fine";
        case Mode::Coarse: return "strata-coarse";
    }
    return "?";
}

struct Fixture {
    gfx::Device* device = nullptr;
    Renderer3D renderer;
    Model source, fine, coarse;
    strata::ModelAsset asset;
    strata::GpuMetadataScene residency;
    strata::StrataSpatialBatchMask spatialBatch{strata::SpatialSnapshotGpuLimits{8,8u*1024u*1024u,UINT64_MAX,true}};
    std::array<strata::StrataMetalIcbProbe,2> icbProbes;
    bool requireIcb=false, multiIcb=false, batchedIcb=false, requireCost=false, mixedGeneric=false;
    bool costVerified=false;
    static constexpr int kCostWarmup=6,kCostPairs=12,kCostFrames=2*kCostPairs;
    int costBegin=0;
    gfx::GpuTimingRouter::Subscriber costSubscriber=0;
    std::array<strata::MetalFrameCostSample,kCostFrames> costSamples{};
    std::array<bool,kCostFrames> costReceived{};
    strata::MetalFrameCostPolicy costPolicy;
    uint32_t probeCount()const{return multiIcb?2u:1u;}
    uint32_t originalCount()const{return batchedIcb?5u:multiIcb?3u:1u;}
    uint32_t probeOrdinal(uint32_t i)const{return batchedIcb?2u+2u*i:i;}
    Mesh floor{};
    uint32_t firstIndex = 0;
    int frame = 0;
    bool failed = false;
    bool verified = false;
    std::string failure;
    std::array<std::vector<uint8_t>,4> captures{};
    std::array<bool,4> received{};
    std::array<uint32_t,4> statusReceived{};
    std::array<uint32_t,4> opaqueInstances{};
    std::array<uint32_t,4> shadowDraws{};
    std::array<uint32_t,4> opaqueDraws{};
    std::array<uint32_t,4> modelSubmissions{};

    void fail(const std::string& msg) {
        if (failed) return;
        failed = true;
        failure = msg;
        std::fprintf(stderr, "[strata-raster] FAIL: %s\n", msg.c_str());
    }

    void makeSource() {
        source.path = "strata-raster-original";
        source.batching.autoLod = false;
        source.vertices.resize(4);
        for (size_t i = 0; i != 4; ++i) {
            auto& v = source.vertices[i];
            v.pos = {(i & 1) ? 0.8f : -0.8f,
                     (i & 2) ? 0.8f : -0.8f, 0.0f};
            v.nrm = {0, 0, 1};
            v.uv = {(i & 1) ? 1.f : 0.f, (i & 2) ? 1.f : 0.f};
        }
        source.indices = {0,1,2, 1,3,2};
        Material mat;
        mat.doubleSided = true;
        mat.baseColor = {.93f,.27f,.12f,1.f};
        mat.roughness = .67f;
        source.materials.push_back(mat);
        MeshDef mesh;
        Primitive p{};
        p.material = 0;
        p.firstIndex = 0; p.indexCount = 6;
        p.firstVertex = 0; p.vertexCount = 4;
        p.boundsMin = {-0.8f,-0.8f,-0.01f};
        p.boundsMax = { 0.8f, 0.8f, 0.01f};
        mesh.primitives.push_back(p);
        mesh.boundsMin = p.boundsMin;
        mesh.boundsMax = p.boundsMax;
        source.meshes.push_back(mesh);
        Node node;
        node.mesh = 0;
        source.nodes.push_back(node);
        source.finalize();

        strata::ModelPrimitiveAsset primitive{};
        primitive.mesh = 0;
        primitive.primitive = 0;
        primitive.material = 0;
        auto& a = primitive.geometry;
        // Parent and both children cover EXACTLY the original two
        // triangles, including winding, UVs, normals and material.
        // No LOD simplification tolerance is involved in this strict probe.
        a.indices = {0,1,2, 1,3,2, 0,1,2, 1,3,2};
        a.roots = {0};
        a.nodes.resize(3);
        a.bounds.resize(3);
        a.nodes[0].firstIndex = 0;
        a.nodes[0].indexCount = 6;
        a.nodes[0].firstChild = 1;
        a.nodes[0].childCount = 2;
        a.nodes[0].geometricError = 0.25f;
        a.nodes[1].firstIndex = 6; a.nodes[1].indexCount = 3;
        a.nodes[2].firstIndex = 9; a.nodes[2].indexCount = 3;
        for (size_t i=0; i<3; ++i) {
            a.nodes[i].resident = true;
            a.nodes[i].materialGroup = 0;
            a.bounds[i] = {{-.8f,-.8f,-.02f},{.8f,.8f,.02f}};
        }
        if(requireIcb){asset.sourceSeamsCertified=true;a.seamCertified=true;}
        asset.primitives.push_back(std::move(primitive));
    }

    void makeAlias(Model& alias, bool leaves) {
        alias.path = leaves ? "strata-raster-leaves" : "strata-raster-parent";
        alias.batching.autoLod = false;
        alias.vertices = source.vertices; // CPU metadata only; NOT uploaded
        alias.indices = asset.primitives[0].geometry.indices;
        alias.materials = source.materials;
        alias.nodes = source.nodes;
        alias.meshes = source.meshes;
        alias.meshes[0].materialBatches.clear();
        alias.meshes[0].shadowBatch = {};
        alias.meshes[0].primitives.clear();
        const auto& tree = asset.primitives[0].geometry.nodes;
        for (uint32_t i = leaves ? 1u : 0u;
             i < (leaves ? 3u : 1u); ++i) {
            Primitive p{};
            p.material = 0;
            p.firstIndex = tree[i].firstIndex;
            p.indexCount = tree[i].indexCount;
            p.firstVertex = 0; p.vertexCount = 4;
            p.boundsMin = {-0.8f,-0.8f,-.01f};
            p.boundsMax = { .8f, .8f, .01f};
            alias.meshes[0].primitives.push_back(p);
        }
        alias.finalize();
        // Borrow ONLY the already uploaded original pooled VB/IB. The two
        // aliases own no RHI resources and must NEVER call releaseModel().
        alias.vb = source.vb;
        alias.ib = source.ib;
        alias.gpuFirstIndex = firstIndex;
        alias.gpuBaseVertex = source.gpuBaseVertex;
    }

    bool initialize(gfx::Device& d) {
        device = &d;
        if (d.info().backend != gfx::Backend::Metal ||
            !d.supportsMultiDrawIndirect() ||
            !renderer.init(d)) {
            fail("real Metal backend / Renderer3D unavailable: " +
                 d.lastError());
            return false;
        }
        // Force the Metal drawable to be readable BEFORE beginFrame acquires
        // it. Otherwise captureNextFrame() may defer a request by two frames
        // and unintentionally capture the following Legacy/Strata mode.
        d.setScreenReadable(true);
        renderer.setProfiling(true); // require actual shadow/opaque draw counters
        renderer.setShadowQuality(requireIcb?ShadowQuality::Off:ShadowQuality::High);
        if(requireIcb&&!d.supportsGpuEncodedIcb()){fail("native Metal ICB unsupported");return false;}
        renderer.setTraceEnabled(false);
        renderer.setModelReflectionsEnabled(false);
        renderer.setModelMultiDrawEnabled(batchedIcb);
        renderer.setModelInstancingEnabled(batchedIcb);
        renderer.setGpuAuthoredDrawEnabled(false);
        if(mixedGeneric)renderer.setGpuTwoPassOcclusionEnabled(false);
        renderer.setStaticCrossModelBatchMode(
            Renderer3D::StaticCrossModelBatchMode::Forbid);
        renderer.lighting.fogDensity = 0.f;
        makeSource();
        if (!uploadModelToGeometryPool(d, source)) {
            fail("source not admitted to existing shared GlobalGeometryPool");
            return false;
        }
        if (!residency.stage(d, "raster", source, asset)) {
            fail("v2 Strata index sidecar staging failed");
            return false;
        }
        strata::GpuMetadataScene::IndexBinding b;
        if (!residency.indexBinding("raster", source, b) ||
            !b.valid() || b.buffer != source.ib ||
            b.baseVertex != int32_t(source.gpuBaseVertex)) {
            fail("v2 index sidecar is not backed by the original GPU page");
            return false;
        }
        firstIndex = b.firstIndex;
        makeAlias(fine, true);
        makeAlias(coarse, false);
        floor = MeshBuilder().box({0,-1.1f,0},{8,.2f,8}).upload(d);
        if (!floor.vb.valid() || !floor.ib.valid()) {
            fail("receiver floor upload failed");
            return false;
        }
        return true;
    }

    bool checkSelectedRanges(const Camera& cam, bool leaves) {
        strata::ViewConfig view{};
        view.objectToClip = cam.proj(float(kWidth)/kHeight, true) *
                            cam.view() * mat4::identity();
        view.width = kWidth;
        view.height = kHeight;
        view.clipDepthZeroToOne = true;
        view.errorThresholdPixels = leaves ? .01f : 10000.f;
        strata::RenderCandidate c;
        std::string why;
        if (!strata::prepareRenderCandidate(
                source, asset, residency, "raster", 0, 0,
                strata::RenderPass::MainOpaque, view, c, &why)) {
            fail(std::string("stage-9 pooled selection rejected: ") + why);
            return false;
        }
        const Model& alias = leaves ? fine : coarse;
        if (c.ranges.size() != alias.meshes[0].primitives.size()) {
            fail("Strata primitive selection and raster alias disagree");
            return false;
        }
        for (size_t i = 0; i < c.ranges.size(); ++i) {
            const auto& p = alias.meshes[0].primitives[i];
            if (c.ranges[i].firstIndex != firstIndex + p.firstIndex ||
                c.ranges[i].indexCount != p.indexCount ||
                c.ranges[i].baseVertex != int32_t(source.gpuBaseVertex)) {
                fail("Strata raster draw index/base mapping is not source-aligned");
                return false;
            }
        }
        return true;
    }

    void capture(gfx::Device& d, Mode mode) {
        const auto idx = size_t(mode);
        std::printf("[strata-raster] capture requested mode=%s frame=%d "
                    "shadow=%u opaque=%u\n",
                    modeName(mode),frame,shadowDraws[idx],opaqueDraws[idx]);
        d.captureNextFrame([this,idx](int w,int h,std::vector<uint8_t> rgba) {
            if (w != kWidth || h != kHeight ||
                rgba.size() != size_t(w*h*4)) {
                fail("invalid Metal screenshot dimensions");
                return;
            }
            const auto mode = Mode(idx);
            std::string prefix = "strata-raster";
            if (const char* p = std::getenv("AIVERSE_STRATA_RASTER_CAPTURE_PREFIX"))
                prefix = p;
            std::ofstream ppm(prefix + "-" + modeName(mode) + ".ppm",
                              std::ios::binary);
            ppm << "P6\n" << w << " " << h << "\n255\n";
            for (size_t pos = 0; pos < rgba.size(); pos += 4)
                ppm.write(reinterpret_cast<const char*>(rgba.data()+pos), 3);
            if (!ppm) {
                fail("unable to write raster A/B PPM capture");
                return;
            }
            captures[idx] = std::move(rgba);
            received[idx] = true;
            std::printf("[strata-raster] capture received mode=%s "
                        "callback_frame=%d bytes=%zu\n",
                        modeName(mode),frame,captures[idx].size());
        });
    }

    void verify() {
        if (failed) return;
        for (bool got : received)
            if (!got) { fail("missing real GPU screenshot"); return; }
        if(requireIcb&&(statusReceived[size_t(Mode::Fine)]!=probeCount()||
                       statusReceived[size_t(Mode::Coarse)]!=probeCount())){
            fail("missing actual GPU ICB selection/fallback status");return;
        }
        const auto& empty = captures[size_t(Mode::Empty)];
        const auto& legacy = captures[size_t(Mode::Legacy)];
        const auto& a = captures[size_t(Mode::Fine)];
        const auto& b = captures[size_t(Mode::Coarse)];
        if (legacy == empty) {
            std::fprintf(stderr,
                "[strata-raster] identical Empty/Legacy: "
                "shadow empty=%u legacy=%u, opaque empty=%u legacy=%u\n",
                shadowDraws[size_t(Mode::Empty)],
                shadowDraws[size_t(Mode::Legacy)],
                opaqueDraws[size_t(Mode::Empty)],
                opaqueDraws[size_t(Mode::Legacy)]);
            fail("Legacy and empty screenshots identical; model invisible "
                 "or screenshot capture phase mismatch");
            return;
        }
        auto countChanged = [](const auto& x,const auto& y) {
            size_t changed=0;
            for(size_t i=0;i<x.size();++i) changed += x[i] != y[i];
            return changed;
        };
        const size_t fineDelta = countChanged(legacy,a);
        const size_t coarseDelta = countChanged(legacy,b);
        std::printf("[strata-raster] Legacy/Fine changed_channels=%zu\n",fineDelta);
        std::printf("[strata-raster] Legacy/Coarse changed_channels=%zu\n",coarseDelta);
        if (fineDelta || coarseDelta) {
            fail("real Metal renderer pixel mismatch; no raster parity");
            return;
        }
        const uint32_t shadowBaseline=shadowDraws[size_t(Mode::Legacy)];
        if ((!requireIcb&&(!shadowBaseline || !shadowDraws[size_t(Mode::Fine)] || !shadowDraws[size_t(Mode::Coarse)])) ||
            !opaqueDraws[size_t(Mode::Legacy)] ||
            !opaqueDraws[size_t(Mode::Fine)] ||
            !opaqueDraws[size_t(Mode::Coarse)]) {
            fail("no verified real main/shadow model submissions");
            return;
        }
        for (size_t i=1; i<4; ++i)
            if (modelSubmissions[i] != originalCount() ||
                (multiIcb&&opaqueInstances[i]!=opaqueInstances[0]+originalCount())) {
                fail("duplicate or missing ModelDraw submission");
                return;
            }
        std::puts("[strata-raster] PASS: real Renderer3D legacy vs fine/coarse source-page pixel parity");
        if(requireIcb)std::puts("[strata-raster] PASS: Metal ICB PBR selection and GPU-confirmed original fallback through Renderer3D");
        else std::puts("[strata-raster] PASS: sun shadow and main passes submitted through same renderer");
        std::printf("[strata-raster] PASS: exclusive %u original ModelDraw(s), no second GPU geometry pool\n",originalCount());
        verified=true;
    }

    // Whole Metal command-buffer duration, not a compute-only interval.
    // The Device router owns timing collection; this mailbox is isolated.
    void pollCost(gfx::Device& d){
        auto& router=d.gpuTimingRouter();
        router.poll(d);
        for(const auto& timing:router.take(costSubscriber)){
            bool found=false;
            for(size_t i=0;i<costSamples.size();++i)if(costSamples[i].frame==timing.tag){
                if(costReceived[i]||!timing.valid||!std::isfinite(timing.milliseconds)||timing.milliseconds<=0){
                    fail("invalid or duplicate completed Metal frame timing");return;
                }
                costSamples[i].gpuMs=timing.milliseconds;costReceived[i]=true;found=true;break;
            }
            if(!found){fail("unmatched Metal frame timing");return;}
        }
    }

    bool finishCost(gfx::Device& d){
        for(bool got:costReceived)if(!got)return false;
        for(size_t i=0;i<costSamples.size();i+=2){
            const auto& a=costSamples[i];const auto& b=costSamples[i+1];
            if(!costPolicy.record(a,b)){fail("Metal paired cost rejected");return true;}
            std::printf("[spatium-cost] pair=%zu legacy_cpu_ms=%.6f legacy_gpu_ms=%.6f icb_cpu_ms=%.6f icb_gpu_ms=%.6f\n",
                i/2,a.cpuMs,a.gpuMs,b.cpuMs,b.gpuMs);
        }
        // A slower route is a valid benchmark result, not a test failure.
        // This preference is for this exact fixture ONLY, never admission.
        std::printf("[spatium-cost] pairs=%u cpu_ratio=%.6f gpu_ratio=%.6f fixture_prefer=%d\n",
            costPolicy.pairs(),costPolicy.cpuRatio(),costPolicy.gpuRatio(),
            int(costPolicy.prefer(costSamples[0].key,d.frameSerial(),verified)));
        costVerified=costPolicy.pairs()==kCostPairs;
        return true;
    }

    void runFrame(gfx::Device& d) {
        ++frame;
        if (failed) { platform::requestQuit(); return; }
        if ((!verified&&frame>90)||frame>240) {
            fail("GPU raster or cost completion timeout");platform::requestQuit();return;
        }
        if(frame>43&&!verified){
            bool all=true;
            for(bool got:received)all=all&&got;
            if(requireIcb)all=all&&statusReceived[size_t(Mode::Fine)]==probeCount()&&statusReceived[size_t(Mode::Coarse)]==probeCount();
            if(all){
                verify();
                if(failed||!requireCost){platform::requestQuit();return;}
                costSubscriber=d.gpuTimingRouter().subscribe();
                if(!costSubscriber){fail("Metal timing subscriber refused");return;}
                costBegin=frame;
            }
            return;
        }
        const bool costPhase=verified&&requireCost;
        const int costIndex=costPhase?frame-costBegin-kCostWarmup-1:-1;
        if(costPhase){
            pollCost(d);
            if(failed){platform::requestQuit();return;}
            if(costIndex>=kCostFrames){
                if(finishCost(d))platform::requestQuit();
                return;
            }
        }
        const Mode mode=costPhase?((frame-costBegin)%2?Mode::Legacy:Mode::Fine):
                    frame<=8?Mode::Empty:frame<=19?Mode::Legacy:frame<=30?Mode::Fine:Mode::Coarse;
        strata::MetalFrameCostSample* cost=nullptr;
        if(costPhase&&costIndex>=0){
            cost=&costSamples[size_t(costIndex)];
            cost->key={1,source.geometryRevision,source.materialRevision,kWidth,kHeight,originalCount(),probeCount()};
            cost->key.device=&d;cost->key.scope=this;cost->key.source=&source;cost->key.renderer=&renderer;
            cost->key.capacity=8;cost->key.errorPixels=.01f;
            cost->route=mode==Mode::Legacy?strata::MetalFrameRoute::Legacy:strata::MetalFrameRoute::SpatialIcb;
            cost->frame=d.frameSerial();
            cost->physical=d.info().executionKind==gfx::GpuExecutionKind::Physical;
            if(!cost->physical||!d.gpuTimingRouter().request(d,costSubscriber,cost->frame)){
                fail("physical Metal whole-frame timing unavailable");return;
            }
        }
        const auto costStart=std::chrono::steady_clock::now();
        Camera cam;
        cam.target={0,0,0};
        cam.distance=5.f;
        cam.pitch=.2f;
        cam.yaw=0.f;
        if(mixedGeneric)renderer.setGpuAuthoredDrawEnabled(mode==Mode::Fine||mode==Mode::Coarse);
        renderer.beginScene(cam,kWidth,kHeight);
        renderer.drawMesh(floor, {}, {.6f,.6f,.6f,1.f});

        const Model* drawn = mode==Mode::Empty?nullptr:
                             requireIcb||mode==Mode::Legacy?&source:
                             mode==Mode::Fine?&fine:&coarse;
        if (drawn) {
            if (!requireIcb&&(mode == Mode::Fine || mode == Mode::Coarse))
                if (!checkSelectedRanges(cam,mode==Mode::Fine)) {
                    platform::requestQuit(); return;
                }
            std::vector<strata::GpuSceneInstance> instances;
            for(uint32_t i=0;i<originalCount();++i){
                ModelDraw draw{};
                draw.model=drawn;
                draw.world=mat4::identity();
                // Three distinct non-overlapping source instances. The
                // centre is intentionally not queued and must draw normally.
                if(batchedIcb){
                    // Originals 0,1 form a legal ordinary instance batch;
                    // 2 and 4 are reserved. 3 remains ordinary.
                    constexpr float x[]={-1.05f,0.f,1.05f,-.55f,.55f};
                    constexpr float y[]={.55f,.55f,.55f,-.50f,-.50f};
                    draw.world.m[0]=draw.world.m[5]=draw.world.m[10]=.5f;
                    draw.world.m[12]=x[i];draw.world.m[13]=y[i];
                }else if(multiIcb)draw.world.m[12]=i==0?-1.65f:i==1?1.65f:0.f;
                // The two unreserved leading originals use generic GPU
                // ICB; original 3 remains ordinary CPU. Reserved 2/4 may
                // never enter a generic group, even if otherwise eligible.
                if(mixedGeneric&&i!=3)draw.flags|=kDrawStatic;
                renderer.drawModel(draw);
                instances.push_back(strata::makeGpuSceneInstance(draw.world*source.bindWorld[0],0,12345+i));
            }
            if(cost){
                cost->key.clipDepthZeroToOne=renderer.clipDepthZeroToOne();
                cost->key.setProjection(renderer.viewProj().m);
                for(uint32_t i=0;i<probeCount();++i){
                    const auto& inst=instances[probeOrdinal(i)];
                    if(!cost->key.setProbe(i,inst.instanceToken,inst.objectToWorld)){
                        fail("invalid cost roster identity");return;
                    }
                }
                if(!cost->key.valid()){fail("invalid frame cost identity");return;}
            }
            modelSubmissions[size_t(mode)]=originalCount();
            if(requireIcb&&(mode==Mode::Fine||mode==Mode::Coarse)){
                strata::GpuPassConfig view;
                const auto capacity=mode==Mode::Fine?8u:1u;
                if(!renderer.strataSpatialDiagnosticPass(d,GpuIndexedPass::MainOpaque,.01f,capacity,view)||
                   !spatialBatch.prepare(d,residency,"raster",source,asset,instances,view,1,1,true)){
                    fail("PBR ICB spatial batch refused");return;
                }
                for(uint32_t i=0;i<probeCount();++i){
                    const auto ordinal=probeOrdinal(i);
                    const auto& instance=instances[ordinal];
                    auto& probe=icbProbes[i];
                    strata::GpuSelectionSubmission selected;
                    if(!spatialBatch.dispatchOrdinal(d,residency,"raster",source,asset,ordinal,instance,view,selected)){
                        fail("PBR ICB spatial selection refused");return;
                    }
                    const auto* selector=spatialBatch.verifiedMetalSelector(d,selected,instance,view);
                    // Test-only gates: no deployed-build certificate.
                    if(!selector||renderer.queueStrataMetalIcbProbe(probe,*selector,residency,"raster",
                        source,asset,instance,view,selected,true,true,false)||
                       !renderer.queueStrataMetalIcbProbe(probe,*selector,residency,"raster",
                        source,asset,instance,view,selected,true,true,true)||
                       renderer.queueStrataMetalIcbProbe(probe,*selector,residency,"raster",
                        source,asset,instance,view,selected,true,true,true)){
                        fail("PBR ICB request gate or duplicate admission");return;
                    }
                }
            }
        }
        gfx::PassDesc pass{};
        renderer.render(pass);
        if(requireIcb&&(mode==Mode::Fine||mode==Mode::Coarse)){
            const auto& icb=renderer.modelStats();
            if(icb.strataMetalIcbPrepared!=probeCount()||icb.strataMetalIcbSubmitted!=probeCount()||icb.strataMetalIcbFallbacks){
                fail("PBR ICB did not exclusively submit");return;
            }
        }
        const bool genericFrame=mixedGeneric&&(mode==Mode::Fine||mode==Mode::Coarse);
        if(genericFrame){
            const auto generic=renderer.gpuModelDrawStats();
            if(generic.eligible!=2||generic.gpuEncodedCommands!=2||generic.gpuEncodedSubmissions!=1||
               generic.gpuIcbExecuteFailed||generic.gpuIcbRejected){
                fail("mixed generic/SPATIUM ICB did not exclusively submit two generic originals");return;
            }
        }else if(batchedIcb&&drawn&&!renderer.modelStats().instancedDraws){
            fail("mixed ICB fixture lost ordinary CPU instancing");return;
        }
        auto stats = renderer.profile();
        shadowDraws[size_t(mode)] = stats.draws[0];
        opaqueDraws[size_t(mode)] = stats.draws[1];
        opaqueInstances[size_t(mode)] = stats.instances[1];
        // Capture in the MIDDLE of each steady mode, not on its final
        // frame. Even if the backend delays its capture by 1-2 frames,
        // the captured drawable still belongs to the requested mode.
        if (!costPhase&&frame == 4) capture(d,Mode::Empty);
        if (!costPhase&&frame == 15) capture(d,Mode::Legacy);
        if (!costPhase&&frame == 26) capture(d,Mode::Fine);
        if (!costPhase&&frame == 37) capture(d,Mode::Coarse);
        if (!renderer.modelError().empty()) fail(renderer.modelError());
        d.endPass();
        if(cost){
            cost->cpuMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-costStart).count();
            const auto& icb=renderer.modelStats();
            cost->submitted=uint32_t(icb.strataMetalIcbSubmitted);
            cost->hostFallbacks=uint32_t(icb.strataMetalIcbFallbacks);
            cost->complete=!failed&&d.gpuHealthy()&&d.frameSerial()==cost->frame&&
                stats.instances[1]==opaqueInstances[0]+originalCount()&&
                modelSubmissions[size_t(mode)]==originalCount()&&
                icb.strataMetalIcbPrepared==(mode==Mode::Fine?probeCount():0u);
        }
        // Metal blits are forbidden inside the graphics pass. Sample the
        // same frames used for the image A/B, and wait for both callbacks.
        if(requireIcb&&(frame==26||frame==37)){
            using Status=strata::StrataMetalIcbProbe::ExecutionStatus;
            const auto idx=size_t(mode);
            const auto expected=mode==Mode::Fine?Status::Selected:Status::OriginalFallback;
            for(uint32_t i=0;i<probeCount();++i){
                auto& probe=icbProbes[i];
                if(!probe.requestExecutionStatus(d,[this,idx,expected,i](Status actual){
                    if(actual!=expected){fail("PBR ICB GPU status disagrees with expected selection/overflow");return;}
                    ++statusReceived[idx];
                    std::printf("[strata-raster] GPU ICB item=%u status=%s\n",i,
                        actual==Status::Selected?"selected":"original-fallback");
                })||probe.requestExecutionStatus(d,[](Status){})){
                    fail("PBR ICB status readback admission/duplicate guard");return;
                }
            }
        }
    }

    void shutdown() {
        if (!device) return;
        if(costSubscriber){device->gpuTimingRouter().unsubscribe(costSubscriber);costSubscriber=0;}
        device->destroyBuffer(floor.vb);
        device->destroyBuffer(floor.ib);
        renderer.shutdown();
        for(auto& probe:icbProbes)if(!probe.shutdown(*device)){
            fail("PBR ICB fence incomplete");return;
        }
        if(!spatialBatch.shutdown(*device)){
            fail("PBR ICB batch fence incomplete");return;
        }
        device->setScreenReadable(false);
        residency.shutdown(*device); // releases sidecar BEFORE source page
        releaseModelGeometryPool(*device,source);
        // Never release borrowed fine/coarse model GPU handles.
        std::printf("[strata-raster] status=%s frames=%d\n",
                    failed ? "FAILED" : "PASSED",frame);
    }
};
}

int aiverseMain(int,char**) {
    // Existing CPU MDI admission switch only: GPU-authored draws remain OFF.
    if (setenv("AIVERSE_METAL_CPU_MDI","1",1) != 0) return 2;
    Fixture fixture;
    if(const char* flag=std::getenv("AIVERSE_SPATIUM_METAL_PBR_PROBE"))
        fixture.requireIcb=std::string(flag)=="1";
    if(const char* flag=std::getenv("AIVERSE_SPATIUM_METAL_PBR_MULTI"))
        fixture.multiIcb=fixture.requireIcb&&std::string(flag)=="1";
    if(const char* flag=std::getenv("AIVERSE_SPATIUM_METAL_PBR_BATCHED")){
        fixture.batchedIcb=fixture.requireIcb&&std::string(flag)=="1";
        fixture.multiIcb=fixture.multiIcb||fixture.batchedIcb;
    }
    if(const char* flag=std::getenv("AIVERSE_SPATIUM_METAL_MIXED_GENERIC"))
        fixture.mixedGeneric=fixture.requireIcb&&fixture.batchedIcb&&std::string(flag)=="1";
    if(const char* flag=std::getenv("AIVERSE_SPATIUM_METAL_PBR_COST"))
        fixture.requireCost=fixture.requireIcb&&fixture.batchedIcb&&!fixture.mixedGeneric&&std::string(flag)=="1";
    platform::AppConfig cfg;
    cfg.title="Strata real Metal Renderer3D raster A/B";
    cfg.width=kWidth; cfg.height=kHeight; cfg.highDpi=false;
    platform::AppCallbacks cb;
    cb.init=[&](gfx::Device& d) {
        if (!fixture.initialize(d)) platform::requestQuit();
    };
    cb.frame=[&](gfx::Device& d,double) { fixture.runFrame(d); };
    cb.shutdown=[&] { fixture.shutdown(); };
    platform::run(cfg,cb);
    if (fixture.failed || !fixture.verified || (fixture.requireCost&&!fixture.costVerified)) return 1;
    for (bool got : fixture.received) if (!got) return 1;
    return 0;
}
