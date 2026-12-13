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
    // Every fixture runs even after one fails, so a report lists all differing twins.
    int failed=0;
    auto one=[&](const char* name,void(*f)(gfx::Device&)){
        try{f(d);}catch(const std::exception& e){std::cerr<<"NAV GPU FAIL ("<<name<<"): "<<e.what()<<'\n';++failed;}
    };
    one("runNavigation",runNavigation);
    one("runGraphSearch",runGraphSearch);
    one("runPathQueryTwins",runPathQueryTwins);
    one("runOrca",runOrca);
    one("runFunnel",runFunnel);
    one("runLinks",runLinks);
    one("runGeneration",runGeneration);
    one("runCorridor",runCorridor);
    one("runCircles",runCircles);
    one("runComposite",runComposite);
    one("runGroups",runGroups);
    one("runScheduler",runScheduler);
    one("runVolume",runVolume);
    one("runCells",runCells);
    one("runSparseHierarchy",runSparseHierarchy);
    one("runSparseFlow",runSparseFlow);
    one("runSparseAnyAngle",runSparseAnyAngle);
    one("runSphere",runSphere);
    one("runSphereLod",runSphereLod);
    one("runSphereRoutes",runSphereRoutes);
    return failed?1:0;
}
} // namespace aiverse::nav::test
