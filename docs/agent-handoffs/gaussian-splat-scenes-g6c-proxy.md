# Scans · G6c collision and navigation

Implementation 1a707acb9315e3b4178e679bc02baca16e2af84e on claude/project-thread-gn64qd.
Commands, SHA, log and digest recorded in docs/evidence/gaussian-splat-scenes-g6c-proxy.json.

Mac native debug, AIVERSE_ENABLE_PHYSICS=ON. Four splat CTests passed.
The new splat_proxy_scene test checked both navigable shelves, a gap,
malformed data refusal, Box3D rays, contact and final resting height.
The focused relink of aiversemcp passed registry audit and splat_ops.py,
including matching OBJ and JSON outputs and duplicate file refusal.
Layer, twin, skills and site checks passed. No runtime authority or
save changes. The host chooses how to load and place this object-space
asset. The format is restricted to one untransformed static mesh.
Client physics, GUI, CI, full Mac gate and devices remain unverified.
Next tackle streaming of .aspl chunks and automatic alignment.

Changed paths
- CMakeLists.txt
- apps/editor/core/SplatOps.cpp
- apps/studio-web/src/panels/SplatPanel.tsx
- docs/devlog/live/site.json
- docs/devlog/systems.json
- docs/features/gaussian-splat-scenes.json
- docs/splats.md
- engine/compute/ComputeTwinCatalog.h
- engine/nav/StaticMeshScene.h
- engine/render/splat/SplatProxyScene.h
- skills/visuals/aiverse-splats/SKILL.md
- tests/render/splat_ops.py
- tests/render/splat_proxy_scene.cpp
