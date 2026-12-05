# Anatomy Dismemberment FPS Demo (SPAS-12 + VIVID)

Opt-in interactive 3D first-person demo exercising `AIVERSE::lib_anatomy_damage` against AIVERSE's native 3D VIVID human figures (`vivid::generateHumanFigure`) with canonical `InputFlow` controls.

## Features
- **SPAS-12 shotgun**: Buckshot spread (`LMB`) with close-range overkill gib shockwave and high-penetration Slug (`RMB`) using `AnatomyHitResolver::resolveRayHits` / `resolveBlastHits`.
- **Two live JSON profiles (`Tab`):**
  - `examples/libraries/mechanics/anatomy/humanoid_sof.json` (single-layer zonal dismemberment).
  - `examples/libraries/mechanics/anatomy/humanoid_flesh.json` (multi-layer `Armor -> Skin -> Flesh -> Bone` tearing, fractures and dismemberment).
- **Native VIVID 3D characters:** detached joints hide cleanly on `render::Model`, bloody stump caps appear on parent joints, detached limbs/gibs fly with deterministic impulses, and leg loss transitions enemies to crawling.

## Build (external `$BUILD_ROOT`)
```sh
cmake -S . -B $BUILD_ROOT/anatomy-fps -DAIVERSE_BUILD_ANATOMY_FPS_DEMO=ON
cmake --build $BUILD_ROOT/anatomy-fps --config Release --target aiverse_demo_anatomy_fps_spas
```

## Controls (`InputFlow`)
- `WASD` — Move
- `Mouse` — Look
- `LMB` — SPAS-12 Buckshot (pellet spread + point-blank gib blast)
- `RMB` — SPAS-12 Heavy Slug (surgical limb severing + through-penetration)
- `R` — Reload 8-shell tube
- `Tab` — Switch between *Soldier of Fortune* and *Dead Island 2 FLESH* profiles
- `F5` — Respawn enemy wave
- `Esc` — Toggle mouse lock / pause
