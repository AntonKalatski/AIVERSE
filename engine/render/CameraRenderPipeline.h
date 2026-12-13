// AIVERSE LENS: execute an ECS CameraRenderPlan into screen and managed RTs.
// The host owns Device::beginFrame/endFrame, the renderer, and scene data;
// this layer owns no gameplay state and never modifies the ECS World.
// A renderer pass must not sample its own output; all camera-produced RT reads
// must be declared in CameraDependenciesComponent for DAG validation.
#pragma once
#include <type_traits>
#include "CameraRenderScheduler.h"
#include "RenderTargetPool.h"
#include "Renderer3D.h"
#include "CameraRig.h"
#include "CameraPostFxPool.h"
#include "CameraCompositor.h"
#include "CameraCaptureViews.h"
#include "CameraCaptureGraph.h"
#include "CameraPanorama.h"
#include "CameraHdrResolve.h"
#include "CameraFrameRecorder.h"
#include <cstdint>
#include <functional>
#include <map>
#include <cmath>
#include <chrono>
#include <array>
#include <bit>
#include <unordered_set>
#include <utility>
#include <vector>

namespace aiverse::render {

enum class CameraExecutionIssue : uint8_t {
    MissingInput, TargetUnavailable, InvalidFramebuffer, SharedPostProcess, DeviceLost, CompositeFailed
};
struct CameraExecutionDiagnostic {
    Entity entity{};
    CameraExecutionIssue reason=CameraExecutionIssue::MissingInput;
    uint64_t targetAssetKey=0;
};
struct CameraExecutionResult {
    CameraRenderPlan plan;
    std::vector<CameraExecutionDiagnostic> diagnostics;
    size_t submitted=0, skipped=0;
};

// Optional CPU-owner barrier after all view/post encoders close. The
// callback may detach consumed CPU references, but must not issue draws.
using CameraCompletedView=std::function<void(const EcsCameraView&,Renderer3D&)>;

class CameraRenderPipeline {
public:
    CameraRenderPipeline(gfx::Device& device, Renderer3D& renderer,
                         CameraRenderScheduler& scheduler)
        : device_(device), renderer_(renderer), scheduler_(scheduler) {
        targets_.init(device);
        screenTargets_.init(device);
    }
    CameraRenderTargetPool& targets() { return targets_; }
    const CameraRenderTargetPool& targets() const { return targets_; }
    // Immutable context belongs to the submitted view, not the camera
    // currently being rendered when an asynchronous timestamp arrives.
    struct ViewTimingContext {
        uint64_t geometryRevision=0,worldEpoch=0,visualEpoch=0;
        uint64_t cameraTriangles=0,shadowTriangles=0;
        size_t retainedPackets=0,retainedRecords=0,pageWrites=0,dynamicPageWrites=0;
        uint32_t mode=0;
        float requestedErrorPixels=0;
        bool matched=false,admitted=false,clean=false;
    };
    struct ViewTiming {
        ViewTimingContext context{};
        Renderer3D::ResidentMemoryStats rendererMemory{};
        // Exact submitted matrix bits, not an asserted whole-workload proof.
        std::array<uint32_t,16> viewProjectionBits{};
        uint32_t visibilityMask=0;
        uint64_t targetAssetKey=0;
        bool hdr=false,depth=false,ownerDetached=false,memoryObserved=false;
        uint64_t view=0,frame=0,fence=0,tag=0;
        int width=0,height=0;
        uint32_t mode=0;
        double cpuMs=0,gpuMs=0;
        bool gpuValid=false;
    };
    void setViewTimingEnabled(bool enabled){
        timingEnabled_=enabled;
        if(!enabled)clearViewTimings();
    }
    void setCurrentViewTimingContext(const ViewTimingContext& context)noexcept{timingContext_=context;}
    void invalidateCurrentViewTiming()noexcept{timingContext_.clean=false;timingOwnerDetached_=false;}
    std::vector<ViewTiming> takeViewTimings(){
        auto& router=device_.gpuScopeTimingRouter();
        router.poll(device_);
        std::vector<ViewTiming> out;
        const auto completed=device_.gpuCompletedFence();
        for(auto it=timings_.begin();it!=timings_.end();){
            auto& timing=it->second;
            auto sample=router.take(it->first);
            if(sample){
                timing.gpuValid=sample->valid&&std::isfinite(sample->milliseconds)&&sample->milliseconds>0;
                if(timing.gpuValid)timing.gpuMs=sample->milliseconds;
            }else if(!(completed>timing.fence&&completed-timing.fence>240)){++it;continue;}
            out.push_back(timing);router.cancel(it->first);it=timings_.erase(it);
        }
        return out;
    }
    // Once at the host frame boundary, never from a camera draw callback.
    void collectRetiredTargets() {
        targets_.collectCompleted();
        screenTargets_.collectCompleted();
    }
    // Requires a host-confirmed GPU idle point (or final device teardown).
    void shutdownAfterGpuIdle() {
        clearViewTimings();
        hdrResolve_.shutdownAfterGpuIdle();panorama_.shutdownAfterGpuIdle();compositor_.shutdownAfterGpuIdle();screenTargets_.shutdownAfterGpuIdle();
        targets_.shutdownAfterGpuIdle(); scheduler_.reset();
    }

