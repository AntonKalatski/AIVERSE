# Planet navigation polish (4.1.0) — integration handoff

Branch: claude/project-thread-c2bfou. Stage handoffs: nav-planet-lod.md (levels of detail, incremental HPA*,
corridor flow fields), nav-planet-route.md (smooth routes, following).

## What landed
- engine/nav/SphereNavigationLod.h + GpuSphereNavigationLod.h; engine/nav/SphereRoute.h + GpuSphereRoute.h.
- SphereNavigation.h: incremental HPA* refresh (dirty clusters from cost / link edits), public surfaceStep (lineWalk
  uses it, results unchanged).
- Tests tests/libraries/nav_sphere_lod.cpp, nav_sphere_route.cpp; GPU fixtures nav_gpu_sphere_lod_fixture.h,
  nav_gpu_sphere_route_fixture.h. docs/nav.md "Planets", skill aiverse-nav, roadmap nav-planet-polish done.
- GPU-TWIN exemption: followSphereRoute (per-agent control logic), recorded in docs/nav.md.

## Evidence (merged tree, includes origin/main; Linux x64 GCC Release, cloud container)
- ctest -L NAV -j4: 100% passed, 18 of 18 (incl. nav_sphere, nav_sphere_lod, nav_sphere_route, nav_gpu_vulkan on
  lavapipe, nav_gpu_gles on llvmpipe). ctest numeric_mode_debt passed. Genre check exit 0.
- GPU lines: sphere LOD PASS (parent maps 5768 cells, corridor A* 32, corridor flow fields 8, refreshed HPA* rows
  323 identical); sphere routes PASS (48 smooth routes, 955 clearance walks, 7692 pose samples identical).

## Not run / limits
- Metal, Mac quick gate, Android: pending (coordinator / Mac thread).
- LOD jumps from one coarse level straight to the fine one; prepare() still rebuilds fine step tables fully (25-50 ms).
- Route clearance is sampled at lineWalk density (same 28 corner clips per 131k dense samples as sharp routes).
- Follower has no acceleration limit or avoidance on the sphere. No MCP / Studio surface.
