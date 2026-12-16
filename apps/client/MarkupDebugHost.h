#pragma once
// Standalone development-build adapter. The engine model is independent of
// the game host; callers supply the existing local pause authority.
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
#include "engine/markup/MarkupSession.h"
#include "engine/livepatch/PausedFrame.h"
#if defined(AIVERSE_BRIDGE_ORIGIN)
#include "engine/agent_bridge/DeviceClient.h"
#include "engine/livepatch/LocalProposal.h"
#endif
#include "engine/markup/MarkupImage.h"
#include "engine/markup/MarkupPixelPicking.h"
#include "engine/markup/MarkupOpaqueCapture.h"
#include "engine/markup/MarkupEdits.h"
#include "engine/markup/MarkupRepro.h"
#include "engine/markup/MarkupRedact.h"
#include "engine/markup/MarkupPerf.h"
#include "engine/markup/MarkupClip.h"
#include "engine/markup/MarkupUiCoverage.h"
#include "engine/markup/MarkupReactiveCoverage.h"
#include "engine/markup/MarkupPostExecution.h"
#include "engine/render/CameraPng.h"
#include <filesystem>
#include <fstream>
#include "engine/render/ImGuiLayer.h"
#include "engine/platform/Platform.h"
#include "apps/client/MarkupShortcutInput.h"
#include "apps/client/MarkupDrawingInput.h"
#include "apps/client/MarkupView.h"
#include "apps/client/MarkupCausesView.h"
#include "engine/platform/EnhancedInputProfileIO.h"
#include "imgui.h"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <ctime>
#include <iterator>
#include <functional>
#include <initializer_list>
#include <memory>
#include <mutex>

namespace aiverse::client {
class MarkupDebugHost {
public:
    struct Authority {
        std::function<bool()> controllable, paused;
        std::function<bool(bool)> setPaused;
        std::function<std::optional<std::uint64_t>()> tick;
        std::function<void()> clearInput, restoreInput;
        std::function<std::optional<std::uint64_t>()> mapIndex{};
        std::function<std::optional<markup::SceneContext>()> takeSceneContext{};
        std::function<markup::OpaqueMetadataReadback::Ptr()> takeOpaqueContext{};
        std::function<bool()> canRefreshPresentation{}, presentationFault{};
        std::function<bool()> resumeAllowed{};
        // Repro bundle (explicit opt-in at save): marked frame point taken at
        // capture, before any edit; writer emits a replay ending exactly there.
        std::function<std::optional<markup::ReproPoint>()> reproPoint{};
        // CPU render sections/draw calls of the frame just rendered.
        std::function<std::optional<markup::PerfFrame>()> perfSnapshot{};
        std::function<std::optional<Replay>(const std::filesystem::path&,const markup::ReproPoint&,std::string&)> reproWrite{};
#if defined(AIVERSE_BRIDGE_ORIGIN)
        std::function<std::unique_ptr<livepatch::Adapter>(livepatch::Kind)> materialAdapter{};
        std::function<std::string(const markup::Annotation&,const markup::SceneContext*)> materialContext{};
        // Writable field schema and optional current values from the CURRENT
        // simulation (LivePatch Object owner). nullopt target = world spawn.
        std::function<std::optional<markup::EditSchema>(std::optional<std::uint64_t>)> editSchema{};
        // LivePatch Stage 36 (devices that never load code): writes the relaunch bundle of a Logic proposal at the
        // paused tick (engine/livepatch/Relaunch.h), including the preview parity trace; nullopt + reason refuses.
        std::function<std::optional<std::string>(const livepatch::Envelope&,const std::vector<std::uint8_t>&,std::string&)> relaunchBundle{};
#endif
        std::function<std::optional<markup::UiCoverage>()> takeUiCoverage{};
        std::function<std::shared_ptr<markup::ReactiveCoverage>()> takeReactiveCoverage{};
        std::function<std::optional<markup::PostExecution>()> takePostExecution{};
        // Live camera inside MARKUP (presentation only, match stays paused). The snapshot
        // returns a restorer; navigate pans by a screen delta anchored at the focus and
        // divides the camera distance by zoom.
        std::function<bool()> cameraAvailable{};
        std::function<std::function<bool()>()> cameraSnapshot{};
        std::function<bool(float,float,float,float,float)> cameraNavigate{};
        // LivePatch Stage 39: game logic targets of this build for the agent task text (modules, Lua twins, code).
        std::function<std::string()> logicContext{};
        std::function<Simulation*()> traceOwner{};
        std::function<const i18n::Localization&()> traceLanguage{};
    };
    void bind(Authority a) {
        authority_=std::move(a);
#if defined(AIVERSE_BRIDGE_ORIGIN)
        e2e_.on=std::getenv("AIVERSE_MARKUP_E2E")!=nullptr;
#if defined(AIVERSE_MARKUP_TRACE_TEST)
        traceFixture_=std::getenv("AIVERSE_MARKUP_TRACE_FIXTURE")!=nullptr;
        hostFixture_=std::getenv("AIVERSE_MARKUP_HOST_FIXTURE")!=nullptr;
        if(traceFixture_)e2e_.on=true;
#endif
#endif
    }
    // Network match (docs/markup.md "Multiplayer"): the pause is asynchronous. The host asks the server, every
    // client runs on to one stop tick, and only then does paused() turn true; MARKUP waits for it before capturing.
    void setPauseAsync(std::function<bool()> async) {pauseAsync_=std::move(async);}
    // Called after a LivePatch edit was accepted (a network match sends it to the other players).
    void setPatchAccepted(std::function<void()> accepted) {patchAccepted_=std::move(accepted);}
    // Optional real renderer evidence, delivered on the UI/render owner.
    // Native opaque replay results remain explicitly limited to opaque depth.
    bool acceptPixelOwnership(markup::PixelOwnership map) {
        if(!gate_.canDraw(epoch_,authority_.paused()) || !session_.matches(map.frame) ||
           !markup::validPixelOwnership(map,key_)) return false;
        pixelOwnership_=std::move(map);return true;
    }
    std::uint64_t captureEpoch() const noexcept {return epoch_;}
    bool wantsCapture() const noexcept {
        // Never overwrite an in-flight clip readback (single capture slot).
        return gate_.phase()==markup::PauseGate::Phase::AwaitFrame && !shot_ && !clipShot_;
    }

    bool refreshRequested() const noexcept {return refreshRequested_;}
    bool blocksGameplay() const noexcept {return gate_.blocksGameplayInput();}
    // Invoked only after a dedicated paused presentation frame returns a
    // successful authoritative-state comparison. Never capture the UI.
    void afterRefreshFrame(gfx::Device& dev,bool verified) {
        refreshRequested_=false;
        // Backends without an in-frame serial (WebGL2: frameSerial() is 0 by contract) still tag the captured image
        // with the serial of the frame it was read from; this capture is requested inside the refresh frame, so the
        // image is that frame's when its serial is newer than the marked frame's.
        const auto serialNow=dev.frameSerial();
        const bool identity=serialNow!=0;
        if(!verified || !gate_.canDraw(epoch_,authority_.paused()) ||
           !tick_ || authority_.tick()!=tick_ || (identity&&serialNow<=key_.serial)) {
            status_="Paused presentation refresh refused or failed.";
            std::fprintf(stderr,"[markup] paused refresh refused: verified=%d draw=%d tick=%d serial=%llu/%llu\n",int(verified),
                         int(gate_.canDraw(epoch_,authority_.paused())),int(tick_&&authority_.tick()==tick_),
                         (unsigned long long)serialNow,(unsigned long long)key_.serial);
            return;
        }
        auto shot=std::make_shared<Shot>();
        refreshShot_=shot;refreshStarted_=std::chrono::steady_clock::now();
        const auto expected=serialNow,marked=key_.serial,epoch=epoch_;
        dev.captureNextFrameTagged([shot,expected,marked,identity,epoch](std::uint64_t serial,int w,int h,
                                             std::vector<std::uint8_t> rgba){
            std::lock_guard lock(shot->mutex);
            if((identity?serial==expected:serial>marked)&&w>0&&h>0&&w<=4096&&h<=4096&&
               rgba.size()==std::size_t(w)*h*4) {
                shot->frame={epoch,serial,std::uint32_t(w),std::uint32_t(h)};
                shot->pixels=std::move(rgba);
            }
            shot->done=true;
        });
    }

    bool event(const platform::Event& e) {
        using E=platform::EventType;
        loadShortcutProfile();
        const bool modal=gate_.blocksGameplayInput();
        if(e.type==E::FocusLost){focused_=false;if(key_.valid())session_.cancelStroke(key_);redactStart_.reset();}
        if(e.type==E::FocusGained)focused_=true;
        const bool hit=e.type==E::TouchBegin&&!modal&&touchButtonVisible()&&containsTouchButton(e.x,e.y);
        const auto routed=shortcuts_.route(e,modal,clipAllowed(),hit);
        using Command=MarkupShortcutInput::Command;
        if(routed.command==Command::Toggle){if(modal)leave();else enter();return true;}
        if(routed.command==Command::Clip&&!modal){clipOn_=!clipOn_;if(!clipOn_)clip_.clear();return true;}
        if(routed.command==Command::Close&&modal){leave();return true;}
        // Track the physical levels even outside MARKUP, so a held pointer
        // cannot become a fresh stroke when the frozen image appears.
        if(!modal||showPreview_||refreshRequested_||refreshShot_||!key_.valid())
            applyDrawing(drawing_.clear());
        if(!routed.consumed)applyDrawing(drawing_.route(e));
        if(cameraMode_)applyCameraView();
        if(routed.consumed)return true;
        if(!modal)return false;
        if (initialized_) {ContextScope scope;layer_.handleEvent(e);}
        // Keep gameplay pointer, keyboard, touch and text events isolated.
        return e.type!=E::QuitRequested && e.type!=E::OpenFile;
    }

#if defined(AIVERSE_BRIDGE_ORIGIN)
    // livepatch-web-code: the web Debug dynamic flavour stages side modules the bridge serves by hash.
    void setCodeSink(agent_bridge::DeviceClient::CodeSink sink){bridge_.setCodeSink(std::move(sink));}
#endif
    // Return true when the frozen image replaces normal gameplay rendering.
    // Called inside the platform frame but before any render pass.
    bool frame(gfx::Device& dev, double dt) {
        pollGpuTimeline(dev);
        pollClip();
#if defined(AIVERSE_BRIDGE_ORIGIN)
#if defined(AIVERSE_MARKUP_TRACE_TEST)
        if(hostFixture_)hostFixtureStep(dev);
#endif
        autoPair();
        // Step 1 (enter + capture) has no draw yet, so e2eStep() cannot time it out: watch it here.
        if(e2e_.on&&e2e_.step==1&&!texture_.valid()&&e2eAge()>30.) {
            e2eFail(("no MARKUP frame within 30 s; last refusal: "+refusalOrNone()).c_str());
        }
#endif
        if (!gate_.blocksGameplayInput()) {
#if defined(AIVERSE_BRIDGE_ORIGIN)
            bridge_.update({},{}); // drain terminal receipt retries after resume
            // enter() refused or MARKUP closed again before its frame was captured: report, never hang.
            if(e2e_.on&&e2e_.step==1)e2eFail(("MARKUP did not stay open; last refusal: "+refusalOrNone()).c_str());
            if(e2e_.on)e2eIdle();
#endif
            if ((texture_.valid()||previewTexture_.valid()||liveTexture_.valid()) && cleanupPending_) {
                cleanupPending_=false;
                if (dev.waitForResourceIdle()) {
                    if(texture_.valid())dev.destroyTexture(texture_);
                    if(previewTexture_.valid())dev.destroyTexture(previewTexture_);
                    if(liveTexture_.valid())dev.destroyTexture(liveTexture_);
                    texture_={};previewTexture_={};liveTexture_={};
                }
                else refuse("GPU retirement unavailable for the previous MARKUP textures; retry after next activation");
            }
            return false;
        }
        if (pauseWaiting_) {pollPauseWait();if(pauseWaiting_||gate_.phase()!=markup::PauseGate::Phase::AwaitFrame)return false;}
        ContextScope scope;
        if (!authority_.controllable() || !authority_.paused()) {
            refuse(!authority_.controllable()?"game no longer controllable (match ended, map loading or screen changed); leaving MARKUP"
                                             :"game no longer paused by MARKUP; leaving");
            leave();
            // Fail closed rather than route a refused close into gameplay.
            if(gate_.blocksGameplayInput()) {gfx::PassDesc p;dev.beginPass(p);dev.endPass();return true;}
            return false;
        }
        if (gate_.phase()==markup::PauseGate::Phase::AwaitFrame) {
            if (shot_) {
                std::vector<std::uint8_t> pixels;
                markup::FrameKey ready;
                bool done=false;
                {
                    std::lock_guard lock(shot_->mutex);
                    done=shot_->done; ready=shot_->frame;
                    if (done) pixels=std::move(shot_->pixels);
                }
                if (done) {
                    shot_.reset();
                    if (!ready.valid() || pixels.size()!=std::size_t(ready.width)*ready.height*4) {
                        // A failed readback (backend refused or lost it) is retried a few frames before giving up.
                        char why[160];
                        std::snprintf(why,sizeof why,"frame capture failed (%ux%u, %zu bytes, serial %llu), attempt %d/%d",
                                      ready.width,ready.height,pixels.size(),(unsigned long long)ready.serial,captureAttempts_,kCaptureAttempts);
                        refuse(why);
                        if(captureAttempts_<kCaptureAttempts)return false;   // wantsCapture() asks again next frame
                        leave(); return false;
                    }
                    if (!gate_.frameReady(ready,true)) {
                        char why[160];
                        std::snprintf(why,sizeof why,"captured frame refused by the pause gate (epoch %llu vs %llu, serial %llu, phase %d)",
                                      (unsigned long long)ready.epoch,(unsigned long long)epoch_,(unsigned long long)ready.serial,int(gate_.phase()));
                        refuse(why); leave(); return false;
                    }
                    // Recapture after camera mode: retire the previous frozen frame first.
                    if (texture_.valid()||previewTexture_.valid()) {
                        if (!dev.waitForResourceIdle()) { refuse("GPU retirement unavailable before recapture"); leave(); return false; }
                        if (texture_.valid()) dev.destroyTexture(texture_);
                        if (previewTexture_.valid()) dev.destroyTexture(previewTexture_);
                        texture_={};previewTexture_={};previewKey_={};showPreview_=false;
                    }
                    // Capture is straight RGBA8; screenshot alpha is not UI coverage.
                    for (std::size_t i=3;i<pixels.size();i+=4) pixels[i]=255;
                    gfx::TextureDesc desc;
                    desc.width=int(ready.width);desc.height=int(ready.height);
                    desc.data=pixels.data();desc.label="MARKUP frozen frame";
                    texture_=dev.createTexture(desc);
                    if (!texture_.valid()) { refuse("frozen frame texture could not be created"); leave(); return false; }
                    if (!ensureLayer(dev)) { refuse("MARKUP overlay (ImGui layer) failed to initialise"); leave(); return false; }
                    key_=ready;session_.beginFrame(key_);
                    if(sceneContext_ && !markup::validSceneContext(*sceneContext_,key_)) sceneContext_.reset();
                    if(uiCoverage_&&!uiCoverage_->matches(key_))uiCoverage_.reset();
                    if(reactiveCoverage_&&reactiveCoverage_->frame!=key_)reactiveCoverage_.reset();
                    if(postExecution_&&!postExecution_->matches(key_))postExecution_.reset();
                    original_=std::move(pixels);
                } else if (std::chrono::steady_clock::now()-requested_>std::chrono::seconds(5)) {
                    refuse("frame capture never completed within 5 s (backend did not deliver the readback)");
                    leave();return false;
                }
            } else if (std::chrono::steady_clock::now()-awaitStarted_>std::chrono::seconds(10)) {
                // No capture could even be scheduled (game frame not reached, clip readback stuck).
                refuse(clipShot_?"no frame capture scheduled in 10 s: clip readback still pending"
                                :"no frame capture scheduled in 10 s: paused game frame never reached afterGameFrame");
                clipShot_.reset();leave();return false;
            }
        }
        if (!gate_.canDraw(epoch_,authority_.paused()) || !texture_.valid()) {
            // AwaitFrame has exactly one game submission. While its readback
            // is pending, no ordinary game frame may run again.
            if(shot_) {gfx::PassDesc p;dev.beginPass(p);dev.endPass();return true;}
            return false;
        }
        if(refreshRequested_)return false;
        // Camera mode: the paused game renders live frames; the bar is drawn after them.
        if(cameraMode_)return false;
#if defined(AIVERSE_BRIDGE_ORIGIN)
        if(clipIndex_<0){
            bridge_.update(key_,authority_.tick());
            // "Next edit" pressed last frame: recapture before anything draws over the old frame.
            if(std::exchange(nextEditRequested_,false)&&nextEdit())return false;
            processPatchAction();
            if(e2e_.on)e2eStep();
        }else bridge_.update({},{});
        if(refreshRequested_)return false;
        if(!gate_.canDraw(epoch_,authority_.paused())||!key_.valid())return false;   // a new frame is being captured
#endif
        pollRefresh(dev);
        if(clipSelect_){selectClipFrame(dev,*clipSelect_);clipSelect_.reset();}
        if(opaqueReadback_&&opaqueReadback_->ready()) {
            // Ownership belongs to the live paused frame even while a clip frame is shown.
            if(clipIndex_<0) {
                if(auto map=opaqueReadback_->take(key_))acceptPixelOwnership(std::move(*map));
            } else if(auto map=opaqueReadback_->take(liveKey_);map&&markup::validPixelOwnership(*map,liveKey_))
                pixelOwnership_=std::move(*map);
            opaqueReadback_.reset();
        } else if(opaqueReadback_&&std::chrono::steady_clock::now()-requested_>std::chrono::seconds(5)) {
            // Callback owns its result; dropping the UI reference never frees an in-flight texture.
            opaqueReadback_.reset();
        }
        layer_.newFrame(dt);
        draw();
        gfx::PassDesc pass;
        pass.clearColor[0]=.08f;pass.clearColor[1]=.08f;pass.clearColor[2]=.09f;
        dev.beginPass(pass);layer_.render();dev.endPass();
        return true;
    }

