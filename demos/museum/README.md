# AIVERSE museum — walkable engine demo

A round concrete atrium open to the sky through an oculus. A spiral ramp with a glass railing
climbs 2.5 turns (11.25 m) along the wall; one themed hall branches off it every half turn, and a
sign beside every door says what the hall shows. In the middle stands a TerraWeave oak on a bed of
TerraWeave meadow grass, lit by the sun through the oculus with volumetric shafts.

| Where | Height | What it shows |
|---|---|---|
| Atrium | 0 m | volumetric light, TerraWeave Arbor oak and meadow grass, dynamic GI, physical sky |
| Hall 1 | 0 m | PBR materials: chrome, gold, brushed copper, lacquer, ceramic, walnut, steel, glass, emissive |
| Hall 2 | 2.25 m | coloured point lights with baked shadows, neon strips |
| Hall 3 | 4.5 m | dynamic GI: Cornell box, colour bleeding from the red and green walls |
| Hall 4 | 6.75 m | glass and reflections: tinted glass on a mirror floor (SSR), a true planar mirror on the back wall, chrome |
| Hall 5 | 9 m | STRATA virtual geometry: three sculptures, 1.4 M triangles (GeometryScene, STRATA on); 38 m LOD gallery behind them |
| Hall 6 | 1.125 m | animation area (12 x 12 m): VIVID digital humans — four portrait busts (skin, eyes, hair, idle face and expressions) and two walking figures (MotionWeave walk, IK feet, clip blending); a 30 m shooting range lane with firing line and backstop |
| Light corridor | 0 m | 1000 moving coloured lights (Luma Exact: every light evaluated per pixel, no sampling noise), 16 of them cast ray-traced shadows of the pillars; behind hall 1's back wall, 48 m long |
| Dark room | 0 m | eye adaptation (auto exposure): dog-leg corridor off the atrium, dim exhibits, star ceiling |
| Terrace | 11.25 m | view down into the atrium; a stair continues to the roof |
| Roof | 15.4 m | roof deck with parapets around the drum and the oculus, sky, landscape to the horizon |

Architecture: a 0.4 m thick drum with clean door reveals, a flat landing in front of every door,
cast-concrete panels in three styles (regular cone tie holes, plugged ties, domed chrome studs),
linear LED slots, a light line under the handrail. Wear is local: scuff decals at thresholds,
benches and the stair, a walking line up the ramp; the floor itself is clean polished concrete.
Outside: a paved plaza and meadow hills to the horizon with distance haze. A light switch sits
beside every room entrance (data in `walk.switches` for walk mode).

Room content can be added without editing the generator: `tools/renderbench/museum_rooms/<id>.py`
with `build(hall, ctx)` (see `museum_rooms/__init__.py`); room frames are published in
`scene.json` `museum.halls[]`. `python3 tools/renderbench/museum_check.py <scene>` checks the
geometry (degenerate and coplanar overlapping surfaces, walk steps/headroom, oculus seam).
`run.command` regenerates the scene when the generator is newer than `scene/scene.json`.

## Walk

Double-click `run.command` (macOS, Metal). The first run configures a build with
`-DAIVERSE_BUILD_RENDERBENCH=ON -DAIVERSE_ENABLE_PHYSICS=ON`, builds `aiverse_renderbench` and
`aiverse_terraweave_vegetation`, exports the tree and grass, opens the museum and streams the STRATA hierarchy as you approach it. Use `stills` for screenshots or
`prepare` to warm the caches before a presentation.

Loading: the window opens on the engine loading screen from its first frame — the AIVERSE logo on a
dark background, the title, the stage of the real loading work (scene, exhibits, shadows, lighting,
light grid, halls, textures, then streaming the halls, the VIVID characters and the shaders) and a thin
progress bar that follows it. Heavy steps run on worker threads or a slice per frame, so the window keeps
presenting; the last step renders the hall behind the screen until no shader is compiled any more, then
the logo fades out over 0.8 s into the first walking frames. It is the engine's shared screen
(`engine/splash`, `splash::Boot`, the same as packaged games; `apps/renderbench/BenchSplash.h`):
`scene.json` `walk.splash` changes or replaces it (game.json `"splash"` format, `false` = none),
`walk.title` sets the subtitle. `--splash full|loading|off` (or `AIVERSE_SPLASH`) overrides; `--capture`
and the walk autopilot only wait for loading, and stills, tours, sequences and video never show it.
`--splash-frames DIR` saves the frames of the screen and its fade (PPM, <= 960 px wide).

