#pragma once
// LivePatch transaction coordinator. No socket, file loader, VM, ECS mutation,
// or dynamic code execution. A trusted host supplies verification and the
// existing resource owner supplies a reversible prepared transaction.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace aiverse::livepatch {

enum class Kind : std::uint8_t {
    PresentationSettings, Material, Texture, ShaderGraph, Animation, Effect, Ui,
    Object,  // Stage 31: authoritative object edits (ObjectPatch.h), local authority only
    Model, Sound,  // Stage 32: uploads (AssetPatch.h)
    Logic          // Stage 33: live data/graph reload (LogicPatch.h), local authority only
};

inline bool hexId(std::string_view s,std::size_t n) noexcept {
    if(s.size()!=n)return false;
    for(char c:s)if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;
    return true;
}
inline bool logicalTarget(std::string_view s) noexcept {
    // Logical resource identifiers, NOT filesystem paths or URLs.
    if(s.empty()||s.size()>192)return false;
    for(char c:s)
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||
             c=='_'||c=='-'||c=='.'||c==':'))return false;
    return s.find("..")==std::string_view::npos && s.front()!='.' &&
           s.back()!='.';
}

struct Scope {
    std::string buildSha;     // full immutable build source identity
    std::string projectHash;  // project identity, never an absolute path
    std::string sessionId;    // unpredictable host-issued session nonce
    std::uint64_t runtimeEpoch=0;
    friend bool operator==(const Scope&,const Scope&)=default;
    bool valid()const noexcept {
        return hexId(buildSha,40)&&hexId(projectHash,64)&&hexId(sessionId,32)&&runtimeEpoch!=0;
    }
};
struct Barrier {
    Scope scope;
    std::uint64_t tick=0;
    bool localAuthority=false;
    bool paused=false;
    bool ownerSafePoint=false; // no active ECS iteration/encoder/resource mutation
};
struct Envelope {
    Scope scope;
    std::string patchId;        // 128-bit unique signed patch ID
    std::string payloadSha256;  // digest over exact transmitted bytes
    std::uint64_t baseRevision=0;
    std::uint64_t tick=0;
    Kind kind{};
    std::string target;
};
inline bool validKind(Kind k) noexcept {
    switch(k) {
    case Kind::PresentationSettings:case Kind::Material:case Kind::Texture:
    case Kind::ShaderGraph:case Kind::Animation:case Kind::Effect:case Kind::Ui:case Kind::Object:
    case Kind::Model:case Kind::Sound:case Kind::Logic:return true;
    }
    return false;
}
inline bool validEnvelope(const Envelope& e) noexcept {
    return e.scope.valid()&&hexId(e.patchId,32)&&hexId(e.payloadSha256,64)&&
        validKind(e.kind)&&logicalTarget(e.target);
}

// Trusted transport/host verifier: authenticates the ENTIRE canonical
// envelope and payload, checks digest, authorized sender and current
// session. A supplied hash alone is NOT authentication. No default
// verifier, no trust in remote approval flags.
class Verifier {
public:
    virtual ~Verifier()=default;
    virtual bool verify(const Envelope&,std::span<const std::uint8_t> payload) noexcept=0;
};

// Owner adapter must prepare without changing live data. All publication
// and rollback happen synchronously at the same owner barrier. False means
// unchanged (strong transaction guarantee); failures that cannot guarantee
// that property must instead report Indeterminate. Destroying a prepared
// object does not mutate live state; GPU lifetimes remain owner-managed.
enum class Mutation : std::uint8_t { Done, Unchanged, Indeterminate };
enum class Preparation : std::uint8_t { Pending, Ready, Failed };
class PreparedPatch {
public:
    virtual ~PreparedPatch()=default;
    // Poll only at the same owner barrier. Synchronous adapters are ready.
    virtual Preparation poll() noexcept {return Preparation::Ready;}
    virtual Mutation publish() noexcept=0;
    virtual Mutation rollback() noexcept=0;
};
class Adapter {
public:
    virtual ~Adapter()=default;
    virtual bool supports(Kind,std::string_view target)const noexcept=0;
    virtual std::unique_ptr<PreparedPatch> prepare(
        const Envelope&,std::span<const std::uint8_t> payload)=0;
};

