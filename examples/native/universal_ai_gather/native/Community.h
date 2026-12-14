#pragma once
#include "GatherModule.h"
#include <aiverselib/BehaviorOwnerEvents.h>
#include <aiverselib/BehaviorOrganizationEcs.h>
#include <aiverselib/BehaviorCultureEcs.h>
#include <aiverselib/BehaviorLivingWorldEcs.h>
#include <aiverselib/BehaviorIntelligenceEcs.h>
#include <aiverselib/BehaviorEmergentStoryEcs.h>
#include <aiverselib/world/SocietyEcs.h>
#include <array>

namespace ai_gather_demo {
namespace g=aiverse::game;

struct CommunityConfig {
    bool enabled{};
    std::uint32_t deliveries{3},delegationTicks{200},llmReplyTicks{},llmStrategyTicks{};
};
inline constexpr std::uint64_t communityWorkRight=1,communityCoordinateRight=2;
inline constexpr std::uint32_t communityOrganizationCredits=256,communityIntelligenceCredits=65;
inline constexpr std::uint8_t communitySeat=2;

inline bool communityDepot(const World& w,Entity base){
    const auto* owner=w.tryGetConst<Owner>(base);
    const auto* unit=w.tryGetConst<g::Unit>(base);
    return w.alive(base)&&owner&&owner->player==communitySeat&&unit&&unit->hp > Real{};
}
inline bool communityWorker(g::GameCore& game,Simulation& sim,Entity base,Entity actor){
    return communityDepot(sim.world(),base)&&aiGroupMember(sim.world(),base,actor)&&
        aiGameOrderActor(game,sim,actor,communitySeat);
}
// Reuse the actual depot entity as the organizational blackboard. Offices
// are governance roles, not Transform parents or a new economy. The three
// workers retain their existing resource and reservation owners.
template<class Agents,class Slots>
void setupCommunity(Simulation& sim,Entity base,const Agents& agents,const Slots& slots){
    if(agents.size()!=3||slots.empty()||slots.size()>16)
        throw std::invalid_argument("Community demo requires three workers and 1-16 slots");
    registerAiBlackboardComponents(sim);
    registerAiOrganizationComponent(sim);
    registerAiCultureComponents(sim);
    registerAiMemoryComponent(sim);
    registerAiPersonalityComponent(sim);
    registerAiIntelligenceComponent(sim);
    registerAiEmergentStoryComponent(sim);
    society::registerPersistence(sim);
    society::registerDisclosurePersistence(sim);
    auto& w=sim.world();
    w.add<AiBlackboardComponent>(base);
    w.add<AiEmergentStoryComponent>(base);
    AiOrganizationComponent org;
    // 1 foreman; 2 coordinator; 3 worker. Only the foreman owns the
    // coordination permission; it may temporarily delegate it to office 2.
    org.organization.offices={{1,0,3,communityCoordinateRight,0,false},
        {2,1,communityWorkRight,0,0,false},{3,1,communityWorkRight,0,0,false}};
    w.add<AiOrganizationComponent>(base,std::move(org));
    AiCultureComponent culture;
    culture.culture.config.learningRate=250;
    culture.culture.config.teachingRate=500;
    for(const auto& s:slots)culture.culture.norms.push_back({static_cast<std::uint32_t>(s.key),500,false});
    w.add<AiCultureComponent>(base,std::move(culture));
    const auto topics=(std::uint64_t{1}<<slots.size())-1;
    for(const auto& a:agents){
        w.add<AiBlackboardRefComponent>(a.actor,AiBlackboardRefComponent{base});
        w.add<AiCulturalLearnerComponent>(a.actor);
        w.add<AiMemoryComponent>(a.actor);
        w.add<AiIntelligenceComponent>(a.actor);
        AiPersonalityComponent personality;
        personality.personality.traits[static_cast<std::size_t>(AiTrait::Discipline)]=
            static_cast<std::uint16_t>(400+std::min<std::uint32_t>(a.definition==4?1u:a.definition,6)*100);
        w.add<AiPersonalityComponent>(a.actor,personality);
        w.add<society::Person>(a.actor);
        w.add<society::DisclosureScope>(a.actor,society::DisclosureScope{topics,topics});
        w.add<society::Message>(a.actor,society::Message{a.actor,0,true});
    }
    for(const auto& a:agents)for(const auto& b:agents)if(a.actor!=b.actor){
        const auto contact=w.create();
        w.add<society::Contact>(contact,society::Contact{a.actor,b.actor,800,true});
    }
}
inline bool communityMayWork(const World& w,Entity base,Entity actor,std::uint32_t tick){
    return communityDepot(w,base)&&hasAiOrganizationAuthority(w,base,actor,communityWorkRight,tick);
}
// Explicit governance lifecycle before shared budget. Departed/disabled
// members lose their appointment, and loss of the leader clears the offices
// so remaining members can participate in a new election.
inline void sampleCommunity(g::GameCore& game,Simulation& sim,Entity base){
    auto& w=sim.world();const World& read=w;
    auto* p=w.tryGet<AiBudgetParticipant>(base);
    if(!p)return;
    p->sampleTick=UINT32_MAX;
    const auto* c=read.tryGetConst<AiOrganizationComponent>(base);
    if(!c||!validAiOrganizationComponent(*c)||!communityDepot(read,base))return;
    const auto* root=findAiOffice(c->organization,1);
    const bool lostRoot=root&&root->filled&&!communityWorker(game,sim,base,Entity::fromPacked(root->occupant));
    std::vector<std::uint32_t> remove;
    for(const auto& office:c->organization.offices)
        if(office.filled&&(lostRoot||!communityWorker(game,sim,base,Entity::fromPacked(office.occupant))))
            remove.push_back(office.id);
    for(auto id:remove){
        c=read.tryGetConst<AiOrganizationComponent>(base);
        if(!c)break;
        (void)setAiOrganizationOffice(sim,base,c->organization.revision,id,std::nullopt,
            [&,id](const World&,Entity group,std::uint32_t office,std::optional<Entity> member,std::uint64_t){
                return group==base&&office==id&&!member;
            });
    }
    c=read.tryGetConst<AiOrganizationComponent>(base);
    root=c?findAiOffice(c->organization,1):nullptr;
    if(root&&!root->filled){
        // Each fresh election attempt is an explicit new observation epoch.
        p=w.tryGet<AiBudgetParticipant>(base);
        if(p){p->sampleTick=sim.tick();p->revision=std::uint64_t(sim.tick())+1;}
    }
}
template<class Agents>
void prepareCommunity(g::GameCore& game,Simulation& sim,Entity base,const Agents& agents,const CommunityConfig& cfg){
    auto& w=sim.world();const World& read=w;const auto tick=sim.tick();
    const auto* c=read.tryGetConst<AiOrganizationComponent>(base);
    const auto* p=read.tryGetConst<AiBudgetParticipant>(base);
    if(!c||!p||!communityDepot(read,base)||!validAiOrganizationComponent(*c))return;
    const auto* root=findAiOffice(c->organization,1);
    if(root&&!root->filled&&p->sampleTick==tick){
        std::vector<AiOfficeCandidate> candidates;
        for(const auto& a:agents){
            if(!communityWorker(game,sim,base,a.actor))continue;
            const auto* personality=read.tryGetConst<AiPersonalityComponent>(a.actor);
            const auto* progress=read.tryGetConst<GatherProgress>(a.actor);
            if(!personality||!progress)continue;
            const auto discipline=personality->personality.traits[static_cast<std::size_t>(AiTrait::Discipline)];
            const auto score=std::min<std::uint32_t>(1000,discipline+std::min(progress->delivered,10u)*20);
            candidates.push_back({a.actor.packed(),static_cast<std::int16_t>(score),true});
        }
        if(!candidates.empty()&&evaluateAiOrganization(sim,base,p->revision,1,candidates,50,communityOrganizationCredits,
            [&](const World&,Entity group,std::uint32_t office,auto rows,std::uint64_t){
                return group==base&&office==1&&rows.size()==candidates.size();
            })==AiGroupStatus::Complete){
            (void)dispatchAiOrganization(sim,base,[&](const World&,Entity group,const AiOfficeProposal& choice){
                return group==base&&choice.office==1&&communityWorker(game,sim,base,Entity::fromPacked(choice.member));
            });
        }
    }
    c=read.tryGetConst<AiOrganizationComponent>(base);
    root=c?findAiOffice(c->organization,1):nullptr;
    if(!root||!root->filled)return;
    const auto leader=Entity::fromPacked(root->occupant);
    if(!communityWorker(game,sim,base,leader))return;
    // The elected leader's project policy fills remaining offices in stable
    // member order. These are explicit owner appointments, not extra commands.
    for(const auto officeId:{2u,3u}){
        c=read.tryGetConst<AiOrganizationComponent>(base);
        if(!c)return;
        const auto* office=findAiOffice(c->organization,officeId);
        if(!office||office->filled)continue;
        for(const auto& a:agents){
            if(!communityWorker(game,sim,base,a.actor)||std::any_of(c->organization.offices.begin(),
                c->organization.offices.end(),[&](const auto& o){return o.filled&&o.occupant==a.actor.packed();}))continue;
            (void)setAiOrganizationOffice(sim,base,c->organization.revision,officeId,a.actor,
                [&](const World& snapshot,Entity group,std::uint32_t id,std::optional<Entity> member,std::uint64_t){
                    return group==base&&id==officeId&&member&&*member==a.actor&&
                        hasAiOrganizationAuthority(snapshot,base,leader,communityCoordinateRight,tick)&&
                        communityWorker(game,sim,base,*member);
                });
            break;
        }
    }
    c=read.tryGetConst<AiOrganizationComponent>(base);
    if(!c)return;
    const auto* coordinator=findAiOffice(c->organization,2);
    if(coordinator&&coordinator->filled&&
        !hasAiOrganizationAuthority(read,base,Entity::fromPacked(coordinator->occupant),communityCoordinateRight,tick)){
        (void)setAiOrganizationDelegation(sim,base,leader,c->organization.revision,1,2,
            communityCoordinateRight,cfg.delegationTicks,
            [&](const World& snapshot,Entity group,Entity issuer,std::uint32_t from,std::uint32_t to,
                std::uint64_t rights,std::uint64_t ttl,std::uint64_t){
                return group==base&&issuer==leader&&from==1&&to==2&&rights==communityCoordinateRight&&
                    ttl==cfg.delegationTicks&&hasAiOrganizationAuthority(snapshot,base,leader,rights,tick);
            });
    }
}
// The native gather owner's observed slot-ranking pass can use bounded
// learned preference as utility. A coordination right permits a stronger
// preference, never extra capacity, hidden slots or a reservation override.
inline std::int32_t communitySlotUtility(const World& w,Entity base,Entity actor,
    std::int64_t key,std::uint32_t tick){
    const auto* c=w.tryGetConst<AiCulturalLearnerComponent>(actor);
    if(!c||key<=0||key>16)return 0;
    const auto weight=hasAiOrganizationAuthority(w,base,actor,communityCoordinateRight,tick)?200:100;
    return aiCulturalUtility(c->learner,static_cast<std::uint32_t>(key),static_cast<std::int16_t>(weight))/10;
}
// Called exactly once by the existing in-flight Gather lifecycle BEFORE
// progress is cleared. Only a verified deposit or a terminated empty order
// contributes feedback. The existing GameCore economy has already deposited
// the resource; no resource balances are written here.
inline void recordCommunityOutcome(g::GameCore& game,Simulation& sim,Entity base,Entity actor,
    std::size_t ordinal,const GatherProgress& progress,const AiOwnerEventBatch& deposits,bool success){
    auto& w=sim.world();const World& read=w;const auto tick=sim.tick();
    if(!communityWorker(game,sim,base,actor)||!progress.inFlight||progress.key<=0||progress.key>16||ordinal>=16)return;
    const auto norm=static_cast<std::uint32_t>(progress.key);
    const auto receipt=(std::uint64_t(tick)+1)*256+ordinal;
    const auto verify=[&](const World& snapshot){
        const auto* p=snapshot.tryGetConst<GatherProgress>(actor);
        const auto* cargo=snapshot.tryGetConst<g::Cargo>(actor);
        const auto* orders=snapshot.tryGetConst<g::Orders>(actor);
        const bool deposited=std::any_of(deposits.rows.begin(),deposits.rows.end(),[&](const auto& row){
            return row.tick==tick&&row.event.kind==1&&row.event.actor==actor&&row.event.object==base;
        });
        return p&&p->inFlight&&p->key==norm&&communityWorker(game,sim,base,actor)&&
            (success?deposited:(!deposited&&cargo&&cargo->amount == Real{}&&orders&&orders->queue.empty()));
    };
    if(!verify(read))return;
    const auto* culture=read.tryGetConst<AiCultureComponent>(base);
    const auto* learner=read.tryGetConst<AiCulturalLearnerComponent>(actor);
    if(!culture||!learner)return;
    const std::int16_t reward=success?1000:-500;
    const std::array outcomes{AiCultureOutcome{receipt,norm,reward,1000}};
    if(!recordAiCultureOutcomes(sim,base,culture->culture.revision,outcomes,
        [&](const World& snapshot,Entity group,auto rows){
            return group==base&&rows.size()==1&&rows[0].receipt==receipt&&rows[0].norm==norm&&
                rows[0].reward==reward&&verify(snapshot);
        }))throw std::runtime_error("Community cultural receipt rejected");
    // A worker learns its own observed practice in the first training cohort.
    // This is not a simulated birth or population generation transition.
    const std::array allowed{norm};
    if(!teachAiCulture(sim,base,actor,learner->learner.revision,receipt,1,allowed,
        [&](const World& snapshot,Entity group,Entity who,std::uint64_t id,std::uint32_t generation,auto ids){
            return group==base&&who==actor&&id==receipt&&generation==1&&ids.size()==1&&ids[0]==norm&&verify(snapshot);
        }))throw std::runtime_error("Community teaching receipt rejected");
    const auto* memory=read.tryGetConst<AiMemoryComponent>(actor);
    const auto* personality=read.tryGetConst<AiPersonalityComponent>(actor);
    if(memory&&personality){
        const AiLivingEvent event{{receipt,norm,0,tick,tick,success?1u:2u,200,1000,AiEpisodeOrigin::Experienced},
            {receipt,{0,static_cast<std::int16_t>(success?0:100),static_cast<std::int16_t>(success?200:0),0},1000}};
        (void)recordAiLivingEvent(sim,actor,memory->memory.revision,personality->personality.revision,event,
            [&](const World& snapshot,Entity who,std::uint32_t at,const AiLivingEvent& e){
                return who==actor&&at==tick&&e.episode.id==receipt&&e.episode.subject==norm&&verify(snapshot);
            });
    }
    if(success){
        // Claim N means node N has yielded a confirmed delivery, not that
        // it is still stocked or reachable. Empty trips do not refute history.
        const auto* intel=read.tryGetConst<AiIntelligenceComponent>(actor);
        if(intel){
            const AiIntelEvidence evidence{receipt,norm,receipt,actor.packed(),tick,tick,
                1000,1000,static_cast<std::uint8_t>(norm-1),AiIntelPolarity::Supports};
            if(recordAiIntelligence(sim,actor,intel->state.revision,evidence,
                [&](const World& snapshot,Entity observer,const AiIntelEvidence& e){
                    return observer==actor&&e.receipt==receipt&&e.root==receipt&&
                        e.claim==norm&&e.source==actor.packed()&&verify(snapshot);
                })==AiIntelIntake::Invalid)
                throw std::runtime_error("Community intelligence receipt rejected");
        }
        auto* msg=w.tryGet<society::Message>(actor);
        if(msg&&msg->source==actor)msg->topics|=std::uint64_t{1}<<(norm-1);
    }
}
// Sample only on an existing admitted worker visit, after SOCIETY knowledge
// has advanced. Intelligence is advisory and never consumes the action stamp.
template<class Agents>
void assessCommunityIntelligence(g::GameCore& game,Simulation& sim,Entity base,const Agents& agents){
    const World& w=sim.world();
    for(const auto& a:agents){
        if(!communityWorker(game,sim,base,a.actor))continue;
        const auto* p=w.tryGetConst<AiBudgetParticipant>(a.actor);
        const auto* intel=w.tryGetConst<AiIntelligenceComponent>(a.actor);
        const auto* person=w.tryGetConst<society::Person>(a.actor);
        if(!p||p->sampleTick!=sim.tick()||!intel||!person)continue;
        const AiIntelEvidence* latest=nullptr;
        for(const auto& e:intel->state.evidence)
            if((person->knowledge&(std::uint64_t{1}<<e.topic))&&(!latest||e.receipt>latest->receipt))latest=&e;
        if(!latest)continue;
        const auto claim=latest->claim;
        const auto topic=latest->topic;
        (void)evaluateAiIntelligence(sim,a.actor,p->revision,claim,topic,600,communityIntelligenceCredits,
            [&](const World& snapshot,Entity observer,std::uint64_t id,std::uint8_t bit){
                const auto* scope=snapshot.tryGetConst<society::DisclosureScope>(observer);
                return observer==a.actor&&id==claim&&bit==topic&&scope&&
                    (scope->receiveTopics&(std::uint64_t{1}<<bit))&&communityWorker(game,sim,base,observer);
            });
    }
}
} // namespace ai_gather_demo
