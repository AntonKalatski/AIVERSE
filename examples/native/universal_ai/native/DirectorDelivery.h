#pragma once
#include <aiverselib/BehaviorGameDirector.h>

// Compatibility for the existing native regression and example API.
namespace ai_waypoint_demo {
template<class Authorize>
aiverse::lib::AiDispatchStatus dispatchDirectorToEncounter(
    aiverse::Simulation& sim,aiverse::Entity director,
    std::uint8_t participant,std::uint32_t restTicks,std::int64_t restEvent,
    std::int64_t challengeEvent,Authorize authorize){
    return aiverse::lib::dispatchAiDirectorEncounter(sim,director,participant,
        restTicks,restEvent,challengeEvent,std::move(authorize));
}
}
