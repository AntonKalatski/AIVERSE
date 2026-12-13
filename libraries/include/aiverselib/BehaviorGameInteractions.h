#pragma once
#include <aiverselib/BehaviorGameOrders.h>
#include <aiverselib/BehaviorInteractionEcs.h>
#include <aiverselib/BehaviorPerception.h>

namespace aiverse::lib {

// The owner supplies an explicit bounded set of authored slots and its
// canonical capacity book. No global entity scan or replacement pathfinder.
// Memory records the actual visible resource object, never the hidden world.
// The measurement callback must use the existing path/approach owner (resource
// centres may be blocked); it supplies a complete candidate or nullopt.
template<class Authorize,class Measure>
AiQueryResult observeAiGameGatherSlots(game::GameCore& owner,Simulation& sim,Entity actor,
    std::uint8_t player,std::uint32_t action,std::span<const Entity> slots,
    systems::PerceptionMemory& memory,systems::MemoryConfig memoryConfig,
    const systems::ReservationBook& book,const systems::Quantities& capacity,
    const AiQueryConfig& config,std::size_t budget,std::size_t top,std::size_t ticketBudget,
    Authorize authorize,Measure measure){
    if(!action||!aiGameOrderActor(owner,sim,actor,player)||!memoryConfig.capacity||
       memoryConfig.capacity>4096||!memoryConfig.lifetime||memory.known.size()>memoryConfig.capacity||
       !budget||budget>4096||!top||top>1024||!ticketBudget||ticketBudget>1048576||
       rankEnvironment({},config,budget,top).status!=AiQueryStatus::Complete)return {};
    if(slots.size()>budget||(!slots.empty()&&book.tickets.size()>ticketBudget/slots.size()))
        return {AiQueryStatus::BudgetExceeded,{}};
    const auto tick=sim.tick();const World& w=sim.world();
    auto next=memory;
    for(const auto& [id,o]:next.known)
        if(id<=0||id!=o.entity||o.threat<0||o.seenAt>tick)return {};
    if(!systems::expire(next,memoryConfig,tick))return {};
    std::vector<Entity> ordered(slots.begin(),slots.end());
    std::sort(ordered.begin(),ordered.end(),[](auto a,auto b){return a.packed()<b.packed();});
    if(std::adjacent_find(ordered.begin(),ordered.end())!=ordered.end())return {};
    std::set<std::int64_t> keys;
    std::vector<Entity> admitted;
    for(auto slot:ordered){
        const auto* s=w.tryGetConst<AiSmartSlotComponent>(slot);
        if(!s||!w.alive(s->object)||s->action!=action)continue;
        if(!aiGameGatherTarget(owner,sim,actor,player,s->object)||
           !authorize(w,actor,slot,s->object,action))continue;
        if(s->capacityKey<=0||!keys.insert(s->capacityKey).second)return {};
        const auto objectId=aiInteractionOwnerId(s->object);
        const auto* tr=w.tryGetConst<Transform>(s->object);
        if(!objectId||!tr)return {};
        if(systems::observe(next,memoryConfig,{*objectId,q16(tr->pos.x),q16(tr->pos.y),q16(tr->pos.z),0,tick}))
            admitted.push_back(slot);
    }
    const auto ranked=queryEcsSmartSlots(w,actor,admitted,book,capacity,config,budget,top,ticketBudget,
        [&](Entity a,Entity slot,Entity object,std::uint64_t requested){
            const auto id=aiInteractionOwnerId(object);
            const auto it=id?next.known.find(*id):next.known.end();
            return requested==action&&it!=next.known.end()&&it->second.seenAt==tick&&
                aiGameGatherTarget(owner,sim,a,player,object)&&authorize(w,a,slot,object,action);
        },[&](Entity a,Entity slot,Entity object){return measure(w,a,slot,object);});
    if(ranked.status==AiQueryStatus::Complete)memory=std::move(next);
    return ranked;
}

// Claim and normal GameCore command delivery use the existing planning gate.
// The owner passes its book/scope for the duration of this synchronous call;
// callbacks must not mutate or replace those objects or reenter the owner.
// On refused/rewritten delivery the provisional lease is released. An exact
// receipt means the Gather order was queued, never that resources were gained.
template<class Authorize>
AiGameOrderDelivery dispatchAiGameGatherSlot(game::GameCore& owner,Simulation& sim,
    Entity actor,std::uint8_t player,Entity slot,std::int64_t expectedKey,Entity expectedObject,
    std::uint32_t expectedAction,std::int64_t ticket,std::uint32_t leaseTicks,
    const systems::PerceptionMemory& memory,systems::ReservationBook& book,
    const systems::Quantities& capacity,AiInteractionLeaseScope& scope,Authorize authorize,
    std::uint32_t plannerAction=0){
    // Optional explicit owner mapping: a logical planner action can select a
    // particular slot while its physical interaction action remains canonical.
    if(!plannerAction)plannerAction=expectedAction;
    if(!leaseTicks||leaseTicks>36000||leaseTicks>UINT32_MAX-sim.tick()||
       !expectedAction||expectedKey<=0||memory.known.size()>4096)return {};
    const World& w=sim.world();
    const auto* input=w.tryGetConst<AiPlanningInputComponent>(actor);
    if(!input)return {};
    const auto revision=input->revision,tick=std::uint64_t(sim.tick());
    bool claimed=false;
    const auto delivery=dispatchAiGameOrder(owner,sim,actor,player,
        [&](const World& read,Entity e,std::uint32_t action)->std::optional<AiGameOrder>{
            const auto* s=read.tryGetConst<AiSmartSlotComponent>(slot);
            if(e!=actor||action!=plannerAction||!s||s->capacityKey!=expectedKey||
               s->object!=expectedObject||s->action!=expectedAction)return {};
            return AiGameOrder{AiGameOrderKind::Gather,{},expectedObject};
        },
        [&](const World& read,Entity e,std::uint32_t action,const AiGameOrder& command){
            const auto id=aiInteractionOwnerId(expectedObject);
            const auto observation=id?memory.known.find(*id):memory.known.end();
            const auto* tr=read.tryGetConst<Transform>(expectedObject);
            if(command.target!=expectedObject||observation==memory.known.end()||
               observation->second.entity!=*id||observation->second.seenAt!=tick||!tr||
               observation->second.x!=q16(tr->pos.x)||observation->second.y!=q16(tr->pos.y)||
               observation->second.z!=q16(tr->pos.z)||
               !aiGameGatherTarget(owner,sim,e,player,expectedObject)||
               action!=plannerAction||!authorize(read,e,slot,expectedObject,expectedAction))return false;
            const auto result=acquireAiInteractionLease(read,book,capacity,scope,e,slot,expectedObject,
                expectedAction,ticket,revision,sim.tick(),sim.tick()+leaseTicks,
                [&](Entity a,Entity s,Entity object,std::int64_t,std::uint64_t requested){
                    return a==e&&s==slot&&object==expectedObject&&requested==expectedAction;
                });
            claimed=result==systems::ReserveResult::Ok;
            return claimed;
        });
    if(claimed&&!delivery.receipt){
        if(!releaseAiInteractionLease(book,scope,actor,ticket))
            throw std::logic_error("AI provisional lease owner changed during command delivery");
    }
    return delivery;
}

// Conservative owner lifecycle: a slot is held while its exact Gather order
// is active and the owner still authorizes the target. A Return order or a
// changed target releases the slot; it does not certify a completed harvest.
// Expiry frees the admission slot, not the underlying GameCore order. The
// project may cancel its own action through the normal command owner.
template<class Authorize>
AiSmartCleanupResult reconcileAiGameGatherSlots(game::GameCore& owner,Simulation& sim,
    systems::ReservationBook& book,AiInteractionLeaseScope& scope,std::size_t budget,Authorize authorize){
    return reconcileAiInteractionLeases(sim.world(),book,scope,sim.tick(),budget,
        [&](const AiInteractionLease& l){
            const World& w=sim.world();
            const auto* o=w.tryGetConst<Owner>(l.ref.actor);
            const auto* orders=w.tryGetConst<game::Orders>(l.ref.actor);
            return o&&orders&&!orders->queue.empty()&&orders->queue.front().type==game::OrderType::Gather&&
                orders->queue.front().target==l.object&&orders->queue.front().param==game::kGatherOnceParam&&
                aiGameGatherTarget(owner,sim,l.ref.actor,o->player,l.object)&&
                authorize(w,l.ref.actor,l.ref.slot,l.object,l.action);
        });
}
} // namespace aiverse::lib
