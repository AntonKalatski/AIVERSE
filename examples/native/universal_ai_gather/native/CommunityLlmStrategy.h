#pragma once
#include "CommunityStory.h"
#include "CommunityCreativity.h"

namespace ai_gather_demo {
inline constexpr std::uint64_t communityStrategyCatalog=0x434f4d4d53545231ULL;
inline constexpr std::uint32_t communityStrategyAdviceLifetime=3600;
// Project-side advisory cache, not a second planner or an executable order.
// Requests are issued during an already accepted trip; the model never
// holds up that trip or the next one.
struct CommunityLlmStrategy {
    std::uint32_t lastTrip{},choice{},expires{};
    std::uint64_t request{},model{};
};
inline bool validCommunityLlmStrategy(const CommunityLlmStrategy& s){
    return s.choice?(s.choice<=2&&s.expires&&s.request&&s.model&&s.lastTrip):
        (!s.expires&&!s.request&&!s.model);
}
inline void io(Archive& ar,CommunityLlmStrategy& s){
    ar(s.lastTrip,s.choice,s.expires,s.request,s.model);
    if(!ar.ok()||!validCommunityLlmStrategy(s))ar.fail();
}
inline void clearCommunityStrategyAdvice(CommunityLlmStrategy& s){
    s.choice=0;s.expires=0;s.request=0;s.model=0;
}
inline std::optional<AiLlmRequest> communityStrategySnapshot(const World& w,Entity base,Entity actor){
    const auto* p=w.tryGetConst<GatherProgress>(actor);
    const auto* trip=w.tryGetConst<CommunityCreativeTrip>(actor);
    const auto* person=w.tryGetConst<society::Person>(actor);
    const auto* scope=w.tryGetConst<society::DisclosureScope>(actor);
    const auto* memory=w.tryGetConst<AiMemoryComponent>(actor);
    const auto* personality=w.tryGetConst<AiPersonalityComponent>(actor);
    const auto* state=w.tryGetConst<CommunityLlmStrategy>(actor);
    const auto* owner=w.tryGetConst<Owner>(actor);
    const auto* unit=w.tryGetConst<g::Unit>(actor);
    if(!communityDepot(w,base)||!aiGroupMember(w,base,actor)||!p||!p->inFlight||
       !trip||!trip->active||!validCommunityCreativeTrip(*trip)||!person||!person->enabled||
       !society::valid(*person)||!scope||!memory||!validAiMemory(memory->memory)||!personality||
       !state||!owner||owner->player!=communitySeat||!unit||unit->hp <= Real{})return {};
    const auto known=person->knowledge&scope->shareTopics;
    AiLlmRequest req;req.scope=base.packed();req.catalog=communityStrategyCatalog;req.purpose=AiLlmPurpose::Strategy;
    req.facts={{1,personality->personality.traits[static_cast<std::size_t>(AiTrait::Curiosity)]}};
    for(std::uint32_t node=1;node<=2;++node){
        if(!(known&(std::uint64_t{1}<<(node-1))))continue;
        req.options.push_back(node);
        std::int32_t success=0,failed=0;
        for(const auto& e:memory->memory.episodes)if(e.subject==node&&e.origin==AiEpisodeOrigin::Experienced){
            if(e.topic==1)++success;else if(e.topic==2)++failed;
        }
        req.facts.push_back({2*node,success});req.facts.push_back({2*node+1,failed});
    }
    // A preference is not a statement that either node is currently free.
    if(req.options.size()!=2)return {};
    return req;
}
inline bool communityStrategyMatches(const World& w,Entity base,Entity actor,const AiLlmRequest& req){
    const auto now=communityStrategySnapshot(w,base,actor);
    const auto* p=w.tryGetConst<AiBudgetParticipant>(actor);
    return now&&p&&p->revision==req.revision&&req.scope==now->scope&&req.catalog==now->catalog&&
        req.purpose==now->purpose&&req.facts==now->facts&&req.options==now->options;
}
inline bool communityStrategyPending(const World& w,Entity actor){
    const auto* c=w.tryGetConst<AiLlmBridgeComponent>(actor);
    return c&&communityLlmPending(w,actor)&&c->bridge.request.purpose==AiLlmPurpose::Strategy;
}
inline void cancelCommunityStrategyRequest(Simulation& sim,Entity actor){
    if(communityStrategyPending(sim.world(),actor))cancelCommunityLlm(sim,actor);
}
inline void sampleCommunityStrategy(Simulation& sim,Entity actor){
    auto& w=sim.world();const World& r=w;
    const auto* progress=r.tryGetConst<GatherProgress>(actor);
    const auto* c=r.tryGetConst<CommunityLlmStrategy>(actor);
    if(!c||!progress||!progress->inFlight)return;
    const auto* bridge=r.tryGetConst<AiLlmBridgeComponent>(actor);
    if(!bridge||(!communityStrategyPending(r,actor)&&
        (communityLlmPending(r,actor)||c->lastTrip==progress->accepted)))return;
    if(auto* p=w.tryGet<AiBudgetParticipant>(actor)){
        p->sampleTick=sim.tick();p->revision=progress->revision;
    }
}
inline void advanceCommunityStrategy(g::GameCore& game,Simulation& sim,Entity base,Entity actor,
    std::uint32_t ttl,const AiPlanningDefinition& definition){
    auto& w=sim.world();const World& r=w;const auto tick=sim.tick();
    const auto* p=r.tryGetConst<AiBudgetParticipant>(actor);
    const auto* progress=r.tryGetConst<GatherProgress>(actor);
    const auto* c=r.tryGetConst<AiLlmBridgeComponent>(actor);
    auto* state=w.tryGet<CommunityLlmStrategy>(actor);
    if(!state||!ttl)return;
    if(state->choice&&tick>=state->expires)clearCommunityStrategyAdvice(*state);
    if(!p||!progress||!c||p->sampleTick!=tick||!progress->inFlight||
       !communityWorker(game,sim,base,actor))return;
    const auto model=aiDefinitionHash(std::span<const AiPlanningDefinition>(&definition,1));
    if(communityStrategyPending(r,actor)){
        const auto req=c->bridge.request;
        if(!communityStrategyMatches(r,base,actor,req)||tick>=req.expiresTick){
            cancelCommunityStrategyRequest(sim,actor);return;
        }
        if(c->bridge.phase==AiLlmPhase::Ready){
            const auto choice=consumeAiLlmAdvice(sim,actor,req.scope,req.catalog,
                [&](const World& snapshot,Entity who,const AiLlmRequest& request,std::uint32_t id){
                    return who==actor&&communityStrategyMatches(snapshot,base,who,request)&&
                        (!id||std::binary_search(request.options.begin(),request.options.end(),id));
                });
            if(!choice)cancelCommunityStrategyRequest(sim,actor);
            if(choice&&!*choice){
                state=w.tryGet<CommunityLlmStrategy>(actor);
                if(state)clearCommunityStrategyAdvice(*state);
            }
            if(choice&&*choice&&tick<=UINT32_MAX-communityStrategyAdviceLifetime){
                state=w.tryGet<CommunityLlmStrategy>(actor);
                if(state){state->choice=*choice;state->expires=tick+communityStrategyAdviceLifetime;
                    state->request=req.id;state->model=model;}
            }
        }
        return;
    }
    if(communityLlmPending(r,actor)||state->lastTrip==progress->accepted||
       !progress->accepted||c->bridge.lastRequest>=INT64_MAX||ttl>UINT32_MAX-tick)return;
    auto req=communityStrategySnapshot(r,base,actor);
    if(!req)return;
    req->id=c->bridge.lastRequest+1;req->revision=p->revision;req->issuedTick=tick;req->expiresTick=tick+ttl;
    // At most one attempt per accepted trip, including rejected budgets.
    state->lastTrip=progress->accepted;
    (void)requestAiLlmAdvice(sim,actor,*req,1,
        [&](const World& snapshot,Entity who,const AiLlmRequest& request){
            return who==actor&&communityStrategyMatches(snapshot,base,who,request);
        });
}
inline std::uint32_t communityStrategyPreference(const Simulation& sim,Entity actor,const AiPlanningDefinition& d){
    const auto& w=sim.world();const auto* c=w.tryGetConst<CommunityLlmStrategy>(actor);
    const auto* p=w.tryGetConst<society::Person>(actor);
    const auto* scope=w.tryGetConst<society::DisclosureScope>(actor);
    if(!c||!validCommunityLlmStrategy(*c)||!c->choice||sim.tick()>=c->expires||
       c->model!=aiDefinitionHash(std::span<const AiPlanningDefinition>(&d,1))||
       !p||!p->enabled||p->sampledTick!=sim.tick()||!scope||
       !(p->knowledge&scope->shareTopics&(std::uint64_t{1}<<(c->choice-1)))||
       currentAiEvolutionGenome(sim,actor))return 0;
    return c->choice;
}
} // namespace ai_gather_demo
