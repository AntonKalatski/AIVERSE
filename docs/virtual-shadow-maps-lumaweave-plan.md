# Virtual Shadow Maps + LumaWeave integration plan

Owner direction, 2026-12-07. Branch feature/virtual-sun-shadow-maps, starting at 9398b1ea. This plan supersedes the local-light-only integration sequence; continue existing directional VSM, STRATA and deformable caster work. All stages must leave a handoff, update feature evidence, and distinguish implemented source from actual native acceptance.

## Architecture and invariants

- One shadow visibility contract for directional, spot, point and later area providers. Lighting evaluation, BRDF, light importance and HDR composition remain with their current owner. VSM supplies visibility, not radiance.
- LumaWeave remains authoritative for its own direct lights, including 64-bit keys and particle namespaces. Never enqueue Luma-owned lights into LightSystem to obtain a shadow map. Do not truncate IDs or conflate legacy and Luma ownership.
- Modes Auto, VirtualShadowMaps, RayTraced, Hybrid, Off. Default is Auto with unchanged legacy ray behavior until a certified provider is admitted. VirtualShadowMaps and Hybrid request VSM preferentially, but unavailable/stale/incomplete maps must use an existing correct ray/conventional fallback; absent fallback is an explicit unavailable result. Off is the only explicit unshadowed override (existing castsShadows=false remains authoritative).
- Spot/point supported by local VSM; sphere/tube retain existing representative-point ray shadows. Area VSM and soft area shadows are separate research and implementation, not implied by point PCF.
- Preserve exact source lifetime, world and geometry revision, frame fence, projection and map identity. All positive-weight filter taps must resolve before accepting visibility; no lit default on a page miss. No combining VSM and ray visibility twice for the same direct contribution.
- GI remains independent: no camera-local VSM reuse for offscreen probe rays or indirect transport without a separate completeness contract. RT reflections also keep their current independent visibility until separately qualified.
- Existing RHI resource budgets and fences own all GPU allocations, shared between providers. No second atlas per light. Primary-view feedback is approximate discovery only.

## Implementation stages

40. Shared ShadowVisibilityProvider CPU policy, explicit source modes/lifetime; generic 64-bit shadow registry with legacy and Luma adapters; Luma CPU exact/importance reference consumes fractional visibility once and preserves BVH fallback. No GPU ABI change until native transport implemented.
41. Shared certified caster roster/local atlas runtime, directional + local page job and allocation arbitration, stable per-view banks, local receiver feedback and frame bindings; reuse scene/STRATA sources, no second submission.
42. Publish bounded GPU shadow sidecar keyed by exact Luma source ordinal and 64-bit identity, source revision, world/caster revision and current fence; Metal/Vulkan resource layout, lifetime and history invalidation. Do not change existing 80-byte light ABI until all consumers agree.
43. Luma Metal and Vulkan direct kernels (diffuse, PBR, Exact and sampled) evaluate VSM visibility when qualified, otherwise existing BVH ray. Keep ray-only Exact default unless explicitly opted in; verify no loss of energy or stale history. Add backend counters for map hits, misses, ray fallback and unavailability.
44. Renderer3D/legacy local-light consumer and LumaHost/RenderLightingRuntime plumbing; authoring settings and Studio/MCP. No ownership conflict with static grid or Luma post-process. Legacy default unchanged. Native Metal/Vulkan A/B image tests, page miss/moving light/geometry/ID reuse tests.
45. Multiple banks and global budget, feedback prioritization, STRATA local page culling, deformable/alpha/wind parity, stress with 1024 legacy and 4096 Luma sources. Measure GPU/CPU time and VRAM, not assumed speedup.
46. Area-light policy, quality governor, docs/skill catalog, complete QA on native devices and merge only after owner acceptance.

## Acceptance

- Shared CPU oracle tests: fractional visibility, exact and importance-weighted accumulation, 64-bit key isolation, explicit unavailable result, stale snapshots, ray fallback, Off and castsShadows=false, area routing.
- Native: actual D32 depth, page table, shader visibility and HDR color readbacks; compare VSM/ray hard-shadow regions and PCF edges separately, missing taps must trace or use qualified conventional shadow. Preserve static cache when dynamic casters move.
- No additional direct light when changing shadow provider. GI and reflection transport remain unchanged unless separately tested. All previous VSM/lighting/Luma/STRATA tests must pass.
- Report native compile/test status honestly; no performance or visual parity claims before measurements.

## Implementation progress