    // Schedule once after the paused game's ordinary render pass. Never
    // capture the MARKUP UI itself. Tagged serial is required.
    void afterGameFrame(gfx::Device& dev) {
        if(clipShot_)clipSubmissions_.remember(dev.frameSerial(),authority_.tick?authority_.tick():std::nullopt,clipNow());
        if (!gate_.blocksGameplayInput()) {
            if (touchButtonVisible()) drawTouchButton(dev);
            requestClipFrame(dev);
            return;
        }
        if (cameraMode_) {
            if (gate_.canDraw(epoch_,authority_.paused())) drawCameraBar(dev);
            return;
        }
        if (gate_.phase()!=markup::PauseGate::Phase::AwaitFrame || shot_ || clipShot_ ||
            !authority_.paused()) return;
        tick_=authority_.tick();
        perf_=authority_.perfSnapshot?authority_.perfSnapshot():std::nullopt;
        if(perf_) {
            perf_->serial=dev.frameSerial();
            perf_->backend=dev.info().backend==gfx::Backend::Metal?"Metal":dev.info().backend==gfx::Backend::Vulkan?"Vulkan":"other";
            perfWaitStarted_=std::chrono::steady_clock::now();
        }
        causesView_={};
        reproPoint_=authority_.reproPoint?authority_.reproPoint():std::nullopt;
        sceneContext_=authority_.takeSceneContext ? authority_.takeSceneContext() : std::nullopt;
        opaqueReadback_=authority_.takeOpaqueContext ? authority_.takeOpaqueContext() : nullptr;
        uiCoverage_=authority_.takeUiCoverage?authority_.takeUiCoverage():std::nullopt;
        reactiveCoverage_=authority_.takeReactiveCoverage?authority_.takeReactiveCoverage():nullptr;
        postExecution_=authority_.takePostExecution?authority_.takePostExecution():std::nullopt;
        mapIndex_=authority_.mapIndex ? authority_.mapIndex() : std::nullopt;
        auto shot=std::make_shared<Shot>();shot_=shot;
        requested_=std::chrono::steady_clock::now();++captureAttempts_;
        const auto epoch=epoch_;
        const auto expected=dev.frameSerial();
        dev.captureNextFrameTagged([shot,epoch,expected](std::uint64_t serial,int w,int h,
                                             std::vector<std::uint8_t> rgba) {
            std::lock_guard lock(shot->mutex);
            if (w>0 && h>0 && w<=4096 && h<=4096 && serial && (!expected||serial==expected) &&
                rgba.size()==std::size_t(w)*std::size_t(h)*4) {
                shot->frame={epoch,serial,std::uint32_t(w),std::uint32_t(h)};
                shot->pixels=std::move(rgba);
            } else {
                // What the backend actually delivered (the refusal below only sees an empty frame).
                std::fprintf(stderr,"[markup] backend capture rejected: serial %llu, %dx%d, %zu bytes\n",
                             (unsigned long long)serial,w,h,rgba.size());
            }
            shot->done=true;
        });
    }

