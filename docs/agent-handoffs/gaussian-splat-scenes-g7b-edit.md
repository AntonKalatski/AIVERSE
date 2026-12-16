# Scans · G7b crop and alignment

Implementation 88930dd1180a00d73cdf4cf1df0f52da7e4dd03f on claude/project-thread-gn64qd.
Commands, SHA, log and digest recorded in docs/evidence/gaussian-splat-scenes-g7b-edit.json.

Mac native debug. The garden conversion retained 11,556 splats and
filtered 28,444. CLI and MCP checked refusal of empty crops and duplicate
output paths. The C++ tests cover inclusive boundaries, invalid settings,
stable attributes, centred base and uniform radii. All four splat CTests
passed, along with Metal parity, focused CLI, MCP audit, splat_ops,
StudioSessionTests --splats, TypeScript, Vite, layers, twin, skills and site.
The focused Studio and MCP binaries reused unchanged dependencies as described
in the G4b handoff. No tolerance changes. No gameplay or save changes.

Review the output before use. Ground alignment uses the retained centres,
not a fitted plane. Studio window capture, Android, web runtime, merged
Mac gate and CI are outstanding. Next investigate exporting L1 probes to
the existing baked lighting pipeline.

Changed paths
- apps/editor/core/SplatOps.cpp
- apps/studio-web/src/panels/SplatPanel.tsx
- docs/devlog/live/site.json
- docs/devlog/systems.json
- docs/features/gaussian-splat-scenes.json
- docs/splats.md
- engine/compute/ComputeTwinCatalog.h
- engine/render/splat/SplatConvert.h
- skills/visuals/aiverse-splats/SKILL.md
- tests/render/splat_import.cpp
- tests/render/splat_ops.py
- tools/splat/splatconv.cpp