- Stage 40: shared CPU visibility contract and Luma CPU oracle implemented; native validation pending.
- Stage 41: Renderer3D shared original caster collection, local-only/combined raster and explicit Luma source snapshot; current-fence local binding, local invalidation, shared page-job budget and bounded fixed reservations for directional split + local pools implemented. Separate physical pools remain; dynamic cross-pool redistribution and multiple banks are still pending. Native fixture added, not run.
- Stage 42: next — source-revision/fence qualified GPU sidecar and native transport.

- Stage 42: source-ordinal and 64-bit identity sidecar ABI, geometry/world/source/fence qualification, canonical projection validation, immutable GPU storage upload with three fenced slots, Renderer3D -> Luma PostProcess transport implemented. Existing direct kernels remain ray-only. CPU and native storage readback fixtures added; not run.
- Stage 43: next — native compute layout and checked shader variants, shadow history invalidation on provider transitions, same-submission sampling and BVH fallback.

- Stage 43: ordinary opaque diffuse/PBR Metal and Vulkan hybrid direct variants, exact and sampled visibility, Vulkan packed CSR sidecar, BVH miss/optional encoding fallback and conservative history policy implemented in source. Native sentinel fixture added, not run; checked alpha/relief/GPU-refit variants, measured route counters, real-geometry HDR A/B and automatic host activation remain open.
- Stage 44: next — expose production host opt-in and renderer/Studio settings; preserve complete caster certificate and Luma ownership. Complete GPU mode handling (including Off without resident maps), diagnostics and actual native parity before acceptance.

- Stage 44: initial host and authoring integration implemented: localShadows validated scene policy, per-light override, LumaHost/RenderLightingRuntime matching-domain gate, native Renderbench static primary-model and Studio single preview-model opt-in, ordinary GPU Off routing, editor controls and validation fixtures. Not compiled/tested. Remaining Stage 44 gates: measured GPU route counters, legacy material receiver, broader host coverage, equivalent-geometry native A/B. Continue these before calling Stage 44 complete; then Stage 45 multi-bank/STRATA/dynamic parity.

- Stage 44.1: optional actual GPU route/traversal counters implemented in Metal/Vulkan hybrid direct variants, bounded async completed-fence readback, Studio debug toggle and Renderbench report. Native counter fixture extended; not run. Remaining Stage 44: legacy local-light receiver, broader certified host coverage and equivalent-geometry native A/B. Counters do not instrument ordinary ray-only kernels or establish a performance win.

- Stage 44.2: opt-in standard LightSystem XZ light-map receiver for legacy spot/point lights, current qualified atlas and original selected-spot fallback. Ground texel discovery uses bounded CPU stratification with exact PCF page footprints (including cube seams); no PRISMA/Luma dependency. Admitted lights use only their map contribution, not extra unshadowed per-pixel detail. Not full world-position material visibility; non-primary spot/point missing-page fallback is ordinary map attenuation, not a ray. CPU/native fixtures added, not run. Remaining: full legacy material receiver, broader certified host coverage and equivalent-geometry native A/B, then multi-bank and dynamic caster parity.

- Stage 44.3a: explicit full world-position ordinary opaque Mesh direct-light variant. At most eight submitted lights; all contributions evaluated once, local PCF and selected conventional spot fallback, ordinary light map retained for unsupported receivers. Separate current depth-feedback route; no automatic host activation, no PBR ModelDraw or combined directional/local colour permutation yet. Native two-height routing and CPU packet tests added, not run. Next 44.3b: ordinary PBR ModelDraw receiver, shared fallback and slot admission, then equivalent-geometry native A/B and expanded host coverage.

- Stage 44.3b shader substage: plain PBR GLSL/MSL injector uses the same local visibility function as Mesh, outputs separate incident diffuse/specular terms to existing material composition, reserves U6/buffer7 and existing local texture slots. Renderer binding/admission, checked indexed fallback and native A/B remain next. Source fixture covers both injection and transactional failure; native tests not run.

- Stage 44.3b runtime: opt-in single ordinary rigid opaque PBR ModelDraw receiver borrows the same certified packet only during the primary model colour pass; separate cached PSO, checked indexed fallback, exact current fence and model draw stats. Native fixture requires a model and two Mesh draws; compile and GPU acceptance NOT RUN. Remaining: combined directional/local, real pixel A/B, wider host and GI permutations.

- Stage 44.3c: combined sun/local plain Mesh and PBR model receivers, including split directional atlas. Fixed non-overlap tex25..28 directional / tex29..31 local; 32 slots required, current fence and ordinary fallback preserved. Existing sun-first request sequence, shared caster roster/page budget; no automatic host activation or native pixel evidence. CPU source and native draw-route fixtures extended, NOT RUN.

