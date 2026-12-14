// Splat scan operations (SplatOps.cpp, docs/splats.md): splat_list, splat_info, splat_convert, splat_preview,
// splat_proxy, splat_light, splat_place. Shared logic: engine/render/splat.
#pragma once
#include "Workspace.h"

namespace aiverse::editor {
void registerSplatOps(Workspace& ws);
}
