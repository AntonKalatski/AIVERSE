// Project JSON compatibility at the read boundary. Studio opens 4.x data before
// review. Authoring and migration always produce the current names.
#pragma once
#include "Json.h"

namespace aiverse::project_keys {

inline constexpr char directControl[] = "directControl";
inline constexpr char oldControl[] = "topDown";
inline constexpr char lastStanding[] = "lastStanding";
inline constexpr char oldStanding[] = "royale";
inline constexpr char oldMode[] = "battleRoyale";

inline const char* readKey(const Json& data, const char* current, const char* previous) {
    if (!data.has(previous)) return current;
    if (data.has(current))
        throw JsonError(std::string(previous) + " and " + current + ": keep one of them");
    return previous;
}
inline const Json& control(const Json& data) {
    return data[readKey(data, directControl, oldControl)];
}
inline void upgradeKey(Json& data, const char* current, const char* previous) {
    if (readKey(data, current, previous) == current) return;
    data.set(current, data[previous]);
    data.erase(previous);
}
inline void upgradeControl(Json& data) {
    upgradeKey(data, directControl, oldControl);
}
inline void upgradeStanding(Json& data) {
    upgradeKey(data, lastStanding, oldStanding);
}
inline std::string actorMode(const Json& actor) {
    auto mode = actor.getStr("mode", "deathmatch");
    return mode == oldMode ? lastStanding : mode;
}
} // namespace aiverse::project_keys
