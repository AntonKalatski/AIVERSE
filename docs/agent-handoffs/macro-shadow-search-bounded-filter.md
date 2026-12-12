# MACRO close-up sun shadows: filter bounded by the blocker search (4.1.0)

Branch `claude/project-thread-6b4iaz`. Roadmap `render/macro-shadow-artefacts` (target 4.1.0).

## Cause
19d94683bd bounded the PCSS blocker search in `shadowAtSurfaceNear` to six shadow texels (7.4 mm in v-r06, 17 mm in
v-r06-soil-daylight on the MACRO local sun map), but the penumbra filter could still grow to `shadowSoftness` (0.09 m,
about 73 / 32 texels). A pixel whose search missed the caster returned fully lit; its neighbour one texel closer found
the blade and blurred up to 12x wider than the search. The visible edge was therefore the outline of the 16-tap search
pattern around the blade: scalloped steps on blades and stepped patches on the soil.

## Change
`engine/render/Shaders.h` GLSL and MSL: after the PCSS radius clamp, `r = min(r, searchR)`. No scene-specific code.
Rejected first (Metal runs): magnified minimum radius 2.5 / 3.5 texels (only softer steps); magnification for every
receiver (v-r06 almost unchanged, soil-daylight byte-identical). A fixed 3-texel filter removed the steps and showed the cause.

## Evidence (Mac Studio, Apple M3 Ultra, Metal Release, museum renderbench v-r06 / v-r06-soil-daylight, cameras 0-3)
- v-r06 cam 3: scalloped band on the blades becomes a smooth blade shadow; stepped dark soil patches gone, soft blade
  shadows on soil kept. soil-daylight improves the same way, less strongly. Blade-on-blade shadows are darker and
  sharper (the wide faint blur near blades is gone). No new leaks, acne or peter-panning; contact shadows kept.
- GPU ms median before -> after (alternated runs), v-r06 / soil-daylight: c0 71.6->65.2 / 103.2->96.2; c1 82.2->62.0 /
  81.4->80.0; c2 65.3->68.9 / 93.1->89.3; c3 117.8->117.8 / 123.7->120.5 and 114.6->114.2 / 122.2->114.3 (noise).
- `sun_vsm_renderer_casters_metal` and ctest `^macro_` 21/21 PASS on Metal with the fix.
- GLSL: Emscripten 6.0.13 web build + `platform/web/smoke.mjs` (Chromium/SwiftShader, WebGL2 compiles the shader text): PASS.
- Crop sheets, 3x edge zoom, full frames and reports were made on the Mac (folder
  `docs/evidence/soil-artefacts-20261211/magnified-filter/`): 4dc85832.
- NOT RUN: native Vulkan/GL desktop, Android.

## Open
- A faint step may remain on the soil at the top edge of the soil-daylight crop.
- Wide soft penumbras from distant casters are now capped at six texels on fine maps. Wider soft shadows without steps
  need a blocker search that grows with the filter (e.g. rotated search smoothed by TAA): separate change.