    template<class Submit>
    CameraExecutionResult execute(const World& world,uint64_t frame,double seconds,
                                   Submit&& submit,Vec3 renderOrigin={}) {
        return executeWithPost(world,frame,seconds,std::forward<Submit>(submit),
            [](const EcsCameraView&)->PostProcess* {return nullptr;},renderOrigin);
    }

    // A post provider must return a *separate persistent PostProcess* per
    // camera. Shared PostFX instances are rejected within the same frame to
    // prevent TAA/exposure history contamination. The host owns those objects.
    template<class Submit,class PostProvider>
    CameraExecutionResult executeWithPost(const World& world,uint64_t frame,
             double seconds,Submit&& submit,PostProvider&& postFor,
             Vec3 renderOrigin={}) {
        return executeWithPostAndModifier(world,frame,seconds,
            std::forward<Submit>(submit),std::forward<PostProvider>(postFor),
            [](EcsCameraView&,int,int){},renderOrigin);
    }

    // Modify a transient view after scheduling and target size resolution,
    // before Renderer3D receives it. Suitable for ECS rigs and jitter.
    template<class Submit,class PostProvider,class Modifier,
             class AfterScene=std::nullptr_t>
    CameraExecutionResult executeWithPostAndModifier(const World& world,uint64_t frame,
             double seconds,Submit&& submit,PostProvider&& postFor,
             Modifier&& modify,Vec3 renderOrigin={},
             AfterScene&& afterScene=nullptr,CameraPostFxPool* managedAo=nullptr,
             bool aoCoverageReady=false,const CameraCompletedView& completedView={}) {
        CameraExecutionResult result;
        result.plan=scheduler_.buildPlan(world,frame,seconds,renderOrigin);
        // A full-screen view plus explicit viewports/overlays uses isolated
        // per-Entity screen RTs and a single final screen composite pass.
        bool compositing=false;
        std::vector<EcsCameraView> screenViews;
        visitEcsCameras(world,[&](const EcsCameraView& v){
            if(v.output.kind==CameraOutputKind::Screen) {
                screenViews.push_back(v);
                compositing=compositing || v.viewport.enabled || v.stack.overlay;
            }
        },renderOrigin);
        compositing=compositing && !screenViews.empty();
        std::unordered_set<PostProcess*> usedPost;
        std::unordered_set<uint64_t> failedTargets;
        for(const auto& planned: result.plan.jobs) {
            EcsCameraView view=planned; // never mutate the ECS snapshot/plan
            bool inputsReady=true;
            uint64_t missing=0;
            const auto& inputs=view.dependencies;
            for(size_t j=0;j<inputs.count;++j) {
                const uint64_t key=inputs.reads[j];
                if(failedTargets.count(key) || !targets_.color(key).valid()) {
                    inputsReady=false; missing=key; break;
                }
            }
            if (!inputsReady) {
                ++result.skipped;
                result.diagnostics.push_back({view.entity,CameraExecutionIssue::MissingInput,missing});
                if(view.output.kind==CameraOutputKind::Texture)
                    failedTargets.insert(view.output.targetAssetKey);
                continue;
            }
            int width=device_.framebufferWidth(),height=device_.framebufferHeight();
            gfx::PassDesc pass;
            CameraRenderTargetPool::Target const* target=nullptr;
            if(view.output.kind==CameraOutputKind::Texture) {
                if(view.output.width) width=int(view.output.width);
                if(view.output.height) height=int(view.output.height);
                target=targets_.acquire(view.output.targetAssetKey,width,height,
                                         view.output.hdr,view.output.depth);
                if (!target) {
                    ++result.skipped;
                    failedTargets.insert(view.output.targetAssetKey);
                    result.diagnostics.push_back({view.entity,CameraExecutionIssue::TargetUnavailable,
                                                   view.output.targetAssetKey});
                    continue;
                }
                pass.colorTarget=target->color;
                pass.depthTarget=target->depth;
            }
            const bool compositedScreen=compositing && view.output.kind==CameraOutputKind::Screen;
            if(compositedScreen) {
                const auto rect=cameraViewportRect(view.viewport,device_.framebufferWidth(),device_.framebufferHeight());
                if(rect.w<=0 || rect.h<=0) {
                    ++result.skipped;
                    result.diagnostics.push_back({view.entity,CameraExecutionIssue::InvalidFramebuffer});
                    continue;
                }
                width=view.output.width?int(view.output.width):rect.w;
                height=view.output.height?int(view.output.height):rect.h;
                const auto* screenTarget=screenTargets_.acquire(view.entity.packed(),width,height,false,true);
                if(!screenTarget) {
                    ++result.skipped;
                    result.diagnostics.push_back({view.entity,CameraExecutionIssue::TargetUnavailable});
                    continue;
                }
                pass.colorTarget=screenTarget->color;
                pass.depthTarget=screenTarget->depth;
            }
            if(width<=0 || height<=0) {
                ++result.skipped;
                result.diagnostics.push_back({view.entity,CameraExecutionIssue::InvalidFramebuffer,
                                               view.output.targetAssetKey});
                if(target)failedTargets.insert(view.output.targetAssetKey);
                continue;
            }
            modify(view,width,height);
            PostProcess* post=postFor(view);
            if(post && post->active() && !usedPost.insert(post).second) {
                // Explicit opt-out is safer than silently sharing temporal
                // accumulation between distinct ECS camera entities.
                post=nullptr;
                result.diagnostics.push_back({view.entity,CameraExecutionIssue::SharedPostProcess});
            }
            // This renderer revision has no adaptive CPU-MDI policy owner.
            // Camera LOD state remains scoped by the prepared-frame adapter.
            timingContext_={};timingOwnerDetached_=true;
            const auto timingStart=timingEnabled_?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
            uint64_t timingTag=0;
            if(timingEnabled_&&timings_.size()<64)
                timingTag=device_.gpuScopeTimingRouter().begin(device_);
            // Close even if a host callback throws; abandon that sample.
            struct TimingGuard {
                gfx::Device& device;uint64_t tag;bool open;
                ~TimingGuard(){
                    if(open)device.endGpuScope();
                    if(tag)device.gpuScopeTimingRouter().cancel(tag);
                }
            } timingGuard{device_,timingTag,timingTag!=0};
            renderer_.beginScene(view.camera,width,height);
            ViewTiming timing;
            if(timingTag){
                for(size_t n=0;n<timing.viewProjectionBits.size();++n)
                    timing.viewProjectionBits[n]=std::bit_cast<uint32_t>(renderer_.viewProj().m[n]);
                timing.targetAssetKey=view.output.targetAssetKey;
                timing.visibilityMask=view.visibilityMask;
                timing.hdr=view.output.hdr;timing.depth=view.output.depth;
            }
            renderer_.setVisibilityMask(view.visibilityMask);
            if(managedAo)post=managedAo->beginHybridAo(view,renderer_,post,width,height,frame,aoCoverageReady);
            submit(view,renderer_); // renderer must be initialized by the host
            renderer_.render(pass,post);
            // Particle and other forward overlays draw into the live pass
            // after opaque geometry, before temporal/final post resolution.
            if constexpr(!std::is_same_v<std::decay_t<AfterScene>,std::nullptr_t>)
                afterScene(view,renderer_,width,height);
            renderer_.resolvePostFx(); // no-op without an active post chain
            if(managedAo)managedAo->finishHybridAo(view.entity,renderer_);
            device_.endPass();
            if(timingTag){
                device_.endGpuScope();timingGuard.open=false;
                timing.view=view.entity.packed();timing.frame=frame;
                timing.fence=device_.gpuSubmissionFence();timing.tag=timingTag;
                timing.width=width;timing.height=height;
                timing.cpuMs=std::chrono::duration<double,std::milli>(
                    std::chrono::steady_clock::now()-timingStart).count();
                // Snapshot after the timed interval: resource accounting
                // itself is not part of the measured CPU submission time.
                if(device_.gpuHealthy())try{
                    timing.rendererMemory=renderer_.residentMemoryStats();
                    timing.memoryObserved=true;
                }catch(...){/* diagnostics must not abort the view */}
            }
            if(completedView)completedView(view,renderer_);
            if(timingTag&&device_.gpuHealthy()){
                timing.context=timingContext_;timing.mode=timingContext_.mode;
                timing.ownerDetached=timingOwnerDetached_;
                if(!timing.memoryObserved)timing.context.clean=false;
                try{
                    if(timings_.emplace(timingTag,timing).second)timingGuard.tag=0;
                }catch(...){/* guard cancels unretained tag */}
            }
            if (!device_.gpuHealthy()) {
                ++result.skipped;
                result.diagnostics.push_back({view.entity,CameraExecutionIssue::DeviceLost,
                                               view.output.targetAssetKey});
                if(target) {
                    targets_.markInvalid(view.output.targetAssetKey);
                    failedTargets.insert(view.output.targetAssetKey);
                }
                if(compositedScreen)screenTargets_.markInvalid(view.entity.packed());
                continue; // no acknowledgement on reported GPU failure
            }
            if(target)targets_.markReady(view.output.targetAssetKey);
            if(compositedScreen)screenTargets_.markReady(view.entity.packed());
            scheduler_.acknowledge(view.entity,view.output,frame,seconds,true);
            ++result.submitted;
        }
        if(compositing) {
            std::vector<CameraCompositeLayer> layers;
            const int fbW=device_.framebufferWidth(),fbH=device_.framebufferHeight();
            for(const auto& view:screenViews) {
                auto color=screenTargets_.color(view.entity.packed());
                auto rect=cameraViewportRect(view.viewport,fbW,fbH);
                if(!color.valid() || rect.w<=0 || rect.h<=0)continue;
                layers.push_back({color,rect,int(view.stack.order),
                    float(view.stack.opacity.toDouble()),view.entity.packed()});
            }
            if(!compositor_.init(device_) || !compositor_.composite(layers,fbW,fbH))
                result.diagnostics.push_back({{},CameraExecutionIssue::CompositeFailed});
        }
        // Isolated screen RTs are keyed by Entity::packed(): retire the ones of
        // destroyed entities / cameras that left composition. release() is
        // GPU-fenced (destroyed at a later collectRetiredTargets()).
        std::unordered_set<uint64_t> liveScreens;
        if(compositing)
            for(const auto& view:screenViews)liveScreens.insert(view.entity.packed());
        screenTargets_.releaseExcept(liveScreens);
        return result;
    }
    // Complete presentation workflow: ECS rig pose/lens/shake, independently
    // owned per-camera temporal histories, capture scheduling and final RT.
    // The World is read-only. GPU post pool must outlive all captures and be
    // shutdown only at a host-confirmed GPU idle point.
    template<class Submit,class AfterScene=std::nullptr_t>
    CameraExecutionResult executeManaged(const World& world,uint64_t frame,
             double seconds,float dt,Submit&& submit,
             CameraRigEvaluator& rigs,CameraPostFxPool& post,
             Vec3 renderOrigin={},AfterScene&& afterScene=nullptr,bool aoCoverageReady=false,
             const CameraCompletedView& completedView={}) {
        post.bindWorld(world);
        return executeWithPostAndModifier(world,frame,seconds,
            std::forward<Submit>(submit),
            [&](const EcsCameraView& camera)->PostProcess* {
                Prisma::CameraInputs inputs{};
                for (size_t i = 0; i < camera.dependencies.count; ++i)
                    inputs[i] = targets_.color(camera.dependencies.reads[i]);
                post.setCompositorCameraInputs(camera.entity, inputs);
                return post.get(camera.entity);
            },
            [&](EcsCameraView& camera,int width,int height) {
                rigs.apply(world,camera,seconds,dt,renderOrigin);
                camera.camera=post.prepare(camera,width,height);
            },renderOrigin,std::forward<AfterScene>(afterScene),&post,aoCoverageReady,completedView);
    }
    // Explicit non-ECS captures for cubemap faces, stereo eyes, portals,
    // mirrors and one-shot scene previews. The host supplies distinct keys
    // and declares any sampling dependencies; no screen clear is involved.
    // Cubemap source keys must already contain six successfully rendered
    // faces. Result is a standard sampleable equirectangular 2D RenderTexture.
    bool renderPanorama(const std::array<uint64_t,6>& faces,uint64_t outputKey,
                        int width,int height,bool hdr=false) {
        if(!outputKey||width<=0||height<=0)return false;
        std::array<gfx::TextureHandle,6> source{};
        for(size_t i=0;i<source.size();++i) {
            if(faces[i]==outputKey)return false;
            source[i]=targets_.color(faces[i]);
            if(!source[i].valid())return false;
        }
        auto* output=targets_.acquire(outputKey,width,height,hdr,false);
        if(!output || !panorama_.init(device_))return false;
        if(!panorama_.render(source,output->color,width,height)) {
            targets_.markInvalid(outputKey);return false;
        }
        targets_.markReady(outputKey);
        return true;
    }

