# E7.1 · Detached presentation history · 2026-12-16

Local claude/project-thread-pmoarn. Code 01d68ea2ccf06cf71ab6bdfb41458f1db50620bc. Origin/main 67f600ec70 was merged as
cdc854a1f68e4670cba4ddb1f1d392ac57612dbd. Previous v2 implementation 61a82c7333827a456c23ae5c19b34d498a78d2d8,
handoff 3d657f22e16cf2a4cea8475fdec9ac7d42b04b8f. Local commits only. No PR, push, CI, publication or phone use.

## Scope and ownership

- engine/core/ECS.h adds Pool::hasEntity. engine/view/SceneHistory.h applies an individual sample,
  resets on generation replacement, expires unseen rows during the original sweep and resets both
  histories whenever Simulation::stateRestoreSerial changes. The same tick can have a different past.
- engine/view/game/GameView.h and GameView.cpp store facing and suspended vehicle poses in two
  presentation-only component pools keyed by authoritative entity handles. No simulation writes from
  these pools, new IDs, save fields, hash inputs or GPU work. One GameScene per simulation. Update
  consumers of the former maps and recompile GameScene consumers. No repository use outside the adapter.
- Boundary follows the renderer3d-selection-pass-initial.md handoff on codex/renderer3d-selection
  at 93aa0d110a. Renderer3D owns submission, passes, selection, shader contracts and device lifetime.
  ECS owns the histories feeding sceneFromSim. No renderer files changed. No changes to MotionWeave
  evaluation, interpolation formulas, networking, Studio, native ABI version or PR #621.
- CMakeLists.txt registers tests/game/scene_history.cpp. The debt check initially detected a smaller
  count and required python3 tools/ecs/check_ecs.py --lower. tools/ecs/ecs_debt.json changed only
  GameView.h from 11 maps to 9, total debt 313 to 311. See docs/agents/ecs.md, ecs-only-audit.md,
  docs/features/ecs-only-migration.json and docs/features/native-lua-api-v2.json.

## Verification

Focused deterministic Mac arm64 Apple Clang C++20 with -O1 -DNDEBUG, read-only Release archives as
in native-lua-api-v2-queries.md. Compiled GameView.cpp and the test, linked the runtime objects and
libraries from aiverse_deferred_loading_tests with rebuilt game objects first. Local helper
bash "$B/viewbuild.sh" tests/game/scene_history.cpp @scene_history:scene_history.
Initial link with main failed on a duplicate platform entry point. Changed to aiverseMain and relinked.
Dedicated target aiverse_scene_history_test, CTest scene_history. The flat map calls the actual
sceneFromSim. No GPU surface or stale planet-view code path was used. Rebuild all GameScene consumers
during integration. The headless binaries use the previous stage game objects. E7 adds only a
nonvirtual inline method to Pool for simulation builds, without changing its layout or simulation code.

Clean-SHA command and full results in docs/evidence/ecs-e71-scene-queries-mac.json and companion .log.txt. PASS generation recycling,
pose history, eviction, same-tick rewind, deep and COW rollback, disk and hash invariance. Nine pairs of
8192 entities for 64 ticks gave a median 2439 us for the map and 2065 us for the pool on the clean SHA,
with equal accumulators. First run 2268 vs 1757 us. This measures history storage only. SIMD/GPU exclusions
cover sparse handle updates, sequential history and occasional removal. No new bulk math.
Also PASS both Lua VMs, all 3 lua_lab goldens and 2629 rows vs control, three 100-tick restore checks,
replay 9221 ticks, ECS debt, registry, layers, binding and skill audits.

A separate C++20 header probe included GameQueries.h, SceneHistory.h and Simulation.h. It sampled Real
twice at the same index with generations 0 and 1 and checked the replacement and pool size. Ran on Mac
with default numeric mode and -DAIVERSE_NUMERIC_FLOAT=1. Syntax only on Windows x64 (MinGW g++),
and iOS (xcrun --sdk iphonesimulator clang++ -target arm64-apple-ios17.0-simulator).
NOT RUN complete platform builds, float matches, Android device (no assigned slot), Web target (no em++
on PATH), GPU captures, remaining template corpus, CI or full Mac quick. The latter is integrator-owned.

## Local site materials

docs/devlog/entries/2026-12-16-ecs-lua-queries.json covers verified nonvisual API behavior in RU and EN.
No new screen or visual capture claim. Updated docs/ru/scripting.md, docs/ru/native-modules.md and
docs/devlog/systems.json. The default Python interpreter could not parse the generator f-string.
python3.12 tools/site/build.py feed regenerated docs/devlog/live/site.json and entries/2026-12-16.json.
python3.12 tools/site/build.py check passed, 299 entries, zero errors. Regenerate once on the final
combined tree to include concurrent site changes. No publication.

## Integration

Only the three proven lua_lab references were updated. The original sums and allocation experiment
are in lua-lab-seat-indices.md. Other fixtures were not re-recorded. Both roadmap items remain in progress.
Next E7 work includes the remaining entity maps, starting with reloadPlayback_ and its lifetime rules.
Separate work remains for NativeModule lifecycle, typed NativeState, SDKs and full platform acceptance.
Keep the mandatory merged-tree checks with the integrator.
