# SPLAT: skip empty arrays when reading legacy SPZ

Base: main at 384c1f8365. Branch `fix/splat-spz-empty-memcpy`, code commit d0229aaf7b.

## Problem

`readLegacy` in `engine/render/splat/SplatSpz.cpp` copies each packed array with `std::memcpy(v->data(), ..., v->size())`. At SH degree 0 the SH array is empty, its `data()` may be null, and `memcpy` with a null pointer is undefined behaviour even for zero bytes. UBSan in the Linux clang sanitize job reports it from `tests/render/splat_import.cpp` (`testSpz`):

```
engine/render/splat/SplatSpz.cpp:105:21: runtime error: null pointer passed as argument 1, which is declared to never be null
```

## Change

The loop skips empty arrays before the truncation check and the copy. Decoded data is unchanged.

Other copies checked in `engine/render/splat/`:
- `readNgsp` (SPZ v4) already keeps only non-empty destinations before `ZSTD_decompress`.
- The remaining `memcpy` calls in `SplatSpz.cpp`, `SplatImport.cpp` (PLY scalar reads), `SplatProject.h`, `SplatRender.h` and `SplatRenderer.h` copy into fixed-size scalars or arrays, never into a possibly empty vector.

## Verification

- Test: `testSpz` already decodes legacy SPZ v2 and v3 at SH degree 0; this is the regression case and a comment now marks it. No new test case.
- Windows MSVC Debug, target `aiverse_splat_import_tests`: `ctest -R ^splat_import$` passes (`1/1 Test #60: splat_import ... Passed`); the executable prints `splat_import: ok`.
- Before the fix: fork verify run https://github.com/VirtualMaestro/AIVERSE/actions/runs/49121299286, job "Linux x64 clang" (sanitize), fails with the UBSan error above.
- After the fix: fork verify run https://github.com/VirtualMaestro/AIVERSE/actions/runs/49135234432 (sanitize=address, ASan+UBSan), Linux clang and gcc: `splat_import` passes on both, no UBSan report.

## Not run

- macOS and the Mac quick gate.

## Next step

Review and squash into main (PR #563).

## Mac integration for 4.1.0, PR #563

Branch `feature/aiv564_release41`, tested commit `538dcc150917ab91fc59c9a988051171746fe2f0`.
Scope: engine/render/splat/SplatSpz.cpp, tests/render/splat_import.cpp, docs/agents/feature-policy.json. Regenerated `docs/devlog/live/site.json` from the combined roadmap.
No public API or save format changes.

Command: `bash -ec "$B/aiverse_splat_import_tests" && "$B/aiverse_modeling_edges_tests"`.
macOS arm64 Debug: splat_import and modeling_edges passed. The import matrix covers 40 splats per case, SPZ v2, v3 and v4 at degrees 0, 2 and 3. No GPU backend or mobile build tested here.
Evidence: `docs/evidence/pr563-mac-41.json`. Next: strict compliance and Mac quick on the final combined tree before publication.

## Reconciliation with main 85c96949eb

The integration on feature/aiv563_main41 includes only #563. The fixes for #558, #564 and the
touch-scroll catalog entry landed independently in ab5e40d39e and 7381c56828. The import and
test files match the earlier verified source. At 84510ac58d, the separate Mac Metal build
(AIVERSE_SPATIUM_METAL_GPU_TESTS=ON) passed splat_project and splat_gpu_metal, including projection
and sort parity, render PSNR 50.52 dB, occluded 51.17 dB and maximum channel error 7. Vulkan and
GLES were not run locally. This patch is a file parsing guard (docs/splats.md), with no new
compute algorithm or change to the shared shader.

Prior Mac quick on 2f54a18e998593a8e35aec29bbf7309eccde8680 completed twice, each with
929 passed, 6 skipped, 2 failed. First: UI font fixture lookup and Metal VSM timeout.
Staged the original Inter-Regular.ttf at the relative test path. Second: sparse any-angle
navigation timeout and Studio collaboration file change detection. Both passed separately.
Third run stopped after a navigation timeout when main changed. Those runs do not establish
readiness for the new base. Recheck the merged tree with the standard Mac quick suite.

## WebGPU main sync, 2026-12-14

Branch feature/aiv563_websync includes the change from c9a1dea934ab9e706db840d2aeaef2097e3cf066 over
428fa7a807c8cb119b131caca0187fbb318980c9. The WebGPU update has no overlap with the import code.
Mac quick on e060935b3f1db85e8af68cd6f34a5af0ac92fadc with two CTest jobs built successfully.
930 tests passed, six skipped and sun_vsm_renderer_casters_metal exceeded its 180-second limit.
The import, projection, navigation, collaboration, UI and catalog tests all passed. No timeout changed.
Strict checks reported the same 173 roadmap errors as the base. Repeat the Mac quick on the new tree.

## CI main sync, 2026-12-14

On 80e105cddfd8d57e2a42889ca423634bc2591952 Mac quick built all targets but the Metal VSM
fixture timed out after 180 seconds. Stopped the superseded run when main advanced again.
The next candidate on feature/aiv563_ci_sync incorporates the CI and packaging updates in
f9c642888613f3fa79e6f568c392aedf185e5f23. No change to SPLAT, its tests or the gate limits.

## Mac validation after WebGPU mobile sync

Branch feature/aiv563_ready41 includes main 64788d8b6906ab60e0284a97ea9256a820525965. Its WebGPU
source is outside the Mac target. On 3356a40fc5591272aa8b4cf6de9e34410d06725e the full Debug build
completed. The focused run passed splat_import, collab_studio_tests, aiverse_ui_viewport_tests and
compute_twin_catalog. The VSM Metal test exceeded 180 seconds. No tests or time limits were removed.

## Numeric mode main sync

The Mac quick run on 34e488297ffd850ab1d2db574cc4926638eea951 passed Metal VSM in 162.68 seconds
and was interrupted after main changed the engine numeric type. The strict audit matched all 173
baseline findings. The import and test files in the new PR tip bf91176faeff105940a28a4fb17fb4cfe697efb1
are identical. Branch feature/aiv563_real41 includes main 1ce069c60a902b8afa5e3e19b5658fe44b8c8c6e.
Rebuild all Mac quick targets in the default deterministic mode and compare the audit with this base.

## Web device policy main sync

The full Debug build on 9e650d6ffb39e9adeaf57f0fad2646a9fe751612 passed. Mac quick was stopped
after main changed a shared header and tests. The Metal VSM test timed out at 180 seconds and
net_real_sockets_udp_and_websocket failed the local host advertisement check. The strict audit still
matched all 173 baseline findings. Separate SPLAT projection and Metal tests passed 2/2 with projection
and sort parity, render PSNR 50.52 dB, occluded 51.17 dB and maximum channel error 7. Rebuild and
repeat all Mac quick tests on feature/aiv563_device41 with base 30bfe6b85562f7e7b72714619a083a46df143713.
