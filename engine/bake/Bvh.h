// Triangle BVH for the light baker (agent-lightbake). Adapter: the implementation is SPATIUM's
// spatial::TriangleBvh (engine/spatial/TriangleBvh.h); names kept for the baker.
#pragma once
#include "engine/spatial/TriangleBvh.h"

namespace aiverse::bake {

using render::float3;
using BvhTri = spatial::TriangleBvhTri;
using BvhHit = spatial::TriangleBvhHit;
using Bvh = spatial::TriangleBvh;

} // namespace aiverse::bake
