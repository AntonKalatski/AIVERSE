#pragma once
#include "Workspace.h"
namespace aiverse::editor {
// motion_* operations (Motion Director guided animation). Registered only when built with AIVERSE_MOTION_DIRECTOR.
void registerMotionDirectorOps(Workspace&);
}
