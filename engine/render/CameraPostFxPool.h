// AIVERSE LENS: owned per-ECS-camera PostFx and ScreenLighting.
// No game dependencies. Each camera has separate TAA/SSR history, exposure,
// jitter and intermediate textures. The host supplies settings and shaders.
// Call shutdownAfterGpuIdle() only after queue completion, before Device dies.
// A CameraLensComponent with driveExposure / driveDepthOfField sets that
// camera's PRISMA manual EV / defocus override (presentation only; the
// authored autoExposure / depthOfField effects must exist in the settings).
#pragma once
#include "CameraLensPhysics.h"
#include "CameraTemporalPolicy.h"
#include "ScreenLighting.h"
#include "Prisma.h"
#include "HybridAoSceneHost.h"
#include <cstdio>
#include <cstdint>
#include <memory>
#include <unordered_map>

namespace aiverse::render {
class CameraPostFxPool {
    struct Entry {
        Prisma post;
        ScreenLighting screen;
        CameraTemporalSignature signature{};
        bool initialized=false;
        bool hasScreen=false;
        bool failed=false;
        // Last physical-lens values pushed into `post` (changes only, so
        // exposure/motion history is not reset every frame).
        bool lensExposure=false, lensDof=false;
        float lensEV=0;
        Prisma::DepthOfFieldOverride lensDofValues{};
        // Per-camera PRISMA settings (setCameraSettings); otherwise shared.
        bool ownSettings=false;
        PostFxSettings settings{};
        // Additional AO wrapper is owned by this exact camera entry.
        std::unique_ptr<hybrid::SceneAoController> ao;
        std::unique_ptr<LumaHost> aoHost;
        uint64_t aoLastFrame{};
        unsigned aoSlot{};
        bool aoForceHdr{};
    };
    gfx::Device* device_=nullptr;
    const World* world_=nullptr;
    PostFxSettings settings_{};
    PostFxQuality quality_=PostFxQuality::Medium;
    bool temporalEnabled_=false;
    Prisma::ImageLoader loader_{};
    std::unordered_map<uint64_t,std::unique_ptr<Entry>> entries_;
    hybrid::SceneAoPolicy aoPolicy_{};
    unsigned aoOwners_{}; // at most four retained camera AO owners
public:
    bool init(gfx::Device& device) {
        if(device_ && device_!=&device)return false;
        device_=&device;return true;
    }
    void configure(PostFxSettings settings,PostFxQuality quality,
                   bool enableTemporal=false) {
        settings_=std::move(settings);
        quality_=quality;
        temporalEnabled_=enableTemporal;
        for(auto& [id,e]:entries_) {
            (void)id;
            if(e->initialized) {
                e->post.setSettings(effectiveSettings(*e));
                resetAo(*e);
                e->post.setQuality(quality_);
                e->screen.setEnabled(enableTemporal);
                e->screen.reset();
            }
        }
    }
    // Own PRISMA effect stack for one camera (another grade, no bloom, a
    // different DoF...). The camera keeps it across configure() calls until
    // clearCameraSettings(). Lens-driven exposure/DoF are re-applied.
    void setCameraSettings(Entity entity,PostFxSettings settings) {
        auto& e=entryFor(entity.packed());
        e.ownSettings=true;e.settings=std::move(settings);
        if(e.initialized){clearLens(e);e.post.setSettings(effectiveSettings(e));e.screen.reset();resetAo(e);}
    }
    void clearCameraSettings(Entity entity) {
        auto it=entries_.find(entity.packed());
        if(it==entries_.end()||!it->second->ownSettings)return;
        Entry& e=*it->second;e.ownSettings=false;e.settings={};
        if(e.initialized){clearLens(e);e.post.setSettings(effectiveSettings(e));e.screen.reset();resetAo(e);}
    }
    bool hasCameraSettings(Entity entity)const {
        auto it=entries_.find(entity.packed());
        return it!=entries_.end()&&it->second->ownSettings;
    }
    void setImageLoader(Prisma::ImageLoader loader) {
        loader_=std::move(loader);
        for(auto& [id,e]:entries_)if(e->initialized)e->post.setImageLoader(loader_);
    }
    void bindWorld(const World& world) {
        if(world_ && world_!=&world)
            for(auto& [id,e]:entries_) {
                (void)id;e->screen.reset();e->post.resetUnderwater();
                e->signature={};clearLens(*e);resetAo(*e);
            }
        world_=&world;
        for(auto& it:entries_)if(!world.alive(Entity::fromPacked(it.first))) {
            it.second->screen.reset();
            it.second->post.resetUnderwater();
            it.second->signature={};
            clearLens(*it.second);
            if(it.second->aoLastFrame)resetAo(*it.second);
        }
    }
    // Returns transient jittered view copy and tracks history invalidation
    // for this camera. Missing PostFX resources return an unchanged view.
    Camera prepare(const EcsCameraView& view,int width,int height) {
        Camera camera=view.camera;
        if(!device_ || width<=0 || height<=0)return camera;
        auto& entry=entryFor(view.entity.packed());
        if(!ensure(entry))return camera;
        const auto sig=cameraSignature(view,width,height);
        if(invalidateCameraHistory(entry.signature,sig)){entry.screen.reset();resetAo(entry);}
        entry.signature=sig;
        applyLens(entry,view,height);
        if(temporalEnabled_)return entry.screen.jittered(camera,width,height);
        return camera;
    }
    void setCompositorCameraInputs(Entity entity, const Prisma::CameraInputs& inputs) {
        const auto it = entries_.find(entity.packed());
        if (it != entries_.end() && it->second->initialized)
            it->second->post.setCompositorCameraInputs(inputs);
    }
    // Borrow only for the current managed camera submission.
    Prisma* prismaForView(Entity entity){auto it=entries_.find(entity.packed());return it!=entries_.end()&&it->second->initialized?&it->second->post:nullptr;}
    PostProcess* get(Entity entity) {
        auto it=entries_.find(entity.packed());
        if(it==entries_.end() || !it->second->initialized)return nullptr;
        if(temporalEnabled_ && it->second->hasScreen)
            return &it->second->screen;
        return &it->second->post;
    }
    // Per-map/project opt-in. The host still supplies the current complete
    // prepared-frame coverage proof at the render boundary. The primary
    // AO owner is independent. Reconfigure never destroys in-flight GPU data.
    void configureHybridAo(hybrid::SceneAoPolicy policy){
        // Native concordance is a primary-view diagnostic, not a per-camera multiplier.
        policy.nativeValidation=false;policy.nativeAssist=false;
        aoPolicy_=policy.valid()&&policy.secondaryViews&&!policy.customSourcesCertified
            ?policy:hybrid::SceneAoPolicy{};
        for(auto& [id,e]:entries_){
            (void)id;resetAo(*e);
            if(e->aoForceHdr){
                e->aoForceHdr=false;
                if(e->initialized){clearLens(*e);e->post.setSettings(effectiveSettings(*e));}
            }
        }
    }
    PostProcess* beginHybridAo(const EcsCameraView& view,Renderer3D& renderer,
           PostProcess* downstream,int width,int height,uint64_t frame,bool completePreparedCoverage){
        const auto found=entries_.find(view.entity.packed());
        if(found==entries_.end()||!device_||!downstream||!frame||width<=0||height<=0)return downstream;
        auto& e=*found->second;
        if(!aoPolicy_.secondaryViews||aoPolicy_.mode==hybrid::SceneAoMode::Off||!e.initialized)return downstream;
        const auto& authored=e.ownSettings?e.settings:settings_;
        // Initial camera contract: an internal HDR chain resolving to an
        // ordinary SDR camera RT. Never alter explicit HDR-off/disabled
        // profiles or wrap the independent ScreenLighting temporal owner.
        const bool compatible=downstream==&e.post&&authored.enabled&&authored.hdr!=HdrMode::Off&&
            quality_>=PostFxQuality::Medium&&view.output.kind==CameraOutputKind::Texture&&
            !view.output.hdr&&view.visibilityMask==UINT32_MAX&&!view.camera.obliqueClip;
        const bool coverage=compatible&&completePreparedCoverage;
        if(!e.ao&&coverage&&aoOwners_<aoPolicy_.secondaryMaxViews&&aoOwners_<4){
            e.ao=std::make_unique<hybrid::SceneAoController>();
            e.aoHost=std::make_unique<LumaHost>();
            e.aoSlot=++aoOwners_;e.ao->configure(aoPolicy_);
        }
        if(!e.ao||!e.aoHost)return downstream;
        if(e.aoSlot>aoPolicy_.secondaryMaxViews||!compatible){
            resetAo(e);return downstream;
        }
        if(e.aoLastFrame&&frame!=e.aoLastFrame+1)resetAo(e);
        e.aoLastFrame=frame;
        // Only a selected camera can upgrade automatic internal HDR.
        // Leave explicit off and all other camera profiles untouched.
        if(coverage&&authored.hdr==HdrMode::Auto&&!e.aoForceHdr){
            e.aoForceHdr=true;clearLens(e);
            e.post.setSettings(effectiveSettings(e));applyLens(e,view,height);
        }
        if(e.ao->begin(*e.aoHost,*device_,renderer,*downstream,
                       uint32_t(width),uint32_t(height),coverage))
            return e.aoHost->pipeline.get();
        return downstream;
    }
    void finishHybridAo(Entity entity,Renderer3D& renderer){
        auto it=entries_.find(entity.packed());
        if(it!=entries_.end()&&it->second->ao&&it->second->aoHost)
            it->second->ao->finish(*it->second->aoHost,renderer);
    }
    std::string hybridAoStatus(Entity entity)const{
        auto it=entries_.find(entity.packed());
        return it!=entries_.end()&&it->second->ao?it->second->ao->status():"off";
    }
    void resetHistory(Entity entity) {
        auto it=entries_.find(entity.packed());
        if(it!=entries_.end()) {
            it->second->screen.reset();it->second->signature={};resetAo(*it->second);
        }
    }
    // A camera entity can be forgotten once all pending GPU submissions have
    // finished; otherwise leave resource ownership intact and reset history.
    void invalidate(Entity entity) {resetHistory(entity);}
    size_t cameraCount()const{return entries_.size();}
    void shutdownAfterGpuIdle() {
        if(!device_)return;
        for(auto& [id,e]:entries_) {
            (void)id;
            // Keep the entire entry (including the downstream reference)
            // inert on failed retirement rather than free GPU-owned state.
            if(e->aoHost){
                bool released=false;
                try{released=e->aoHost->shutdown(*device_);}catch(...){}
                if(!released){
                    std::fprintf(stderr,"[lens hybrid-ao] GPU idle unavailable; camera owner quarantined\n");
                    (void)e.release();continue;
                }
                e->aoHost.reset();e->ao.reset();
            }
            if(e->hasScreen)e->screen.shutdown();
            if(e->initialized)e->post.shutdown();
        }
        entries_.clear();aoOwners_=0;aoPolicy_={};world_=nullptr;device_=nullptr;
    }
    // Diagnostics: what the lens currently drives for this camera.
    struct LensState { bool exposure=false, depthOfField=false; float ev=0;
                       Prisma::DepthOfFieldOverride dof{}; };
    LensState lensState(Entity entity)const {
        auto it=entries_.find(entity.packed());
        if(it==entries_.end())return {};
        const Entry& e=*it->second;
        return {e.lensExposure,e.lensDof,e.lensEV,e.lensDofValues};
    }
private:
    PostFxSettings effectiveSettings(const Entry& e)const{
        auto result=e.ownSettings?e.settings:settings_;
        if(e.aoForceHdr&&result.enabled&&result.hdr==HdrMode::Auto)result.hdr=HdrMode::On;
        return result;
    }
    void resetAo(Entry& e){if(e.ao)e.ao->configure(aoPolicy_);e.aoLastFrame=0;}
    static bool sameDof(const Prisma::DepthOfFieldOverride& a,
                        const Prisma::DepthOfFieldOverride& b) {
        return a.enabled==b.enabled&&a.focusDistance==b.focusDistance&&
               a.focusRangeMeters==b.focusRangeMeters&&a.maxBlur==b.maxBlur;
    }
    void clearLens(Entry& e) {
        if(!e.initialized){e.lensExposure=e.lensDof=false;return;}
        const uint64_t id=e.post.viewId();
        if(e.lensExposure)e.post.clearViewManualExposure(id);
        if(e.lensDof)e.post.clearViewDepthOfField(id);
        e.lensExposure=e.lensDof=false;
    }
    void applyLens(Entry& e,const EcsCameraView& view,int height) {
        const CameraLensComponent* lens=world_&&world_->alive(view.entity)?
            world_->tryGetConst<CameraLensComponent>(view.entity):nullptr;
        const uint64_t id=e.post.viewId();
        const CameraLensValues v=lens?cameraLensValues(*lens):CameraLensValues{};
        const bool valid=lens&&cameraLensValuesValid(v);
        if(lens&&lens->driveExposure&&valid) {
            const float ev=float(cameraLensExposureStops(v,lens->exposureCompensation.toDouble()));
            if(!e.lensExposure||e.lensEV!=ev) {
                e.post.setViewManualExposure(id,true,ev);
                e.lensExposure=true;e.lensEV=ev;
            }
        } else if(e.lensExposure) {
            e.post.clearViewManualExposure(id);e.lensExposure=false;
        }
        if(lens&&lens->driveDepthOfField) {
            Prisma::DepthOfFieldOverride d{};
            const auto pass=valid?cameraLensDofPass(cameraLensDepthOfField(v,height)):
                                  CameraDofPassValues{};
            if(pass.valid) {
                d.focusDistance=pass.focusDistance;
                d.focusRangeMeters=pass.focusRange;
                d.maxBlur=pass.maxBlurPx;
            } else d.enabled=false; // an invalid lens never blurs with stale focus
            if(!e.lensDof||!sameDof(e.lensDofValues,d)) {
                e.post.setViewDepthOfField(id,d);
                e.lensDof=true;e.lensDofValues=d;
            }
        } else if(e.lensDof) {
            e.post.clearViewDepthOfField(id);e.lensDof=false;
        }
    }
    Entry& entryFor(uint64_t entity) {
        auto& ptr=entries_[entity];
        if(!ptr)ptr=std::make_unique<Entry>();
        return *ptr;
    }
    bool ensure(Entry& e) {
        if(e.failed)return false;
        if(!e.initialized) {
            if(!e.post.init(*device_)){e.post.shutdown();e.failed=true;return false;}
            e.initialized=true;
            e.post.setSettings(effectiveSettings(e));e.post.setQuality(quality_);
            if(loader_)e.post.setImageLoader(loader_);
        }
        if(temporalEnabled_ && !e.hasScreen) {
            if(!e.screen.init(*device_,e.post)) {
                e.screen.shutdown();e.failed=true;return false;
            }
            e.hasScreen=true;
        }
        if(e.hasScreen)e.screen.setEnabled(temporalEnabled_);
        return true;
    }
};
} // namespace aiverse::render