- Stage 44.4a: plain rigid opaque PBR local direct shadows use U7/buffer8, keeping dynamic indirect GI or HDR IBL on U6/buffer7. Directional-only and combined receiver admission allows these pre-existing independent lighting permutations and disjoint reflection probe slots. Baked direct/mixed GI, VT/MACRO/ICB and Luma screen material capture remain unchanged. CPU ABI and native GI/IBL routing fixtures added; not compiled or run. Next verify actual radiance/pixel parity, Luma host composition ownership and supported animated/STRATA variants.

- Stage 44.4b: explicit Luma-vs-legacy local direct ownership across the renderer/PostProcess seam, no conflicting legacy virtual direct or Luma sidecar/RT light forwarding. Exact repeat of caster bounds permits joining a sun-first certificate; narrow Renderbench matching immutable domain shares the smaller authored cap and opaque epoch. Luma material-only auxiliary passes may coexist with directional colour; checked, AO, MRT and temporal paths remain excluded. Native shared roster fixture extended; no compiled or composed pixel evidence.

- Stage 44.5a: exact STRATA leaf proof reused for spot and point perspective pages, bounded lazy per-light-face projection/selection, original primitive fallback on proof/residency/budget refusal. Certified dedicated predeformed ModelVertex streams can receive sun/local VSM through the existing indexed PBR shader, with no second skin/morph evaluation. CPU leaf and native predeformed receiver fixtures added; native compile/run NOT RUN. Full shader-driven animation and portable alias colour remain next.

- Stage 44.5b: explicit ordinary GPU palette-skin/morph certificate for opaque dedicated LOD0 model geometry; immutable exact U3/U4 snapshot (1024 animated caster cap) and ordinary model shadow shader reused in directional/local page raster. Dynamic invalidation compares values as well as texture content revision; qualified PBR receiver shares the original deformation path. CPU/native fixtures added, NOT RUN. Baked animation, wind, alpha/deformation combination and automatic owner certificates remain pending.

- Stage 44.5c1: baked animation extends the same exact pose snapshot with current baked atlas, palette, sampled rows and blend; native BAKED shadow and PBR permutations reuse ordinary animation, with morph support and current texture verification. Single certified opaque dedicated LOD0 draw only; instanced crowd receiver, wind and alpha+animation remain next. Native tests NOT RUN.

- Stage 44.5c2: combine certified animation and ordinary PBR texture/R8 alpha cutout in one existing phase-0 shader permutation; independent animation and coverage revision/value invalidation, qualified primary receiver opt-in. Excludes vertex-alpha/team-alpha, fringe, graph and procedural material effects. CPU/native route fixtures added, NOT RUN; actual cutout depth/pixel equivalence and wind remain pending.

- Stage 44.5c3: certified canonical WindRig graph, same prepared per-draw phase/local wind/gust and RGBA8 rig/mask tables in both ordinary and page raster, exact dynamic invalidation. Single dedicated indexed PBR receiver with optional base texture alpha, no arbitrary graph, GI/VT/MACRO or instancing. Host explicitly certifies final node-local bounds and texture content revision. CPU/native fixtures added, NOT RUN.

- Stage 44.5d1: ordinary indexed instanced BAKED (without active morph) and canonical WindRig VSM primary colour receivers, independent per-member U0.anim, strict entire-batch qualification and exact common primitive/material resources, optional texture cutout; local and combined paths use the actual instanced permutation. Caster page encoding remains per original caster, no GPU indirect or performance claim. Native two-member and mixed-certificate fixtures added, NOT RUN.

- Stage 44.5d2: bounded contiguous page-local animation caster batching for compatible baked/wind original records, exact shared binding checks and per-instance U0 rows. Individual page intersection and invalidation retained; optional unavailable permutation falls back to original single draws, failed checked batch refuses the page. CPU grouping and native baked page counters added, NOT RUN. No performance claim.

- Stage 44.5e1: production VIVID GPU actor stream auto-attaches existing VSM predeformed certificate for dedicated final node-local morph-only geometry; immutable sparse CSR output interval covers all legal weights, no readback, publication identity and same-fence revision. Additional skinning, other host paths and native validation remain open. Fake RHI test NOT RUN.