     void shutdown(gfx::Device& dev) {
        shortcuts_.reset();
        applyDrawing(drawing_.clear());
        shot_.reset();gate_.runtimeReplaced();session_.invalidate();pixelOwnership_.reset();opaqueReadback_.reset();uiCoverage_.reset();reactiveCoverage_.reset();postExecution_.reset();
#if defined(AIVERSE_BRIDGE_ORIGIN)
        patchSession_.ownerResetConfirmed();patchSessionOpen_=false;
        bridge_.disconnect();pairingCode_.fill(0);
#endif
        if (dev.waitIdle()) {
            if (texture_.valid()) dev.destroyTexture(texture_);
            if (previewTexture_.valid()) dev.destroyTexture(previewTexture_);
            if (liveTexture_.valid()) dev.destroyTexture(liveTexture_);
            if (layerCreated_) layer_.shutdown();
        }
        texture_={};previewTexture_={};liveTexture_={};refreshShot_.reset();
        clipShot_.reset();clip_.clear();clipOn_=false;clipClearPending_=false;
        clipIndex_=-1;clipSelect_.reset();clipPerf_={};
        std::vector<std::uint8_t>().swap(original_);std::vector<std::uint8_t>().swap(liveOriginal_);
        initialized_=false;layerCreated_=false;
    }

private:
    // Separate local InputFlow profile: canonical JSON schema and stable mapping IDs.
    // Read once after platform initialization; malformed or foreign mappings keep defaults.
    void loadShortcutProfile(){
        if(shortcutProfileLoaded_)return;
        const auto root=platform::userDataDir();
        if(root.empty())return;
        shortcutProfileLoaded_=true;
        const auto path=std::filesystem::path(root)/"markup-input-profile.json";
        std::error_code ec;
        const auto size=std::filesystem::file_size(path,ec);
        if(ec||size>65536)return;
        platform::enhanced_config::Profile profile;
        if(!platform::enhanced_config::loadProfileFile(path,profile))return;
        auto keys=MarkupShortcutInput::defaults;
        std::array<bool,3> seen{};
        for(const auto& binding:profile.rebindings){
            bool found=false;
            for(std::size_t i=0;i<keys.size();++i){
                if(binding.context!=MarkupShortcutInput::contexts[i]||binding.mappingId!=MarkupShortcutInput::ids[i])continue;
                if(seen[i]||binding.control.device!=mfi::Device::Keyboard||binding.control.deviceIndex!=0)return;
                keys[i]=platform::Key(binding.control.code);seen[i]=true;found=true;break;
            }
            if(!found)return;
        }
        (void)shortcuts_.configure(keys);
    }
    void applyDrawing(const std::optional<MarkupDrawingInput::Gesture>& gesture){
        if(!gesture)return;
        using Phase=MarkupDrawingInput::Phase;
        const auto& g=*gesture;
        if(cameraMode_) {
            // One-finger / left drag moves the live camera; screen = normalized point x display.
            const ImVec2 at(float(cameraRect_.x+g.point.x*cameraRect_.width),float(cameraRect_.y+g.point.y*cameraRect_.height));
            if(g.phase==Phase::Begin)cameraDrag_=at;
            else if(g.phase==Phase::Move&&cameraDrag_) {
                if(authority_.cameraNavigate)(void)authority_.cameraNavigate(at.x-cameraDrag_->x,at.y-cameraDrag_->y,1.f,at.x,at.y);
                cameraDrag_=at;
            } else cameraDrag_.reset();
            return;
        }
        if(g.phase==Phase::Cancel){
            session_.cancelStroke(g.frame);redactStart_.reset();redactEnd_.reset();return;
        }
        if(g.frame!=key_||showPreview_||!gate_.blocksGameplayInput()||!session_.matches(g.frame))return;
        if(g.phase==Phase::Begin){
            if(redactMode_){redactStart_=g.point;redactEnd_=g.point;}
            else (void)session_.beginStroke(key_,tool_,g.point);
        }else if(g.phase==Phase::Move){
            if(redactStart_)redactEnd_=g.point;
            else (void)session_.appendPoint(key_,g.point);
        }else if(g.phase==Phase::End){
            if(redactStart_){
                if(!redactions_.addRect({*redactStart_,g.point}))status_="Redaction refused (empty or too many regions).";
                redactStart_.reset();redactEnd_.reset();
            }else{
                (void)session_.appendPoint(key_,g.point);(void)session_.finishStroke(key_);
            }
        }
    }
    struct ContextScope {
        ImGuiContext* previous=ImGui::GetCurrentContext();
        ~ContextScope() {ImGui::SetCurrentContext(previous);}
    };
    bool ensureLayer(gfx::Device& dev) {
        if (!layerCreated_) {layerCreated_=true;initialized_=layer_.init(dev);}
        return initialized_;
    }
    bool touchButtonVisible() const {
        return platform::isTouchDevice() && authority_.controllable &&
            authority_.controllable() && !std::getenv("AIVERSE_SCREENSHOT") &&
            !std::getenv("AIVERSE_EXIT_AFTER_FRAMES");
    }
    static markup::ViewRect touchButtonRect() {
        // Right edge, a little above the middle: clear of the game's top HUD (menu buttons).
        const auto insets=platform::safeAreaInsets();
        const float d=48.f,top=insets.top,bottom=platform::windowHeight()-insets.bottom;
        return {std::max(0.f,platform::windowWidth()-insets.right-d-10.f),
                std::max(top+8.f,top+(bottom-top)*.42f-d*.5f),d,d};
    }
    static bool containsTouchButton(float x,float y) {
        return markup::imagePoint(touchButtonRect(),x,y).has_value();
    }
    void drawTouchButton(gfx::Device& dev) {
        ContextScope scope;
        if (!ensureLayer(dev)) return;
        layer_.newFrame(1./60.);
        const auto r=touchButtonRect();
        const ImVec2 a(float(r.x),float(r.y)),b(float(r.x+r.width),float(r.y+r.height));
        auto* dl=ImGui::GetForegroundDrawList();
        // Translucent round glass button with a pencil (Debug only); the game stays visible beneath it.
        const ImVec2 m((a.x+b.x)*.5f,(a.y+b.y)*.5f);
        const float R=float(r.width)*.5f,k=R*.56f;
        dl->AddCircleFilled(m,R,IM_COL32(18,20,27,92),48);
        dl->AddCircle(m,R-.5f,IM_COL32(255,255,255,46),48,1.f);
        // Pencil, tip down-left: body, accent band, tip.
        const ImVec2 u(.7071f,-.7071f),n(.7071f,.7071f);   // along the pencil / across it
        const float w=k*.36f;
        const auto at=[&](float along,float across){return ImVec2(m.x+u.x*along+n.x*across,m.y+u.y*along+n.y*across);};
        const ImU32 body=IM_COL32(255,255,255,200),accent=IM_COL32(254,111,3,215);
        dl->AddQuadFilled(at(-k*.45f,-w),at(k*.85f,-w),at(k*.85f,w),at(-k*.45f,w),body);
        dl->AddQuadFilled(at(k*.85f,-w),at(k*1.15f,-w),at(k*1.15f,w),at(k*.85f,w),accent);
        dl->AddTriangleFilled(at(-k*.45f,-w),at(-k*.45f,w),at(-k*1.15f,0),body);
        gfx::PassDesc pass;pass.clearColorEnabled=false;pass.clearDepthEnabled=false;
        dev.beginPass(pass);layer_.render();dev.endPass();
    }
    struct Shot {
        std::mutex mutex;
        bool done=false;
        markup::FrameKey frame;
        std::vector<std::uint8_t> pixels;
    };
    // Every refusal on the enter/capture path is printed (stderr reaches logcat on Android) and kept for E2E reports.
    void refuse(const char* why) {
        if(lastRefusal_!=why)std::fprintf(stderr,"[markup] %s\n",why);
        lastRefusal_=why;
    }
    void armCapture() {captureAttempts_=0;awaitStarted_=std::chrono::steady_clock::now();}
    std::string refusalOrNone() const {return lastRefusal_.empty()?std::string("none logged"):lastRefusal_;}
    static constexpr int kCaptureAttempts=3;
    int captureAttempts_=0;
    std::chrono::steady_clock::time_point awaitStarted_{};
    std::string lastRefusal_;
    void enter() {
        lastRefusal_.clear();
        // Do not compete for the single readback slot with screenshot harnesses.
        if (texture_.valid()||previewTexture_.valid()||liveTexture_.valid()) {
            cleanupPending_=true;
            refuse("previous MARKUP textures not retired yet; press again after the next frame");return;
        }
        if (std::getenv("AIVERSE_SCREENSHOT")) {refuse("disabled: AIVERSE_SCREENSHOT is set");return;}
        if (std::getenv("AIVERSE_EXIT_AFTER_FRAMES")) {refuse("disabled: AIVERSE_EXIT_AFTER_FRAMES is set");return;}
        if (!authority_.controllable || !authority_.controllable()) {
            refuse("game not controllable (loading, menu, replay, city or a network match without MARKUP pause)");return;
        }
        ++epoch_;
        auto action=gate_.enter(epoch_,true,authority_.paused());
        if (action==markup::PauseGate::Action::Rejected) {
            char why[96];std::snprintf(why,sizeof why,"pause gate busy (phase %d)",int(gate_.phase()));
            refuse(why);return;
        }
        armCapture();
        std::fprintf(stderr,"[markup] entering: epoch %llu, %s\n",(unsigned long long)epoch_,
                     action==markup::PauseGate::Action::Pause?"pausing the game":"game already paused");
        if (action==markup::PauseGate::Action::Pause) {
            if (!authority_.setPaused(true)) {refuse("the game refused the pause (setPaused failed)");gate_.pauseRejected(epoch_);return;}
            if (!authority_.paused()&&pauseAsync_&&pauseAsync_()) {
                // Every player's match runs on to the server's stop tick; frame() finishes entering.
                pauseWaitStarted_=std::chrono::steady_clock::now();pauseWaiting_=true;
                authority_.clearInput();
                return;
            }
            if (gate_.pauseConfirmed(epoch_,authority_.paused())!=markup::PauseGate::Action::Capture) {
                refuse("pause requested but the game did not report paused");
                authority_.setPaused(false);gate_.runtimeReplaced();return;
            }
        }
        armCapture();
        finishEnter();
    }
    // Waiting for an asynchronous (network) pause: false while the game keeps rendering normally.
    void pollPauseWait() {
        if(!pauseWaiting_)return;
        if(authority_.controllable()&&authority_.paused()) {
            pauseWaiting_=false;
            if(gate_.pauseConfirmed(epoch_,true)!=markup::PauseGate::Action::Capture){
                refuse("network pause reached but the pause gate refused it");
                authority_.setPaused(false);gate_.runtimeReplaced();return;
            }
            armCapture();
            finishEnter();
            return;
        }
        if(!authority_.controllable()){refuse("network pause cancelled: game no longer controllable");cancelPauseWait();}
        else if(std::chrono::steady_clock::now()-pauseWaitStarted_>std::chrono::seconds(10)){
            refuse("network pause cancelled: the server stop tick was not reached in 10 s");cancelPauseWait();
        }
    }
    void cancelPauseWait() {
        pauseWaiting_=false;
        authority_.setPaused(false);
        if(!gate_.pauseRejected(epoch_))gate_.runtimeReplaced();
        if(authority_.restoreInput)authority_.restoreInput();
    }
    void finishEnter() {
        focused_=true;
        applyDrawing(drawing_.clear());
        authority_.clearInput();
        platform::setPointerLock(false);
        comment_.fill(0);status_.clear();key_={};
#if defined(AIVERSE_BRIDGE_ORIGIN)
        pairingCode_.fill(0);
#endif
        tool_=markup::Tool::Pen;
    }
    void leave() {
        if (!gate_.blocksGameplayInput()) return;
        if (pauseWaiting_) {refuse("closed while waiting for the network pause");cancelPauseWait();return;}   // closed before every player reached the stop tick
#if defined(AIVERSE_BRIDGE_ORIGIN)
        if(!patchSession_.resumeAllowed()||patchAction_!=PatchAction::None) {
            status_="Resolve the LivePatch preview before resuming.";
            refuse(status_.c_str());return;
        }
        if(patchSessionOpen_) {
            if(patchSession_.close(patchBarrier())!=livepatch::Result::Ok) {
                status_="LivePatch scope changed; recovery required.";refuse(status_.c_str());return;
            }
            patchSessionOpen_=false;patchUsed_=false;
        }
#endif
        if((authority_.presentationFault&&authority_.presentationFault()) ||
           (authority_.resumeAllowed&&!authority_.resumeAllowed())) {
            status_="Resume blocked: complete recovery or resolve LivePatch transaction.";
            refuse(status_.c_str());return;
        }
        std::fprintf(stderr,"[markup] leaving: epoch %llu, phase %d%s%s\n",(unsigned long long)epoch_,int(gate_.phase()),
                     lastRefusal_.empty()?"":", after: ",lastRefusal_.c_str());
        // The camera goes back to where it was before MARKUP, then the match resumes.
        if (cameraHome_) {(void)cameraHome_();cameraHome_={};}
        cameraBack_={};cameraMode_=false;cameraDrag_.reset();
        const auto action=gate_.leave(epoch_,authority_.paused());
        if (action==markup::PauseGate::Action::Resume) {
            if (!authority_.setPaused(false) || !gate_.resumeConfirmed(epoch_,authority_.paused())) {
                // Do not silently resume another authority or claim success.
                gate_.runtimeReplaced();
            }
        } else if (action==markup::PauseGate::Action::Rejected) gate_.runtimeReplaced();
        if (textInput_) {platform::stopTextInput();textInput_=false;}
#if defined(AIVERSE_BRIDGE_ORIGIN)
        pairingCode_.fill(0);
#endif
        authority_.clearInput();
        if (focused_ && authority_.restoreInput) authority_.restoreInput();
        applyDrawing(drawing_.clear());
        shot_.reset();session_.invalidate();key_={};cleanupPending_=true;
        std::vector<std::uint8_t>().swap(original_);
        sceneContext_.reset();pixelOwnership_.reset();opaqueReadback_.reset();uiCoverage_.reset();reactiveCoverage_.reset();postExecution_.reset();reproPoint_.reset();includeRepro_=false;perf_.reset();
        clipIndex_=-1;clipSelect_.reset();liveKey_={};std::vector<std::uint8_t>().swap(liveOriginal_);liveTick_.reset();
        if(clipClearPending_){clip_.clear();clipClearPending_=false;}
        redactions_.clear();redactStart_.reset();redactMode_=false;scrubTerms_.fill(0);
        refreshRequested_=false;refreshShot_.reset();previewKey_={};showPreview_=false;
#if defined(AIVERSE_BRIDGE_ORIGIN)
        bridge_.forgetFrame();
        // An unstaged developer draft belongs to this frozen frame only.
        if(localProposal_&&patchSession_.phase()==livepatch::Phase::Idle){
            (void)history_.outcome(localProposal_->envelope.patchId,markup::EditOutcome::Rejected);localProposal_.reset();
        }
        editTarget_.clear();fieldEdits_.clear();editSchema_.reset();editRemove_=false;editsThisPause_=0;nextEditRequested_=false;
#endif
    }
#if defined(AIVERSE_BRIDGE_ORIGIN)
    enum class PatchAction {None,Preview,PreviewLocal,Accept,Rollback,Reject,CancelPreparation,Relaunch};
    // Stage 36: a receipt names the owner's choice when the proposal offered options.
    std::string previewOption() const {return bridge_.offers("preview")?std::string("preview"):std::string();}
    livepatch::Barrier patchBarrier() const {
        return {bridge_.scope(epoch_),tick_.value_or(0),
            authority_.controllable&&authority_.controllable(),
            authority_.paused&&authority_.paused(),
            key_.valid()&&tick_&&authority_.tick()==tick_&&
                gate_.canDraw(epoch_,true)&&authority_.canRefreshPresentation&&
                authority_.canRefreshPresentation()};
    }
    // Developer edits authored on the device: same Session, owner adapter and
    // paused preview -> accept/rollback flow as agent proposals. The local
    // verifier authenticates exactly the envelope and bytes this UI built on
    // an explicit button press; nothing is fetched or executed from text.
    using LocalProposal=livepatch::LocalProposal;
    using LocalVerifier=livepatch::LocalVerifier;
    static markup::EditDomain domainOf(livepatch::Kind k) noexcept {
        switch(k){
        case livepatch::Kind::Object:return markup::EditDomain::Object;
        case livepatch::Kind::Model:case livepatch::Kind::Sound:case livepatch::Kind::Texture:return markup::EditDomain::Asset;
        case livepatch::Kind::Ui:return markup::EditDomain::UiScript;
        case livepatch::Kind::Logic:return markup::EditDomain::Logic;
        default:return markup::EditDomain::Appearance;
        }
    }
    void rememberAgentProposal() {
        const auto* env=bridge_.proposalEnvelope();
        if(!env||history_.find(env->patchId))return;
        markup::HistoryEntry e;
        e.id=env->patchId;e.author=markup::EditAuthor::Agent;e.domain=domainOf(env->kind);
        e.target=env->target;e.summary=bridge_.proposalDescription().substr(0,markup::EditHistory::MaxText);
        e.tick=env->tick;
        if(e.domain==markup::EditDomain::Logic) {
            if(bridge_.offers("preview"))e.options|=std::uint8_t(markup::LogicOption::LuaPreviewNow);
            if(bridge_.offers("relaunch"))e.options|=std::uint8_t(markup::LogicOption::RebuildSameTick);
        }
        (void)history_.add(std::move(e));
    }
    bool localProposal(const std::string& id) const noexcept {
        return localProposal_&&localProposal_->envelope.patchId==id;
    }
    // Terminal result: agent receipts and eligible developer-authored edits
    // join the bridge history; local outcomes do not depend on HTTPS success.
    void resolveProposal(const std::string& id,const char* status) {
        using O=markup::EditOutcome;
        const std::string st=status;
        const auto outcome=st=="accepted"?O::Accepted:st=="rolled_back"?O::RolledBack:
            st=="rejected"?O::Rejected:O::Failed;
        (void)history_.outcome(id,outcome);
        if(localProposal(id)) {
            if(st!="rejected")(void)bridge_.recordLocalPatch(localProposal_->envelope,localProposal_->payload,st);
            localProposal_.reset();
        }
        else bridge_.finishProposal(id,status,st=="rejected"?std::string():previewOption());   // Stage 36 option
    }
    bool makeLocalProposal(std::string target,const std::string& payload,std::string summary) {
        if(clipIndex_>=0||!tick_||payload.empty())return false;
        auto proposal=livepatch::createLocalProposal(bridge_.scope(epoch_),0,*tick_,
            livepatch::Kind::Object,std::move(target),payload,std::move(summary));
        if(!proposal)return false;
        auto& p=*proposal;
        markup::HistoryEntry e;
        e.id=p.envelope.patchId;e.author=markup::EditAuthor::Developer;e.domain=markup::EditDomain::Object;
        e.target=p.envelope.target;e.summary=p.summary.substr(0,markup::EditHistory::MaxText);e.tick=*tick_;
        if(!history_.add(std::move(e)))return false;
        localProposal_=std::move(p);
        return true;
    }
    // Generational ECS owner under the last completed mark: certified GPU
    // pixel ownership first, otherwise the first projected candidate.
#endif
    bool markedUiOverlap() const {
        const auto& strokes=session_.strokes();
        return uiCoverage_&&!strokes.empty()&&uiCoverage_->possibleOverlap(key_,strokes.back()).value_or(false);
    }
    std::optional<markup::ReproSelection> markedEntity() const {
        const auto& strokes=session_.strokes();
        if(strokes.empty())return {};
        const auto& s=strokes.back();
        // Never silently select a potentially UI-covered opaque/projected entity.
        if(markedUiOverlap())return {};
        if(pixelOwnership_) {
            std::uint64_t budget=64000000;
            if(auto r=markup::inspectPixelRegion(*pixelOwnership_,key_,s,budget);r&&!r->hits.empty())
                return markup::ReproSelection{r->hits.front().owner.entity,false};
        }
        if(sceneContext_&&markup::validSceneContext(*sceneContext_,key_))
            if(auto b=markup::bounds(s))
                for(const auto& c:sceneContext_->candidates)
                    if(c.screen.x>=b->left&&c.screen.x<=b->right&&c.screen.y>=b->top&&c.screen.y<=b->bottom)
                        return markup::ReproSelection{c.entity,true};
        return {};
    }
#if defined(AIVERSE_BRIDGE_ORIGIN)
    void finishPreviewAttempt(livepatch::Result r,const std::string& id,const livepatch::Barrier& barrier) {
        using R=livepatch::Result;
        if(r==R::Preparing) {
            status_="Preparing resource or compiling shader pipelines; original appearance retained.";
        } else if(r==R::Ok) {
            (void)history_.outcome(id,markup::EditOutcome::Previewing);
            patchPreviewCaptured_=false;showPreview_=false;patchUsed_=true;
            refreshRequested_=true;status_="Patch preview published; capturing paused frame.";
        } else if(r==R::PublishFailed||r==R::PrepareFailed) {
            resolveProposal(id,"failed");patchUsed_=true;
            status_="Patch preparation/publication refused; original retained.";
        } else {
            if(patchSession_.phase()==livepatch::Phase::Staged)
                (void)patchSession_.discard(barrier,id);
            if(localProposal(id)){(void)history_.outcome(id,markup::EditOutcome::Failed);localProposal_.reset();}
            status_="LivePatch publication refused or unresolved.";
        }
    }
    void processPatchAction() {
        using R=livepatch::Result;
        const auto action=std::exchange(patchAction_,PatchAction::None);
        // Only this pre-render owner hook can mutate the appearance.
        const auto barrier=patchBarrier();
        if(action==PatchAction::None) {
            if(patchSession_.phase()==livepatch::Phase::Staged&&patchSession_.staged()) {
                const auto id=patchSession_.staged()->patchId;
                const auto r=patchSession_.preview(barrier,id);
                finishPreviewAttempt(r,id,barrier);
            }
            return;
        }
        if(action==PatchAction::CancelPreparation) {
            if(patchSession_.discard(barrier,patchActionId_)==R::Ok) {
                resolveProposal(patchActionId_,"rejected");patchUsed_=true;
                status_="Patch preparation cancelled; original retained.";
            } else status_="Preparation cancellation refused.";
            return;
        }
        if(action==PatchAction::Preview) {
            if(patchUsed_||refreshShot_||refreshRequested_||!bridge_.proposalReady()||bridge_.proposalId()!=patchActionId_||
               !authority_.materialAdapter||!barrier.ownerSafePoint){
                status_="Preview refused: current paused owner unavailable.";return;
            }
            const auto kind=bridge_.proposalKind();
            auto adapter=kind?authority_.materialAdapter(*kind):nullptr;
            if(!adapter){status_="LivePatch owner busy or unavailable for this kind.";return;}
            if(!patchSessionOpen_) {
                if(patchSession_.open(barrier)!=R::Ok){status_="LivePatch scope refused.";return;}
                patchSessionOpen_=true;
            }
            const auto stage=bridge_.stageProposal(patchSession_,barrier,*adapter);
            if(stage!=R::Ok){status_="Patch refused (unsupported, expired or stale revision).";return;}
            rememberAgentProposal();
            if(bridge_.offers("preview"))(void)history_.choose(patchActionId_,markup::LogicOption::LuaPreviewNow);
            const auto r=patchSession_.preview(barrier,patchActionId_);
            finishPreviewAttempt(r,patchActionId_,barrier);
            return;
        }
        if(action==PatchAction::PreviewLocal) {
            if(patchUsed_||refreshShot_||refreshRequested_||!localProposal(patchActionId_)||
               !authority_.materialAdapter||!barrier.ownerSafePoint||
               localProposal_->envelope.tick!=barrier.tick||localProposal_->envelope.scope!=barrier.scope) {
                status_="Edit preview refused: current paused owner unavailable.";return;
            }
            auto adapter=authority_.materialAdapter(livepatch::Kind::Object);
            if(!adapter){status_="Object edit owner unavailable (hosted, playback or busy).";return;}
            if(!patchSessionOpen_) {
                if(patchSession_.open(barrier)!=R::Ok){status_="LivePatch scope refused.";return;}
                patchSessionOpen_=true;
            }
            LocalVerifier verifier(*localProposal_);
            const auto stage=patchSession_.stage(barrier,localProposal_->envelope,localProposal_->payload,verifier,*adapter);
            if(stage!=R::Ok) {
                (void)history_.outcome(patchActionId_,markup::EditOutcome::Failed);localProposal_.reset();
                status_="Edit refused by the owner (unknown field, stale entity or not editable).";return;
            }
            const auto r=patchSession_.preview(barrier,patchActionId_);
            finishPreviewAttempt(r,patchActionId_,barrier);
            return;
        }
        if(action==PatchAction::Relaunch) {
            // Rebuild and check from the same tick: nothing is staged or applied in this build.
            if(patchUsed_||patchSession_.phase()!=livepatch::Phase::Idle||!bridge_.proposalReady()||
               bridge_.proposalId()!=patchActionId_||!bridge_.offers("relaunch")||!authority_.relaunchBundle||
               !barrier.ownerSafePoint||!bridge_.proposalEnvelope()||!bridge_.proposalPayload()) {
                status_="Relaunch refused: paused owner or proposal unavailable.";return;
            }
            std::string why;
            const auto bundle=authority_.relaunchBundle(*bridge_.proposalEnvelope(),*bridge_.proposalPayload(),why);
            if(!bundle){status_="Relaunch bundle refused: "+why;return;}
            if(!bridge_.uploadRelaunch(*bundle)){status_="Relaunch upload refused (size or bridge busy).";return;}
            rememberAgentProposal();
            (void)history_.choose(patchActionId_,markup::LogicOption::RebuildSameTick);
            (void)history_.outcome(patchActionId_,markup::EditOutcome::RelaunchRequested);
            patchUsed_=true;status_="Uploading relaunch bundle...";
            return;
        }
        if(action==PatchAction::Reject) {
            if(patchSession_.phase()==livepatch::Phase::Idle&&bridge_.proposalId()==patchActionId_) {
                rememberAgentProposal();
                resolveProposal(patchActionId_,"rejected");status_="Proposal rejected.";
            }
            return;
        }
        if(!patchSession_.staged()||patchSession_.staged()->patchId!=patchActionId_)return;
        if(action==PatchAction::Accept) {
            if(!patchPreviewCaptured_||refreshShot_||refreshRequested_) {
                status_="Wait for a verified corrected frame before accepting.";return;
            }
            if(patchSession_.accept(barrier,patchActionId_)==R::Ok) {
                const bool local=localProposal(patchActionId_);
                resolveProposal(patchActionId_,"accepted");
                status_=local?"Edit accepted in running build (recorded in the replay at this tick).":"Patch accepted in running build.";
                if(patchAccepted_)patchAccepted_();   // network match: the edit goes to every player (Stage 50)
            } else status_="Accept refused; preview retained.";
        } else if(action==PatchAction::Rollback) {
            if(patchSession_.rollback(barrier,patchActionId_)==R::Ok) {
                resolveProposal(patchActionId_,"rolled_back");
                patchPreviewCaptured_=false;showPreview_=false;
                refreshRequested_=true;status_="Original appearance restored; refreshing frame.";
            } else status_="Rollback refused; resume blocked.";
        }
    }
#endif
    void pollRefresh(gfx::Device& dev) {
        if(!refreshShot_)return;
        markup::FrameKey ready;std::vector<std::uint8_t> pixels;bool done=false;
        {
            std::lock_guard lock(refreshShot_->mutex);
            done=refreshShot_->done;ready=refreshShot_->frame;
            if(done)pixels=std::move(refreshShot_->pixels);
        }
        if(!done) {
            if(std::chrono::steady_clock::now()-refreshStarted_>std::chrono::seconds(5)){
                refreshShot_.reset();status_="Refresh capture timed out; original retained.";
            }
            return;
        }
        refreshShot_.reset();
        if(!livepatch::matchesPausedRefresh(key_,ready,tick_,authority_.tick())||
           pixels.size()!=std::size_t(ready.width)*ready.height*4) {
            status_="Refresh frame rejected; original retained.";return;
        }
        if(previewTexture_.valid()&&!dev.waitForResourceIdle()) {
            status_="Preview texture retirement unavailable.";return;
        }
        for(std::size_t i=3;i<pixels.size();i+=4)pixels[i]=255;
        gfx::TextureDesc d;
        d.width=int(ready.width);d.height=int(ready.height);d.data=pixels.data();
        d.label="MARKUP refreshed paused frame";
        auto next=dev.createTexture(d);
        if(!next.valid()) {status_="Refresh texture failed; original retained.";return;}
        if(previewTexture_.valid())dev.destroyTexture(previewTexture_);
        previewTexture_=next;previewKey_=ready;showPreview_=true;
#if defined(AIVERSE_BRIDGE_ORIGIN)
        if(patchSession_.phase()==livepatch::Phase::Preview)patchPreviewCaptured_=true;
#endif
        status_="Refreshed presentation at unchanged simulation tick.";
    }
    std::optional<std::string> taskText(const markup::Annotation& a) const {
#if defined(AIVERSE_BRIDGE_ORIGIN)
        auto text=markup::agentClipboardText(a,{key_,tick_,AIVERSE_BRIDGE_BUILD,mapIndex_,sceneContext_?&*sceneContext_:nullptr});
#else
        auto text=markup::agentClipboardText(a,{key_,tick_,{},mapIndex_,sceneContext_?&*sceneContext_:nullptr});
#endif
        if(text && pixelOwnership_) {
            if(auto report=markup::pixelOwnershipReport(a,*pixelOwnership_)) {
                *text+="\nOpaque replay checked against main depth; transparency, HUD and equal-depth ownership are not certified.\n";
                *text+=*report;
            }
        }
        if(text&&uiCoverage_)if(auto report=markup::uiCoverageReport(a,*uiCoverage_))*text+=*report;
        if(text) {
            const auto report=reactiveCoverage_?markup::reactiveCoverageReport(a,*reactiveCoverage_):std::nullopt;
            if(report)*text+=*report;
            else *text+="\nPRISMA motion-reactive evidence unavailable for this frame.\n";
            const auto post=postExecution_?markup::postExecutionReport(a.frame,*postExecution_):std::nullopt;
            if(post)*text+=*post;
            else *text+="\nPRISMA execution report unavailable for this frame.\n";
        }
#if defined(AIVERSE_BRIDGE_ORIGIN)
        if(text&&clipIndex_<0&&authority_.materialContext) {
            *text+=authority_.materialContext(a,sceneContext_?&*sceneContext_:nullptr);
            *text+="\nSupported live correction: Material; target material:TYPE:CHOICE:INDEX; payload UTF-8 JSON with exact publication/version strings, baseColor (linear RGB), roughness and metallic in [0,1]. Shared appearance, not a per-entity edit.\n";
            *text+="Supported texture correction: Texture; same material target; payload {publication,version,graph}. Texture Graph v1, size <=512, <=32 procedural nodes, outputs color, normal, metallicRoughness, ao, emissive. No external files or custom kernels. CPU/GPU Auto; supported procedural graphs can use CPU generation when resident GPU compute is unavailable.\n";
            *text+="Ready-made textures: Kind Texture, same target and exact publication/version; LPIMG1 binary packet via tools/agent_bridge/pack_texture.py, outer payload_base64. Opaque PBR only; PNG (JPEG for color/emissive), equal square 8..1024, 8 MiB encoded and 4 Mi texels aggregate. See docs/livepatch.md.\n";
            *text+="ShaderGraph correction: Kind ShaderGraph; same material target and exact publication/version; payload {publication,version,graph}; material-domain Shader Graph v1, <=48 nodes, <=4 base texture samples, fragment outputs color, roughness, metallic, occlusion, emission, normal. Existing opaque PBR or compatible graph only; no external texture dependencies or vertex outputs. Custom code: node {\"op\":\"expression\",\"inputs\":[up to 4 node ids],\"expr\":\"...\"} with inputs a b c d, pi, time, + - * /, swizzles .x/.rgba, functions sin cos tan abs sign floor ceil fract sqrt exp exp2 log log2 normalize saturate length dot min max step pow mod atan2 mix clamp smoothstep vec4(); compiled for every backend. See docs/livepatch.md.\n";
            *text+="PRISMA correction: Kind PresentationSettings; target prisma:PUBLICATION from current primary-camera encoded effects. Exact JSON {publication,version,effect,values}; values is a nonempty partial map of absolute catalog numeric/RGB fields from that effect. Enable/disable/add/remove go through prisma-stack, not here; no HDR mode, resource paths, history, shader graph or camera edits. Zero AO/SSR intensity not accepted in this stage. Exposure is colorGrade exposure in stops, not automatic metering. Preview requires that the edited pass encodes.\n";
            *text+="PRISMA stack: Kind PresentationSettings, prisma-stack:PUBLICATION, exact JSON {publication,version,effects}. effects maps a catalog effect id to true (enable; add with defaults when absent), false (disable, stays in the stack), null (remove) or an object of values (add or replace, strict catalog parse). Only ids from 'PRISMA effects that can be added' may be added; the post graph, external upscaler and ray-traced reflections can only be disabled/removed. Order is the fixed physical pipeline order; for a custom order replace the frame compositor through prisma-graph. Preview verifies a rendered frame of this view with the new stack; per-effect encoded tells whether each pass actually ran.\n";
            *text+="PRISMA HDR output: Kind PresentationSettings, prisma-output:PUBLICATION, exact JSON {publication,version,values}. Partial values: toneMapping boolean (existing ACES-like operator), manualExposure boolean and manualEV [-12,12] stops only when manualAvailable=true. manualEV requires effective manual mode. Requires encoded HDR composite and exposure pass if edited.\n";
            *text+="PRISMA post graph: Kind PresentationSettings, prisma-graph:PUBLICATION, exact JSON {publication,version,shaderGraph} or {publication,version,compositor}, at most 64 KiB. shaderGraph replaces the listed encoded postfx Shader Graph effect (domain postfx, <=64 nodes, <=4 already resident textures, color output); compositor replaces the listed fully encoded frame compositor (existing compositor schema, <=12 passes, only cameraInputs already listed). No adding/removing the compositor (effects: prisma-stack), new texture paths or camera dependencies. Candidate pipelines are built before publish; preview verifies the exact new graph or full compositor pass count encodes.\n";
            *text+="PRISMA HDR format: Kind PresentationSettings, prisma-hdr:PUBLICATION, exact JSON {publication,version,mode}; mode on/off/auto. Only listed compatible fixed-resolution views, alternate color preflight and verified actual format/composite required. HDR-only exposure is omitted in SDR. Resize/quality changes or fallback do not verify; external HDR environment override, temporal/upscale/compositor and unsupported effects excluded.\n";
            *text+="SPECTRAFX correction: Kind Effect; target effect:ID from active CPU billboard list or gpu-effect:PUBLICATION from dedicated GPU/twin or shared GPU source list; JSON {publication,version,tint,size}, exact decimal-string identity, absolute RGBA multipliers [0,1] and size [0.25,4]. Whole eligible effect, render-only, not emission or simulation; shared plain GPU billboard sources supported; graph GPU/CPU-owned procedural, expanded and compatible custom-material sources are listed with sizeFixed=true (size must equal 1, exact particle count unknown). No crystals, trails, lights or meshes. Gas volumes and eligible coupled gas/particle pairs: target volume-effect:PUBLICATION from volume list; same payload, size must equal 1, one optical tint/opacity applied to both contributions of a coupled pair; no grid, particle or coupling changes. Independent volumetric particle graphs: volume-particle-effect:PUBLICATION, same payload, size=1, optical tint/opacity only. See docs/livepatch.md.\n";
            *text+="Emission: Kind Effect, emission-effect:PUBLICATION, exact JSON {publication,version,burstsPerSecond,particleLifetime,particleSpeed}. Absolute rate [0,120], lifetime [.01,60] seconds, speed [0,500]. Future births only; unchanged paused image, no graph/VM replacement or existing particle change.\n";
            *text+="Scheduler spawn: Kind Effect, spawn-effect:PUBLICATION, exact JSON {publication,version,particlesPerSecond,particlesPerMeter,particleLifetime,particleSpeed,spread}. Both rates [0,100000] particles (not bursts), lifetime (0,3600] seconds, speed [0,10000], spread [0,1]. Future births only, same paused-frame rule. Startup burst, seed, caps and current pose unchanged.\n";
            *text+="Program migration: Kind Effect, program-effect:PUBLICATION, exact JSON {publication,version,program}. Program is bounded validated particleProgram v1 Spawn/Update only; cannot introduce parameter lanes. Up to four retained private generations per eligible CPU/GPU-owned source, no raw shader or graph resource paths. ParticleProgram expressions support bounded {curve:[[t,value],...],t:expression} with 2..8 ordered normalized keys; default input ageNormalized. Curves can drive size, velocity components and tint, within GPU VM budgets. New births only; old particles retain old VM. One source appearance applies to all retained generations; each must draw or have a published empty stream before optical preview verification. Paused program-edit image unchanged; rollback before the next normal presentation frame.\n";
            *text+="Graph migration: Kind Effect, graph-effect:PUBLICATION, exact JSON {publication,version,graph,overrides}. Full v1/v2 graph, max 16 KiB plus 4 KiB overrides; GPU-compatible single emitter only; deterministic legacy sizeOverLife/color/drag curves supported without collision or random ranges. Existing names/slots retained, bounds may widen, new declared lanes get defaults; Data Interfaces unchanged. No external resources, collision, volume or unsupported GPU modules. If graphIsBase=true the listed graph is authoring reference; currentProgram is authoritative. New births only; rollback before normal frame.\n";
            *text+="New types from scratch: Kind Logic, target types, exact JSON {\"add\":{\"<new id>\":{<rules type block with its view block: shape or model, scale, materials...>}},\"spawn\":[{\"type\",\"owner\",\"x\",\"z\"}]} (spawn optional, <=16 types, <=64 spawns, <=256 KiB). New ids only, appended after the listed ones; existing types are edited with look:/model:/rules. The match reopens at the same paused tick with the extended rules (state hash checked), then the spawns are recorded as object edits; rollback reopens the previous rules. A new type's model can be uploaded first with Kind Model or reference a project file. See docs/livepatch.md Stage 46.\n";
            *text+="Entity effects: Kind Effect, target fx-entities, exact JSON {version,spectraFx}: version = the listed layer version (decimal string), spectraFx = a docs/spectrafx-entity-effects.md block {entities:{SELECTOR:{attach:[...],on:{...}}}} or null to clear. The layer is read after rules and map: a selector's attach list replaces the inherited one (attach:[] removes), on cues replace or switch off (null). Selectors: *, unit, structure, projectile, type:ID, player:N, weapon:ID, ability:ID. Effect names must resolve to fx/gpu/NAME.gpu.json or fx/NAME.json (upload new files first with Kind Asset). Presentation only; attachments restart quietly (no spawned cues); particles move after Resume.\n";
            *text+="Game logic correction: Kind Logic. Targets: rules (rules tuning JSON), native:ID (module config JSON), lua:ID (the module's Lua twin: payload = the whole native/[MODULE/]ID.twin.lua source, deterministic simulation Lua, or static for the C++ hooks again), code:ID (desktop Debug hot reload only). A lua:ID edit is the preview form and owes a C++ port once accepted: make the same change in the module's C++, record one project patch with that C++ and native/[MODULE/]ID.twin.lua holding exactly the accepted bytes, build, and mark it carried_over with the passing aiverse_headless --lua-twin-parity report of that build (carry_over.py --parity-cmd; Stage 45). On builds that cannot load code offer options preview,relaunch. Effects of logic show after Resume. See docs/livepatch.md Stage 39.\n";
            if(authority_.logicContext)*text+=authority_.logicContext();
            *text+="Look correction: Kind Material, target look:TYPE_ID; payload {\"set\":{KEY:VALUE},\"remove\":[KEY]} over the type view authoring keys shape (built-in procedural shape), scale, color, materials ({\"*\":NAME} or {SLOT:NAME|{...}} with NAME from materials.json), assign (node glob -> material), variant, team, offset, yaw, height, forward, fit, center. Whole type, reloaded through the appearance hot-reload; a failed stage keeps the old look. One object only: target entity-look:INDEX:GEN, payload {type,variant,scale,materials:{SLOT|\"*\":NAME|null}} (NAME from materials.json; null clears).\n";
            *text+="Object correction: Kind Object, target entity:INDEX:GEN (or world for spawn); payload {\"ops\":[...]}, at most 16 ops, all or nothing: set {component,field,value} for listed fields (Unit.type, Owner.player, Transform.pos, Unit.hp, ...), remove (entity), spawn {type,owner,point} on world; any registered persistent ECS component: add-component {component[,value|hex]}, set-component {component, slots {INDEX:INT} | value [INT...] | hex}, remove-component {component}. Slots are the component's io(Archive) primitives in order (Fixed = raw integer, 8-byte slots signed); keep the slot shape, use hex to change container lengths. Values must re-encode identically and pass the persistent ECS validators.\n";
            *text+="UI correction: Kind Ui, target ui:NAME (':' separates folders: ui:hud.rml, ui:screens:shop.rml, ui:hud:score.rml); payload = the whole new UTF-8 text of that RML, RCSS or document-loaded Lua file, at most 256 KiB (not ui/main.lua). Documents reload in place; rollback restores the previous text. Running instance only: record the file change with livepatch_record_project_patch.\n";
        }
#endif
        // Scrub developer-listed terms, absolute local paths and e-mail
        // addresses from every exported text (copy, bundle, bridge).
        if(text&&clipIndex_<0&&perf_&&perf_->serial==key_.serial)*text+=markup::perfReport(*perf_);
        if(text&&clipIndex_>=0)*text+="\nClip frame: earlier presented frame (downscaled); not the paused simulation state.\n";
        if(text)*text=markup::scrubText(*text,redactions_.terms());
        return text;
    }
    bool encodeImage(const std::vector<markup::Stroke>& strokes,std::vector<std::uint8_t>& png) const {
        auto image=markup::attachmentImage(key_,original_,strokes);
        if(!image)return false;
        // Paint-over regions apply to every exported image (copy, bundle, bridge).
        markup::applyRedactions(*image,redactions_.rects());
        return render::cameraEncodePngRgba8(image->width,image->height,image->rgba,png);
    }
    // Opt-in per capture: the device GPU pass timeline runs only around the
    // paused frame MARKUP captures; results arrive a few frames later and
    // are matched by device frame serial. Unsupported backends: unavailable.
    void pollGpuTimeline(gfx::Device& dev) {
        if(gate_.blocksGameplayInput()&&gate_.phase()==markup::PauseGate::Phase::AwaitFrame&&!shot_&&!gpuTimeline_)
            gpuTimeline_=dev.enableGpuPassTimeline(true);
        if(!gpuTimeline_)return;
        bool done=!gate_.blocksGameplayInput();
        if(perf_&&!perf_->gpuAvailable) {
            for(auto& f:dev.takeGpuPassTimeline()) {
                if(f.frame!=perf_->serial)continue;
                std::vector<markup::PerfEntry> passes;
                for(const auto& p:f.passes)passes.push_back({markup::perfLabel(p.label),p.ms});
                perf_->gpu=markup::perfAggregate(passes);perf_->gpuFrameMs=f.frameMs;
                perf_->gpuEncoders=f.encoders;perf_->gpuDropped=f.dropped;perf_->gpuAvailable=true;
            }
            done=done||perf_->gpuAvailable||std::chrono::steady_clock::now()-perfWaitStarted_>std::chrono::seconds(3);
        } else done=done||bool(perf_)||bool(shot_)||key_.valid();
        if(done){(void)dev.takeGpuPassTimeline();dev.enableGpuPassTimeline(false);gpuTimeline_=false;}
    }
    // ---- Short clip (opt-in, F10 or the MARKUP checkbox) ----------------
    static double clipNow() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    bool clipAllowed() const {
        return !std::getenv("AIVERSE_SCREENSHOT")&&!std::getenv("AIVERSE_EXIT_AFTER_FRAMES");
    }
    void requestClipFrame(gfx::Device& dev) {
        if(!clipOn_||clipShot_||!clipAllowed()||!clip_.wants(clipNow()))return;
        auto shot=std::make_shared<Shot>();clipShot_=shot;
        clipPerf_.request();
        clipRequested_=clipNow();
        clipSubmissions_={};
        clipSubmissions_.remember(dev.frameSerial(),authority_.tick?authority_.tick():std::nullopt,clipRequested_);
        dev.captureNextFrameTagged([shot](std::uint64_t serial,int w,int h,std::vector<std::uint8_t> rgba){
            std::lock_guard lock(shot->mutex);
            if(serial&&w>0&&h>0&&w<=4096&&h<=4096&&rgba.size()==std::size_t(w)*h*4) {
                shot->frame={1,serial,std::uint32_t(w),std::uint32_t(h)};shot->pixels=std::move(rgba);
            }
            shot->done=true;
        });
    }
    void pollClip() {
        if(!clipShot_)return;
        markup::FrameKey ready;std::vector<std::uint8_t> pixels;bool done=false;
        {
            std::lock_guard lock(clipShot_->mutex);
            done=clipShot_->done;ready=clipShot_->frame;
            if(done)pixels=std::move(clipShot_->pixels);
        }
        if(!done) {
            // The callback owns its shared result; dropping the UI reference is safe.
            if(clipNow()-clipRequested_>5.0){clipShot_.reset();clipPerf_.timeout();}
            return;
        }
        clipShot_.reset();
        if(!clipOn_||!ready.valid()){clipPerf_.reject();return;}
        const auto started=clipNow();
        auto f=markup::clipDownscale(pixels,int(ready.width),int(ready.height),480);
        const auto downscaleMs=(clipNow()-started)*1000.0;
        bool stored=false;
        if(f){
            f->serial=ready.serial;f->seconds=clipRequested_;
            if(auto stamp=clipSubmissions_.find(ready.serial)) {
                f->tick=stamp->tick;f->seconds=stamp->seconds;
            }
            stored=clip_.push(std::move(*f));
        }
        clipPerf_.complete(pixels.size(),(started-clipRequested_)*1000.0,downscaleMs,clip_.bytes(),stored);
    }
    // Show clip frame i (or the live paused frame when i<0). Rebinds the
    // annotation to that frame; marks on the previous frame are dropped.
    void selectClipFrame(gfx::Device& dev,int i) {
        if(i==clipIndex_)return;
#if defined(AIVERSE_BRIDGE_ORIGIN)
        if(patchSession_.phase()!=livepatch::Phase::Idle||patchSessionOpen_||
           patchAction_!=PatchAction::None||localProposal_||bridge_.busy()||
           bridge_.receiptPending()||bridge_.proposalReady()||!bridge_.lastFeedback().empty()){
            status_="Close this live feedback session before browsing clip frames.";return;
        }
#endif
        if(refreshShot_||refreshRequested_||session_.activeStroke()||redactStart_)return;
        const auto* f=i>=0?clip_.at(std::size_t(i)):nullptr;
        if(i>=0&&!f)return;
        if(!dev.waitForResourceIdle()){status_="GPU retirement unavailable; clip frame not shown.";return;}
        applyDrawing(drawing_.clear());
        // A new image needs its own review and pixel masks, even when
        // switching back to the original live frame. Keep text scrub terms.
        redactions_.clearRects();redactStart_.reset();redactEnd_.reset();
        comment_.fill(0);includeRepro_=false;showPreview_=false;previewKey_={};
        if(previewTexture_.valid()){dev.destroyTexture(previewTexture_);previewTexture_={};}
        if(clipIndex_<0) { // keep the live paused frame to return to it
            liveKey_=key_;liveOriginal_=original_;liveTick_=tick_;liveTexture_=texture_;texture_={};
        } else if(texture_.valid()) {dev.destroyTexture(texture_);texture_={};}
        if(i<0) {
            key_=liveKey_;original_=std::move(liveOriginal_);tick_=liveTick_;texture_=liveTexture_;liveTexture_={};
        } else {
            gfx::TextureDesc d;d.width=f->width;d.height=f->height;d.data=f->rgba.data();d.label="MARKUP clip frame";
            texture_=dev.createTexture(d);
            if(!texture_.valid()) {
                key_=liveKey_;original_=std::move(liveOriginal_);tick_=liveTick_;texture_=liveTexture_;liveTexture_={};
                clipIndex_=-1;session_.beginFrame(key_);status_="Clip texture failed; live frame restored.";return;
            }
            key_=*clip_.key(std::size_t(i),epoch_);original_=f->rgba;tick_=f->tick;
        }
        clipIndex_=i;session_.beginFrame(key_);showPreview_=false;
        status_=i<0?"Live paused frame.":"Clip frame: image and tick only; scene, GPU ownership, repro and performance belong to the live frame.";
    }
    bool saveBundle(const markup::Annotation& a) {
        const auto text=taskText(a);
        std::vector<std::uint8_t> clean,marked;
        if (!text || !encodeImage({},clean) || !encodeImage(a.strokes,marked)) return false;
        namespace fs=std::filesystem;
        std::error_code ec;
        const auto root=fs::path(platform::userDataDir())/"markup";
        if (platform::userDataDir().empty()) return false;
        fs::create_directories(root,ec);if(ec)return false;
        const auto stamp=std::chrono::system_clock::now().time_since_epoch().count();
        const auto id=std::to_string(stamp)+"-"+std::to_string(epoch_);
        const auto temp=root/(id+".pending"),dest=root/id;
        if(!fs::create_directory(temp,ec)||ec)return false;
        auto write=[&](const char* name,const char* data,std::size_t n) {
            std::ofstream out(temp/name,std::ios::binary|std::ios::trunc);
            out.write(data,std::streamsize(n));out.close();return bool(out);
        };
        bool repro=true;
        if(includeRepro_&&clipIndex_<0) {
            // Explicit consent: authoritative command history of this local
            // match up to the marked frame; logical content paths only.
            std::string error;
            const auto replay=reproPoint_&&authority_.reproWrite?authority_.reproWrite(temp,*reproPoint_,error):std::nullopt;
            if(!replay){status_="Repro not saved: "+(error.empty()?std::string("unavailable in this session"):error);repro=false;}
            else {
                const auto manifest=markup::reproManifest(*replay,key_,mapIndex_,"repro.avreplay",
                    &*reproPoint_,markedEntity(),redactions_.terms());
                repro=write("repro.json",manifest.data(),manifest.size());
            }
        }
        if(repro && write("task.txt",text->data(),text->size()) &&
           write("original.png",reinterpret_cast<const char*>(clean.data()),clean.size()) &&
           write("marked.png",reinterpret_cast<const char*>(marked.data()),marked.size()) &&
           !fs::exists(dest,ec) && !ec) {
            fs::rename(temp,dest,ec);
            if(!ec){platform::syncUserData();status_="Saved: markup/"+id;return true;}
        }
        fs::remove_all(temp,ec);return false;
    }
    // Overlay presentation only; exported images keep the shared rasterizer.
    static constexpr ImU32 Accent=IM_COL32(254,111,3,255);
    static void stroke(ImDrawList* dl,const markup::Stroke& s,ImVec2 origin,ImVec2 size,int number=0) {
        if (s.points.empty()) return;
        const auto map=[&](markup::Point p){return ImVec2(origin.x+p.x*size.x,origin.y+p.y*size.y);};
        const auto a=map(s.points.front()),b=map(s.points.back());
        const float w=ImGui::GetFontSize()*.17f;
        // Two passes: soft glow, then the crisp accent line.
        for (int pass=0;pass<2;++pass) {
            const ImU32 color=pass?Accent:IM_COL32(254,111,3,70);
            const float t=pass?w:w*3.2f;
            if (s.tool==markup::Tool::Pen) {
                for (std::size_t i=1;i<s.points.size();++i)
                    dl->AddLine(map(s.points[i-1]),map(s.points[i]),color,t);
            } else if (s.tool==markup::Tool::Rectangle) {
                const ImVec2 lo(std::min(a.x,b.x),std::min(a.y,b.y)),hi(std::max(a.x,b.x),std::max(a.y,b.y));
                if(!pass)dl->AddRectFilled(lo,hi,IM_COL32(254,111,3,26),w*2.5f);
                dl->AddRect(lo,hi,color,w*2.5f,0,t);
            } else if (s.tool==markup::Tool::Ellipse) {
                const ImVec2 center((a.x+b.x)*.5f,(a.y+b.y)*.5f);
                const ImVec2 r(std::abs(a.x-b.x)*.5f,std::abs(a.y-b.y)*.5f);
                if(!pass)dl->AddEllipseFilled(center,r,IM_COL32(254,111,3,26),0,64);
                dl->AddEllipse(center,r,color,0,64,t);
            } else {
                const float dx=b.x-a.x,dy=b.y-a.y,len=std::hypot(dx,dy);
                if (len>1.f) {
                    const float ux=dx/len,uy=dy/len,head=w*5.f;
                    const ImVec2 base(b.x-head*ux,b.y-head*uy);
                    dl->AddLine(a,base,color,t);
                    dl->AddTriangleFilled(b,ImVec2(base.x+head*.45f*uy,base.y-head*.45f*ux),
                        ImVec2(base.x-head*.45f*uy,base.y+head*.45f*ux),color);
                }
            }
        }
        if (number>0) {
            // Numbered badge at the mark's top-left corner (the agent text numbers regions the same way).
            const ImVec2 at=s.tool==markup::Tool::Rectangle||s.tool==markup::Tool::Ellipse?
                ImVec2(std::min(a.x,b.x),std::min(a.y,b.y)):a;
            const float r=ImGui::GetFontSize()*.62f;
            dl->AddCircleFilled(ImVec2(at.x+1,at.y+2),r+1,IM_COL32(0,0,0,110));
            dl->AddCircleFilled(at,r+1.5f,IM_COL32_WHITE);
            dl->AddCircleFilled(at,r,Accent);
            char label[16];std::snprintf(label,sizeof label,"%d",number);
            const auto ts=ImGui::CalcTextSize(label);
            dl->AddText(ImVec2(at.x-ts.x*.5f,at.y-ts.y*.5f),IM_COL32_WHITE,label);
        }
    }
#if defined(AIVERSE_BRIDGE_ORIGIN)
    // On-device developer inspector: writable fields of the marked ECS
    // entity (or world spawn) -> one LivePatch Object proposal. Read once
    // from the paused owner when selecting a target, never on every UI frame.
    void drawObjectEditor(bool& active,ImVec2& textMin,ImVec2& textMax) {
        if(!ImGui::CollapsingHeader("Edit object (developer)"))return;
        if(ImGui::Button("Use marked object")) {
            editTarget_.clear();editRemove_=false;fieldEdits_.clear();editSchema_.reset();
            const auto e=markedEntity();
            const auto t=e?markup::entityTarget(e->packed):std::nullopt;
            if(!t)status_=markedUiOverlap()?"Possible RmlUi overlap: mark an unobstructed object instead.":"No ECS owner under the last mark.";
            else {
                editSchema_=authority_.editSchema?authority_.editSchema(e->packed):std::nullopt;
                if(!editSchema_)status_="Object is stale or no longer editable.";
                else {
                    editTarget_=*t;
                    fieldEdits_.resize(editSchema_->fields.size());
                    for(std::size_t i=0;i<fieldEdits_.size();++i)
                        if(const auto& current=editSchema_->fields[i].current)fieldEdits_[i].value=*current;
                }
            }
        }
        ImGui::SameLine();
        if(ImGui::Button("Spawn in world")) {
            editSchema_=authority_.editSchema?authority_.editSchema(std::nullopt):std::nullopt;
            editTarget_="world";editRemove_=false;fieldEdits_.clear();
        }
        if(editTarget_.empty())return;
        if(!editSchema_){ImGui::TextUnformatted("No writable fields registered by this game.");return;}
        const auto& schema=*editSchema_;
        ImGui::Text("Target: %s",editTarget_.c_str());
        const bool world=editTarget_=="world";
        if(!world) {
            fieldEdits_.resize(schema.fields.size());
            for(std::size_t i=0;i<schema.fields.size();++i) {
                const auto& f=schema.fields[i];
                auto& v=fieldEdits_[i];
                ImGui::PushID(int(i));
                ImGui::Checkbox("##set",&v.include);ImGui::SameLine();
                const std::string label=(f.title.empty()?f.component+"."+f.field:f.title)+
                    (f.kind==markup::FieldKind::Integer?" (integer)":"");
                ImGui::InputScalarN(label.c_str(),ImGuiDataType_Double,v.value.data(),
                                    int(markup::fieldArity(f.kind)),nullptr,nullptr,"%.4f");
                if(!f.current)ImGui::TextDisabled("Current value unavailable; enter a replacement before selecting.");
                ImGui::PopID();
            }
            if(schema.remove)ImGui::Checkbox("Delete entity",&editRemove_);
        } else if(schema.spawn) {
            ImGui::InputText("Type id",spawnType_.data(),spawnType_.size());
            if(ImGui::IsItemActive()){active=true;textMin=ImGui::GetItemRectMin();textMax=ImGui::GetItemRectMax();}
            ImGui::InputInt("Owner seat",&spawnOwner_);
            ImGui::InputScalarN("Point",ImGuiDataType_Double,spawnPoint_.data(),3,nullptr,nullptr,"%.3f");
        } else {
            ImGui::TextUnformatted("This game registers no spawn owner.");return;
        }
        ImGui::TextWrapped("Applied at this paused tick and recorded in the replay; rollback restores the exact snapshot.");
        if(ImGui::Button("Preview edit")) {
            markup::ObjectEditBuilder edit(schema,editTarget_);
            bool ok=true;std::string summary;
            if(!world) {
                for(std::size_t i=0;i<fieldEdits_.size()&&ok;++i) {
                    if(!fieldEdits_[i].include)continue;
                    const auto& f=schema.fields[i];
                    ok=edit.set(f.component,f.field,std::span<const double>(fieldEdits_[i].value.data(),markup::fieldArity(f.kind)));
                    summary+=(summary.empty()?"set ":", ")+f.component+"."+f.field;
                }
                if(ok&&editRemove_){ok=edit.remove();summary+=summary.empty()?"delete":", delete";}
            } else {
                ok=spawnOwner_>=0&&edit.spawn(spawnType_.data(),std::uint32_t(spawnOwner_),
                    std::span<const double,3>(spawnPoint_));
                summary=std::string("spawn ")+spawnType_.data();
            }
            const auto payload=ok?edit.payload():std::nullopt;
            if(!payload)status_="Edit invalid: choose fields with finite values (integers where required).";
            else if(!makeLocalProposal(editTarget_,*payload,summary))status_="Edit refused: no paired session or history full.";
            else {patchAction_=PatchAction::PreviewLocal;patchActionId_=localProposal_->envelope.patchId;}
        }
    }
    // Display the authenticated bridge's report separately from the local
    // transaction. Unknown/missing values never become successful outcomes.
    static std::string historyLabel(const std::string& value,std::initializer_list<std::string_view> allowed) {
        for(auto x:allowed)if(value==x)return value;
        return "unknown";
    }
    static void drawBridgeHistoryState(const Json& state) {
        const auto status=historyLabel(state.getStr("status"),{"queued","accepted","rejected","rolled_back","failed","relaunch"});
        const auto carry=historyLabel(state["carry_over"].getStr("state"),{"none","proposed","applied","carried_over","refused"});
        ImGui::TextWrapped("Bridge snapshot: %s; project carry-over: %s",status.c_str(),carry.c_str());
        // Build ids and commits are identifiers, never file paths or markup.
        const auto safeId=[](const std::string& id){
            if(id.empty()||id.size()>64)return false;
            for(char c:id)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||
                               c=='-'||c=='_'||c=='.'||c=='+'))return false;
            return true;
        };
        const auto build=state["carry_over"].getStr("build");
        const auto commit=state["carry_over"].getStr("commit");
        if(safeId(build))ImGui::TextWrapped("Build: %s",build.c_str());
        if(safeId(commit))ImGui::TextWrapped("Commit: %s",commit.c_str());
        const auto& options=state["options"];
        if(options.isArray()&&options.size()<=2&&!options.items().empty()) {
            std::string text;
            for(const auto& o:options.items()) {
                if(!text.empty())text+=", ";
                text+=historyLabel(o.str(),{"preview","relaunch"});
            }
            ImGui::TextWrapped("Offered: %s",text.c_str());
        }
        const auto option=state.getStr("option");
        if(!option.empty())ImGui::TextWrapped("Selected: %s",historyLabel(option,{"preview","relaunch"}).c_str());
        const auto& logic=state["logic"];
        if(logic.isObject()) {
            const auto label=historyLabel(logic.getStr("state"),{"pending","live_data","live_module","live_module_static",
                "live_twin","live_twin_static","preview_only","hot_relaunch_required","relaunched","rejected","rolled_back","failed"});
            ImGui::TextWrapped("Logic: %s",label.c_str());
            if(label=="live_twin") {
                // The Lua twin runs now; the C++ stays the source and is owed the same edit.
                const auto port=historyLabel(logic.getStr("cpp_port"),{"required","recorded","committed","in_build","refused"});
                ImGui::TextWrapped("C++ port: %s",port.c_str());
                const auto& tp=logic["twin_parity"];
                if(tp.isObject()&&tp.getBool("ok")&&tp["ticks"].isNumber())
                    ImGui::Text("Lua twin = C++ for %lld ticks",static_cast<long long>(tp.getInt("ticks")));
            }
            if(label=="live_module"&&logic.getInt("version",0)>0)
                ImGui::Text("Module version: %lld",static_cast<long long>(logic.getInt("version")));
            if(logic.getBool("previous_kept"))ImGui::TextUnformatted("Previous module retained.");
            if(logic.getBool("next_build_only"))ImGui::TextUnformatted("C++ change in a later build only.");
            const auto& parity=logic["parity"];
            if(parity.isObject()) {
                if(!parity.getBool("restored")||!parity.getBool("comparable")||parity["equal"].type()!=Json::Type::Bool)
                    ImGui::TextUnformatted("Lua/C++ parity: not comparable or not reported.");
                else {
                    ImGui::Text("Lua/C++ parity: %s",parity.getBool("equal")?"match":"differs");
                    if(parity["differences"].isArray())ImGui::Text("Reported differences: %zu",parity["differences"].size());
                }
            }
        }
    }
    void drawHistory() {
        if(history_.entries().empty()||!ImGui::CollapsingHeader("Edit history"))return;
        for(const auto& e:history_.entries()) {
            ImGui::PushID(e.id.c_str());
            ImGui::BulletText("%s",markup::historyLine(e).c_str());
            if(!e.summary.empty()){ImGui::SameLine();ImGui::TextDisabled("(%s)",e.summary.c_str());}
            if(bridge_.paired()&&ImGui::Button("Refresh bridge status")) {
                if(!bridge_.fetchPatchState(e.id))status_="History refresh unavailable (bridge busy or receipt pending).";
            }
            if(const auto* state=bridge_.patchStateFor(e.id))drawBridgeHistoryState(*state);
            ImGui::PopID();
        }
    }
