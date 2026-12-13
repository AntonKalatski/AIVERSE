#pragma once
#include "engine/data/Json.h"
#include "engine/render/LumaWeavePostProcess.h"
#include "engine/render/VirtualShadowHostSettings.h"
#include "engine/render/SunShadowProjection.h"
#include "engine/render/LumaWeaveHybridHost.h"
#include "engine/render/LumaWeaveDdgiHost.h"
#include "engine/render/LumaWeaveHybridAoGeometryCooker.h"
#include "engine/render/LumaWeaveHybridAoRendererCapture.h"
namespace aiverse::render {
// Explicit native owner. Unsupported auto mode retains the existing LightSystem.
// Settings (map/recipe "luma" block):
//   backend   "auto" | "gpu"
//   quality   "balanced" | "high" | "ultra" | "exact"   (exact: full resolution,
//             every candidate light, per-light shadow rays, no sampling noise)
//   compose   "exclusive" (default: Luma owns every point light) |
//             "staticGrid": the LightSystem's baked static grid keeps the
//             scene lights; Luma shades ONLY the dynamic sources on top
//   region    {"min":[x,y,z],"max":[x,y,z]} or an array of such boxes (one per lit room): optional
//             shadow-geometry region; only triangles overlapping one of them cast Luma shadows (8192 cap),
//             and only models overlapping one of them receive Luma light (no light leaks past them)
//   cellSize  cluster cell (metres, default 1); the grid is fitted to the
//             sources every publication and encloses all of them
//   exactShadowResolution  "full" (default) | "half": Exact tier shadow rays per pixel or per 2x2
//             block (depth-guided visibility ratio, own rays where no neighbour agrees; ~1/4 the rays)
struct LumaHost {
    std::unique_ptr<render::LumaWeavePostProcess> pipeline;
    hybrid::HybridHost mobileHybrid;
    bool mobileHybridEnabled=false;
    std::unique_ptr<hybrid::DdgiHost> mobileDdgi;
    render::LumaWeaveRegistry sources;
    render::LumaWeaveClusters clusters;
    render::GiGpuBvh geometry;
    render::LumaWeaveQuality quality=render::LumaWeaveQuality::High;
    bool enabled=false,published=false;
    bool softwareAoOnlyEnabled=false; // does NOT transfer legacy direct-light ownership
    // Static sources from initialize() (keys < 2^32) plus per-frame dynamic
    // ones (particles, effects; keys >= 2^32, see fx/FxLumaBridge.h).
    std::vector<render::LumaLight> staticLights,dynamicLights;
    bool dynamicDirty=false;
    std::string fallback,softwareAoSetupError;
    uint64_t composedFrames=0,geometryRevision=1;
    bool composeWithStaticGrid=false,hasRegion=false;
    struct Box { render::float3 min{},max{}; };
    std::vector<Box> regions;
    float cellSize=1.0f;
    LocalShadowHostPolicy localShadows{};
    std::string localShadowReason="rayTraced";
    uint32_t exactShadowDownsample=1;   // config exactShadowResolution: full | half
    render::LumaClusterBuildStats clusterStats{};
    static bool parseVec(const Json& j,render::float3& out) {
        if(!j.isArray()||j.size()!=3)return false;
        out={float(j[0].toDouble()),float(j[1].toDouble()),float(j[2].toDouble())};
        return std::isfinite(out.x)&&std::isfinite(out.y)&&std::isfinite(out.z);
    }
    bool inRegion(const render::StaticShadowGeometry::Triangle& t) const {
        if(!hasRegion)return true;
        const auto lo=render::float3{std::min({t.a.x,t.b.x,t.c.x}),std::min({t.a.y,t.b.y,t.c.y}),std::min({t.a.z,t.b.z,t.c.z})};
        const auto hi=render::float3{std::max({t.a.x,t.b.x,t.c.x}),std::max({t.a.y,t.b.y,t.c.y}),std::max({t.a.z,t.b.z,t.c.z})};
        for(const auto& r:regions)
            if(lo.x<=r.max.x&&hi.x>=r.min.x&&lo.y<=r.max.y&&hi.y>=r.min.y&&lo.z<=r.max.z&&hi.z>=r.min.z)return true;
        return false;
    }
    void rebuildClusters() {
        clusterStats=clusters.rebuild(sources,render::lumaFitClusterConfig(sources,cellSize));
    }
    void initialize(gfx::Device& d,const Json& settings,render::PostProcess& downstream,
                    render::LightSystem& legacy,const render::StaticShadowGeometry& mesh,
                    const std::vector<render::PointLight>& lights,bool hdr) {
        using namespace render;
        localShadows=localShadowHostPolicy(settings["localShadows"]);
        const auto backend=settings.getStr("backend","auto");
        if(backend!="auto"&&backend!="gpu")throw std::runtime_error("luma backend must be auto or gpu");
        const auto tier=settings.getStr("quality","high");
        if(tier=="balanced")quality=LumaWeaveQuality::Balanced;
        else if(tier=="high")quality=LumaWeaveQuality::High;
        else if(tier=="ultra")quality=LumaWeaveQuality::Ultra;
        else if(tier=="exact")quality=LumaWeaveQuality::Exact;
        else throw std::runtime_error("luma quality must be balanced, high, ultra or exact");
        const auto compose=settings.getStr("compose","exclusive");
        if(compose!="exclusive"&&compose!="staticGrid")throw std::runtime_error("luma compose must be exclusive or staticGrid");
        composeWithStaticGrid=compose=="staticGrid";
        hasRegion=settings.has("region");regions.clear();
        if(hasRegion) {
            auto box=[&](const Json& j){
                Box b;
                if(!parseVec(j["min"],b.min)||!parseVec(j["max"],b.max)||b.min.x>b.max.x||b.min.y>b.max.y||b.min.z>b.max.z)
                    throw std::runtime_error("luma region needs min/max xyz with min <= max");
                regions.push_back(b);};
            if(settings["region"].isArray()){for(const auto& j:settings["region"].items())box(j);}
            else box(settings["region"]);
            if(regions.empty())throw std::runtime_error("luma region array is empty");
        }
        const auto shadowRes=settings.getStr("exactShadowResolution","full");
        if(shadowRes!="full"&&shadowRes!="half")throw std::runtime_error("luma exactShadowResolution must be full or half");
        exactShadowDownsample=shadowRes=="half"?2u:1u;
        cellSize=float(settings["cellSize"].toDouble(1.0));
        if(!std::isfinite(cellSize)||cellSize<.25f||cellSize>64)throw std::runtime_error("luma cellSize must be 0.25..64 m");
        // staticGrid: the grid owns the scene's point lights; Luma only the dynamic ones.
        const std::vector<render::PointLight> none;
        const auto& owned=composeWithStaticGrid?none:lights;
        std::vector<render::StaticShadowGeometry::Triangle> casters;
        for(const auto& t:mesh.triangles)if(inRegion(t))casters.push_back(t);
        if(!hdr)fallback="Luma requires HDR; legacy direct fallback";
        else if(d.info().backend!=gfx::Backend::Metal && d.info().backend!=gfx::Backend::Vulkan)
            fallback="Luma GPU backend unavailable; legacy direct fallback";
        else if(casters.size()>GiGpuBvh::kMaxTriangles || owned.size()>LumaWeaveRegistry::kMaxSources)
            fallback="Luma GPU capacity exceeded; legacy direct fallback";
        if(!fallback.empty()) {
            if(backend=="gpu")throw std::runtime_error(fallback);
            return;
        }
        std::vector<LumaLight> next;
        auto linear=[](float v){return v<=.04045f?v/12.92f:std::pow((v+.055f)/1.055f,2.4f);};
        for(const auto& point:owned) {
            LumaLight light;light.key=next.size()+1;light.position=point.pos;
            light.color={linear(point.color.x),linear(point.color.y),linear(point.color.z)};
            light.radius=point.radius;light.intensity=point.intensity;
            light.direction=point.dir;light.cosInner=point.cosInner;light.cosOuter=point.cosOuter;
            light.kind=point.cosOuter> -1?LumaLightKind::Spot:LumaLightKind::Point;
            if(point.halfLength>0) {
                light.kind=LumaLightKind::Tube;light.halfLength=point.halfLength;
                light.direction=normalize(point.dir);
                light.sourceRadius=std::min(point.sourceRadius,point.radius*.5f);
            } else if(point.sourceRadius>0) {
                light.kind=LumaLightKind::Sphere;
                light.sourceRadius=std::min(point.sourceRadius,point.radius*.5f);
            }
            light.shadowMode=point.shadowMode==ShadowVisibilityMode::Auto?localShadows.mode:point.shadowMode;
            // Host owns a fixed immutable authored list until reinitialize.
            // Dynamic sources must supply their own lifetime; never infer it
            // from a particle index. World epoch distinguishes scene reloads.
            light.virtualShadowLifetime=point.virtualShadowLifetime;
            if(localShadows.certified&&shadowModeWantsMap(light.shadowMode)&&
               !light.virtualShadowLifetime)light.virtualShadowLifetime=1;
            next.push_back(light);
        }
        staticLights=next;
        sources.publish(std::move(next));rebuildClusters();
        GiChunkedGeometryBuilder builder;builder.replace(1,std::move(casters),mesh.albedos);
        geometry=GiGpuBvh::build(builder.publish());
        pipeline=std::make_unique<LumaWeavePostProcess>(downstream,legacy);
        if(!pipeline->initialize(d))throw std::runtime_error("Luma initialization failed: "+d.lastError());
        pipeline->setEnabled(true);pipeline->setQuality(quality);pipeline->setExactShadowDownsample(exactShadowDownsample);
        pipeline->setStaticGridComposition(composeWithStaticGrid);
        pipeline->setLocalShadowDiagnostics(localShadows.diagnostics);enabled=true;
        {   // the declared rooms bound the receivers too (shadow casters stop at them)
            std::vector<std::pair<render::float3,render::float3>> boxes;
            for(const auto& r:regions)boxes.push_back({r.min,r.max});
            // Unshadowed fixtures may illuminate surfaces outside the shadow-caster BVH.
            // With no explicit regions the producer already uses the fitted light bounds.
            if(hasRegion && settings.has("additionalReceiverRegions")) {
                const auto& extra=settings["additionalReceiverRegions"];
                if(!extra.isArray())throw std::runtime_error("additionalReceiverRegions must be an array");
                for(const auto& item:extra.items()){
                    Box b;
                    if(!parseVec(item["min"],b.min)||!parseVec(item["max"],b.max)||
                       b.min.x>b.max.x||b.min.y>b.max.y||b.min.z>b.max.z)
                        throw std::runtime_error("invalid additional Luma receiver bounds");
                    boxes.push_back({b.min,b.max});
                }
            }
            pipeline->setReceiverRegions(std::move(boxes));
        }
    }
    void replaceGeometry(gfx::Device& d,const render::GiChunkedGeometrySnapshot& next,uint64_t revision) {
        if(!enabled || revision<=geometryRevision)return;
        if(hasRegion) {   // only the region's casters: rebuild a filtered snapshot
            std::vector<render::StaticShadowGeometry::Triangle> triangles;std::vector<render::float3> albedos;
            next.forEachTriangle([&](const render::StaticShadowGeometry::Triangle& t,render::float3 albedo){
                if(!inRegion(t))return;
                auto copy=t;copy.surface=uint32_t(albedos.size());albedos.push_back(albedo);triangles.push_back(copy);});
            render::GiChunkedGeometryBuilder builder;builder.replace(1,std::move(triangles),std::move(albedos));
            return replaceFiltered(d,builder.publish(),revision);
        }
        replaceFiltered(d,next,revision);
    }
    void replaceFiltered(gfx::Device& d,const render::GiChunkedGeometrySnapshot& next,uint64_t revision) {
        auto bvh=render::GiGpuBvh::build(next); // capacity rejects; never truncate actors
        if(!d.waitForSubmittedGpuWork())throw std::runtime_error("animated Luma GPU fence failed");
        pipeline->pollGpu();
        if(published && !pipeline->publishGeometry(bvh,revision))throw std::runtime_error("animated Luma geometry publication failed");
        geometry=std::move(bvh);geometryRevision=revision;
    }
    // Replaces the dynamic sources; published at the next update(). Keys must
    // not collide with the static ones. Returns false when Luma is not shading
    // (the caller then keeps feeding the legacy LightSystem instead).
    bool setDynamicLights(std::vector<render::LumaLight> next) {
        if(!enabled)return false;
        if(staticLights.size()+next.size()>render::LumaWeaveRegistry::kMaxSources)
            next.resize(render::LumaWeaveRegistry::kMaxSources-staticLights.size());
        for(const auto& l:next)
            if(l.key<(uint64_t(1)<<32))throw std::invalid_argument("dynamic Luma keys must be >= 2^32");
        dynamicLights=std::move(next);dynamicDirty=true;
        return true;
    }
    // settle=false: nothing to publish yet and the host calls update() again
    // later this frame (after setDynamicLights), so the wait for the previous
    // frame's Luma compute moves as late as possible and the CPU work in
    // between overlaps the GPU.
    void update(gfx::Device& d,bool settle=true) {
        if(!enabled)return;
        pipeline->pollGpu();
        if(!settle && !dynamicDirty && published)return;
        // Wait only for ACTUALLY committed work, never a marker behind the
        // current uncommitted frame. This correctness-first host deliberately
        // serializes outstanding Luma compute rather than dropping moving views.
        if(pipeline->screen().busy()) {
            if(!d.waitForSubmittedGpuWork())throw std::runtime_error("Luma prior GPU submission failed");
            pipeline->pollGpu();
            if(pipeline->screen().busy())throw std::runtime_error("Luma pending work did not complete");
        }
        if(dynamicDirty) {
            std::vector<render::LumaLight> all=staticLights;
            all.insert(all.end(),dynamicLights.begin(),dynamicLights.end());
            sources.publish(std::move(all));rebuildClusters();
            dynamicDirty=false;
            if(published && !pipeline->publishSources(sources,clusters))
                throw std::runtime_error("Luma dynamic source publication failed");
        }
        if(!published) {
            if(!pipeline->publishSources(sources,clusters)||!pipeline->publishGeometry(geometry,geometryRevision))
                throw std::runtime_error("Luma source publication failed");
            published=true;
        }
    }
    // Host calls after beginScene and before any geometry, only with a
    // verified complete matching raster/BVH domain (author setting alone
    // never certifies it). This runtime does not infer caster completeness.
    bool localShadowRequested()const{
        return localShadows.wantsMaps()||std::any_of(sources.lights().begin(),sources.lights().end(),[](const auto& light){
            return light.castsShadows&&(light.kind==LumaLightKind::Point||light.kind==LumaLightKind::Spot)&&
                (light.shadowMode==ShadowVisibilityMode::Hybrid||light.shadowMode==ShadowVisibilityMode::VirtualShadowMaps||
                 (light.shadowMode==ShadowVisibilityMode::Auto&&light.virtualShadowLifetime));
        });
    }
    bool requestLocalShadows(Renderer3D& renderer,const SunVsmWorldBounds& envelope,
            uint64_t worldEpoch,bool matchingCasterDomain,int sharedPageJobs=-1){
        localShadowReason="rayTraced";
        if(!localShadowRequested())return false;
        localShadowReason="uncertified";
        if(!localShadows.certified||!matchingCasterDomain||hasRegion||!envelope.valid())return false;
        localShadowReason="unpublished";
        if(!enabled||!published||dynamicDirty||!pipeline||!worldEpoch||
           pipeline->screen().sourceRevision()!=sources.revision()||
           pipeline->screen().geometryRevision()!=geometryRevision)return false;
        localShadowReason="direct_owner_conflict";
        if(renderer.lights.count()!=0||
           (renderer.lights.staticPointLightsActive()&&!composeWithStaticGrid))return false;
        // A shared cap is explicitly supplied by a host which requested
        // the sun first. Never exceed the authored local budget.
        const int jobs=sharedPageJobs<0?localShadows.pageJobs:
            std::min(sharedPageJobs,localShadows.pageJobs);
        localShadowReason="renderer_refused";
        if(!renderer.setSunVsmSourceBounds(envelope.lo,envelope.hi)||
           !renderer.requestLocalVsmLumaCasterPages(sources,worldEpoch,0,
               size_t(localShadows.faceBudget),jobs,geometryRevision))return false;
        localShadowReason="requested";return true;
    }
    std::string localShadowStatus()const{
        if(localShadowReason!="requested"||!pipeline)return localShadowReason;
        return pipeline->stats().submission.virtualShadows?"hybrid_encoded":"ray_fallback_or_pending";
    }
    // Explicit standalone AO owner, useful on GLES where the screen direct
    // producer is unavailable. The caller must install pipeline as the view
    // PostProcess wrapper; keep routing lights through the existing legacy
    // LightSystem (enabled remains false). No automatic host activation.
    bool enableMobileSoftwareAoOnly(gfx::Device& d,PostProcess& downstream,LightSystem& legacy) {
        softwareAoSetupError.clear();
        if(pipeline||enabled||softwareAoOnlyEnabled){
            softwareAoSetupError="existing lighting owner is not AO-ready";return false;
        }
        auto next=std::make_unique<LumaWeavePostProcess>(downstream,legacy);
        if(!next->initializeSoftwareAoOnly(d,&softwareAoSetupError))return false;
        pipeline=std::move(next);softwareAoOnlyEnabled=true;return true;
    }
    bool mobileAoAvailable()const{return (enabled||softwareAoOnlyEnabled)&&pipeline&&pipeline->aoReady();}
    // Opt-in native host bridge. Existing direct lighting remains unchanged.
    bool enableMobileHybrid(gfx::Device& d,uint64_t budget) {
        if(!pipeline||!enabled)return false;
        mobileHybridEnabled=mobileHybrid.initialize(d,budget);
        return mobileHybridEnabled;
    }
    bool beginMobileHybridFrame(float completedGpuMs,float targetMs,bool thermalPressure) {
        return mobileHybridEnabled&&mobileHybrid.beginFrame(completedGpuMs,targetMs,thermalPressure);
    }
    bool configureMobileHybridView(const hybrid::ViewResourceKey& key,
        hybrid::FusedUniforms uniforms,uint32_t steps,uint32_t modes,uint32_t textureLimit,
        uint64_t completedFence,hybrid::CompositeInputs inputs,gfx::TextureHandle output) {
        return mobileHybridEnabled&&pipeline&&mobileHybrid.configureView(*pipeline,key,
            uniforms,steps,modes,textureLimit,completedFence,inputs,output);
    }
    bool configureMobileNativeAoPbr(const hybrid::HybridAoViewRequest& request,
                                    const hybrid::HybridAoPbrSettings& settings) {
        return mobileAoAvailable()&&pipeline->configureHybridNativeAoPbr(request,settings);
    }
    // Same PBR AO pipeline on non-RT Metal/Vulkan/GLES. Caller owns the existing
    // certified BVH snapshot through the complete GPU fence.
    bool configureMobileSoftwareAoPbr(const hybrid::HybridAoViewRequest& request,hybrid::HybridAoPbrSettings settings,
                                      const hybrid::HybridAoSoftwareScene& scene) {
        settings.software=scene;settings.softwareOnly=true;
        return mobileAoAvailable()&&pipeline->configureHybridNativeAoPbr(request,settings);
    }
    // Existing SDF producer owns the upload; its managed AO borrow is
    // protected against refit/replacement until the current GPU submission.
    bool configureMobileSharedAoPbr(const hybrid::HybridAoViewRequest& request,
                                    const hybrid::HybridAoPbrSettings& settings,
                                    hybrid::SdfBvhUpload& upload,
                                    const hybrid::HybridAoSoftwareCertificate& certificate) {
        return mobileAoAvailable()&&pipeline->configureHybridSharedAoPbr(request,settings,upload,certificate);
    }
    // Request renderer-time publication. Install the per-scene provider on
    // Renderer3D after beginScene; call this after pipeline->beginView(token).
    // No geometry buffer allocation unless a complete snapshot is returned.
    bool configureMobileRendererAoPbr(const hybrid::HybridAoViewRequest& request,
                                      const hybrid::HybridAoPbrSettings& settings,
                                      uint64_t geometryBudget) {
        return mobileAoAvailable()&&pipeline->configureHybridRendererAoPbr(request,settings,geometryBudget);
    }
    // Convenience for a snapshot cooked off-thread or from a bounded world
    // geometry source. The immutable CPU packet is retained by the callback.
    // Install after beginScene and beginView; no GPU work until render().
    bool configureMobileRendererAoPbr(Renderer3D& renderer,
                                      const hybrid::HybridAoViewRequest& request,
                                      const hybrid::HybridAoPbrSettings& settings,
                                      const hybrid::HybridAoGeometrySnapshot& snapshot,
                                      uint64_t geometryBudget) {
        if(!snapshot.packet||!snapshot.sourceId||!snapshot.certificate.sceneToken||
           !configureMobileRendererAoPbr(request,settings,geometryBudget))return false;
        try{
            renderer.setOpaqueAoGeometryProvider([snapshot](uint64_t token,hybrid::HybridAoGeometrySnapshot& out){
                if(token!=snapshot.certificate.sceneToken)return false;
                out=snapshot;return true;
            });
        }catch(...){pipeline->cancelHybridNativeAo();return false;}
        return true;
    }
    // GPU producer runs in the pre-RT render hook: it may encode deformation
    // and streaming preparation before supplying storage-bindable streams.
    bool configureMobileRendererGpuAoPbr(const hybrid::HybridAoViewRequest& request,
                                         const hybrid::HybridAoPbrSettings& settings,
                                         uint64_t geometryBudget,uint64_t buildWorkBudget) {
        return mobileAoAvailable()&&pipeline->configureHybridRendererGpuAoPbr(
            request,settings,geometryBudget,buildWorkBudget);
    }
    bool configureMobileRendererGpuAoPbr(Renderer3D& renderer,
                                         const hybrid::HybridAoViewRequest& request,
                                         const hybrid::HybridAoPbrSettings& settings,
                                         const hybrid::HybridAoGpuGeometrySnapshot& snapshot,
                                         uint64_t geometryBudget,uint64_t buildWorkBudget) {
        auto selected=settings;
        if(snapshot.certificate.transmissionCertified||softwareAoOnlyEnabled)selected.softwareOnly=true;
        if((snapshot.sources.empty()&&snapshot.chunks.empty())||!snapshot.sourceId||!snapshot.certificate.sceneToken||
           !configureMobileRendererGpuAoPbr(request,selected,geometryBudget,buildWorkBudget))return false;
        try{
            renderer.setOpaqueAoGpuGeometryProvider([snapshot](uint64_t token,hybrid::HybridAoGpuGeometrySnapshot& out){
                if(token!=snapshot.certificate.sceneToken)return false;
                out=snapshot;return true;
            });
        }catch(...){pipeline->cancelHybridNativeAo();return false;}
        return true;
    }
    // Call after renderer.beginScene and pipeline.beginView, BEFORE draws.
    // Automatically collects full-source models, meshes, registered objects
    // and covered custom source providers. No manual BLAS/instance list.
    bool configureMobileAutomaticAoPbr(Renderer3D& renderer,
                                        const hybrid::HybridAoViewRequest& request,
                                        const hybrid::HybridAoPbrSettings& settings,
                                        const hybrid::HybridAoAutomaticCaptureSettings& capture,
                                        uint64_t geometryBudget,uint64_t buildWorkBudget) {
        if(!mobileAoAvailable()||capture.certificate.sceneToken!=pipeline->currentViewToken()||
           capture.receiverRegion!=settings.receiverRegion||
           capture.trackReactiveHistory!=settings.automaticReactiveTemporal||
           capture.trackDeformedHistory!=settings.automaticDeformedTemporal||
           (capture.receiverRegion.enabled&&capture.receiverRegion.halo<hybrid::hybridAoRegionMinHalo(
             request.radius,request.bias,request.epsilon,capture.certificate.distanceError,capture.certificate.boundsPadding))||
           !request.validForSoftware(capture.certificate.maxVisits,true,bool(capture.alphaAtlas)||capture.resourceAlpha.enabled,
                                     capture.certificate.transmissionCertified)||
           !renderer.beginAutomaticOpaqueAoGeometry(capture))return false;
        auto selected=settings;
        if(capture.certificate.transmissionCertified||softwareAoOnlyEnabled)selected.softwareOnly=true;
        if(!configureMobileRendererGpuAoPbr(request,selected,geometryBudget,buildWorkBudget)){
            renderer.cancelAutomaticOpaqueAoGeometry();return false;
        }
        return true;
    }
    bool endMobileHybridFrame(uint64_t submittedFence) {
        return mobileHybridEnabled&&mobileHybrid.endFrame(submittedFence);
    }
    bool enableMobileDdgi(gfx::Device& d,uint64_t cpuBytes,uint64_t gpuBytes,uint64_t minRays,uint64_t maxRays) {
        if(!enabled||!pipeline||mobileDdgi||!maxRays||minRays>maxRays)return false;
        auto host=std::make_unique<hybrid::DdgiHost>(minRays,maxRays);
        if(!host->initialize(d,cpuBytes,gpuBytes))return false;
        mobileDdgi=std::move(host);return true;
    }
    hybrid::DdgiHost* ddgiHost(){return mobileDdgi.get();}
    // Interactive hosts (pipelines compiled asynchronously on first use): a frame whose Luma receiver pipeline is
    // still compiling is drawn without Luma and counted, instead of ending the program.
    bool tolerateMissedCompose=false;size_t missedComposeFrames=0;
    void presented() {
        if(!enabled)return;
        if(!pipeline->stats().composited){
            if(!tolerateMissedCompose)throw std::runtime_error("Luma did not compose the requested view");
            ++missedComposeFrames;return;
        }
        ++composedFrames;
    }
    bool shutdown(gfx::Device& d) {
        if(!pipeline)return true;
        if(!d.waitForSubmittedGpuWork() || !d.waitForResourceIdle())return false;
        if(mobileHybridEnabled&&!mobileHybrid.shutdown(lumaWeaveCompletedFence(d)))return false;
        mobileHybridEnabled=false;
        if(mobileDdgi){mobileDdgi->shutdownAfterGpuIdle();mobileDdgi.reset();}
        pipeline->pollGpu();
        if(!pipeline->drainRetiredAfterGpuIdle() || !pipeline->shutdown())return false;
        pipeline.reset();enabled=softwareAoOnlyEnabled=published=false;return true;
    }
};
}
