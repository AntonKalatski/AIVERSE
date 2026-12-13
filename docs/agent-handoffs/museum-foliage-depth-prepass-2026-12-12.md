# Museum walk: foliage depth prepass (2026-12-12)

## Change
- `Renderer3D::setFoliageDepthPrepass(bool)` (default off). When on, the main view first replays
  opaque two-sided or thin-subsurface model items (the grass) depth-only, with a small positive
  depth bias, then draws all models as before. The expensive grass shading (thin subsurface with
  local lights, two-sided) then runs about once per covered pixel instead of once per overlapping
  blade.
- Scene opt-in: `modelOptimization.depthPrepass: true`, read by renderbench. The museum generator
  (`tools/renderbench/museum_macro.py`) sets it for the museum walk. Every other scene is unchanged.
- `AIVERSE_DEPTH_PREPASS=0|1` overrides the scene for A/B measurement.
- The depth-only replay uses the same model pipelines (same vertex path, wind included) with colour
  writes off, so it works inside the SSR/AO G-buffer MRT pass as well. It skips MACRO checked tiles,
  particle pairs, masked and blended items, and GPU model timing samples.

## Evidence (renderbench walk captures, 1080p, Apple M3 Ultra, GPU p50 ms, museum recipe)

| camera | off | on |
|---|---|---|
| grass 325 | 89.2 | 17.3 |
| grass 90 | 65.9 | 12.2 |
| soil 30 cm | 52.1 | 14.7 |
| soil 40 mm | 41.0 | 27.6 |
| soil 6 cm | 31.4 | 32.9 |
| stand | 19.7 | 15.5 |

Image parity on vs off: FLIP 0.019 at soil 40 mm, 0.121 at grass 325 (blade-edge temporal noise;
no visible difference side by side).

Root cause found by ablation before the change: removing the grass dropped grass 325 from 91 to
15 ms; single-sided grass 46 ms, grass without subsurface 65 ms, while camera triangles were only
2.2 M. The cost was fragment shading times overdraw.

## Not included
- MACRO3 grain soil and the conservative MACRO depth output: still on an experimental branch.
- Galaxy A05s budget: not measured yet.

## Next
- Soil close cameras (40 mm, 6 cm) remain at ~28–33 ms: the soil shading itself.
