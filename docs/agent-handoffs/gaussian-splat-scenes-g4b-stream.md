# Scans · G4b progressive scan loading

Implementation 16a88e70fb81e1a8edf2912cf507fc90deca45b2 on claude/project-thread-gn64qd.
Commands, SHA, log and digest recorded in docs/evidence/gaussian-splat-scenes-g4b-stream.json.

Mac native debug. The stored .aspl reader supplies an early page and reads
each byte once. Tests compared attributes, SH reduction and chunk ranges
with ordinary import. Full scans still have to fit in memory. Protected,
packed, overlay, Android, web and zstd loads retain ordinary import.
Compiled PlatformCommon and ClientSplats with warnings as errors.
Four focused splat CTests, the Metal GPU fixture, StudioSessionTests
--splats, Studio TypeScript and Vite, MCP audit, splat_ops, layer, twin,
skills and site checks passed. Metal reported 50.47 dB for the .aspl
render and no proxy differences at 200,000 splats. No tolerance changes.

The first isolated Studio web copy lacked jsonc-parser, the editor type
table and the brand image. Restored all inputs from the checkout and
matching installed dependencies, then repeated successfully. Vite warned
about large chunks. The C++ Studio harness relinked StudioSession, its
tests, StudioHumanCreator, ModelGltf and SplatOps against the available
unchanged MCP dependencies. No changes to saves. No visual client or
window capture, Android/web runtime, CI or complete Mac gate.
Next add offline scan cropping, cleanup and alignment.

Changed paths
- apps/client/ClientSplats.cpp
- apps/client/ClientSplats.h
- apps/studio-native/CMakeLists.txt
- apps/studio-native/StudioSession.cpp
- apps/studio-native/StudioTools.h
- apps/studio-native/tests/StudioSessionTests.cpp
- apps/studio-web/src/panels/SplatPanel.tsx
- docs/devlog/live/site.json
- docs/devlog/systems.json
- docs/features/gaussian-splat-scenes.json
- docs/splats.md
- engine/platform/ContentStream.h
- engine/platform/PlatformCommon.cpp
- engine/render/splat/SplatAspl.cpp
- engine/render/splat/SplatAspl.h
- skills/visuals/aiverse-splats/SKILL.md
- tests/render/splat_import.cpp
