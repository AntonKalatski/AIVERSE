# Agent rules: Lighting, dynamic GI, physical sky / local fog, LENS captured frames

Moved verbatim from AGENTS.md on 2026-11-21 (AGENTS.md keeps the cross-cutting rules; this file is
mandatory reading before working in this area). Newest entries are at the end.

## Dynamic indirect GI (lighting integration branch, 2026-11-20)

Reuse `engine/render/GiMainCpuBridge.h` / `GiMainGpuBridge.h` and
`Renderer3D::setDynamicGiOverlay`; do not create genre-specific GI engines.
Native host: `apps/renderbench/DynamicGiHost.h`; contracts: `docs/dynamic-gi.md`.
Read the latest `docs/agent-handoffs/lighting-main-stage*-2026-11-20.md`;
Stage 24 adds automatic native animated snapshots. Shared pose extraction:
`GiModelGeometry.h`; Luma HDR contract: `docs/luma-native-lighting.md`.
Compute is bounded and fence-backed; larger scenes use explicit CPU fallback.
Metal/desktop GL pixels and native glTF host are checked. Vulkan SPIR-V compiles;
Vulkan/mobile GPU acceptance and production performance remain separate gates.
All builds for this task must stay on BUILD_VOLUME, as required by the owner.


## Agent lighting/entity tools (2026-11-20)

Use `skills/editor/aiverse-scene-entities/SKILL.md` for native scene entities and
component edits, and `skills/visuals/aiverse-lighting/SKILL.md` for Light/GI/Luma.
The existing AIVERSE MCP exposes scene_entity_list/get, scene_component_set,
scene_light_create/delete and scene_render_lighting_get/set through the shared
Workspace registry. Use returned entity IDs, native component validation and
map_save; never create independent light state. See docs/studio-light-entities.md.

## Physical sky and local fog integration

PRISMA owns PhysicalSky and LocalFog HDR passes before exposure/temporal processing.
See docs/physical-sky.md, docs/local-volumetric-fog.md and
docs/agent-handoffs/physical-sky-clouds-2026-11-20.md.
Physical sky, volumetric clouds/god rays and sphere/OBB fog/reveal remain opt-in.
PHYSIS bridge is read-only presentation; no gameplay visibility or simulation changes.
Preserve PostFx forwarding aliases, separate sampled/scratch depth, 8+8 fog limits,
and per-stage handoffs. Fog regions reset on configure/load; hosts recreate them.

## LENS captured-frame integration (2026-11-20)

Read `docs/camera-system.md` and the latest entries of
`docs/agent-handoffs/lens-native-validation-2026-11-20.md` before editing LENS.
Secondary cameras consume the published visual epoch and owned Mesh metadata;
never call stateful `GameView::draw` or MotionWeave update a second time.
Captured primary frames defer the surface cohort publication until animation,
Sprite/tile uploads, lighting and Overlay preparation have succeeded. Candidate
height/road queries are scoped to that preparation and must restore on failure.
Keep immutable GPU packets and host-boundary completion-token retirement;
preparation atomicity does not roll back GPU execution or the separate legacy
paint/field providers. `lens_metal_frame` requires explicit
`AIVERSE_LENS_METAL_VALIDATE=1`; a skipped test is not GPU validation.
Preserve the native failure/retry, temporary Mesh lifetime and pixel parity
fixtures, and record actual platform coverage in the handoff. Build/cache/log
paths for this integration are on BUILD_VOLUME, per the user's instruction.


## LENS authoring tools and engine skills

Use `skills/visuals/aiverse-lens/SKILL.md` for project camera authoring and
`skills/visuals/aiverse-lens-native/SKILL.md` for native presentation integration.
`apps/editor/core/LensOps.cpp` registers five CPU-only lens_scene_* / lens_camera_*
operations through Workspace for both editor and standalone MCP. Writes require
the exact expectedScene from the last read, validate in a scratch World and
stage replacement without deleting last-good data on failure. They save immediately
without undo: Reload the LENS window before further UI edits; restart the client.
Do not equate loader validation/clientCompatible with GPU capture acceptance.
Keep lens_ops regression tests and the separate LENS stage handoff.

## Lighting integration checkpoint (2026-11-20)

Use shared `engine/render/RenderLightingRuntime.h`, `DynamicGiHost.h`,
`LumaHost.h` and `GiModelGeometry.h` for native presentation ownership; do not
fork separate RTS/FPS GI or direct-light engines. Renderbench headers are
compatibility aliases. Animated opaque snapshots retain CPU geometry and use
actual GPU fences for replacement/retirement, not elapsed frame counts.

The optional map `renderLighting` v1 block is normalized by
`RenderLightingSettings.h`. Studio's typed native methods validate before
mutation and support Save/Undo/Redo for RTS and FPS. Studio Metal uses PBR
versions of its existing terrain/document proxies; this is **not full game-asset
preview parity**. It reports actual backend/convergence/fallback. Keep new UI in
Studio UI v1. Do not treat legacy LightSystem's 1024-source limit as Luma's
4096-source capacity or silently truncate the GI geometry to GPU limits.

Dynamic GI uses texture13 and U6/buffer7. Graph textures relocate to14+.
Experimental Metal ICB binds atlas13 at argument26 and snapshots U6; both CPU
and GPU GI providers have actual-command and pixel acceptance tests. ICB flags
remain OFF by default; those tests do not establish whole-engine performance.
See `docs/agent-handoffs/lighting-main-stage27-viewport-2026-11-20.md` and
`docs/agent-handoffs/lighting-main-stage28-icb-2026-11-20.md`. Vulkan/mobile
hardware acceptance and native HTML visual QA must be reported separately from
Metal/desktop GL tests, source contracts or successful builds.

## Lighting/main resource integration (2026-11-20)

Keep canonical Vulkan TextureResources compute for probe GI (buffers12..15,
image0, UBO16); do not restore the former parallel GI-only backend. Model GI
uses U7 and a texture after the page table when VT is active, preserving VT U6.
Plain PBR keeps GI tex13/U6. Graph/VT + GI fall back from experimental ICB to
ordinary GPU shading. Preserve LENS staged terrain publication and immutable
captured bindings; GI variants occupy terrain slots6..12. Read the Stage36
lighting handoff and docs/dynamic-gi.md before changing these shared contracts.

**Structured fog:** `FogVolume::structure` is opt-in cosmetic 3D noise/height/wind.
Preserve `amount=0,heightFalloff=0` uniform compatibility and CPU `densityAt(p,t)`
semantics. World-Y height does not imply terrain following. Noise is a periodic
256-cell integer lattice; time wrap must preserve its phase. Reveals apply after
structure; validate new fields transactionally. `Prisma::setLocalFogTime` controls
presentation only. Structured 48/96-step budgets are separate from uniform 32/64.

## LENS P2: physical lens, rails/shake, HDR EXR (2026-11-21)

`CameraLensComponent::driveExposure/driveDepthOfField` feed per-camera PRISMA
manual EV and `Prisma::setViewDepthOfField` through `CameraPostFxPool` (only on
change; never add PRISMA effects implicitly). Rails/shake live in
`engine/render/CameraRailPath.h` (pure functions of presentation seconds; linear
rail and sine shake keep the old formulas). `CameraExr.h` +
`CameraHdrFrameRecorder` write linear EXR from RGBA16F readback and must reject,
not down-convert, 8-bit results. Do not reintroduce multi-line raw strings inside
`#define` (GCC rejects them). Handoff: `docs/agent-handoffs/lens-p2-2026-11-21.md`.