// Two owners of one Kind told apart by target (e.g. Material: material:... scalar PBR, look:... authoring).
class EitherAdapter final : public Adapter {
public:
    EitherAdapter(std::unique_ptr<Adapter> a,std::unique_ptr<Adapter> b):a_(std::move(a)),b_(std::move(b)){}
    bool supports(Kind k,std::string_view target)const noexcept override {
        return (a_&&a_->supports(k,target))||(b_&&b_->supports(k,target));
    }
    std::unique_ptr<PreparedPatch> prepare(const Envelope& e,std::span<const std::uint8_t> payload)override {
        if(a_&&a_->supports(e.kind,e.target))return a_->prepare(e,payload);
        if(b_&&b_->supports(e.kind,e.target))return b_->prepare(e,payload);
        return {};
    }
private:
    std::unique_ptr<Adapter> a_,b_;
};

enum class Phase : std::uint8_t { Idle, Staged, Preview, RecoveryRequired };
enum class Result : std::uint8_t {
    Ok, Inactive, WrongPhase, WrongScope, UnsafeBarrier, StaleTick, StaleRevision,
    InvalidPatch, Unsupported, Unauthorized, PrepareFailed, WrongPatch,
    PublishFailed, RollbackFailed, RecoveryRequired, RevisionExhausted, DuplicatePatch, SessionLimit, Preparing
};

// Owner-thread only, one preview at a time. No clock advances, no pause
// acquisition and no resume: those belong to the existing game authority.
// A preview cannot be silently discarded or accepted by remote transport.
class Session {
public:
    static constexpr std::size_t MaxPayload=16u*1024u*1024u;
    static constexpr std::size_t MaxStagedIds=256;
    Session()=default;
    Session(const Session&)=delete;
    Session& operator=(const Session&)=delete;

