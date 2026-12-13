#include <aiverselib/bots/Commander.h>
#include "engine/bots/Persistence.h"
#include <aiverselib/bots/Waypoints.h>
#include "engine/game/Native.h"
// Engine-specific bot hosts call the adapters before stepping; this TU verifies project-native access.
bool libraryBotConsumerExample(aiverse::game::NativeState& state) {
    using namespace aiverse::lib::bots;
    auto rts=commanderConfig(aiverse::Json::parse(R"({"preset":"rush"})"));
    auto fps=combatantConfig(aiverse::Json::parse(R"({"preset":"survivor"})"));
    auto route=readWaypoints(aiverse::Json::parse("[]"));
    return rts.firstAttackArmy==4&&fps.retreatHealth==60&&route.empty()&&storeBytes(state,"bots.fps",saveFps({}));
}
