// Fog of war in the editor (docs/fog-of-war.md): MCP operations fog_presets, fog_preset, fog_memory over rules
// "fogOfWar". The Studio fog panels (ImGui FogWindow, web FogPanel) write the same keys.
#pragma once
#include "Workspace.h"

namespace aiverse::editor {
void registerFogOps(Workspace& ws);
}