    // Resolve an already rendered HDR RGBA16F target into a separate SDR RGBA8
    // target, ready for captureTexture() or CameraFrameRecorder::tickTexture().
    // Caller must invoke during a frame, after HDR rendering and outside passes.
    bool resolveHdrForExport(uint64_t hdrKey,uint64_t sdrKey,
                             CameraHdrResolveSettings settings={}) {
        if(!hdrKey||!sdrKey||hdrKey==sdrKey||
           !validCameraHdrResolveSettings(settings))return false;
        const auto* source=targets_.find(hdrKey);
        if(!source||!source->ready||!source->hdr||!source->color.valid())return false;
        const int width=source->width,height=source->height;
        auto* output=targets_.acquire(sdrKey,width,height,false,false);
        if(!output)return false;
        if(!hdrResolve_.init(device_)||
           !hdrResolve_.render(source->color,output->color,width,height,settings)) {
            targets_.markInvalid(sdrKey);return false;
        }
        targets_.markReady(sdrKey);
        return true;
    }
    // Combined scheduling convenience: returns false when resolve/capture
    // could not be scheduled. The host keeps the device frame alive until
    // submissions finish and the recorder callback eventually delivers PNG.
    bool recordHdrFrameForPng(CameraFrameRecorder& recorder,uint64_t hdrKey,
                           uint64_t sdrKey,double seconds,
                           CameraHdrResolveSettings settings={}) {
        if(!recorder.recording()||recorder.pending())return false;
        return resolveHdrForExport(hdrKey,sdrKey,settings) &&
               recorder.tickTexture(device_,targets_.color(sdrKey),seconds);
    }