## Planar mirrors (2026-11-29, branch museum/mirror)

`engine/render/PlanarMirror.h` (data, JSON, GPU-free math: reflection matrix, oblique near plane
on a combined matrix, clipped screen footprint), `PlanarMirrorShaders.h` (GLSL/MSL surface),
`Renderer3DMirror.cpp` (pass + surface). Hooks: `Renderer3D::render` calls
`renderPlanarMirrors()` right after `renderReflection()` and `drawPlanarMirrorSurface()` after
the opaque scene (after the SSR capture blit, before translucent meshes); `shutdown()` retires
the targets; `Renderer3DModels.cpp` skips the water-only reflection culls when
`planarMirrorPass_`. Water reflection (`renderReflection`, `waterReflect` in LightShaders.h) is
unchanged. Keep the clip-space x flip in the pass and `u = 1 - u` in both surface shaders in
sync. Handoff: `docs/handoffs/museum-mirror-2026-11-29.md`.


## Sun shadow receiver-plane slope bound (2026-11-29, branch museum/darkroom)

`shadowAtSurface` (Shaders.h, GLSL and MSL twins) bounds the receiver-plane depth gradient to 2 m of
light depth per metre across before the PCSS blocker search and filter use it. Unbounded, a wall almost
parallel to a near-vertical sun extrapolated its plane above real casters and leaked the sun under closed
roofs (museum dark room). Keep both twins in step; `tests/render/sun_shadow_slope_glsl_test.cpp` checks the
bound and compiles the model FS. Handoff: `docs/handoffs/museum-darkroom-2026-11-29.md`.

## Luma Exact tier and light corridor (2026-11-29, branch museum/corridor)

Many moving lights use Luma `quality:"exact"` (full resolution, all cluster candidates, per-light
shadow rays for `castsShadows` sources, passthrough denoise) with a bounded fitted cluster grid
(`lumaFitClusterConfig`, `cellSize.w = 1`). `compose:"staticGrid"` keeps the baked static grid and
lets Luma add disjoint dynamic sources; `region` limits Luma shadow geometry. Keep the Exact
branches of the four direct kernels (LumaWeaveVulkanShaders.h, LumaWeaveFullscreenMetalShader.h,
LumaWeavePbrMetalShader.h) and the two denoise passthroughs in step. Moving light data:
`LumaLightChoreography.h`. Handoff: `docs/handoffs/museum-corridor-2026-11-29.md`.
## Local reflection probes (2026-11-29, branch museum/probes)

`engine/render/ReflectionProbes.h` (data, JSON `reflection_probe::parse/toJson/validate`, GPU-free
box projection, weights, front-to-back blend, per-frame selection, uniform packing),
`ReflectionProbeShaders.h` (model GLSL/MSL functions, U1 tail, fragment GGX prefilter),
`Renderer3DProbes.cpp` (bake + binding). API: `Renderer3D::setReflectionProbes`,
`rebakeReflectionProbes`, `setReflectionProbesEnabled`, `setReflectionProbeBakeBudget`,
`setReflectionProbeStaticOnly`, `reflectionProbeStats`. Map/recipe key `"reflectionProbes"`
(GameClient reads it from the map, renderbench from the recipe).
- Bake: in `render()` before the sun shadow pass, only while probes are pending (2 frames after
  `setReflectionProbes`, `rebakeReflectionProbes(delay)` later). Per probe: sun shadow map fitted to
  the probe box, six faces (`makeCubemapCameraViews`, face format = the frame's: RGBA16F in HDR),
  opaque + translucent meshes and rigid models (skinned/morph/custom streams never; `kDrawStatic`
  only with `staticOnly`), probes off while capturing (one bounce), then a fragment-shader GGX
  prefilter into the probe's 130x264 tile of a one-row RGBA16F atlas (bands 0..3 exactly like
  `EnvironmentIbl.h`). `beginScene` keeps models near pending probes in the item list
  (`probeCaptureKeep_`); rigid parts are re-culled per face (`auxiliaryModelPass_`).
- Shading: `AIVERSE_REFLECTION_PROBES` model permutation (shader key bit 21) when at least one probe
  is baked; the atlas takes the first texture slot the permutation leaves free
  (`modelUsedTextureSlots` + `modelReflectionProbeSlot`; none left: global path for that material).
  Up to 8 visible probes ride in the U1 tail (`FrameUniforms::reflectionProbe`, std140 order checked
  by `reflection_probes_unit`). Inside a box the box-projected probe replaces `env` (weight 1 inside,
  fading to 0 at `blendDistance` outside; smaller boxes first); diffuse ambient stays global (light
  grid / baked GI own it); the GI specular occlusion is not applied to the probe part.
  Outside every box, without probes, at `MaterialQuality::Low`, in shadow/LUMA capture passes the
  shader is the previous one. The Metal ICB path is off while probes are bound (like the HDR
  environment). SSR hit blending is unchanged: `(reflected*(F0*AB.x+AB.y) - ambSpec)*ao*hit`.
- Not captured: custom renderers (terrain, sprites), SpectraFX, the PRISMA sky (clear colour), light
  halos; camera-space dynamic light maps outside the main view. Handoff:
  `docs/handoffs/museum-probes-2026-11-29.md`.

## Night sky in PhysicalSky (2026-11-30)

Stars, Milky Way, airglow, twilight and a phased moon live in the PRISMA PhysicalSky
pass (`engine/render/PhysicalSkyShaders.h`, settings in `PhysicalSky.h`), driven only by
the main sun direction. Do not add another star dome, skybox or moon pass; extend this one.
The CPU helper `evaluatePhysicalSkyCelestial` is the single source of the sky frame and
moon direction for shader uniforms and hosts. Latest handoff:
docs/handoffs/prisma-stage-night-sky-2026-11-30.md.


## Streamed casters, smooth baked PCF, interior volumes, physical SSR (2026-11-30, branch museum/shadows-stream)

- **Streamed static geometry** (`apps/renderbench/StreamedStaticGeometry.h`): a streamed recipe model with
  `"bake": true` (or `"collide": true`) is read once on the CPU at start (no GPU upload) so the baked point
  shadows, bounce / probe fields, dynamic GI and Luma occlusion and the walk collision include it; drawing still
  follows its cell. Light-emitting materials of streamed content are not baked occluders (`dropEmissiveCasters`,
  `ShadowGeometry.h`: a bulb around its own light). `AIVERSE_STREAMING=off` builds the same casters / collision
  (`SceneAssets::collectCollision`). Collision takes every rigid triangle (glass blocks collide).
- **Baked cube shadow filter** (`LightShaders.h` `gridVisibility`, GLSL + MSL twins): `taps >= 6` is a 6x6-compare
  separable cubic B-spline PCF over 1.5 texels (C2 in the sub-texel position, static, no noise); `gridLight`
  uses it. `keyLight` keeps the tent (4), subsurface the bilinear (1). Keep both twins in step.