Controls: click the window to capture the mouse · WASD walk · Shift run · Space jump ·
F fly (E / Q up and down, F again to land) · G streaming overlay · Esc releases the mouse, Esc again quits.

Time of day: the bar at the bottom of the window has four buttons, **Утро · Morning**, **День · Day**,
**Вечер · Evening**, **Ночь · Night**, also on keys **1 2 3 4** (keys work while the mouse is captured;
release the mouse with Esc to click the buttons — a click on the bar never starts mouse look). A switch
blends in 1.5 s: sun direction, colour and intensity, sky/ground ambient, physical sky (it follows the
sun; sun radiance and cloud coverage per preset), volumetric shafts (density and tint) and the dynamic
GI sun/sky (re-traced after each switch, the light builds up again over a few seconds). At night a
moon-level light from above remains; the LED slots, point lights and emissive materials
(`nightGlow`) light the halls. Presets are data: `demos/museum/time-of-day.json`, referenced from
`scene.json` `walk.timeOfDay` (`run.command` adds the reference; an inline object works too).

Light switches: a switch plate beside every hall entrance. Look at it from up to 1.5 m (a dot marks
the centre of the view while the mouse is captured) and the hint **E — свет** appears; **E** or a
left click toggles it (in fly mode only the click, E flies up). The rocker flips, the room's point
lights fade off/on in 0.3 s and its LED strips dim with them. Point lights stay in the static light
grid with their baked shadows: only their radiance records are rewritten and re-uploaded
(`StaticLightGrid::setLightScale`, `LightSystem::updateStaticLightGrid`). Dynamic GI re-traces the
room's bounce after each toggle. Data: `scene.json` `walk.switches` (written by the generator).

Tree life cycle (bottom bar, `apps/renderbench/WalkTree.h`): T plays the oak's growth from a
sprout through maturity, old age and death to a standing snag; `[` / `]` jump between stages;
with the mouse released (Esc) the bar's stage buttons and age slider work. 28 age steps are
generated by the engine (Arbor growth/canopy/deadwood) and uploaded once at start. The trunk
and limbs thicker than 4 cm collide (capsules along the visible wood, rebuilt per step).

Modes (`./run.command <mode>` or a `.mode` file): `walk`, `stills`, `tour`, `walktest`
(autopilot up the ramp into hall 2, reports the final position), `diag` (16-frame temporal noise).

Museum film tours use `"continuousMotion": true` in the tour JSON. The default 1.4 m dolly takes ten seconds. Keep the camera
moving through each exhibit and macro close-up. Connected segments share velocity
at matching poses, and each cut starts with its own camera velocity. The site loop
uses consecutive frames from a single atrium take at its closing and opening cut.

Mac walks default to balanced. The nine near tiles use 129×129 vertices each,
falling to 33×33 at 105 projected pixels. Both interactive presets keep
MACRO 3 grains and the curved, translucent grass mesh with mapped normals
and MACRO 1 pigment. They skip blade height tracing and omit unused
generation buffers. Offline video keeps full blade relief and a 129×129 bed with raised aggregates. Set
`AIVERSE_MUSEUM_MACRO=full` to compare it during a walk. For a faster run use
`AIVERSE_MUSEUM_MACRO=performance bash demos/museum/run.command walk`.
In both walk presets the highest grass mesh is limited to nearby patches
(0.4 m from patch bounds). Shadows can use a separate mesh tier. The
12M rigid hero triangle budget also applies to other eligible models.
Balanced preserves the scene shadow cadence. Performance refreshes the far sun cascade every eighth frame and uses PRISMA
temporal reconstruction at half width and height. It ranks whole ribbons
against the tilt-shift focus band with hysteresis, drawing up to three
rolled blades across the scene. Other blades retain the sheath or a lower
LOD. The per-frame `focusedRibbons` counter records the selection. Both
meshes remain resident. The selection saves drawing work, not upload memory. Alternate descriptors
share the original buffers and images. Rebuild them for an existing scene
with `python3 tools/renderbench/museum_macro.py scene.json --performance`.

