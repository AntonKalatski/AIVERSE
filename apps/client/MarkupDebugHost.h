#pragma once
// Standalone development-build adapter. The engine model is independent of
// the game host; callers supply the existing local pause authority.
#if !defined(NDEBUG)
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
#include "engine/platform/EnhancedInputProfileIO.h"
#include "imgui.h"
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstdio>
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
    };
    void bind(Authority a) {
        authority_=std::move(a);
#if defined(AIVERSE_BRIDGE_ORIGIN)
        e2e_.on=std::getenv("AIVERSE_MARKUP_E2E")!=nullptr;
#endif
    }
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
        if(!verified || !gate_.canDraw(epoch_,authority_.paused()) ||
           !tick_ || authority_.tick()!=tick_ || !dev.frameSerial() ||
           dev.frameSerial()<=key_.serial) {
            status_="Paused presentation refresh refused or failed.";
            return;
        }
        auto shot=std::make_shared<Shot>();
        refreshShot_=shot;refreshStarted_=std::chrono::steady_clock::now();
        const auto expected=dev.frameSerial(),epoch=epoch_;
        dev.captureNextFrameTagged([shot,expected,epoch](std::uint64_t serial,int w,int h,
                                             std::vector<std::uint8_t> rgba){
            std::lock_guard lock(shot->mutex);
            if(serial==expected&&w>0&&h>0&&w<=4096&&h<=4096&&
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
        if(routed.consumed)return true;
        if(!modal)return false;
        if (initialized_) {ContextScope scope;layer_.handleEvent(e);}
        // Keep gameplay pointer, keyboard, touch and text events isolated.
        return e.type!=E::QuitRequested && e.type!=E::OpenFile;
    }

    // Return true when the frozen image replaces normal gameplay rendering.
    // Called inside the platform frame but before any render pass.
    bool frame(gfx::Device& dev, double dt) {
        pollGpuTimeline(dev);
        pollClip();
        if (!gate_.blocksGameplayInput()) {
#if defined(AIVERSE_BRIDGE_ORIGIN)
            bridge_.update({},{}); // drain terminal receipt retries after resume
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
                else std::fputs("[markup] GPU retirement unavailable; retry after next activation\n",stderr);
            }
            return false;
        }
        ContextScope scope;
        if (!authority_.controllable() || !authority_.paused()) {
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
                    if (!ready.valid() || pixels.size()!=std::size_t(ready.width)*ready.height*4 ||
                        !gate_.frameReady(ready,true)) { leave(); return false; }
                    // Capture is straight RGBA8; screenshot alpha is not UI coverage.
                    for (std::size_t i=3;i<pixels.size();i+=4) pixels[i]=255;
                    gfx::TextureDesc desc;
                    desc.width=int(ready.width);desc.height=int(ready.height);
                    desc.data=pixels.data();desc.label="MARKUP frozen frame";
                    texture_=dev.createTexture(desc);
                    if (!texture_.valid()) { leave(); return false; }
                    if (!ensureLayer(dev)) { leave(); return false; }
                    key_=ready;session_.beginFrame(key_);
                    if(sceneContext_ && !markup::validSceneContext(*sceneContext_,key_)) sceneContext_.reset();
                    if(uiCoverage_&&!uiCoverage_->matches(key_))uiCoverage_.reset();
                    if(reactiveCoverage_&&reactiveCoverage_->frame!=key_)reactiveCoverage_.reset();
                    if(postExecution_&&!postExecution_->matches(key_))postExecution_.reset();
                    original_=std::move(pixels);
                } else if (std::chrono::steady_clock::now()-requested_>std::chrono::seconds(5)) {
                    leave();return false;
                }
            }
        }
        if (!gate_.canDraw(epoch_,authority_.paused()) || !texture_.valid()) {
            // AwaitFrame has exactly one game submission. While its readback
            // is pending, no ordinary game frame may run again.
            if(shot_) {gfx::PassDesc p;dev.beginPass(p);dev.endPass();return true;}
            return false;
        }
        if(refreshRequested_)return false;