- **Interior volumes** (`engine/render/InteriorVolumes.h`, `LightSystem::setInteriorVolumes`, recipe key
  `"interiorVolumes"`): turned boxes where the hemisphere ambient (sky / ground colours, model environment band)
  is occluded (`skyVisibility`), let in again near a doorway on surfaces facing it. `interiorSky` multiplies
  `ambientVisibility` in `dynLight` / `dynamicLightAmbient` (GLSL + MSL). Light block (U2 / U4) grew by
  `interiorInfo` + 48 vec4 (`LightUniforms` 332 floats; `RtReflections` mirrors it). Indirect GI / grid light is
  unchanged. CPU twin + test: `tests/render/InteriorVolumes.cpp`; museum_check.py has a Python twin.
- **PRISMA SSR with the surface G-buffer** (`SurfaceGBuffer.h` `prismaSsrBody`): the glossy cone uses the pixel's
  own roughness (`max(recipe roughness, G-buffer roughness)`). The museum recipe now uses `surfaceGBuffer: 1`,
  `fresnel: 1`, `roughCutoff: 0.7` (physical Schlick from F0, metals full, rough surfaces none).
- **VIVID studio rig in scenes** (`vivid::humanStudioPointLights`, `HumanStudioLighting.h`): the Look Lab presets
  as world point lights per person; renderbench recipe `vivid.studioLighting` publishes them as Luma sources
  (`Bench::publishVividStudioLights`). Handoff: `docs/handoffs/museum-shadows-stream-2026-11-30.md`.

## Museum shine: probe normalization, SSR footprint, dark adaptation (2026-11-30, branch museum/shine)

- **Reflection probe normalization** (`ModelShaders.h`, GLSL + MSL): inside a probe the specular is scaled by
  luma(amb + dd + sun * ndl * sh + dynamic GI) / luma(probe band 3 around n), clamped to [0, 1] (as UE's
  reflection captures): a room whose lights are off, a dark corner or a wall lit only by emissive panels no
  longer mirrors the bright room the probe captured. RT hit shading (`RtReflectionShaders.h`) is unchanged.
- **SSR footprint fade** (`Shaders.h` ssrTrace GLSL + MSL, PRISMA `kSsr`): a glossy lobe wider than the 8-tap
  footprint (3 % of the screen) fades by (0.03 / radius)^2 to the probe / environment.
- **One SSR per pixel**: PRISMA SSR reads the surface G-buffer by default and skips model pixels the forward
  model SSR already traced (`PostFrame::forwardModelReflections`).
- **Partial dark adaptation**: PRISMA `autoExposure.darkAdaptation` / `darkEV`; museum recipe 0.6 / +3 EV
  (lit halls meter at about +3.6 EV on Metal). Handoff: `docs/handoffs/museum-shine-2026-11-30.md`.

## Soft baked point shadows, per-room Luma blocks (2026-11-30, branch museum/hall3-shadows)

- **Area source PCSS for baked cube shadows**: `PointLight::sourceRadius` (renderbench `pointLights[].sourceRadius`,
  0..0.99 m) is packed into the fraction of the baked shadow meta x (`StaticLightGrid.h`, resolution stays the
  integer part). `gridVisibility`'s smooth path (`taps >= 6`, GLSL + MSL twins in `LightShaders.h`) searches 4x4
  blocker depths and widens its 6x6 B-spline PCF stride to sourceRadius * (receiver - blocker) / blocker (1..4
  texels). 0 keeps the previous filter exactly. Test: `tests/render/StaticLightGrid.cpp` (packing).
- **Several Luma rooms**: `LumaHost` reads `luma.region` as a box or an array of boxes; renderbench reads
  `movingLights` as a block or an array of blocks (own namespace / region / switch / cell each). Museum hall 3
  uses it for its ceiling LED lines (shadowed static pulse groups). Handoff: `docs/handoffs/museum-hall3-shadows-2026-11-30.md`.

## Adaptive quality: absolute slow-frame bound, material tier in the ladder (2026-12-05, issue #312, branch feature/issue312-dec05)

- **One governor**: `render::QualityGovernor` (`engine/render/QualityGovernor.h`) stays the only frame-time governor of
  shadow / light / material tiers; `RtQualityGovernor` keeps GPU timings for RT reflections. Do not add another.
- **Seconds-per-frame devices (2026-12-14)**: a sustained run of long frames (3+ frames clamped to 250 ms) ends the
  30-frame warmup and counts each frame as 1 s of window / cooldown time (`kLongFrameSeconds`), so software GL or a
  weak GPU under a heavy scene starts stepping down within a few dozen frames instead of after minutes of wall time.
  Test: `lighting_quality_governor` (crawl case). Handoff: docs/agent-handoffs/quality-governor-long-frames.md.
- **Absolute bound = minimum frame rate**: a frame over `absoluteSlowMs()` = 1000 / `minFps()` x 1.1 is slow whatever the
  best frame was, so a device that is slow from its first frame steps down (a 68 ms phone used to keep its start tiers).
  `setMinFps` (default `kDefaultMinFps` = 30, kept across `reset`, 0 = off; env `AIVERSE_ADAPTIVE_MIN_FPS`) is the floor
  target the owner set (every scene at least 30 fps on the Galaxy A05s). A steady 30 fps display cap (33.3 ms) and 35 ms
  never step; 40 ms does (pinned by `lighting_quality_governor_absolute_materials`). When the ladder is exhausted the
  governor can do nothing more: a device that starts on the floor tiers needs other rungs (resolution, scene budgets).
- **Ladder**: lights 3->2, shadows 3->2, materials 2->1, shadows 2->1, materials 1->0, lights 2->1; steps up are the
  exact reverse, never above the start tier. Materials join only when the host passes a tier to `reset()` (the client
  does; `-1` keeps the old 4-step ladder). The material tier also picks the terrain shader tier, which is why it is
  placed before low shadows / lights (fill-rate bound phones), and after the top shadow / light tiers.
- **Whole-ladder no-gain recovery (#319)**: an individual ineffective step never stops further reductions. If the minimum
  FPS is met and the exhausted ladder produces less than 5% overall gain for 70 seconds, restore one rung per
  notification and hold relative-only reductions until the mean changes by 15% or the minimum FPS is missed.
  A failed regular recovery is held at that rung until the lower-tier cost improves by at least 10%.
  No single 2 s window decides: on a vsync-bound phone the window mean moves by about 5% and the slow share around
  0.5 at unchanged tiers (OnePlus Nord 2, 90 Hz, web: 22/33 ms frames, 10 s means of 26-30 ms at the floor tiers),
  and per-window checks restarted the wait at random or never let it start. The mean of the 70 s at the floor decides
  (gain and minimum met), against a baseline that is the mean of the last (up to 3) slow windows before the first
  step, never the slow run's first window (it can straddle the load's onset); the hold compares with the 70 s mean.
  A clear 10% gain, a missed minimum or a 15% workload change counts only after 3 windows in a row
  (`kSustainedWindows`, 6 s): it then restarts the wait or ends the hold, so a device that misses the minimum window
  after window after a restore steps down again within 8 s (12 s right after a tier change, the 4 s cooldown); one
  that meets it in every third window is not held to that bound. Pinned by the noisy 22.2 / 33.3 ms cases of
  `lighting_quality_governor_no_gain_and_recovery_hysteresis`.
  `lastStepGainPct()` / `windowMeanMs()` remain diagnostics; frame time does not identify which pass is costly.
