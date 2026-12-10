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
All builds for this task must stay on KINGSTON, as required by the owner.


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
paths for this integration are on KINGSTON, per the user's instruction.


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
