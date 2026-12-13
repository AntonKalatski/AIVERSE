#pragma once
#include "Workspace.h"
namespace aiverse::editor {
// mocap_* operations (video mocap, MIMIC). Registered only when built with AIVERSE_VIDEO_MOCAP (4.2.0 preview).
void registerMocapOps(Workspace&);
}