- **Client**: `apps/client/GameClient.cpp` applies the material tier with `Renderer3D::setMaterialQuality` and syncs the
  pause menu; a manual material choice now locks the governor like a manual shadow choice; PRISMA follows the applied
  (net) steps. Handoff: `docs/agent-handoffs/quality-governor-absolute-materials-initial.md`.
- **Resolution rung (2026-12-05, a05s-30fps, branch feature/a05s-30fps-dec05)**: after the floor tiers, the same governor
  steps the render resolution (`setResolutionSteps`, `kResolutionScales` 1 / 0.8 / 2/3 relative to the platform default;
  host opt-in; the client enables it by default, `AIVERSE_RESOLUTION_GOVERNOR=0` turns it off; Galaxy A05s wet ocean: settles at 2/3, 800x360, 38 fps GLES / 37 fps Vulkan). It is the last step down and the first given back, and it goes back up only when the fill-bound estimate
  at the larger size stays under the bound (no half-minute oscillation). A window 1.4x over the absolute bound takes it
  after one slow window and jumps to the level that brings the mean under the bound. The client enables it where
  `platform::setRenderScaleFactor` works (Android: window buffers / Vulkan swapchain, applied between frames, Resized
  follows; `AIVERSE_RENDER_SCALE` disables it) and resets to 1 on every map. Pinned by `lighting_quality_governor_resolution`.
- **Mobile GLSL path is per GPU, not per API (2026-12-05, a05s-30fps stage 3)**: `Renderer3D::mobileGlslBackend(dev)` is
  GLES3, or Vulkan on a mobile GPU family (`gfx::isMobileGpu`). It gates the single shadow compare
  (`mobileSingleCompare`), the NEREID mobile water programs and their LOD policies, and the client's host prelude
  (`AIVERSE_NO_LIGHT_GRID`, `AIVERSE_HW_SHADOW` on touch devices). The Vulkan backend applies `setGlslPrelude` like GL.
  Do not gate a mobile shading shortcut on `Backend::GLES3` alone: Vulkan on the Galaxy A05s otherwise ran the desktop path.

## Light baker BVH moved to SPATIUM (2026-12-10)

`engine/bake/Bvh.h` is an adapter over `spatial::TriangleBvh` (`engine/spatial/TriangleBvh.h`, header-only;
`engine/bake/Bvh.cpp` removed from `aiverse_bake`). Build (binned SAH), traversal and hit rules are the former
baker code verbatim; `intersect`/`occluded` gained an optional `tmin` (default 0 = old behaviour). VIVID garment
visibility uses the same BVH. `bake_tests` runs in the SPATIUM stage 42 full CTest (see that handoff).

## GI / LumaWeave / shadow BVH builders via SPATIUM (2026-12-10, stage 43)

`GiGpuBvh` (BLAS and `fromPackedTrianglesWithSourceOrder`), the `GiGpuChunkBvhCache` TLAS, `GiChunkedGeometry`,
`StaticShadowGeometry` (`StaticPointShadows.h`), LumaWeave `SdfBvh`, hybrid `SdfBvh` and `SdfCsgIndex` build their
hierarchies with `spatial::buildMedianSplitHierarchy` (`engine/spatial/MedianSplitHierarchy.h`). Node layouts, GPU
ABIs, leaf sizes, split axes, keys and tie-breaks stay with the owner; nodes, triangle order and GPU packets are
byte-identical (`spatium_migrations_render`). `StaticLightGrid` light bins use `spatial::binSpheresInDenseGrid`
(same float arithmetic). `GpuSceneCulling` Metal source is generated from `HomogeneousClipShader.h`; non-finite clip
results now stay visible (conservative). Metal was not compiled or run here. Traversal shaders stay with lighting.
See `docs/agent-handoffs/spatium-stage43-migrations.md`.

## SPATIUM stage 44 building blocks for lighting (2026-12-10)

Available in `engine/spatial`, not yet wired into the lighting pipeline: `ClusteredLightGrid.h` +
`GpuClusteredLights.h` (view-space froxel light lists, sphere and spot lights, CSR output with overflow flag),
`Tetrahedralization.h` (Delaunay + point location with barycentric weights for probe blending), `JumpFlood.h` +
`GpuJumpFlood.h` (GPU distance fields / Voronoi), `SparseBrickVolume.h` (sparse 8^3 bricks with ray march),
`GpuPlocBuild.h` (GPU BVH build/refit) and `CompressedWideBvh.h`. `LocalFog.cpp` box distance now calls
`spatial::obbSignedDistance` (bit-identical, `spatium_lod_obb44`). See
`docs/agent-handoffs/spatium-stage44-algorithms.md`.
## Virtual sun shadows — clipmap CPU foundation (2026-12-06)

- `engine/render/SunShadowClipmap.h` defines the stable signed sun-space lattice, toroidal clip windows, receiver footprint selection and a render-produced page adapter over the existing `gfx::VirtualTexturePageCache`. Clip levels use VT logical layers, not mip ancestors; immutable feedback windows preserve absolute addressing. Caster invalidation accepts old/new light-plane bounds. Pending stale writes cannot publish or be recycled before completion.
- Stage 1 is CPU source only; renderer, depth atlas, shader sampling and game settings are not wired. No GPU ordering/quality/performance evidence yet. Preserve the existing slope bound and fallback. See `docs/agent-handoffs/virtual-sun-shadow-maps-stage-01.md`.

### Virtual sun shadow maps — stage 02 (2026-12-06)

Source commit `8d8ae38e170b84e9fc802f82bfe0b23e9fc305c4`: shared `SunShadowCascadeSettings.h` parser, game/player conventional cascade authoring and renderbench reuse. Map keys override project lighting individually. Low/Off skip far rendering/sampling; explicit radius zero retires the target. Metal/Vulkan support requires the existing fragment texture binding. No shader fork, no runtime VSM activation yet. See `docs/agent-handoffs/virtual-sun-shadow-maps-stage-02.md`. Compilation and captures NOT RUN.

### Virtual sun shadow maps — stage 03 (2026-12-06)

`engine/render/SunShadowDepthAtlas.h` owns the bounded render-generated depth atlas, shared VT table, checked scissored tile clear, fenced pending page publication and device timing/byte diagnostics. RHI opt-in `supportsPersistentDepthAtlas` / `depthAlwaysWrite` is native Metal/Vulkan (Vulkan requires depth-store). Do not clear the whole atlas after its initial clear; no callback may publish incomplete casters or sample the write target. A binding is valid only for the update's view/frame, after complete page-table flush; missing pages use conventional fallback. Explicit shutdown after GPU-idle. Renderer and shader sampling not connected, all compilation/GPU checks NOT RUN. See `docs/agent-handoffs/virtual-sun-shadow-maps-stage-03.md`.

### Virtual sun shadow maps — stage 04 (2026-12-06)

Native regression fixture `tests/render/sun_vsm_depth_atlas_gpu.cpp` exercises the real persistent atlas: two initial pages, a deeper half-tile replacement, clear of the uncovered half and bit-identical neighboring depth, using real fences and D32 async readback. CTest Metal/Vulkan variants are registered; source-only, **NOT RUN**. See `docs/agent-handoffs/virtual-sun-shadow-maps-stage-04.md`.

### Virtual sun shadow maps — stage 05 (2026-12-06)

