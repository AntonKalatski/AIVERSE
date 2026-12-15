// Lua `sound` table for presentation scripts (view scripts and the client's UI Lua): voice handles with
// gain / pan / pitch every frame, pause, seek and state, named music with crossfades and a script music
// level, the player's sound settings. Presentation only: nothing here reaches the simulation.
// The host implements ScriptSound over its audio engine (engine/audio/AudioScriptSound.h); without
// one (headless, tests) the table exists and every call is a harmless no-op. docs/scripting.md § Sound.
#pragma once
#include "engine/audio/ScriptSound.h"

struct lua_State;

namespace aiverse::game {

// Registers the global `sound` table. *host may change or be null later (read on every call).
void openScriptSound(lua_State* L, ScriptSound* const* host);

} // namespace aiverse::game
