# VSM stage 20 — finite streamed terrain manifest adapter

Date: 2026-12-06. Branch: feature/virtual-sun-shadow-maps. Source: 1ac3488d; fixture: 9d8a42c2.

TerrainMutationCoordinator accepts an explicit sorted complete finite authored cell manifest with conservative presentation-space bounds at the current soil revision. The host must establish authoritative bounds even for unloaded cells; residency cannot establish completeness. Preflight checks current committed visual bounds, unknown resident cells, pending/deferred edits, unsupported surface/grass ownership and a 256 missing-cell cap. At the same owner barrier, drawSunVsmStreamed repeats preflight and publication checks, excludes missing source bounds through stage 19, then submits ordinary terrain once. No new GPU allocations. Stable host envelope and unchanged source epochs remain required. Generic draw remains fail-closed.

Changed: engine/world/TerraWeaveTerrainRuntime.h; tests/render/sun_vsm_renderer_casters_gpu.cpp. Added fixture assertions for complete manifest, missing manifest member with resident geometry, and too-small resident bounds.

NOT RUN: compile, CTest, Metal/Vulkan, catalog audit. No local checkout in this session. API adapter only; no production host generates authoritative missing-cell bounds yet. Unload/reload native page table and split tests remain pending. Next: derive authoritative manifest from terrain authoring, prove conservative unloaded edit heights, wire host, add native unload/reload and stale-coverage checks. Main unchanged.
