# Anatomy Dismemberment FPS Demo (SPAS-12 + VIVID)

Opt-in interactive 3D first-person demo exercising `AIVERSE::lib_anatomy_damage` inside a Soldier-of-Fortune style industrial tactical yard built on AIVERSE's native subsystems.

## Native AIVERSE Technologies Used
- **VIVID Digital Humans (Real `VividActors` + Procedural Fallback):** Automatically detects and loads rigged CC0 `VividActors` (built via `tools/vivid-dna-import/build_head_library.py --actors`, or any custom glTF/GLB via `--vivid-actor <path>`) with native VIVID portrait shader graphs (`applyHumanFaceShape`, `applyHumanAppearance`, `addHumanHairFringes`, `MorphBinding` 31-channel facial morphs) and 14-zone skinned mesh slicing (`ModelDraw::nodeMask`) for seamless, zero-stretch limb dismemberment and realistic detached 3D limbs. Falls back automatically to `vivid::generateHumanFigure` (High PBR + draped groom hair cards + `FaceController`) when no external `VividActors/` directory is present.
- **Real CMU BVH Mocap & 20-Bone Articulated Trauma (`VividEnemyActor.h`):** Automatically loads optional MotionBuilder BVH clips from `mocap/` next to the executable (or `--mocap-dir <dir>`) and retargets them onto `VividActors` via `vivid::humanMocapWalk` + `render::BvhWalkStanceLock` (two-bone IK foot planting with ground speed matched to stride velocity). Adds full 20-bone directional hit-stagger, one-leg hop-and-grab stump agony, gravity-eased back collapse, and relaxed death poses.
- **External PBR SPAS-12 Viewmodel (`SpasWeaponView.h`):** Automatically loads `models/spas12.glb` next to the executable (or `--weapon-model <path>`) with automatic barrel orientation along `-Z`, measured muzzle-flash alignment, recoil kick, and pump-rack twist; falls back cleanly to a procedural SPAS-12 mesh when absent.
- **Character-Matched Textured Sub-Chunks & Sculpted PBR Gore (`GoreAssetBuilder.h`):** Clean dismemberment spawns persistent physical 3D pieces sliced directly from the detached VIVID model nodes; shredding a severed limb on the floor or gibbing a torso splits each anatomy zone into 3 character-matched textured sub-chunks (`pieceKind == 3`, carrying that character's real clothing and skin textures) paired with procedural PBR-textured (albedo + normal + metallicRoughness) organic torn meat, snapped marrow-cored bones, curved exposed ribs, and ragged blood splatter pools.
- **Tactical Yard Level (`SofArenaLevel.h`):** Procedural PBR buildings (`RuntimeBuildingGenerator` + `runtimeTexturedBuildingModel`), botanical trees (`TerraWeaveArbor` `makeArborModel` with building clearance), HDR atmospheric sky & volumetric clouds (`Prisma` + `PhysicalSky` in Daylight, Golden Dusk, and Night Floodlights), shipping containers, concrete cover barriers, crates, floodlight poles, and solid ray/body collisions.
- **Procedural 3D Audio (`SpasAudioSystem.h`):** Self-contained 44.1 kHz PCM synthesis on `aiverse::audio::AudioEngine` with 3D spatial positioning and courtyard reverb (buckshot, slug, pump rack, reload, flesh/armor hits, bone crack, dismemberment, limb thuds, grenade blast, footsteps).
- **Canonical Input (`SpasInputController.h`):** All gameplay and click-to-engage controls route through `InputFlow`. Starts with a free cursor and on-screen control menu (never locks the mouse in `init()`).

## Two Live 14-Zone Profiles (`Tab`)
- `examples/libraries/mechanics/anatomy/humanoid_sof.json` — *Soldier of Fortune* single-layer zonal dismemberment.
- `examples/libraries/mechanics/anatomy/humanoid_flesh.json` — *Dead Island 2 FLESH* multi-layer (`Armor -> Skin -> Flesh -> Bone`) tearing, fractures, and dismemberment.
- Both presets (plus building styles and UI font) are staged next to the executable at build time, with embedded C++ fallbacks so direct double-click launch works from any folder.

## Build (external `$BUILD_ROOT`)
```sh
cmake -S . -B $BUILD_ROOT/anatomy-fps -DAIVERSE_BUILD_ANATOMY_FPS_DEMO=ON
cmake --build $BUILD_ROOT/anatomy-fps --config Release --target aiverse_demo_anatomy_fps_spas
```

## Controls (`InputFlow`)
- **Click 3D Viewport** or **"Play / Lock Mouse"** button — Capture mouse and shoot
- `Esc` — Unlock cursor & use the on-screen Demo Control Menu
- `WASD` — Move
- `Mouse` — Aim
- `LMB` — SPAS-12 Buckshot (pellet spread + point-blank overkill gib blast)
- `RMB` — SPAS-12 Heavy Slug (surgical limb severing + through-penetration)
- `R` — Reload 8-shell tube
- `G` — Throw Frag Grenade (radial `resolveBlastHits` blast test)
- `Tab` — Toggle *Soldier of Fortune* / *Dead Island 2 FLESH* profiles
- `F5` — Spawn +1 VIVID enemy (starts with 1 target)
- `F6` — Reset to 1 fresh VIVID enemy (keeps severed pieces)
- `F7` — Clear severed limbs, gibs, and blood pools
- `T` — Toggle Slow-Motion (0.25x / 1.0x)
- `H` — Toggle 3D anatomy hitbox wireframe overlay
