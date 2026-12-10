# Road and shore kit textures are made only when a map needs them

## Problem

`RoadView::init` generated every road kit texture on the CPU (`roadkit::texture` for all materials) plus the marking atlas and the verge atlas (`roadkit::vergeAtlas`), and uploaded them. `GameShoreView::init` generated the road kit textures again plus the shore stone, rock, sand and foam textures. GameView initialises both views on every map load. Only a map with a `roadNetwork` draws roads and only a map with a `waterNetwork` draws shores, but every map paid for the generation.

Measured on web: see Verification.

## Change

Commits (base: main 27dae8195f, rebased from 139da2913d): cce349ad4a code and tests, 8636dc2be1 ghost test, fd1d9f9022 GameView comment, plus the docs commits.

- `engine/roads/RoadView.cpp`, `engine/roads/RoadView.h`: new private `RoadView::ensureKit(dev)`. It holds the former kit code of `init` (kit textures, materials, the paint atlas from `roads/markings.png` or generated, the verge atlas) and runs once. `prepareRebuild` calls it on the published owner when the network is not empty or a road-tool ghost is on, before the candidate copies `images_`/`materials_`. The legacy `draw` path calls it before a direct `buildGhost`. `init` keeps the decal pipeline and the paint texture cache set-up and clears `materials_`.
- `engine/view/game/GameShoreView.cpp`, `engine/view/game/GameShoreView.h`: new private `GameShoreView::ensureKit(dev)` with the former kit code of `init` (road kit textures, shore textures, custom `shoreTypes` textures through the reader). `prepareRebuild` calls it when the water network is not empty. `init` clears `materials_`.

Kept as before:
- The kit belongs to the published view. Candidates borrow it; `shutdown` destroys it after the idle proof.
- A GPU allocation failure throws. A partial kit stays in `buildingKit_` until the idle-gated `shutdown`; a later retry retires the leftover through the GPU retirement queue before it builds a new kit.
- `ensureKit` does not change `stateRevision`: nothing published draws the new handles, and a revision change would invalidate the frame lease being prepared.
- `inheritRuntimeStateForReload` copies no GPU state; the new view makes its kit on its first build.

Readers of the kit (`images_`, `materials_`, `paint_`, `verge_`, `buildingKit_`):
- RoadView `buildUnpublished` (chunks, painted materials, decals, verges) and `buildGhost` (candidate): covered by the call in `prepareRebuild`.
- RoadView `draw` with only a ghost change: calls `buildGhost` on the published owner; covered by the call in `draw`.
- RoadView `buildWeather`, `drawPrepared`: film and puddle meshes exist only with a network, so the atlases already exist.
- RoadView `batchStats`, `ownedGpuMemoryStats`: report what exists; empty before the first road.
- GameShoreView `buildUnpublished`: covered by the call in `prepareRebuild`.
- Callers: `engine/view/game/GameView.cpp` and `engine/view/game/GameTerrain.cpp` (prepare/commit and legacy draw), `apps/fps/client.cpp` (legacy `RoadView::draw`), `apps/editor/windows/RoadsWindow.cpp` (`setGhost`), `apps/editor/windows/SceneWindow.cpp` (`batchStats`). All go through `prepareRebuild` or `draw`.

Known costs and behaviour changes:
- The first road, road ghost or shore that appears mid-session costs a one-time generation hitch in that frame. The same holds for the first frame of a map with roads or shores and for the first frame after a reload of such a map.
- A kit allocation failure no longer aborts `init`; it throws from the first `prepareRebuild` that needs the kit (inside the frame transaction, which rolls back). The comment before the road and shore `init` in `engine/view/game/GameView.cpp` (it said "Prepare BOTH GPU kits") now says when the kits are made (fd1d9f9022); GameView code is unchanged.
- A warning about an unreadable custom shore texture now appears at the first shore build, not at `init`.

## Verification

Tests in `tests/tests_script_commands.cpp`, next to the existing road and shore GPU tests:
- New `road_and_shore_kits_are_generated_only_for_a_network`: init both views, a map without networks through `prepareRebuild`/`commitRebuild` creates no texture and both views own none; a road network creates the road kit in `prepareRebuild` before its candidate is drawn, and a later rebuild reuses it; a water network does the same for the shore kit; shutdown destroys them.
- Changed `road_view_partial_gpu_kit_retains_ownership_until_idle_recovery` and `shore_view_partial_gpu_kit_retains_ownership_until_idle_recovery`: the texture failure is now injected into the first `prepareRebuild` of a network instead of `init`; the ownership and idle-gated shutdown checks are unchanged.

