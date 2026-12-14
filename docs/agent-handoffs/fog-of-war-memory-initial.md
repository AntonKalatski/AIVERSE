# fog-of-war-memory — handoff

Owner: gameplay (sim memory, orders) + view (fog looks). Target 4.2.0, roadmap item `fog-of-war-memory`.
Branch: `claude/project-thread-6nzpeh`. Stage commits: 63221058 (feature), 5bab27f4 (frames + focused evidence),
26d6ad17 (smooth edge: cubic field lookup, low tier keeps smooth fog). Not in main yet (main frozen until v4.1.0 tag).

Architecture/API:
- Optional memory, rules `fogOfWar.memory` = none (default) | structures | all | units. Per-player last-seen
  records `GameState::fogMemory` (sorted by entity), refreshed after vision (`updateFogMemory`, engine/game/FogMemory.cpp);
  saved only when on (save v16, `minimumSaveVersion`), hashed only when on. GPU-TWIN exempt (bookkeeping).
- Orders: Attack/Smart on a remembered object set `Order::remembered`: walk to the record, real attack once the
  target is in sight, order ends when the spot is seen empty.
- View: `SceneObject::remembered` ghosts (tint/desaturate/opacity), `targetable()`, `GameClient::pick(.., targets)`.
- Looks: six presets (`applyFogPreset`), shared shader functions in engine/view/FogStyle.h (GLSL + MSL):
  `aiverseFogSample` (cubic), `aiverseFogGrade`, `aiverseFogCover`; used by the sheet, heightfield terrain, planets.
- MCP: fog_presets, fog_preset, fog_memory (apps/editor/core/FogOps.cpp); Studio ImGui Fog window + web panel.
- Skill skills/gameplay/aiverse-fog-of-war; docs/fog-of-war.md; demo demos/fog-memory (native tour `fogtour`).

Tests (Linux, real runs):
- docs/evidence/fog-of-war-memory-full-5bab27f4.json: full aiverse_tests 279884 checks, 0 failed.
- docs/evidence/fog-of-war-memory-linux-26d6ad17.json: fog_memory, vision, visib, save, numeric mode debt: ok.
- Sheet GLSL ES fragment validated with glslangValidator. Real Vulkan (lavapipe) and GL frames of all presets:
  docs/devlog/media/2026-12-14-fog-of-war-memory/.

3D fog (12a0535b): optional fogOfWar.volume -> engine/view/VisibilityVolume.h -> PRISMA LocalFog with FogVolume::fieldMask; evidence docs/evidence/fog-of-war-3d-linux-12a0535b.json; frames docs/devlog/media/2026-12-14-fog-of-war-memory/fog-3d.png. Full aiverse_tests not re-run after it.

3D bank (9a3990e5): field sets the local top of the layer (FogFieldMask height/billow), height shading; evidence docs/evidence/fog-of-war-3d-bank-linux-9a3990e5.json.

Shroud style (5bfd57da): volume.style shroud, FogFieldMask shroud/edge; evidence docs/evidence/fog-of-war-3d-shroud-linux-5bfd57da.json. Shroud layer uses one floor height (not relief).

Risks / not run: MSL not compiled (no Mac here) — Mac/Metal quick gate pending; phones and web not run; planets
keep one bilinear tap (cube-face atlas seams) — no stairs check on planets yet.

Next: Mac gate via coordinator; after the v4.1.0 freeze lifts: squash into main, devlog entry with the frames,
roadmap `fog-of-war-memory` -> done, `python3 tools/site/build.py feed`, check Site publish.

## Endless fog (2026-12-14, after main b2ce41cd5)

User: fog must not stop at the map edge. Sheet mesh gets one outer vertex ring `kFogOfWarMargin` (4096) past every
edge (VisibilityField.cpp `sheetMesh`, shared by build/prepareSheet); sheet, terrain fog (GameTerrainShaders.h) and
LocalFog field mask (`fogFieldOut`) fade the field to 0 over 1.5 cells past the edge; heightfield maps draw the sheet
outside only (`draw(..., outsideOnly)`, uniform p2). 3D box halfExtents grow by the margin.
Evidence (Linux, lavapipe): aiverse_tests fog 144/0, visib 429/0, save 597/0, terrain 738/0, view 648/0,
aiverse_local_fog_tests pass; sheet GLSL glslangValidator ok; frames docs/devlog/media/2026-12-14-fog-of-war-endless.
MSL not compiled. Next: Mac gate.