For the continuous descent to one blade, run
`python3 tools/renderbench/museum_macro.py capture.json tour.json` on the
prepared macro capture recipe. Use the sibling `capture-descent.json` for
this shot only. It places the grouped relief at the final focus point in
whole 40 mm chart repeats and sets a 2.5 mm near plane. The film keeps the
three material tiers and mesh LODs. The walk still follows the eye anywhere
in the bed. The camera finishes 4.5 mm above the substrate.
The grouped grid keeps its altitude fade with `fixedOrigin` enabled. At
the outer limit the relief starts below the receiving surface so the
whole chart cannot show through from above. The shot uses a 4096 shadow
map locked to the final focus target with a 0.65 m radius with a 12 mm maximum penumbra. Render at
2560×1440 with temporal resolve and SMAA, then use FFmpeg
`scale=1280:720:flags=area` for the film.

## Shooting range (hall 6)

The lane behind the firing-line counter of hall 6 (u 12..42) is a working range. Three weapons lie on
rubber mats on the counter: the Springfield XD sub-compact (first-person arms rig), a T77 and an AKM
(display only). At the counter: **E** picks up the pistol (E again puts it back; walking away from
the counter returns it), **left click** fires, **R** reloads (10-round magazine, 60 in reserve).
Six steel plates at 20, 28 and 36 m react to where they are hit: the upper face knocks a plate down
(it stands up again after 3 s), an outer edge spins it on its post, a low hit makes it wobble. Holes
stay on the plates and the backstop, sparks and dust fly, the scoreboard over the lane counts
score, hits, shots and rounds left.

- Logic: shared ECS library `engine/mechanics/EcsReactiveTargets.h` (`ecs-reactive-targets`, skill
  `aiverse-ecs-reactive-targets`) over the shared hitscan resolution, ammo/reload and cadence
  components, in a 60 Hz `Simulation`; host `apps/renderbench/WalkRange.h` (one `WalkHost::interact`
  hook). Shots fire only with the pistol in hand inside the firing zone: the rest of the museum stays
  a walk. Walls and the backstop stop shots through the Box3D walk collision.
- Presentation: `render::Animator` plays the GLB's idle/walk/fire/reload clips; SpectraFX
  `ParticleSystem` muzzle flash, sparks and dust; `render::ImpactMarkBuffer` holes; procedural synth
  sounds through the engine `AudioEngine`; camera-attached crosshair and hit marker (red: knock-down).
- Content: `tools/renderbench/museum_rooms/range.py` (posts, mats, key plaque, scoreboard frame,
  credits sign, one light; data in `scene.json museum.halls[range].data.range`).
- Weapon models are third-party, CC BY 4.0, not in this repository: put
  `fps_pistol_animations.glb`, `t77_handgun.glb` and `akm.glb` into `demos/museum/assets-incoming/`
  (gitignored; package draft and full attribution in `packages/museum-range-weapons/`). A missing
  file only disables that weapon (stderr says which).

Credits: "FPS pistol animations" by Cransh (arms "FP Arms" by bumstrum, pistol "Springfield Armory XD
Mod.2 Sub-Compact" by raimeiyonke), "T77 Handgun" by 4d_Bob, "AKM" by suspensy — all CC BY 4.0,
sketchfab.com.

## How it is built

- `tools/renderbench/museum_showcase.py` writes everything procedural, with `museum_arch.py`
  (architecture on one shared angle grid: watertight, smooth normals) and `museum_textures.py`:
  architecture (`museum.gltf`, ~38 k triangles: collision mesh and shadow casters), high-poly props,
  glass and wear decals (`detail.gltf`), plaza and hills (`landscape.gltf`),
  STRATA sculptures (`strata/*.gltf` + `strata.json`), signs (text in Inter from `third_party/fonts`),
  PBR textures with wear, the renderbench recipe, a camera tour, the TerraWeave ground snapshot.
- `run.command` exports `aiverse_terraweave_vegetation --catalog botanical` (oak scaled 0.58 to fit
  inside the ramp, nine meadow grass patches) and puts them into `scene.json`.
- renderbench gained `--walk` (`apps/renderbench/WalkHost.h`): the engine's kinematic capsule
  `physics::stepCharacter` on a static Box3D mesh of the opaque architecture plus
  `render::CameraLook`; the window renders at the display's real pixel size. Recipes also accept
  `"geometryScene"` (GeometryScene with STRATA/HLOD) and per-model `"scale"`.
- The mirror on the back wall of hall 4 is the engine's planar mirror (recipe `"planarMirrors"`,
  `engine/render/PlanarMirror.h`): the hall is drawn once more from the camera reflected in the
  mirror plane (clipped at the plane) into a 3/4-resolution target, only while the mirror is in view
  and within 16 m; otherwise the polished panel behind it shows. Camera 8 `Hall4-Mirror` looks at it.
