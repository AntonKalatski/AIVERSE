#pragma once
// Owner-thread Studio integration prerequisite. Session remains the sole
// transaction coordinator; this adapter adds frame/inspection/receipt gates.
// Only native host code may construct the barrier, draft and readback receipt.
// No WebView-provided approval, checksum or scope is trusted here.
#include "engine/livepatch/LocalProposal.h"
#include "apps/studio-native/StudioMarkupInspectorGate.h"
#include "apps/studio-native/StudioMarkupObjectOutcome.h"
#include <charconv>
#include <functional>

namespace aiverse::studio {
class StudioMarkupObjectTransaction {
public:
    using ReadState=std::function<std::optional<StudioMarkupStateStamp>()>;
    using Result=livepatch::Result;
    using Phase=livepatch::Phase;
    struct PresentationReceipt {
        markup::FrameKey frame{};
        StudioMarkupStateStamp state{};
        std::string patchId;
        std::uint64_t revision=0;
    };
    Result open(const livepatch::Barrier& b,markup::FrameKey frame) {
        if(!frame.valid()||frame.epoch!=b.scope.runtimeEpoch)return Result::WrongScope;
        if(opened_)return Result::WrongPhase;
        const auto result=session_.open(b);
        if(result==Result::Ok){outcome_.reset();scope_=b.scope;tick_=b.tick;base_=frame;floor_=frame.serial;opened_=true;}
        return result;
    }
    // Payload is the native, reviewed single-set draft produced by
    // markupObjectDraft, not a payload accepted directly from a browser.
    Result stage(const livepatch::Barrier& b,markup::FrameKey frame,
                 const StudioMarkupInspectorGate& gate,const std::string& ref,
                 std::string_view payload,livepatch::Adapter& owner,const ReadState& read) {
        if(auto r=barrier(b);r!=Result::Ok)return r;
        if(!resumeAllowed()||frame!=base_)return Result::WrongPhase;
        if(ref.empty()||ref.size()>20||!gate.permits(frame,ref)||payload.empty()||
           payload.size()>16u*1024u)return Result::InvalidPatch;
        std::uint64_t packed=0;
        const auto parsed=std::from_chars(ref.data(),ref.data()+ref.size(),packed);
        if(parsed.ec!=std::errc{}||parsed.ptr!=ref.data()+ref.size()||!packed||
           std::uint32_t(packed)==UINT32_MAX)return Result::InvalidPatch;
        const auto before=state(read);
        if(!before||before->executedCommands==UINT64_MAX)return Result::UnsafeBarrier;
        const auto target="entity:"+std::to_string(std::uint32_t(packed))+":"+std::to_string(std::uint32_t(packed>>32));
        auto proposal=livepatch::createLocalProposal(b.scope,session_.revision(),b.tick,
            livepatch::Kind::Object,target,payload);
        if(!proposal)return Result::InvalidPatch;
        livepatch::LocalVerifier verifier(*proposal);
        const auto result=session_.stage(b,proposal->envelope,proposal->payload,verifier,owner);
        if(result==Result::Ok){
            outcome_.reset();before_=before;published_.reset();reviewed_.reset();
            reviewId_=std::move(proposal->envelope.patchId);
        }
        return result;
    }
    Result preview(const livepatch::Barrier& b,std::string_view id,markup::FrameKey frame,
                   const ReadState& read) {
        if(auto r=barrier(b);r!=Result::Ok)return r;
        if(session_.phase()!=Phase::Staged||frame!=base_)return Result::WrongPhase;
        if(!before_||state(read)!=before_)return Result::StaleRevision;
        const auto result=session_.preview(b,id);
        if(result!=Result::Ok)return result;
        published_=state(read);
        // A reviewed single-set Object command must add exactly one log entry.
        // If the receipt is missing, Accept stays blocked; rollback is still
        // available through Session and the prepared owner's own checks.
        if(!published_||published_->executedCommands!=before_->executedCommands+1){
            published_.reset();return Result::RecoveryRequired;
        }
        return Result::Ok;
    }
    // Call ONLY after the actual verified paused presentation succeeds,
    // before scheduling its tagged GPU readback. Preserve this receipt in
    // the callback owner; never regenerate it when the callback completes.
    Result presentationVerified(const livepatch::Barrier& b,markup::FrameKey frame,
                                const ReadState& read,PresentationReceipt& receipt)const {
        if(auto r=barrier(b);r!=Result::Ok)return r;
        if(!rollbackPending_&&session_.phase()!=Phase::Preview)return Result::WrongPhase;
        if(!freshFrame(frame))return Result::InvalidPatch;
        const auto expected=rollbackPending_?before_:published_;
        if(!expected||state(read)!=expected)return Result::StaleRevision;
        receipt={frame,*expected,reviewId_,session_.revision()};
        return Result::Ok;
    }
    // Require the immutable submission receipt AND the real tagged frame.
    // In particular a preview callback that arrives after rollback cannot
    // masquerade as an image of the restored world.
    Result verifiedReadback(const livepatch::Barrier& b,const PresentationReceipt& receipt,
                            markup::FrameKey actual,const ReadState& read) {
        if(auto r=barrier(b);r!=Result::Ok)return r;
        if(!rollbackPending_&&session_.phase()!=Phase::Preview)return Result::WrongPhase;
        if(!freshFrame(actual)||receipt.frame!=actual)return Result::InvalidPatch;
        if(reviewId_.empty()||receipt.patchId!=reviewId_)return Result::WrongPatch;
        if(receipt.revision!=session_.revision())return Result::StaleRevision;
        const auto expected=rollbackPending_?before_:published_;
        if(!expected||receipt.state!=*expected||state(read)!=expected)return Result::StaleRevision;
        floor_=actual.serial;
        if(rollbackPending_){
            const auto outcome=terminal(StudioMarkupObjectOutcome::Kind::RolledBack,actual,*expected);
            if(!outcome.valid())return Result::RecoveryRequired;
            outcome_=outcome;base_=actual;clearReceipts();
        }
        else reviewed_=actual;
        return Result::Ok;
    }
    Result accept(const livepatch::Barrier& b,std::string_view id,markup::FrameKey frame,const ReadState& read) {
        if(auto r=barrier(b);r!=Result::Ok)return r;
        if(session_.phase()!=Phase::Preview||!reviewed_||frame!=*reviewed_)return Result::WrongPhase;
        if(!published_||state(read)!=published_)return Result::StaleRevision;
        const auto outcome=terminal(StudioMarkupObjectOutcome::Kind::Accepted,frame,*published_);
        if(!outcome.valid())return Result::RecoveryRequired;
        const auto result=session_.accept(b,id);
        if(result==Result::Ok){outcome_=outcome;base_=frame;clearReceipts();}
        return result;
    }
    Result rollback(const livepatch::Barrier& b,std::string_view id,const ReadState& read) {
        if(auto r=barrier(b);r!=Result::Ok)return r;
        const auto result=session_.rollback(b,id);
        if(result!=Result::Ok)return result;
        reviewed_.reset();published_.reset();
        // Session/PreparedObjectPatch already restore the snapshot. Confirm
        // the authoritative checksum and command count before releasing UI.
        if(!before_||state(read)!=before_){recovery_=true;return Result::RecoveryRequired;}
        rollbackPending_=true;
        return Result::Ok;
    }
    Result discard(const livepatch::Barrier& b,std::string_view id) {
        if(auto r=barrier(b);r!=Result::Ok)return r;
        const auto result=session_.discard(b,id);
        if(result==Result::Ok)clearReceipts();
        return result;
    }
    Result close(const livepatch::Barrier& b) {
        if(auto r=barrier(b);r!=Result::Ok)return r;
        if(!resumeAllowed())return Result::WrongPhase;
        const auto result=session_.close(b);
        if(result==Result::Ok)resetIdentity();
        return result;
    }
    // Only after verified destruction/reset of the old Simulation owner.
    void ownerResetConfirmed() noexcept {session_.ownerResetConfirmed();resetIdentity();outcome_.reset();}
    const std::optional<StudioMarkupObjectOutcome>& outcome()const noexcept{return outcome_;}
    bool resumeAllowed()const noexcept{return session_.resumeAllowed()&&!rollbackPending_&&!recovery_;}
    bool rollbackRefreshPending()const noexcept{return rollbackPending_;}
    Phase phase()const noexcept{return recovery_?Phase::RecoveryRequired:session_.phase();}
    std::string_view patchId()const noexcept {
        const auto* envelope=session_.staged();
        return envelope?std::string_view(envelope->patchId):std::string_view{};
    }
private:
    StudioMarkupObjectOutcome terminal(StudioMarkupObjectOutcome::Kind kind,markup::FrameKey frame,
                                       StudioMarkupStateStamp final)const noexcept {
        StudioMarkupObjectOutcome out;
        if(!before_||reviewId_.size()!=out.patchId.size())return out;
        out.kind=kind;std::copy_n(reviewId_.data(),out.patchId.size(),out.patchId.data());
        out.beforeFrame=base_;out.finalFrame=frame;out.before=*before_;out.final=final;out.tick=tick_;
        return out;
    }
    static std::optional<StudioMarkupStateStamp> state(const ReadState& read) noexcept {
        try{return read?read():std::nullopt;}catch(...){return {};}
    }
    Result barrier(const livepatch::Barrier& b)const noexcept {
        if(!opened_)return Result::Inactive;
        if(recovery_||session_.phase()==Phase::RecoveryRequired)return Result::RecoveryRequired;
        if(b.scope!=scope_)return Result::WrongScope;
        if(b.tick!=tick_)return Result::StaleTick;
        if(!b.localAuthority||!b.paused||!b.ownerSafePoint)return Result::UnsafeBarrier;
        return Result::Ok;
    }
    bool freshFrame(markup::FrameKey frame)const noexcept {
        return frame.valid()&&frame.epoch==base_.epoch&&frame.width==base_.width&&
            frame.height==base_.height&&frame.serial>floor_;
    }
    void clearReceipts() noexcept {
        before_.reset();published_.reset();reviewed_.reset();reviewId_.clear();rollbackPending_=false;
    }
    void resetIdentity() noexcept {
        clearReceipts();scope_={};base_={};tick_=floor_=0;opened_=recovery_=false;
    }
    livepatch::Session session_;
    livepatch::Scope scope_;
    std::string reviewId_;
    markup::FrameKey base_{};
    std::uint64_t tick_=0,floor_=0;
    bool opened_=false,rollbackPending_=false,recovery_=false;
    std::optional<StudioMarkupStateStamp> before_,published_;
    std::optional<StudioMarkupObjectOutcome> outcome_;
    std::optional<markup::FrameKey> reviewed_;
};
} // namespace aiverse::studio
