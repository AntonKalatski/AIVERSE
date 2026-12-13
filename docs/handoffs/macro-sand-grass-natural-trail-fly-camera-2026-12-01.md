# MACRO Sand & Grass — natural trail and free flight (2026-12-01)

Branch: demo/macro-sand-grass-20261201. Previous integrated stage: 5af94872417651db88bcb230d3ed8ec84b076c4a. New source and README checkpoint: 93bacff577a85c7e30bc948db2f2c0de38ee0cc6.

User reported that the earlier native screenshot looked like a cut-off test slab rather than the reference and requested WASD/mouse flight and reference-like trail dimensions/direction. The prior reference description specified a nominal 1.2 m path with 4 m macro inspection length. Exact reference image framing could not be recovered; the new overview deliberately leads near-left to distant-right, following a gentle bend.

## Implementation
- MacroFlyCamera.h: presentation-only shared LENS CameraLook; click captures mouse, WASD translates in the view basis, Q/E and Ctrl/Space vertical, Shift boost, Alt precision, wheel and +/- flight speed from 0.1 mm/s to 12 m/s. Home/PageUp/PageDown preserve authored presets; Esc releases pointer then exits. Focus loss and teardown clear input. No collision, ECS or game-specific dependency.
- Bench.h/main.cpp: use the new camera for submission, streaming and GI attention; reset temporal history on preset cuts. The recipe-local 3 m radius shadow volume follows inspection position with hysteresis and quantized anchor, preserving local map resolution despite the extended landscape.
- macro_sand_grass.py: 46 m longitudinal extent, 64 m meadow width, original 4 m dense detail zone, 1.2 m nominal sand width, 17 cm feather each side. Smooth path curve, exact shared strip boundaries, low crest and distant meadow. Broader/lower tufts, deterministic bounded wind nodes (at most 42,001), wide leaves use 7 mm x 16 mm metric charts. Base soil has texture maps; sand's repeated chart contains only fine aggregate noise, broad variation is world-space vertex tint. No per-grain mesh. Daylight sun, reduced haze and neutral grading.
- verify_macro_sand_grass.py: width and measured screen direction gate, core-density/overhang cap, per-leaf metric checks and ground color checks (distinguish tint from packed WindRig node IDs), prior native capture gates preserved.
- run.command: reuses existing BUILD_VOLUME macro-python virtual environment when present, no reclone.
- README updated with actual free flight controls and scene dimensions.

## Verification
Performed independent numerical sanity check using the exact new trail formula and overview eye/target: authored section widths 1.09264–1.30269 m; normalized view-horizontal coordinate at z=.7 is -0.092926, at z=-4 is +0.103057. Randomized CPU geometry check of 2,000 leaves for each segment count (5,8,32), including float32 round-trip of UV/position, gave max metric residual 0.01225 / 0.01325 / 0.01302, below .02. These are isolated numerical checks, NOT a run of the committed generator or native C++ suite.

Remaining: run assets then Metal review and paired captures on Mac; inspect real vegetation density, terrain edge framing, grain appearance, sky color, shader admission and shadow stability; profile the denser geometry and GI convergence. Distant landscape remains finite and LumaWeave probes remain confined to core. Prior restrictions on MACRO, SSS, wind, MRT/reflections/temporal replay still apply. New native build, renderer output and performance are unverified. Main unchanged.

## Mac command
```bash
cd "$HOME"
K="$BUILD_VOLUME"
[ -d "$K" ] || K="$BUILD_VOLUME"
cd "$K/AIVERSE-macro-sand-grass"
git fetch origin demo/macro-sand-grass-20261201
git checkout --detach FETCH_HEAD
bash demos/macro-sand-grass/run.command review
```
For paired captures use stills instead of review. All generated files and build output remain on BUILD_VOLUME.
