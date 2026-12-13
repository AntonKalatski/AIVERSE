#pragma once
#include <algorithm>
#include "engine/core/HashPrimitives.h"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace aiverse::lib {

// Provider-independent, bounded, owner-curated context. No raw ECS handles,
// file paths, executable text, credentials, or model-defined commands.
inline constexpr std::size_t aiLlmContextLimit=32,aiLlmOptionLimit=32;
enum class AiLlmPurpose:std::uint8_t {Goal,Dialogue,Strategy};
struct AiLlmFact {std::uint32_t key{};std::int32_t value{};bool operator==(const AiLlmFact&)const=default;};
struct AiLlmRequest {
    std::uint64_t id{},revision{},scope{},catalog{};
    std::uint32_t issuedTick{},expiresTick{};
    AiLlmPurpose purpose{};
    std::vector<AiLlmFact> facts;
    std::vector<std::uint32_t> options; // sorted existing owner-admitted choice IDs
    bool operator==(const AiLlmRequest&)const=default;
};
struct AiLlmReply {
    std::uint64_t request{},fingerprint{};
    std::uint32_t choice{}; // zero = abstain
};
enum class AiLlmPhase:std::uint8_t {Idle,Waiting,Ready,Consumed,Expired,Cancelled};
struct AiLlmBridge {
    std::uint64_t lastRequest{};
    std::uint32_t lastTick{},nextRequestTick{};
    AiLlmPhase phase{};
    AiLlmRequest request;
    std::uint32_t replyChoice{},replyTick{};
};
inline bool validAiLlmRequest(const AiLlmRequest& r){
    if(!r.id||r.id>INT64_MAX||!r.scope||!r.catalog||
        r.expiresTick<=r.issuedTick||r.expiresTick-r.issuedTick>36000||
        static_cast<unsigned>(r.purpose)>2||r.facts.size()>aiLlmContextLimit||
        r.options.empty()||r.options.size()>aiLlmOptionLimit)return false;
    std::uint32_t previous=0;
    for(const auto& f:r.facts){
        if(f.key<=previous||f.value< -1000000||f.value>1000000)return false;
        previous=f.key;
    }
    previous=0;
    for(auto id:r.options){if(id<=previous)return false;previous=id;}
    return true;
}
// Stable non-cryptographic identity of the complete request envelope.
// The host authenticates the transport separately.
inline std::uint64_t aiLlmFingerprint(const AiLlmRequest& r){
    std::uint64_t hash=::aiverse::kFnv64Offset;
    const auto mix=[&](std::uint64_t v){ hash=::aiverse::fnv1a64Le(hash,v); };
    mix(0x41494c4c4d000001ULL);mix(r.id);mix(r.revision);mix(r.scope);mix(r.catalog);
    mix(r.issuedTick);mix(r.expiresTick);mix(static_cast<unsigned>(r.purpose));
    mix(r.facts.size());for(const auto& f:r.facts){mix(f.key);mix(static_cast<std::uint32_t>(f.value));}
    mix(r.options.size());for(auto id:r.options)mix(id);
    return hash;
}
inline bool validAiLlmBridge(const AiLlmBridge& s){
    if(static_cast<unsigned>(s.phase)>5||s.lastRequest>INT64_MAX)return false;
    if(s.phase==AiLlmPhase::Idle)
        return !s.lastRequest&&!s.lastTick&&!s.nextRequestTick&&s.request==AiLlmRequest{}&&!s.replyChoice&&!s.replyTick;
    if(!s.lastRequest)return false;
    if(s.phase==AiLlmPhase::Waiting||s.phase==AiLlmPhase::Ready){
        if(!validAiLlmRequest(s.request)||s.request.id!=s.lastRequest||
            s.lastTick<s.request.issuedTick||s.lastTick>=s.request.expiresTick||
            s.nextRequestTick<s.request.issuedTick)return false;
        if(s.phase==AiLlmPhase::Waiting)return !s.replyChoice&&!s.replyTick;
        return s.replyTick>=s.request.issuedTick&&s.replyTick==s.lastTick&&
            (!s.replyChoice||std::binary_search(s.request.options.begin(),s.request.options.end(),s.replyChoice));
    }
    return s.request==AiLlmRequest{}&&!s.replyChoice&&!s.replyTick;
}
inline bool beginAiLlmRequest(AiLlmBridge& s,AiLlmRequest r,std::uint32_t now,std::uint32_t cooldown){
    if(!validAiLlmBridge(s)||!validAiLlmRequest(r)||s.lastRequest==INT64_MAX||
        r.id!=s.lastRequest+1||r.issuedTick!=now||now<s.lastTick||now<s.nextRequestTick||
        !cooldown||cooldown>36000||cooldown>UINT32_MAX-now||
        s.phase==AiLlmPhase::Waiting||s.phase==AiLlmPhase::Ready)return false;
    s.lastRequest=r.id;s.lastTick=now;s.nextRequestTick=now+cooldown;
    s.phase=AiLlmPhase::Waiting;s.request=std::move(r);return true;
}
inline bool acceptAiLlmReply(AiLlmBridge& s,const AiLlmReply& r,std::uint32_t now){
    if(!validAiLlmBridge(s)||s.phase!=AiLlmPhase::Waiting||now<s.lastTick||
        now>=s.request.expiresTick||r.request!=s.request.id||
        r.fingerprint!=aiLlmFingerprint(s.request)||
        (r.choice&&!std::binary_search(s.request.options.begin(),s.request.options.end(),r.choice)))return false;
    s.phase=AiLlmPhase::Ready;s.replyChoice=r.choice;s.replyTick=now;s.lastTick=now;return true;
}
inline void clearAiLlmRequest(AiLlmBridge& s,AiLlmPhase phase,std::uint32_t now){
    s.request={};s.replyChoice=0;s.replyTick=0;s.phase=phase;s.lastTick=now;
}
inline bool expireAiLlmRequest(AiLlmBridge& s,std::uint32_t now){
    if(!validAiLlmBridge(s)||(s.phase!=AiLlmPhase::Waiting&&s.phase!=AiLlmPhase::Ready)||
        now<s.request.expiresTick)return false;
    clearAiLlmRequest(s,AiLlmPhase::Expired,now);return true;
}
inline bool cancelAiLlmRequest(AiLlmBridge& s,std::uint64_t request,std::uint32_t now){
    if(!validAiLlmBridge(s)||(s.phase!=AiLlmPhase::Waiting&&s.phase!=AiLlmPhase::Ready)||
        request!=s.lastRequest||now<s.lastTick)return false;
    clearAiLlmRequest(s,AiLlmPhase::Cancelled,now);return true;
}
// A zero choice is a consumed abstention, not an instruction to act.
inline std::optional<std::uint32_t> consumeAiLlmReply(AiLlmBridge& s,std::uint64_t revision,
    std::uint64_t scope,std::uint64_t catalog,std::uint32_t now){
    if(!validAiLlmBridge(s)||s.phase!=AiLlmPhase::Ready||now<s.lastTick||
        now>=s.request.expiresTick||revision!=s.request.revision||
        scope!=s.request.scope||catalog!=s.request.catalog)return {};
    const auto choice=s.replyChoice;clearAiLlmRequest(s,AiLlmPhase::Consumed,now);return choice;
}
} // namespace aiverse::lib