- Every hall, the dark room and the atrium have a local reflection probe (recipe `"reflectionProbes"`,
  `engine/render/ReflectionProbes.h`): box = the room, captured 2.5 m inside the door at 1.8 m a few
  frames after load and again after a time-of-day change. Where SSR misses (looking down at a
  floor: its reflected rays leave the top of the screen) glossy floors and metals reflect the box-
  projected hall instead of the sky hemisphere. `AIVERSE_REFLECTION_PROBES=0` switches them off.
  `run.command` regenerates the scene when the generator is newer than `scene/scene.json`.
- Lighting: point lights in the static light grid with baked cube shadows (≤ 32 lights) instead of
  Luma. Luma's screen-space light buffer is capped at 32–64 k pixels (1/8 of 1080p), which looked
  pixelated and shimmered while moving; the grid is per-pixel at full resolution.
- Light corridor (behind hall 1's back wall, camera `Corridor-Lights`, switch left of its door):
  1000 moving Luma sources from recipe `"movingLights"` (`engine/render/LumaLightChoreography.h`,
  data in `tools/renderbench/museum_rooms/corridor.py`), shaded with Luma `quality:"exact"` —
  full resolution, every light of a cluster evaluated, no light sampling, no temporal history, so
  nothing flickers — composed over the museum's static grid (`compose:"staticGrid"`; the 32 grid
  lights are unchanged). Only the corridor's triangles cast Luma shadows (`region`). Metal/Vulkan;
  on GL the corridor shows the light glows only. Lights follow the frame clock (`--video` fixed steps).

## Content streaming

The halls are not loaded at start. Each hall is a streaming cell (`"streaming"` in `scene.json`,
written by the generator): its high-poly detail (`detail_<hall>.gltf` with its textures) and, in
hall 5, the whole STRATA GeometryScene are decoded on a worker when the visitor comes within
26 m (30 m for STRATA) of the hall, published on the render thread, and freed (after the GPU
finished with them) beyond 34 m (38 m). A hall is seen only through its door, so from behind the
door's plane (another hall above or below) it counts as invisible and is released. Movement is
predicted 1.5 s ahead. While walking the content is resident before the door comes into view; in
fly mode (F) fly up out of the oculus or behind a hall to watch halls go and come back.

G shows a beacon above every door (grey unloaded, amber loading, green resident, red failed), the
per-hall state and megabytes in the window title, and prints a table to the terminal. The run
report (`walk` / `walktest` JSON) has `streaming`: per-hall state, loads, load times, resident
and peak bytes, frames in which a non-resident hall was inside the view frustum (walking must
be 0), and every event. `AIVERSE_STREAMING=off` loads everything at start (A/B).

Not streamed: the architecture (`museum.gltf`, incl. hall props such as plinths and the Cornell
box): it is the collision mesh and the input of the baked point shadows, light grid and dynamic GI.

## Windows test build

`.github/workflows/museum-windows.yml` (push to `museum/windows-*` or run it by hand) produces the
artifact `AIVERSE-Museum-win64`: `aiverse_renderbench.exe` (MSVC, x64, MSVC runtime DLLs next to it),
the generated scene with the TerraWeave tree and grass, offline autoLOD chains and the STRATA cook,
`Run Museum.bat` (walk), `Video Tour.bat` (camera tour) and a README. The scene is generated on an
ubuntu runner (CPU only); the exe and the STRATA cook are built on windows-2022
(`tools/renderbench/museum_package.py` assembles the folder). On Windows renderbench starts on Vulkan
(`--gfx gl|vulkan`, `AIVERSE_GFX` wins) and falls back to OpenGL when there is no Vulkan driver; the
log line `[renderbench] graphics backend: ...` names the device. Third-party content (MetaHumans,
CMU mocap, Sketchfab weapons) is never fetched there: the procedural fallbacks are used.

