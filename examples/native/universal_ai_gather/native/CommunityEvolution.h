#pragma once
#include "Community.h"
#include <aiverselib/BehaviorEvolutionEcs.h>

namespace ai_gather_demo {
inline constexpr std::uint32_t communityGenomeCount=3;
// One trial per worker/genome/generation. The depot's existing evolutionary
// population is the sole fitness owner; this mask tracks fair allocation.
struct CommunityTrialHistory {
    std::uint32_t generation{};
    std::uint8_t completed{};
};
inline void io(Archive& ar,CommunityTrialHistory& h){
    ar(h.generation,h.completed);
    if(h.completed&~7u)ar.fail();
}
template<class Agents>
void setupCommunityEvolution(Simulation& sim,Entity base,const Agents& agents){
    registerAiEvolutionComponents(sim);
    sim.registerPersistentComponent<CommunityTrialHistory>("demo.ai.community.trial-history",1);
    AiEvolutionComponent c;
    c.state.config.eliteCount=1;
    c.state.config.parentCount=2;
    c.state.config.trialsPerGenome=3;
    c.state.config.mutationAmplitude=400;
    c.state.config.mutationPermille=500;
    c.state.config.seed=0x434f4d4d554e4954ULL;
    c.state.population.resize(communityGenomeCount);
    for(std::size_t i=0;i<c.state.population.size();++i)c.state.population[i].id=static_cast<std::uint32_t>(i+1);
    // Per-node utility coefficients; neutral, node 1 preference, node 2 preference.
    c.state.population[1].genes[0]=1000;c.state.population[1].genes[1]=-1000;
    c.state.population[2].genes[0]=-1000;c.state.population[2].genes[1]=1000;
    if(!validAiEvolution(c.state))throw std::invalid_argument("Invalid community strategy population");
    auto& w=sim.world();
    w.add<AiEvolutionComponent>(base,std::move(c));
    for(const auto& a:agents){
        w.add<AiEvolutionTrialComponent>(a.actor);
        w.add<CommunityTrialHistory>(a.actor);
    }
    sim.addPersistentLoadValidator("demo.ai.community.evolution",[base,agents](const World& read,std::string& reason){
        if(!read.alive(base))return true;
        const auto* population=read.tryGetConst<AiEvolutionComponent>(base);
        if(!population||!validAiEvolution(population->state)||
           population->state.population.size()!=communityGenomeCount||population->state.config.trialsPerGenome!=3){
            reason="Community strategy population invalid";return false;
        }
        std::array<std::uint32_t,communityGenomeCount> completed{},pending{};
        bool allPresent=true;
        for(const auto& a:agents){
            if(!read.alive(a.actor)){allPresent=false;continue;}
            const auto* h=read.tryGetConst<CommunityTrialHistory>(a.actor);
            const auto* t=read.tryGetConst<AiEvolutionTrialComponent>(a.actor);
            const auto* p=read.tryGetConst<GatherProgress>(a.actor);
            if(!h||!t||!p||!validAiEvolutionTrial(*t)||h->generation>population->state.generation||(h->completed&~7u)||
               (t->active&&(!p->inFlight||t->group!=base||t->generation!=population->state.generation||
                !t->genome||t->genome>communityGenomeCount||h->generation!=t->generation||
                (h->completed&(1u<<(t->genome-1)))))){
                reason="Community strategy trial invalid";return false;
            }
            if(h->generation==population->state.generation)
                for(std::size_t i=0;i<communityGenomeCount;++i)if(h->completed&(1u<<i))++completed[i];
            if(t->active)++pending[t->genome-1];
        }
        for(std::size_t i=0;i<communityGenomeCount;++i)
            if(completed[i]>population->state.population[i].samples||
               (allPresent&&completed[i]!=population->state.population[i].samples)||
               population->state.population[i].samples+pending[i]>population->state.config.trialsPerGenome){
                reason="Community strategy allocation invalid";return false;
            }
        return true;
    });
}
// Drop a tentative assignment if no canonical order was accepted. No fitness
// is invented for refused reservations, departed workers or ambiguous cargo.
inline void cancelCommunityTrial(Simulation& sim,Entity actor){
    const auto* t=sim.world().tryGetConst<AiEvolutionTrialComponent>(actor);
    if(t&&t->active)(void)cancelAiEvolutionTrial(sim,actor,t->lastAssignment,
        [](const World&,Entity,const AiEvolutionTrialComponent&){return true;});
}
template<class Agents>
void sampleCommunityEvolution(g::GameCore& game,Simulation& sim,Entity base,const Agents& agents){
    auto& w=sim.world();const World& read=w;
    for(const auto& a:agents)
        if(!communityWorker(game,sim,base,a.actor))cancelCommunityTrial(sim,a.actor);
    const auto* c=read.tryGetConst<AiEvolutionComponent>(base);
    if(!c||!communityDepot(read,base)||!aiEvolutionReady(c->state))return;
    if(std::any_of(agents.begin(),agents.end(),[&](const auto& a){
        const auto* t=read.tryGetConst<AiEvolutionTrialComponent>(a.actor);return t&&t->active;
    }))return;
    auto* p=w.tryGet<AiBudgetParticipant>(base);
    if(p){p->sampleTick=sim.tick();p->revision=std::uint64_t(sim.tick())+1;}
}
template<class Agents>
void advanceCommunityEvolution(g::GameCore& game,Simulation& sim,Entity base,const Agents& agents){
    const World& w=sim.world();
    const auto* c=w.tryGetConst<AiEvolutionComponent>(base);
    if(!c||!aiEvolutionReady(c->state)||!communityDepot(w,base))return;
    (void)evolveAiPopulation(sim,base,c->state.revision,[&](const World& snapshot,Entity group,const AiEvolutionState&){
        return group==base&&std::all_of(agents.begin(),agents.end(),[&](const auto& a){
            const auto* t=snapshot.tryGetConst<AiEvolutionTrialComponent>(a.actor);
            return communityWorker(game,sim,base,a.actor)&&t&&!t->active;
        });
    });
}
// Assign before the existing slot observation. Rotate each worker's order to
// reduce scheduling bias; exactly one scored trip per genome/worker is allowed.
// First delivery is a warm-up (spawn positions need not be comparable).
// Every fourth completed-delivery boundary also leaves a free exploration
// trip, so Creativity does not compete with assigned genome scoring.
template<class Agents>
void beginCommunityTrial(g::GameCore& game,Simulation& sim,Entity base,const Agents& agents,std::size_t ordinal){
    auto& w=sim.world();const World& r=w;const auto actor=agents[ordinal].actor;
    const auto* c=r.tryGetConst<AiEvolutionComponent>(base);
    const auto* progress=r.tryGetConst<GatherProgress>(actor);
    const auto* trial=r.tryGetConst<AiEvolutionTrialComponent>(actor);
    auto* history=w.tryGet<CommunityTrialHistory>(actor);
    if(!c||!validAiEvolution(c->state)||!progress||!progress->delivered||progress->delivered%4==0||progress->inFlight||
       !trial||trial->active||!history||!communityWorker(game,sim,base,actor)||
       !communityMayWork(r,base,actor,sim.tick()))return;
    if(history->generation!=c->state.generation)*history={c->state.generation,0};
    for(std::size_t k=0;k<communityGenomeCount;++k){
        const auto id=static_cast<std::uint32_t>((ordinal+k+c->state.generation%communityGenomeCount)%communityGenomeCount+1);
        if(history->completed&(1u<<(id-1)))continue;
        const auto* genome=findAiGenome(c->state,id);
        if(!genome)continue;
        std::uint32_t reserved=0;
        for(const auto& a:agents){
            const auto* t=r.tryGetConst<AiEvolutionTrialComponent>(a.actor);
            if(t&&t->active&&t->generation==c->state.generation&&t->genome==id)++reserved;
        }
        if(genome->samples+reserved>=c->state.config.trialsPerGenome)continue;
        const auto assignment=(std::uint64_t(sim.tick())+1)*256+ordinal;
        (void)assignAiEvolutionTrial(sim,base,actor,id,assignment,
            [&](const World& snapshot,Entity group,Entity who,std::uint32_t generation,const AiStrategyGenome& g,std::uint64_t receipt){
                return group==base&&who==actor&&generation==c->state.generation&&g.id==id&&receipt==assignment&&
                    communityMayWork(snapshot,base,who,sim.tick());
            });
        return;
    }
}
// Existing owner-side ranking gets bounded coefficients; eligibility and
// actual reservations never depend on the genome.
inline std::int32_t communityEvolutionUtility(const Simulation& sim,Entity actor,std::int64_t key){
    if(key<=0||key>2)return 0;
    const auto* g=currentAiEvolutionGenome(sim,actor);
    return g?g->genes[static_cast<std::size_t>(key-1)]/5:0;
}
inline void finishCommunityTrial(g::GameCore& game,Simulation& sim,Entity base,Entity actor,
    std::size_t ordinal,const AiOwnerEventBatch& deposits,bool success){
    auto& w=sim.world();const World& r=w;const auto tick=sim.tick();
    const auto* t=r.tryGetConst<AiEvolutionTrialComponent>(actor);
    if(!t||!t->active)return;
    const auto* c=r.tryGetConst<AiEvolutionComponent>(base);
    const auto* h=r.tryGetConst<CommunityTrialHistory>(actor);
    if(!c||!h||!communityWorker(game,sim,base,actor)||t->generation!=c->state.generation||
       h->generation!=t->generation||tick<=t->startedTick){cancelCommunityTrial(sim,actor);return;}
    const auto elapsed=tick-t->startedTick;
    // Success is worth 1..1000, with faster actual trips scoring higher.
    // Failed empty trips score -1000. No reward from planner predictions.
    const auto reward=static_cast<std::int16_t>(success?1000-std::min(elapsed,999u):-1000);
    const auto assignment=t->lastAssignment;
    const auto genome=t->genome;
    const AiEvolutionFitness f{(std::uint64_t(tick)+1)*256+ordinal,t->generation,genome,reward};
    if(!finishAiEvolutionTrial(sim,actor,assignment,c->state.revision,f,
        [&](const World& snapshot,Entity who,const AiEvolutionTrialComponent& trial,const AiStrategyGenome&,
            const AiEvolutionFitness& fitness,std::uint32_t now){
            const auto* p=snapshot.tryGetConst<GatherProgress>(who);
            const auto* cargo=snapshot.tryGetConst<g::Cargo>(who);
            const auto* orders=snapshot.tryGetConst<g::Orders>(who);
            const bool deposited=std::any_of(deposits.rows.begin(),deposits.rows.end(),[&](const auto& row){
                return row.tick==now&&row.event.kind==1&&row.event.actor==who&&row.event.object==base;
            });
            return who==actor&&trial.group==base&&p&&p->inFlight&&fitness.reward==reward&&
                (success?deposited:(!deposited&&cargo&&cargo->amount == Real{}&&orders&&orders->queue.empty()));
        }))throw std::runtime_error("Community strategy fitness rejected");
    auto* out=w.tryGet<CommunityTrialHistory>(actor);
    if(out)out->completed|=static_cast<std::uint8_t>(1u<<(genome-1));
}
} // namespace ai_gather_demo
