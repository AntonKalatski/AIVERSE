# Physical sky mobile limit · PR #616

On 2026-12-16, feature/aiv616_mobile_sky integrates the existing fix from
299a050132 with main at affc2c4b13 in b5932f3a52bdfefacb0e172129f038369020b73e.
See [device investigation](physical-sky-mobile-limit-2026-12-16.md).
An initial manual link omitted JSON and failed. Linking with Json, Fixed and
FixedMath passed the existing tests/render/physical_sky.cpp probe on macOS.
Next, cover the Vulkan and WebGPU branches of the same backend policy,
record the results and preserve authored settings and native interfaces.

## Independent GLES3 readback on Galaxy A05s

Tested `bdde905cfc0173ac241f36ba7d796bb91f3f494f`. The real capture
and bilingual devlog were added at `65cb183bef5dfd2ea413ad9ae6ce5dac4aea99cf`. The six backend
uniform probes were rerun with AppleClang after feed generation. See
`docs/evidence/physical-sky-adreno-followup.json` for that CPU test.

Device run with an external test driver compiled with NDK 27, arm64 API 28,
C++20 and -O2. Used the pbuffer Context from
`tests/render/gles_capture_lens_prisma.cpp` with the production GfxGL device
and PhysicalSky.cpp. This is a standalone sky pass. No installed game,
swapchain, display compositor or other app content was captured.

Cleared the source and depth, used independent RGBA16F and depth targets
at 640 × 360, 1 radian vertical field of view, camera (0,1.8,0) looking
at (0,2.1,-1), normalized sun (0.42,0.25,-1), sun color (1,0.92,0.84),
intensity 1 and a frozen 12 s clock. Alternated quality 2 with shafts
requested and quality 1 without shafts. After two warmups all ten HDR
readbacks were finite and nonuniform, with an absolute per-channel
error limit of 0.001. The request retained its authored shaft flag.
Every result matched the first measured image exactly. The CPU wall
interval covers draw and glFinish, excluding readback. The elapsed time
of about 0.7 seconds is a remaining performance limitation.

```text
renderer=Adreno (TM) 610
frame=2 draw_wait_ms=696.51 min=0.0001 max=17.0469 error=0.00000
frame=3 draw_wait_ms=698.90 min=0.0001 max=17.0469 error=0.00000
frame=4 draw_wait_ms=700.30 min=0.0001 max=17.0469 error=0.00000
frame=5 draw_wait_ms=699.36 min=0.0001 max=17.0469 error=0.00000
frame=6 draw_wait_ms=703.78 min=0.0001 max=17.0469 error=0.00000
frame=7 draw_wait_ms=701.52 min=0.0001 max=17.0469 error=0.00000
frame=8 draw_wait_ms=698.43 min=0.0001 max=17.0469 error=0.00000
frame=9 draw_wait_ms=698.19 min=0.0001 max=17.0469 error=0.00000
frame=10 draw_wait_ms=698.01 min=0.0001 max=17.0469 error=0.00000
frame=11 draw_wait_ms=699.27 min=0.0001 max=17.0469 error=0.00000
```

The [capture](../devlog/media/2026-12-16-lighting-mobile-sky/01.png)
uses the first measured frame, flipped to top-down order, the engine
tone curve and sRGB encoding through CameraPng. PNG SHA-256
`5a737de7a342314700110854329395fd57460a28d2f70c0138e9d1dc2a0cb4eb`.
The site check passed. A standalone web demo, physical Vulkan and
WebGPU checks, and Mac quick on the final tree remain pending.

## Keep the public renderer headers stable

At `5ee8f18a12e4725bb9d5f183e6963a1ecf2561c2` the shared headers
introduced an inline renderer definition and exposed the sky clamp to
all clients. The strict audit raised five cross-feature API obligations.
Keep the existing physical-sky-mobile-limit roadmap item in progress.
Move the common predicate into an internal renderer policy, retain
the out-of-line Renderer3D entry point, and test the draw output on
all six configurations. Compare real Android HDR readbacks again.

## Internal policy verification

Plan `38f7e934f5`, implementation `385ee3d039c369e997f444bf3ee174d8743fb27b`.
The original public headers match main byte for byte. The shared predicate
in engine/render/MobileGlslPolicy.h now serves both Renderer3D.cpp and
PhysicalSky.cpp. The public Renderer3D symbol remains out of line.
The tests in tests/render/physical_sky.cpp exercise the internal limit
and check the draw uniforms at the WebGPU boundary and on GLES, GL and
Vulkan. No schema, runtime toggle or GPU algorithm changes.

AppleClang C++20 syntax check of Renderer3D.cpp passed. Built the
standalone probe with the source list in the earlier CPU report.
SKY_CHECK in docs/evidence/sky-internal-policy-616.json is that binary.
The test and the public-header comparison passed on the clean commit.
Rebuilt the Android driver against this tree and repeated the same
two warmups and ten HDR comparisons. All ten had maximum RGB error
zero. Draw plus glFinish ranged from 689.04 to 695.19 ms. The raw
readback (3,686,400 bytes) matched the earlier capture byte for byte.
SHA-256 `2287b19576c74371f6ced06f5a4516b7f77c6ff5a727bcff83b848c5c040af2d`.

Next, verify CI and repeat the Mac gate on the exact new tree.
Physical Vulkan, WebGPU and demo publication remain outstanding.