#endif
#if defined(AIVERSE_BRIDGE_ORIGIN)
    // Device acceptance driver (Debug + bridge builds only, opt-in with AIVERSE_MARKUP_E2E=1 set by the
    // acceptance job through debug.aiverse.env*). It performs the same actions as the buttons, in order:
    // enter MARKUP -> pair (code from AIVERSE_BRIDGE_PAIR_CODE, removed from the environment at once)
    // -> mark the frame and write a comment -> Send to Agent -> wait for the agent's proposal -> Preview
    // -> Accept after the verified refreshed frame -> wait for the receipt. Logs states only ("[markup-e2e]").
    struct E2E {
        bool on=false,resume=false;
        int step=0,frames=0;
        std::chrono::steady_clock::time_point t{};
    } e2e_;
    void e2eLog(const char* what,const std::string& detail={}) {
        std::fprintf(stderr,"[markup-e2e] step %d: %s%s%s\n",e2e_.step,what,detail.empty()?"":": ",detail.c_str());
    }
    // Pairing without typing a code (docs/agent-bridge.md "Pairing without typing a code", user 2026-12-13).
    // A launcher that installs or starts this Debug build hands over a single-use code: the environment
    // variable AIVERSE_BRIDGE_PAIR_CODE (desktop) or <user data>/agent-bridge/pair-code (phones: written into
    // the app's private storage by run_bridge.py pair --android; line 1 code, optional line 2 origin).
    // The code is consumed at once. The device session is kept in <user data>/agent-bridge/device.json
    // (private storage, Debug builds only) and restored on the next launch until it expires or the bridge
    // answers 401; then it is forgotten. Manual Pair stays as the fallback. Nothing opens without a token.
    static std::filesystem::path bridgeDir() {
        const auto root=platform::userDataDir();
        return root.empty()?std::filesystem::path{}:std::filesystem::path(root)/"agent-bridge";
    }
    static std::string trimLine(std::string v) {
        while(!v.empty()&&(v.back()=='\r'||v.back()=='\n'||v.back()==' '))v.pop_back();
        std::size_t i=0;while(i<v.size()&&v[i]==' ')++i;
        return v.substr(i);
    }
    void autoPair() {
#if defined(AIVERSE_MARKUP_TRACE_TEST)
        if(traceFixture_||hostFixture_)return;
#endif
        if(!autoPairChecked_) {
            autoPairChecked_=true;
            std::string code,origin;
            if(const char* o=std::getenv("AIVERSE_BRIDGE_ORIGIN_E2E");o&&*o)origin=o;
            if(const char* c=std::getenv("AIVERSE_BRIDGE_PAIR_CODE");c&&*c) {
                code=c;
#if defined(_WIN32)
                _putenv_s("AIVERSE_BRIDGE_PAIR_CODE","");
#else
                unsetenv("AIVERSE_BRIDGE_PAIR_CODE");
#endif
            }
            const auto dir=bridgeDir();
            if(!dir.empty()) {
                std::error_code ec;
                const auto file=dir/"pair-code";
                if(std::filesystem::exists(file,ec)) {
                    std::ifstream in(file);std::string line;
                    if(std::getline(in,line)&&code.empty())code=trimLine(line);
                    if(std::getline(in,line)&&!trimLine(line).empty())origin=trimLine(line);
                    in.close();std::filesystem::remove(file,ec);   // single use, never kept
                }
            }
            if(!origin.empty()&&!bridge_.setOrigin(origin))std::fputs("[markup] launch origin refused (https://host[:port] only)\n",stderr);
            if(!code.empty()) {
                autoPairing_=bridge_.pair(code);
                std::fputs(autoPairing_?"[markup] pairing with the bridge using the launch code\n"
                                       :"[markup] launch pairing code refused (format); pair manually\n",stderr);
            } else restoreDevice();
        }
        if(bridge_.takeAuthRejected()) {
            std::fputs("[markup] the bridge no longer knows this device; saved session forgotten, pair again\n",stderr);
            forgetDevice();bridge_.disconnect();
        }
        if(bridge_.paired()&&bridge_.deviceToken()!=savedToken_)saveDevice();
    }
    void restoreDevice() {
        const auto dir=bridgeDir();
        if(dir.empty())return;
        std::error_code ec;
        if(!std::filesystem::exists(dir/"device.json",ec))return;
        try {
            std::ifstream in(dir/"device.json");
            const std::string text((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
            const Json j=Json::parse(text);
            const auto expires=j.getInt("expires",0);
            if(j.getStr("build")!=AIVERSE_BRIDGE_BUILD||j.getStr("project")!=AIVERSE_BRIDGE_PROJECT||
               expires<=std::int64_t(std::time(nullptr))+60){forgetDevice();return;}
            const auto origin=j.getStr("origin");
            if((origin!=bridge_.origin()&&!bridge_.setOrigin(origin))||
               !bridge_.restore(j.getStr("session"),j.getStr("token"),expires)){forgetDevice();return;}
            savedToken_=bridge_.deviceToken();
            std::fputs("[markup] bridge session restored from the last launch\n",stderr);
        } catch(const std::exception&) {forgetDevice();}
    }
    void saveDevice() {
        savedToken_=bridge_.deviceToken();
        const auto dir=bridgeDir();
        if(dir.empty())return;
        std::error_code ec;
        std::filesystem::create_directories(dir,ec);
        Json j=Json::object();
        j.set("origin",Json::string(bridge_.origin()));j.set("session",Json::string(bridge_.session()));
        j.set("token",Json::string(bridge_.deviceToken()));j.set("expires",Json::number(std::int64_t(bridge_.expires())));
        j.set("build",Json::string(AIVERSE_BRIDGE_BUILD));j.set("project",Json::string(AIVERSE_BRIDGE_PROJECT));
        const auto file=dir/"device.json";
        {std::ofstream out(file,std::ios::trunc);out<<j.dump(0);}
        std::filesystem::permissions(file,std::filesystem::perms::owner_read|std::filesystem::perms::owner_write,
                                     std::filesystem::perm_options::replace,ec);
    }
    void forgetDevice() {
        savedToken_.clear();
        const auto dir=bridgeDir();
        std::error_code ec;
        if(!dir.empty())std::filesystem::remove(dir/"device.json",ec);
    }
    bool autoPairChecked_=false,autoPairing_=false;
    std::string savedToken_;
    void e2eNext(int step,const char* what,const std::string& detail={}) {
        e2e_.step=step;e2e_.t=std::chrono::steady_clock::now();e2eLog(what,detail);
    }
    double e2eAge() const {
        return std::chrono::duration<double>(std::chrono::steady_clock::now()-e2e_.t).count();
    }
    void e2eFail(const char* what) {
        e2eLog("FAIL",std::string(what)+" | status: "+bridge_.status()+(bridge_.hint().empty()?"":" | hint: "+bridge_.hint())+
               (status_.empty()?"":" | markup: "+status_));
        e2e_.on=false;
    }
    void e2eIdle() {
        if(e2e_.step!=0||!authority_.controllable||!authority_.controllable())return;
        int delay=600;
        if(const char* d=std::getenv("AIVERSE_MARKUP_E2E_DELAY_FRAMES"))delay=std::max(30,std::atoi(d));
        if(++e2e_.frames<delay)return;
        e2eNext(1,"entering MARKUP (pause + capture)");
        enter();
    }
#if defined(AIVERSE_MARKUP_TRACE_TEST)
#include "tests/markup/trace_host.inc"
#endif
    void e2eStep() {
#if defined(AIVERSE_MARKUP_TRACE_TEST)
        if(traceFixture_){traceFixtureStep();return;}
#endif
        const double age=e2eAge();
        const double limit=e2e_.step==6?420.:240.;
        if(e2e_.step>0&&e2e_.step<11&&age>limit){e2eFail("timeout");return;}
        if(e2e_.step==11&&age>limit){e2e_.on=false;return;}
        switch(e2e_.step) {
        case 1:
            if(!key_.valid()||!texture_.valid())return;
            if(bridge_.paired()){e2eNext(3,"captured; already paired");return;}
            if(autoPairing_&&bridge_.busy()){e2eNext(2,"captured frame; launch-code pairing in flight");return;}
            // Acceptance over USB (adb reverse) when the phone is not on the computer's LAN: same TLS/CA.
            if(const char* o=std::getenv("AIVERSE_BRIDGE_ORIGIN_E2E");o&&*o&&!bridge_.setOrigin(o)){e2eFail("bad origin override");return;}
            if(const char* c=std::getenv("AIVERSE_BRIDGE_PAIR_CODE");c&&*c) {
                const std::string code=c;
#if defined(_WIN32)
                _putenv_s("AIVERSE_BRIDGE_PAIR_CODE","");
#else
                unsetenv("AIVERSE_BRIDGE_PAIR_CODE");
#endif
                if(!bridge_.pair(code)){e2eFail("pair request not started");return;}
                e2eNext(2,"captured frame; pairing with the bridge");
            } else e2eFail("no pairing code in AIVERSE_BRIDGE_PAIR_CODE");
            return;
        case 2:
            if(bridge_.paired())e2eNext(3,"paired");
            else if(!bridge_.busy()&&!bridge_.hint().empty())e2eFail("pairing failed");
            return;
        case 3: {
            const bool ok=session_.beginStroke(key_,markup::Tool::Rectangle,{.04f,.08f})&&
                session_.appendPoint(key_,{.96f,.92f})&&session_.finishStroke(key_);
            const char* comment=std::getenv("AIVERSE_MARKUP_E2E_COMMENT");   // optional task text for the agent
            if(editsThisPause_>0) {   // AIVERSE_MARKUP_E2E_COMMENT_2, _3, ... for the next edits on the same pause
                const std::string key="AIVERSE_MARKUP_E2E_COMMENT_"+std::to_string(editsThisPause_+1);
                if(const char* c=std::getenv(key.c_str());c&&*c)comment=c;
            }
            std::snprintf(comment_.data(),comment_.size(),"%s",comment&&*comment?comment:
                "E2E check: the marked units look too dark. Make their material brighter.");
            if(!ok){e2eFail("mark refused");return;}
            e2eNext(4,"frame marked and comment written");
            return;
        }
        case 4:
            if(age<8)return;
            if(!sendToAgent()){e2eFail("Send to Agent refused");return;}
            e2eNext(5,"Send to Agent pressed");
            return;
        case 5:
            if(!bridge_.lastFeedback().empty())e2eNext(6,"feedback accepted by the bridge",bridge_.lastFeedback());
            else if(!bridge_.busy()&&!bridge_.hint().empty())e2eFail("send failed");
            return;
        case 6:
            if(bridge_.proposalReady())e2eNext(7,"agent proposal received",bridge_.proposalDescription()+
                (bridge_.proposalNote().empty()?"":" | note: "+bridge_.proposalNote()));
            return;
        case 7:
            if(age<8)return;
            patchAction_=PatchAction::Preview;patchActionId_=bridge_.proposalId();
            e2eNext(8,"Preview patch pressed");
            return;
        case 8:
            if(patchSession_.phase()==livepatch::Phase::Preview&&patchPreviewCaptured_&&!refreshRequested_&&!refreshShot_)
                e2eNext(9,"preview verified on the refreshed paused frame");
            else if(patchUsed_&&patchSession_.phase()==livepatch::Phase::Idle)e2eFail("preview refused");
            return;
        case 9:
            if(age<8)return;
            if(!patchSession_.staged()){e2eFail("preview lost");return;}
            if(std::getenv("AIVERSE_MARKUP_E2E_ROLLBACK")) {   // optional: check the exact rollback instead
                patchAction_=PatchAction::Rollback;patchActionId_=patchSession_.staged()->patchId;
                e2eNext(20,"Rollback patch pressed");
                return;
            }
            patchAction_=PatchAction::Accept;patchActionId_=patchSession_.staged()->patchId;
            e2eNext(10,"Accept patch pressed");
            return;
        case 20:
            if(patchSession_.phase()==livepatch::Phase::Idle&&!refreshRequested_&&!refreshShot_&&age>=8)
                e2eNext(21,"rolled back; original frame refreshed","DONE");
            return;
        case 10:
            if(patchSession_.phase()==livepatch::Phase::Idle&&!bridge_.receiptPending()&&!bridge_.busy()&&
               bridge_.status().find("recorded on the bridge")!=std::string::npos) {
                // Optional AIVERSE_MARKUP_E2E_PATCHES=N: N agent edits one after another on the same pause.
                int patches=1;
                if(const char* n=std::getenv("AIVERSE_MARKUP_E2E_PATCHES"))patches=std::clamp(std::atoi(n),1,32);
                if(editsThisPause_+1<patches) {
                    if(age<4)return;
                    if(!nextEdit()){e2eFail("next edit refused");return;}
                    e2eNext(13,"accepted; next edit on the same pause",std::to_string(editsThisPause_+1)+"/"+std::to_string(patches));
                    return;
                }
                e2eNext(11,"accepted; receipt recorded on the bridge","DONE");
            }
            return;
        case 13:
            if(key_.valid()&&texture_.valid()&&gate_.canDraw(epoch_,authority_.paused()))
                e2eNext(3,"new frame captured on the same pause");
            else if(age>30)e2eFail("next frame not captured");
            return;
        case 11:
            // Optional (AIVERSE_MARKUP_E2E_RESUME=1): leave MARKUP like the Resume button, so the accepted change
            // is seen in the running game (simulation logic, future births, UI behaviour).
            if(!std::getenv("AIVERSE_MARKUP_E2E_RESUME")||age<6)return;
            e2e_.resume=true;   // pressed at the same point of the frame as the Resume button
            e2eNext(12,"Resume pressed after accept");
            return;
        default:return;
        }
    }
    // Explicit user consent to upload both images and the technical task; no automatic upload on drawing.
    bool sendToAgent() {
        if(clipIndex_>=0||bridge_.busy()||patchUsed_||!patchSession_.resumeAllowed())return false;
        auto a=session_.snapshot(key_);
        std::vector<std::uint8_t> clean,marked;
        if(!a||!tick_||authority_.tick()!=tick_) {status_="Complete a mark and a comment on this paused frame first.";return false;}
        auto task=taskText(*a);
        if(!task||!encodeImage({},clean)||!encodeImage(a->strokes,marked)) {status_="Feedback encoding failed.";return false;}
        if(!bridge_.send(key_,*tick_,*task,clean,marked)) {status_="Feedback submission refused; check connection and size.";return false;}
        status_.clear();
        return true;
    }
    void drawBridge(bool& active,ImVec2& textMin,ImVec2& textMax) {
        if(!bridge_.paired()) {
            if(!ImGui::CollapsingHeader("Agent Bridge (Send to Agent)",ImGuiTreeNodeFlags_DefaultOpen))return;
            if(!originEdited_) {
                const auto& o=bridge_.origin();
                std::snprintf(originText_.data(),originText_.size(),"%s",o.c_str());
            }
            if(ImGui::InputText("Bridge address",originText_.data(),originText_.size()))originEdited_=true;
            if(ImGui::IsItemActive()){active=true;textMin=ImGui::GetItemRectMin();textMax=ImGui::GetItemRectMax();}
            ImGui::InputText("Pairing code",pairingCode_.data(),pairingCode_.size(),ImGuiInputTextFlags_CharsUppercase);
            if(ImGui::IsItemActive()){active=true;textMin=ImGui::GetItemRectMin();textMax=ImGui::GetItemRectMax();}
            if(ImGui::Button("Pair")&&!bridge_.busy()) {
                if(originEdited_&&!bridge_.setOrigin(originText_.data()))
                    status_="Bridge address must look like https://192.168.1.20:8443";
                else if(bridge_.pair(pairingCode_.data()))pairingCode_.fill(0);
                else status_="Type the 8-character code the bridge printed (for example ABCD-2345).";
            }
            ImGui::TextWrapped("The phone must be on the same Wi-Fi/LAN as the computer running the bridge "
                               "(no mobile data, guest Wi-Fi, client isolation or VPN); keep that computer awake.");
        } else {
            // Primary action: a full-width button above everything else.
            const bool canSend=!bridge_.busy()&&!patchUsed_&&patchSession_.resumeAllowed()&&
                               !bridge_.receiptPending()&&!bridge_.proposalReady();
            ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(.996f,.435f,.012f,1));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered,ImVec4(1.f,.53f,.17f,1));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive,ImVec4(.85f,.37f,0,1));
            if(!canSend)ImGui::BeginDisabled();
            const bool send=ImGui::Button(bridge_.lastFeedback().empty()?"Send to Agent":"Send again (new feedback)",
                                          ImVec2(-1,platform::isTouchDevice()?56.f:34.f));
            if(!canSend)ImGui::EndDisabled();
            ImGui::PopStyleColor(3);
            if(send)sendToAgent();
            if(bridge_.busy())ImGui::TextUnformatted("Sending...");
            else if(!bridge_.lastFeedback().empty()&&!bridge_.proposalReady()&&!patchUsed_&&
                    patchSession_.phase()==livepatch::Phase::Idle)
                ImGui::Text("Sent %llds ago. Waiting for the agent; its proposal appears here.",bridge_.secondsSinceSend());
            // Replies arrive by themselves: a queued proposal is downloaded (not applied) automatically.
            if(bridge_.queued()&&!bridge_.busy()&&!bridge_.proposalReady()&&!patchUsed_&&patchSession_.resumeAllowed())
                bridge_.fetchProposal(key_,authority_.tick());
                if(bridge_.proposalReady()&&patchSession_.phase()==livepatch::Phase::Idle&&!patchUsed_) {
                    rememberAgentProposal();
                    if(!bridge_.proposalNote().empty())
                        ImGui::TextWrapped("Agent: %s",bridge_.proposalNote().c_str());
                    ImGui::TextWrapped("Proposal: %s",bridge_.proposalDescription().c_str());
                    const bool choice=!bridge_.proposalOptions().empty();
                    if(!choice)ImGui::TextUnformatted("Agent proposal; preview while paused before accepting.");
                    else if(bridge_.proposalEnvelope()&&bridge_.proposalEnvelope()->target.rfind("lua:",0)==0)
                        ImGui::TextWrapped("Logic edit through the module's Lua twin: this build cannot load code. Check it "
                            "now on this paused frame (the effect shows after Resume; the C++ change comes with the next "
                            "build), or rebuild with the C++ change and check from this same tick.");
                    else ImGui::TextWrapped("Logic edit: this build cannot load code. Check its data equivalent now "
                        "(preview, never saved), or rebuild with the C++ change and check from this same tick.");
                    if((!choice||bridge_.offers("preview"))&&!refreshShot_&&!refreshRequested_&&
                       ImGui::Button(choice?"Check now (preview)":"Preview patch")) {
                        patchAction_=PatchAction::Preview;patchActionId_=bridge_.proposalId();
                    }
                    if(bridge_.offers("relaunch")&&authority_.relaunchBundle&&!refreshShot_&&!refreshRequested_) {
                        if(choice&&bridge_.offers("preview"))ImGui::SameLine();
                        if(ImGui::Button("Rebuild and check from this tick")) {
                            patchAction_=PatchAction::Relaunch;patchActionId_=bridge_.proposalId();
                        }
                    }
                    ImGui::SameLine();if(ImGui::Button("Reject")) {
                        patchAction_=PatchAction::Reject;patchActionId_=bridge_.proposalId();
                    }
                }
                if(patchSession_.phase()==livepatch::Phase::Staged&&patchSession_.staged()) {
                    ImGui::TextUnformatted("Preparing resource patch; game paused.");
                    if(ImGui::Button("Cancel preparation")) {
                        patchAction_=PatchAction::CancelPreparation;patchActionId_=patchSession_.staged()->patchId;
                    }
                }
                if(patchSession_.phase()==livepatch::Phase::Preview&&patchSession_.staged()) {
                    ImGui::TextUnformatted("LivePatch preview active. Game remains paused.");
                    if(patchSession_.staged()->target.starts_with("emission-effect:")||patchSession_.staged()->target.starts_with("spawn-effect:")||patchSession_.staged()->target.starts_with("program-effect:")||patchSession_.staged()->target.starts_with("graph-effect:")||patchSession_.staged()->target=="fx-entities")
                        ImGui::TextWrapped("Future births only. Paused frame is unchanged; accept and resume to see emission changes.");
                    if(patchPreviewCaptured_&&!refreshRequested_&&!refreshShot_&&ImGui::Button("Accept patch")) {
                        patchAction_=PatchAction::Accept;patchActionId_=patchSession_.staged()->patchId;
                    }
                    if(!refreshShot_&&!refreshRequested_&&ImGui::Button("Rollback patch")) {
                        patchAction_=PatchAction::Rollback;patchActionId_=patchSession_.staged()->patchId;
                    }
                }
                if(patchSession_.phase()==livepatch::Phase::RecoveryRequired)
                    ImGui::TextUnformatted("Recovery required; resume blocked.");
                if(patchUsed_&&patchSession_.resumeAllowed()) {
                    const bool can=nextEditAllowed();
                    if(!can)ImGui::BeginDisabled();
                    if(ImGui::Button("Next edit (stay paused)"))nextEditRequested_=true;
                    if(!can)ImGui::EndDisabled();
                    ImGui::TextWrapped("Edits on this pause: %d. The next one starts from the frame with them applied.",editsThisPause_+1);
                }
                if(bridge_.receiptPending())ImGui::TextUnformatted("Local result awaiting server receipt.");
                if(patchSession_.phase()==livepatch::Phase::Idle&&!patchUsed_&&!bridge_.proposalReady()&&
                   !refreshShot_&&!refreshRequested_)
                    drawObjectEditor(active,textMin,textMax);
                drawHistory();
            if(ImGui::Button("Disconnect")&&!bridge_.busy()&&!bridge_.receiptPending()&&!patchSessionOpen_){forgetDevice();bridge_.disconnect();}
        }
        ImGui::TextWrapped("%s",bridge_.status().c_str());
        if(!bridge_.hint().empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1.f,.78f,.35f,1));
            ImGui::TextWrapped("%s",bridge_.hint().c_str());
            ImGui::PopStyleColor();
        }
    }
