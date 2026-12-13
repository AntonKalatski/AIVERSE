# MACRO Stage 18B1a — production fixture device lifetime

Branch: `feature/macro-microgeometry-20261130`; observed parent: `41f156a6a9ef569a7ebe3f7018aaf6c080d59973`.

## User-reported Mac execution
- Production macro_renderer_metal target built and launched on Apple M3 Ultra.
- material_off and native_analytic completed native HDR/depth/display
  capture. No local replay requested in those cases.
- First local 2x2 request failed at enableMacroLocalTiles; CTest aborted
  after 7.02 seconds. No actual local replay or final pixel comparison passed.

## Root cause and repair
Renderer3D::enableMacroLocalTiles requires gpuDeviceLease_.validFor(*dev_).
The Stage 18B1 fixture omitted the explicit host RenderDeviceLifetime
generation; ordinary rendering can run without this optional lease, so
the first two cases completed. The automatic scratch owner correctly
refused the unleased generation. Existing GameClient.cpp and
StudioScene.cpp create/forward an explicit owner-thread lifetime.

The fixture now creates RenderDeviceLifetime on the real device before
initialization, forwards its same live lease to Renderer3D and PRISMA,
logs the generation, and retires it only after successful renderer/post/
model/output teardown. No bypass or weakening of production fence or
lease checks. No change to capture cases, quality assertions or terrain.

## Changed paths
- tests/render/macro_renderer_metal.cpp
- docs/features/macro-microgeometry.json
- docs/handoffs/macro-stage18b1a-scene-device-lease-2026-12-01.md

## Targeted Mac rerun
```sh
cd $BUILD_VOLUME/AIVERSE-macro-stage18
git pull --ff-only origin feature/macro-microgeometry-20261130
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro-stage18 --config Release --parallel 8 --target aiverse_macro_renderer_metal
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro-stage18 -C Release -R '^macro_renderer_metal$' -V --output-on-failure --no-tests=error
```

Source repair verified against actual guard and production hosts; new
fixture compilation and native execution NOT RUN in this continuation.
Stage 18B1 real replay/occlusion/visual assertions still pending. Stage 18A
focused PASS remains historical evidence on 67f022c8; release_ready=false.
No main merge.

## Targeted Mac rerun — user-reported PASS (2026-12-01)

Following the targeted rerun for 5bb49354, the user supplied:
```text
[macro-scene] PASS local 2x2 changed=424 outsidePreserved=8192 blockerPreserved=64
[macro-scene] PASS local 4x4 changed=455 outsidePreserved=8192 blockerPreserved=64
[macro-scene] PASS 10x closer local 4x4 changed=60 outsidePreserved=8192 blockerPreserved=0
[macro-scene] PASS repeat and blocked fallback
[macro-scene] production Renderer3D Metal scene PASS
1/1 macro_renderer_metal Passed 4.59 sec
100% tests passed, 0 tests failed out of 1
Total Test time (real) = 4.61 sec
```
The final marker requires actual production Renderer3D/PRISMA scene
replay, HDR differences, byte-identical native depth, unchanged pixels
outside the selected tile, repeat and blocked fallback parity. The two
near cases each preserve 64 checked foreground pixels; the zoom case
has no foreground comparison. The changed-pixel counts are from a
single 1024-pixel tile per case, not a coverage or performance metric.
The 4.59-second test duration is not GPU frame time.

This is user-reported native Metal evidence, not an independent agent
run; the excerpt does not independently print the revision or supply
PNG files for visual inspection. Attribute it to the requested 5bb49354
rerun. Stage 18A unified focused PASS remains on 67f022c8; a new unified
21-test report is pending. Stage 18B2 still needs tier/LOD and material
coverage, camera transitions, multi-view stress, measured GPU timing
and memory, and Vulkan. Human visual review and merge audit remain
open. Keep local replay opt-in and release_ready=false.
