#pragma once
// SPATIUM stage 45 GPU twins: every fixture checks the GPU result against the
// CPU reference named in its header.
#include "spatium_gpu_knn45_fixture.h"
#include "spatium_gpu_shape45_fixture.h"
#include "spatium_gpu_convex45_fixture.h"
#include "spatium_gpu_vis45_fixture.h"
#include "spatium_gpu_nav45_fixture.h"
#include "spatium_gpu_fields45_fixture.h"
#include "spatium_gpu_dyn45_fixture.h"
#include "spatium_gpu_geom45_fixture.h"
#include "spatium_gpu_graph45_fixture.h"

namespace aiverse::spatial::test45 {
inline void runStage45(gfx::Device& d){
    runKnn(d);
    runShapeCast(d);
    runConvex(d);
    runOcclusionRaster(d);
    runPortals(d);
    runCascades(d);
    runNavigation(d);
    runMeshSdf(d);
    runSvo(d);
    runSdfBvh(d);
    runLooseOctree(d);
    runBvhRotations(d);
    runConvexHull(d);
    runVoxelizer(d);
    runDelaunay(d);
    runGraphSearch(d);
}
} // namespace aiverse::spatial::test45