#endif
    // ---- Presentation (variant B: full-bleed frame, floating glass controls) ----
    struct Glass {
        // Floating translucent panel; its rectangle blocks stroke admission under it.
        Glass(const char* id,ImVec2 pos,ImVec2 pivot,std::vector<markup::ViewRect>& occluders,
              ImVec2 size={0,0},float alpha=.86f,ImGuiWindowFlags extra=0):occ(occluders) {
            ImGui::SetNextWindowPos(pos,ImGuiCond_Always,pivot);
            if(size.x>0||size.y>0)ImGui::SetNextWindowSize(size);
            ImGui::PushStyleColor(ImGuiCol_WindowBg,ImVec4(.07f,.08f,.105f,alpha));
            ImGui::PushStyleColor(ImGuiCol_Border,ImVec4(1,1,1,.09f));
            ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(1,1,1,.08f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered,ImVec4(1,1,1,.16f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive,ImVec4(1,1,1,.24f));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,ImGui::GetFontSize()*.5f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,ImGui::GetFontSize()*.9f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,1.f);
            const float p=ImGui::GetFontSize()*.45f;
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(p,p));
            ImGui::Begin(id,nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings|
                ImGuiWindowFlags_NoFocusOnAppearing|(size.x>0||size.y>0?0:ImGuiWindowFlags_AlwaysAutoResize)|extra);
        }
        ~Glass() {
            const auto p=ImGui::GetWindowPos(),s=ImGui::GetWindowSize();
            occ.push_back({p.x,p.y,s.x,s.y});
            ImGui::End();ImGui::PopStyleVar(4);ImGui::PopStyleColor(5);
        }
        std::vector<markup::ViewRect>& occ;
    };
    static bool accentButton(const char* label,ImVec2 size={0,0}) {
        ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(.996f,.435f,.012f,1));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,ImVec4(1.f,.53f,.17f,1));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,ImVec4(.85f,.37f,0,1));
        ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1,1,1,1));
        const bool hit=ImGui::Button(label,size);
        ImGui::PopStyleColor(4);
        return hit;
    }
    enum class Icon { Pen, Box, Oval, Arrow, Redact, Undo, Clip, Refresh, Camera };
    // Tool button with a vector icon (no icon font dependency).
    static bool iconButton(const char* id,Icon icon,bool on,const char* tip,float side=0) {
        if(side<=0)side=ImGui::GetFrameHeight()*1.35f;
        const bool hit=ImGui::InvisibleButton(id,ImVec2(side,side));
        const auto lo=ImGui::GetItemRectMin(),hi=ImGui::GetItemRectMax();
        auto* dl=ImGui::GetWindowDrawList();
        const float rr=side*.26f;
        if(on)dl->AddRectFilled(lo,hi,Accent,rr);
        else if(ImGui::IsItemHovered())dl->AddRectFilled(lo,hi,IM_COL32(255,255,255,24),rr);
        const ImU32 c=on?IM_COL32_WHITE:IM_COL32(214,220,230,255);
        const float t=std::max(1.5f,side*.055f);
        const ImVec2 m((lo.x+hi.x)*.5f,(lo.y+hi.y)*.5f);
        const float k=side*.22f;
        switch(icon) {
        case Icon::Pen:
            dl->AddLine(ImVec2(m.x-k,m.y+k),ImVec2(m.x+k*.75f,m.y-k*.75f),c,t*1.6f);
            dl->AddTriangleFilled(ImVec2(m.x-k*1.15f,m.y+k*1.15f),ImVec2(m.x-k*.55f,m.y+k*.95f),ImVec2(m.x-k*.95f,m.y+k*.55f),c);break;
        case Icon::Box: dl->AddRect(ImVec2(m.x-k,m.y-k*.8f),ImVec2(m.x+k,m.y+k*.8f),c,k*.25f,0,t);break;
        case Icon::Oval: dl->AddEllipse(m,ImVec2(k*1.05f,k*.8f),c,0,32,t);break;
        case Icon::Arrow:
            dl->AddLine(ImVec2(m.x-k,m.y+k),ImVec2(m.x+k*.55f,m.y-k*.55f),c,t);
            dl->AddTriangleFilled(ImVec2(m.x+k,m.y-k),ImVec2(m.x+k*.15f,m.y-k*.85f),ImVec2(m.x+k*.85f,m.y-k*.15f),c);break;
        case Icon::Redact:
            dl->AddRectFilled(ImVec2(m.x-k,m.y-k*.55f),ImVec2(m.x+k,m.y+k*.55f),c,k*.15f);
            dl->AddRectFilled(ImVec2(m.x-k*.7f,m.y-k*.2f),ImVec2(m.x+k*.7f,m.y+k*.2f),on?Accent:IM_COL32(18,21,27,255));break;
        case Icon::Undo:
            dl->PathArcTo(m,k*.85f,3.1416f*1.05f,3.1416f*2.35f,16);dl->PathStroke(c,0,t);
            dl->AddTriangleFilled(ImVec2(m.x-k*1.25f,m.y-k*.05f),ImVec2(m.x-k*.45f,m.y-k*.05f),ImVec2(m.x-k*.85f,m.y+k*.55f),c);break;
        case Icon::Clip:
            dl->AddRect(ImVec2(m.x-k,m.y-k*.7f),ImVec2(m.x+k,m.y+k*.7f),c,k*.15f,0,t);
            dl->AddCircleFilled(m,k*.32f,on?IM_COL32_WHITE:IM_COL32(255,80,80,255));break;
        case Icon::Refresh:
            dl->PathArcTo(m,k*.85f,-0.4f,4.6f,18);dl->PathStroke(c,0,t);
            dl->AddTriangleFilled(ImVec2(m.x+k*.85f,m.y-k*.05f),ImVec2(m.x+k*.4f,m.y-k*.55f),ImVec2(m.x+k*1.3f,m.y-k*.55f),c);break;
        case Icon::Camera:
            // Four-way move glyph: the map camera.
            dl->AddLine(ImVec2(m.x-k,m.y),ImVec2(m.x+k,m.y),c,t);dl->AddLine(ImVec2(m.x,m.y-k),ImVec2(m.x,m.y+k),c,t);
            for(int d=0;d<4;++d){const float sx=d==0?1.f:d==1?-1.f:0.f,sy=d==2?1.f:d==3?-1.f:0.f;
                const ImVec2 tip(m.x+sx*k*1.1f,m.y+sy*k*1.1f);
                dl->AddTriangleFilled(tip,ImVec2(tip.x-sx*k*.45f+sy*k*.35f,tip.y-sy*k*.45f+sx*k*.35f),
                    ImVec2(tip.x-sx*k*.45f-sy*k*.35f,tip.y-sy*k*.45f-sx*k*.35f),c);}
            break;
        }
        if(tip&&ImGui::IsItemHovered()&&!platform::isTouchDevice())ImGui::SetTooltip("%s",tip);
        return hit;
    }
    // Evidence attached to this frame: honest per-source availability, collapsed into one chip.
    std::vector<std::pair<std::string,bool>> evidence() const {
        std::vector<std::pair<std::string,bool>> e;
        e.push_back({sceneContext_?"Scene objects: projected candidates":"Scene objects: unavailable",bool(sceneContext_)});
        e.push_back({opaqueReadback_?"GPU opaque ownership: pending":
            pixelOwnership_?"GPU opaque ownership: available (not final colour)":
            "GPU opaque ownership: unavailable; projected candidates only",bool(pixelOwnership_)});
        const bool reactive=reactiveCoverage_&&reactiveCoverage_->available(key_);
        e.push_back({reactive?"PRISMA reactive mask: available (weights, not IDs)":
            reactiveCoverage_&&reactiveCoverage_->frame==key_&&!reactiveCoverage_->done?
            "PRISMA reactive mask: pending":"PRISMA reactive mask: unavailable",reactive});
        const bool post=postExecution_&&postExecution_->matches(key_);
        e.push_back({post?"PRISMA effects: frame execution report available":"PRISMA effects: frame execution report unavailable",post});
        if(uiCoverage_&&uiCoverage_->matches(key_)) {
            e.push_back({uiCoverage_->fullFrame?"RmlUi bounds: full-frame conservative fallback":"RmlUi bounds: available (possible overlap, not IDs)",true});
            const auto& alpha=uiCoverage_->alphaEvidence;
            const bool ok=alpha&&alpha->available(key_);
            e.push_back({ok?"RmlUi linear layer alpha: available (diagnostic)":
                alpha&&alpha->frame==key_&&!alpha->done?"RmlUi linear layer alpha: pending":
                "RmlUi linear layer alpha: unavailable (bounds only)",ok});
        } else e.push_back({"RmlUi bounds: unavailable",false});
        e.push_back({perf_?"Frame performance: captured":"Frame performance: unavailable",bool(perf_)});
        return e;
    }
    static void dot(ImU32 color) {
        const float r=ImGui::GetFontSize()*.24f;
        const auto p=ImGui::GetCursorScreenPos();
        const float h=ImGui::GetTextLineHeight();
        ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x+r,p.y+h*.5f),r,color);
        ImGui::Dummy(ImVec2(r*2.4f,h));ImGui::SameLine(0,ImGui::GetFontSize()*.3f);
    }
    // Phone landscape (touch, wider than tall): the whole MARKUP UI is drawn smaller so the bars stay
    // thin and leave the frame visible (user 2026-12-13: "нужно компактнее").
    void draw() {
        const auto d=ImGui::GetIO().DisplaySize;
        const bool phoneLandscape=platform::isTouchDevice()&&!(d.y>d.x*1.1f);
        if(phoneLandscape)ImGui::PushFont(nullptr,ImGui::GetStyle().FontSizeBase*.8f);
        drawLayout();
        if(phoneLandscape)ImGui::PopFont();
    }
    void drawLayout() {
        const auto display=ImGui::GetIO().DisplaySize;
        const bool touch=platform::isTouchDevice();
        const auto in=platform::safeAreaInsets();
        const float kb=platform::softKeyboardHeight();
        const bool portrait=display.y>display.x*1.1f;
        const float em=ImGui::GetFontSize(),pad=em*(touch&&!portrait?.45f:.8f);
        std::vector<markup::ViewRect> occluders;
        bool active=false;ImVec2 textMin{},textMax{};
        const auto trackText=[&]{if(ImGui::IsItemActive()){active=true;textMin=ImGui::GetItemRectMin();textMax=ImGui::GetItemRectMax();}};
        // Narrow screens (phone portrait) stack the composer and shorten labels.
        const bool narrow=display.x<em*34;
        const bool sideTools=touch&&!portrait;
        // Tool buttons shrink to fit one row on a narrow screen (8 buttons with spacing).
        const float topH=ImGui::GetFrameHeight()*(sideTools?1.1f:1.35f)+em*(sideTools?.9f:1.2f)+pad;
        // Phone landscape: tools become a right rail spanning below the top bar to the bottom.
        const float toolSide=sideTools?
            std::min(ImGui::GetFrameHeight()*1.1f,(display.y-in.top-in.bottom-topH-pad-kb-em*1.2f)/8.f-ImGui::GetStyle().ItemSpacing.y):
            std::min(ImGui::GetFrameHeight()*1.35f,(display.x-in.left-in.right-2*pad-em*1.2f)/8.f-ImGui::GetStyle().ItemSpacing.x);
        const float bar=toolSide+em*1.2f;
        const bool shortScreen=display.y<em*22;
        const float composerH=narrow?ImGui::GetFrameHeight()*3.4f+em*1.4f:
            sideTools?ImGui::GetFrameHeight()*1.25f+em*.9f:
            shortScreen?ImGui::GetFrameHeight()*1.6f+em:ImGui::GetFrameHeight()*(touch?2.2f:2.f)+em;
        // Portrait lists mark notes under the frame. A fixed reservation keeps the frame from
        // moving while the user draws (the list scrolls past three marks).
        // Phone landscape (touch, tools on the right rail): short labels in the top bar so the status pill
        // and the frame actions never meet, and the Agent panel starts closed (it opens over the frame).
        const bool compact=narrow||sideTools;
#if defined(AIVERSE_BRIDGE_ORIGIN)
        if(!agentPanelChosen_)agentPanel_=!touch;
#endif
        const std::size_t noteRows=portrait?3:0;
        const float notesH=noteRows?float(noteRows)*(ImGui::GetFrameHeight()+ImGui::GetStyle().ItemSpacing.y)+em+pad:0;
        // 1) Canvas: frozen frame, accent border, redactions and marks.
        ImGui::SetNextWindowPos(ImVec2(0,0));ImGui::SetNextWindowSize(display);
        ImGui::PushStyleColor(ImGuiCol_WindowBg,ImVec4(.05f,.06f,.07f,1));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(0,0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,0);
        ImGui::Begin("MARKUP##debug",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|
            ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoBringToFrontOnFocus|ImGuiWindowFlags_NoScrollWithMouse);
        ImVec2 areaMin(in.left,in.top),areaMax(display.x-in.right,display.y-in.bottom);
        if(portrait) {
            areaMin.y+=ImGui::GetFrameHeight()+pad*2.5f;
            areaMax.y-=bar+composerH+pad*3+kb+notesH;
        } else if(sideTools) {
            // Phone landscape: the frame sits between the top bar, the composer and the tool rail,
            // so no panel covers the picture of the game.
            areaMin.y+=topH;
            areaMax.y-=composerH+pad*2+kb;
            areaMax.x-=bar+pad;
        }
        const ImVec2 area(std::max(1.f,areaMax.x-areaMin.x),std::max(1.f,areaMax.y-areaMin.y));
        const float scale=std::max(0.001f,std::min(area.x/float(key_.width),area.y/float(key_.height)));
        const ImVec2 size(float(key_.width)*scale,float(key_.height)*scale);
        const ImVec2 fitOrigin(areaMin.x+(area.x-size.x)*.5f,portrait?areaMin.y:areaMin.y+(area.y-size.y)*.5f);
        // Frame zoom (wheel, pinch, middle/right or two-finger drag) magnifies the
        // frozen image inside the same frame box; the game camera never moves.
        const markup::ViewRect fit{fitOrigin.x,fitOrigin.y,size.x,size.y};
        if(!(viewKey_==key_)){view_.reset();viewKey_=key_;}
        if(auto v=drawing_.takeView()) {
            if(v->zoom!=1.f)view_.zoomAt(fit,v->zoom,v->focusX,v->focusY);
            if(v->panX!=0||v->panY!=0)view_.pan(fit,v->panX,v->panY);
        }
        const auto shown=view_.apply(fit);
        const ImVec2 origin(float(shown.x),float(shown.y));
        const ImVec2 fitSize=size;
        const ImVec2 viewSize(float(shown.width),float(shown.height));
        auto* dl=ImGui::GetWindowDrawList();
        dl->PushClipRect(fitOrigin,ImVec2(fitOrigin.x+fitSize.x,fitOrigin.y+fitSize.y),true);
        dl->AddImage(ImTextureID((showPreview_&&previewTexture_.valid()?previewTexture_:texture_).id),origin,ImVec2(origin.x+viewSize.x,origin.y+viewSize.y));
        ImGui::SetCursorScreenPos(fitOrigin);
        ImGui::Dummy(fitSize);
        const bool surfaceVisible=ImGui::IsItemVisible();
        const auto rectOf=[&](markup::Point a,markup::Point b) {
            dl->AddRectFilled(ImVec2(origin.x+std::min(a.x,b.x)*viewSize.x,origin.y+std::min(a.y,b.y)*viewSize.y),
                              ImVec2(origin.x+std::max(a.x,b.x)*viewSize.x,origin.y+std::max(a.y,b.y)*viewSize.y),IM_COL32(0,0,0,255));
        };
        for(const auto& r:redactions_.rects())rectOf(r.a,r.b);
        if(redactStart_&&redactEnd_)rectOf(*redactStart_,*redactEnd_);
        if(!showPreview_) {
            int n=0;
            for (const auto& s:session_.strokes()) stroke(dl,s,origin,viewSize,++n);
            if (session_.activeStroke()) stroke(dl,*session_.activeStroke(),origin,viewSize,n+1);
        }
        dl->PopClipRect();
        dl->AddRect(ImVec2(fitOrigin.x-1.5f,fitOrigin.y-1.5f),ImVec2(fitOrigin.x+fitSize.x+1.5f,fitOrigin.y+fitSize.y+1.5f),
            showPreview_?IM_COL32(130,181,255,255):Accent,0,0,3.f);
        ImGui::End();
        ImGui::PopStyleVar(2);ImGui::PopStyleColor();

        // 1b) A text field per mark: floating tags beside marks, or a list under the frame in portrait.
        if(!showPreview_) {
            const auto& strokes=session_.strokes();
            noteBuf_.resize(strokes.size());
            // x beside each mark's note deletes that one mark (desktop and touch alike); applied after the loop.
            std::optional<std::size_t> removeMark;
            const auto noteField=[&](std::size_t i,float width) {
                char del[40];std::snprintf(del,sizeof del,"\xC3\x97##markup-del%zu",i);
                if(ImGui::Button(del,ImVec2(ImGui::GetFrameHeight(),ImGui::GetFrameHeight())))removeMark=i;
                if(ImGui::IsItemHovered())ImGui::SetTooltip("Delete mark %zu",i+1);
                ImGui::SameLine(0,em*.25f);
                if(width>0)width=std::max(em*4,width-ImGui::GetFrameHeight()-em*.25f);
                auto& buf=noteBuf_[i];
                char id[40];std::snprintf(id,sizeof id,"##note%zu",i);
                char hint[40];std::snprintf(hint,sizeof hint,"What to change at %zu?",i+1);
                ImGui::SetNextItemWidth(width);
                // The session owns the text: undo or a new frame resets the field.
                if(std::string_view(buf.data())!=strokes[i].note)
                    std::snprintf(buf.data(),buf.size(),"%s",strokes[i].note.c_str());
                ImGui::PushStyleColor(ImGuiCol_FrameBg,ImVec4(0,0,0,.25f));
                if(ImGui::InputTextWithHint(id,hint,buf.data(),buf.size())&&!session_.setNote(key_,i,buf.data()))
                    status_="Mark note: one line, up to 512 bytes.";
                ImGui::PopStyleColor();
                trackText();
            };
            const auto badge=[&](std::size_t i) {
                const float r=em*.62f;
                const auto p=ImGui::GetCursorScreenPos();
                const float h=ImGui::GetFrameHeight();
                auto* wdl=ImGui::GetWindowDrawList();
                wdl->AddCircleFilled(ImVec2(p.x+r,p.y+h*.5f),r,Accent);
                char label[24];std::snprintf(label,sizeof label,"%zu",i+1);
                const auto ts=ImGui::CalcTextSize(label);
                wdl->AddText(ImVec2(p.x+r-ts.x*.5f,p.y+(h-ts.y)*.5f),IM_COL32_WHITE,label);
                ImGui::Dummy(ImVec2(r*2,h));ImGui::SameLine();
            };
            if(portrait) {
                Glass g("##markup-notes",ImVec2(in.left+pad,fitOrigin.y+fitSize.y+pad*.6f),ImVec2(0,0),occluders,
                        ImVec2(display.x-in.left-in.right-2*pad,notesH-pad));
                // Newest mark first, so the field for the mark just drawn is always visible.
                for(std::size_t k=strokes.size();k-->0;){badge(k);noteField(k,-1);}
                if(strokes.empty())ImGui::TextDisabled("Draw a mark: each one gets its own note here.");
            } else {
                const float w=std::min(em*13,display.x*.3f);
                for(std::size_t i=0;i<strokes.size();++i) {
                    const auto b=markup::bounds(strokes[i]);
                    if(!b)continue;
                    const auto& s=strokes[i];
                    const bool corner=s.tool==markup::Tool::Rectangle||s.tool==markup::Tool::Ellipse;
                    const ImVec2 at=corner?ImVec2(origin.x+float(b->left)*viewSize.x,origin.y+float(b->top)*viewSize.y):
                        ImVec2(origin.x+s.points.front().x*viewSize.x,origin.y+s.points.front().y*viewSize.y);
                    // A mark zoomed out of view hides its tag until it is visible again.
                    if(at.x<fitOrigin.x-1||at.y<fitOrigin.y-1||at.x>fitOrigin.x+fitSize.x+1||at.y>fitOrigin.y+fitSize.y+1)continue;
                    const float x=std::clamp(at.x+em*.9f,in.left+pad,display.x-in.right-pad-w-em);
                    const float y=std::max(in.top+ImGui::GetFrameHeight()*2+pad*2,at.y-em*.3f);
                    char id[40];std::snprintf(id,sizeof id,"##markup-note%zu",i);
                    Glass g(id,ImVec2(x,y),ImVec2(0,1),occluders,ImVec2(0,0),.82f);
                    noteField(i,w);
                }
            }
            if(removeMark&&session_.removeStroke(key_,*removeMark)) {
                noteBuf_.erase(noteBuf_.begin()+std::ptrdiff_t(*removeMark));
                status_="Mark "+std::to_string(*removeMark+1)+" deleted.";
            }
        }
        // Frame zoom level; tapping it fits the frame again. Narrow screens show it on the frame corner.
        const auto zoomChip=[&] {
            char zoom[40];std::snprintf(zoom,sizeof zoom,"%d%% \xC3\x97##markup-zoom",int(view_.zoom*100.f+.5f));
            if(ImGui::SmallButton(zoom))view_.reset();
            if(ImGui::IsItemHovered())ImGui::SetTooltip("Frame zoom only; the game camera is unchanged. Click to fit.");
        };
        if(view_.zoomed()&&narrow) {
            Glass g("##markup-zoom-chip",ImVec2(fitOrigin.x+pad*.5f,fitOrigin.y+pad*.5f),ImVec2(0,0),occluders);
            zoomChip();
        }
        // 2) Status pill (top-left): mode, pause, tick, evidence chip.
        bool close=false;
        {
            Glass g("##markup-status",ImVec2(in.left+pad,in.top+pad),ImVec2(0,0),occluders);
            dot(Accent);
            if(compact)ImGui::TextUnformatted("MARKUP");
            else if(tick_)ImGui::Text("MARKUP \xC2\xB7 paused \xC2\xB7 tick %llu",static_cast<unsigned long long>(*tick_));
            else ImGui::TextUnformatted("MARKUP \xC2\xB7 paused");
            const auto ev=evidence();
            const auto ok=std::count_if(ev.begin(),ev.end(),[](const auto& v){return v.second;});
            ImGui::SameLine(0,em);
            dot(ok?IM_COL32(111,220,154,255):IM_COL32(107,115,128,255));
            ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(.67f,.71f,.76f,1));
            char chip[48];std::snprintf(chip,sizeof chip,compact?"%d/%zu":"%d/%zu evidence",int(ok),ev.size());
            ImGui::TextUnformatted(chip);
            ImGui::PopStyleColor();
            const bool hovered=ImGui::IsItemHovered();
            if((touch&&ImGui::IsItemClicked())||(!touch&&ImGui::IsItemClicked()))showEvidence_=!showEvidence_;
            if(hovered||showEvidence_) {
                ImGui::BeginTooltip();
                for(const auto& [text,on]:ev){dot(on?IM_COL32(111,220,154,255):IM_COL32(107,115,128,255));ImGui::TextUnformatted(text.c_str());}
                ImGui::EndTooltip();
            }
            if(view_.zoomed()&&!narrow){ImGui::SameLine(0,em);zoomChip();}
            if(showPreview_)ImGui::TextUnformatted("After image (read-only; marks and copy refer to before)");
        }
        // 3) Frame actions (top-right): refresh, before/after, agent panel, close.
        {
            Glass g("##markup-frame",ImVec2(display.x-in.right-pad,in.top+pad),ImVec2(1,0),occluders);
            // Narrow screens: smaller actions so they clear the status pill.
            const float h=ImGui::GetFrameHeight()*(compact?1.1f:1.35f);
            if(clipIndex_<0&&iconButton("##refresh",Icon::Refresh,false,"Refresh paused frame",h)&&!refreshShot_&&!session_.activeStroke()
#if defined(AIVERSE_BRIDGE_ORIGIN)
               &&patchSession_.phase()!=livepatch::Phase::Staged&&patchAction_==PatchAction::None
#endif
              ) {
                if(authority_.canRefreshPresentation&&authority_.canRefreshPresentation())refreshRequested_=true;
                else status_="Paused presentation refresh unavailable in this session.";
            }
            ImGui::SameLine();
            if(previewTexture_.valid()) {
                if(ImGui::Button(showPreview_?"Before":"After",ImVec2(0,h))){applyDrawing(drawing_.clear());showPreview_=!showPreview_;}
                ImGui::SameLine();
            }
#if defined(AIVERSE_BRIDGE_ORIGIN)
            // The font has no arrow glyphs (a box with "?" on phones): draw the open/closed triangle.
            if(ImGui::Button("Agent    ##agent",ImVec2(0,h))){agentPanel_=!agentPanel_;agentPanelChosen_=true;}
            {
                const auto mn=ImGui::GetItemRectMin(),mx=ImGui::GetItemRectMax();
                const float t=em*.28f,cx=mx.x-ImGui::GetStyle().FramePadding.x-t,cy=(mn.y+mx.y)*.5f;
                const ImU32 c=ImGui::GetColorU32(ImGuiCol_Text);
                if(agentPanel_)ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(cx-t,cy+t*.5f),ImVec2(cx+t,cy+t*.5f),ImVec2(cx,cy-t*.6f),c);
                else ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(cx-t,cy-t*.5f),ImVec2(cx+t,cy-t*.5f),ImVec2(cx,cy+t*.6f),c);
            }
            ImGui::SameLine();