Windows 11, MSVC (Visual Studio 2022), Release, target `aiverse_tests` at the code commit (before the rebase):
- ✅ `aiverse_tests kits_are_generated`: 1 test, 16 checks, 0 failed.
- ✅ `aiverse_tests partial_gpu_kit`: 2 tests, 16 checks, 0 failed.
- ✅ `aiverse_tests road`: 13 tests, 197 checks, 0 failed.
- ✅ `aiverse_tests shore`: 7 tests, 97 checks, 0 failed.
- ✅ `aiverse_tests view`: 48 tests, 646 checks, 0 failed.
- ✅ `aiverse_tests lens`: 40 tests, 469 checks, 0 failed.
- ✅ Whole `aiverse_tests`: 851 tests, 275843 checks, 0 failed (code commit, before the rebase); after the rebase on 27dae8195f, at fd1d9f9022: 852 tests, 275847 checks, 0 failed.
- ✅ The tests fail on the old engine code (engine sources of this commit reverted, tests kept): the new test fails 5 of 16 checks (textures created at init, both views own kit textures on a map without networks), and both partial-kit tests fail (no failure from `prepareRebuild`).
- ✅ New `road_kit_is_generated_for_a_ghost_without_a_network` (separate commit): a road-tool ghost on a map without `roadNetwork` makes the kit in `prepareRebuild`. 4 checks, 0 failed; with the ghost condition removed from `prepareRebuild` it fails 1 of 4. `aiverse_tests road` after it: 201 checks, 0 failed.

Fork CI, `WERROR ON`, this branch + the -Werror fixes of #326 (run 47640152942):
- ✅ Web (Emscripten 3.1.74): builds; the web smoke test passes.
- ✅ Linux x64 gcc: builds; 695 of 697 tests pass, the new tests among them. The first attempt was killed at test 156 (`rt_hit_lighting_vulkan` running); the re-run passed it.
- ❌ Not from this change: `macro_appearance_shaders` (fails on main, #322) and `aiverse_battle_tests` (aborts at start, also on main).
- ⚪ macOS, Linux clang, arm64: not run.

Web, measured with the code commit applied to main 61bf38b45 + the WebGL fixes of #325 and #321 (the branch base 139da2913d was not built for web). Emscripten 3.1.74 Release, same build tree for before and after, interleaved runs, LAN server.

Skirmish template, `maps/valley.json` (no roads, no shores), cold load (`Cache-Control: no-store`), first map frame, median of 3:

| Device | Before | After | Change |
|---|---|---|---|
| Galaxy S7, Chrome | 12,168 ms | 6,347 ms | -48% |
| Galaxy J5, Chrome | 24,688 ms | 9,794 ms | -60% (first frame varies a lot on J5; the `Loading Lua plugin` line: 13,904 -> 5,828 ms) |
| iPhone 8, Safari | 6,434 ms | 3,990 / 5,337 ms (2 runs) | about -30%; ⚠️ 3rd run lost: Safari blocked WebGL after repeated context losses |
| iPad, Safari | 1,527 ms | 1,122 ms | -27% |
| OnePlus Nord 2, Chrome | 8,578 ms | 8,513 ms | same (map assets 6,510 -> 4,806 ms; the first frame then waits for the `model` shader programs) |

Repeat visit (HTTP cache and wasm code cache on), one run each: Galaxy S7 11,642 -> 6,476 ms (-44%), Galaxy J5 19,716 -> 6,202 ms (-69%), OnePlus Nord 2 8,024 -> 5,060 ms (-37%), iPad 1,375 -> 947 ms (-31%), iPhone 8 5,737 -> 5,845 ms (same).

Frame rate after the first frame: same on every device.

Galaxy S7 CPU profile from navigation to `map assets ready`: 12,544 -> 6,924 ms. Everything that disappears is kit work: the road kit noise functions, the shore noise, the `markings.png` decode and the `glGetError` checks of the kit uploads.

Road map (`road_race` template, `maps/start.json` has `roadNetwork`): the roads look the same before and after (desktop Chrome screenshots). The work moves into the first map frame instead of being removed. Galaxy S7 first map frame 12,078 -> 9,890 ms (-18%), Galaxy J5 23,927 -> 20,883 ms (-13%, noisy). No QualityGovernor step in any run.

- ⚠️ No map with `waterNetwork` exists in the repository or in the templates: the shore path is covered by the unit test only.

## Next

- The Mac quick gate before main.
- Possible next saving: on a map with both networks GameShoreView still generates its own copy of the road kit textures.