`SunShadowProjection.h` owns the camera-independent sun basis and normalized depth encoding. `SunShadowReceiverFeedback.h` / `SunShadowFeedbackShaders.h` reuse the VT decoder/pass for visible receiver page IDs from the actual resolved scene depth, with immutable capture windows and stale revision rejection. Explicit per-view `Renderer3D::requestSunVsmReceiverFeedback` is diagnostic-only; High, finite shadow bounds and active PRISMA required. The conventional shadow projection is not a caster completeness certificate. No runtime VSM sampling or page raster producer yet. Compilation and native feedback checks NOT RUN. See `docs/agent-handoffs/virtual-sun-shadow-maps-stage-05.md`.

### Virtual sun shadow maps — stage 06 (2026-12-06)

`SunShadowCasterPages.h` connects resolved receiver demand to a bounded atlas using exact pre-culling rigid opaque caster snapshots, conservative projected bounds, static/dynamic classification, local move/remove/revision invalidation and checked ordinary opaque shadow raster. The explicit native diagnostic `Renderer3D::requestSunVsmCasterPages(epoch)` requires a host-certified complete finite-world caster envelope and source lifetime/revision discipline. It is not a game setting. Uncertified, alpha, displaced, deformed, STRATA and custom caster domains refuse; existing shadows stay active. No separate dynamic overlay or production VSM sampling yet. CPU/native fixtures registered, NOT RUN. See `docs/agent-handoffs/virtual-sun-shadow-maps-stage-06.md`.

### Virtual sun shadow maps — stage 07 (2026-12-06)

`SunShadowSampling.h` / `SunShadowSamplingShaders.h` define frame-qualified receiver ABI and common GLSL/MSL per-texel 4x4 tent PCF, same shared level selection as feedback, bounded physical slope, complete-filter coarse retry and explicit conventional cascade miss. `injectReceiverVariant` prepares optional direct native lit/model sources; default shader constants and runtime bindings are unchanged. Existing cascade evaluated first in the reference variant; not production performance. Native sampling probe and compile/CPU fixtures registered, NOT RUN. See `docs/agent-handoffs/virtual-sun-shadow-maps-stage-07.md`.

### Virtual sun shadow maps — stage 08 (2026-12-06)

`Renderer3D::requestSunVsmLighting(certifiedWorldEpoch)` is an explicit native reference colour consumer of the stage 06 caster atlas and stage 07 filter. Requires a certified complete finite world source, High, Metal/desktop Vulkan, direct CPU draw policy, current-fence table and ordinary resolved PRISMA scene. Optional mesh and model PSOs borrow slots 25/26 and extended U1 only in the primary opaque pass; ordinary pipeline fallback on unsupported or unready sources. Existing production/default routes are unchanged. `sunVsmLightingStats()` reports actual checked optional receiver draw counts (not pixel coverage). Native A/B fixture added, NOT RUN. See `docs/agent-handoffs/virtual-sun-shadow-maps-stage-08.md`.

### Virtual sun shadow maps — stage 09 (2026-12-06)

Shared GLSL/MSL filter resolves at most four distinct page slots per 4x4 PCF attempt, lazily after positive-weight checks. Depth reads, order, slope, coarse retry and conventional fallback are unchanged within the supported precision envelope. Absolute texel coordinates beyond the float half-texel safety envelope refuse the attempt. Native probe extends missing-edge and zero-weight coverage; CPU oracle checks signed four-page corners. No measured GPU speedup or native acceptance yet. See stage 09 handoff.

### Virtual sun shadow maps — stage 10 (2026-12-06)

`Renderer3D::requestSunVsmCasterPages(worldEpoch, alphaEpoch)` and `requestSunVsmLighting(worldEpoch, alphaEpoch)` admit rigid model AlphaMode::Mask casters only with an explicit nonzero alpha-resource certificate. The host must keep actual texture contents, sampler state and handles stable through submission, and advance alphaEpoch on untracked/in-place changes; replacement handles and exact U2 changes also invalidate old/new bounds. Reuse ordinary phase-0 model PSO and material pack, including tex1 RGBA and optional tex15 R8 coverage. No alpha graph/deformed/STRATA/custom caster admission and no masked colour receiver variant. Incomplete certification or missing resources preserve conventional fallback. Native atlas depth and page-table readback fixtures added, NOT RUN. See stage 10 handoff.

### Virtual sun shadow maps — stage 11 (2026-12-06)

Optional third native request argument `splitStaticDynamic=true` partitions the certified caster roster into independent static and dynamic depth pools. The combined path stays default. Split mode uses equal 1024-page pools, 16+16 page jobs/frame, identical projection/windows/layout and actual fence qualification. Exact per-domain invalidation (including reclassification and overflow) preserves static cache on dynamic edits. Direct colour needs 29 fragment texture slots; slots 27/28 add dynamic depth/table and distinct lit/model PSOs. Each positive-weight tap unions depth with min(static,dynamic) BEFORE comparison/PCF; absent or invalid layer rejects the whole level. Pending moving pages may use conventional fallback until fenced publication; no guaranteed same-frame dynamic residency. See stage 11 handoff. Native acceptance NOT RUN.

### Virtual sun shadow maps — stage 12 (2026-12-06)

Receiver feedback now uses a fixed 960x540 RGBA8 + depth target and four rotating deterministic sub-cell discovery phases on downsampled axes. Source-pixel footprint and exact ID/window reconstruction are unchanged. Latest completed sample only (not temporal visibility accumulation); small features can be missed and use conventional fallback. Request expansion deduplicates direct and one-page halo demand in bounded toroidal scratch, ranks direct first at output cap, reuses demand for identical windows/no new sample, and expires samples older than 8 submission fences. Split page quota biases static share 8/16/24 from previous misses/current dirtiness and assigns dynamic all unused static job budget, total max 32. See stage 12 handoff. Native acceptance NOT RUN.

### Virtual sun shadow maps — stage 13 (2026-12-06)

Existing `render::QualityGovernor` optionally manages VSM page jobs through the fourth `reset(shadows,lights,materials,sunVsmPageJobs)` argument (-1 unmanaged, 0..32 authored cap). After High lights step down, while shadows remain High, VSM work steps down 32->16->8 before the High->Medium shadow step. Recovery reverses those steps and never exceeds the authored cap; existing timing windows, lock and adaptive-off semantics apply. The native certified request accepts a fourth page-job argument from `sunVsmPageJobs()`. Combined/split scheduling respects that total cap; zero still invalidates dirty pages, processes completed fences and preserves clean pages, with no new jobs or first allocation. `netNonVsmStepsDown()` keeps VSM work-only changes out of PRISMA tier coupling. No default VSM activation or inferred source certificate; production host settings/wiring are pending. See stage 13 handoff. Build/native acceptance NOT RUN.

### Virtual sun shadow maps — stage 14 (2026-12-06)

