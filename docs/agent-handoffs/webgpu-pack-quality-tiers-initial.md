# The WGSL pack holds the programs of every quality tier, so a phone stays on WebGPU when the governor steps down

Base: main at 0b01ff9f28. Branch `fix/webgpu-pack-quality-tiers`, code commits 09cbdf953a and d4e8b2b0c0 (the second makes the script print the `[quality]` lines of each run).

## Problem

A web build with `graphics.web = "webgpu"` and a pack recorded with `MOBILE=1 tools/webgpu/record_pack.sh` starts on WebGPU on a OnePlus Nord 2 (Mali-G77 MC9, Chrome 158, Android 13). At ~13.9 s the adaptive quality governor takes its first step down. The page then logs `WGSL pack misses a program (stale pack); reloading on WebGL2` and reloads on WebGL2. With the governor kept from stepping, the phone stays on WebGPU at 48.1 fps against 36.9 fps on WebGL2.

## Cause

`record_pack.sh` / `record_misses.mjs` record in headless desktop Chromium. Frames there are fast, so `QualityGovernor` (`engine/render/QualityGovernor.cpp`, `stepDown`) never steps down. The programs of the lower shadow / light / material tiers that `GameClient` applies on a step (`apps/client/GameClient.cpp`, the `quality_.update(dt)` block) were never recorded. Any phone whose governor steps down lost WebGPU at the first step.

## Change

- `tools/webgpu/record_pack.sh`: every query, and with `MOBILE=1` every device, is recorded a second time with `&adaptive-fake-ms=$ladder_load_ms` (40 ms) for `$ladder_seconds` (150 s). Every frame then counts as slow (over the 36.7 ms bound), and the real governor walks its whole ladder down from the start tier, one rung at a time. Because the real ladder drives the recording, a new rung is recorded without changing the script.
- `apps/client/main.cpp`: `--adaptive-fake-ms <ms>` (web URL `?adaptive-fake-ms=40`) sets the existing testing variable `AIVERSE_ADAPTIVE_FAKE_MS`, in the same way as `--shader-warmup`. Before this change the web had no way to set it. Players never pass it, and the governor behaves as before.
- `tests/tests_view.cpp` `lighting_quality_governor_pack_ladder`: reads `ladder_load_ms` and `ladder_seconds` from the script. From every start tier the client can pass (shadows 1-3, lights 1-3, materials 0-2), at 16.7 and 33.3 ms frames, the governor must reach the floor within the run minus 60 s of loading, with no step up.
- `docs/webgpu.md` (section "Quality ladder in the pack"), the `aiverse-webgpu` skill and `docs/runtime-flags.md` (regenerated) describe this.

## Verification

- Windows MSVC Release, `aiverse_tests lighting_quality_governor_pack_ladder`:
  - with the old `record_pack.sh` it fails 2 of 2 checks (no ladder settings in the script);
  - with the new script it passes 110 of 110 checks;
  - with `ladder_seconds` set to 80, 95 and 105 it fails 20, fails 2 and passes, so the test catches a run that is too short.
- The full `aiverse_tests` suite passes (279886 checks, 0 failed).
- Native `AiverseGame --map 0 --spectate --adaptive-fake-ms 40` (skirmish template, 75 s): the governor stepped from shadows 3 / lights 3 / materials 2 down to shadows 1 / lights 2 / materials 0 (5 rungs). The last rung did not fit inside the 75 s including loading; recording runs last 150 s.
- `record_pack.sh` dry run (`MOBILE=1`, stub `node` / `python3` on PATH): 8 recorder calls in order desktop / mobile x normal / ladder x menu / match, ladder calls with `--seconds 150` and `&adaptive-fake-ms=40` appended to the query, then corpus and pack.
- The client sets no minimum frame rate (`setMinFps` has no caller in `apps/`), so the 36.7 ms bound applies and 56.7 ms frames count as slow. Only `AIVERSE_ADAPTIVE_MIN_FPS` (testing) can change that.
- `python3 tools/flags/runtime_flags.py --check` and `tools/skills/catalog.py check` pass.

- Device check (web build of this branch, Windows; pack re-recorded with this `record_pack.sh`, `MOBILE=1`, new corpus, 22 min): every map ladder run reached `shadows 1 lights 1 materials 0`; the pack grew from 50 to 70 programs (brotli 70 214 -> 87 621 bytes) and holds the 4 programs the Nord 2 missed. On the OnePlus Nord 2 (Mali-G77 MC9) with the governor on, 4 of 4 runs stayed on WebGPU through 1-2 `[quality] down` steps, with no pack miss: 50.1 fps, CPU 10.8 ms per frame, first map frame 1 782 ms (median of runs 2-4; WebGL2 on the same phone: 34.1 fps, 27.9 ms, 9 335 ms). Galaxy S23 (Adreno 740), 2 runs: WebGPU, 59.9 fps, no step down.

## Not run

- macOS, Linux, the Mac quick gate.

## Limits and alternatives

- The recorder walks down only from the tiers the headless page starts with (desktop, and phone emulation with `MOBILE=1`). A device whose GPU tier starts at a combination off that path, or a player who picks tiers in the pause menu, can still need programs the pack lacks. The page then reloads on WebGL2, as before.
- The WebGL2 reload on a miss is kept. W3/W5 document it as intended because the game client cannot re-initialise in place. Alternatives for later: record a forced grid of every tier combination, or translate a missing program in the browser.
- Ladder runs make a full recording longer: 150 s per run, query and device.
- The governor counts frame time clamped to 250 ms. On a very slow adapter (SwiftShader) a 150 s run may end before the floor. The script prints each run's `[quality]` lines; the last one should read `shadows 1 lights 1 materials 0`.
- The URL switch exists only in builds from this branch on. An older build ignores `?adaptive-fake-ms` silently, and its ladder runs record nothing new.

## Next step

Review and squash into main. Re-record the pack of any game with `MOBILE=1` after merging.