- Stage 44.5e2: VIVID certifies pre-skin morph stream plus current explicit MotionWeave palette, using asset-wide active joint slots and conservative affine interval bounds. Paired stream/animation identity and palette-only raster/receiver variant; no second morph. Baked/wind/instancing remain excluded; complete scene host and native parity remain open. Tests NOT RUN.

- Stage 44.5e3: separate exact successful VIVID content identity from same-frame attachment provenance (bounded 256 KiB weight snapshot); repeated identical inputs retain cache residency. Native renderer test links real VIVID actor, checks palette-only packet, stable/moved caster, legacy morph suppression and colour parity with independent shader morph+skin, refusal fallback. Actual directional depth atlas/table readback compares occupied virtual page texels with the independent shader route. Source fixtures NOT RUN; local atlas pixel parity and production vegetation/pose host integration remain open.

- Stage 44.5f1: finite authored High-tier merged ArborForestAdapter publishes retained exact packed WindRig proof, conservative shader offset including quadratic shortening, stable device-bound prototype generation (fresh uploads only, never recertify a stale resident revision) and existing per-tree wind parameters; ordinary camera-streamed lists, low tiers/impostors/roots/grass/debug refuse. Native and CPU fixtures NOT RUN. General terrain/forest host completeness and MotionWeave owner publication remain open.

- Stage 44.5f2: finite merged WindRig Flora accepts exact authored High/Medium/Low tiers (including mixed lists). Retained upload proves each distinct mesh and its indexed interval; both VSM caster and primary receiver use the existing all-pass host selector. LOD changes invalidate old/new dynamic footprints without changing static domain or prototype generation. Camera impostors and streaming still refuse. Source tests NOT RUN.

- Stage 44.5f3: explicit finite Flora impostor casters reuse the existing opt-in alpha policy and exact retained alpha generation. Camera-facing bark/leaf cards, live azimuth UV and ordinary canopy wind share the native model depth/receiver route; old/new representation, transform and alpha U2 values participate in dynamic invalidation. No light-facing or volumetric proxy; streaming completeness still pending. Source fixtures NOT RUN.

- Stage 44.5f4 (in progress): reconcile explicit finite authored forest chunk occupancy against a current residency publication; exclude only certified unavailable bounds and reject camera-thinned resident lists. Native acceptance pending.

- Stage 44.5f4 source: ArborForestAdapter::submitSunVsmCovered reconciles a complete finite owner-supplied occupied chunk list with explicit current resident chunk IDs and exact resident placement membership. Omitted chunk bounds use the existing roster exclusion and shared local/directional fallback; origin/revision mismatch, thinning of resident placements or invalid coverage refuses the view. Owner must supply conservative bounds and advance publication on changes. Host wiring and tests pending.

- Stage 44.5f5 (in progress): connect finite synchronous ForestScene ownership to existing coverage and conservative original-prototype bounds, without treating observer-derived chunks as a complete domain.

- Stage 44.5f5 source: opt-in synchronous finite ForestScene domain, canonical one-time authored scatter catalog, real resident patch membership and exact raw patch equality. Stable envelope uses all three checked WindRig tiers and the checked alpha impostor, spherical yaw/lean coverage, maximum raw plant scale and a declared local wind ceiling checked for all visible authored placements. New native envelope and submission APIs; async/spatial fields/roots/recruits and camera-thinned resident lists refuse. No default host activation. NOT RUN.

- Stage 44.5f6 (in progress): reuse one finite ForestScene frame snapshot for envelope/submission, share immutable authored catalog with existing async stream workers, certify spatial wind maximum with interpolation slack.

- Stage 44.5f6 source: one-shot owner frame receipt shared by envelope/submission with exact revision, device, origin, scene wind and local ceiling plus per-species live bound checks. Failed or stale envelope preparation refuses rather than recomputing behind it. Immutable finite catalog shared with existing async worker snapshots; actual owner publication remains authoritative, async candidate cells clipped to finite domain. Spatial wind maximum uses max node/fallback norm plus conservative integer lerp/feather/macro rounding slack. Native sync/async fixture added, NOT RUN.

- Stage 44.5f7 (in progress): strict authored finite forest manifest and Renderbench primary-view host; keep other incomplete scene providers conventional.

- Stage 44.5f7 source: strict terraweaveForest.sunVsmFinite manifest and first native Renderbench host. Forest-only or complete ordinary tile+forest recipes use final height/filter catalog, exact same-device scene wind, explicit authored ceiling, full source envelope and one-shot submission. Horizon/graph/hidden/incomplete terrain and shared Luma route refuse. WorldScene manifest loader recognizes the new domain but its VSM gate remains conventional; authored terrain provider completeness must be addressed before activation. CPU tests added, NOT RUN.

