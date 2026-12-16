# Scans · G6d map ambient export

Implementation 9d09ee10afbbe0b5a7f7204260ebfb092aa4d0a4 on claude/project-thread-gn64qd.
Commands, SHA, log and digest recorded in docs/evidence/gaussian-splat-scenes-g6d-light.json.

Mac native debug. The native StudioSessionTests --splats scenario created a
garden lighting bake through studio.op, loaded it with bake::loadLightmapData
and checked irradiance after the half precision round trip. MCP tests compared
all twelve stored coefficients with the existing estimator and refused a wrong
map, an invalid probe point and replacing a bake. All four splat CTests, the
Metal fixture, focused Studio and MCP harnesses, CLI, Vite, TypeScript, layer,
twin, skills and site checks passed. Vite warned about large chunks.

This is a map-wide probe assuming world-aligned scan axes. Maps with baked-only
lights require a full scene bake. No ECS or save changes, or changes to the
renderer or lighting transport. In-game visual acceptance of the probe, Studio
window capture, full Mac gate, CI, web and Android runtime remain open.
Next exercise the G8 example scan through the actual Metal draw path.

Changed paths
- apps/editor/core/SplatOps.cpp
- apps/studio-native/StudioTools.h
- apps/studio-native/tests/StudioSessionTests.cpp
- apps/studio-web/src/panels/SplatPanel.tsx
- apps/studio-web/src/panels/StudioPanelRenderer.tsx
- docs/devlog/live/site.json
- docs/devlog/systems.json
- docs/features/gaussian-splat-scenes.json
- docs/splats.md
- engine/compute/ComputeTwinCatalog.h
- engine/render/splat/SplatLightBake.h
- skills/visuals/aiverse-splats/SKILL.md
- tests/render/splat_ops.py
