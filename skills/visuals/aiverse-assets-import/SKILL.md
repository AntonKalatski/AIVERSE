---
name: aiverse-assets-import
description: Import models, textures, sounds and animations into an AIVERSE game - asset_import, type view blocks, materials, Spine and Unity animation, size limits, checked on screenshots.
---

# Import assets

References: `docs/models.md`, `docs/spine.md`, `docs/unity-animation.md`, `docs/unity-materials.md`, `docs/animation-graphs.md`.

1. `asset_list` - what the game already has; reuse before importing.
2. `asset_import` models (glTF preferred), textures, sounds into the game folder - never into the engine repo. Keep single files under 10 MB; large sources stay outside git.
3. Hook models to types: the type's `view` block via `rules_merge` (model, scale, material overrides by material name, team colour, clips). `model_info` lists nodes, clips and materials - use the real names.
4. Materials: imported PBR or `skills/visuals/aiverse-look` step 3; Unity materials per `docs/unity-materials.md`.
5. Animation: clips mapped in `view`; Spine 4.x skeleton JSON + atlas (`docs/spine.md`, unsupported parts warn on load); Unity animation import `docs/unity-animation.md`; graphs `docs/animation-graphs.md`.
6. Icons: `icons_preview` for unit and building icons.
7. Check: `view_focus` + `view_screenshot` close and at gameplay zoom, idle and in combat (clips play, team colour visible, no T-pose or missing textures); `build_estimate` for size impact.

Runtime library: none. Workflow over the engine MCP asset tools.

For Quake III IBSP v46, keep the BSP under maps/ and its named diffuse images under the sibling textures/ directory. Import scripts/shaderlist.txt and its static .shader definitions when materials use image aliases. model_info resolves the same assets as the renderer. Face lightmaps are embedded in the BSP. See docs/models.md for the OpenArena example and the limits of static material translation.

## IFC semantic preview

For synthetic IFC2X3/IFC4 building semantics (not mesh import), use the optional offline `tools/importers/bim/ifc_extract.py` documented in `docs/bim-ifc.md`. Extract explicit rectangular spaces and filled openings in metres; review diagnostics. Never infer unsupported geometry, room usage or runtime entities. External dependency approval and actual parser/platform acceptance remain pending.

For synthetic orthogonal BIM assets, see `docs/bim-ifc.md` and the existing physics skill. The optional `StaticBoxSceneBatch` is a host-owned runtime lease over an existing Scene; use Y-up metres, a nonzero owner token, and explicit lifetime teardown before scene destruction. Never use partial IFC opening inventories as complete slab geometry, never persist backend handles, and do not claim ECS binding or verified contacts until actual native acceptance.

For opt-in ECS ownership, `StaticBoxAssetRef` and `StaticBoxEcsBindings` are documented in `docs/bim-ifc.md`. Resolve immutable asset/revision and host token at the existing structural barrier; call beforeWorldReset before World restore/clear and scene unload. This is a derived lease cache, not persistent state. Actual native ECS/Box3D acceptance and host wiring remain pending.

Static BIM asset references may opt into the existing persistent ECS registry and ordered physics owner slot via `StaticBoxPersistence.h` / `StaticBoxSimulation.h` (see docs/bim-ifc.md). Save only immutable reference fields; invalidate transient bodies on restore and unload. Actual native registry, scheduler and backend acceptance remain pending.

Static box scheduler integration requires explicit single-authority physics admission and no network command sink; do not install twice. Run static_box_simulation and the earlier static_box CTests on a complete native checkout before host adoption. Static collision reference restoration is not dynamic Box3D snapshot restoration.

For explicit rectangular stair parts use the optional stairParts evidence in docs/bim-ifc.md; only directly aggregated supported landing and railing solids, never infer missing rail coverage or activate incomplete stair geometry. Prior Linux static-box native CI passed seven tests; SDK adoption remains separate.

For inclined rectangular IFC rails, stairParts may contain orientedBox with explicit rigid axes, centre and half extents; optional flightId/railId reflect aggregate ownership, not a mechanical joint or complete protection system. Do not approximate curved/swept or missing rail geometry.

For explicit rectangular/oriented stair parts, the offline oriented_box_mesh.py kernel emits a closed local mesh and tests projected box separation or terminal landing-rim coincidence. Keep oriented descriptors distinct from the existing axis-aligned physics batch; geometric proximity is not a verified joint. Do not enable native export from incomplete parts.

StaticBoxInput now has optional rigid local-to-world axes (Y-up metres), with identity default and checked quaternion conversion through the existing Scene. Use reviewed immutable assets and existing ECS lease lifecycle. Native tests must verify oriented contacts; no automatic ingestion of IFC preview or host adoption.

For a synthetic single-flight staircase use stair_assembly.py with the existing orthogonal and oriented kernels. Keep explicit part ownership, separate resources, terminal landing checks and complete synthetic slab declaration. Do not equate this fixture with complete real IFC or runtime readiness.

For a synthetic rectangular lift shaft, use lift_shaft.py and the existing slab kernel with explicit four-wall and aperture inventory. Optional cabin bounds/floor determine a geometric travel envelope only. Do not infer thickness, cabin size, service stops, or safety clearance from an IFC name or partial opening set.

Synthetic cabin shell preview can use lift_cabin.py with the existing lift shaft and orthogonal kernels: explicit inner and outer envelopes, floor datum and through-notch apertures; preserve moving cabin panel IDs separately from shaft walls. Geometric alignment does not create doors or native movement and does not establish safety or real IFC completeness.

For synthetic sliding elevator doors, use lift_doors.py with the shared cabin/shaft kernels. Require explicit leaf bounds and strokes, clear swept space, complete synthetic door inventory and served-stop identity. Static pose previews are not a native door controller, real IFC inventory or safety interlock.

Synthetic authored lift motion uses lift_motion_layout.py and BuildingLiftAuthoredLayout with the existing BuildingLiftController. Millimetre local reference poses, platform bottom datum and explicit stop masks; do not create a second phase machine. Presentation binding only until the existing host/collider owner is adapted and verified.

Synthetic authored lift collision uses collision_layout and BuildingLiftAuthoredCollision with the existing controller and SpatialWorld. It is an opt-in bounded staged-copy prototype; use host-reserved IDs and navigation invalidation, never duplicate generated colliders. Host fault/restore, live obstruction and actual integration remain separate.

Authored vacant lifts may use BuildingCirculationEcsScene::attachAuthored with a reviewed immutable collision layout and authoritative obstruction callback. Sparse SpatialWorld box updates avoid copying unrelated geometry. Do not mix generated and imported colliders or enable unverified passenger/replica routes.
