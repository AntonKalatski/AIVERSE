# walk-regression-poses — initial handoff

Owner: build
Branch/SHA: claude/project-thread-mm3bcr-assets @ 670abfe547b42a39c342ede909f7b6a15c9170dc
Issue: #484 (P0 regression captures, P1 asset safety for stale geometry, P1 lighting recipes).

## What changed

- Named poses: recipe `walk.poses {"name": [x,y,z,yaw?,pitch?]}`; `--start name` / `?start=name`
  (`apps/renderbench/WalkStart.h` `resolveWalkStart`, `isWalkPoseName`); unknown names list the available ones;
  report `walkPose`. `aiverse_scene_check` validates names and values.
- Web report: after a `?capture` run the page shuts the Bench down and publishes the run report as
  `window.aiverseReport` plus an `aiverse-report` event (`apps/renderbench/main.cpp`); later frames do nothing.
- `tools/web/walk_regress.mjs`: Playwright runner. Per pose: still, report, frame pacing p50/p95 (wall clock),
  `gpuTimingSupported` / `gpuPasses`, GI convergence, light-cache stale inputs, WebGL/page errors; `--compare`
  adds PSNR, mean abs error, changed pixels and pacing deltas; `summary.json`; exit 1 on failure.
- Stale geometry: `apps/renderbench/GeometryInputs.h`, whole-content hashes with an mtime memo, `.inputs.json`
  per bake, diff on miss (console + `lightCacheChangedInputs`). See docs/agents/lighting.md.
- Example scene: four poses (entry, corner, back-wall, left-wall); README "Check an edit".
- Docs: docs/renderbench-walk-web.md "Regression captures" and "Stale baked light";
  docs/web-lighting-troubleshooting.md (symptom -> key/API -> check -> WebGL2 note; what each edit rebuilds);
  intent `visual-regression`; GI intent links the table. Scene reference regenerated.

## Evidence (real runs in this container)

- CTest sources run directly: `walk_start` (pose names) passed; `geometry_inputs` passed (same-size reorder in the
  middle of a 200 KB buffer detected, memo reuse, added/removed); `renderbench_scene_check` passed (10 recipes,
  16 errors in the broken one, incl. `walk.poses.door` / `walk.poses.2nd`); skills catalog check and
  catalog_test passed (15 intents).
- Web build (Emscripten 6.0.13, headless Chromium + SwiftShader, 640x360, 30 capture frames) of the example scene:
  four poses captured, reports published, no errors. Grid: docs/evidence/web-walk-iteration/regress-poses.png.
  After `dynamicGI.indirectIntensity` 1 -> 2: PSNR 25.3-28.8 dB, 16-36 % pixels changed per pose. Repeat run of
  the same build: identical images (PSNR infinite, 0 % changed) at entry and back-wall.
- Software rendering, so absolute frame times (p50 62-168 ms) are not meaningful; only the plumbing is shown.

## Not run

- End-to-end light-cache bake with a `staticPointLightGrid` scene (covered by the unit test of the key inputs).
- Native renderbench build of the changed Bench.h / main.cpp on this host (web build compiles them); Mac quick
  gate pending through the coordinator. Remaining #484 items (texture streaming staging / low-memory fallback,
  per-pass timing UI, SDK preflight) are not in this stage.

## Next

Land with target 4.1.0, comment on #484.