Authoring uses the existing lighting block: `sunVsmMode: "off"|"auto"|"combined"|"split"` (default off) and `sunVsmPageJobs: 0..32` (default 32). Game/map keys override individually; explicit off and zero are preserved. Authoring is never a caster certificate. GameClient currently validates and logs conventional fallback because complete source submission is not yet available. Renderbench top-level/look settings can request VSM only for a complete immutable resident primary model, direct draw policy and supported desktop Metal/Vulkan; auto chooses combined. Other caster producers, streamed/animated/graph sources and unsupported profiles/devices are refused. Reports distinguish submitted, admitted, actual receiver draws, page counts, misses and fallback reason. The fixed benchmark does not run QualityGovernor. Studio Lighting and MCP lighting_set/light_list edit the same authored map block, with native validation and normal history/persistence (world-space uses actor_set); preview remains conventional. See stage 14 handoff. Build, live Studio/MCP and GPU acceptance NOT RUN.

### Virtual sun shadow maps — stage 15 (2026-12-06)

`SunVsmEnvelopeBuilder` accumulates transformed finite bounds from complete resident source owners (up to 65536 instances, fail-closed). `Renderer3D::setSunVsmSourceBounds(lo,hi)` snapshots a separate per-view VSM envelope without changing conventional shadow fitting. `wantsSunVsmCasterSources()` and `rejectSunVsmCasterSource()` let presentation owners poison incomplete capture while retaining ordinary draws. `ModelDraw::sunVsmStaticCaster` classifies only VSM depth, not ordinary batching. Renderbench now admits all resident main/additional rigid models and ordinary GeometryScene instances after exact authored counts and source preflight. WorldScene exposes a bounded all-manifest-resident rigid preflight using its existing full-world residency proof (not regional AO coverage); incomplete residency and independent optional providers refuse. GameView deliberately refuses a composite source until its terrain/actors/FX ownership is completely certified. No general GameClient activation or live Studio acceptance. See stage 15 handoff; tests NOT RUN.

### Virtual sun shadow maps — stage 16 (2026-12-06)

`sunVsmRigidPoseBounds` uses actual rigid node matrices and primitive AABBs, with finite validation and no skin/morph/portable alias. Renderbench additional animated assets can declare world-space `sunVsmMotionBounds: {"min":[x,y,z],"max":[x,y,z]}` and must remain inside this stable envelope every frame. Use a rigid animation only, no instanced animated draws, no GI animated-caster path (e.g. bake:false). Existing animation evaluation is reused before VSM request; actual matrices are passed once to normal draw; animated records stay dynamic. World/alpha certificates remain immutable on the reference host. Finite TerraWeave Earthworks tile-only benchmark can join when the entire authored tile square is present and uploaded, landscape is visible, and forest/Horizon/graph material owners are absent. No partial tile acceptance. Direct model policy is scoped per qualified view and restored on exit. GameClient/Studio/STRATA/skinned casters remain conventional. Tests NOT RUN; see stage 16 handoff.

### Virtual sun shadow maps — stage 17 (2026-12-06)

GeometryScene can now enumerate exact resident original rigid sources for CPU portable STRATA. Before selecting a camera cut, the existing owner captures each original ModelDraw once in the VSM roster; the selected alias and any partial-material raster submissions use a private Renderer3D path that does not capture those sources again. Ordinary color and conventional shadow selection are unchanged. No GPU indirect frontier, HLOD/proxy, translated source, legacy cluster or deformation certification. Original full-detail VB/IB must remain resident and immutable, with existing per-view resource epochs; uncatalogued aliases are refused. STRATA aliases themselves still receive conventional shadows, while their original source can cast into VSM for supported receivers. This is a full-original-triangle reference producer, not page-local STRATA culling. Native test added under AIVERSE_BUILD_STRATA, NOT RUN. See stage 17 handoff.

### Virtual sun shadow maps — stage 18 (2026-12-06)

`ModelDraw::sunVsmSourceGeneration` is an optional owner publication identity in the exact caster key, independent of global world/projection revision. `TerrainPatchResident` assigns a nonreused generation on successful real model publication/replacement, including visual-only replacement, not on camera pan or failed upload. `TerrainMutationCoordinator::appendSunVsmResidentBounds` checks the complete sorted authored finite cell set, no pending/deferred edits, ordinary rigid current models and no grass or derived surface route. Call `drawSunVsmFinite` with that exact publication (`sunVsmPresentationRevision()`) and same origin; ordinary draw remains on refusal. A stable host world envelope and stable world/alpha certificates allow changed tile old/new footprints to invalidate locally without changing clean tile identities. Generic streamed/clipmap/grass paths refuse active VSM unless separately supported. This does not certify partially streamed or planet terrain. Native tests NOT RUN. See stage 18 handoff.

### Virtual sun shadow maps — stage 19 (2026-12-06)

`Renderer3D::excludeSunVsmCasterSource(lo,hi)` accepts explicit conservative bounds for every unavailable source in the stable authored envelope, after a certified VSM request. Every intersecting light-plane page at every level is unavailable in both depth domains; cached mappings and pending writes are invalidated before completion, and new jobs are filtered. Unknown/invalid/overflow coverage refuses the view. This is a shared renderer primitive, not a proof of terrain or WorldScene streaming completeness; generic hosts still refuse. CPU/native tests NOT RUN. See stage 19 handoff.

### Virtual sun shadow maps — stages 20–26 (2026-12-06)

Finite sparse terrain has an authored occupancy manifest, conservative Earthworks lattice extrema, bounded transient mutation-region history and owner-bound stream certificate. Native host may call prepareNativeTerrainSunVsm after publication with a stable full-scene envelope; the host still certifies other owners and selects the checked draw. Generic composite hosts remain conventional. Renderer fixtures exercise combined/split residency transitions; native depth-atlas fixture now reads actual RGBA8 page-table entries before exclusion, while blocked, before fence publication and after recovery. No compile/native GPU acceptance yet. See stage 20–26 handoffs.


### Universal Virtual Shadow Maps (Stage 35)

Owner requested genre- and light-independent VSM. `VirtualShadowPageCache<Policy>` and `VirtualShadowDepthAtlas<Policy>` now own common residency, checked page raster/clear, fenced publication, table uploads and physical GPU allocation. Directional clipmaps use compatibility aliases in SunShadow*. `LocalShadowPagePolicy` is a bounded 16-layer local-light bank with spot/point-face identities including lifetime and projection revision; identical UVs across lights never alias. The existing feedback codec bounds a bank to 16 layers, not a scene's future light count. Local projection matrices, receiver shading, actual light selection, multi-bank coordination and global directional/local budget remain to implement; Area is reserved only. No native test results yet.


### Local VSM perspective raster (Stage 36)

`VirtualShadowLocalProjection.h` defines spot and point-face perspective transforms, canonical Y-up UV, face order +X/-X/+Y/-Y/+Z/-Z, depth-preserving page crop, receiver coordinates and conservative caster bounds (full map on near-plane crossing). `LocalShadowRasterBank` routes a complete host-certified caster list through the common GPU atlas, with checked depth callback and projection revision validation. Local lights in a bank share physical pages. Local receiver shader, automatic light registration, conventional fallback binding in Renderer3D and global budget arbitration remain pending. Native tests added but not executed.


### Local VSM sampling (Stage 37)

`VirtualShadowLocalSampling.h` packs the current non-split binding and same certified projection set used for raster into a 416-byte per-light ABI. `VirtualShadowLocalSamplingShaders.h` shares GLSL/MSL weighted 4x4 PCF over exact page-table entries. Point filtering requires six consistent faces and remaps taps across cube seams with perspective depth at the receiver radial distance; no area-light soft-shadow claim. Negative visibility means fallback for the complete filter, never unoccluded light. Spot map-edge taps also decline. Native spot probe and CPU cube seam fixtures added, not run. Actual Renderer3D light/receiver activation and local feedback remain pending.


