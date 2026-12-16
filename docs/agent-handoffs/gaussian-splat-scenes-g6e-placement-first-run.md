# Scans · G6e first file and map verification

2026-12-16 · implementation ff287eada3b1c40996c63e59bb775828419c5f1e on claude/project-thread-gn64qd after
merge 7c1e68628c. Failed combined run recorded in docs/evidence/gaussian-splat-scenes-g6e-placement.json and docs/evidence/gaussian-splat-scenes-g6e-placement.log.txt.

The native and Studio paths for exporting a placed static mesh share a
client transform. The Mac run passed four CTests, the Metal fixture and
garden workload, StudioSessionTests --splats, TypeScript, Vite, CLI, MCP
registration and placement checks, and layer verification. Vite warned
about large chunks. The first development fixture used the wrong field
for mobile entities. Switching to move.speed in its temporary demo copy
verified that those entities are excluded.

The combined run then failed compute_twin_catalog. SplatComponents.h
declares one control transform per placement but its new exemption was
missing from the catalog. Skills and site checks did not run in that
command. Next register the exemption with its existing rationale, then
repeat all checks against a clean SHA. Visual acceptance, Android, web,
full Mac, CI and publication are pending.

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
- engine/render/splat/SplatComponents.h
- engine/render/splat/SplatProxyScene.h
- skills/visuals/aiverse-splats/SKILL.md
- tests/render/splat_ops.py
- tests/render/splat_proxy_scene.cpp
