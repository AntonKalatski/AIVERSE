// Player mods in the game client (docs/mods.md, engine/mods/Mods.h).
#pragma once
struct lua_State;

namespace aiverse::client {
// Reads game.json "mods", resolves the mods in <userDataDir>/mods (and $AIVERSE_MODS_DIR on desktop) and installs the
// content overlay before the game loads content. Does nothing when the game does not accept mods. Call once at start.
void activatePlayerMods();
// UI Lua table `mods`: mods.list() -> JSON report text (decode with game.decode), mods.setOrder(json) saves the
// player's order and disabled list (applies at the next start), mods.folder() -> the folder players put mods in.
void openPlayerModsLua(lua_State* L);
}