#endif
            if(cameraAllowed()) {
                if(compact?iconButton("##camera",Icon::Camera,false,"Move the map camera",h):ImGui::Button("Camera",ImVec2(0,h)))startCamera();
                if(!compact&&ImGui::IsItemHovered())ImGui::SetTooltip("Move the map camera (match stays paused), then capture a new frame. Resume puts the camera back.");
                ImGui::SameLine();
            }
            close=ImGui::Button(compact?"Resume":"Close & resume",ImVec2(0,h));
        }
        // 4) Clip scrubber (only when frames were recorded).
        const float composerBottom=display.y-in.bottom-pad-kb;
        const float toolbarBottom=composerBottom-composerH-pad;
        if(clip_.size()) {
            Glass g("##markup-clip",ImVec2(display.x*.5f,(sideTools?toolbarBottom+composerH*0:toolbarBottom-bar-pad)),ImVec2(.5f,1),occluders,
                    ImVec2(std::min(display.x-2*pad,em*30),0));
            int pick=clipIndex_<0?int(clip_.size()):clipIndex_;
            ImGui::SetNextItemWidth(-1);
            if(ImGui::SliderInt("##clip",&pick,0,int(clip_.size()),pick>=int(clip_.size())?"live":"clip frame %d"))
                clipSelect_=pick>=int(clip_.size())?-1:pick;
            if(const auto* f=clipIndex_>=0?clip_.at(std::size_t(clipIndex_)):nullptr)
                ImGui::Text("serial %llu, tick %s, %.2f s before live",static_cast<unsigned long long>(f->serial),
                    f->tick?std::to_string(*f->tick).c_str():"unknown",clip_.at(clip_.size()-1)->seconds-f->seconds);
        }
        // 5) Tools: bottom-centre bar (desktop, portrait) or right rail (touch landscape).
        {
            const ImVec2 pos=sideTools?ImVec2(display.x-in.right-pad,in.top+topH):ImVec2(display.x*.5f,toolbarBottom);
            Glass g("##markup-tools",pos,sideTools?ImVec2(1,0):ImVec2(.5f,1),occluders);
            const auto next=[&]{if(!sideTools)ImGui::SameLine();};
            const auto tool=[&](const char* id,Icon icon,markup::Tool t,const char* tip) {
                if(iconButton(id,icon,!redactMode_&&tool_==t,tip,toolSide)){tool_=t;redactMode_=false;}
                next();
            };
            tool("##pen",Icon::Pen,markup::Tool::Pen,"Pen");
            tool("##box",Icon::Box,markup::Tool::Rectangle,"Box");
            tool("##oval",Icon::Oval,markup::Tool::Ellipse,"Oval");
            tool("##arrow",Icon::Arrow,markup::Tool::Arrow,"Arrow");
            if(iconButton("##redact",Icon::Redact,redactMode_,"Redact (paint over private pixels)",toolSide))redactMode_=!redactMode_;
            next();
            if(iconButton("##undo",Icon::Undo,false,redactMode_?"Undo redaction":"Undo",toolSide)) {
                if(redactMode_)redactions_.undoRect();else session_.undo(key_);
            }
            next();
            bool clip=clipOn_;
            if(iconButton("##clip",Icon::Clip,clip,clipOn_?"Stop clip recording":"Record clip",toolSide)) {
                clipOn_=!clipOn_;if(!clipOn_)clipClearPending_=true;
            }
        }
        // 6) Composer: the comment and the primary action.
        {
            const float railW=sideTools?bar+pad:0;
            const float w=sideTools?display.x-in.left-in.right-2*pad-railW:
                std::min(display.x-in.left-in.right-2*pad,portrait?1e9f:std::max(em*28,display.x*.55f));
            Glass g("##markup-composer",sideTools?ImVec2(in.left+pad,composerBottom):ImVec2(display.x*.5f,composerBottom),
                    sideTools?ImVec2(0,1):ImVec2(.5f,1),occluders,ImVec2(w,composerH));
            const float bh=ImGui::GetFrameHeight()*(sideTools?1.1f:shortScreen?1.15f:touch?1.6f:1.45f);
            const char* primary=
#if defined(AIVERSE_BRIDGE_ORIGIN)
                bridge_.paired()&&clipIndex_<0?nullptr:
#endif
                "Copy for agent";
            const float primaryW=primary?ImGui::CalcTextSize(primary).x+em*2.2f:0;
            const float moreW=bh;
            const float spacing=ImGui::GetStyle().ItemSpacing.x;
            // Wide: [comment][...][primary] in one row. Narrow: comment above, buttons below.
            const float inputW=narrow?ImGui::GetContentRegionAvail().x:
                std::max(em*4,ImGui::GetContentRegionAvail().x-primaryW-moreW-spacing*2);
            const float inputH=narrow?ImGui::GetContentRegionAvail().y-bh-ImGui::GetStyle().ItemSpacing.y:ImGui::GetContentRegionAvail().y;
            const auto start=ImGui::GetCursorScreenPos();
            ImGui::PushStyleColor(ImGuiCol_FrameBg,ImVec4(0,0,0,0));
            ImGui::InputTextMultiline("##comment",comment_.data(),comment_.size(),ImVec2(inputW,inputH));
            ImGui::PopStyleColor();
            trackText();
            if(!comment_[0]&&!ImGui::IsItemActive()) {
                const char* hint=narrow?"Overall comment (optional)":"Overall comment for the agent (each mark also has its own note)";
                ImGui::GetWindowDrawList()->AddText(ImVec2(start.x+ImGui::GetStyle().FramePadding.x,start.y+ImGui::GetStyle().FramePadding.y),
                    IM_COL32(143,153,168,255),hint);
            }
            session_.setComment(key_,comment_.data());
            float y;
            if(narrow) {
                y=ImGui::GetCursorPosY();
                const float pw=primary?ImGui::GetContentRegionAvail().x-moreW-spacing:0;
                if(ImGui::Button("...##more",ImVec2(moreW,bh)))ImGui::OpenPopup("##markup-more");
                if(primary){ImGui::SameLine();if(accentButton(primary,ImVec2(pw,bh)))copyForAgent();}
            } else {
                ImGui::SameLine();
                y=ImGui::GetCursorPosY()+(ImGui::GetContentRegionAvail().y-bh)*.5f;
                ImGui::SetCursorPosY(y);
                if(ImGui::Button("...##more",ImVec2(moreW,bh)))ImGui::OpenPopup("##markup-more");
                if(primary){ImGui::SameLine();ImGui::SetCursorPosY(y);if(accentButton(primary,ImVec2(primaryW,bh)))copyForAgent();}
            }
            (void)y;
            if(ImGui::BeginPopup("##markup-more")) {
                const bool scrubEdited=ImGui::InputTextWithHint("##scrub","Scrub words (comma separated)",scrubTerms_.data(),scrubTerms_.size());
                trackText();
                if(scrubEdited&&!redactions_.setTerms(scrubTerms_.data()))
                    status_="Scrub words: up to 16, each 2..128 characters.";
                if(ImGui::Selectable("Copy for agent (text)",false,ImGuiSelectableFlags_NoAutoClosePopups))copyForAgent();
                if(ImGui::Selectable("Copy image",false,ImGuiSelectableFlags_NoAutoClosePopups))copyImage();
                if(reproPoint_&&clipIndex_<0&&authority_.traceOwner&&authority_.traceLanguage)
                    if(auto* sim=authority_.traceOwner();sim&&!sim->hasCommandSink()&&
                       sim->stateRestoreSerial()==reproPoint_->restoreSerial&&sim->tick()==reproPoint_->tick)
                        causesView_.draw(*sim,*reproPoint_,authority_.traceLanguage(),[&]{return markedEntity();});
                if(reproPoint_&&clipIndex_<0)ImGui::Checkbox("Include repro (replay to this frame)",&includeRepro_);
                if(ImGui::Selectable("Save bundle",false,ImGuiSelectableFlags_NoAutoClosePopups)) {
                    auto a=session_.snapshot(key_);
                    if (!a) status_="Draw a mark and describe the change (mark note or comment) first.";
                    else if (!saveBundle(*a)) status_="Bundle export failed.";
                }
                if(clip_.size()||clipPerf_.requested){
                    ImGui::Separator();
                    constexpr double MiB=1024.0*1024.0;
                    ImGui::TextDisabled("Clip RGBA payload: %.2f / %.2f MiB (peak %.2f), %zu frames",
                        clip_.bytes()/MiB,clip_.limits().maxBytes/MiB,clipPerf_.peakRingBytes/MiB,clip_.size());
                    ImGui::TextDisabled("Clip requests %llu, stored %llu, discarded %llu, timeout %llu",
                        static_cast<unsigned long long>(clipPerf_.requested),static_cast<unsigned long long>(clipPerf_.accepted),
                        static_cast<unsigned long long>(clipPerf_.rejected),static_cast<unsigned long long>(clipPerf_.timedOut));
                    ImGui::TextDisabled("Readback observed %.2f ms (peak input %.2f MiB); CPU downscale %.2f ms (peak %.2f)",
                        clipPerf_.lastReadbackMs,clipPerf_.peakReadbackBytes/MiB,clipPerf_.lastDownscaleMs,clipPerf_.peakDownscaleMs);
                    ImGui::TextDisabled("Host wall time and RGBA payload only; not GPU time or process memory.");
                }
                const auto p=ImGui::GetWindowPos(),s=ImGui::GetWindowSize();
                occluders.push_back({p.x,p.y,s.x,s.y});
                ImGui::EndPopup();
            }
        }
