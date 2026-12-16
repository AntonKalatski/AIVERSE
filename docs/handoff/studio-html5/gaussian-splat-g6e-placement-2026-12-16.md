# Scans · select a map object when baking a proxy

2026-12-16 · claude/project-thread-gn64qd
Implementation ff287eada3b1c40996c63e59bb775828419c5f1e.
Catalog registration and repeat verification f3d9b04ef030eb6d26216307b0d7369dfd965f8b.
See docs/agent-handoffs/gaussian-splat-scenes-g6e-placement.md and docs/evidence/gaussian-splat-scenes-g6e-placement-repeat.json.

Scans uses StudioSelect for local or placed coordinates. The existing
studio.op bridge sends the open project, document epoch and a token from
splat_info. A stale selection never silently switches to local coordinates.
A placed bake gets its own output name and existing files are preserved.

Native StudioSessionTests --splats rejected a stale document epoch before
writing and exported scan-0 in world coordinates with the valid selection.
TypeScript and Vite passed. Visual window inspection and an integrated
Mac run are pending. Next open the garden scene, refresh the list, inspect
the scan at (10, 7) and verify that the host loads the resulting asset once.

Studio paths
- apps/studio-native/tests/StudioSessionTests.cpp
- apps/studio-web/src/panels/SplatPanel.tsx
