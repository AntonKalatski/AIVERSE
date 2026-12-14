#pragma once
#include "engine/data/Json.h"
#include "engine/render/GiMainCpuBridge.h"
#include "engine/render/GiMainGpuBridge.h"
#include "engine/render/Renderer3D.h"
#include <cstdio>
#include <functional>
#include <algorithm>
#include <chrono>
#include <map>
namespace aiverse::render {
// Native host example: immutable opaque geometry captured BEFORE GPU upload,
// explicit indirect-only sources, bounded work before render, per-view binding.
struct DynamicGiHost {
    render::GiMainCpuBridge cpu;
    render::GiMainGpuBridge gpu;
    bool enabled=false,useGpu=false,published=false,converged=false;
    // After the first convergence, an environment change (time of day) keeps presenting while the
    // probes retrace instead of holding frames back: CPU shows the progressively refilled atlas, GPU
    // draws without the overlay until its atlas can be sampled again.
    bool relighting=false;
    std::string fallback;
    std::shared_ptr<const render::GiChunkedGeometrySnapshot> scene;
    std::vector<render::GiMovingLight> lights;
    render::GiEnvironmentLight environment;
    std::chrono::steady_clock::time_point started;
    double convergenceMs=0;
    // Recipe "indirectIntensity" (0..16, default 1): scales every GI source (sun, sky, lights) as published,
    // so bounce light can be balanced against direct light without touching the direct sun (#486).
    float indirectScale=1;
    // Recipe "showWhileConverging": present the CPU atlas while probes are still being traced instead of
    // holding GI back until every probe has converged (WebGL2 / software rates take minutes, #485).
    bool showWhileConverging=false;
    size_t totalProbes=0, pendingProbes=0, probesPerFrameCap=0; int reportedDecile=-1;   // CPU progress (log + report)
    render::GiEnvironmentLight scaledEnvironment() const {
        auto e=environment;e.sunIntensity*=indirectScale;e.skyIntensity*=indirectScale;return e;
    }
    std::vector<render::GiMovingLight> scaledLights() const {
        auto l=lights;for(auto& x:l)x.intensity*=indirectScale;return l;
    }
    // 0..1 share of CPU probes traced since the last (re)publication; 1 on the GPU once presentable.
    double progress() const { return totalProbes?1.0-double(pendingProbes)/double(totalProbes):converged?1.0:0.0; }
    uint64_t geometryRevision=1;
    static render::float3 vector(const Json& j) {
        if(!j.isArray() || j.size()!=3)throw std::runtime_error("dynamicGI requires xyz vectors");
        render::float3 v{float(j[0].toDouble()),float(j[1].toDouble()),float(j[2].toDouble())};
        if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.z))throw std::runtime_error("dynamicGI nonfinite vector");
        return v;
    }
    void initialize(gfx::Device& d,const Json& settings,render::StaticShadowGeometry geometry,
                    const std::vector<render::PointLight>& sources) {
        using namespace render;
        GiMainCpuConfig cfg;cfg.origin=vector(settings["origin"]);
        const auto dims=vector(settings["dimensions"]);
        for(float n:{dims.x,dims.y,dims.z})if(n<1||n>256||n!=std::floor(n))throw std::runtime_error("dynamicGI dimensions must be integers 1..256");
        cfg.nx=int(dims.x);cfg.ny=int(dims.y);cfg.nz=int(dims.z);
        cfg.spacing=float(settings["spacing"].toDouble(1));
        const double samples=settings["samples"].toDouble(32);
        if(!std::isfinite(samples)||samples<8||samples>128||samples!=std::floor(samples))throw std::runtime_error("dynamicGI samples must be integer 8..128");
        cfg.samples=int(samples);cfg.traceDistance=float(settings["distance"].toDouble(12));
        cfg.cpuBudgetMs=settings["cpuBudgetMs"].toDouble(2);
        // CPU probes traced per frame at most (the time budget still caps it). Default: 4, raised with the
        // grid so a large lattice converges in roughly 240 frames when the time budget allows.
        const size_t probes=size_t(cfg.nx)*size_t(cfg.ny)*size_t(cfg.nz);
        cfg.maxProbesPerFrame=std::clamp<size_t>((probes+239)/240,GiCpuTraceBudget::kDefaultMaxProbes,64);
        if(settings.has("maxProbesPerFrame")){
            const double m=settings["maxProbesPerFrame"].toDouble(-1);
            if(!std::isfinite(m)||m<1||m>1024||m!=std::floor(m))throw std::runtime_error("dynamicGI maxProbesPerFrame must be integer 1..1024");
            cfg.maxProbesPerFrame=size_t(m);
        }
        probesPerFrameCap=cfg.maxProbesPerFrame;
        indirectScale=float(settings["indirectIntensity"].toDouble(1));
        if(!std::isfinite(indirectScale)||indirectScale<0||indirectScale>16)throw std::runtime_error("dynamicGI indirectIntensity must be 0..16");
        showWhileConverging=settings.getBool("showWhileConverging",false);
        const double cascades=settings["cascades"].toDouble(1);
        if(!std::isfinite(cascades)||cascades<1||cascades>GiMainGpuBridge::kMaxCascades||cascades!=std::floor(cascades))
            throw std::runtime_error("dynamicGI cascades must be integer 1..3");
        cfg.cascades=int(cascades);
        // "scroll": the GPU cascades follow the update focus (camera).
        cfg.scroll=settings.getBool("scroll",false);
        // Spatial chunks (one per occupied cell of about one trace distance):
        // the GPU bridge keeps only cells a GI ray can reach resident, so a
        // world larger than the GPU triangle budget can still run on the GPU.
        const float cell=std::max(cfg.traceDistance,cfg.spacing);
        if(!std::isfinite(cell) || cell<=0)throw std::runtime_error("dynamicGI distance/spacing must be positive");
        std::map<uint64_t,std::vector<StaticShadowGeometry::Triangle>> cells;
        for(const auto& t:geometry.triangles) {
            const float3 c=(t.a+t.b+t.c)*(1.0f/3.0f);
            auto axis=[&](float v)->uint64_t {
                const double k=std::floor(double(v)/double(cell));
                return uint64_t(int64_t(std::clamp(std::isfinite(k)?k:0.0,-1048575.0,1048575.0))+1048576)&0x1FFFFF;
            };
            cells[(axis(c.x)<<42)|(axis(c.y)<<21)|axis(c.z)].push_back(t);
        }
        GiChunkedGeometryBuilder builder;
        for(auto& [key,chunk]:cells)builder.replace(key+1,std::move(chunk),geometry.albedos);
        scene=std::make_shared<GiChunkedGeometrySnapshot>(builder.publish());
        auto decode=[](float v){return v<=.04045f?v/12.92f:std::pow((v+.055f)/1.055f,2.4f);};
        for(const auto& source:sources) {
            GiMovingLight l;l.key=lights.size()+1;l.position=source.pos;l.radius=source.radius;l.intensity=source.intensity;
            l.color={decode(source.color.x),decode(source.color.y),decode(source.color.z)};
            l.direction=source.dir;l.cosInner=source.cosInner;l.cosOuter=source.cosOuter;lights.push_back(l);
        }
        if(settings.has("sunDirection"))environment.sunDirection=normalize(vector(settings["sunDirection"]));
        if(settings.has("sunColor"))environment.sunColor=vector(settings["sunColor"]);
        if(settings.has("skyColor"))environment.skyColor=vector(settings["skyColor"]);
        environment.sunIntensity=float(settings["sunIntensity"].toDouble(0));
        environment.skyIntensity=float(settings["skyIntensity"].toDouble(0));
        if(!environment.valid())throw std::runtime_error("invalid dynamicGI indirect environment");
        const auto backend=settings.getStr("backend","auto");
        if(backend!="auto"&&backend!="cpu"&&backend!="gpu")throw std::runtime_error("dynamicGI backend must be auto, cpu or gpu");
        float lightReach=GiMainGpuBridge::kDefaultLightReach;
        for(const auto& l:lights)if(std::isfinite(l.radius))lightReach=std::max(lightReach,l.radius);
        // Only geometry a GI ray can reach must fit the GPU budget (residency).
        const bool fits=GiMainGpuBridge::planResidency(*scene,cfg,lightReach).admitted &&
            lights.size()<=GiGpuSmallScene::kMaxLights && cfg.samples<=GiGpuSmallScene::kMaxSamples;
        if(backend!="cpu") {
            if(!fits)fallback="GPU capacity exceeded by geometry within GI reach or by lights; full scene retained on CPU";
            else if(!d.supportsResidentCompute())fallback="device has no compute; using CPU";
            else if(!(useGpu=gpu.initialize(d,cfg,lightReach)))fallback="GPU initialization rejected; using CPU";
            if(!useGpu && backend=="gpu")throw std::runtime_error(fallback);
        }
        if(!useGpu) {
            if(cfg.cascades!=1)fallback+=(fallback.empty()?"":"; ")+std::string("CPU GI uses one cascade");
            if(cfg.scroll)fallback+=(fallback.empty()?"":"; ")+std::string("CPU GI does not scroll");
            cfg.cascades=1;cfg.scroll=false;
            if(!cpu.initialize(d,cfg))throw std::runtime_error("dynamicGI CPU initialization failed");
        }
        enabled=true;
    }
    void replaceGeometry(gfx::Device& d,std::shared_ptr<const render::GiChunkedGeometrySnapshot> next,uint64_t revision) {
        if(!enabled || revision<=geometryRevision)return;
        if(!published){scene=std::move(next);geometryRevision=revision;return;}
        if(useGpu) {
            if(!gpuIdle(d)) {   // WebGPU game build: published by update() once the in-flight GI job's fence completes
                deferredScene_=next;deferredRevision_=revision;scene=std::move(next);geometryRevision=revision;converged=false;return;
            }
            if(!gpu.publishGeometry(next,revision))throw std::runtime_error(gpu.diagnostic());
        } else if(!cpu.publishGeometry(next,revision))throw std::runtime_error("animated GI CPU geometry failed");
        scene=std::move(next);geometryRevision=revision;converged=false;
        if(published)started=std::chrono::steady_clock::now();
    }
    // Runtime sun/sky change (presentation, e.g. a time-of-day preset). Invalid values are rejected.
    // Every probe is invalidated by the bridge, so call it when the environment settles, not per frame.
    bool setEnvironment(gfx::Device& d,const render::GiEnvironmentLight& next) {
        if(!enabled || !next.valid())return false;
        if(next==environment)return true;
        environment=next;
        if(!published)return true;                                  // the first publication takes it
        if(useGpu && !gpuIdle(d)){deferredEnvironment_=true;relighting=relighting||converged;converged=false;return true;}
        if(!(useGpu?gpu.publishEnvironment(scaledEnvironment()):cpu.publishEnvironment(scaledEnvironment())))return false;
        relighting=relighting||converged;converged=false;
        return true;
    }
    // Runtime light switch/dimmer: scales[i] multiplies the intensity source i had at initialize().
    // Republishes the light set (affected probes retrace); call once per change, not per fade frame.
    std::vector<float> baseIntensity;
    bool setLightScales(gfx::Device& d,const std::vector<float>& scales) {
        if(!enabled || scales.size()!=lights.size())return false;
        if(baseIntensity.size()!=lights.size()){baseIntensity.clear();for(const auto& l:lights)baseIntensity.push_back(l.intensity);}
        bool same=true;
        for(size_t i=0;i<lights.size();++i){
            if(!std::isfinite(scales[i])||scales[i]<0)return false;
            const float next=baseIntensity[i]*scales[i];same=same&&next==lights[i].intensity;lights[i].intensity=next;
        }
        if(same||!published)return true;
        if(useGpu && !gpuIdle(d)){deferredLights_=true;relighting=relighting||converged;converged=false;return true;}
        if(!(useGpu?gpu.publishLights(scaledLights()):cpu.publishLights(scaledLights())))return false;
        relighting=relighting||converged;converged=false;
        return true;
    }
    // Attention for the probe scheduler (see GiAttention.h). Empty = nearest-to-focus order.
    void setAttention(std::function<float(render::float3)> weight) { attention_=std::move(weight); }
    std::function<float(render::float3)> attention_;
    bool update(gfx::Device& d,render::float3 focus,bool requireConvergence=true) {
        if(!enabled)return true;
        if(!d.gpuHealthy())throw std::runtime_error("dynamicGI device lost");
        if(!published) {
            started=std::chrono::steady_clock::now();
            const bool ok=useGpu?(gpu.publishGeometry(scene,geometryRevision)&&gpu.publishLights(scaledLights())&&gpu.publishEnvironment(scaledEnvironment())):
                (cpu.publishGeometry(scene,geometryRevision)&&cpu.publishLights(scaledLights())&&cpu.publishEnvironment(scaledEnvironment()));
            if(!ok)throw std::runtime_error("dynamicGI source publication failed");
            published=true;
        }
        if(useGpu && !publishDeferred())throw std::runtime_error(std::string("dynamicGI deferred publication failed: ")+gpu.diagnostic());
        if(useGpu){gpu.updateFrame(focus,32,attention_);converged=gpu.canPresent()&&!deferredPending();}
        else {
            const auto stats=cpu.updateFrame(focus,attention_);if(!stats.canPresent)throw std::runtime_error("dynamicGI CPU update failed");
            converged=stats.pending==0;
            // Progress since the last (re)publication: logged every 10 % so a slow CPU GI is visibly working.
            if(stats.pending>pendingProbes){totalProbes=stats.pending+stats.traced;reportedDecile=0;}   // new work (publication)
            pendingProbes=stats.pending;
            const int decile=int(progress()*10.0);
            if(reportedDecile>=0&&decile>reportedDecile){
                reportedDecile=decile;
                std::fprintf(stderr,"[gi] CPU probes %zu/%zu traced (%d%%) at %.1f s, %zu per frame at most%s\n",
                    totalProbes-pendingProbes,totalProbes,decile*10,
                    std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count(),
                    probesPerFrameCap,showWhileConverging?"":"; GI shows once converged (dynamicGI.showWhileConverging)");
                if(converged)reportedDecile=-1;
            }
        }
        if(relighting){if(converged)relighting=false;return true;}
        if(requireConvergence && !converged && std::chrono::steady_clock::now()-started>std::chrono::seconds(60))throw std::runtime_error("dynamicGI convergence timeout");
        if(converged && !convergenceMs)convergenceMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
        return converged;
    }
    bool attach(render::Renderer3D& r) {
        if(!enabled)return true;
        if(relighting && !converged) {
            if(!useGpu)return r.setDynamicGiOverlay(cpu);
            if(gpu.canPresent())return r.setDynamicGiOverlay(gpu);
            r.clearDynamicGiOverlay();return true;
        }
        if(!converged && showWhileConverging) {
            // CPU: the published atlas so far. GPU backend (native): its atlas once it can present, until then no
            // GI overlay; failing here stopped native renderbench walks of recipes made for WebGL2 (perf-regress).
            if(!useGpu)return published?r.setDynamicGiOverlay(cpu):(r.clearDynamicGiOverlay(),true);
            if(gpu.canPresent())return r.setDynamicGiOverlay(gpu);
            r.clearDynamicGiOverlay();return true;
        }
        return converged && (useGpu?r.setDynamicGiOverlay(gpu):r.setDynamicGiOverlay(cpu));
    }
    // GPU idle for a source change. Devices that can block wait for submitted work; WebGPU without ASYNCIFY
    // cannot, so the change is kept and published by update() after the in-flight job's fence (W6).
    bool gpuIdle(gfx::Device& d) {
        if(!gpu.busy())return true;
        if(d.supportsCompute() && d.waitForSubmittedGpuWork()){gpu.poll();return !gpu.busy();}
        gpu.poll();
        return !gpu.busy();
    }
    std::shared_ptr<const render::GiChunkedGeometrySnapshot> deferredScene_;
    uint64_t deferredRevision_=0;
    bool deferredEnvironment_=false,deferredLights_=false;
    bool deferredPending() const {return deferredScene_||deferredEnvironment_||deferredLights_;}
    bool publishDeferred() {
        if(!deferredPending())return true;
        gpu.poll();
        if(gpu.busy())return true;
        if(deferredScene_){
            if(!gpu.publishGeometry(deferredScene_,deferredRevision_))return false;
            deferredScene_.reset();started=std::chrono::steady_clock::now();
        }
        if(deferredLights_){if(!gpu.publishLights(scaledLights()))return false;deferredLights_=false;}
        if(deferredEnvironment_){if(!gpu.publishEnvironment(scaledEnvironment()))return false;deferredEnvironment_=false;}
        return true;
    }
    bool shutdownAfterGpuIdle(gfx::Device& d,render::Renderer3D& r) {
        r.clearDynamicGiOverlay();
        if(!enabled && !scene)return true;
        if(!d.waitForResourceIdle())return false;
        const bool ok=gpu.shutdownAfterGpuIdle() && cpu.shutdownAfterGpuIdle();
        scene.reset();enabled=false;return ok;
    }
};
}
