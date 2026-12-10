# a05s crash fix — handoff

Commit: a28fd96957 (branch fix/a05s-crash-dec05, from origin/main 827c558e2e).

## Finding
Job 09-a05s-stage3 (branch APK de444ea131 = main 105678afe2): 01 built both APKs, then every launch in 04, 03, 05
and 08 crashed (crash=2, no PerfLog window; last line `[loading] map=... types=5/12`), on GLES and Vulkan.
The job's digest looked in the wrong run folder (branch runs are named `<script>-<branch>`), so no backtrace
was captured.

## Real cause (job 09-a05s-crash, device log)
Every crashed launch, on this branch and on de444ea131, on GLES and Vulkan, aborts with
`uncaught std::runtime_error: TerrainRenderer: no usable staged pipeline`: no terrain shader tier compiles on the
Adreno 610 (the WebGL2 demos fail the same way; likely the sediment stochastic-tiling GLSL, 57ca28e17a). That is
owned and fixed by fix/webgl-terrain-shader-dec05, not here. It is not the resolution step, and not a05s-30fps stage 3.

## Change kept on its own merits
a28fd96957 leaves stage 2's governor resolution step off unless `AIVERSE_RESOLUTION_GOVERNOR=1`. It has still never
run on a device: the crash came first. It resizes window buffers at run time, and an earlier surface change went black
on this Adreno. It stays opt-in until an A05s run with the variable set shows `[quality] down ... resolution 0.667`,
a screen that is not black and at least 30 fps on the wet map. The governor logic and its test are unchanged.

## Tests
Container: `g++ -fsyntax-only apps/client/GameClient.cpp` clean. Device: 01 skirmish built this branch (RESULT 0); 04
crashed in every row with the terrain error above, so the change itself is not exercised on the device yet.

## Next
After the terrain fix lands in main: a05s-30fps 03/05/08/10 on the fixed tree, plus a wet-map run with
`AIVERSE_RESOLUTION_GOVERNOR=1` to verify the resolution step, then make it the default if it passes.