#if defined(AIVERSE_BRIDGE_ORIGIN)
        if(clipIndex_<0){
            bridge_.update(key_,authority_.tick());
            processPatchAction();
            if(e2e_.on)e2eStep();
        }else bridge_.update({},{});
        if(refreshRequested_)return false;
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
        if (!gate_.blocksGameplayInput()) {
            if (touchButtonVisible()) drawTouchButton(dev);
            requestClipFrame(dev);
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
        reproPoint_=authority_.reproPoint?authority_.reproPoint():std::nullopt;
        sceneContext_=authority_.takeSceneContext ? authority_.takeSceneContext() : std::nullopt;
        opaqueReadback_=authority_.takeOpaqueContext ? authority_.takeOpaqueContext() : nullptr;
        uiCoverage_=authority_.takeUiCoverage?authority_.takeUiCoverage():std::nullopt;
        reactiveCoverage_=authority_.takeReactiveCoverage?authority_.takeReactiveCoverage():nullptr;
        postExecution_=authority_.takePostExecution?authority_.takePostExecution():std::nullopt;
        mapIndex_=authority_.mapIndex ? authority_.mapIndex() : std::nullopt;
        auto shot=std::make_shared<Shot>();shot_=shot;
        requested_=std::chrono::steady_clock::now();
        const auto epoch=epoch_;
        dev.captureNextFrameTagged([shot,epoch](std::uint64_t serial,int w,int h,
                                             std::vector<std::uint8_t> rgba) {
            std::lock_guard lock(shot->mutex);
            if (w>0 && h>0 && w<=4096 && h<=4096 && serial &&
                rgba.size()==std::size_t(w)*std::size_t(h)*4) {
                shot->frame={epoch,serial,std::uint32_t(w),std::uint32_t(h)};
                shot->pixels=std::move(rgba);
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
        const auto insets=platform::safeAreaInsets();
        return {std::max(0.f,platform::windowWidth()-insets.right-120.f),
                insets.top+8.f,112,42};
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
        dl->AddRectFilled(a,b,IM_COL32(32,32,36,225),6);
        const auto size=ImGui::CalcTextSize("MARKUP");
        dl->AddText(ImVec2(a.x+(float(r.width)-size.x)*.5f,
                          a.y+(float(r.height)-size.y)*.5f),IM_COL32_WHITE,"MARKUP");
        gfx::PassDesc pass;pass.clearColorEnabled=false;pass.clearDepthEnabled=false;
        dev.beginPass(pass);layer_.render();dev.endPass();
    }
    struct Shot {
        std::mutex mutex;
        bool done=false;
        markup::FrameKey frame;
        std::vector<std::uint8_t> pixels;
    };
    void enter() {
        // Do not compete for the single readback slot with screenshot harnesses.
        if (texture_.valid()||previewTexture_.valid()||liveTexture_.valid()) {cleanupPending_=true;return;}
        if (std::getenv("AIVERSE_SCREENSHOT") ||
            std::getenv("AIVERSE_EXIT_AFTER_FRAMES") || !authority_.controllable ||
            !authority_.controllable()) return;
        ++epoch_;
        auto action=gate_.enter(epoch_,true,authority_.paused());
        if (action==markup::PauseGate::Action::Pause) {
            if (!authority_.setPaused(true)) {gate_.pauseRejected(epoch_);return;}
            if (gate_.pauseConfirmed(epoch_,authority_.paused())!=markup::PauseGate::Action::Capture) {
                authority_.setPaused(false);gate_.runtimeReplaced();return;
            }
        }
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
#if defined(AIVERSE_BRIDGE_ORIGIN)
        if(!patchSession_.resumeAllowed()||patchAction_!=PatchAction::None) {
            status_="Resolve the LivePatch preview before resuming.";
            return;
        }
        if(patchSessionOpen_) {
            if(patchSession_.close(patchBarrier())!=livepatch::Result::Ok) {
                status_="LivePatch scope changed; recovery required.";return;
            }
            patchSessionOpen_=false;patchUsed_=false;
        }
#endif
        if((authority_.presentationFault&&authority_.presentationFault()) ||
           (authority_.resumeAllowed&&!authority_.resumeAllowed())) {
            status_="Resume blocked: complete recovery or resolve LivePatch transaction.";
            return;
        }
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
        editTarget_.clear();fieldEdits_.clear();editSchema_.reset();editRemove_=false;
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
    bool markedUiOverlap() const {
        const auto& strokes=session_.strokes();
        return uiCoverage_&&!strokes.empty()&&uiCoverage_->possibleOverlap(key_,strokes.back()).value_or(false);
    }
    std::optional<std::uint64_t> markedEntity() const {
        const auto& strokes=session_.strokes();
        if(strokes.empty())return {};
        const auto& s=strokes.back();
        // Never silently select a potentially UI-covered opaque/projected entity.
        if(markedUiOverlap())return {};
        if(pixelOwnership_) {
            std::uint64_t budget=64000000;
            if(auto r=markup::inspectPixelRegion(*pixelOwnership_,key_,s,budget);r&&!r->hits.empty())
                return r->hits.front().owner.entity;
        }
        if(sceneContext_&&markup::validSceneContext(*sceneContext_,key_))
            if(auto b=markup::bounds(s))
                for(const auto& c:sceneContext_->candidates)
                    if(c.screen.x>=b->left&&c.screen.x<=b->right&&c.screen.y>=b->top&&c.screen.y<=b->bottom)
                        return c.entity;
        return {};
    }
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
            *text+="ShaderGraph correction: Kind ShaderGraph; same material target and exact publication/version; payload {publication,version,graph}; material-domain Shader Graph v1, <=48 nodes, <=4 base texture samples, fragment outputs color, roughness, metallic, occlusion, emission, normal. Existing opaque PBR or compatible graph only; no external texture dependencies, vertex outputs or custom shader source. See docs/livepatch.md.\n";
            *text+="PRISMA correction: Kind PresentationSettings; target prisma:PUBLICATION from current primary-camera encoded effects. Exact JSON {publication,version,effect,values}; values is a nonempty partial map of absolute catalog numeric/RGB fields from that effect. No enable/disable, HDR mode, resource paths, history, shader graph or camera edits. Zero AO/SSR intensity not accepted in this stage. Exposure is colorGrade exposure in stops, not automatic metering. Preview requires that the edited pass encodes.\n";
            *text+="PRISMA HDR output: Kind PresentationSettings, prisma-output:PUBLICATION, exact JSON {publication,version,values}. Partial values: toneMapping boolean (existing ACES-like operator), manualExposure boolean and manualEV [-12,12] stops only when manualAvailable=true. manualEV requires effective manual mode. Requires encoded HDR composite and exposure pass if edited.\n";
            *text+="PRISMA post graph: Kind PresentationSettings, prisma-graph:PUBLICATION, exact JSON {publication,version,shaderGraph} or {publication,version,compositor}, at most 64 KiB. shaderGraph replaces the listed encoded postfx Shader Graph effect (domain postfx, <=64 nodes, <=4 already resident textures, color output); compositor replaces the listed fully encoded frame compositor (existing compositor schema, <=12 passes, only cameraInputs already listed). No adding/removing effects or compositor, new texture paths or camera dependencies. Candidate pipelines are built before publish; preview verifies the exact new graph or full compositor pass count encodes.\n";
            *text+="PRISMA HDR format: Kind PresentationSettings, prisma-hdr:PUBLICATION, exact JSON {publication,version,mode}; mode on/off/auto. Only listed compatible fixed-resolution views, alternate color preflight and verified actual format/composite required. HDR-only exposure is omitted in SDR. Resize/quality changes or fallback do not verify; external HDR environment override, temporal/upscale/compositor and unsupported effects excluded.\n";
            *text+="SPECTRAFX correction: Kind Effect; target effect:ID from active CPU billboard list or gpu-effect:PUBLICATION from dedicated GPU/twin or shared GPU source list; JSON {publication,version,tint,size}, exact decimal-string identity, absolute RGBA multipliers [0,1] and size [0.25,4]. Whole eligible effect, render-only, not emission or simulation; shared plain GPU billboard sources supported; graph GPU/CPU-owned procedural, expanded and compatible custom-material sources are listed with sizeFixed=true (size must equal 1, exact particle count unknown). No crystals, trails, lights or meshes. Gas volumes and eligible coupled gas/particle pairs: target volume-effect:PUBLICATION from volume list; same payload, size must equal 1, one optical tint/opacity applied to both contributions of a coupled pair; no grid, particle or coupling changes. Independent volumetric particle graphs: volume-particle-effect:PUBLICATION, same payload, size=1, optical tint/opacity only. See docs/livepatch.md.\n";
            *text+="Emission: Kind Effect, emission-effect:PUBLICATION, exact JSON {publication,version,burstsPerSecond,particleLifetime,particleSpeed}. Absolute rate [0,120], lifetime [.01,60] seconds, speed [0,500]. Future births only; unchanged paused image, no graph/VM replacement or existing particle change.\n";
            *text+="Scheduler spawn: Kind Effect, spawn-effect:PUBLICATION, exact JSON {publication,version,particlesPerSecond,particlesPerMeter,particleLifetime,particleSpeed,spread}. Both rates [0,100000] particles (not bursts), lifetime (0,3600] seconds, speed [0,10000], spread [0,1]. Future births only, same paused-frame rule. Startup burst, seed, caps and current pose unchanged.\n";
            *text+="Program migration: Kind Effect, program-effect:PUBLICATION, exact JSON {publication,version,program}. Program is bounded validated particleProgram v1 Spawn/Update only; cannot introduce parameter lanes. Up to four retained private generations per eligible CPU/GPU-owned source, no raw shader or graph resource paths. ParticleProgram expressions support bounded {curve:[[t,value],...],t:expression} with 2..8 ordered normalized keys; default input ageNormalized. Curves can drive size, velocity components and tint, within GPU VM budgets. New births only; old particles retain old VM. One source appearance applies to all retained generations; each must draw or have a published empty stream before optical preview verification. Paused program-edit image unchanged; rollback before the next normal presentation frame.\n";
            *text+="Graph migration: Kind Effect, graph-effect:PUBLICATION, exact JSON {publication,version,graph,overrides}. Full v1/v2 graph, max 16 KiB plus 4 KiB overrides; GPU-compatible single emitter only; deterministic legacy sizeOverLife/color/drag curves supported without collision or random ranges. Existing names/slots retained, bounds may widen, new declared lanes get defaults; Data Interfaces unchanged. No external resources, collision, volume or unsupported GPU modules. If graphIsBase=true the listed graph is authoring reference; currentProgram is authoritative. New births only; rollback before normal frame.\n";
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
        clipTick_=authority_.tick?authority_.tick():std::nullopt;clipRequested_=clipNow();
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
            f->serial=ready.serial;f->tick=clipTick_;f->seconds=clipRequested_;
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
                const auto manifest=markup::reproManifest(*replay,key_,mapIndex_,"repro.avreplay");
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
    static void stroke(ImDrawList* dl,const markup::Stroke& s,ImVec2 origin,ImVec2 size) {
        if (s.points.empty()) return;
        const auto map=[&](markup::Point p){return ImVec2(origin.x+p.x*size.x,origin.y+p.y*size.y);};
        const auto a=map(s.points.front()),b=map(s.points.back());
        constexpr ImU32 color=IM_COL32(255,66,66,255);
        if (s.tool==markup::Tool::Pen) {
            for (std::size_t i=1;i<s.points.size();++i)
                dl->AddLine(map(s.points[i-1]),map(s.points[i]),color,3.f);
        } else if (s.tool==markup::Tool::Rectangle) {
            dl->AddRect(ImVec2(std::min(a.x,b.x),std::min(a.y,b.y)),
                        ImVec2(std::max(a.x,b.x),std::max(a.y,b.y)),color,0,0,3.f);
        } else if (s.tool==markup::Tool::Ellipse) {
            const ImVec2 center((a.x+b.x)*.5f,(a.y+b.y)*.5f);
            const float rx=std::abs(a.x-b.x)*.5f,ry=std::abs(a.y-b.y)*.5f;
            ImVec2 last(center.x+rx,center.y);
            for (int i=1;i<=48;++i) {
                const float t=6.283185307f*float(i)/48.f;
                const ImVec2 next(center.x+rx*std::cos(t),center.y+ry*std::sin(t));
                dl->AddLine(last,next,color,3.f);last=next;
            }
        } else {
            dl->AddLine(a,b,color,3.f);
            const float dx=b.x-a.x,dy=b.y-a.y,len=std::hypot(dx,dy);
            if (len>1.f) {
                const float ux=dx/len,uy=dy/len;
                dl->AddTriangleFilled(b,ImVec2(b.x-14*ux+6*uy,b.y-14*uy-6*ux),
                    ImVec2(b.x-14*ux-6*uy,b.y-14*uy+6*ux),color);
            }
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
            const auto t=e?markup::entityTarget(*e):std::nullopt;
            if(!t)status_=markedUiOverlap()?"Possible RmlUi overlap: mark an unobstructed object instead.":"No ECS owner under the last mark.";
            else {
                editSchema_=authority_.editSchema?authority_.editSchema(e):std::nullopt;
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
                "preview_only","hot_relaunch_required","relaunched","rejected","rolled_back","failed"});
            ImGui::TextWrapped("Logic: %s",label.c_str());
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
        bool on=false;
        int step=0,frames=0;
        std::chrono::steady_clock::time_point t{};
    } e2e_;
    void e2eLog(const char* what,const std::string& detail={}) {
        std::fprintf(stderr,"[markup-e2e] step %d: %s%s%s\n",e2e_.step,what,detail.empty()?"":": ",detail.c_str());
    }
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
    void e2eStep() {
        const double age=e2eAge();
        const double limit=e2e_.step==6?420.:240.;
        if(e2e_.step>0&&e2e_.step<11&&age>limit){e2eFail("timeout");return;}
        switch(e2e_.step) {
        case 1:
            if(!key_.valid()||!texture_.valid())return;
            if(bridge_.paired()){e2eNext(3,"captured; already paired");return;}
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
            std::snprintf(comment_.data(),comment_.size(),"%s",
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
            patchAction_=PatchAction::Accept;patchActionId_=patchSession_.staged()->patchId;
            e2eNext(10,"Accept patch pressed");
            return;
        case 10:
            if(patchSession_.phase()==livepatch::Phase::Idle&&!bridge_.receiptPending()&&!bridge_.busy()&&
               bridge_.status().find("recorded on the bridge")!=std::string::npos)
                e2eNext(11,"accepted; receipt recorded on the bridge","DONE");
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
            ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(.16f,.45f,.85f,1));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered,ImVec4(.22f,.52f,.92f,1));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive,ImVec4(.12f,.38f,.75f,1));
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
                    if(patchSession_.staged()->target.starts_with("emission-effect:")||patchSession_.staged()->target.starts_with("spawn-effect:")||patchSession_.staged()->target.starts_with("program-effect:")||patchSession_.staged()->target.starts_with("graph-effect:"))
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
                if(patchUsed_&&patchSession_.resumeAllowed())
                    ImGui::TextUnformatted("Capture a new MARKUP frame for another patch.");
                if(bridge_.receiptPending())ImGui::TextUnformatted("Local result awaiting server receipt.");
                if(patchSession_.phase()==livepatch::Phase::Idle&&!patchUsed_&&!bridge_.proposalReady()&&
                   !refreshShot_&&!refreshRequested_)
                    drawObjectEditor(active,textMin,textMax);
                drawHistory();
            if(ImGui::Button("Disconnect")&&!bridge_.busy()&&!bridge_.receiptPending()&&!patchSessionOpen_)bridge_.disconnect();
        }
        ImGui::TextWrapped("%s",bridge_.status().c_str());
        if(!bridge_.hint().empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1.f,.78f,.35f,1));
            ImGui::TextWrapped("%s",bridge_.hint().c_str());
            ImGui::PopStyleColor();
        }
    }
