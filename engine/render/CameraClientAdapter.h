// AIVERSE LENS: optional offscreen camera integration for native app clients.
// Does not depend on game-module, platform filesystem or any gameplay scene type.
// The client controls the gfx frame, scene submission and GPU-idle shutdown.
#pragma once
#include "CameraRuntimeHost.h"
#include "CameraVisualFrame.h"
#include "CameraSunVsmFeedbackPool.h"
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <type_traits>

namespace aiverse::render {
class CameraClientAdapter {
    CameraRuntimeHost host_;
    CameraSunVsmFeedbackPool sunVsmFeedback_;
    bool loaded_=false;
    uint64_t frame_=0;
public:
    // Supply bytes from project content. Screen cameras are deliberately
    // rejected because an existing game client owns its presented frame.
    // Native hosts that own the entire screen can use CameraRuntimeHost directly.
    bool loadOffscreenAsset(const std::string& json,std::string* error=nullptr) {
        if(loaded_) {
            if(error)*error="Camera client adapter is already configured";
            return false;
        }
        CameraRuntimeHost candidate;
        if(!candidate.loadAsset(json,error))return false;
        for(Entity e:candidate.entities()) {
            const auto* output=candidate.world().tryGetConst<CameraOutputComponent>(e);
            if(!output || output->kind!=CameraOutputKind::Texture ||
               output->targetAssetKey==0) {
                if(error)*error="Client camera asset requires texture-only outputs";
                return false;
            }
        }
        // Keep host ownership unchanged until explicit GPU-idle shutdown;
        // no opaque buffer/image handles escape ECS or asset JSON.
        if(!host_.loadAsset(json,error))return false;
        loaded_=true;
        return true;
    }
    bool init(gfx::Device& device,Renderer3D& renderer) {
        if(!loaded_||!host_.init(device,renderer))return false;
        return sunVsmFeedback_.init(device);
    }
    template<class SceneSubmit>
    CameraExecutionResult render(double seconds,float dt,SceneSubmit&& submit,
                                  Vec3 renderOrigin={}) {
        sunVsmFeedback_.beginReplay();
        return host_.render(++frame_,seconds,dt,
                            std::forward<SceneSubmit>(submit),renderOrigin);
    }
    // Obtain a frame-scoped, non-owning handle for game UI or material binding.
    // The caller MUST NOT destroy it, retain it over a target resize/release,
    // or feed it back as its own camera's target (dependency cycle).
    gfx::TextureHandle colorTarget(uint64_t assetKey) const {
        const auto* pipeline=host_.pipeline();
        return pipeline?pipeline->targets().color(assetKey):gfx::TextureHandle{};
    }
    gfx::TextureHandle depthTarget(uint64_t assetKey) const {
        const auto* pipeline=host_.pipeline();
        return pipeline?pipeline->targets().depth(assetKey):gfx::TextureHandle{};
    }
    bool targetInfo(uint64_t assetKey,int& width,int& height,bool& hdr) const {
        const auto* pipeline=host_.pipeline();
        if(!pipeline)return false;
        const auto* target=pipeline->targets().find(assetKey);
        if(!target||!target->ready)return false;
        width=target->width;height=target->height;hdr=target->hdr;
        return true;
    }
    // Bind a ready camera output to a shader sampler during an active render
    // pass. The caller owns texture-slot selection and must ensure there is
    // no feedback from the currently rendered target.
    bool bindColorTarget(gfx::Device& device,int textureSlot,uint64_t assetKey) const {
        if(textureSlot<0 || textureSlot>=16)return false;
        const auto handle=colorTarget(assetKey);
        if(!handle.valid())return false;
        device.setTexture(textureSlot,handle);
        return true;
    }
    // Consume one already-prepared, immutable presentation frame in all
    // scheduled ECS cameras. The caller updates animation/visual events ONCE
    // before invoking this function; this does not run animation updates.
    template<class PreparedFrame,class SubmitFn,
             class AfterScene=std::nullptr_t>
    CameraExecutionResult renderPrepared(const PreparedFrame& frame,
            CameraVisualFrameId id,float dt,SubmitFn&& submit,
            Vec3 renderOrigin={},AfterScene&& afterScene=nullptr,bool aoCoverageReady=false,
            const CameraCompletedView& completedView={}) {
        sunVsmFeedback_.beginReplay();
        if(!loaded_ || !id.valid())return {};
        auto visual=makeCameraVisualFrame(frame,id,std::forward<SubmitFn>(submit));
        return host_.render(++frame_,id.seconds,dt,
            [&](const EcsCameraView& camera,Renderer3D& renderer) {
                (void)visual.submit(camera,renderer);
            },renderOrigin,std::forward<AfterScene>(afterScene),aoCoverageReady,completedView);
    }
    // Optional read-only VSM replay for a host that can certify the exact
    // same immutable caster cohort for a secondary camera. The default
    // renderPrepared path does not infer that proof from a snapshot/LOD.
    template<class PreparedFrame,class SubmitFn,class Certify,
             class AfterScene=std::nullptr_t>
    CameraExecutionResult renderPreparedWithSunVsm(const PreparedFrame& frame,
            CameraVisualFrameId id,float dt,
            std::weak_ptr<const SunVsmPagePublication> publication,
            SunVsmAudience primaryAudience,uint64_t worldEpoch,
            SubmitFn&& submit,Certify&& certify,Vec3 renderOrigin={},
            AfterScene&& afterScene=nullptr,bool aoCoverageReady=false){
        return renderPrepared(frame,id,dt,
            [&](const PreparedFrame& prepared,const EcsCameraView& camera,Renderer3D& renderer){
                // A failed certificate/lease never suppresses normal draws.
                SunVsmAudience audience=primaryAudience;
                audience.view=camera.entity.packed();audience.layers=camera.visibilityMask;
                if(id.valid()&&!aoCoverageReady&&audience.unrestricted()&&
                   certify(prepared,camera,id))
                    renderer.requestBorrowedSunVsmLighting(publication,audience,id.presentationFrame,worldEpoch);
                submit(prepared,camera,renderer);
            },renderOrigin,std::forward<AfterScene>(afterScene),aoCoverageReady);
    }
    // Optional feedback-only replay, independent of caster equivalence.
    // The host may also request certified borrowing in its submit callback,
    // before draws. Feedback is useful even with conventional shadows.
    template<class PreparedFrame,class SubmitFn,class AfterScene=std::nullptr_t>
    CameraExecutionResult renderPreparedWithSunVsmFeedback(const PreparedFrame& frame,
            CameraVisualFrameId id,float dt,const SunVsmAudience& primaryAudience,
            const SunVsmWorldBounds& bounds,uint64_t worldEpoch,SubmitFn&& submit,
            Vec3 renderOrigin={},AfterScene&& afterScene=nullptr,bool aoCoverageReady=false,
            const CameraCompletedView& completedView={}){
        return renderPrepared(frame,id,dt,
            [&](const PreparedFrame& prepared,const EcsCameraView& camera,Renderer3D& renderer){
                SunVsmAudience audience=primaryAudience;
                audience.view=camera.entity.packed();audience.layers=camera.visibilityMask;
                if(primaryAudience.unrestricted()&&primaryAudience.sameAudience(audience)&&
                   primaryAudience.view!=audience.view&&!camera.camera.obliqueClip)
                    sunVsmFeedback_.attach(renderer,audience,bounds,worldEpoch);
                submit(prepared,camera,renderer);
            },renderOrigin,std::forward<AfterScene>(afterScene),aoCoverageReady,completedView);
    }
    // Combined explicit route: collect independent receiver demand even
    // when the certificate/lease cannot admit read-only shadow sampling.
    // The host still owns the caster-cohort proof; demand is not that proof.
    template<class PreparedFrame,class SubmitFn,class Certify,
             class AfterScene=std::nullptr_t>
    CameraExecutionResult renderPreparedWithSunVsmAndFeedback(const PreparedFrame& frame,
            CameraVisualFrameId id,float dt,
            std::weak_ptr<const SunVsmPagePublication> publication,
            const SunVsmAudience& primaryAudience,const SunVsmWorldBounds& bounds,uint64_t worldEpoch,
            SubmitFn&& submit,Certify&& certify,Vec3 renderOrigin={},
            AfterScene&& afterScene=nullptr,bool aoCoverageReady=false){
        return renderPreparedWithSunVsmFeedback(frame,id,dt,primaryAudience,bounds,worldEpoch,
            [&](const PreparedFrame& prepared,const EcsCameraView& camera,Renderer3D& renderer){
                SunVsmAudience audience=primaryAudience;
                audience.view=camera.entity.packed();audience.layers=camera.visibilityMask;
                if(id.valid()&&!aoCoverageReady&&!camera.camera.obliqueClip&&
                   primaryAudience.sameAudience(audience)&&audience.unrestricted()&&
                   primaryAudience.view!=audience.view&&certify(prepared,camera,id))
                    renderer.requestBorrowedSunVsmLighting(publication,audience,id.presentationFrame,worldEpoch);
                submit(prepared,camera,renderer);
            },renderOrigin,std::forward<AfterScene>(afterScene),aoCoverageReady);
    }
    // Checked replay requires independently complete source submission
    // and matching actual renderer records. No default host activation.
    template<class PreparedFrame,class SubmitFn,class Certify,
             class AfterScene=std::nullptr_t>
    CameraExecutionResult renderPreparedWithCheckedSunVsm(const PreparedFrame& frame,
            CameraVisualFrameId id,float dt,
            std::weak_ptr<const SunVsmPagePublication> publication,
            const SunVsmAudience& primaryAudience,const SunVsmWorldBounds& bounds,uint64_t worldEpoch,
            uint64_t alphaEpoch,SubmitFn&& submit,Certify&& certify,Vec3 renderOrigin={},
            AfterScene&& afterScene=nullptr,bool aoCoverageReady=false){
        return renderPreparedWithSunVsmFeedback(frame,id,dt,primaryAudience,bounds,worldEpoch,
            [&](const PreparedFrame& prepared,const EcsCameraView& camera,Renderer3D& renderer){
                SunVsmAudience audience=primaryAudience;
                audience.view=camera.entity.packed();audience.layers=camera.visibilityMask;
                if(id.valid()&&!aoCoverageReady&&!camera.camera.obliqueClip&&
                   primaryAudience.sameAudience(audience)&&audience.unrestricted()&&
                   primaryAudience.view!=audience.view&&certify(prepared,camera,id))
                    renderer.requestCheckedBorrowedSunVsmLighting(publication,audience,
                        id.presentationFrame,worldEpoch,alphaEpoch);
                submit(prepared,camera,renderer);
            },renderOrigin,std::forward<AfterScene>(afterScene),aoCoverageReady);
    }
    // Call inside the next GPU frame, before the primary caster update.
    SunVsmSecondaryDemand collectSunVsmSecondaryDemand(const SunVsmProjection& primary){
        return sunVsmFeedback_.collect(primary);
    }
    size_t sunVsmFeedbackOwnerCount()const{return sunVsmFeedback_.ownerCount();}
    void invalidateSunVsmFeedback(){sunVsmFeedback_.beginReplay();}
    // Owner-frame hook before any new scene/camera submissions.
    void collectRetiredTargets() {host_.collectRetiredTargets();}
    bool loaded()const{return loaded_;}
    CameraRuntimeHost& host(){return host_;}
    const CameraRuntimeHost& host()const{return host_;}
    void shutdownAfterGpuIdle() {
        host_.shutdownAfterGpuIdle();
        sunVsmFeedback_.shutdownAfterGpuIdle();
        loaded_=false;frame_=0;
    }
};
} // namespace aiverse::render
