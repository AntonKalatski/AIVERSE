# webgpu-render-tier W6f handoff (2026-12-14)

Branch `claude/project-thread-ewbez9`. Roadmap item `webgpu-render-tier` (target 4.2.0) stays `in-progress` until a
real-GPU browser check (Chrome on Mac) of VSM, Hi-Z and the async ORCA twin.

## Stage
W6f: virtual shadow maps on WebGPU in an opt-in desktop tier.
- `engine/gfx/webgpu/GfxWebGPU.cpp`: texture slot tier (`?webgputier=desktop`, `?webgpuslots=N`,
  `maxFragmentTextureSlots`), `supportsPersistentDepthAtlas`, 2D array textures (advertised only in the desktop
  tier), `updateTextureRegion`, `drawIndexedChecked`.
- `engine/render/Renderer3D.{h,cpp}`: `mobileGlslBackend` is false for WebGPU above 16 slots; new
  `Renderer3D::vsmBackend` replaces the three Metal/Vulkan checks (sun, borrowed sun, local surface VSM).
- `engine/render/SunShadowSamplingShaders.h`: Metal edits skip an empty MSL source (web builds), `onceMsl`.
- `tests/webgpu/webgpu_gi_app.cpp`: `?vsm=1` (with `prisma=1`), `?shadows=high` reference, VSM stats lines.
- Docs: docs/webgpu.md "W6f result"; evidence `docs/evidence/webgpu-render-tier/vsm-on.jpg`, `vsm-vs-shadowmap.jpg`;
  devlog entry `2026-12-14-webgpu-render-tier` (VSM paragraph, media vsm-on.jpg).

## Evidence (real runs)
- Headless Chromium, SwiftShader, play mode, `webgpu-gi.html?gi=off&prisma=1&vsm=1&webgpuslots=32`: admitted, 8/8
  model draws on the VSM receiver, 0 fallbacks, 98 receiver requests, 180 resident pages, no pack misses
  (pack 30 graphics / 108 compute / 150 modules). Frame vs `&shadows=high`: PSNR 50.4 dB, 0.04% of pixels > 8/255.
- Native results: see the commit message of the landing squash (aiverse_tests, aiverse_sun_vsm_renderer_casters_vulkan).

## Gotchas
- Without `drawIndexedChecked` (Gfx default returns false) the VSM feedback/caster passes refuse silently.
- `Renderer3D` defaults `modelMultiDrawEnabled_ = true`; VSM needs it off (the page turns it off).
- Pack recording for VSM pages needs several record/repack rounds (feedback, page clear, casters, receiver).

## Next
Chrome on Mac: `webgpu-gi.html?gi=off&prisma=1&vsm=1&webgputier=desktop` (does the adapter bind > 16 textures?),
`webgpu-gi.html?gi=off&boxes=48&gpudraws=1&prisma=1&occluded=48` (Hi-Z), `webgpu-orca.html` (async ORCA).
Then flip the roadmap item to done.
