# Museum walk look v6 (balanced preset) — 2026-12-12

Branch: `fix/museum-look-v6`, stage commit `92ace026a8` (one file: `tools/renderbench/museum_macro.py`,
`performance_scene`). Builds on `museum-soil-quality-2026-12-11.md`.

## Change
- Planter-local sun map `macroShadowMinRadius` 0.5 -> 1.5 m: blade shadows on the soil get a visible
  penumbra instead of a razor-hard black edge at a crouching eye.
- Planter interior volume `fill` 8 -> 16 (the maximum): the shade under the grass is no longer black.
- Low-camera PRISMA volume: auto exposure compensation -1.0 -> -0.5 EV.
- Balanced preset only: screen-space AO intensity -> 0.3, colour grade saturation -> 0.92 (the film grade
  turned the lit blades neon green at walk exposure).

## Evidence (Mac Studio, Apple M3 Ultra, renderbench walk captures, 1920x1080)
- Look sheet v5 / v6 / v6+MACRO / film / sand: hodge `claude/project-thread-mhdqv0`, `aiverse/sheet-v6.jpg`.
- GPU p50 v6 vs v5 (ms), cameras grass325 / grass90 / soil 40 mm / soil 6 cm / standing / soil 30 cm:
  104.9 / 103.8, 77.2 / 73.0, 53.9 / 48.3, 40.2 / 38.8, 22.8 / 21.6, 61.8 / 49.5 (run-to-run noise
  on these cameras is up to ~10 ms; a back-to-back rerun of v6 at the 40 mm / 30 cm cameras gave
  48.7 / 50.2 ms).
- Merged-tree Mac quick gate: see the squash commit / next section.

## Not included
- Larger crumb geometry (v7, `museum_soil.py` crumb parameters): the owner kept v6 only.
- MACRO height relief under SSR/G-buffer (`fix/macro-ssr-gbuffer`): +40..48 ms for little visible gain.

## Next
- The flat look of the soil at the 40 mm walk camera is a camera-distance effect (the reference film
  shot uses a 13 mm eye), not a material setting.
