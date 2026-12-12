# Shadows, contact shadows and AO — and what runs on WebGL2

Use the engine's three darkening mechanisms before writing a pass of your own. They are different things; using two of
them on the same spot, or adding a custom one on top, darkens it twice. Issue #482.

| | Sun shadow map | Contact shadows | Screen-space AO |
|---|---|---|---|
| Owner | Renderer3D shadow pass (`engine/render/Renderer3D.h`) | `render::LightSystem` (`engine/render/Lights.h`) | PRISMA `ambientOcclusion` (`engine/render/PrismaData.cpp`) |
| What it does | sun visibility from a depth map rendered from the sun | a soft dark decal on the ground under one object | darkens creases, corners and contacts from the camera depth buffer |
| Enable (data) | the `lighting` block (`lighting_set`); meshes and models cast and receive by default | rules type `"contactShadow": 0..1`, `"contactShape": "box"\|"round"` | `postfx.effects`: `{"type":"ambientOcclusion","intensity":1,"radius":1}` |
| Enable (C++ host) | `Renderer3D::lighting.sunDir` / colour / intensity; `drawMesh` / `drawModel` | `LightSystem::addContactShadow(center, halfX, halfZ, strength, box, softness)` each frame, `setContactShadows(true)` | `Prisma::configure(game["postfx"], map["postfx"])` |
| Depth it reads | the sun's own shadow depth | none (a decal) | the scene depth, in the scene-lighting stage, before lens effects (`lensDistortion`) |
| Quality tier | every tier | every tier, very cheap | Medium and High |
| Typical use | everything lit by the sun | units, props and buildings on the ground; the Low-tier stand-in for AO | corners of rooms, wall–floor joints, clutter |

**Avoid double application.** Contact shadows and AO both darken the ground under an object: keep contact strength
low (or off for that type) where AO is on, and keep it on Low, where AO does not run. Do not add an SSAO of your own:
it samples depth after other passes (for example after lens distortion), which draws false dark arcs on flat floors,
and it doubles PRISMA's AO.

**Inspect each contribution** at one fixed camera pose: capture with only the sun shadow (AO off, contact strength
0), then add contact shadows, then add `ambientOcclusion`. `view_postfx {quality: low|medium|high}` shows what each
tier gets; `postfx_estimate` gives per-effect cost. `Prisma::stats()` reports passes and effects actually run.

## Effects by tier (WebGL2 included)

PRISMA chooses the tier with `Prisma::defaultQualityFor`: High on desktop, Medium on phones, Low on weak phone GPUs
and software GL (`AIVERSE_POSTFX` overrides for tests). An effect below its minimum tier is skipped, not emulated.
HDR (`postfx.hdr`) needs half-float colour rendering; without it the RGBA8 path is used (`docs/hdr.md`).

| Minimum tier | Effects |
|---|---|
| Low (all devices) | colorGrade, lut, vignette, grain, fade, letterbox, posterize, pixelate, chromaticAberration, lensDistortion, heatHaze |
| Medium | bloom, ambientOcclusion, fxaa, smaa, sharpen, tiltShift, lensFlare, anamorphicStreaks, halation, fsr |
| High | screenSpaceReflections, sunShafts, depthOfField, motionBlur, autoExposure, rayTracedReflections, dlss |

`postfx_catalog` is the source of truth (parameters, ranges, cost class and minimum tier of every effect).

| Feature | WebGL2 | Needs | If unavailable |
|---|---|---|---|
| GI | baked lightmaps and probes load everywhere (`docs/lightbake.md`) | an offline bake | dynamic probe GI / Luma: not verified on WebGL2 |
| Reflections | SSR on High | depth; a smooth floor material | environment specular only; ray-traced reflections need a ray tracing device and report why they are off |
| Exposure | fixed `colorGrade.exposure` everywhere; `autoExposure` on High | HDR for meaningful values above 1 | fixed exposure |
| Bloom | Medium and up | HDR for thresholds above 1 | none |
| Lens effects | distortion on every tier; flare and streaks from Medium | — | — |
| Physical Sky | Medium/High with HDR only (`docs/physical-sky.md`) | HDR | the host's ordinary background |

A request for something not in these tables (for example a custom GI method) is a custom pass: check with
`tools/skills/catalog.py intent "<feature>"` first, then follow the PRISMA ownership rules in `SKILL.md`.