#endif
    void draw() {
        const auto display=ImGui::GetIO().DisplaySize;
        ImGui::SetNextWindowPos(ImVec2(0,0));
        ImGui::SetNextWindowSize(display);
        ImGui::Begin("MARKUP##debug",nullptr,ImGuiWindowFlags_NoDecoration|
            ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings);
        ImGui::TextUnformatted("MARKUP | PAUSED");
        ImGui::TextUnformatted(opaqueReadback_?"GPU opaque ownership: pending":
            pixelOwnership_?"GPU opaque ownership: available (not final colour)":
            "GPU opaque ownership: unavailable; projected candidates only");
        ImGui::TextUnformatted(reactiveCoverage_&&reactiveCoverage_->available(key_)?
            "PRISMA reactive mask: available (weights, not IDs)":
            reactiveCoverage_&&reactiveCoverage_->frame==key_&&!reactiveCoverage_->done?
            "PRISMA reactive mask: pending":"PRISMA reactive mask: unavailable");
        ImGui::TextUnformatted(postExecution_&&postExecution_->matches(key_)?
            "PRISMA effects: frame execution report available":"PRISMA effects: frame execution report unavailable");
        if(uiCoverage_&&uiCoverage_->matches(key_)) {
            ImGui::TextUnformatted(uiCoverage_->fullFrame?"RmlUi bounds: full-frame conservative fallback":"RmlUi bounds: available (possible overlap, not IDs)");
            const auto& alpha=uiCoverage_->alphaEvidence;
            ImGui::TextUnformatted(alpha&&alpha->available(key_)?"RmlUi linear layer alpha: available (diagnostic)":
                alpha&&alpha->frame==key_&&!alpha->done?"RmlUi linear layer alpha: pending":
                "RmlUi linear layer alpha: unavailable (bounds only)");
        }
        const auto avail=ImGui::GetContentRegionAvail();
        float controls=platform::isTouchDevice()?325.f:265.f;
#if defined(AIVERSE_BRIDGE_ORIGIN)
        controls+=160.f;
#endif
        const float h=std::max(1.f,avail.y-controls-platform::softKeyboardHeight());
        const float scale=std::max(0.001f,std::min(avail.x/float(key_.width),h/float(key_.height)));
        const ImVec2 size(float(key_.width)*scale,float(key_.height)*scale);
        const auto cursor=ImGui::GetCursorScreenPos();
        const ImVec2 origin(cursor.x+std::max(0.f,(avail.x-size.x)*.5f),cursor.y);
        ImGui::SetCursorScreenPos(origin);
        auto* dl=ImGui::GetWindowDrawList();
        dl->AddImage(ImTextureID((showPreview_&&previewTexture_.valid()?previewTexture_:texture_).id),origin,ImVec2(origin.x+size.x,origin.y+size.y));
        ImGui::Dummy(size);
        applyDrawing(drawing_.surface(key_,{origin.x,origin.y,size.x,size.y},
            !showPreview_&&!refreshRequested_&&!refreshShot_&&ImGui::IsItemVisible()));
        // Redacted regions shown exactly as exported (opaque black).
        const auto rectOf=[&](markup::Point a,markup::Point b) {
            dl->AddRectFilled(ImVec2(origin.x+std::min(a.x,b.x)*size.x,origin.y+std::min(a.y,b.y)*size.y),
                              ImVec2(origin.x+std::max(a.x,b.x)*size.x,origin.y+std::max(a.y,b.y)*size.y),IM_COL32(0,0,0,255));
        };
        for(const auto& r:redactions_.rects())rectOf(r.a,r.b);
        if(redactStart_&&redactEnd_)rectOf(*redactStart_,*redactEnd_);
        if(!showPreview_) {
            for (const auto& s:session_.strokes()) stroke(dl,s,origin,size);
            if (session_.activeStroke()) stroke(dl,*session_.activeStroke(),origin,size);
        }
        if(clip_.size()) {
            int pick=clipIndex_<0?int(clip_.size()):clipIndex_;
            if(ImGui::SliderInt("Clip frame (right end = live)",&pick,0,int(clip_.size())))
                clipSelect_=pick>=int(clip_.size())?-1:pick;
            if(const auto* f=clipIndex_>=0?clip_.at(std::size_t(clipIndex_)):nullptr)
                ImGui::Text("serial %llu, tick %s, %.2f s before live",static_cast<unsigned long long>(f->serial),
                    f->tick?std::to_string(*f->tick).c_str():"unknown",clip_.at(clip_.size()-1)->seconds-f->seconds);
        }
        if(ImGui::Checkbox("Record clip##markup-clip",&clipOn_)&&!clipOn_)clipClearPending_=true;
        if(clip_.size()||clipPerf_.requested){
            constexpr double MiB=1024.0*1024.0;
            ImGui::Text("Clip RGBA payload: %.2f / %.2f MiB (peak %.2f), %zu frames",
                clip_.bytes()/MiB,clip_.limits().maxBytes/MiB,clipPerf_.peakRingBytes/MiB,clip_.size());
            ImGui::Text("Clip requests %llu, stored %llu, discarded %llu, timeout %llu",
                static_cast<unsigned long long>(clipPerf_.requested),static_cast<unsigned long long>(clipPerf_.accepted),
                static_cast<unsigned long long>(clipPerf_.rejected),static_cast<unsigned long long>(clipPerf_.timedOut));
            ImGui::Text("Readback observed %.2f ms (peak input %.2f MiB); CPU downscale %.2f ms (peak %.2f)",
                clipPerf_.lastReadbackMs,clipPerf_.peakReadbackBytes/MiB,clipPerf_.lastDownscaleMs,clipPerf_.peakDownscaleMs);
            ImGui::TextUnformatted("Host wall time and RGBA payload only; not GPU time or process memory.");
        }
        if(clipIndex_<0&&ImGui::Button("Refresh paused frame")&&!refreshShot_&&!session_.activeStroke()
#if defined(AIVERSE_BRIDGE_ORIGIN)
           &&patchSession_.phase()!=livepatch::Phase::Staged&&patchAction_==PatchAction::None
#endif
          ) {
            if(authority_.canRefreshPresentation&&authority_.canRefreshPresentation())refreshRequested_=true;
            else status_="Paused presentation refresh unavailable in this session.";
        }
        if(previewTexture_.valid()) {
            ImGui::SameLine();if(ImGui::Button(showPreview_?"Show before":"Show after")){
                applyDrawing(drawing_.clear());showPreview_=!showPreview_;
            }
        }
        if(showPreview_)ImGui::TextUnformatted("After image (read-only; marks and copy refer to before)");
        const auto toolButton=[&](const char* label,markup::Tool tool) {
            if (ImGui::RadioButton(label,tool_==tool)) tool_=tool;
            ImGui::SameLine();
        };
        toolButton("Pen",markup::Tool::Pen);toolButton("Box",markup::Tool::Rectangle);
        toolButton("Oval",markup::Tool::Ellipse);toolButton("Arrow",markup::Tool::Arrow);
        if (ImGui::Button("Undo")) session_.undo(key_);
        ImGui::SameLine();ImGui::Checkbox("Redact",&redactMode_);
        if(!redactions_.rects().empty()){ImGui::SameLine();if(ImGui::Button("Undo redaction"))redactions_.undoRect();}
        const bool scrubEdited=ImGui::InputText("Scrub words (comma separated)",scrubTerms_.data(),scrubTerms_.size());
        const bool scrubActive=ImGui::IsItemActive();
        const auto scrubMin=ImGui::GetItemRectMin(),scrubMax=ImGui::GetItemRectMax();
        if(scrubEdited&&!redactions_.setTerms(scrubTerms_.data()))
            status_="Scrub words: up to 16, each 2..128 characters.";
        ImGui::InputTextMultiline("##comment",comment_.data(),comment_.size(),ImVec2(-1,55));
        bool active=ImGui::IsItemActive();
        auto textMin=ImGui::GetItemRectMin(),textMax=ImGui::GetItemRectMax();
        if(scrubActive){active=true;textMin=scrubMin;textMax=scrubMax;}
        session_.setComment(key_,comment_.data());
#if defined(AIVERSE_BRIDGE_ORIGIN)
        if(clipIndex_<0)drawBridge(active,textMin,textMax);
        else ImGui::TextUnformatted("Historical clip: local copy/save only; return to live frame for Agent Bridge and edits.");
#endif
        if (platform::isTouchDevice() && active!=textInput_) {
            if (active) platform::startTextInput({textMin.x,textMin.y,textMax.x-textMin.x,textMax.y-textMin.y});
            else platform::stopTextInput();
            textInput_=active;
        }
#if defined(AIVERSE_BRIDGE_ORIGIN)
        // With a paired bridge "Send to Agent" (above) is the primary action; manual copy/save move here.
        const bool more=clipIndex_>=0||!bridge_.paired()||ImGui::CollapsingHeader("More (copy text / image, save bundle)");
#else
        const bool more=true;
#endif
        if (more) {
        if (ImGui::Button("Copy for agent")) {
            auto a=session_.snapshot(key_);
            if (a) {
                const auto text=taskText(*a);
                if (text) {platform::setClipboardText(*text);status_=std::string(platform::name())=="linux" ? "Linux clipboard may be process-local; external paste is not verified." : "Text copy requested. Paste in your chat."; }
            } else status_="Draw a region and enter a comment first.";
        }
        ImGui::SameLine();
        if (ImGui::Button("Copy image")) {
            std::vector<std::uint8_t> png;
            if (session_.strokes().empty() || session_.activeStroke()) status_="Finish a mark first.";
            else if (!encodeImage(session_.strokes(),png)) status_="Image encoding failed.";
            else if (platform::setClipboardPng(png)) status_="Image clipboard requested. Paste as an attachment.";
            else status_="Image clipboard unavailable; use Save bundle.";
        }
        if(reproPoint_&&clipIndex_<0)ImGui::Checkbox("Include repro (replay to this frame)",&includeRepro_);
        if (ImGui::Button("Save bundle")) {
            auto a=session_.snapshot(key_);
            if (!a) status_="Draw a region and enter a comment first.";
            else if (!saveBundle(*a)) status_="Bundle export failed.";
        }
        ImGui::SameLine();
        }
        const bool close=ImGui::Button("Close / resume");
        ImGui::TextWrapped("%s",status_.c_str());
        ImGui::End();
        if (close) leave();
    }
    Authority authority_;
    MarkupShortcutInput shortcuts_;
    MarkupDrawingInput drawing_;
    bool shortcutProfileLoaded_=false;
#if defined(AIVERSE_BRIDGE_ORIGIN)
    agent_bridge::DeviceClient bridge_;
    livepatch::Session patchSession_;
    bool patchSessionOpen_=false,patchUsed_=false,patchPreviewCaptured_=false;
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
    std::optional<markup::ReproPoint> reproPoint_;
    std::optional<markup::PerfFrame> perf_;
    markup::ClipRing clip_;
    markup::ClipPerfCounters clipPerf_;
    std::shared_ptr<Shot> clipShot_;
    std::optional<std::uint64_t> clipTick_,liveTick_;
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
    bool initialized_=false,layerCreated_=false,textInput_=false,cleanupPending_=false,focused_=true;
    std::array<char,markup::Session::MaxCommentBytes+1> comment_{};
    std::string status_;
};
} // namespace aiverse::client
#endif