#if defined(AIVERSE_BRIDGE_ORIGIN)
        // 7) Agent panel: pairing, Send to Agent, proposals, developer edits and history.
        if(agentPanel_) {
            const float top=sideTools?in.top+topH:in.top+pad*2+ImGui::GetFrameHeight()*1.35f+em;
            const ImVec2 sz=portrait?ImVec2(display.x-in.left-in.right-2*pad,std::max(em*8,toolbarBottom-bar-pad-top)):
                ImVec2(std::min(em*24,display.x*.4f),std::max(em*8,(sideTools?composerBottom-composerH:toolbarBottom-bar)-pad-top));
            // Phone landscape: left of the tool rail, never over it.
            Glass g("##markup-agent",ImVec2(display.x-in.right-pad-(sideTools?bar+pad:0.f),top),ImVec2(1,0),occluders,sz,.92f);
            if(clipIndex_<0)drawBridge(active,textMin,textMax);
            else ImGui::TextWrapped("Historical clip: local copy/save only; return to live frame for Agent Bridge and edits.");
        }
#endif
        // 8) Status toast under the top bar; it fades out after a few seconds (status_ is kept).
        if(status_!=toastText_){toastText_=status_;toastAt_=std::chrono::steady_clock::now();}
        if(!status_.empty()&&std::chrono::steady_clock::now()-toastAt_<std::chrono::seconds(5)) {
            Glass g("##markup-toast",ImVec2(display.x*.5f,in.top+topH),ImVec2(.5f,0),occluders,ImVec2(0,0),.92f);
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+std::min(display.x-4*pad,em*30));
            ImGui::TextUnformatted(status_.c_str());
            ImGui::PopTextWrapPos();
        }
        if (touch && active!=textInput_) {
            if (active) platform::startTextInput({textMin.x,textMin.y,textMax.x-textMin.x,textMax.y-textMin.y});
            else platform::stopTextInput();
            textInput_=active;
        }
        drawing_.setOccluders(std::move(occluders));