## Verified

Mac Studio M3 Ultra, Metal, `--profile full`: eight stills complete; frozen-camera temporal noise
0.61 (hall 1) and 1.52 (atrium, mostly foliage) mean RGB8 difference between frames; the autopilot
walked from the spawn around the sign and planter, up the ramp and into hall 2 (feet at 2.245 m,
22 of 23 waypoints; the last one is behind a pillar, which correctly blocked it).

## Limits

- Collision covers the opaque architecture, the oak's trunk and limbs; props, glass panels and
  STRATA sculptures can be walked through (the railing kerb and handrail are solid).
- Dynamic GI runs on the CPU backend (the GPU path fails on publication here).
- Glass is alpha-blended (no refraction). Point-light shadows are baked cube maps (128 px; 256 for the
  central atrium light, 192 in halls 2 and 3, 160 for the ramp uplights: `pointLights[].shadowResolution`),
  filtered with a seam-continued tent PCF and a normal offset.
- The atrium shell, hall walls and ceilings use two-sided materials so they cast the sun shadow (the sun
  shadow pass culls back faces); the sun enters only through the oculus. STRATA sculptures are not in the
  baked point-shadow geometry, so they cast no point-light shadows.
- The planar mirror does not show the PRISMA sky, particles or terrain/custom renderers (none in hall 4);
  one mirror is rendered per frame.
- The museum combines the baked light grid with LUMA lighting for authored fixtures.
- Windows/Vulkan builds in CI (no GPU there) but has not been run on hardware yet; the iPhone build and touch controls are described below.

### iPhone (Metal)

Use a portable generated scene with a relative walk font, audio, models and a cooked STRATA gallery. The `museum-scene` artifact from the museum Windows workflow contains the portable scene before STRATA cooking. Run the host tool `aiverse_strata_cook --project <scene-directory> --scene strata.json` before bundling it.

Configure the repository on a Mac with Xcode. Set `SCENE` to the prepared content directory, `BUILD` to a directory on BUILD_VOLUME and `TEAM` to the signing team for your device.

```sh
cmake -S . -B "$BUILD" -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DAIVERSE_BUILD_RENDERBENCH=ON -DAIVERSE_ENABLE_PHYSICS=ON -DAIVERSE_BUILD_CLIENT=OFF \
  -DAIVERSE_CONTENT_DIR="$SCENE" -DAIVERSE_GAME_EXECUTABLE=Museum -DAIVERSE_GAME_NAME=Museum \
  -DAIVERSE_GAME_ID=com.aiverse.museum -DAIVERSE_APPLE_TEAM_ID="$TEAM"
xcodebuild -project "$BUILD/AIVERSE.xcodeproj" -target aiverse_renderbench -configuration Release \
  -sdk iphoneos -allowProvisioningUpdates
xcrun devicectl device install app --device "$DEVICE" "$BUILD/Release-iphoneos/Museum.app"
xcrun devicectl device process launch --device "$DEVICE" com.aiverse.museum
```

Hold and drag on the left to walk. Drag on the right to look around. The Graphics bar switches shadows, material shading and post-processing between Low, Medium and High during the walk. The iPhone remembers the selected tier. Tap Morning, Day, Evening or Night on the second row to change the sunlight and sky during the walk.

The mobile scene uses the authored procedural figures, a smaller terrain and GI budget, and delays exterior GPU uploads while inside. It draws at one quarter of the screen’s native pixel dimensions. High enables temporal resolve, ambient occlusion and screen-space reflections. High also enables bloom. The daytime sun reaches the atrium tree through the roof opening. For a device frame trace, set AIVERSE_FRAME_TRACE to a filename and retrieve it from the application’s tmp directory.

### Museum surface detail

