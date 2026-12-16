# Renderer3D split – selection pass

2026-12-16 · render/renderer3d-split · codex/renderer3d-selection
Base 25a0faacfc5449aeab361aedf61a7bbc0989a699. Independent preparation for P3 of
docs/release-5.0-plan.md. The ECS owner retains E7 and the view data decision.

Move selection submission, setup and mask/composite to Renderer3DSelection.cpp.
Keep scheduling, device lifetime, public API, shaders, uniform layout and saves unchanged.
Test the original and split implementations on identical native Metal scenes. Require
byte-identical color and depth, including selection, occlusion and target resize.
No new computation or per-entity state. The mask and edge shaders stay on the GPU.

## Selection pass extraction · 2026-12-16

Code and fixture d7cc309ce94b6a3e44c7f125a16152edef7d2d6a on
`codex/renderer3d-selection`, forked directly from the base above. Local only.
The release plan and the last ECS handoff (E4.2b) leave presentation data with
the ECS owner. This step takes no ownership of E7 or any other capability.

- `engine/render/Renderer3DSelection.cpp` contains drawSelectionMesh,
  initSelectionOutline and renderSelectionOutline. Compared all three definitions
  with the base after line-ending normalization. They match byte for byte.
- `engine/render/Renderer3D.cpp` retains scheduling, lifetime, render-target
  retirement and accounting. The shader U0 layout moved to the private
  `engine/render/Renderer3DDrawUniforms.h`. Same fields in the same order,
  original size check retained. No public header, shader, API, save or scene
  schema change. No new CPU algorithm, allocation or GPU work. Existing mask
  raster and edge composite remain GPU passes. No performance gain claimed.
- `CMakeLists.txt` registers the unit in the runtime and directly compiled
  recording tests, plus `tests/render/selection_outline_metal.cpp` as
  `selection_outline_metal`. Tracking in `docs/devlog/systems.json`,
  `docs/agents/feature-policy.json` and `docs/features/renderer3d-selection-pass.json`.
  Internal refactor, no user-facing release note.

### Verification

- Mac arm64 Debug CMake configuration with tests on, editor, client, server,
  headless and template fetch off, debug info none. Stopped the initial cold
  `cmake --build "$B" --target aiverse_markup_opaque_metal --parallel 3`
  voluntarily to reuse compatible libraries. That fixture disables outlines.
  Reconfigured and ran `cmake --build "$B" --target engine/render/Renderer3DSelection.cpp.o engine/render/Renderer3D.cpp.o tests/render/selection_outline_metal.cpp.o --parallel 2`.
  All five objects built, including both renderer units under both sets of flags.
- Linked focused executables separately. Recompiled the baseline Renderer3D
  before editing and both split units after editing using Apple Clang and the
  runtime compile database flags. Built the same new fixture for both using
  native Metal test flags. Used Release arm64 (-O3 -DNDEBUG) for both builds
  and Debug x86_64 via Rosetta for the split. Passed the freshly compiled
  objects before the static libraries in the native Metal link line. Reused
  only existing libraries read-only. Their source revisions
  615395dddef426f6cf3b03297f183d4c0d9ccb89 and
  a3dfff6ca441a6f23a928d23e12d945584012a6a match the base under engine,
  libraries, third_party and platform. No cross-worktree cache writes.
- On the clean code SHA ran `python3 tools/agents/evidence.py --id renderer3d-selection-pass-metal -- bash -c …`.
  Full commands and output in `docs/evidence/renderer3d-selection-pass-metal.json`
  and `docs/evidence/renderer3d-selection-pass-metal.log.txt`. Layer and
  capability checks passed. Native Metal on Apple M3 Ultra, 12 frames each.
  Six RGBA8 96×96 frames, then six linear RGBA16F 128×128 frames on the same
  renderer. A centered box had exactly 400 and 528 changed exterior pixels
  respectively. Depth was unchanged. Fully covered, deselected and repeated
  frames matched their controls. All three raw color and depth dumps matched
  with zero differing bytes out of 1,622,016 (SHA-256
  `cd1b2390b357e08efec0dc4a14cbceca5ad00f495b73ea676213da674e44d3db`).
  To repeat on a complete build run `aiverse_selection_outline_metal --dump "$STAGE/candidate.raw"`
  and compare with the same fixture linked against the base.
- `./run-tests.sh --no-build --build-dir "$B" --filter '^(engine_layers|genre_registry)$' --ctest-jobs 1`
  passed 2/2. Targeted Metal binaries were run directly. No full runtime or
  aiverse_tests link from scratch. Mac merged-tree quick, CI, physical Intel,
  Vulkan, GL/GLES, mobile and web NOT RUN. No push, PR or main integration.

