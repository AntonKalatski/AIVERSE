#pragma once
#include <aiverselib/modeling/Modeling.h>

namespace aiverse::modeling {
// Read-only projection of one authoring pose. See docs/model-inspector.md for the wire format.
// Inspect the pose already published by the host animation owner.
Json inspectPose(const Model& model, const Json& settings, const Pose& pose, float time = 0);
Json inspectModel(const Model& model, const Json& settings, const Json& sample = Json{});
}
