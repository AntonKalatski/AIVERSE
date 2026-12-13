# vivid-layers-facade — V0: VIVID layers and the Human Creator facade

Owner: vivid. Branch: `claude/project-thread-10f1ke` (from main `78910d7b`).
Goal (user, 2026-12-12): keep VIVID in the engine, give it explicit layers, put Studio's Human Creator behind one
facade so a catalog plugin (`chromealex/AIVERSE-SDK-HumanCreator`) can take the authoring UI over later.

## What V0 does
- Layers core < asset < runtime < authoring for every file of `engine/character/vivid`
  (`tools/layers/subsystems.json`); CMake entry points `AIVERSE::vivid_core`, `vivid_asset`, `vivid_runtime`,
  `vivid_authoring`. The data contract (DNA, rig, materials, groom, face shape) left `aiverse_vivid_human` for the new
  `aiverse_vivid_asset`; `aiverse_vivid_human` keeps the authoring sources and its name (no consumer link changes).
  `HumanRetirementQueue.h` is authoring (it includes the preview figure).
- `tools/layers/check_layers.py` checks subsystem layers and facades without an allowlist; unit test
  `tests/layers_subsystems_test.py` (also in CI next to the layer check).
- Native facade: the `studio.human*` branches moved unchanged from `StudioSession::dispatchImplCore` to
  `StudioSession::dispatchHuman` (`apps/studio-native/StudioHumanCreator.cpp`); the only edits are the first `if`, the
  one early `return reply;` → `return;`, and local references named like the former members. Creator state moved to
  `StudioHumanCreatorState` (created on first use, owned through a unique_ptr with an out-of-line deleter).
  `StudioSession.h/.cpp` no longer include VIVID headers; StudioSession.cpp shrinks by ~350 lines.
- Web facade: `apps/studio-web/src/humanCreatorApi.ts` (`invokeHuman`, `HUMAN_CREATOR_API_VERSION = 1`); 17 panels
  moved from `invoke('studio.human…')` to it; `tests/humanCreatorFacade.test.mjs` in `npm run test:human`.
- Four layers instead of the three first proposed (core/runtime/authoring): runtime presentation (actor hair, mouth,
  shaders) reads the DNA/groom/material contract, which is not authoring. Without the asset layer runtime would
  include authoring.

## Not changed
Runtime, shaders, MCP `human_*` ops (`apps/editor/core/HumanCreatorOps.cpp`), any algorithm. No GPU-twin impact (no
algorithm moved; `GpuMorph` + `CpuActorStream` unchanged). VIVID is float-mode presentation, `numeric_mode_debt` n/a.
Not touched: engine/spatial, engine/nav.

## Plugin skeleton for V1 (AIVERSE-SDK-HumanCreator) — after Studio plugin P2–P4
Not started: needs trusted plugin activation (P2) and slots in built-in windows (P4). Proposed layout, same family as
Simulation/Hospital/Vision SDKs:
```
AIVERSE-SDK-HumanCreator/
  engine.lock.json        # engine repository + revision + sha256 of the facade contract files:
                          #   apps/studio-web/src/humanCreatorApi.ts, the studio.human* part of src/types.ts,
                          #   apps/studio-native/StudioHumanCreator.h, docs/vivid.md (layers section)
  plugin.json             # aiverse-studio-plugin-1: id human-creator, studio ">=4.1.0 <5.0.0",
                          #   trust trusted (catalog), contributes windows human_creator / human_appearance,
                          #   requires facade api 1 (HUMAN_CREATOR_API_VERSION)
  web/                    # the Human* panels moved from apps/studio-web/src/panels (they only use invokeHuman + src/ui)
  presets/                # head / outfit / groom presets as asset packs (V2)
  tools/check_lock.py     # verifies the pinned facade files against AIVERSE_ROOT or a fetched revision
  docs/brand/, README*.md # plugin branding (docs/plugins.md), 9 README languages
  .github/workflows/ci.yml
```
Catalog: `AIVERSE-PACKAGES/plugins/human-creator/plugin.json`, author `chromealex` (verified), source build first.
The native side (`StudioHumanCreator.cpp`, runtime, MCP) stays in the engine; the plugin carries UI and presets only,
and Studio keeps its built-in Human Creator until the plugin is released (then the built-in panels are removed in
one move, not mirrored).

## Tests (Linux x86_64, GCC, Release; implementation commit 2b78272a)
- Built with no warnings: all `aiverse_vivid*` libraries and tests, `aiverse_studio` (AiverseStudio, links
  StudioHumanCreator.cpp), `aiversemcp`, `aiverse_vivid_creator`, `aiverse_studio_building_bridge_tests`.
- `tests/vivid/layers_facade_check.sh $BUILD` → `docs/evidence/vivid-layers-facade-linux.json` (exit 0): layer check OK,
  6/6 subsystem layer unit tests, web facade + schema tests pass, CTest 27/27 vivid + studio_building_bridge passed
  (vivid_vulkan_sculpt_id, vivid_gles_sculpt_id, vivid_vulkan_vertex_override skip: no GPU device).
- `npm run typecheck`, `npm run build`, `npm run test:human` (30/30) in apps/studio-web.
- `tools/mcp/audit_registry.py` on the built aiversemcp → `docs/evidence/vivid-layers-facade-mcp.json` (exit 0).
- Merged with main (1b8c27dc): incremental rebuild of the same targets, then the check script again →
  `docs/evidence/vivid-layers-facade-linux-merged.json` (exit 0, 27/27 CTest, 30/30 web tests).
- NOT RUN: macOS build (Metal/ObjC++ VIVID tests, StudioSessionTests and StudioHumanLookSessionTests are macOS
  targets), Windows, desktop Studio UI, Mac quick gate.

## Next
1. Linux build + vivid CTests + Studio target + aiversemcp; web tests.
2. PR to main (squash), Mac quick gate via the coordinator.
3. V1 waits for Studio plugin P2–P4.
