# Museum walk: fast filter for baked point-light shadows (2026-12-12)

## Change
- `StaticPointShadow::fastFilter` (default false). The light grid packs it as a negative bias in the
  shadow meta texel; `gridVisibility` (GLSL and MSL, `engine/render/LightShaders.h`) then caps the
  receiver filter at the 4x4 tent PCF instead of the 6x6 B-spline PCF with PCSS widening.
- Scene setting `pointShadowFilter: "smooth" | "fast"` (default "smooth"), read by renderbench for
  baked static point shadows. The museum generator (`tools/renderbench/museum_showcase.py`) sets
  "fast". Every other scene is unchanged.
- Test: `tests/render/StaticLightGrid.cpp` checks the sign encoding and that the bias magnitude stays.

## Why
Six atrium lights with an area source radius surround the planter. With PCSS each pixel of soil and
grass ran a 16-texel blocker search plus 36 bilinear taps (4 compares each) per light: up to ~1000
texel reads per pixel. Their shadows are barely visible at the planter.

## Evidence (renderbench walk captures, 1080p, Apple M3 Ultra, GPU p50 ms, grass depth prepass on)

| camera | smooth | fast |
|---|---|---|
| soil 40 mm | 27.6 | 19.9 |
| stand | 15.5 | 13.0 |

Image parity smooth vs fast: FLIP 0.025 at soil 40 mm, 0.001 at stand. With the point shadows fully
off the soil 40 mm camera is 13.7 ms, also with no visible change (FLIP 0.02).

## Not included
- MACRO3 grain soil: still on an experimental branch.

## Next
- MACRO3 grains are expensive mainly at low grazing views (soil 6 cm 14 -> 65 ms with grains).