    Result open(const Barrier& b) {
        if(scope_||phase_!=Phase::Idle)return Result::WrongPhase;
        if(!b.scope.valid())return Result::WrongScope;
        if(!safe(b))return Result::UnsafeBarrier;
        scope_=b.scope;tick_=b.tick;revision_=0;seenCount_=0;
        return Result::Ok;
    }
    Result stage(const Barrier& b,const Envelope& e,std::span<const std::uint8_t> bytes,
                 Verifier& verifier,Adapter& adapter) {
        if(auto r=check(b);r!=Result::Ok)return r;
        if(phase_!=Phase::Idle)return Result::WrongPhase;
        if(!validEnvelope(e)||bytes.empty()||bytes.size()>MaxPayload)return Result::InvalidPatch;
        if(e.scope!=*scope_)return Result::WrongScope;
        if(e.tick!=tick_)return Result::StaleTick;
        if(e.baseRevision!=revision_)return Result::StaleRevision;
        if(revision_>std::numeric_limits<std::uint64_t>::max()-2)return Result::RevisionExhausted;
        if(seenCount_>=MaxStagedIds)return Result::SessionLimit;
        for(std::size_t i=0;i<seenCount_;++i)
            if(std::string_view(seen_[i].data(),32)==e.patchId)return Result::DuplicatePatch;
        if(!adapter.supports(e.kind,e.target))return Result::Unsupported;
        if(!verifier.verify(e,bytes))return Result::Unauthorized;
        try {
            // Copy identity before owner preparation, so no allocation is
            // needed after the prepared transaction becomes active.
            Envelope candidate=e;
            auto p=adapter.prepare(candidate,bytes);
            if(!p)return Result::PrepareFailed;
            envelope_=std::move(candidate);prepared_=std::move(p);
            std::copy_n(e.patchId.data(),32,seen_[seenCount_++].data());
            phase_=Phase::Staged;
            return Result::Ok;
        }catch(...) {return Result::PrepareFailed;}
    }
    Result poll(const Barrier& b) noexcept {
        if(auto r=check(b);r!=Result::Ok)return r;
        if(phase_!=Phase::Staged)return Result::WrongPhase;
        switch(prepared_->poll()) {
        case Preparation::Ready:return Result::Ok;
        case Preparation::Pending:return Result::Preparing;
        default:clear();return Result::PrepareFailed;
        }
    }
    // Local explicit user action, not an RPC/remote flag. The UI binds the
    // displayed patchId and base revision to its Apply button.
    Result preview(const Barrier& b,std::string_view patchId) noexcept {
        if(auto r=check(b);r!=Result::Ok)return r;
        if(phase_!=Phase::Staged)return Result::WrongPhase;
        if(patchId!=envelope_->patchId)return Result::WrongPatch;
        if(auto r=poll(b);r!=Result::Ok)return r;
        switch(prepared_->publish()) {
        case Mutation::Done:++revision_;phase_=Phase::Preview;return Result::Ok;
        case Mutation::Unchanged:clear();return Result::PublishFailed;
        default:phase_=Phase::RecoveryRequired;return Result::RecoveryRequired;
        }
    }
    Result accept(const Barrier& b,std::string_view patchId) noexcept {
        if(auto r=check(b);r!=Result::Ok)return r;
        if(phase_!=Phase::Preview)return Result::WrongPhase;
        if(patchId!=envelope_->patchId)return Result::WrongPatch;
        clear();return Result::Ok; // published state retained by its resource owner
    }
    Result rollback(const Barrier& b,std::string_view patchId) noexcept {
        if(auto r=check(b);r!=Result::Ok)return r;
        if(phase_!=Phase::Preview)return Result::WrongPhase;
        if(patchId!=envelope_->patchId)return Result::WrongPatch;
        switch(prepared_->rollback()) {
        case Mutation::Done:++revision_;clear();return Result::Ok;
        case Mutation::Unchanged:return Result::RollbackFailed;
        default:phase_=Phase::RecoveryRequired;return Result::RecoveryRequired;
        }
    }
    Result discard(const Barrier& b,std::string_view patchId) noexcept {
        if(auto r=check(b);r!=Result::Ok)return r;
        if(phase_!=Phase::Staged)return Result::WrongPhase;
        if(patchId!=envelope_->patchId)return Result::WrongPatch;
        clear();return Result::Ok;
    }
    Result close(const Barrier& b) noexcept {
        if(auto r=check(b);r!=Result::Ok)return r;
        if(phase_!=Phase::Idle)return Result::WrongPhase;
        scope_.reset();tick_=0;revision_=0;seenCount_=0;return Result::Ok;
    }
    // Only after the old resource/world owner was destroyed or a verified
    // checkpoint was restored. No rollback against a replacement world.
    void ownerResetConfirmed() noexcept {
        clear();scope_.reset();tick_=0;revision_=0;seenCount_=0;
    }
    bool resumeAllowed()const noexcept{return phase_==Phase::Idle;}
    Phase phase()const noexcept{return phase_;}
    std::uint64_t revision()const noexcept{return revision_;}
    const Envelope* staged()const noexcept{return envelope_?&*envelope_:nullptr;}
private:
    static bool safe(const Barrier& b)noexcept {
        return b.localAuthority&&b.paused&&b.ownerSafePoint;
    }
    Result check(const Barrier& b)const noexcept {
        if(!scope_)return Result::Inactive;
        if(phase_==Phase::RecoveryRequired)return Result::RecoveryRequired;
        if(b.scope!=*scope_)return Result::WrongScope;
        if(b.tick!=tick_)return Result::StaleTick;
        if(!safe(b))return Result::UnsafeBarrier;
        return Result::Ok;
    }
    void clear()noexcept {
        prepared_.reset();envelope_.reset();phase_=Phase::Idle;
    }
    std::optional<Scope> scope_;
    std::optional<Envelope> envelope_;
    std::unique_ptr<PreparedPatch> prepared_;
    std::uint64_t tick_=0,revision_=0;
    Phase phase_=Phase::Idle;
    std::array<std::array<char,32>,MaxStagedIds> seen_{};
    std::size_t seenCount_=0;
};
} // namespace aiverse::livepatch
