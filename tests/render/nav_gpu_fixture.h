#pragma once
// NAV GPU twins: every fixture checks the GPU result against the CPU reference
// of engine/nav (grid fields and HPA*, graph search, Theta*, JPS,
// bidirectional A*, string pulling, LPA* / D* Lite, ORCA, navigation-mesh funnel,
// off-mesh links in every grid search, navigation-mesh generation, corridor raycasts, smoothing and steering, circles tangent graph, composite planner, flocking, formation slots, multi-agent conflicts, the path scheduler batch backend, volume A* and line tests).
#include "nav_gpu_grid_fixture.h"
#include "nav_gpu_graph_fixture.h"
#include "nav_gpu_paths_fixture.h"
#include "nav_gpu_orca_fixture.h"
#include "nav_gpu_funnel_fixture.h"
#include "nav_gpu_links_fixture.h"
#include "nav_gpu_generation_fixture.h"
#include "nav_gpu_corridor_fixture.h"
#include "nav_gpu_circles_fixture.h"
#include "nav_gpu_composite_fixture.h"
#include "nav_gpu_groups_fixture.h"
#include "nav_gpu_scheduler_fixture.h"
#include "nav_gpu_volume_fixture.h"
#include "nav_gpu_cells_fixture.h"
#include "nav_gpu_sparse_hierarchy_fixture.h"
#include "nav_gpu_sparse_flow_fixture.h"
#include "nav_gpu_sparse_anyangle_fixture.h"
#include "nav_gpu_sphere_fixture.h"
#include "nav_gpu_sphere_lod_fixture.h"
#include "nav_gpu_sphere_route_fixture.h"

namespace aiverse::nav::test {
inline int run(gfx::Device& d){
    try{
        runNavigation(d);
        runGraphSearch(d);
        runPathQueryTwins(d);
        runOrca(d);
        runFunnel(d);
        runLinks(d);
        runGeneration(d);
        runCorridor(d);
        runCircles(d);
        runComposite(d);
        runGroups(d);
        runScheduler(d);
        runVolume(d);
        runCells(d);
        runSparseHierarchy(d);
        runSparseFlow(d);
        runSparseAnyAngle(d);
        runSphere(d);
        runSphereLod(d);
        runSphereRoutes(d);
        return 0;
    }catch(const std::exception& e){
        std::cerr<<"NAV GPU FAIL: "<<e.what()<<'\n';
        return 1;
    }
}
} // namespace aiverse::nav::test