#if defined(AIVERSE_MARKUP_TRACE_TEST)
        if(hostFixture_)hostView_=shown;
#endif
        applyDrawing(drawing_.surface(key_,shown,
            !showPreview_&&!refreshRequested_&&!refreshShot_&&surfaceVisible,fit));
#if defined(AIVERSE_BRIDGE_ORIGIN)
        if(e2e_.resume){e2e_.resume=false;close=true;}
#endif
        if (close) leave();
    }
    // Live camera mode (presentation only; the match stays paused, the tick never advances).
    bool cameraAllowed() const {
        return authority_.cameraAvailable&&authority_.cameraSnapshot&&authority_.cameraNavigate&&
            authority_.cameraAvailable()&&gate_.canDraw(epoch_,authority_.paused())&&
            clipIndex_<0&&!refreshRequested_&&!refreshShot_&&!session_.activeStroke()
#if defined(AIVERSE_BRIDGE_ORIGIN)
            &&!patchSessionOpen_&&patchAction_==PatchAction::None&&!localProposal_
#endif
            ;
    }
    void startCamera() {
        if(!cameraAllowed())return;
        auto back=authority_.cameraSnapshot();
        if(!back){status_="Camera unavailable for this map.";return;}
        if(!cameraHome_)cameraHome_=authority_.cameraSnapshot();
        cameraBack_=std::move(back);
        applyDrawing(drawing_.clear());
        if(textInput_){platform::stopTextInput();textInput_=false;}
        showPreview_=false;redactStart_.reset();redactEnd_.reset();
        cameraMode_=true;cameraDrag_.reset();
    }
    // Back: the camera returns to where this visit started; the frozen frame and marks stay.
    void cancelCamera() {
        applyDrawing(drawing_.clear());
        cameraMode_=false;cameraDrag_.reset();
        if(cameraBack_){(void)cameraBack_();cameraBack_={};}
    }
    // Capture: a new frozen frame of the paused match from the moved camera.
    void captureCamera() {
        applyDrawing(drawing_.clear());
        if(!gate_.requestRefresh(key_,authority_.paused())){status_="New frame unavailable; camera kept.";return;}
        armCapture();
        cameraMode_=false;cameraDrag_.reset();cameraBack_={};
        forgetFrameState();
        status_="Captured a new frame from the moved camera.";toastAt_=std::chrono::steady_clock::now();
    }
    // Frame-local state belongs to the old image; the comment and scrub words stay.
    void forgetFrameState() {
        session_.invalidate();key_={};
        redactions_.clear();redactStart_.reset();redactEnd_.reset();
        pixelOwnership_.reset();opaqueReadback_.reset();sceneContext_.reset();
        uiCoverage_.reset();reactiveCoverage_.reset();postExecution_.reset();reproPoint_.reset();perf_.reset();
        refreshShot_.reset();
#if defined(AIVERSE_BRIDGE_ORIGIN)
        bridge_.forgetFrame();
        editTarget_.clear();fieldEdits_.clear();editSchema_.reset();editRemove_=false;
#endif
    }
#if defined(AIVERSE_BRIDGE_ORIGIN)
    // Next edit on the same pause (4.1.0 "a whole new game in this mode"): after a patch was accepted, rolled
    // back, rejected or failed, close that LivePatch session (as Resume does, without a tick), capture the current
    // paused frame again (it shows the accepted edits) and start a new mark + comment + Send to Agent on it.
    bool nextEditAllowed() const {
        return patchUsed_&&patchSession_.phase()==livepatch::Phase::Idle&&!bridge_.busy()&&!bridge_.receiptPending()&&
            !refreshRequested_&&!refreshShot_&&patchAction_==PatchAction::None&&!localProposal_&&clipIndex_<0&&
            !cameraMode_&&gate_.canDraw(epoch_,authority_.paused());
    }
    bool nextEdit() {
        if(!nextEditAllowed())return false;
        if(patchSessionOpen_) {
            if(patchSession_.close(patchBarrier())!=livepatch::Result::Ok){status_="LivePatch scope changed; recovery required.";return false;}
            patchSessionOpen_=false;
        }
        applyDrawing(drawing_.clear());
        if(!gate_.requestRefresh(key_,authority_.paused())){status_="New frame unavailable.";return false;}
        armCapture();
        patchUsed_=false;patchPreviewCaptured_=false;showPreview_=false;
        forgetFrameState();
        comment_.fill(0);
        ++editsThisPause_;
        status_="Next edit: mark the new frame and send it to the agent (the game stays paused).";
        toastAt_=std::chrono::steady_clock::now();
        return true;
    }
#endif
    void applyCameraView() {
        auto v=drawing_.takeView();
        if(!v||!authority_.cameraNavigate)return;
        const float cx=float(cameraRect_.x+cameraRect_.width*.5),cy=float(cameraRect_.y+cameraRect_.height*.5);
        const bool focus=v->zoom!=1.f;
        (void)authority_.cameraNavigate(v->panX,v->panY,v->zoom,focus?v->focusX:cx,focus?v->focusY:cy);
    }
    void drawCameraBar(gfx::Device& dev) {
        ContextScope scope;
        if(!ensureLayer(dev))return;
        layer_.newFrame(1./60.);
        const auto display=ImGui::GetIO().DisplaySize;
        const auto in=platform::safeAreaInsets();
        const float em=ImGui::GetFontSize(),pad=em*.8f;
        const bool touch=platform::isTouchDevice();
        std::vector<markup::ViewRect> occluders;
        bool resume=false;
        auto* fg=ImGui::GetForegroundDrawList();
        fg->AddRect(ImVec2(1.5f,1.5f),ImVec2(display.x-1.5f,display.y-1.5f),IM_COL32(130,181,255,255),0,0,3.f);
        {
            Glass g("##markup-camera",ImVec2(display.x*.5f,display.y-in.bottom-pad),ImVec2(.5f,1),occluders);
            dot(IM_COL32(130,181,255,255));
            ImGui::TextUnformatted(touch?"Camera \xC2\xB7 drag, pinch to zoom":"Camera \xC2\xB7 drag, wheel to zoom");
            const float h=ImGui::GetFrameHeight()*1.35f;
            const auto marks=session_.strokes().size();
            if(marks){
                ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(.67f,.71f,.76f,1));
                ImGui::Text("Capture replaces this frame and its %zu mark%s.",marks,marks==1?"":"s");
                ImGui::PopStyleColor();
            }
            ImGui::PushStyleColor(ImGuiCol_Button,ImGui::ColorConvertU32ToFloat4(Accent));
            if(ImGui::Button("Capture frame",ImVec2(0,h)))captureCamera();
            ImGui::PopStyleColor();
            ImGui::SameLine();
            if(ImGui::Button("Back",ImVec2(0,h)))cancelCamera();
            if(ImGui::IsItemHovered())ImGui::SetTooltip("Return to the frozen frame; the camera goes back.");
            ImGui::SameLine();
            resume=ImGui::Button("Resume",ImVec2(0,h));
        }
        cameraRect_={0,0,display.x,display.y};
        drawing_.setOccluders(std::move(occluders));
        if(cameraMode_)applyDrawing(drawing_.surface(key_,cameraRect_,true,cameraRect_));
        gfx::PassDesc pass;pass.clearColorEnabled=false;pass.clearDepthEnabled=false;
        dev.beginPass(pass);layer_.render();dev.endPass();
        if(resume)leave();
    }
    void copyForAgent() {
        auto a=session_.snapshot(key_);
        if (a) {
            const auto text=taskText(*a);
            if (text) {platform::setClipboardText(*text);status_=std::string(platform::name())=="linux" ? "Linux clipboard may be process-local; external paste is not verified." : "Text copy requested. Paste in your chat."; }
        } else status_="Draw a mark and describe the change (mark note or comment) first.";
    }
    void copyImage() {
        std::vector<std::uint8_t> png;
        if (session_.strokes().empty() || session_.activeStroke()) status_="Finish a mark first.";
        else if (!encodeImage(session_.strokes(),png)) status_="Image encoding failed.";
        else if (platform::setClipboardPng(png)) status_="Image clipboard requested. Paste as an attachment.";
        else status_="Image clipboard unavailable; use Save bundle.";
    }
    Authority authority_;
    MarkupShortcutInput shortcuts_;
    MarkupDrawingInput drawing_;
    // Zoom/pan of the frozen image only; reset for every new frame.
    MarkupView view_;
    markup::FrameKey viewKey_{};
    // Live camera mode: restorers for the camera before MARKUP (Resume) and before this camera visit (Back).
    bool cameraMode_=false;
    std::function<bool()> cameraHome_,cameraBack_;
    std::optional<ImVec2> cameraDrag_;
    markup::ViewRect cameraRect_{};
    bool shortcutProfileLoaded_=false;
#if defined(AIVERSE_BRIDGE_ORIGIN)
    agent_bridge::DeviceClient bridge_;
    livepatch::Session patchSession_;
    bool patchSessionOpen_=false,patchUsed_=false,patchPreviewCaptured_=false;
    int editsThisPause_=0;
    bool nextEditRequested_=false;
    PatchAction patchAction_=PatchAction::None;
    std::string patchActionId_;
    std::array<char,33> pairingCode_{};
    std::array<char,256> originText_{};
    bool originEdited_=false;
    struct FieldEdit {bool include=false;std::array<double,3> value{};};
    std::optional<LocalProposal> localProposal_;
    markup::EditHistory history_;
    std::optional<markup::EditSchema> editSchema_;
    std::string editTarget_;
    std::vector<FieldEdit> fieldEdits_;
    bool editRemove_=false;
    std::array<char,65> spawnType_{};
    int spawnOwner_=0;
    std::array<double,3> spawnPoint_{};
#endif
    markup::PauseGate gate_;
    markup::Session session_;
    markup::FrameKey key_;
    markup::Tool tool_=markup::Tool::Pen;
    std::uint64_t epoch_=0;
    std::optional<std::uint64_t> tick_,mapIndex_;
    std::optional<markup::SceneContext> sceneContext_;
    MarkupCausesView causesView_;
    std::optional<markup::ReproPoint> reproPoint_;
    std::optional<markup::PerfFrame> perf_;
    markup::ClipRing clip_;
    markup::ClipPerfCounters clipPerf_;
    std::shared_ptr<Shot> clipShot_;
    markup::ClipSubmissions clipSubmissions_;
    std::optional<std::uint64_t> liveTick_;
    double clipRequested_=0;
    bool clipOn_=false,clipClearPending_=false;
    int clipIndex_=-1;
    std::optional<int> clipSelect_;
    markup::FrameKey liveKey_;
    std::vector<std::uint8_t> liveOriginal_;
    gfx::TextureHandle liveTexture_;
    std::chrono::steady_clock::time_point perfWaitStarted_;
    bool gpuTimeline_=false;
    markup::Redactions redactions_;
    std::optional<markup::Point> redactStart_,redactEnd_;
    bool redactMode_=false;
    std::array<char,512> scrubTerms_{};
    bool includeRepro_=false;
    std::optional<markup::PixelOwnership> pixelOwnership_;
    markup::OpaqueMetadataReadback::Ptr opaqueReadback_;
    std::optional<markup::UiCoverage> uiCoverage_;
    std::shared_ptr<markup::ReactiveCoverage> reactiveCoverage_;
    std::optional<markup::PostExecution> postExecution_;
    std::vector<std::uint8_t> original_;
    std::shared_ptr<Shot> shot_;
    std::chrono::steady_clock::time_point requested_;
    gfx::TextureHandle texture_,previewTexture_;
    markup::FrameKey previewKey_;
    std::shared_ptr<Shot> refreshShot_;
    std::chrono::steady_clock::time_point refreshStarted_;
    bool refreshRequested_=false,showPreview_=false;
    render::ImGuiLayer layer_;
    bool initialized_=false,layerCreated_=false,textInput_=false,cleanupPending_=false,focused_=true,showEvidence_=false;
#if defined(AIVERSE_BRIDGE_ORIGIN)
    bool agentPanel_=true;
    bool agentPanelChosen_=false;   // until the user toggles it: open on desktop, closed on touch screens
#endif
    std::array<char,markup::Session::MaxCommentBytes+1> comment_{};
    std::vector<std::array<char,markup::MaxNoteBytes+1>> noteBuf_;
    std::string status_,toastText_;
    std::function<bool()> pauseAsync_;
    std::function<void()> patchAccepted_;
    bool pauseWaiting_=false;
    std::chrono::steady_clock::time_point pauseWaitStarted_{};
    std::chrono::steady_clock::time_point toastAt_{};
};
} // namespace aiverse::client
#endif
