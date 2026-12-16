# Scans · G6e world-space proxy export

2026-12-16 · claude/project-thread-gn64qd
Implementation ff287eada3b1c40996c63e59bb775828419c5f1e.
Catalog registration and repeat verification f3d9b04ef030eb6d26216307b0d7369dfd965f8b.
Before the stage, merged origin/main 5e16bb0805 in 7c1e68628c and regenerated
the conflicting derived feed from the combined source records.
The first check reported a missing placement matrix entry in the compute
catalog. See docs/agent-handoffs/gaussian-splat-scenes-g6e-placement-first-run.md.
Registered render.splat_placement as per-object control and reran the suite.
Test command, SHA, log and digest recorded in docs/evidence/gaussian-splat-scenes-g6e-placement-repeat.json.

splat_info reports visible stationary scan placements on non-planet maps.
Pass placements[].token as placement to splat_proxy for a new .proxy.json.
The exporter rechecks the current selection, initializes an isolated map
without advancing simulation and reads the initial transform and facing.
The client and exporter share splatSceneWorld. The same saved coordinates
go to Box3D and NAV. No new dependency or ECS schema, no runtime collision
derived from presentation or GPU state. Existing scan-space exports work
without a token. The host still loads and owns its collision data. Rebake
when objects, placement rules or terrain move. No moving-body support.

Mac debug x86_64. Recompiled SplatOps and ClientSplats against the cached
Mac configuration. Linked dedicated MCP and Studio executables against
compatible local objects. Rebuilt aiverse_splat_proxy_scene_tests and
aiverse_splat_scene_tests. All four splat CTests passed. The placed shelf
fixture verified translated, scaled and rotated geometry, a transformed
height ray, two disconnected islands, valid routes and an open gap. The
original sphere contact test passed. The first MCP fixture wrongly assumed
the sample soldier was mobile because it had a top-level speed field.
GameCore reads move.speed. Set that property on the temporary test copy
only and reran successfully. MCP verified every transformed garden vertex
including 1x1 footprint snapping, filtered the mobile object, preserved
topology and refused wrong, missing and stale placement tokens and OBJ.

Seven MCP tools registered, end-to-end operations and CLI passed. Native
StudioSessionTests --splats, TypeScript and Vite passed with the existing
large-chunk warning. Layers, skills, compute catalog and site check passed.
Metal projection, sort, rendering, lights and proxy parity passed.
splat garden GPU 40000 at 960x540, covered=154075 warmup=10 samples=60 submit+wait median_ms=8.97073 p95_ms=16.486
This is an isolated scan draw under concurrent builds, not a game benchmark.
Prior stage records remain historical in checks.tests.evidence.

Next inspect map placement and ambient contribution in a game window.
Mesh shadows on scans, view-driven page eviction, native UI visuals,
Android and browser acceptance, full integrated Mac gate and publishing
are open. No remote branch or main write.

Changed implementation paths
- apps/client/ClientSplats.cpp
- apps/editor/core/SplatOps.cpp
- apps/studio-native/tests/StudioSessionTests.cpp
- apps/studio-web/src/panels/SplatPanel.tsx
- demos/splat-scene/README.md
- docs/devlog/live/site.json
- docs/devlog/systems.json
- docs/features/gaussian-splat-scenes.json
- docs/splats.md
- engine/compute/ComputeTwinCatalog.h
- engine/render/splat/SplatComponents.h
- engine/render/splat/SplatProxyScene.h
- skills/visuals/aiverse-splats/SKILL.md
- tests/render/splat_ops.py
- tests/render/splat_proxy_scene.cpp
