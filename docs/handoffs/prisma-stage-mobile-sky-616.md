# PRISMA mobile sky · 2026-12-16

Branch `feature/aiv616_mobile_sky` records the delivery plan at
`a994afd0bd75019a48cb13acdb4a50b3939b1744` after merging main into #616.
The original [device report](../agent-handoffs/physical-sky-mobile-limit-2026-12-16.md)
describes the Adreno 610 failure. The [PR](https://github.com/chromealex/AIVERSE/pull/616)
reports 398 of 400 frames presented with no GPU faults on the Galaxy A05s.
This addresses lost frames from the sky pass. The HDR scene still ran at
2.3 fps in that device test.

`998104dff6fd12b0b3ea675ff7e182003c174d1c` extends
`tests/render/physical_sky.cpp` to check the actual draw uniforms on six mock
devices. GLES3, Adreno Vulkan and WebGPU with 16 fragment texture slots use
the capped pass. GL33, desktop Vulkan and WebGPU with 17 slots keep the
requested Medium budget and shafts. Authored settings survive each call.
No further renderer, save or public interface changes in this test commit.

On macOS, built the standalone physical_sky test with AppleClang C++20 and
PhysicalSky, Json, Fixed and FixedMath. The run and a clean committed rerun
passed. See `docs/evidence/physical-sky-mobile-limit-616.json` for the
command and log digest. `python3 tools/site/build.py check` passed (293 entries).
These checks exercise CPU-side device probes. No physical GPU execution in
this rerun. CI on the previous tip hit HTTP 403 while installing packages
in the web and native export jobs. New CI pending.

Next, check the fresh CI run, capture the device result for the devlog and
run the combined Mac quick gate before squash. Full Mac gate NOT RUN in this
checkout because the shared volume lacks space for a second Debug tree.

## Native targets and repeated HDR frames · 2026-12-16

Branch `feature/aiv616_device_report`, sync `3b208ada8147d6664c7e7c113c97bf6a42fdb5ca`,
plan `0297f688c193acbc771795669a3e4af8272b105d`, implementation and tested SHA
`5f5c59414f5ec7fcd4746fbb9dd6f853b9a35395`. This continues the #616
verification within PRISMA. The combined verification checkout remains unchanged.

`engine/render/MobileGlslPolicy.h` adds a native target check only for
PhysicalSky. `engine/render/PhysicalSky.cpp` uses it before the existing GLSL
classification. iOS and iPadOS Metal include M-series tablets. Android
Vulkan includes unrecognized or missing GPU names. Desktop Metal, GL33,
desktop Vulkan on desktop GPUs and explicit desktop WebGPU retain the
original quality and ray request. No change to Renderer3D, public headers,
shader source, saves, scene settings or the independent sunShafts effect.
GPU-TWIN: exempt — draw-time selection of an existing shader budget.
See `docs/physical-sky.md`, `docs/agents/lighting.md` and
`docs/features/physical-sky-mobile-limit.json`. Roadmap remains in progress
in `docs/devlog/systems.json` and `docs/devlog/live/site.json`.

`tests/render/physical_sky.cpp` now checks every uniform upload with the
mobile profile, including the half-resolution cloud layer. The Low vector
is 8/24/3/8. The last component is the available shaft budget. The shader
skips the loop with options.x zero. shaftGrid.w stays zero. No shaft field
textures or extra shaft draw are allowed. The test covers Off, Low, Medium,
High, both ray requests, reusing the pipeline, a sun shadow, odd dimensions,
moonlight, shutdown and allocation failure. On the Mac it probes GLES3,
six Vulkan family names, WebGPU at 16 slots and five desktop controls.

The first new daylight assertion failed with implicit scene lighting.
Setting white sunlight at intensity 1 made the daytime field deterministic.
On Mac with `-D__ANDROID__` the new test then failed the ray flag assertion
before the fix on unnamed Vulkan. It passed after the change. The first
manual links warned about differing Mac deployment targets. Matched the
final links to the CMake objects with `-mmacosx-version-min=15.6`.

### Recorded checks

See [report](../evidence/physical-sky-native-mobile-5.json) and
[log](../evidence/physical-sky-native-mobile-5.log.txt). Use an external
task directory `$OUT` with TMPDIR and CLANG_MODULE_CACHE_PATH below it.
The CMake tree was configured with

```sh
cmake -S . -B "$OUT/debug" -DCMAKE_BUILD_TYPE=Debug -DAIVERSE_DEBUG_INFO=none -DAIVERSE_FETCH_TEMPLATES=OFF -DAIVERSE_BUILD_TESTS=ON -DAIVERSE_BUILD_EDITOR=OFF -DAIVERSE_BUILD_STUDIO_HTML5=OFF -DAIVERSE_BUILD_CLIENT=OFF -DAIVERSE_BUILD_TOOLS=OFF -DCMAKE_OSX_ARCHITECTURES=arm64
cmake --build "$OUT/debug" --target aiverse_physical_sky_tests --parallel 2
./run-tests.sh --no-build --build-dir "$OUT/debug" --filter "^physical_sky$"
clang++ -mmacosx-version-min=15.6 -std=c++20 -D__ANDROID__ -DNDEBUG -O1 -Wall -Wextra -Werror -I. tests/render/physical_sky.cpp engine/render/PhysicalSky.cpp "$OUT/debug/libaiverse_engine.a" -o "$OUT/android-profile"
"$OUT/android-profile"
```

Debug CTest passed 1/1 and the NDEBUG host probe passed. The report
includes the exact syntax commands for Android NDK 27 arm64 API 26 and
Apple iOS SDK 26.2 arm64 deployment 15.0. Both passed with warnings as
errors and compile-time target assertions. No device execution from these
checks. Site check passed 298 entries. Public header and Renderer3D diff
against `25a0faacfc` was empty.

### Pixel experiment and limits

A local offscreen driver used production GfxMetal and the CMake sky object
on Apple M3 Ultra. The driver was external as in #616. Its source SHA-256
is `f43a91e60cc76713c300eb788d0af87395452199cde4806fea23182225f7c9c4`.
It forwards Device calls to Metal and sets only the backend reported
to the sky pass to GLES3 for the mobile profile. Actual shaders, resources
and readbacks are Metal throughout. No production device override.
Build commands for the external driver:

```sh
clang++ -I. -std=c++20 -fobjc-arc -O1 -c engine/gfx/metal/GfxMetal.mm -o "$OUT/GfxMetal.o"
clang++ -mmacosx-version-min=15.6 -I. -std=c++20 -O1 "$OUT/metal.cpp" "$OUT/GfxMetal.o" "$OUT/debug/CMakeFiles/aiverse_physical_sky_tests.dir/engine/render/PhysicalSky.cpp.o" "$OUT/debug/libaiverse_engine.a" -framework Metal -framework QuartzCore -framework Foundation -o "$OUT/metal"
AIVERSE_METAL_SHADER_CACHE=off "$OUT/metal"
```

Used the #616 fixed view and clock, zero-to-one depth, separate RGBA16F and
depth attachments, moonPhase 0.5 and normalized sun (0.42, 0.25, -1) or
(0.42, -0.45, -1). For 320×180 and 1024×768, compare High, Medium, Low,
Medium, High with rays requested to ordinary Metal Low with rays off.
All 20 comparisons had maximum absolute RGB error 0 against a bound of
0.001. Readbacks were finite and nonuniform. Daytime desktop High on/off
maximum deltas were 1.341797 and 1.342285 respectively. Turning shafts
back on reproduced both images exactly. This covers the full-resolution
and cloud-field paths on Mac. It establishes no mobile FPS or swap health.

### Hardware queue

- Historical Galaxy A05s Adreno 610 GLES3 only. Rechecked the saved
  640×360 HDR payload, 3,686,400 bytes, digest matching the prior handoff,
  all channels finite. The earlier 398/400 presentation count, slow HDR
  and lack of robust context reset detection remain separate concerns.
- NOT RUN on this revision: physical Android GLES3 and Vulkan, including
  Adreno 610 and other Adreno models, Mali, Immortalis, PowerVR and Xclipse.
  Apple A-series and M-series iPad Metal, iPhone Metal, mobile WebGPU,
  WebGL2 and desktop GL/Vulkan/WebGPU hardware also remain unverified.
  No CI, full Mac quick, phone access, live recording or publication here.
- Next coordinate the phone with the integrator. Compare Low without shafts
  to Medium and High with shafts requested in the standalone pass on
  Adreno Vulkan and GLES3. Repeat with clear sky, clouds and moonlight,
  below and above the field threshold. Change the sun between fixed series
  to detect stale frames. Count actual presentations and GPU faults in the
  HDR app. Repeat on other families, iOS Metal and the mobile browser tier.
  Keep the web demo and combined Mac gate open before release.

## Browser verification · 2026-12-16

Branch `feature/aiv616_device_report`, plan `d7a5160c9d80f59cd2e645fce9608996ee25f9c9`.
Tested `dacece374817ac35bd5c7668a5cfc6b01c0f7722` with the renderer unchanged
since `5f5c59414f`. The [report](../evidence/physical-sky-browser-5.json) and
[log](../evidence/physical-sky-browser-5.log.txt) include the focused Mac
CTest (1/1 from the compatible debug tree), 11/11 web demo tests with
the optional sky test enabled, browser comparisons and SHA-256 digests.

### WebGL 2

`demos/physical-sky-mobile/web/` uses the real GLES3 device, PhysicalSky
and CameraHdrResolve at 640×360. Time stays at 12 seconds. Native form
controls change only visual settings. Build with Emscripten 3.1.74 and
run with Chrome and Playwright available to Node as in `docs/physical-sky.md`.

```sh
sh demos/physical-sky-mobile/web/build.sh "$WEB"
AIVERSE_SKY_WEB_DIR="$WEB" python3 tests/site_web_demos.py
```

`tests/render/physical_sky_web.cjs` ran on Chrome 159, ANGLE Metal, M3 Ultra.
Daylight with and without clouds, sunset and night gave four distinct
RGBA8 digests. Both Medium and High with shafts requested matched Low
without shafts byte for byte in each scene in both layouts. Reset and
repeat visits matched the initial frame. No context loss or WebGL errors.
Local cold and repeat times to the first readback were 359/86 ms for
1160×800 English and 232/88 ms for 390×844 Russian. Each repeat transferred
zero bytes as reported by Resource Timing. The touch viewport uses the Mac GPU.

The five generated files total 295,576 bytes including license notices.
Local staging with `tools/site/web_demos.py` copy_web_demos and portable
asset checks passed. The external task output contains `$OUT/sky-manifest.json`
and `$OUT/bundles/physical-sky-mobile`. Keep the published manifest unchanged
until the integrator can supply the bundle at first deployment.
`docs/devlog/entries/2026-12-16-lighting-mobile-sky.json` retains the historical
A05s image and adds the actual Mac WebGL capture `02.png`. Regenerated
`docs/devlog/live/` and checked 298 entries locally with zero errors.

### WebGPU experiment

A separate external driver used GfxWebGPU with Emscripten 6.0.13,
emdawnwebgpu, Asyncify and the same fixed HDR views as the Metal experiment.
The initial link needed VkGlslText.cpp. The recording run collected one
missing shader pair. After replacing an incompatible Tint build, generated
the pack with `tools/webgpu/wgsl_corpus.py` and `tools/webgpu/wgsl_pack.py`.
The first runner misclassified two backend startup messages on stderr.
The final runner allows the adapter and pack info and checks for lost
devices, validation errors, missing programs, exceptions and SKY PASS.
The report records the local runner, source, WebAssembly and pack hashes.
This probe requires the external files. The committed browser test above
runs independently.

- Default and `?webgputier=desktop` both reported 16 slots on this adapter.
  Each made five comparisons per scene for day and night at 320×180 and
  1024×768. All 40 RGBA16F comparisons had maximum absolute RGB error 0
  against Low with shafts off (bound 0.001). All three runs had zero misses.
- `?webgpuslots=17` forced only the policy input. The adapter still bound 16.
  Daytime High on/off maxima were 1.341797 and 1.342285, repeated High on
  gave zero error. Real hardware exposing more than 16 remains untested.

Next coordinate the phone with the integrator before the hardware queue
above. Native mobile Vulkan, GLES3 and iOS/iPadOS Metal and real mobile
browsers remain open on the new revision. No phone, camera or microphone
access. Combined Mac quick, CI, upload and publication were not run.

## Android handoff and web build parity · 2026-12-16

Branch `feature/aiv616_device_report`. Synced `origin/main` at `67f600ec70`
in `0dc24f30e34326212eea690e28ffd61161fcddff`. Plan
`832f16b4bda0d62041b343a5bce756e9363238e0`. Code and local site entry
`1f8f25c61f67f5e3746ec15424ecc772a1c9b1bf`. The only merge conflict was
the generated `docs/devlog/live/site.json`. Regenerated the feed from
the combined data. No renderer changes since the native verification.

### Galaxy A05s slot released

The sole allocated Galaxy A05s was online, Dozing with the keyguard
showing on both availability checks. Slot released. No wake or unlock,
upload, app launch, screenshot, camera, microphone, personal content,
settings change or log collection. Hardware GLES3 and Vulkan on this
revision are NOT RUN. The two arm64 drivers below are build evidence only.

Rechecked the existing 640×360 HDR reference and the actual A05s PNG
against their recorded hashes. The values in the RU/EN update of
`docs/devlog/entries/2026-12-16-lighting-mobile-sky.json` come from
[#616](https://github.com/chromealex/AIVERSE/pull/616) and the earlier
GLES3 report at `385ee3d039`. The full GENESIS wild Medium walk presented
398/400 frames with zero reported GPU faults at 2.3 fps. The independent
sky pass took 689.04–695.19 ms including glFinish. Different workloads.
Neither measurement tests the new Vulkan path.

### Device preparation

External probe sources and binaries are in the same verification output
as the browser bundle, under `$OUT/a05-5`. Reused the pbuffer Context
from `tests/render/gles_capture_lens_prisma.cpp`. Compiled the current
PhysicalSky, GfxGL, PluginJson and ten Vulkan translation units with
NDK 27, arm64 API 26, C++20, O2, NDEBUG, AIVERSE_NUMERIC_FLOAT,
AIVERSE_STRIP_FOREIGN_SHADERS, AIVERSE_WITH_VULKAN, ENABLE_OPT and static
libc++. Linked the matching Android Release glslang and SPIRV-Tools
archives after checking the vendored inputs against `42f3b4af2c`.
Both ELF64 executables passed architecture and local path inspection.
See the report for the exact external source and binary digests.

Next obtain a new exclusive slot and confirm the phone is awake and
unlocked. Use a fresh temporary test directory only. Verify each binary
hash after transfer. Run `gles 320` and `vulkan 320` separately. Each writes
four linear RGBA float references to stdout, timings and checks to stderr.
Repeat with argument 640, then 1024 if smaller runs are stable. Heights
are 180, 360 and 768 respectively. One initial warmup. Each scene renders
Low with shafts off, Medium with shafts requested and High twice with
shafts requested. Check distinct scenes, finite nonuniform HDR, a daytime
peak above 1 and maximum RGB error at most 0.001 within each scene.
The interval ends at glFinish or Vulkan submission plus waitIdle before
readback. Remove only the new test artifacts. Separately verify actual
presentation counts, frame rate and GPU faults in the HDR game for each
backend. The probes have no swapchain. Repeat checks on other GPU families
and iOS Metal when available.

### Web delivery and focused checks

[Report](../evidence/physical-sky-android-web-5.json) and
[log](../evidence/physical-sky-android-web-5.log.txt) for
`1f8f25c61f67f5e3746ec15424ecc772a1c9b1bf`. Rebuilt only
`aiverse_physical_sky_tests` with one job in the compatible debug tree.
The filtered run via `./run-tests.sh` passed 1/1.

`demos/physical-sky-mobile/web/build.sh` now matches the engine web default
of SIMD128 at compile and link. `AIVERSE_WEB_SIMD=OFF` selects the fallback
as documented in `docs/physical-sky.md`. Invalid modes return 2. This changes
build options only. Sky selection remains once-per-draw control flow and
all bulk rendering stays in the existing shader. No new CPU kernel.

Built OFF then ON using Emscripten 3.1.74. The OFF WebAssembly hash
matched the pre-sync demo. Chrome 159 ANGLE Metal on M3 Ultra passed the
fallback MobileSky test (1/1) and the ON web demo suite (11/11). All eight
scene digests were identical across builds, including cloudy day, clear day,
sunset and night for both layouts. The initial frame matched the earlier
Mac capture. Cold/repeat timings in ms were 1120/67 and 201/68 with OFF,
143/73 and 188/155 with ON for desktop and touch respectively. Single local
visits under varying disk load do not establish a performance improvement.

The verified ON bundle now replaces the earlier staged version, 294,570
bytes including licenses, 1,006 bytes smaller. Use its five SHA-256 values
in this report and the matching external `$OUT/sky-manifest.json` and
`$OUT/bundles/physical-sky-mobile` at first deployment. No live URL enabled.
Feed generation and site check passed locally (298 entries). Full Mac
quick belongs to the integrator. No CI, push, PR or publication here.