### Local VSM feedback (Stage 38)

`LocalShadowReceiverFeedback` owns a bounded 480x270 native VT feedback pass. Each sample reconstructs a receiver from stored scene depth and selects one of up to 16 registered projection layers via rotating multiplexing. Capture identity and exact projection matrix qualify requests; feedback expires after 16 fences. Ranked direct requests and conservative page halos include point-face edge neighbours. Discovery is approximate, not a coverage proof. Local raster bank can consume these requests via explicit host orchestration; Renderer3D activation and shared directional/local budget remain pending.


### Local VSM registration (Stage 39)

Opt in with a nonzero stable `PointLight::key` and `virtualShadowLifetime` (advance on key recycling), then call `Renderer3D::requestLocalVsmReceiverFeedback(worldEpoch, faceBudget)` after beginScene. The per-primary-view `VirtualShadowLightRegistry` ranks up to the existing 1024 submitted lights, selects at most 16 projection layers, preserves retained slots, changes revisions on exact projection edits or world replacement, rejects duplicate keys, and admits point cubes atomically. High-quality primary PRISMA views automatically prepare/capture local feedback. This is diagnostic discovery, not local depth raster or material activation. Legacy lights remain unchanged. Global allocation arbitration is pending; tests not run.


### VSM + LumaWeave hybrid shadow visibility (Stage 40)

See `docs/virtual-shadow-maps-lumaweave-plan.md`. `ShadowVisibilityProvider` returns visibility only, qualified by source owner/key/lifetime and source/world/geometry/frame stamp. `VirtualShadowLightRegistry` accepts native 64-bit Luma keys without routing Luma-owned lights through legacy LightSystem. The CPU Luma direct reference can use exact local VSM PCF or existing BVH fallback, applying visibility once to the contribution; missing both paths is explicitly incomplete for opted-in shadow sources. Sphere/tube stay on rays. Default non-opted-in references remain unchanged. Mode fields are not yet interpreted by production GPU shaders; the 80-byte Luma GPU light ABI, indirect GI and reflection paths remain unchanged. Native integration follows the plan. Tests added, not run.


### Shared caster runtime (Stage 41)

Before scene draws, set a complete finite-world caster envelope and opt in with `requestLocalVsmCasterPages` or `requestLocalVsmLumaCasterPages` (copies the authoritative Luma registry; never adds legacy direct lights). For combined directional/local, request the directional route first with the same world/alpha epochs and total page-job cap. Original source records and checked depth encoding are shared; local caster history uses exact world-record diffs and per-light projections. Local binding is current-fence only. `configureVirtualShadowPagePools(total, directionalPerDomain, local)` before owner creation bounds reserved capacity including both persistent directional split domains. Default 2304 = 1024+1024+256. Physical pools remain separate and existing RHI allocation budget charges actual atlas/table bytes. Page job quota is shared; directional uses an alternating half quota when local requests exist, then local gets unused jobs. No production local light shading or Luma GPU sidecar yet; tests not run.


### Luma VSM GPU sidecar (Stage 42)

The optional last `geometryRevision` argument of `requestLocalVsmLumaCasterPages` explicitly certifies matching raster and Luma fallback caster domains. Zero retains raster diagnostics only. Renderer3D packs the exact current-fence atlas with the actual published Luma source packet (unchanged 80-byte lights, appended CPU-only source policy metadata). Sidecar: 48-byte header, 32 bytes per source ordinal, 416 bytes per admitted map. Validates 64-bit identity/lifetime, source/cluster/world/geometry/fence, projection matrices, canonical map routing and bytes. `LumaVsmGpuUpload` owns up to three immutable storage buffers charged to the existing device budget and retires only at completed fences. `PostProcess::acceptLocalVsmShadowPacket` is called outside encoders after raster; Luma wrapper stages the packet only when ownership and geometry match. It borrows atlas/table, never owns them or reads a previous fence. This is GPU transport, not shader activation. Stage 43 must address native binding limits, compute resource layout, fallback and temporal history. Tests added, not run.


### Luma hybrid native direct variants (Stage 43)

`LumaWeaveShadowKernel.h` generates opt-in diffuse and GGX compute variants from the existing direct shaders with checked unique anchors. Exact and stochastic accumulators multiply one visibility value; negative VSM visibility traces the existing BVH. Full 64-bit key and source ordinal checked; current atlas/table and sidecar borrowed in the same submission only. Metal uses buffer 6 and textures 6/7; Vulkan appends the sidecar after aligned CSR in a fenced immutable buffer, with sampled slots 5/6 (bindings 9/10), preserving four SSBOs. Hybrid frames disable temporal/ratio history and confirmed output reuse; ordinary fallback remains unchanged. Checked alpha, relief and GPU-refit stay ray-only. Explicit Off is implemented in the admitted hybrid variant but ray-only fallback still uses the original light ABI. Submission.virtualShadows reports encoded variant, not actual cache hits; route counters pending. CPU source assertions and native HDR route sentinel added, not executed. No automatic host activation or quality/performance claim.


### Local shadow authoring and native hosts (Stage 44)

The optional `renderLighting.localShadows` (or Renderbench `luma.localShadows`) block uses mode `rayTraced` (default), `auto`, `vsm`, `hybrid`, `off`, `certified` false by default, faceBudget 1..16 and pageJobs 0..32. `shadowMode` on an authored local light overrides the scene default (`auto` inherits); explicit VSM/hybrid requires the scene certificate and an admitted host. `LumaHost::requestLocalShadows` must run after beginScene and before draws with current matching raster/BVH coverage and world epoch; regional/dirty/unpublished data declines. Initial Renderbench path restricts to immutable primary model, no additions/streaming/other domains; Studio restricts to the single current preview model with no imported instances, drag, alternate terrain or active water/FX. The renderer independently validates each caster; author certificate alone is not sufficient. Off now clears the ordinary Luma GPU shadow flag without changing the 80-byte ABI. Native status reports requested/fallback/encoded variant, not actual map hits. Legacy direct lighting unaffected. Tests and Studio TypeScript build not run.


### Luma hybrid shadow counters (Stage 44.1)

Optional `localShadows.diagnostics` (default false) selects instrumented hybrid Metal/Vulkan variants. The normal shader uses no diagnostic atomics. Counters are actual valid map filters, failed map filters, ray-only/unselected routes, unshadowed contributions and traversal calls; counts are evaluations, not unique lights/pages/pixels. Optional 32-byte counter tail lives in the same fence-owned sidecar; no new Vulkan SSBO. Bounded async readback only reports available after the real completed fence and validates counts against admitted work. Invalid provenance invalidates the report; unavailable/dropped reads are not zeros. Renderbench reports `lumaShadowCounters` (last completed serial/fence, not necessarily current frame). Diagnostics compilation/encode refusal retries non-instrumented hybrid then existing ray path. Ordinary ray-only kernels are not instrumented; do not infer timings or compare FPS with atomic diagnostics enabled. Native assertions added, not run.


### Legacy local VSM ground light map (Stage 44.2)