### Next step

Hand back to the renderer owner. Before integration rerun the registered
Metal test on the combined tree and cover a selected skinned model in a
real viewport. This fixture isolates primitive geometry before tone mapping.
Keep the roadmap item in progress. Migrating draw queues or view ownership
requires the E7 presentation-world decision. The merged-tree Mac quick gate
remains outstanding.

### Window acceptance scope – 2026-12-16

After main sync 127f44fb58, require two distinct skinned poses, controls without selection, actual drawable capture and repeat of the registered offscreen test. The roadmap stays in progress for E7.

### Windowed selection verification · 2026-12-16

Branch `codex/renderer3d-selection`, base `67f600ec70bdb2fa0ddcb474bcec596bf4272d1b`.
Sync `127f44fb58a60188f5c878b1246b5da2d39b1d11` retained both feature policy entries.
Code and tested SHA `cf157d692c58ef17bd281bdbe1859b2b50780454`.

- `tests/render/selection_window_metal.cpp` uses the engine's procedural humanoid,
  joint-local vertices weighted fully to their respective bones, and two samples of
  Walk_IP. It reads the real Metal drawable of a background AppKit window after the
  PRISMA composite. No input, shader change, public API, scene persistence or
  authoritative ECS change. CMake registers `selection_window_metal`.
- Initial captures revealed two test issues. AppKit terminates from its event loop,
  so checks after platform::run could be skipped. Moved them to shutdown. Different
  display dither seeds made an initial cmp fail. Set the existing fixed sampling
  seed on the fixture alone and restored exact comparisons. No pixel tolerance.
- Recompiled the origin/main Renderer3D and both split units from this checkout,
  using the arm64 Release method above with unchanged render, platform and gfx
  libraries. Explicit objects precede the archives. Ran
  `python3 tools/agents/evidence.py --id renderer3d-window-metal -- bash -c …`.
  See `docs/evidence/renderer3d-window-metal.json` and its log for the full command,
  hashes and result. Both fixed poses with and without selection (4 PNGs at
  960×640) matched byte for byte. 4,174 and 3,580 changed cyan pixels compared
  with unselected controls, 7,278 different positions between masks. Layers and
  registry passed. This checks joint palettes, not cloth or blended weights.
- Local bilingual entry `docs/devlog/entries/2026-12-16-render-selection-outline.json`
  and corresponding media and live files. The engine PNGs were losslessly
  recompressed with identical scanlines. The system Python failed to parse the
  site generator. `python3.12 tools/site/build.py feed` and
  `python3.12 tools/site/build.py check` passed (299 entries, zero errors).
  No publication, CI, push or change to main. Full quick belongs to the integrator.
- Next: verify the two registered Metal tests with the isolated renderer units.
  The broader roadmap remains in progress. E7 still owns the presentation data.

**Site freshness follow-up.** Strict verification rejected the first window report
after the five site files were added. Repeated the native window controls on
86c788c33aeb5bc65640a18bae544ad196377b89 with those files present, rechecked
all four pairs of captures, site, layer and registry checks. See
`docs/evidence/renderer3d-window-site.json`. Code unchanged at cf157d692c.

## Follow-up scope on renderer3d-split (5.0.0, still in progress)

After the selection acceptance commit, separate existing device, submission,
shadow, reactive, motion, ripple binding, opaque replay and surface methods.
Share the list of sources between both targets. Preserve the public header,
the render order, shader bodies and command order. No changes to ECS data or
the View owner. Compare method bodies and exact color, depth and window images.
Run the registered Metal cases. Retain the same feature record for this slice.

### Native pass boundaries · 2026-12-16

Local branch `codex/renderer3d-selection`. Implementation
`9ba77123db5f7c5c109df5a75aef5f887c2b87f3` on top of the selection acceptance
record `28451a3920d5b0e8506cf4c30d153b782b24e0f8`. Rechecked the remote main
tip `67f600ec70bdb2fa0ddcb474bcec596bf4272d1b` against the merged base.

**Selection acceptance.** After generating the new window target, built
`tests/render/selection_window_metal.cpp.o` with CMake and linked both registered
selection fixtures with the pre-split pair of renderer objects as described
below. The registered selection window, outline, engine layers and genre registry
tests passed 4/4. The window ran in a real background AppKit window on Metal.
The selection-only change can be reviewed through 28451a3920. The final
verification below repeats the same tests with all ten objects.

**Layout.** Under `engine/render/`, `Renderer3D.cpp` retains the full original
`render()` scheduler. `Renderer3DSelection.cpp` retains selection. New
`Renderer3D` units, named by file suffix, contain the remaining existing methods.

