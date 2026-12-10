# a05s-30fps — stage 4 handoff: resolution step on by default (device evidence)

Stage commit: 14cf3002ce (branch feature/a05s-30fps-dec05, after merging main).

## Device evidence (Galaxy A05s SM-A057F, Adreno 610)
Job 09-terrain-gles-a05s: script 04 on fix/webgl-terrain-shader-dec05 (f3f3da35a8, based on main 827c558e2e: stage 3 in,
resolution step still on by default). No crash, VERDICT 04 PASS, fps30 PASS on every gated row:

| row | API | render | fps30 mean / worst 5 s |
|---|---|---|---|
| dry_1 / dry_2 | GLES | 1200x540 | 59.9 / 59.8, 59.9 / 59.8 |
| wet_1 / wet_2 | GLES | 800x360 | 38.7 / 38.5, 38.0 / 37.9 |
| dry_vulkan | Vulkan | 1200x540 | 59.8 / 59.7 |
| wet_vulkan | Vulkan | 800x360 | 37.2 / 37.1 |
| wet_wavelod (not gated) | GLES | 800x360 | 36.3 / 36.2 |

The governor took the 2/3 step on the wet map within the first windows (18 -> 34 -> 38 fps). Stage 3 (Vulkan on mobile
GPUs takes the mobile GLSL path) took Vulkan from dry 22 / wet 4.4 fps to 59.8 / 37.2.
Job 09-a05s-accept (main with the step opt-in): 04 wet 17.6 / 17.8 fps at 1200x540 FAIL, as expected without the step;
its 03/05/08/10/11 did not run (lock collision, RESULT 2).

## Change
`GameClient::startMatch` (GameClientMatch.cpp): the resolution step is on by default again; `AIVERSE_RESOLUTION_GOVERNOR=0`
turns it off. lighting.md rule and the manifest updated.

## Tests
Container: `g++ -fsyntax-only apps/client/GameClientMatch.cpp`. Screenshot brightness of the 09-terrain run (job
09-a05s-shots, RESULT 0): no black frame, wet ~64 / dry ~127 mean luma; every wet run logs `[quality] down ... resolution
0.667` then render 800x360. Squashed into main by the integrator. 03/05/08/10/11: job 09-a05s-accept re-queued. Mac CTest not run.

## Next
03 (STRATA, skirmish first frame), 05 (STRATA), 08 (bench), 10 (Vulkan bisect), 11.