Explicit `requestLocalVsmCasterPages` before draws with a complete finite-world caster certificate and nonzero light `key`/`virtualShadowLifetime` enables the standard High-quality LightSystem route (Metal/Vulkan). This is separate from Luma's world-position compute path. `VirtualShadowLegacyGroundDemand.h` samples at most 8x8 actual map texel centers per admitted light and requests every positive-weight PCF page for each sampled receiver, including point cube-face edges. This is bounded discovery, not full coverage. `VirtualShadowLightMapShader.h` extends existing light-map shader with 496-byte per-splat uniforms and two extra sampled textures. Each admitted source is drawn once with VSM visibility; ordinary splats remain batched. The main conventional spot map remains rendered and is used on missing taps; other missing maps retain ordinary unshadowed map attenuation. Selected VSM lights are excluded from extra per-pixel detail (may change normal/specular detail on admission); no static-grid or Luma double ownership. Off excludes a legacy spot from conventional selection. Ground route does not require post or a GPU receiver feedback pass. `LightStats.localVsmMapLights/Draws` report encoded map splats, not sampled hits. Full per-material 3D local visibility, automatic game/Studio legacy host opt-in and actual native acceptance remain pending.


### Legacy 3D surface receiver (Stage 44.3a)

`Renderer3D::requestLocalVsmSurfaceLighting` is a distinct opt-in before submissions, with the existing complete caster envelope/world/alpha epochs, High shadows/light quality and active post depth feedback. Metal/Vulkan only; requires fragment texture slots 25..27 and 3936-byte U3. All submitted ordinary point/spot lights (max eight) are packed into one current-fence packet; no partial truncation, area/static-grid refusal. Complete sampled maps are qualified by exact owner/key/lifetime/projection; missing taps fall back to the existing selected conventional spot compare at world position, or ordinary unshadowed 3D attenuation for other sources. Receiver computes full 3D diffuse/specular contribution instead of `dynamicLightAmbient`, preserves interior ambient and sun shading. The ordinary map is still rendered for nonadmitted material/draw paths; no RGBA8 subtraction or extra direct contribution. Only ordinary opaque Mesh draws with shadow reception and without water/glossy implicit puddles are admitted. PBR ModelDraw, custom, temporal, G-buffer, MACRO replay, capture, combined directional VSM colour and unsupported resources stay ordinary. This changes the selected receiver's lighting approximation intentionally, not bit-identical radiance. Stats are encoded draw counts, not actual PCF hits. Tests added, not run.

## GPU lightmap baker (2026-12-12, compute-gpu-twins stage 8)

`engine/bake/GpuBaker.h` runs the baker's per-texel integration on Vulkan / GLES 3.1 / Metal through
`bakeLightingWith(..., BakeIntegrator)` (Baker.cpp; `bakeLighting` = no integrator, CPU output unchanged, bake_tests
178/0). **GPU-TWIN exemption:** `GPU-TWIN: exempt — baked output, not sim state; tolerance-verified`. Lightmaps are
baked presentation data that no simulation reads; the user declined a fixed-point baker (2026-12-12), so the GPU path
is checked against the CPU by tolerance (PSNR >= 40 dB, mean abs <= 0.5 % of peak, mask <= 1/255; tests
`bake_gpu_*`). Details: docs/compute-gpu.md "Lightmap baker", docs/lightbake.md "GPU path".


## Dynamic GI host: WebGL2 controls (2026-12-12, renderbench-gi-webgl2, 4.1.0)

`engine/render/DynamicGiHost.h` recipe keys for CPU GI (WebGL2, no compute): `maxProbesPerFrame` (1..1024;
default 4 raised to probes/240, at most 64; the `cpuBudgetMs` time budget still caps it), `indirectIntensity`
(0..16, scales every published GI source; stored sources stay unscaled, so time-of-day and light dimmers keep
working), `showWhileConverging` (present the partly traced CPU atlas). CPU progress is logged every 10 % and
exposed as `progress()`. No GPU twin change: the CPU and GPU bridges are untouched; only the host publishes
scaled copies. Docs: `docs/renderbench-walk-web.md` "Dynamic GI on WebGL2".

### Renderbench light cache: whole-content geometry key (2026-12-12, issue #484, target 4.1.0)

`autoLightCache` (apps/renderbench/Bench.h) keys `lightgrid-<key>.avgic` by the light recipe and a hash of the
whole content of every scene geometry file (`apps/renderbench/GeometryInputs.h`), replacing the 64 KB head / tail
sample that missed same-size vertex reorders. Hashes are memoised in `<cache>/geometry-inputs.json` by name, size
and mtime. Each bake writes `<cache file>.inputs.json`; on a miss the newest earlier one is diffed and the changed
files are logged (`light cache: stale geometry …`) and reported as `lightCacheChangedInputs`. Existing caches bake
once more after this change (new key). File I/O and hashing only: `GPU-TWIN: exempt — I/O`. CTest `geometry_inputs`.

### PhysicalSky on mobile GPUs: no god rays, Low budget (2026-12-16)

On an Adreno 610 (Galaxy A05s, GLES3, 1200×540) the Medium sky pass with god rays took 1.8 s per
frame, which tripped the GPU fault timer (`IOCTL_KGSL_GPU_COMMAND failed: errno 35`): the context was
lost, draws and swaps became no-ops and the screen froze while the app's frame timer showed 115+ fps.
`PhysicalSky::draw` now applies `physicalSkyMobileLimit` on `Renderer3D::mobileGlslBackend`: no shafts
and at most the Low budget (pass under 0.2 s). Desktop is unchanged. CTest `physical_sky` checks both
paths. Not handled: GLES contexts are not created robust, so a lost context is still not detected.

### PRISMA AO bands on GLES: highp samplers (2026-12-14)

On GL ES (Mesa, mobile GPUs, WebGL2) the graphics prelude set `precision highp float` but left
`sampler2D`/`samplerCube` at the GLSL ES default `lowp`. Drivers that honour sampler precision fetched
the scene depth at reduced precision, so `ambientOcclusion` reconstructed terraced ground (world
positions stepping every ~8 px) and drew parallel bands across grazing terrain; Vulkan and Metal were
unaffected. `engine/gfx/GlesShaderPrelude.h` now declares `highp` for both sampler types, as the GLES
compute prelude already did. Checked on llvmpipe GLES with the GENESIS wild scene: AO-on/AO-off ratio
over bare ground went from row-banded (row std 0.015) to flat (0.0002), matching Vulkan. CTest
`gles_compute_source` checks the prelude.

### Mobile sky policy implementation (2026-12-16)

The mobile GLSL predicate lives in `engine/render/MobileGlslPolicy.h`.
Renderer3D keeps its original out-of-line entry point. PhysicalSky uses
the same predicate directly, preserving the standalone test link and both
public headers. The reported sub-0.2 s pass came from the original scene.
A separate 640 × 360 GLES3 pbuffer run measured roughly 0.7 s including
glFinish. The workloads and timing boundaries differ.

### PhysicalSky native mobile targets (2026-12-16)

The sky adds a native cap for Android Vulkan and iOS/iPadOS Metal in
MobileGlslPolicy.h. Keep mobileGlslBackend unchanged for unrelated passes.
GPU-TWIN: exempt — draw-time selection of an existing shader budget.
The physical_sky test checks the budget and shaft flags on every upload.
Mobile hardware evidence remains separate from target compilation.
