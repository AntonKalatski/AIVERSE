#pragma once
#include "Community.h"
#include <aiverselib/BehaviorStoryOwners.h>
#include <aiverselib/BehaviorNarrativeDialogue.h>
#include <aiverselib/BehaviorLlmBridgeEcs.h>
#include <aiverselib/mechanics/NarrativeScenePersistence.h>

namespace ai_gather_demo {
namespace m=aiverse::lib::mechanics;
// One rule at a time; worst-case scan of the existing 128-event history.
inline constexpr std::uint32_t communityStoryCredits=16514,communityDialogueCredits=256;
inline constexpr std::int64_t communityQuest=1,communityScene=1,communityDepositEvent=1;

struct CommunityStory {
    m::QuestLog quests;
    m::NarrativeState narrative;
};
inline void io(Archive& ar,CommunityStory& s){
    ar(s.quests,s.narrative);
    if(!ar.ok()||!m::valid(s.quests)||!m::valid(s.narrative))ar.fail();
}
inline m::QuestDefs communityQuestDefs(){
    m::QuestDef q;q.id=communityQuest;q.canAbandon=false;
    m::QuestStage stage;stage.id=1;stage.objectives.push_back({1,communityDepositEvent,3,false});
    q.stages.push_back(stage);return {{q.id,q}};
}
inline m::NarrativeWorld communityNarrativeWorld(){
    m::NarrativeWorld w;
    w.characters.emplace(1,m::SceneCharacter{1,"community.worker.first"});
    w.characters.emplace(2,m::SceneCharacter{2,"community.worker.second"});
    w.scenes.emplace(communityScene,m::NarrativeSceneDef{communityScene,1,0,"community.delivery.review"});
    m::SceneNode n;n.id=1;n.speaker=1;n.textKey="community.delivery.review.prompt";n.participants={1,2};
    n.choices={{1,0,"community.delivery.review.acknowledge"},
        {2,0,"community.delivery.review.node1"},{3,0,"community.delivery.review.node2"}};
    w.nodes.emplace(n.id,std::move(n));return w;
}
inline void setupCommunityStory(Simulation& sim,Entity base){
    const auto defs=communityQuestDefs();const auto world=communityNarrativeWorld();
    auto state=m::beginNarrative(world,m::NarrativeConfig{});
    if(!m::valid(defs)||!state)throw std::invalid_argument("Invalid community story definitions");
    sim.registerPersistentComponent<CommunityStory>("demo.ai.community.story",1);
    registerAiDialogueComponent(sim);
    sim.world().add<CommunityStory>(base,CommunityStory{m::QuestLog{},std::move(*state)});
    sim.addPersistentLoadValidator("demo.ai.community.story",[base,defs,world](const World& w,std::string& reason){
        if(!w.alive(base))return true;
        const auto* s=w.tryGetConst<CommunityStory>(base);
        if(!s||!m::valid(s->quests)||!m::valid(s->narrative)||
           !m::narrativeStateError(world,m::NarrativeConfig{},s->narrative).empty()){
            reason="Community narrative state invalid";return false;
        }
        for(const auto& [id,p]:s->quests.quests){
            const auto d=defs.find(id);
            if(d==defs.end()||p.version!=d->second.version||!m::findStage(d->second,p.stage)){
                reason="Community quest state invalid";return false;
            }
        }
        return true;
    });
}
inline bool communityQuestCompleted(const CommunityStory& s){
    const auto it=s.quests.quests.find(communityQuest);
    return it!=s.quests.quests.end()&&it->second.status==m::QuestStatus::Completed;
}
inline bool communityHasLeader(g::GameCore& game,Simulation& sim,Entity base){
    const auto* c=sim.world().tryGetConst<AiOrganizationComponent>(base);
    const auto* root=c?findAiOffice(c->organization,1):nullptr;
    return root&&root->filled&&communityWorker(game,sim,base,Entity::fromPacked(root->occupant));
}
inline void sampleCommunityStory(g::GameCore& game,Simulation& sim,Entity base){
    auto& w=sim.world();const World& r=w;
    const auto* story=r.tryGetConst<AiEmergentStoryComponent>(base);
    const auto* s=r.tryGetConst<CommunityStory>(base);
    if(!s||!story||!communityHasLeader(game,sim,base)||story->history.events.empty()||
        story->history.events.back().tick!=sim.tick())return;
    if(s->quests.quests.contains(communityQuest)&&
        (!communityQuestCompleted(*s)||s->narrative.scenesStarted))return;
    auto* p=w.tryGet<AiBudgetParticipant>(base);
    if(p){p->sampleTick=sim.tick();p->revision=std::uint64_t(sim.tick())+1;}
}
inline std::optional<society::Contact> communityDialogueContact(const World& w,Entity source,Entity target){
    std::optional<society::Contact> result;
    w.eachExistingConst<society::Contact>([&](Entity e,const auto& c){
        if(w.alive(e)&&c.enabled&&society::valid(c)&&c.source==source&&c.target==target&&
           (!result||c.trust>result->trust))result=c;
    });
    return result;
}
template<class Agents>
bool communityDialoguePending(g::GameCore& game,Simulation& sim,Entity base,const Agents& agents,Entity actor){
    const World& w=sim.world();
    const auto* s=w.tryGetConst<CommunityStory>(base);
    if(agents.size()!=3||actor!=agents[0].actor||!s||!s->narrative.inScene||s->narrative.node!=1||
       !communityWorker(game,sim,base,actor)||!communityWorker(game,sim,base,agents[1].actor))return false;
    const auto listener=agents[1].actor;
    const auto* source=w.tryGetConst<society::Person>(actor);
    const auto* target=w.tryGetConst<society::Person>(listener);
    return source&&target&&source->enabled&&target->enabled&&society::valid(*source)&&society::valid(*target)&&
        w.tryGetConst<society::DisclosureScope>(actor)&&w.tryGetConst<society::DisclosureScope>(listener)&&
        communityDialogueContact(w,actor,listener).has_value();
}
// Explicit project-owned command/catalog identity. Only the optional local
// authoritative host enables this decoder; no network client input is trusted.
inline constexpr std::uint16_t communityLlmReplyCommand=0x7ffe;
inline constexpr std::uint64_t communityLlmCatalog=0x434f4d4d4c4c4d31ULL;
inline bool communityLlmPending(const World& w,Entity actor){
    const auto* c=w.tryGetConst<AiLlmBridgeComponent>(actor);
    return c&&(c->bridge.phase==AiLlmPhase::Waiting||c->bridge.phase==AiLlmPhase::Ready);
}
inline void cancelCommunityLlm(Simulation& sim,Entity actor){
    auto* c=sim.world().tryGet<AiLlmBridgeComponent>(actor);
    if(c)(void)cancelAiLlmRequest(c->bridge,c->bridge.lastRequest,sim.tick());
}
// Export only this fixed authored vocabulary: trust, one personality trait,
// and counts of firsthand successful memories for topics that may be shared.
// No entity IDs, raw memory records or unrelated world facts enter facts/options.
inline std::optional<AiLlmRequest> communityLlmSnapshot(const World& w,Entity base,Entity speaker,Entity listener){
    const auto* s=w.tryGetConst<CommunityStory>(base);
    const auto* person=w.tryGetConst<society::Person>(speaker);
    const auto* target=w.tryGetConst<society::Person>(listener);
    const auto* src=w.tryGetConst<society::DisclosureScope>(speaker);
    const auto* dst=w.tryGetConst<society::DisclosureScope>(listener);
    const auto* personality=w.tryGetConst<AiPersonalityComponent>(speaker);
    const auto* memory=w.tryGetConst<AiMemoryComponent>(speaker);
    const auto contact=communityDialogueContact(w,speaker,listener);
    if(!base.packed()||!communityDepot(w,base)||!s||!s->narrative.inScene||s->narrative.node!=1||
       !aiGroupMember(w,base,speaker)||!aiGroupMember(w,base,listener)||speaker==listener||
       !person||!target||!person->enabled||!target->enabled||!society::valid(*person)||!society::valid(*target)||
       !src||!dst||!contact||!personality||!memory||!validAiMemory(memory->memory))return {};
    for(const auto actor:{speaker,listener}){
        const auto* owner=w.tryGetConst<Owner>(actor);
        const auto* unit=w.tryGetConst<g::Unit>(actor);
        if(!owner||owner->player!=communitySeat||!unit||unit->hp <= Real{})return {};
    }
    AiLlmRequest req;req.scope=base.packed();req.catalog=communityLlmCatalog;req.purpose=AiLlmPurpose::Dialogue;
    req.facts={{1,contact->trust},{2,personality->personality.traits[static_cast<std::size_t>(AiTrait::Sociability)]}};
    req.options={1};
    const auto allowed=person->knowledge&src->shareTopics&dst->receiveTopics;
    const auto narrative=communityNarrativeWorld();
    for(std::uint32_t node=1;node<=2;++node){
        if(contact->trust<500||!(allowed&(std::uint64_t{1}<<(node-1)))||
           !m::sceneChoiceAllowed(narrative,s->narrative,narrative.nodes.at(1).choices[node]))continue;
        req.options.push_back(node+1);
        std::int32_t count=0;
        for(const auto& e:memory->memory.episodes)
            if(e.origin==AiEpisodeOrigin::Experienced&&e.subject==node&&e.topic==1)++count;
        req.facts.push_back({node+2,count});
    }
    return req;
}
inline bool communityLlmMatches(const World& w,Entity base,Entity speaker,Entity listener,const AiLlmRequest& req){
    const auto now=communityLlmSnapshot(w,base,speaker,listener);
    const auto* p=w.tryGetConst<AiBudgetParticipant>(speaker);
    return now&&p&&p->revision==req.revision&&req.scope==now->scope&&req.catalog==now->catalog&&
        req.purpose==now->purpose&&req.facts==now->facts&&req.options==now->options;
}
struct CommunityLlmDialogueState {bool attempted{};};
inline void io(Archive& ar,CommunityLlmDialogueState& s){ar(s.attempted);}
inline bool communityDialogueLlmPending(const World& w,Entity actor){
    const auto* c=w.tryGetConst<AiLlmBridgeComponent>(actor);
    return c&&communityLlmPending(w,actor)&&c->bridge.request.purpose==AiLlmPurpose::Dialogue;
}
struct CommunityLlmAdvice {bool waiting{};std::uint32_t choice{};};
inline CommunityLlmAdvice communityLlmDialogue(Simulation& sim,Entity base,Entity speaker,Entity listener,
    std::uint32_t replyTicks){
    auto& w=sim.world();const World& r=w;const auto tick=sim.tick();
    const auto* bridge=r.tryGetConst<AiLlmBridgeComponent>(speaker);
    const auto* p=r.tryGetConst<AiBudgetParticipant>(speaker);
    if(!replyTicks||!bridge||!p||p->sampleTick!=tick)return {};
    auto* state=w.tryGet<CommunityLlmDialogueState>(speaker);
    if(!state)return {};
    if(bridge->bridge.phase==AiLlmPhase::Waiting||bridge->bridge.phase==AiLlmPhase::Ready){
        const auto req=bridge->bridge.request;
        if(req.purpose!=AiLlmPurpose::Dialogue){cancelCommunityLlm(sim,speaker);return {};}
        if(tick>=req.expiresTick||!communityLlmMatches(r,base,speaker,listener,req)){
            cancelCommunityLlm(sim,speaker);return {};
        }
        if(bridge->bridge.phase==AiLlmPhase::Waiting)return {true,0};
        const auto choice=consumeAiLlmAdvice(sim,speaker,req.scope,req.catalog,
            [&](const World& snapshot,Entity actor,const AiLlmRequest& request,std::uint32_t id){
                return actor==speaker&&communityLlmMatches(snapshot,base,actor,listener,request)&&
                    (!id||std::binary_search(request.options.begin(),request.options.end(),id));
            });
        if(!choice)cancelCommunityLlm(sim,speaker);
        return {false,choice.value_or(0)};
    }
    // A single request for the single authored review scene. No retries after
    // abstention, expiry, cancellation, or insufficient local budget.
    if(state->attempted||bridge->bridge.lastRequest>=INT64_MAX||replyTicks>UINT32_MAX-tick)return {};
    auto req=communityLlmSnapshot(r,base,speaker,listener);
    if(!req||req->options.size()<2)return {};
    state->attempted=true;
    req->id=bridge->bridge.lastRequest+1;req->revision=p->revision;req->issuedTick=tick;req->expiresTick=tick+replyTicks;
    if(requestAiLlmAdvice(sim,speaker,*req,replyTicks,
        [&](const World& snapshot,Entity actor,const AiLlmRequest& request){
            return actor==speaker&&communityLlmMatches(snapshot,base,actor,listener,request);
        }))return {true,0};
    return {};
}
// Pre-planning owner barrier. Commands are local and synchronous, and the
// existing Quest/Narrative policies step exactly once per live depot tick.
template<class Agents>
void advanceCommunityStory(g::GameCore& game,Simulation& sim,Entity base,const Agents& agents,
    const m::QuestDefs& defs,const m::NarrativeWorld& narrative,std::uint32_t llmReplyTicks=0){
    auto& w=sim.world();const World& r=w;const auto tick=sim.tick();
    const auto* current=r.tryGetConst<CommunityStory>(base);
    const auto* story=r.tryGetConst<AiEmergentStoryComponent>(base);
    if(!current||!story||!communityDepot(r,base))return;
    auto next=*current;
    std::vector<m::QuestCommand> questCommands;
    std::vector<m::QuestEvent> questEvents;
    m::NarrativeInput input;
    const auto active=next.quests.quests.find(communityQuest);
    // Only deposits after quest activation count. The triggering delivery
    // must not be retroactively credited to a quest that did not yet exist.
    if(active!=next.quests.quests.end()&&active->second.status==m::QuestStatus::Active)
        for(const auto& e:story->history.events)
            if(e.tick==tick&&e.kind==1&&e.object==base.packed())questEvents.push_back({communityDepositEvent,1});
    const auto* p=r.tryGetConst<AiBudgetParticipant>(base);
    const bool fresh=!story->history.events.empty()&&story->history.events.back().tick==tick;
    const bool questMissing=active==next.quests.quests.end();
    const bool sceneReady=communityQuestCompleted(next)&&!next.narrative.scenesStarted&&agents.size()==3&&
        communityWorker(game,sim,base,agents[0].actor)&&communityWorker(game,sim,base,agents[1].actor)&&
        communityDialogueContact(r,agents[0].actor,agents[1].actor).has_value();
    if(p&&p->sampleTick==tick&&fresh&&communityHasLeader(game,sim,base)&&(questMissing||sceneReady)){
        AiStoryRule rule;rule.id=questMissing?1:2;rule.triggerKind=1;
        rule.minimumCount=questMissing?2:1;rule.windowTicks=10000000;
        rule.target=questMissing?AiStoryTarget::Quest:AiStoryTarget::Scene;
        rule.targetId=questMissing?communityQuest:communityScene;
        const std::array rules{rule};
        if(evaluateAiStory(sim,base,p->revision,rules,communityStoryCredits,
            [&](const World&,Entity director,const AiStoryRule&,const AiStoryEvent& e)->std::optional<std::int16_t>{
                if(director!=base||e.object!=base.packed()||e.tick!=tick||
                   !communityWorker(game,sim,base,Entity::fromPacked(e.subject)))return {};
                return 0;
            })==AiStoryStatus::Chosen){
            (void)dispatchAiStory(sim,base,[&](Entity director,const AiStoryOpportunity& proposal){
                if(director!=base||proposal.object!=base.packed()||!communityHasLeader(game,sim,base)||
                   !communityWorker(game,sim,base,Entity::fromPacked(proposal.subject)))return false;
                if(questMissing&&proposal.rule==1){
                    if(auto cmd=makeAiStoryQuest(defs,next.quests,proposal)){questCommands.push_back(*cmd);return true;}
                }else if(sceneReady&&proposal.rule==2&&next.narrative.lastCommand<INT64_MAX){
                    if(auto cmd=makeAiStoryScene(narrative,next.narrative,proposal,next.narrative.lastCommand+1)){
                        input.commands.push_back(*cmd);return true;
                    }
                }
                return false;
            });
        }
    }
    // A conversation reserves the ordinary worker action gate for this tick.
    // The sample was taken only after the actual gather lifecycle was reconciled.
    if(agents.size()==3&&communityDialoguePending(game,sim,base,agents,agents[0].actor)){
        const auto speaker=agents[0].actor,listener=agents[1].actor;
        const auto* participant=r.tryGetConst<AiBudgetParticipant>(speaker);
        const auto* progress=r.tryGetConst<GatherProgress>(speaker);
        const auto* scope=r.tryGetConst<society::DisclosureScope>(speaker);
        const auto* receive=r.tryGetConst<society::DisclosureScope>(listener);
        const auto contact=communityDialogueContact(r,speaker,listener);
        const auto* person=r.tryGetConst<society::Person>(speaker);
        const auto* target=r.tryGetConst<society::Person>(listener);
        if(participant&&participant->sampleTick==tick&&progress&&progress->candidateTick!=tick&&
           !progress->inFlight&&aiGameOrderIdle(r,speaker)&&scope&&receive&&contact&&person&&target&&
           person->enabled&&target->enabled&&society::valid(*target)&&target->sampledTick==tick&&
           next.narrative.lastCommand<INT64_MAX){
            const auto disclosure=scope->shareTopics&receive->receiveTopics;
            const auto conversation=static_cast<std::uint64_t>(next.narrative.scenesStarted);
            const auto turn=next.narrative.lastCommand;
            AiDialogueContext context{conversation,turn,listener.packed(),0,disclosure,contact->trust,500,0};
            std::array<AiDialogueOption,3> options{};
            for(std::size_t i=0;i<options.size();++i){
                auto& o=options[i];o.choice=i+1;o.eligible=true;
                if(i){o.requiredTopics=o.disclosedTopics=std::uint64_t{1}<<(i-1);
                    o.minimumTrust=500;o.priority=100;
                    o.traitWeights[static_cast<std::size_t>(AiTrait::Sociability)]=100;}
                o.eligible=m::sceneChoiceAllowed(narrative,next.narrative,narrative.nodes.at(1).choices[i]);
            }
            const auto advice=communityLlmDialogue(sim,base,speaker,listener,llmReplyTicks);
            // Valid external advice is a preference among the same legal
            // options. The normal dialogue policy and owner gate still run.
            if(advice.choice)for(auto& o:options)if(o.choice==advice.choice)o.priority+=10000;
            if(!advice.waiting&&evaluateAiDialogue(sim,speaker,listener,participant->revision,context,options,communityDialogueCredits,
                [&](const World&,Entity a,Entity b,std::uint64_t,const auto& c,auto){
                    return a==speaker&&b==listener&&c.conversation==conversation&&c.turn==turn&&
                        c.disclosureTopics==disclosure&&communityDialoguePending(game,sim,base,agents,a);
                })==AiDialogueStatus::Chosen){
                (void)dispatchAiDialogue(sim,speaker,listener,conversation,turn,
                    [&](Entity a,Entity b,const AiDialogueComponent& choice){
                        const auto* src=r.tryGetConst<society::DisclosureScope>(a);
                        const auto* dst=r.tryGetConst<society::DisclosureScope>(b);
                        if(a!=speaker||b!=listener||!src||!dst||
                           (choice.result.disclosedTopics&~(src->shareTopics&dst->receiveTopics))||
                           !communityDialoguePending(game,sim,base,agents,a))return false;
                        if(auto cmd=makeAiNarrativeChoice(narrative,next.narrative,choice,conversation,turn,1,
                            next.narrative.lastCommand+1)){input.commands.push_back(*cmd);return true;}
                        return false;
                    });
            }
        }
    }
    const auto journal=m::stepQuests(defs,next.quests,tick,questCommands,questEvents);
    const auto report=m::stepNarrative(narrative,m::NarrativeConfig{},next.narrative,tick,input);
    if(!journal||!report)throw std::runtime_error("Community story owner step failed");
    // Canonical journal/backlog/taken state is the receipt, never the proposal.
    auto* out=w.tryGet<CommunityStory>(base);
    if(out)*out=std::move(next);
}
} // namespace ai_gather_demo
