# MACRO Stage 18A3 — bounded Metal capture readback

Branch: `feature/macro-microgeometry-20261130`; observed parent: `828877dc15f37aaea5ae4d8cf35d1f387558745e`.

## User-supplied Mac evidence
Release, macOS 15.6, Apple M3 Ultra Metal hardware. Report:
macro-828877dc15f3-20261201T081100Z-t69h8jye.
- Core 10/10 PASS, skill/genre 5/5 PASS, Studio 4/4 PASS.
- Runtime, game client, native Metal fixture and Studio builds PASS.
- Real GPU points (3 batches) and resolve (7 batches) PASS.
- Native capture test aborted at readFixtureBuffer, line 321.
  No capture/HDR/feather parity result can be inferred from that failure.
- Focused acceptance FAIL, release_ready=false.

## Root cause and fix
GfxMetal.mm readBufferAsync/readBufferRangeAsync cap each read at 65536
bytes and at most 32 outstanding buffer reads. VkCompute.cpp uses the
same byte limit and 64 outstanding reads. The fixture used ranged reads
only on Vulkan, so Metal rejected the first full 2x2 tile read:
32*32*4*80 = 327680 bytes (5 chunks). The full 4x4 tile requires
32*32*16*80 = 1310720 bytes (20 chunks). The resolved buffer is 49152
bytes (one request). Static assertions keep the entire fixture within
the Metal cap. Use range reads for both native backends; retain exact
size and all-record memcmp checks, HDR and feather pixel assertions.
Add first-mismatch diagnostics. No production readback, RHI limit
change, reduced test resolution or test skip.

## Targeted rerun
```sh
cd $BUILD_VOLUME/AIVERSE-macro-stage18
git pull --ff-only origin feature/macro-microgeometry-20261130
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro-stage18 --config Release --parallel 8 --target aiverse_macro_gpu_screen_metal
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro-stage18 -C Release -R '^macro_gpu_screen_metal$' -V --output-on-failure --no-tests=error
```

## Targeted Mac rerun — user-reported PASS (2026-12-01)

After the targeted rerun command for debf6637, the user supplied:
```text
352: [macro-gpu] full native fixture PASS
1/1 Test #352: macro_gpu_screen_metal ... Passed 1.88 sec
100% tests passed, 0 tests failed out of 1
Total Test time (real) = 1.91 sec
```

The native fixture's final marker follows all required point, resolve,
capture, HDR composition and feather assertions. This is actual native
Metal fixture evidence reported by the user, not an agent-executed run
or a complete saved JUnit/report.json. The pasted excerpt does not
independently print the checkout SHA or all per-case markers; attribute
it to the requested debf6637 rerun, not a later revision.

Combined latest results: 19 focused CPU/skill/Studio tests passed on
828877dc, and the repaired Metal fixture passed on the targeted rerun.
These are not a single 20/20 run on one revision. Only the native test
and its diagnostics changed between these two revisions (plus docs).
Rerun the full acceptance runner on the current checkout to obtain
one revision-stamped report and strict JUnit evidence.

Production selected-geometry replay, visual and performance gates,
Vulkan native acceptance, and merge audit remain open. The 1.88-second
CTest duration is not a GPU frame timing. Local replay remains opt-in.
No terrain changes or main merge.

## Unified focused acceptance — user-reported PASS (2026-12-01)

Revision-stamped run: `macro-67f022c88cf2-20261201T082453Z-ka81h72a`.
The user supplied the terminal tail with Studio 4/4 PASS, strict Studio
JUnit evidence PASS, source_identity PASS and focused acceptance PASS.
Under this revision's runner, that final PASS requires successful core
(10), skill/genre (5), native Metal (1) and Studio (4) CTest suites and
their strict evidence checks, runtime/client/Studio builds and other
requested steps. This establishes the reported unified 20/20 focused
acceptance, not a local agent rerun or direct inspection of the saved
report.json. The report still explicitly sets release_ready=false.

Next: production selected-geometry raster/visual and GPU performance
acceptance (Stage 18B), native Vulkan coverage, merge audit. No main merge.