    template<class Submit>
    CameraCaptureGraphPlan renderCaptureGraph(
            const std::vector<CameraCaptureNode>& nodes,
            Submit&& submit,unsigned maxDepth=4) {
        auto plan=makeCameraCaptureGraphPlan(nodes,maxDepth);
        renderCaptures(plan.ordered,std::forward<Submit>(submit));
        return plan;
    }

    template<class Submit>
    size_t renderCaptures(const std::vector<CameraCaptureView>& captures,
                          Submit&& submit) {
        size_t encoded=0;
        for(const auto& request:captures) {
            if(!request.targetAssetKey || request.width<=0 || request.height<=0)
                continue;
            const auto* target=targets_.acquire(request.targetAssetKey,
                request.width,request.height,request.hdr,true);
            if(!target)continue;
            gfx::PassDesc pass;
            pass.colorTarget=target->color;
            pass.depthTarget=target->depth;
            const auto shadowState=renderer_.shadowBoundsState();
            if(request.shadowBounds)
                renderer_.setShadowBounds(request.shadowMin,request.shadowMax);
            renderer_.beginScene(request.camera,request.width,request.height);
            submit(request,renderer_);
            renderer_.render(pass);
            renderer_.restoreShadowBounds(shadowState);
            device_.endPass();
            if(!device_.gpuHealthy()) {
                targets_.markInvalid(request.targetAssetKey);
                continue;
            }
            targets_.markReady(request.targetAssetKey);
            ++encoded;
        }
        return encoded;
    }
private:
    bool timingEnabled_=false;
    ViewTimingContext timingContext_{};
    bool timingOwnerDetached_=true;
    std::map<uint64_t,ViewTiming> timings_;
    void clearViewTimings(){
        for(const auto& entry:timings_)device_.gpuScopeTimingRouter().cancel(entry.first);
        timings_.clear();
    }
    gfx::Device& device_;
    Renderer3D& renderer_;
    CameraRenderScheduler& scheduler_;
    CameraRenderTargetPool targets_;
    CameraRenderTargetPool screenTargets_;
    CameraCompositor compositor_;
    CameraPanorama panorama_;
    CameraHdrResolve hdrResolve_;
};

} // namespace aiverse::render
