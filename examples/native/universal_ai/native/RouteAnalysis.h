#pragma once
#include "CollectiveRoute.h"
#include <aiverselib/BehaviorCounterfactualEcs.h>
#include <aiverselib/BehaviorLearningEcs.h>
#include <aiverselib/BehaviorDecisionEcs.h>

namespace ai_waypoint_demo {

// Project-specific utility and context identity. Only the canonical next
// route action is eligible; do not manufacture a counterfactual alternative.
inline constexpr std::uint64_t routeAnalysisContext=1,routeAnalysisModel=1;
inline constexpr std::uint32_t routePredictionCredits=128;
inline constexpr std::int32_t routeSuccessReward=1000,routeFailureReward=-500;

inline bool routeOutcomeReached(const World& world,Entity actor,const Binding& lane,std::uint32_t action){
    const auto* tr=world.tryGetConst<Transform>(actor);
    return tr&&action>=1&&action<=2&&
        (tr->pos-lane.points[action-1]).xz().length()<=Real::fromRatio(3,4);
}
inline bool verifyRouteOutcome(g::GameCore& game,Simulation& sim,const World& world,
    const Binding& b,const Binding& lane,Entity actor,std::uint32_t action,std::uint32_t acceptedTick,
    std::int64_t actualMilli){
    const auto* route=world.tryGetConst<RouteProgress>(actor);
    if(actor!=b.actor||sim.tick()<=acceptedTick||!route||route->progress.visited>=2||
        action!=desiredAction(route->progress)||!aiGameOrderActor(game,sim,actor,b.owner)||
        !aiGameOrderIdle(world,actor))return false;
    const auto reward=routeOutcomeReached(world,actor,lane,action)?routeSuccessReward:routeFailureReward;
    return actualMilli==std::int64_t(reward)*1000;
}
// Outcome collection is independent of decision cadence. No reward from an
// accepted order alone; missing lane or expired trials are not failures.
inline void observeRouteReflection(g::GameCore& game,Simulation& sim,const Binding& b,
    const Binding* lane,bool idle){
    const World& read=sim.world();
    const auto* c=read.tryGetConst<AiCounterfactualComponent>(b.actor);
    if(!c||!c->state.pending)return;
    const auto pending=*c->state.pending;const auto revision=c->state.revision;
    if(lane&&idle&&pending.context==routeAnalysisContext&&pending.model==routeAnalysisModel){
        const auto actual=std::int64_t(routeOutcomeReached(read,b.actor,*lane,pending.chosen.action)?
            routeSuccessReward:routeFailureReward)*1000;
        (void)recordAiReflectionOutcome(sim,b.actor,revision,pending.receipt,actual,
            [&](const World& world,Entity actor,std::uint32_t tick,const AiReflectionDecision& d,std::int64_t value){
                return tick==sim.tick()&&d.context==routeAnalysisContext&&d.model==routeAnalysisModel&&
                    verifyRouteOutcome(game,sim,world,b,*lane,actor,d.chosen.action,d.tick,value);
            });
    }
    (void)expireAiReflection(sim,b.actor);
}
inline bool routeReflectionNeedsSummary(const World& w,Entity actor){
    const auto* c=w.tryGetConst<AiCounterfactualComponent>(actor);
    return c&&!c->state.history.empty()&&(!c->sampled||c->historyRevision!=c->state.revision);
}
// Explicit modeled success/failure prior (four successes, one failure),
// updated only from bounded, completed same-action observations. This is a
// simple illustrative calibration, not measured navigation reliability.
inline std::uint32_t routeSuccessPermille(const AiReflectionState& s,std::uint32_t action){
    std::uint32_t successes=4,total=5;
    for(const auto& row:s.history){
        const auto& d=row.decision;
        if(d.context!=routeAnalysisContext||d.model!=routeAnalysisModel||d.chosen.action!=action)continue;
        ++total;if(row.actualMilli==std::int64_t(routeSuccessReward)*1000)++successes;
    }
    return successes*1000/total;
}
inline void prepareRouteAnalysis(g::GameCore& game,Simulation& sim,const CollectiveRoute& route,
    std::span<const Binding> bindings){
    const World& read=sim.world();const auto tick=sim.tick();
    for(const auto& b:bindings){
        const auto* participant=read.tryGetConst<AiBudgetParticipant>(b.actor);
        const auto* progress=read.tryGetConst<RouteProgress>(b.actor);
        const auto* reflection=read.tryGetConst<AiCounterfactualComponent>(b.actor);
        if(!participant||participant->sampleTick!=tick||!progress||!reflection||
            !aiGameOrderActor(game,sim,b.actor,b.owner))continue;
        const auto revision=participant->revision;
        if(routeReflectionNeedsSummary(read,b.actor)){
            (void)evaluateAiCounterfactual(sim,b.actor,revision,routeAnalysisContext,routeAnalysisModel,
                aiReflectionCredits,[&](const World&,Entity actor,std::uint64_t context,std::uint64_t model){
                    return actor==b.actor&&context==routeAnalysisContext&&model==routeAnalysisModel;
                });
        }
        // Reacquire after a possible COW write to the reflection pool.
        reflection=read.tryGetConst<AiCounterfactualComponent>(b.actor);
        if(!reflection||progress->progress.visited>=2||reflection->state.pending||!aiGameOrderIdle(read,b.actor))continue;
        const auto action=desiredAction(progress->progress);
        const auto initial=facts(progress->progress);
        const bool member=grouped(route,b);
        const auto* lane=member?assignedLane(sim,route,b.actor):&b;
        if(!lane||(member&&action==2&&!firstArrivalsComplete(sim,route)))continue;
        if(member&&!evaluatedAiChannel(read,b.actor,tick,AiChannel::Motivation))continue;
        const auto* unit=read.tryGetConst<g::Unit>(b.actor);
        const auto* state=read.resourceConst<g::GameState>();
        if(!unit||!state||!state->grid.passableAt(lane->points[action-1],game.rules().types[unit->type].pathLayer))continue;
        const auto success=routeSuccessPermille(reflection->state,action);
        AiForecastCandidate candidate;
        // The modeled utility includes the action cost exactly once. No
        // simulated fact transition is treated as an actual physical arrival.
        candidate.action={action,1,{initial,0},0,0};candidate.eligible=true;
        candidate.scenarios={{1,success,{},routeSuccessReward+1},
            {2,1000-success,{},routeFailureReward+1}};
        const std::array candidates{candidate};
        const auto* personality=read.tryGetConst<AiPersonalityComponent>(b.actor);
        const auto risk=personality?personality->personality.traits[static_cast<std::size_t>(AiTrait::Caution)]:500;
        (void)evaluateAiPrediction(sim,b.actor,revision,initial,candidates,{},
            static_cast<std::uint16_t>(risk),0,routePredictionCredits,
            [&](const World& world,Entity actor,std::uint64_t observed,AiFacts snapshot,
                std::span<const AiForecastCandidate> options,std::span<const AiForecastUtility> utilities){
                const auto* p=world.tryGetConst<RouteProgress>(actor);
                return actor==b.actor&&observed==revision&&p&&p->progress.revision==observed&&
                    facts(p->progress)==snapshot&&options.size()==1&&options.front().action.id==desiredAction(p->progress)&&
                    utilities.empty()&&aiGameOrderIdle(world,actor)&&
                    aiGameOrderActor(game,sim,actor,b.owner);
            });
    }
}
inline void captureRouteReflection(Simulation& sim,const Binding& b,const AiGameOrderReceipt& receipt){
    const World& read=sim.world();
    const auto* c=read.tryGetConst<AiCounterfactualComponent>(b.actor);
    if(!c)return;
    (void)recordAiReflectionDecision(sim,b.actor,c->state.revision,receipt.revision,
        routeAnalysisContext,routeAnalysisModel,receipt.action,
        [&](const World& world,Entity actor,std::uint32_t tick,std::uint64_t accepted,
            std::uint64_t context,std::uint64_t model,std::uint32_t action,const AiPredictionComponent& forecast){
            const auto* route=world.tryGetConst<RouteProgress>(actor);
            return actor==b.actor&&accepted==receipt.revision&&action==receipt.action&&
                context==routeAnalysisContext&&model==routeAnalysisModel&&route&&
                action==desiredAction(route->progress)&&forecast.ranked.size()==1&&
                forecast.ranked.front().action==action&&verifyAiGameOrderReceipt(world,actor,tick,receipt);
        });
}
} // namespace ai_waypoint_demo