| File suffix | Responsibilities |
| --- | --- |
| Device.cpp | Setup, retirement, destruction, memory accounting and profiling |
| Submission.cpp | Cache invalidation, begin/discard and primitive commands |
| Shadows.cpp | Shadow requests, casters, sampling and frame uniforms |
| Reactive.cpp | Current-pose coverage and reactive mask |
| Motion.cpp | Motion history, velocity output and PRISMA resolve |
| Ripples.cpp | Existing atlas, GPU dispatch and mesh draw bindings |
| OpaqueReplay.cpp | MACRO tiles and MARKUP replay |
| Surfaces.cpp | AO replay, motion row validation and G-buffer |

The runtime and recording tests use one source list in `CMakeLists.txt`.
`Renderer3D.h`, object layout, shader bodies, binding slots, public API and
save formats are unchanged. The CPU work here is command ordering, resource
lifetime and per-draw setup. The GPU still performs rasterization and compute.
No new CPU kernel, change to a hot loop, SIMD backend or simulation algorithm.
No speedup or SIMD parity claim. No new view authority or scene storage.

**Verification.** Initial arm64 compilation exposed missing declarations for
local VSM surface bindings and RT invalidation. Added explicit includes for
`VirtualShadowSurfaceLights.h` and `RtScene.h`. Rebuilt both objects.

- Checked the actual two CMake source lists with `cmake -P` after extraction.
  Each of the ten files occurred exactly once in both lists. Compared the 120
  method definitions with main, including the three selection methods and the
  scheduler. All match exactly after normalizing line endings.
- Compiled all ten files with Apple Clang using the runtime flags for arm64
  Release and both runtime and recording-test flags for x86_64 Debug (30
  objects). Used the configured compile databases and explicit objects on the
  link lines before compatible cached libraries from the revisions recorded
  above. Headers changed on main in SIMD, spatial and Grid, with no change to
  the cached render, gfx or platform sources. The x86 cache checkout was also
  rechecked at a533df0d9e with matching engine and library sources. Used the current checkout for all
  ten units. Linked the two selection tests and fresh MARKUP and VSM fixtures
  in Debug via their generated link commands. The generated Debug tree registers
  the tests from the selection step. The final list was checked separately,
  without a second full project generation or a full runtime/test build.
- Ran `python3.12 tools/agents/evidence.py --id renderer3d-passes-metal -- bash -c …`.
  See `docs/evidence/renderer3d-passes-metal.json` for the executed command and
  `docs/evidence/renderer3d-passes-metal.log.txt` for the results. The controls
  use the same test sources against the original renderer. Metal arm64 Release
  matched all 12 raw color/depth frames and four drawable PNGs byte for byte.
  The two selected frames in the RU/EN article still match the original poses.
  Site validation passed locally. No publication.
- Debug via Rosetta, `./run-tests.sh --no-build --build-dir "$B" --filter '^(selection_outline_metal|selection_window_metal|sun_vsm_renderer_casters_metal|markup_opaque_metal|engine_layers|genre_registry)$' --ctest-jobs 1`.
  All six passed without skips. Sun VSM took 175.28 s under the default 180 s
  timeout. Allow for disk and Rosetta load when scheduling this run. The report
  checks this same-SHA log and independently repeats both selection tests.
  This exercises the real shader and device paths
  for selection, sun caster pages and opaque replay. The frame comparisons cover
  the selection scenes only. No claim of exhaustive coverage of every pass.

**Integration boundary.** The active roadmap item remains in progress.
The ECS owner must settle the presentation world, component lifetimes and view
identities at E7 before replacing the per-view submission and history state.
No change to the shared integration branch. Integrator should regenerate the
combined project, repeat the six tests and run the merged-tree Mac quick gate.
Full Mac quick, hardware Intel, mobile, Vulkan, GLES, web and CI NOT RUN here.
No push or PR. Preserve the tested SHA in the integration record.

## Integration into 5.0

At 0c5637741a72df92d813414ad45062f5c4d11503 on codex/verify-50-render-final
the renderer files, tests and build targets from 8ee47cba05 were combined
with 112732ecdb and the two 5.0 site updates. The in-progress Renderer3D
entry now distinguishes the extracted passes from remaining view data work.
The two original Metal window captures were inspected. The bilingual site
check passed for 301 entries. No new renderer API or package format.
Next rebuild the linked runtime and repeat the six registered checks,
then run the complete Mac quick on the exact landing tree. The earlier
pre-sync suite was stopped after a remote HTTP failure and a skill isolation
timeout. No CI dispatched.
The two pre-sync cases passed separately with the original limits
(remote 541.95 s, isolation 418.31 s). This is diagnostic information
only and does not replace the new combined gate. The updated season note
reflects the separate local Studio, MCP and WebGL checks.
