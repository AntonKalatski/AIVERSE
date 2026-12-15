#pragma once
#include <aiverselib/BehaviorDecisionEcs.h>
#include "engine/game/Encounters.h"
#include "engine/game/Components.h"

namespace aiverse::lib {

// The encounters rules (EncounterConfig resource, Encounters.h) grant rest or admits a challenge request.
// No spawn, damage or economy mutation from the AI policy. The project
// content owner must consume the request and revalidate the gate.
template<class Authorize>
AiDispatchStatus dispatchAiDirectorEncounter(Simulation& sim,Entity director,
    std::uint8_t participant,std::uint32_t restTicks,
    std::int64_t restEvent,std::int64_t challengeEvent,Authorize authorize){
    return dispatchAiDecision(sim,director,AiChannel::Director,[&](Entity actor,AiChannel channel,std::uint64_t id){
        if(actor!=director||channel!=AiChannel::Director||restEvent<=0||
           challengeEvent<=0||restEvent==challengeEvent||
           !authorize(static_cast<const World&>(sim.world()),actor,participant,id))return false;
        if(id==static_cast<std::uint8_t>(AiDirectorCue::Rest)){
            if(!game::encRequestWaveRest(sim,participant,restTicks))return false;
            sim.emit({game::kEvNative,participant,actor,kNullEntity,restEvent,{}});
            return true;
        }
        if(id==static_cast<std::uint8_t>(AiDirectorCue::Challenge)){
            if(!game::encWaveChallengeAllowed(sim,participant))return false;
            sim.emit({game::kEvNative,participant,actor,kNullEntity,challengeEvent,{}});
            return true;
        }
        return false;
    });
}
} // namespace aiverse::lib