Example opt-in within the existing Renderbench terra object (other scene settings and the ordinary sunVsmMode opt-in are still required):

```json
{
  "terraweaveForest": {
    "hierarchicalWind": true,
    "retainLumaCasterGeometry": true,
    "explicitRigidLod": true,
    "lumaImpostorCasters": true,
    "chunkSizeCm": 400,
    "radiusChunks": 0,
    "maxResidentChunks": 1,
    "spacingCm": 200,
    "densityPermille": 1000,
    "sunVsmFinite": {
      "cells": [[-1, 0], [0, 0]],
      "maxLocalWindPermille": 50
    },
    "species": [{"id": 91, "branches": 4, "minHeightCm": 240, "maxHeightCm": 260}]
  }
}
```

Cells are signed lattice indices, not centimetre positions; this block explicitly restricts the normal forest domain too. The ceiling is maximum local WindRig component in thousandths of a metre (0..1000), not physical wind speed. Exceeding it or thinning resident placements keeps conventional shadows. No default activation or hardware validation.

- Stage 44.5f8 (in progress): finite WorldScene complete authored landscape publication and explicit native forest source envelope; partial authored world chunks still refuse until independently certified.

- Stage 44.5f8 source: WorldScene refreshes the finite forest catalog only after all authored chunk terrain/placement sources are published, including the last non-landscape chunk transition. Exact authored revision and forest generation bind the native forest landscape certificate; dirty clearings, terrain replacement, unknown providers and partial world residency refuse. Explicit device/wind envelope overload and one-shot draw receipt compose existing rigid world and independently streamed forest coverage; AO and Luma gates unchanged. General partial authored WorldScene support and GameClient/Studio activation remain pending. Native hashed-world fixture NOT RUN.

- Stage 44.5f9 (in progress): explicit bounded independently verified WorldScene landscape and rigid source catalog; missing authored chunks use existing VSM exclusions rather than whole-view rejection.

- Stage 44.5f9 source: optional world.sunVsmPartialWorld=true requires finite manifest forest without Horizon. Startup uses normal hash-verified CPU loader, bounded to 256 authored cells, 64 MiB reservation sum, 1024 original primitives and 65536 node visits, retaining landscape metadata and conservative rigid boxes only. Actual GPU residency remains existing stream. Landscape publication independent of residency, current original resident geometry checked against retained box, missing world chunks use existing VSM exclusions alongside missing forest chunks. Opt-in changes ordinary forest placement to complete authored height/footprint data even before world geometry arrives. Unsupported/dynamic producers still refuse. Native tests NOT RUN.

- Stage 44.5f10a (in progress): Studio static clean-preview VSM and GameClient host readiness diagnostics. Keep composite gameplay refusal until every producer certifies its sources.

- Stage 44.5f10a source: existing Studio map lighting.sunVsmMode and sunVsmPageJobs may request the finite clean static PBR document-preview model. Only opaque immutable original geometry, complete current document, no imported instances, roads, hidden/drag sources, alternate terrain, water, FX, GI or debug overlays; native backend and high shadow quality required. The opt-in clean preview can build the existing lit proxy representation; normal editing viewport and unsupported scene domains remain conventional. Actual renderer request, scoped direct-model policy, owner epoch and binding status, not a second renderer. GameClient retains map/project policy and reports live finite WorldScene landscape readiness, but GameView/FX still refuse composite gameplay VSM. CPU and native fixtures NOT RUN. Next: certify actual game surface/geometry/actor/FX owners and native forest preview, not merely a map flag.

- Stage 44.5f10b (in progress): exact authored GameView geometry publication and independent static view admission; native no-FX geometry-only benchmark request without weakening ordinary gameplay refusal.

- Stage 44.5f10b source: GameView tracks the authored GeometryScene descriptor count only on completed initialization, invalidates on replacement/shutdown, exposes independent static geometry envelope, and qualifies an exact one-shot native geometry-only frame only when all actor/corpse/sprite/event/field state is empty and vision is unculled. Sprite tile/retained packet checks and late revision/owner rechecks preserve refusal. GameClient can request combined/split VSM only in the existing native geometry-only spectator benchmark with FX compiled out, high quality and no extra host producers; optional all-resident opaque WorldScene uses its existing old proof, alpha epoch zero. Ordinary gameplay, finite forest alpha route, custom terrain morph passes, actor/FX/other sources remain uncertified. Added compile-time and no-device tests, NOT RUN.