The scene preparation step binds native MACRO to the oak bark, the grass blades,
the planter soil, and the outdoor meadow. The renderer selects detail by
projected size. The authored oak has a curved, textured blade at each native
petiole. All three oak blade variants share a tapering central rib, six
pairs of curved laterals and smaller forks joining the fine vein network.
The relief has a faint pigment tint. Optical thickness retains stronger contrast under backlighting.
The silhouette stays fixed while projected texel footprint fades
height relief into the filtered base maps. Growth animation uses the sprig atlas.
Run `python3 tools/renderbench/museum_grass.py` to rebuild the five 512²
blade maps. Each TerraWeave blade carries one central vein, uneven secondary veins and thinner translucent margins. The generator staggers 72 files of epidermal cells with varying lengths
and pigment along the curved centreline. The 16 mm repeat uses a whole number
of cells per file. Normals use the signed, quantized height sampled by MACRO
(±40 µm), including the periodic boundary. The dry roughness map is used
at full strength. Scene preparation bends neighbouring blades together, keeps
their horizontal root positions and derives normals from the ribbon winding
for thin transmission. Above 2400 projected pixels per patch, the MACRO mesh rounds both blade edges
with a quadratic spline. Each cross section shares a central vertex at U=0.5,
so the fibres follow the taper symmetrically. Eight narrow strips follow the veins across the taper. A cubic transition smooths the lower rings as the bottom 12 mm fold around
the vein. Contact shading fades out within 8 mm of the soil. The three previous meshes stay
in the distance chain. Across the nine patches the new highest tier contains
11,583,624 triangles, compared with 367,632 in the next tier.
A pair of buried vertices extends each sheath 2–5 mm
below the bed. The blade widens above the ground at a varying height. This reduces intersections without a runtime collision pass. Run `python3 tools/renderbench/museum_soil.py`
from the source root to rebuild the planter surface. Its 4.3 m radius disc
uses a filtered 64×64 normal and height pair derived from the same 40 mm
chart as the 512×512 transition ring. This keeps displacement visible for
pixel footprints larger than a fine height texel. The recipe's `detailGrid` uses the
model translation as the lattice origin. Within 20 cm of soil level, up to
nine 40 mm tiles around the eye supply MACRO 3 grains. Their grouped model
includes a MACRO 2 height field whose relief tapers radially into the height-mapped
bed between radii of 86 and 216 mm. The full group moves by whole UV repeats. Each film tile has a
129×129 near grid plus 1,850 embedded crumbs, a 129×129 middle grid and a 33×33 distant mesh with
matching boundaries. The generator places irregular chips on the same height
field used for normal, albedo and occlusion maps. Five buried rim vertices,
five shoulder vertices and one crown per chip keep each near tile at 36,991
vertices. Middle and distant tiles omit the chips. Vertical relief grows smoothly from 20 to 8 cm above the bed. The 512×512 maps hold the substrate. MACRO 3 intersects the
procedural grain shapes in the shader and computes hit depth, surface normal,
pigment and micro-shadows without storing one mesh per grain. On dense dark
sediment the close shader also samples the same pigment and slope textures at
5× and 13× frequency. Integer chart rotations preserve tile boundaries.
The detail fades as the projected footprint grows. Specular highlights are limited
by a dry roughness floor of 0.96 in the base map. Dense analytic grains
span 75–218 micrometres with at most 55 micrometres of height.
The native oak groups leaves in 55 cm cells. The 105-station mesh fades
to 24 stations around 40 cm from the group bounds. Projected size can select
the cheaper mesh earlier. Distant leaves share pigment, mapped normals and
transmission but omit MACRO. For a leaf take, run
`python3 tools/renderbench/museum_macro.py capture.json --canopy` and use
`capture-canopy.json` to retain full atrium shadows behind the branches.
The mature oak maps one warped bark scan across 72 × 90 cm.
The walk's tree life stages continue to use the imported oak materials.

For a browser build, stage the complete portable scene with
`python3 demos/museum/prepare_web.py <scene> <output> --assetpipe <host-assetpipe> --chunks <player-dir>/museum-chunks`, then configure
the Emscripten renderbench with physics and that output as AIVERSE_CONTENT_DIR.
Serve the player with Cross-Origin-Opener-Policy set to same-origin and
Cross-Origin-Embedder-Policy set to require-corp for the worker threads.

Serve the generated museum-chunks directory beside the player. Its hash-named
directories hold the original range models, fetched when the range cell becomes wanted.

### Tree close-ups

The museum staging command accepts `--tree-species` with a species from the TerraWeave catalog.
Oak remains the default when available. Spruce, pine, fir and larch retain needle cross sections.
Oak, maple, birch, apple, willow and poplar use the profile's blade contour.
Near groups use relief, distant groups share the same pigment, normal and transmission maps without MACRO.
Bark uses the corresponding wood profile. The three moss colonies belong to the museum oak.
