# Stages 44.5f10e4c–d — Fixed base terrain and exact source identity

2026-12-07; branch feature/virtual-sun-shadow-maps.
Base: 00b4b601544088fb1efe7da70e2e09d35f6174af.
Plan: 55ffc9504bd1cf92e718f07dd6aa59e1259eedce.
Implementation: fd870cdfcb0ffe3aa9707ee1fa28a82ac3a6cd51.

## c — Camera-independent terrain source
Added explicit Renderer3D::setSunVsmFixedTerrainBase, reset on each beginScene/discard/shutdown. Only a finite camera eye and fully resident ordinary non-detail terrain can use the lane. The native terrain owner selects LOD0 for every chunk and apron, canonical unmorphed state for shadow records, and the same no-morph thresholds for visible colour draws. No new vertex layout, shader, mesh or GPU atlas. Preflight and committed receipts require the same exact uploaded handles, generations, bounds, classification and same fence. Missing/invalid base data rejects the caster proof and retains ordinary colour selection. Adaptive CDLOD is unchanged by default.

## d — Static cache identity and host opt-in
SunVsmCasterDraw distinguishes fixed terrain from camera-dependent terrain. Fixed records require canonical morph packet and static classification; ordinary terrain remains dynamic. Renderer checks explicit lane, camera bound, fence and GPU buffer ranges before raster; changing an upload invalidates static pages, moving a bounded camera does not change fixed identity. Existing CPU caster-roster fixture now checks canonical morph, camera bound, incompatible record refusal, stable identity across fences and static invalidation on upload changes.

GameClient exposes AIVERSE_VSM_FIXED_TERRAIN=1 only inside the existing native no-FX deferred terrain benchmark with active LENS. Main preflight failure clears the opt-in; admitted benchmark secondary views request the same fixed base colour lane. They still use conventional shadows and may independently refuse fixed geometry. This is not a full cross-camera caster-cohort certificate or ordinary production enablement. Fine LOD everywhere can be expensive; no claim of performance gain. Feature manifest/roadmap updated.

## Verification and next
Source diff inspected. CPU fixture, native compilation, CTest, GPU pixel/geometry parity, GameClient benchmark, timings, VRAM, skill catalog and manifest checker NOT RUN. No visual captures. Main unchanged; not synced into branch in this batch.
Next: publish/compare exact complete terrain receipts across primary and secondary cameras, add separate proof for finalized model/static/custom/omitted caster owners; only admit shared pages after all owners match. Add native GPU fixed-vs-conventional terrain tests, measure camera pan invalidations and bounded workload cost before production enablement. Do not remove GameView production/deferred-LENS guard until full proof and validation.
