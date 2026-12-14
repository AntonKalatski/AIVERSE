# Agent rules: MotionWeave / Universal View stages 117-157, animation reporting rule

Moved verbatim from AGENTS.md on 2026-11-21 (AGENTS.md keeps the cross-cutting rules; this file is
mandatory reading before working in this area). Newest entries are at the end.

## Animation / MotionWeave Stage 117 — terminal HDR warmup contract

- Current branch: `feature/universal-ecs-animation-pipeline`; Draft PR #22.
  First inspect [Stage 117 handoff](../../docs/agent-handoffs/animation-stage117-hdr-warm-status-2026-11-19.md).
- A backend HDR variant is **Ready**, **Pending** or **Failed** through
  `gfx::Device::warmPipelineColorStatus`. The bool API remains compatible;
  default bool-only backends CANNOT prove failure. Never infer readiness from
  a timeout or return true-on-terminal as success.
- Metal explicitly reports terminal shader and pipeline rejection.
  `Renderer3D::warmModelPipelinesChecked` must reject Failed appearances;
  its `pendingColorWarms_` and `failedColorWarms_` belong to ONE cache
  generation and are invalidated together with the pipeline owner.
  An invalid appearance must never replace the last-good View/MotionWeave graph.
- GPU warmups remain device-owner work at safe frame boundaries. Do not
  add FPS/RTS/physics/AI dependencies to MotionWeave or create another
  presentation graph clock.
- **NOT RUN:** native configure/build/compiler, CTest, Metal/Vulkan/GL,
  editor visual checks, sanitizers and benchmarks. Stage 117 is source-only,
  PR #22 remains Draft. Continue Stage 118 resource-init/rollback audit
  before validation; append its own separate handoff.

## MotionWeave / Universal View Stage 118 GPU owner rules

- Continue from [Stage 118 handoff](../../docs/agent-handoffs/animation-stage118-gpu-init-rollback-2026-11-19.md).
  Work in `feature/universal-ecs-animation-pipeline`; inspect Git graph
  before merging main, never force push or overwrite concurrent agents.
- `Renderer3D::init` and `LightSystem::init` are now transactional.
  Any required partial GPU allocation failure must roll back ONLY
  after a proven `Device::waitForResourceIdle()`. If GPU idle is
  unavailable, preserve the owner and surface the failure; never
  release potentially in-flight GPU handles.
- `shutdown` must be safe for partial construction: check `.valid()`
  before destruction and reset handles. Trace failures are owned by
  Renderer3D rollback; LightSystem borrows the renderer's target queue.
  Standalone LightSystem target retirement requires full GPU idle or
  intentionally orphans the resource with diagnostics.
- Do not put renderer Device/RTT management into the MotionWeave ECS
  graph clock; do not move FPS/RTS gameplay, NEREID hydrology or
  Prisma/PostFx ownership into animation. Keep the engine genre-free.
- **NO BUILD/TESTS RUN** for this Stage 118 source edit: no native CMake,
  compiler, CTest, GPU, sanitizers or visual parity. PR #22 remains
  Draft. Next Stage 119 audits unleased renderer RTT fallback and other
  resource owners before feature completion and comprehensive tests.

## MotionWeave / Universal View Stage 119 — playback hot reload and GPU fallback

- Continue from [Stage 119 handoff](../../docs/agent-handoffs/animation-stage119-playback-continuity-2026-11-19.md). Branch: `feature/universal-ecs-animation-pipeline`, PR #22 Draft. Review `main` ancestry before changing files; never force push or delete concurrent team changes.
- On SAME presentation source generation, `MotionWeaveSourceBridge` may capture a healthy `AnimationGraphInstance::PlaybackSnapshot` before compatible Model/Graph replacement. It is restored once after graph reset; matching named states and node/clip phases survive, but old Pose, IK, native/montage state and events MUST NOT be copied. Changed generation/rig hierarchy gets a full reset. The host must keep old Models alive until synchronous bridge migration finishes and worker jobs have joined.
- `Renderer3D::retireRenderTargets` uses its GPU-fenced owner normally. Without the owner, deletion is allowed only after `waitForResourceIdle()` succeeds. Unsupported/failed barriers deliberately orphan the handles; `unleasedTargetIdleFailures` and `targetRetirementOrphanPairs` diagnose this condition.
- Independent `RenderTexture` immediately destroys GPU upload textures and per-draw vertex buffers after command submission; handle its fence-aware lifetime as a separate Stage 120. Do not modify SpectraFX, NEREID or Prisma owners without checking concurrent agents' code.
- **NOT TESTED:** no local CMake configure, C++ compiler/link, CTest, CI, native GPU parity, sanitizer or performance test. Keep PR #22 Draft until the entire feature suite is finished and successfully validated.

## MotionWeave / Universal View — Stage 120 resource owner handoff

- Continue from [Stage 120 handoff](../../docs/agent-handoffs/animation-stage120-canvas-gpu-retirement-2026-11-19.md).
  Branch: `feature/universal-ecs-animation-pipeline`, PR #22 Draft.
  Compare with latest `main` and other agents before writing; no
  force push, no lost NEREID/Prisma/SpectraFX/TerraWeave changes.
- `render::CanvasGpuRetirement` is the generic device-bound,
  optionally epoch-leased, GPU-fenced owner of canvas vertex
  buffers, staging images, target textures and shader pipelines.
  `retire(handle)` does not imply completed GPU work.
  Poll `collect()` ONLY at a real host frame boundary after prior
  command submission, outside render passes. On Failed/Pending
  tokens retain native handles; a real `waitForResourceIdle`
  can authorize fallback destruction.
- A native `RenderTexture` borrows a shared owner using
  `setRetirementOwner` **before** `init`. A standalone
  `RenderTexture` owns its queue, and the native caller must
  collect/drain it before destroying the Device. Never free its
  scratch brush/blit buffer or upload image immediately after a
  GPU `endPass`. On invalid upload, preserve pending brush commands.
- `GamePaintLayers` owns one pool across source resets and removed
  layers, passes the existing GameView GPU lease, and queues old
  cached meshes/coast textures/programs. Editor and GameClient poll
  via `GameView::collectRetiredPaintGpuResources` at their frame
  boundary, and GameView.shutdown drains only after proven GPU idle.
- Keep a last-good mesh if replacement GPU geometry allocation
  fails; do not submit an invalid draw packet.
- This stage did NOT modify MotionWeave graph/clock, authoritative
  ECS, NEREID water selection, Prisma or SpectraFX. Neighbor GPU
  resource owners require their own audits.
- **NOT TESTED:** native CMake compiler/link, CTest/CI, real GPU
  render/fence failures, sanitizers or visual parity. Do not mark
  PR #22 ready before full features-first validation. Continue
  Stage 121 with remaining View/attachment and ownership work.

## MotionWeave / Universal View — Stage 121 source-rig LOD and socket rules

- Continue from [Stage 121 handoff](../../docs/agent-handoffs/animation-stage121-universal-lod-attachments-2026-11-19.md).
  Branch `feature/universal-ecs-animation-pipeline`; PR #22 remains
  Draft. Inspect `main` and peer branches before updates and never
  force-push or overwrite NEREID, PHYSIS, Prisma, SpectraFX or TerraWeave.
- `view::Object::animationModel` is the graph's immutable source rig;
  optional `draw.model` visual LOD replacements never create a new
  MotionWeave clock or restart a presentation ECS source.
  `View::update` runs graph logic once, and `submitOne` only
  chooses a GPU model. Scene packet data are borrowed until submission.
- `engine/view/ModelComposition.h` is the shared API for native
  model distance-LOD choice and socket placement. Reuse it in game
  hosts: generic View never reads RTS/FPS gameplay fields.
  Source node matrices are **model-space**. `composeAttachment`
  transforms a child's local draw by parent world * source socket
  * local grip. Invalid socket IDs/names fail, never silently root.
- Only reuse source Pose for a distinct visual Model when node order,
  hierarchy, bind TRS, skin/inverse bind layout and morph semantics
  are compatible. Separately authored morph channels have no implicit
  correspondence; incompatible LODs must use bind pose or explicit
  future retargeting. Attachments always use source rig, not visual LOD.
- Existing `view::Object` fields retain their positional aggregate
  order; append optional fields instead of reordering them.
  Preserve LOD hysteresis memory by ID/generation; clear stale
  state when the entity disappears or respawns.
- `RenderTexture::upload` now returns bool: do not clear a paint
  layer's dirty flags after a failed GPU staging/blit operation.
  Territory partial updates must retry from saved CPU bytes;
  failed `copy_from` must retain its operation order.
  GPU temporary handles retire through CanvasGpuRetirement only
  at real owner frame boundaries (Stage 120).
- **NOT TESTED:** no native CMake/link/CTest, CI, Metal/Vulkan/GL
  rendering, FPS/RTS/editor visual parity, sanitizer or benchmark
  run for Stage 121. Do not merge PR #22 or mark it ready.
  Next Stage 122 continues host integration and explicit LOD remaps,
  then performs full testing only after feature completion.

## MotionWeave / Universal View Stage 122 — explicit LOD retarget and canvas status

- Continue from [Stage 122 handoff](../../docs/agent-handoffs/animation-stage122-rig-retarget-2026-11-19.md). Branch `feature/universal-ecs-animation-pipeline`, PR #22 stays DRAFT. Compare latest `main` and related agent branches before any further source edits; never force push or overwrite PHYSIS/NEREID/Prisma/SpectraFX/TerraWeave.
- Whole-asset LODs may provide an immutable `view::ModelPoseRetarget` mapping visual nodes to source rig nodes. The map is validated for node indices, ancestry, morph channel bounds and translation scale. `retargetModelPose` applies source animation TRS deltas to the **visual target bind pose**, then builds visual node matrices. Do not blindly copy source node matrices or inverse binds into a different skeleton.
- `view::ModelLod::retarget` is optional. Strictly equivalent models share source Pose directly; a valid mapping produces a separate visual Pose; otherwise draw target bind pose. `ModelAttachment` always follows source rig. MotionWeave updates ONCE, regardless of LOD, and never writes gameplay state.
- An FPS/native source with a precomputed pose must set `view::Object::animationModel` and call `View::beginPreparedFrame()` once before ordered draw packet submission, NOT `View::update()`, avoiding a second graph step. The FPS host now follows this contract. RTS retains its genre-owned LOD selection but shares the retarget helper, caching validated source-to-visual node maps per loaded LOD in `RtsLook`.
- Optional morph retarget arrays must initialize every unmapped entry to -1. Do not assume independently authored morph target slot indices are equivalent. Source and visual GPU/CPU asset ownership remains with the host through all worker joins and synchronous submissions.
- `RenderTexture::flushChecked()` returns success/failure. Old `void flush()` remains a compatibility wrapper. On GPU scratch allocation failure, preserve brush commands. Canvas `SubmissionStats` and Editor statistics record failed brush, blit and staging-image allocations for live paint owners.
- No native C++ compilation, CMake/CTest, CI, Metal/Vulkan/GL GPU, sanitizer or benchmark was performed in Stage 122; source changes are UNVERIFIED for native compilation/runtime. PR #22 must stay Draft. Next Stage 123: compiled/generation-aware retarget maps and remaining host parity; test only after feature completion.

## MotionWeave / Universal View Stage 123 — compiled, generation-safe LOD retarget

- Continue from [Stage 123 handoff](../../docs/agent-handoffs/animation-stage123-compiled-retarget-cache-2026-11-19.md). Branch `feature/universal-ecs-animation-pipeline`; PR #22 is Draft. Refresh latest `main` and peer branches; do not force-push or overwrite PHYSIS, NEREID, TerraWeave, Prisma or SpectraFX.
- `CompiledModelPoseRetarget` is IMMUTABLE per source/visual Model publication pair, not per Actor. Build with `compileModelPoseRetarget(source,visual,authored,sourceGeneration,visualGeneration)` on a safe host asset-publication boundary. Both generations must be nonzero, explicitly assigned by the owner and changed on hot reload, even when Model pointers are reused.
- At draw time prefer `retargetCompiledModelPose`: it checks identity + both generations without revalidating the hierarchy or allocating visited-node scratch. If the plan has expired, the target uses bind pose and NEVER tries the old mapping. The authored `ModelPoseRetarget` remains a slower source-compatible path for native hosts without compiled plans.
- `ModelLod` has optional `compiledRetarget` and `visualModelGeneration`; `view::Object` appends `animationModelGeneration`. Preserve all prior aggregate field ordering. `View::modelRetargetStats()` exposes compiled hits/rejections, strict zero-copy poses, legacy dynamic mapping and bind pose fallbacks. These counters do not touch gameplay or MotionWeave time.
- RTS `RtsLook::loadChoice` stamps model choice publication with a monotonic source generation. The LOD map is compiled ONCE at publication and shared across that choice's actors; `RtsViewDraw` uses it without per-draw hierarchy validation. Reused scratch Pose/mat4 buffers belong to each GameView instance, not static globals. Source reload and appearance reload rebuild choices via loadChoice.
- Never retain a borrowed Model, Graph, source Pose or compiled model pointer across its GPU/worker retirement barrier. Retarget maps have no ownership over Model CPU/GPU resources.
- **NO NATIVE TESTS:** Stage 123 source was reviewed and committed via GitHub, but CMake, C++ build, CTest, CI, Metal/GL/Vulkan, sanitizers and benchmarks have NOT run. Do not report success or merge PR #22. Next Stage 124: finish remaining legacy host adapters/compiled-plan optimization and then test full feature set.

## MotionWeave / Universal View Stage 124 — reusable Pose scratch and authoring diagnostics

- Continue from [Stage 124 handoff](../../docs/agent-handoffs/animation-stage124-pose-scratch-authoring-2026-11-19.md). Branch `feature/universal-ecs-animation-pipeline`, PR #22 Draft. Refresh `main` and active agent branches; never force-push or overwrite PHYSIS, NEREID, TerraWeave, Prisma or SpectraFX.
- `retargetCompiledModelPose` now uses caller-provided Pose and mat4 vector output capacity instead of constructing new temporary vectors every draw. The return boolean governs validity: NEVER reuse partially modified output on a failed dynamic pose or invalid generation.
- `aiverse::View` retains one `RetargetScratch` per View instance. `submitOne` uses it only on the render-owner thread after MotionWeave jobs complete; an RAII busy guard makes reentrant renderer capture callbacks use separate stack scratch rather than overwrite outer borrowed pose pointers. Do not run concurrent View submissions or call `clear()` during a nested renderer capture submission. `Renderer3D::drawModel` consumes Pose/mat4 pointers synchronously, retaining only copies of draw data.
- `ModelPoseRetargetIssue`, `ModelPoseRetargetReport`, `describeModelPoseRetarget` and `modelPoseRetargetIssueName` are authoring-only diagnostic APIs, used after failed compile, never per actor. `makeNamedModelPoseRetarget` produces a visual-node -> source-node mapping by name with -1 on misses; it DOES NOT infer morph-slot correspondence.
- The RTS `RtsLook` loader shares this helper and emits deduplicated per-model warning on rejected compiled retarget maps. Legacy raw world-node fallback is deliberately retained until GPU/editor visual parity proves a safe replacement. Source animations and other LOD paths continue unchanged.
- Stage 124 validation: GitHub source/ancestry review, Renderer3D pointer-lifetime source audit and exact branch commits only. **NOT RUN** native CMake/compiler/link/CTest/CI, Metal/Vulkan/GL, FPS/RTS/editor screenshots, ASan/TSan/UBSan or benchmarks. No measured performance speedup. PR #22 MUST remain Draft. Next Stage 125: retarget scratch budget, legacy adapter migration and completed features before final full validation.

## MotionWeave / Universal View Stage 125 — scratch budget and Model asset revisions

- Continue from [Stage 125 handoff](../../docs/agent-handoffs/animation-stage125-scratch-budget-model-epochs-2026-11-19.md). Work on `feature/universal-ecs-animation-pipeline`; keep PR #22 Draft. Compare with `main` and peer work before any merge and never force-push or overwrite PHYSIS/NEREID/Prisma/SpectraFX/TerraWeave.
- Native `aiverse::View` has `setRetargetScratchBudgetBytes`, `retargetScratchBudgetBytes`, `retargetScratchCapacityBytes`. Default retained scratch budget is 512 KiB PER View. It is **not** an instantaneous draw allocation cap: a large rig renders, then release excess retained Pose/matrix vector capacity ONLY after synchronous Renderer3D submission and capture callbacks. Nested draw calls use isolated scratch; do not call `View::clear` or change budget while a draw is active. `ModelRetargetStats::scratchTrims` reports per-frame trims.
- `engine/view/ModelPublicationEpoch.h` provides `view::ModelPublicationEpoch::next()`, a checked global monotonic nonzero asset publication revision. This is neither ECS source generation nor GPU fence. Reissue revisions on any in-place Model reimport/replace, even if pointers are recycled. RTS `RtsLook` and generic `AppearanceAssetRegistry` now use this shared generator. Registry snapshots forward the revision to `Object::animationModelGeneration`.
- A `CompiledModelPoseRetarget` compares source/visual Model identity and epochs before evaluating. `CompiledRetargetStatus` distinguishes missing/expired revisions, changed model pointers and invalid plan shape without rescanning bones. Generic View reports failure categories in its retarget stats and renders the visual bind pose on any stale plan. Do NOT fall back to the old unversioned plan on invalid compiled maps.
- RTS-only compatibility switch `GameView::setLegacyLodFallbackMode(BindPose)` opts into safe bind-pose fallback for unsupported legacy LODs. **Default preserves old world-matrix mapping until actual GPU visual parity.** GameView counters distinguish legacy, bind and rejected compiled plans. Editor Stats provides a checkbox and reports retained generic MotionWeave scratch capacity/budget; none of these switches affect simulation.
- **Actual checks:** GitHub source inspection, branch ancestry, code commits/readback, no native compiler. **NOT RUN:** CMake/C++ build/link, CTest, CI, Metal/Vulkan/GL visual parity, sanitizer or benchmark. Do not claim functionality was runtime-tested or merge Draft PR #22. Next Stage 126 finishes remaining features/host adapters, followed by full native validation and warnings fixes.

## MotionWeave / Universal View Stage 126 — stable model epochs and FPS graph continuity

- Continue from [Stage 126 handoff](../../docs/agent-handoffs/animation-stage126-published-lod-hot-reload-2026-11-19.md). Branch: `feature/universal-ecs-animation-pipeline`; PR #22 remains Draft, with base `feature/universal-entity-inspector-fps`. Refresh latest `main` and peer branches before edits. No force push, overwriting NEREID/PHYSIS/TerraWeave/Prisma/SpectraFX, or direct main mutation.
- `AppearanceAssetRegistry` now treats appearance publication `version`, graph `generation` and Model `modelPublicationGeneration` as distinct counters. Graph or material-only republishing of the same Model and host `modelRevision` preserves its Model epoch; Model pointer/revision/source changes issue a NEW nonzero epoch. `invalidateSources(modelPath)` marks a separate `dirtyModel_`, whereas graph source invalidation need not change Model epoch. This dirty flag clears ONLY after successful publication or explicit erase/clear.
- In native projects, use `AppearanceSpec::modelPublicationGeneration` with `buildAppearancePacket` even without the registry; `Asset::packet` uses that same code. Host owners MUST bump `Request::modelRevision` or invalidate model source on in-place reimport with a recycled pointer. The registry cannot infer hidden Model mutations or extend borrowed Model/GPU lifetime.
- `AppearanceAssetRegistry::Asset::compileVisualLod(visual,minDistance,authored,out,error)` builds generation-safe compiled LODs from immutable published source+visual snapshots, validates positive finite LOD distance, and replaces `out` only on success (last-good LOD preserved on error). Host retains snapshots and underlying Models through joined worker and synchronous draw.
- FPS prepared character packets forward `characterAppearance->modelPublicationGeneration` while maintaining network entity life separately. A graph-file-only FPS reload snapshots healthy named state and clip phases into `AnimationPlayerComponent::pendingPlayback` before one-shot reset; incompatible node/clip changes restart cleanly. Montages, contacts, notifies and authoritative FPS state are deliberately reset/not migrated.
- `publishPrepared` must NOT reuse a graph generation after model revision/source or graph source was invalidated, even with the same Graph pointer. No duplicate MotionWeave graph tick is authorized. Canonical View remains genre-independent.
- **Actual Stage 126 validation:** GitHub branch/PR/main compare, source inspection/readback and blob-SHA commits only. **NOT RUN:** native CMake/C++ compilation/link, CTest/CI, Metal/GL/Vulkan visual parity, FPS/RTS/editor replay, sanitizers or benchmarks. Leave PR #22 Draft. Stage 127: finish remaining native authoring/legacy adapters and then fully validate features and fix errors/warnings.

## MotionWeave / Universal View Stage 127 — source Model epochs and pinned appearance packets

- Continue from [Stage 127 handoff](../../docs/agent-handoffs/animation-stage127-model-epoch-bridge-pinned-appearance-2026-11-19.md). Branch `feature/universal-ecs-animation-pipeline`, Draft PR #22 (base `feature/universal-entity-inspector-fps`). Compare current `main` and peer branches first; no force pushes or overwriting other agents' NEREID/PHYSIS/TerraWeave/Prisma/SpectraFX/batching work.
- The genre-free `AnimationSourceFrame` and `AnimationSourceLinkComponent` now append optional `modelPublicationGeneration`. `View::update` supplies `Object::animationModelGeneration` to `MotionWeaveSourceBridge::sync`. A Model asset epoch mismatch forces a fresh presentation player and invalidates old source playback/notify/montage state, even when the Model pointer is unchanged. `View::submitOne` rejects a pose whose synced logical source generation OR synced Model asset epoch doesn't match the current packet.
- **Strict safety invariant:** An in-place Model reimport with a changed nonzero Model epoch but the SAME old compiled AnimationGraph pointer is rejected BEFORE World mutation. Recompile the graph for the new Model and publish both at the host's asset boundary, never mutate it during MotionWeave jobs. Graph-only hot reload with the SAME Model epoch may still transfer compatible named state/clip phases. Zero Model epoch is legacy opt-out.
- `AnimationBridgeStats::assetEpochRestarts` counts epoch-driven restarts. Asset epoch is distinct from logical ECS spawn generation, graph generation, GPU Device epoch and resource-retirement fences.
- `view::PinnedAppearanceBatch` in `engine/view/AppearanceAssetRegistry.h` holds immutable published snapshot references together with `view::Object` packets across `View::update(batch.span(),dt)` and `View::submit(renderer,batch.span())`. It prevents material/graph pointers from dangling when the registry publishes a new version concurrently on the presentation owner thread. It DOES NOT pin raw Model CPU/GPU resources; the host must separately retain its Model and GPU epoch throughout worker join, synchronous draw and fenced retirement. Clear the batch only afterward.
- **NOT RUN** native CMake C++ compile/link, CTest/CI, Metal/Vulkan/GL GPU, FPS/RTS/editor visual parity, sanitizers or benchmarks. Stage 127 was committed/read back via GitHub only, so do not claim runtime success or merge PR #22. Stage 128: remaining native model owner handoffs/graph revision diagnostics then complete features first and run full build/test/warnings checks.

## MotionWeave / Universal View Stage 128 — optional strong CPU Model pins

- Continue from [Stage 128 handoff](../../docs/agent-handoffs/animation-stage128-native-model-lifetime-pins-2026-11-19.md). Work only on `feature/universal-ecs-animation-pipeline`, PR #22 Draft; compare fresh `main`, PR base `feature/universal-entity-inspector-fps` and active peers before editing. Do NOT force push or overwrite NEREID/PHYSIS/TerraWeave/Prisma/SpectraFX/texture/batching branches.
- `view::PinnedAppearanceBatch` may now keep **REAL shared CPU Model ownership** through `addOwned(asset,world,shared_ptr<const Model>)`. The owned Model must be EXACTLY the published Asset's borrowed Model pointer. `pinRelatedModel(shared_ptr)` holds animated source, LOD or attached Models if referenced by packets. A single Model used by many actors is pinned once per batch. `missingModelPins`, `requireModelPins`, `validatedSpan` reject missing owners before the host updates/draws. Edit packet LOD/attachments and pin them before validation.
- `validatedSpan(gfx::Device&,RenderDeviceLifetime::Lease)` additionally checks active owner thread + GPU Device generation. This does NOT prove a GPU draw has completed and does NOT release/retain GPU resources. Keep Model/GPU allocations resident and retire via the host's REAL GPU-fenced resource owner. The batch itself pins only CPU objects and immutable appearance/material/graph snapshots; call `clear()` after joined update + synchronous Renderer3D submit.
- `ModelResourceCache` remains `unique_ptr<Model>` and was not modified. Its native clients should keep using borrowed `batch.add` plus strict external detach/retire ordering. NEVER fake a shared_ptr with no-op deleter or treat a Device lease as a GPU fence. Adding cache-level eviction leases needs explicit owner cooperation; do not change shared cache semantics without verifying parallel branches.
- Stage 128 source was read/updated with GitHub branch blob SHAs. **NOT RUN:** CMake/C++ native compiler/link, CTest, GPU Metal/Vulkan/GL, FPS/RTS/editor visual parity, ASan/TSan/UBSan, fault injection, ownership tests or benchmarks. PR #22 must remain Draft. Next Stage 129: actual cache-owned reader/eviction coordination after agent ownership review and feature completion, then validation.

## MotionWeave / Universal View — Stage 129 cache Model read leases

- Continue from [Stage 129 handoff](../../docs/agent-handoffs/animation-stage129-model-cache-read-leases-2026-11-19.md). Branch `feature/universal-ecs-animation-pipeline`, Draft PR #22; compare current `main`, PR base `feature/universal-entity-inspector-fps` and peer branches first. Never force push or override PHYSIS/NEREID/TerraWeave/Prisma/SpectraFX/texture/batching agents.
- The shared `render::ModelResourceCache` STILL owns `std::unique_ptr<Model>` and its existing async GPU-fenced retirement queue. New `render::ModelReadLease` and `ModelCacheReadScope` in `engine/render/ModelReadLease.h` are **owner-thread CPU guards**, not shared ownership and not GPU completion fences.
- `ModelResourceCache::acquireModelRead(model/key)` only accepts an ALREADY RESIDENT Model from this cache. `acquireFrameReadScope()` guards all resident cache Models for a legacy multi-draw transaction. While either is live, `invalidateSources`, `replace`, `trimUnused` and `shutdown` fail closed with `logic_error`, before releasing CPU or GPU Model storage. The last read guard must be destroyed BEFORE cache eviction/shutdown. Destroying the cache with active guards is fatal (terminates rather than risking dangling raw Model pointers); this is an owner-contract violation.
- New native `view::PinnedAppearanceBatch::addCacheOwned` and `pinCacheRelatedModel` accept REAL move-only cache read leases. Strong `shared_ptr` Model pins (Stage 128) and unique-cache read leases both satisfy `requireModelPins` / `validatedSpan`; duplicate Model leases are deduplicated. First finish all LOD/attachment editing, then validate, run one View.update and synchronous View.submit and finally `batch.clear()` to drop read leases. The host still owns GPU Device epoch and true completion-fenced retirement.
- RTS `GameView::draw` acquires a cache-wide read scope after its upfront synchronous type loads, then holds it through MotionWeave and Renderer3D model submissions. It releases at function return; asset replacement/eviction DURING this scope is a host error. `GameView::activeModelReadLeases()` and editor Stats expose reader diagnostics. Do NOT move this guard before its synchronous load phase or leak it across frame boundaries.
- **NOT RUN:** local checkout, CMake/C++ compilation/link, CTest/CI, Metal/Vulkan/GL, FPS/RTS/editor GPU visuals, ASan/TSan/UBSan, streaming/eviction fault injection or crowd performance benchmarks. Stage 129 is GitHub source-only; no runtime success, compiler cleanliness or performance improvement claimed. Keep PR #22 Draft. Stage 130: finish features, then run and fix full validation, and provide a separate handoff.

## MotionWeave / Universal View — Stage 130 read lease lifecycle and diagnostics

- Continue from [Stage 130 handoff](../../docs/agent-handoffs/animation-stage130-read-lease-lifecycle-diagnostics-2026-11-19.md). Branch `feature/universal-ecs-animation-pipeline`, Draft PR #22. GitHub PR base `feature/universal-entity-inspector-fps` is DIVERGENT (ahead 1331/behind 615 relative to animation feature at start), even though current `main` was 0 commits ahead of the feature. Do NOT merge/rebase/force push without ancestry and parallel-owner review.
- Generic `ModelResourceCache` retains `unique_ptr<Model>` ownership and GPU-fence retirement. `ModelReadLease` and `ModelCacheReadScope` are owner/render-thread CPU read guards, NOT GPU completion tokens or a general cross-thread rwlock. All acquire/use/release must occur on the owner thread (worker reads only while owner retains the guard and joins before release). Foreign-thread release now logs and `std::terminate()`; cache destruction with active read guards already terminates.
- A successful `ModelResourceCache::shutdown` proves no readers + GPU idle, releases resources and now resets the cached read-owner thread so reinitialization on a new thread/Device is permitted. NEVER reset a live reader or bypass GPU fence proof. Current `ModelReadSafetyStats` exposes active, peak and cumulative blocked mutation attempts; blocked attempts include invalidate/replace/trim/shutdown, not successful evictions. RTS forwards stats and Editor displays them.
- The Stage 129 coarse guard in `GameView::draw()` is retained after upfront loadType, protecting View's graph update and synchronous renderer draws. Cache mutation inside this window throws: move mutation outside it or adjust the phase boundary safely; do not silently allow eviction during rendering.
- **ACTUAL verification:** connected GitHub source reads, PR/main/base comparisons and exact blob-SHA writes/readback. **NOT RUN:** native compiler/CMake/link, CTest/CI, GPU Metal/Vulkan/GL FPS/RTS/editor, sanitizer, ownership/rebind/thread-termination fixtures or benchmarks. Stage 130 source is not compile-validated. Keep PR #22 DRAFT; Stage 131 should finish integrations, run full validation, fix errors/warnings, and append a new standalone handoff.

## MotionWeave / Universal View Stage 131 — streaming Model cache guard regressions

- Continue from [Stage 131 handoff](../../docs/agent-handoffs/animation-stage131-streaming-cache-read-regressions-2026-11-19.md). Branch `feature/universal-ecs-animation-pipeline`, PR #22 remains Draft and its `feature/universal-entity-inspector-fps` base is **DIVERGENT**. Compare latest `main` and all other agent feature branches, never force push/rebase or merge blindly; do not overwrite PHYSIS/NEREID/TerraWeave/Prisma/SpectraFX/texture/batching work.
- `ModelResourceCache::acquireModelRead(key)` must reject a foreign owner thread BEFORE reading the non-threadsafe `models_` map. Both pointer/key narrow reads and cache-wide read scopes remain owner-thread-only CPU lifetime protection, NOT a general concurrent read-write lock or GPU fence.
- **Streaming insertions ARE allowed while read scopes are active:** `insertIfAbsent`, new-key `publishPrepared`, and `publishStagedModels` use `std::map` node insertion, which doesn't invalidate existing resident Model pointers. Replacements/evictions/trim/source invalidation/shutdown remain FORBIDDEN until every Model read lease/scope releases. `GameView::draw` acquires its coarse read scope AFTER upfront type loads, holds it through one joined MotionWeave graph update + synchronous renderer submissions, and releases at draw return.
- Added CPU-only regressions to existing `tests/render/device_epoch.cpp`, already registered as CTest `render_device_epoch`: move-only lease + key/pointer lookups, foreign-thread key rejection, denied replace/invalidate/trim/shutdown + blocked mutation counters, allowable NEW model streaming during readers, and successful read-owner thread rebind after a zero-reader shutdown. The test target is `aiverse_device_epoch_tests`.
- **ACTUAL:** GitHub PR/main/base and source/code reading, three code/test commits, test registration inspection, GitHub Actions run lookup (none for current test commit). **NOT RUN:** local C++ compile, CMake/CTest, GitHub CI, Mac/Metal, GL/Vulkan, FPS/RTS/editor parity, GPU failure-injection, ASan/TSan/UBSan or benchmarks. DO NOT claim these regression tests passed. PR stays DRAFT. Stage 132 should execute native tests and full validation, fix warnings/errors and add separate handoff.


## MotionWeave / Universal View — Stage 132 owner-thread streaming and fatal lifetime tests

- Continue from [Stage 132 handoff](../../docs/agent-handoffs/animation-stage132-thread-owned-streaming-release-tests-2026-11-19.md), on `feature/universal-ecs-animation-pipeline`; PR #22 remains **Draft**, and its `feature/universal-entity-inspector-fps` base is **divergent**, even though `main` is an ancestor. Do not merge, rebase, retarget or force push without resolving that separate ancestry issue.
- `ModelResourceCache::insertIfAbsent()` now checks the established render/reader owner thread BEFORE mutating `std::map`. New unique keys are still allowed during active owner-thread read scopes; no off-thread mutation, replacement, trim, invalidate or shutdown may bypass the lease contract. The cache is NOT a concurrent map and CPU read tokens are NOT GPU completion fences.
- Existing `render_device_epoch` target now includes always-on `CHECK()` instead of `assert()`, staged-key collision transaction assertions, off-thread insertion rejection and POSIX subprocess death fixtures for wrong-thread read token/scope release and cache destructor with a live reader. Death checks expect child `SIGABRT`; skipped on non-POSIX platforms. These are **authored, not executed**, so no pass status or runtime safety proof can be claimed.
- **Actual:** GitHub code/handoff/CMake reads, exact GitHub commits and code readback. **NOT RUN:** native CMake/C++/CTest/CI passing, Mac Metal/GL/Vulkan, FPS/RTS/editor visual regressions, sanitizers, GPU fence failure injection or crowd benchmarks. Next Stage 133 must run/fix native regression + full validation, audit remaining owner-thread map accesses, and append its own handoff.


## MotionWeave / Universal View — Stage 133 callback-safe cache eviction

- Resume from [Stage 133](../../docs/agent-handoffs/animation-stage133-model-cache-callback-reentrancy-2026-11-19.md), working only in `feature/universal-ecs-animation-pipeline`. PR #22 remains **Draft**. Concurrent commits caused **main divergence** (feature ahead 992 / behind 305 at readback); PR base `feature/universal-entity-inspector-fps` remains independently diverged (ahead 1362 / behind 615). Do not silently rebase/force push/merge main or edit another agent's branches.
- The generic render Model cache's host callbacks receive borrowed resident Model references during `replace`, `trimUnused` and `invalidateSources`. A callback may inspect Models but must NOT mutate this same cache or acquire a new Model CPU read lease/scope while its enclosing mutation owns iterators/references. New `ModelDetachCallbackScope` throws on reentrant mutation/read-lease acquisition and restores state after exceptions; outer eviction also rechecks reader count. Queue intended nested mutations to run *after* callback return.
- Existing `render_device_epoch` test now exercises callback reentrancy denial and state preservation/recovery. Source is committed; **NOT RUN** native CMake/CTest, actual compiler, CI pass, GPU/render parity, sanitizer or benchmark. The GPU retirement fence remains independent; Model read guards are CPU lifetime only.
- Stage 134: run CTest and fix real compiler/warning/runtime issues, inspect host detach callbacks and recover any legitimate deferred asset workflow, audit main and PR-base divergence before merge, append its own dated handoff.


## MotionWeave / Universal View — Stage 134 owner-thread Model cache map access

- Read [Stage 134 handoff](../../docs/agent-handoffs/animation-stage134-owner-thread-read-guards-2026-11-19.md) and continue in `feature/universal-ecs-animation-pipeline`, with Draft PR #22. Latest checked ancestry: **main diverged** (feature ahead 998 / behind 305), and PR base `feature/universal-entity-inspector-fps` separately diverged (feature ahead 1368 / behind 615). Do not automatically merge/rebase/force push; newer main changes Model/Renderer/gfx backends/batching and PR base overlaps editor/VFX/gfx.
- Established render-owner Model cache reads through `find`, `contains`, `models`, source inventories and GPU/residency visitors now validate owner thread BEFORE reading the non-threadsafe map. Both `find` and `models` can throw `std::logic_error` on misuse; returned references must never cross into a background worker. Before first binding, hosts must still serialize access themselves. CPU read scopes do not fence GPU work.
- Targeted RTS callback audit found no direct nested `ModelResourceCache` calls in `trimUnused` or `reloadModelSources` detach callbacks; any future callback wanting to publish/evict must defer it until the enclosing cache operation returns. No new queue required for current host code.
- The existing CTest `render_device_epoch` source adds 10 off-thread map-reader regressions and fixes inherited process environment for macOS/Linux fatal child checks. **NOT RUN**: native compilation, CMake/CTest, successful CI for this HEAD, Metal/GL/Vulkan, FPS/RTS/editor parity, sanitizers, GPU-fence injection or benchmarks. Stage 135 should validate those and record real logs in its own handoff.


## MotionWeave / Universal View — Stage 135 Model ownership callback protection

- Continue from [Stage 135 handoff](../../docs/agent-handoffs/animation-stage135-model-ownership-visitors-2026-11-19.md), branch `feature/universal-ecs-animation-pipeline`, Draft PR #22. At last check animation was ahead **1006 / behind 305** vs current `main`, and ahead **1376 / behind 615** vs PR base `feature/universal-entity-inspector-fps`. These histories are divergent; do not auto-merge/rebase, force push or modify other agents' branches. Inspect staging worktree and integration owner coordination first.
- The generic Model owner accountant `RenderResourceOwnerGroup::snapshotOwners` uses `ModelResourceCache::forEachOwnedModel` to iterate resident+GPU-retired Models. A callback may read Model metadata (including nested read-only visits) but may NEVER mutate Model cache membership, create new `ModelReadLease`/`ModelCacheReadScope`, collect GPU retired resources or append retirement items while the visitor is active. A depth-counted owner-thread RAII guard rejects unsafe recursion and restores state on exceptions.
- New GPU retirement stats/backpressure reads require an established owner thread; `activeModelReaders()` and `modelReadSafetyStats()` remain atomic diagnostics. `retireUnpublished` called illegally in a visitor uses its explicit full-GPU-idle fallback to avoid invalidating the queue, potentially blocking or orphaning scratch resources on failed fence proof. **Defer scratch retirement until visitor exit** in legitimate host code.
- Added Stage 135 `render_device_epoch` regression code for nested visitor reads/rejections, exception recovery, staging fallback and off-thread retirement statistics (14 checks). **NOT RUN** native CMake/compiler/CTest/CI green, GPU visuals, sanitizers or benchmarks; do not call these tests passing. Stage 136 must run/fix them, inspect async `publishPrepared` upload failure paths, and append its own handoff.


## MotionWeave / Universal View — Stage 136 prepared upload and retirement observer safety

- Resume from [Stage 136 handoff](../../docs/agent-handoffs/animation-stage136-prepared-model-rollback-retirement-observers-2026-11-19.md), feature `feature/universal-ecs-animation-pipeline`, Draft PR #22. Last code comparison: ahead 1014 / behind 305 vs `main`, ahead 1384 / behind 615 vs `feature/universal-entity-inspector-fps`. **Do NOT** automatically merge, rebase, force push or modify another agent's branch.
- Generic `ModelResourceCache::publishPrepared` must never publish a Model after `uploadModel` returns false. It now enqueues failed/partially uploaded Models for explicit GPU-safe retirement, and also rolls back on exceptions. `preparedUploadFailures()` is diagnostic only. Expected duplicate worker results return false before upload; a null Model may still publish the historical failed-load tombstone.
- `replace`, `trimUnused`, `invalidateSources` use allocation-safe `retired_.enqueueFrom` rather than transferring by value before `std::vector` capacity allocation. GPU retirement diagnostic callbacks for enqueue/collect/shutdown-drain are read-only with respect to cache mutation. Callback nesting is blocked by `ModelDetachCallbackScope`, with read-only inspections still legal.
- RTS `prepareType` warns when a prepared Model failed to publish for a missing cache key and catches publishing exceptions before advancing the worker queue. No new animation graph clock, ECS authority, or GPU fence semantics introduced.
- The existing `render_device_epoch` test source now includes prepared-geometry upload failure and injected createBuffer exception, and retirement diagnostic observer reentry rejection. **NOT RUN:** CMake/native C++/CTest/CI passing, real GPU fence failure and partial valid handles, FPS/RTS/editor visuals, ASan/TSan/UBSan or performance. Stage 137: actually run/fix these fixtures, review texture/morph upload outcomes with owning graphics agents, and append its own handoff.


## MotionWeave / Universal View — Stage 137 feature-first completion contract

- The user has requested: **finish the remaining animation / Universal View functionality first, then run the full test matrix in one explicit validation pass.** Do not interrupt each feature stage with isolated CTest. Continue committing source and a separate handoff per feature stage, marking all unexecuted checks **NOT RUN**. This is a workflow choice, not permission to declare untested code production-ready.
- Read [Stage 137 feature-freeze plan](../../docs/agent-handoffs/animation-stage137-feature-freeze-validation-plan-2026-11-19.md), which enumerates the closure gate: remaining image/morph GPU upload-result semantics, native Model/graph hot reload and GPU fencing, genre-neutral View and legacy GameView adapters, FPS/RTS/editor paths, authoring and all advertised animation capabilities. Finish feature-only steps until the freeze gate is genuinely closed.
- The final native runner is `tools/animation/validate-final.sh` (commit `8deb8ab8`), launched by `bash tools/animation/validate-final.sh` on a macOS checkout only **after** feature freeze. It builds all native targets, runs full CTest, benchmarks, and optional separate sanitizers in one invocation, saving logs. Real Metal/GL/Vulkan visuals, model hot reload, and GPU-fence fault-injection still require hardware/visual checks; do not infer them from CTest.
- No macOS CMake/CTest/GPU validation was run from this GitHub authoring environment. Feature branch and main/PR base remain divergent; do not auto-merge/rebase/force push or modify other agents' branches. Keep Draft PR #22 and preserve per-stage handoffs.
- Next feature stage **138**: close incomplete image/shared texture/morph GPU upload failure reporting and Model retirement without violating concurrent renderer/texture owners; update its own handoff and feature-gate progress. No tests until feature freeze per current user preference.


## MotionWeave / Universal View — Stage 138 GPU texture + morph admission safety

- Resume after [Stage 138 handoff](../../docs/agent-handoffs/animation-stage138-image-morph-gpu-admission-2026-11-19.md). Branch `feature/universal-ecs-animation-pipeline`; PR #22 stays **Draft**. User workflow is **finish all features first; only then run all tests together**. Do NOT run CMake/CTest/ASan/TSan/benchmarks during remaining feature-only stages. The final runner is `tools/animation/validate-final.sh`, currently NOT RUN.
- `engine/render/Model.cpp::uploadModel` now refuses a dimensioned image without a valid GPU texture in both shared and speculative cases, and refuses failed morph RGBA32F texture upload while preserving CPU deltas on failure. Shared `ModelTextureCache::upload` allocates its lease and map node before GPU creation, so later CPU memory-allocation failure cannot discard a just-created GPU texture. After success, Model image/vertex/index/morph CPU buffers are released with allocation-free empty-vector swaps, not potentially throwing `shrink_to_fit`.
- `addImage` now reserves Model image storage BEFORE allocating the texture and returns `-1` for failed GPU image upload, preserving existing sentinel fallback conventions. The native RTS synchronous Model import in `engine/view/game/GameLook.cpp` now checks upload failure and retires partially uploaded Models using the cache's actual GPU-fenced `retireUnpublished` path before publishing a safe failed-load tombstone. Stage 136 async `publishPrepared` rollback is retained.
- **ACTUAL:** connected GitHub source/handoff reads, SHA-guarded code commits, readback and branch ancestry comparison. **NOT RUN:** CMake compiler/link, CTest/CI passing, real Metal/Vulkan/GL, GPU partial failure injection, FPS/RTS/editor visuals, sanitizers or benchmarks. No measured success; do not merge.
- Next Stage 139: finish remaining direct host `uploadModel` callers that ignore failure or immediately destroy GPU-live Models (road/shore/editor previews etc.), with ownership coordination; continue remaining View/animation feature-closure gate and independent handoff. Do not alter other agents' branches or rebase divergent main/PR base.


## MotionWeave / Universal View — Stage 139 non-cache native Model upload safety

- Continue from [Stage 139 handoff](../../docs/agent-handoffs/animation-stage139-direct-host-failed-model-uploads-2026-11-19.md). This user requires feature completion **before** one organized full test pass. New Stage 139 direct-upload code is committed to `feature/universal-ecs-animation-pipeline` only; native builds, CTest, visual Metal/GL/Vulkan, sanitizers and benchmarks remain **NOT RUN**. Keep PR #22 Draft; main/PR-base remain divergent and must not be auto-merged or force pushed.
- New genre-neutral `engine/render/FailedModelUpload.h`: `abortFailedModelUpload(Device&, unique_ptr<Model>&) noexcept` is a **failure-path-only** helper for direct Model owners (not ModelResourceCache owners). It waits for explicit GPU idle proof before `releaseModel`; if proof fails, it intentionally abandons CPU ownership to avoid premature GPU-live resource destruction. The caller must be on the render owner thread with a live Device. Do **not** use this for routine hot-reload/rebuild; that needs nonblocking GPU-token retirement.
- Direct `uploadModel` users in `RtsRoadView.cpp`, `GameShoreView.cpp`, and `apps/modelview/main.cpp` now check false, avoid publishing invalid Model draws, and abort partially uploaded Models safely on exceptions. They reserve vector/map publication storage before GPU allocation when possible. Failed road/shore chunks/props/ghost/foam become missing drawable or existing null tombstones and warn; modelview shows a null asset/log rather than a broken Model.
- **Important remaining feature:** normal successful-model replacement/rebuild/shutdown still invokes direct Model/GPU release in road/shore and may conflict with previous submissions. Stage 140 must implement host-owned ordered GPU-retirement for routine Models and account separately for shared kit images, custom sprites/decals and graph/pose pointers. Also audit other direct native upload callers. Do NOT add per-frame GPU idle stalls and do NOT touch peer branch refs.
- The standalone Stage 139 doc records exact code commit SHAs, actual source inspection/readback and Stage 140 next step. Write a separate handoff after every future feature stage; only then run the final Mac `tools/animation/validate-final.sh` and hardware visual checks after full feature freeze.


## MotionWeave / Universal View — Stage 140 native Model and Sprite GPU retirement

- Resume from [Stage 140 handoff](../../docs/agent-handoffs/animation-stage140-native-scene-gpu-retirement-2026-11-19.md). Stage 140 is **feature-only**: the user wants all animation/View functionality completed BEFORE one coordinated full native CMake/CTest/sanitizer/GPU validation. All new source is uncompiled and **NOT RUN**. PR #22 remains Draft; `main` and `feature/universal-entity-inspector-fps` remain independently diverged. No force push/rebase/main/peer branch writes.
- Added genre-neutral `engine/render/NativePresentationRetirement.h` with render-owner-thread ordered GPU fence retirement for `unique_ptr<Model>` and standalone sprite/mesh `gfx::BufferHandle`. Unlike CPU `ModelReadLease`, these require real backend GPU tokens/explicit full-idle fallback. A new resource cannot be freed by an older marker; failed markers remain retained. Missing async tokens defer the full-idle fallback until 128 pending resources, or final shutdown (advisory count, not VRAM quota).
- `RtsRoadView` now queues successful old road chunks/ghost Models and decal/verge/wet-film/puddle SpriteMesh buffers instead of immediate `releaseModel`/`destroyMesh`. `GameShoreView` queues old chunks/foam Models. Both release props on shutdown and require explicit `waitForResourceIdle` proof and queue drain BEFORE touching kit textures, SpriteBatch pipelines and texture caches. If completion fails, GPU objects remain fail-closed; `init` refuses unsafe device rebinding.
- `GameView::draw` polls road/shore retirement at entry before scene layer callbacks. **Critical pending validation:** verify this truly runs at a GPU *frame boundary* after prior submissions in all client/editor/offscreen modes; draw() may be invoked multiple times per GPU frame and cannot authorize early GPU destruction. The queue does not treat `frameSerial` or elapsed time as completion. If the callback boundary is insufficient, relocate collection to the owning Device frame lifecycle in the next feature stage.
- Source handoff documents exact commits and further open ownership tasks, including ModelAssetProvider/editor preview direct upload and non-model texture owners. **NOT RUN** compiler, CMake/CTest, CI green, GPU backend checks, sanitizers or benchmarks. Continue Stage 141 source features and a standalone handoff before feature freeze.


## MotionWeave / Universal View — Stage 141 explicit GPU-frame boundary and preview lifecycle

- Resume from [Stage 141 handoff](../../docs/agent-handoffs/animation-stage141-explicit-frame-boundary-preview-lifetime-2026-11-19.md). User-requested order: complete **all features** before running one comprehensive native test pass; Stage 141 has source-only GitHub edits, **NOT RUN** CMake/C++/CTest/CI/Metal/GL/Vulkan/sanitizers/benchmarks. Keep Draft PR #22. Feature and main/PR base remain divergent; do not auto-merge/rebase/force push or alter peer branches.
- **CRITICAL**: `GameView::draw` is NOT a device frame boundary, and editor/multiple-portrait draws can call it multiple times per GPU frame. It no longer polls native road/shore GPU-retirement tokens. Instead, `GameView::pendingModelRetirements()` aggregates generic ModelResourceCache + road/shore Models/SpriteMesh pending resources, and `collectRetiredModels()` explicitly polls those three owners plus image rollback. These methods are now implemented in `GameView.cpp`, where road/shore types are complete. Existing `GameClient::frame` and `Editor::frame` pre-render collection calls automatically include native scene resources; third-party hosts must call the hook once before any new rendering, not per View draw.
- `apps/modelview/Gallery` exposes `collectRetiredGpuResources()` and `apps/modelview/main.cpp` calls it and generic ModelAssetProvider retirement before `Device::beginFrame`. This covers gallery portrait and main scene sharing one GPU frame. Modelview/portrait and `GameView::shutdown` now require a real GPU idle proof BEFORE destroying native Models and GeometryScene. Road/shore GPU shutdown failure is propagated upward as an exception rather than allowing parent teardown to continue.
- `ModelAssetProvider::find` and `publicationBackpressured` wrappers no longer lie about `noexcept`; foreign-thread cache-owner validation may raise `std::logic_error`. Stages 132–140 CPU-only guard tests remain authored but unverified.
- **Next Stage 142**: editor `ModelingWindow.cpp` and `AnimationEditor.h` direct Model/portrait GPU lifetime at graph/source reload, device teardown and upload failure, then GeometryScene/WorldScene owners and remaining Universal View/MotionWeave integration. Create separate handoff; don't run tests until actual feature freeze.


## MotionWeave / Universal View — Stage 142 editor Model and portrait lifetime

- Continue from [Stage 142 handoff](../../docs/agent-handoffs/animation-stage142-editor-preview-model-ownership-2026-11-19.md) in `feature/universal-ecs-animation-pipeline`. The user requests **all features before one full native test pass**. Stage 142 source files were committed/read back, but **NOT RUN** compiler/CMake/CTest/CI green, Metal/Vulkan/GL, editor screenshots, sanitizer or benchmark. Keep PR #22 Draft. Main and PR base remain divergent, with peer renderer/geometry/texture agents changing overlapping files; do not auto-merge/rebase/force push or edit peer branches.
- `Editor` now owns a genre-independent `render::NativePresentationRetirement` for preview Models, exposed via `retirePreviewModel(unique_ptr<Model>&)`. It polls the queue only in the established `Editor::frame` Device-owner **pre-render** hook, before any window updates/draws, not inside offscreen renders. Its shutdown requires proven full GPU idle before destroying dock windows, and drains their queued Models before releasing other Device resources.
- `ModelingWindow` stages new Model, AnimationGraphInstance and bind pose BEFORE replacing its last-good preview. Failed/throwing GPU uploads enqueue partially allocated Models for GPU-safe release. Revisions, project switches, closed tabs and destructor retire old Models instead of immediate `releaseModel`. Closed Modeling tab also releases its Viewport through Editor offscreen target owner.
- `AnimationEditorPanel` now retires its old GPU Model on asset/project switch, reset and tab close, while retaining one reusable Portrait render target between graph/model edits. On model upload failure, partially uploaded GPU handles are deferred to Editor retirement. `programKey_` is committed only after successful graph compilation so a failed graph can be retried. AnimationGraph and AnimationRig windows suspend active previews when their tabs close.
- **Next Stage 143:** review `GeometryScene` and `WorldScene` direct GPU Model release/streaming lifetime and remaining Universal View / MotionWeave adapters, document separately, and only then continue toward final feature freeze. No incremental CTest. Do not mistake source readback for a passing build.


## MotionWeave / Universal View — Stage 143 GeometryScene and streamed WorldScene GPU lifetime

- Continue from [Stage 143 handoff](../../docs/agent-handoffs/animation-stage143-geometry-world-streamed-model-retirement-2026-11-19.md) in `feature/universal-ecs-animation-pipeline`. The user requested **finish all features before one comprehensive CMake/CTest/Metal/sanitizer/visual test pass**. Stage 143 authored/committed engine and frame-hook source only: native compiler/CTest/CI green/GPU validation were **NOT RUN**. PR #22 remains Draft; never auto-merge/rebase/force push shared branches or edit main/peers.
- Generic `render::GeometryScene` now owns an ordered `NativePresentationRetirement` queue for static Models and HLOD proxies. `clear(device)` asynchronously retires current geometry on source/rules reload; `loadImpl` uses that path for replacement and error rollback instead of an immediate GPU `releaseModel` or blocking shutdown. `collectRetired` and `pendingGpuRetirements` are public owner frame hooks; final `shutdown` requires actual GPU idle proof.
- `GameView` aggregates GeometryScene pending sources into its existing owner-frame `pendingModelRetirements`/`collectRetiredModels`. The FPS host polls its static GeometryScene at its native Device pre-frame boundary; GameView::init uses `geometryScene_.clear` during rules/project reload. Do not poll a renderer resource retirement queue from an arbitrary View draw pass.
- `world::WorldScene` streaming cell eviction no longer immediately calls `releaseModel`. A manager-owned `shared_ptr<Model>` candidate is retained until no resident chunk/CPU async worker holds that Model; under its shared `ModelCache::mutex`, the matching weak cache entry is removed to block new borrow before submitting final GPU Model retirement. `collectRetired` uses real GPU completion tokens or an explicit idle fallback at 128 pending resources / shutdown, never frame serial. GameClient and FPS client invoke it before GPU render submissions. `shutdown` joins streaming workers and requires GPU idle before releasing Model + NEREID scene resources. The 128-object threshold is NOT an exact VRAM bound.
- **ACTUAL:** connected source reads of native GeometryScene, WorldScene/AsyncChunkStream, Generic retirement, FPS/RTS/client hooks, SHA-guarded code writes/readback and ancestry comparison. **NOT RUN** native build/CTest, Metal/GL/Vulkan, TSAN source-worker races, GPU-fence failures, screenshots or benchmarks. Next Stage 144: remaining generic View/legacy adapters and source/graph/LOD retarget continuity, plus other direct GPU owners and reviewed peer integration; separate handoff mandatory.


## MotionWeave / Universal View — Stage 144 Model/graph/LOD playback continuity

- Continue from [Stage 144 handoff](../../docs/agent-handoffs/animation-stage144-named-playback-source-reload-2026-11-19.md), branch `feature/universal-ecs-animation-pipeline`, Draft PR #22. User requirement: **implement all features, then run one comprehensive native build/CTest/GPU/sanitizer/visual test pass**. Source-only Stage 144 was committed and read back; **NOT RUN** CMake/compiler/CTest/CI green/Metal/GL/Vulkan/visual/performance. Do not claim the whole animation stack completed or merge-ready. Main and the separate PR base are heavily divergent; never auto-merge/rebase/force push or write to peers.
- New generic `render::AnimationGraphInstance::rebindPlayback(nextGraph)` snapshots the OLD named state and clip phases, resets to the new graph and restores only compatible names. Return false on incompatible schema; old Model/rig/IK/native operation/contact/pose/notifies NEVER transfer. Can be used by FPS/RTS/editor/native modules without genre dependencies.
- `RtsAnimate` uses this on compatible authored/Lua graph changes instead of unconditionally resetting the legacy animator. On source reimport, graph/material appearance reload and streaming LOD replacement, `RtsLook` captures short-lived `GameView::ReloadPlayback` values BEFORE deleting old Model-bound EntityAnim entries. Registry bounded to 8192 records and 120 frames; no old Model pointers. Captures scalar event/death/locomotion phase, named Graph playback and a single unblended legacy Animator base clip (by name and normalized phase).
- `GameView::stateFor` restores only compatible same-entity/type/choice runtime state and suppresses duplicate source-reload presentation spawns. A programmable/Lua override is selected LATER than `stateFor`: keep the snapshot in `pendingReloadPlayback` and apply only when `RtsAnimate` resolves its FINAL graph; never seed the independent generic MotionWeave ECS writer. Legacy clip-only restore requires matching named clip, animation kind and loop mode; crossfades/other layers/notifies never migrate. Optional capture/restore allocation errors cannot abort a committed Model reload.
- `ModelingWindow` and Graph/Rig `AnimationEditorPanel` preserve compatible preview playback on Model/graph replacement; the editor keeps still-supported parameter values. Source graph compilation still precedes GPU Model publication. `GameView::init/shutdown` clear temporary reload records across world/device sessions.
- **Stage 145:** inspect `engine/animation/MotionWeaveSourceBridge.h` and generic ECS GraphInstance component for real same-logical-entity source epoch changes; implement genre-neutral named playback carry-over with exact generation rules and no double writer. Then continue remaining Universal View adapters. Handoff every stage; no intermediate native tests until all features genuinely complete.


## MotionWeave / Universal View — Stage 145 ECS source-epoch playback contract

- Continue from [Stage 145 handoff](../../docs/agent-handoffs/animation-stage145-generic-ecs-source-epoch-playback-2026-11-19.md), branch `feature/universal-ecs-animation-pipeline`, Draft PR #22. The user requires **complete all functions before one comprehensive native test pass**. Stage 145 source was committed and read back; native CMake/C++/CTest, passing CI for this HEAD, Metal/GL/Vulkan, sanitizer, benchmark and visual comparison are **NOT RUN**. The main/PR-base histories remain diverged; do not auto-merge/rebase/force push or modify other agents' branches.
- Generic `engine/animation/MotionWeaveSourceBridge.h` now captures immutable, EXACT name/parent node hierarchy snapshots per source and shares one signature per distinct Model-publication identity during each changed-source sync. `sourceRigs_` stores no old Model/Graph pointer. Remove hierarchy metadata with `removeAbsent`, `forget` and `clear`. `sync` still performs no ECS animation update or rendering and is called on the presentation owner before worker dispatch.
- Portable `AnimationGraphInstance::snapshotPlayback()` may now carry to a NEW Model publication epoch only for the SAME logical source generation, matching copied node hierarchy, nonzero old/new epochs, **different Model addresses**, and an existing nonrestarting healthy graph instance. A same-pointer in-place reimport **never** carries old clocks even if a new graph was compiled; same pointer + changed epoch + unchanged graph remains rejected. Logical respawns, changed rig names/parents, or incompatible clip/state names restart.
- Existing ECS `AnimationPlayerComponent::pendingPlayback` remains the only one-shot handoff. `EcsAnimationSystems.h` now contains optional `restorePlayback` exceptions and drops the snapshot after attempting recovery; no stale native IK/contact/physical pose, root motion, montage or notifies are transferred. `AnimationBridgeStats` appends `playbackCaptured` and `playbackDeclined` (captured does not imply eventual successful restore).
- **IMPORTANT READ-LEASE LIMIT:** the copied hierarchy comparison does NOT dereference old Model; but old `AnimationGraphInstance::snapshotPlayback()` still reads prior compiled graph clip metadata. Hosts MUST retain the old CPU Model/Graph until synchronous `sync()` returns. `forget()` destroys the ECS source, so it cannot preserve phase across an already-forgotten model. Stage 146 needs an opt-in bounded **capture before detach/forget** API for cross-eviction reload without stale pointers.
- Next Stage 146: implement safe pre-retirement capture/rebind for source-forget flows, preserve exact generation/epoch identity, finish generic View and FPS/RTS/editor retarget/LOD adoption, maintain independent handoff; run native tests only after genuine feature freeze.



## MotionWeave / Universal View — Stage 146 pre-retirement phase contract

- Stage 146 implementation and standalone handoff: [docs/agent-handoffs/animation-stage146-pre-retirement-playback-rebind-2026-11-19.md](../../docs/agent-handoffs/animation-stage146-pre-retirement-playback-rebind-2026-11-19.md). Source commits `619f32a1`, `8c0a4a08`, `2233ae00`, `c614ee3f` on `feature/universal-ecs-animation-pipeline`. Draft PR #22 stays unmerged. The user insists on **all features first, then one comprehensive native Mac test pass**; no compiler/CTest/GPU/CI green has been run for this stage.
- `MotionWeaveSourceBridge::forgetForReimport(world, ids)` and `View::forgetSourcesForReimport(ids)` must be called on the presentation owner BEFORE old CPU Model/Graph lifetime ends and outside any animation worker dispatch. The API captures optional named playback, destroys source ECS, and retains only bounded value metadata (8192 entries, 120 source-sync calls), not borrowed Model/Graph pointers. Ordinary `forget` and `clear` remove pending seeds.
- Only same logical ID and generation, copied identical node-name/parent hierarchy, **distinct nonzero** publication epochs and a different Model address may recover; untrusted, incompatible or recycled resources restart. The old address is stored as an integer to *reject* same-address/reused allocation, never dereferenced. On the next valid `sync`, one seed transfers to `AnimationPlayerComponent::pendingPlayback`; no simulation/root motion, IK, notification, native solver, montage, Pose or GPU ownership transfers. Two RTS Model/graph source invalidation paths now opt in. Core remains fully genre-neutral and only one ECS writer may animate each source.
- **Stage 147 next:** audit real epoch assignment in RTS/FPS/editor hot reimports and missing View/LOD/retarget migration; append another separate handoff. After functional closure run `bash tools/animation/validate-final.sh` and GPU/visual parity. Avoid merging/rebasing the heavily diverged `main` or other agents' branches automatically.



## MotionWeave / Universal View — Stage 147 RTS publication epoch correction

- Read [Stage 147 handoff](../../docs/agent-handoffs/animation-stage147-rts-publication-epoch-and-graph-rebind-2026-11-19.md) after Stage 146. Branch `feature/universal-ecs-animation-pipeline`; implementation commits `69b5d2e1` and `52f65664`, PR #22 stays Draft. **NOT RUN:** native build/CTest/current green CI/GPU/visual/sanitizer/performance; user requires completing all features first.
- `engine/view/game/GameView.cpp` now propagates existing `ModelChoice::modelGeneration` (from `view::ModelPublicationEpoch::next()`) into generic `View::Object::animationModelGeneration`. Never synthesize a publication identity from a frame index/pointer. Eligibility refuses missing nonzero epochs and SceneObjects with no stable packed ECS entity ID, falling back to legacy rather than borrowing unknown identity.
- `MotionWeaveSourceBridge` Stage 146 `forgetForReimport` now supports same-immutable-Model, same-nonzero-epoch **graph-only** recompilation (as well as distinct Model with new nonzero epoch). Requires logical generation and exact copied rig identity and one-shot name-based restore. If the epoch or address changes alone, reject; Model in-place mutation without new publication epoch violates contract. Never transfer native/root motion/IK/notifies, never dereference previous Model/Graph after detach.
- **Next Stage 148:** audit FPS/editor/native clients, staged/LOD choice generations and remaining Universal View animation owner parity. Write standalone handoff before testing. Do not auto-rebase, merge or force push concurrent branches.



## MotionWeave / Universal View — Stage 148 genre-neutral graph rebind contract

- [Standalone Stage 148 handoff](../../docs/agent-handoffs/animation-stage148-genre-neutral-graph-rebind-native-owners-2026-11-19.md); code commits `4afaeb24`, `e2d29208`, `97eed17f`, `0ab34137` on `feature/universal-ecs-animation-pipeline`. PR #22 remains open Draft. **NOT RUN** native build/CTest/CI green/Metal/GL/Vulkan/sanitizer/benchmark; finish all features before the one comprehensive native validation pass, per user.
- **Animation is ENTIRELY genre-independent:** no RTS/FPS/RPG/gameplay/weapon/network components or behavioral branches may enter `aiverselib/animation`, `engine/animation` (MotionWeave core), generic animation graph runtime or `engine/view`. Host adapters translate their own semantics to stable source ID+generation, publication epoch, immutable Model/Graph, authored named parameters and cosmetic cues. View must never start a second evaluator for a host-owned precomputed pose.
- New generic `aiverse::motionweave::rebindAnimationPresentationGraph(world, entity, immutableModel, nextGraph)` handles graph-only ECS hot reload for any native project. Requires same immutable Model and matching next graph Model. Safe optional named-state/clip snapshot, no stale mount/notify events, immediate old-pose invalidation, and one ordinary ECS graph-player restart (not two). The reference `apps/actor/client.cpp` now calls it; its game semantics remain exclusively in the host.
- `MotionWeaveSourceBridge` now invalidates old pose validity on ALL source asset identity changes and checks previous player health. Stage 146/147 cross-`forgetForReimport` snapshot additionally stores integer-only old compiled graph address, never dereferenced; same-Model/same-epoch compatibility requires the new graph address differ. Old and new Model generations/rig and logical generation rules remain strict.
- Editor Modeling and AnimationEditor keep generic standalone `AnimationGraphInstance` preview owners, not a second ECS animation system. The source bridge and View remain universal, even when an example host is named FPS or RTS. Next Stage 149: authoring/LOD/retarget/attachments, zero-ID/publication contract audit, then feature-freeze validation and distinct handoff. Never auto-merge/rebase/force-push diverged peer histories.



## MotionWeave / Universal View — Stage 149 source identity, LOD and attachment lifetime

- Read the [separate Stage 149 handoff](../../docs/agent-handoffs/animation-stage149-source-identity-lod-attachment-reimport-2026-11-19.md) before modifying generic View animation source identity, Model publications, LOD hysteresis or attachment draws. Feature branch `feature/universal-ecs-animation-pipeline`; source SHAs `0cb8162c`, `ce0576f2`, `7d147f48`, `f8b9791c`; Draft PR #22 NOT merged. Native CMake/CTest/Metal/GLES/Vulkan/sanitizers/benchmarks remain **NOT RUN** by feature-first/test-once instruction.
- Core MotionWeave and `engine/view` MUST NOT depend on genre or game modules. `MotionWeaveSourceBridge::sync` rejects source ID **zero** before structural changes; `View::update` rejects animated (Graph+Model) Object with zero ID before stepping animation. Anonymous graphless prepared/static draw packets still work. Do not manufacture ephemeral IDs from render-array indices.
- `forgetForReimport` tolerates duplicate IDs in one detach batch without canceling an already captured snapshot. Plain `forget` always cancels pending playback; `clear` discards everything. Same-Model graph recompile may preserve compatible named phases; a *different* Model requires genuinely changed NONZERO publication epochs, and mismatched address/epoch never inherits the old clock. Never access old Model/Graph after CPU retirement or transfer native/root-motion/notify state.
- Generic `View::LodSelection` resets when source generation/publication changes, selected visual LOD Model/epoch/threshold changes or level count changes; per-ID LOD state is cleared on either kind of `forgetSources`. Auto-generated `ModelAttachment` persistent draw IDs now include the parent source `animationModelGeneration`, so GPU/render caches cannot mistakenly treat a new publication as the same generated draw key; host explicit IDs are still host-owned. No new animation writers, no genre semantics.
- **Next Stage 150:** continue genre-neutral animation authoring, full LOD/attachment/retarget parity and current-host source protection; preserve separate staged handoff. Only after complete feature freeze run the user's coordinated native Mac full suite and repair failures. No unreviewed auto-rebase, merge or force push.



## MotionWeave / Universal View — Stage 150 LOD and precompiled socket contracts

- Continue from [Stage 150 handoff](../../docs/agent-handoffs/animation-stage150-complete-lod-signatures-compiled-sockets-2026-11-19.md). Animation feature branch `feature/universal-ecs-animation-pipeline`; source commits `5e23b438`, `76d4200a`, `91ee9db5`. PR #22 remains Draft. **NOT RUN:** native CMake/compiler/CTest, current green CI, real Metal/GLES/Vulkan, stress/sanitizers; user requires finish features before coordinated full validation.
- **No genre dependencies** inside MotionWeave, AnimationGraph, `engine/view` or reusable animation libraries. Host modules only provide source ID/generation, immutable Model, Model publication epoch, graph, parameters and presentation cues. Never tick the same actor graph twice.
- `View::LodSelection` now snapshots the FULL authored ModelLod revision vector: every model address (comparison-only), visual epoch, minDistance and retarget/compiled-plan identity, in addition to source logical generation, source publication, source/base Model pointers and hysteresis. Reset visual LOD hysteresis whenever any element changes, even an UNSELECTED level; no hash collisions or old pointer dereference. Per-source vector retention and comparison costs require the eventual crowd benchmark.
- For optional **compiled attachment sockets**, use `view::compileModelSocket(*sourceRig, sourceModelEpoch, socketName, socketIndex)` ONCE while the CPU rig is readable. Assign its shared immutable result to `ModelAttachment::compiledSocket`. The publication-aware `composeAttachment` used by `View::submitOne` refuses a mismatched Model, epoch or authored socket selector instead of using stale bone indices. Uncompiled sockets and previous aggregate initializers remain supported. Recompile bindings on Model publication/reimport, and never confuse the compiled binding with CPU/GPU lifetime ownership.
- Next Stage 151: expand shared animation authoring and publication of compiled retarget maps/socket bindings; retain per-stage handoffs and no genre logic. Comprehensive Mac validation and integration with diverged render/asset branches only after feature closure, without auto-rebase, force push or unauthorized peer edits.



## MotionWeave / Universal View — Stage 151 atomic appearance binding authoring

- Read [the separate Stage 151 handoff](../../docs/agent-handoffs/animation-stage151-transactional-presentation-authoring-2026-11-19.md). Implementation commits `6498458f`, `4be39275` on `feature/universal-ecs-animation-pipeline`; PR #22 remains Draft. The user's workflow is **finish features, then run one comprehensive native Mac test suite**. Stage 151 compiler, CMake/CTest, current-head CI green, Metal/GLES/Vulkan, sanitizer and performance **NOT RUN**.
- All animation and presentation APIs are **genre-independent**. New `AppearanceAssetRegistry::Asset::compilePresentationBindings` atomically compiles whole visual ModelLod retarget plans and CompiledModelSocket bindings from already published source and visual Assets. A failed LOD, invalid socket or repeated attachment index leaves last-good compiled `out` untouched. Hosts supply all authored choices and own Model snapshot lifetime.
- `CompiledPresentationBindings::apply(View::Object&)` checks exact source Model pointer/epoch and every named/indexed socket selector, without dereferencing retired Model pointers. It replaces the entire authored LOD+compiled socket configuration, clearing previous compiled socket caches before installing this revision's bindings; on mismatch the packet remains unchanged. No GPU lease or animation graph evaluator is created; `View::update` still owns its one presentation graph writer.
- Continue Stage 152 with actual native/editor pipeline adoption, universal animation graph authoring and full LOD/attachment/retarget parity. Never introduce RTS/FPS/gameplay dependencies into `engine/view`, MotionWeave or reusable animation libraries. Preserve per-stage handoffs; no unreviewed merge/rebase/force push of diverged peers.



## Animation agent reporting rule — user requested at Stage 151

After **every** further MotionWeave / universal animation implementation stage, the user-facing response MUST include a compact progress table with at least: subsystem, status (`implemented in source` / `partial` / `not implemented` / `not tested`) and remaining work. Do NOT label uncompiled code as verified, or describe existing but untested source as production-ready. Update the stage's standalone handoff with this readiness table or a scoped status checkpoint. Keep all core animation APIs genre-independent, commit the handoff separately, and follow the user's agreed comprehensive-tests-after-feature-freeze workflow.



## MotionWeave / Universal View — Stage 152 native published packet ownership

- [Standalone Stage 152 handoff + user-required readiness table](../../docs/agent-handoffs/animation-stage152-native-appearance-packet-integration-2026-11-19.md). Branch `feature/universal-ecs-animation-pipeline`, source commits `a55c4398`, `b1ffef20`, `a34001b7`; Draft PR #22. **NOT RUN:** native build/CTest/current green CI/Metal/Vulkan/GLES/sanitizers/benchmarks, per feature-first single-pass workflow.
- MotionWeave/View are COMPLETELY genre-independent. `Asset::VisualLodRequest::matchByName` is explicit opt-in generic name-based ModelPoseRetarget construction; nil mapping without opt-in remains invalid. `Asset::packetWithBindings` assembles a published View::Object with optional whole LOD/socket plans transactionally, no new graph evaluator, GPU ownership or gameplay semantics.
- Native reference host FPS now derives appearance fields from `characterAppearance->packetWithBindings` with guarded legacy fallback, then supplies only its precomputed pose/baked sample and source identity. **Crucial:** set `packet.graph.reset()` before passing any externally evaluated pose to generic `View::beginPreparedFrame` / `submitPackets`, avoiding double animation writers. No fabricated child assets/LOD bundles are attached in that host yet.
- ModelingWindow and AnimationEditor use independent generic preview AnimationGraphInstance, not AppearanceAssetRegistry, and remain to be integrated with authored LOD/socket composition when real GPU/model leases are available. Stage 153 should address concrete child-model authorship or editor integration, maintain exact source generations and per-stage separate handoff plus readiness table. Never inject FPS/RTS types into MotionWeave core, and do not auto-merge/rebase/force push peer branches.



## MotionWeave / Universal View — Stage 153 imported child source and read-lease contract

- [Separate Stage 153 handoff and mandatory status table](../../docs/agent-handoffs/animation-stage153-imported-child-attachments-read-leases-2026-11-19.md). Animation branch `feature/universal-ecs-animation-pipeline`, source commits `b4a63dfc`, `fd475ccd`, `d62b9482`. PR #22 remains Draft. Native CMake/compiler/CTest/CI green/Metal/Vulkan/GLES/sanitizer/perf **NOT RUN** under user's feature-first single coordinated test pass rule.
- MotionWeave and engine View are FULLY genre-neutral; no FPS/RTS/network/gameplay concepts in these common interfaces. Use `engine/view/ImportedAttachmentAuthoring.h` for real, provider-imported **static child Models** and compiled sockets when parent and all children live in the same `ModelResourceCache`. `importChild` calls native `ModelAssetProvider::load` and publishes immutable child Appearance Asset metadata; parent/child CPU Model and GPU resources remain PROVIDER-owned, not `shared_ptr<Asset>`-owned.
- `compile` validates parent and child models using owner-thread ModelReadLease while building genre-independent socket metadata. `prepare` obtains fresh per-model read leases for parent, LODs, children and returns move-only `Prepared` retaining those guards + material snapshots until AFTER the synchronous View submission. Dispose `Prepared` on the **cache owner thread** before source invalidation; this is **NOT** a GPU completion fence. Any stale/nonresident Model rejects output with no partial packet publication.
- Explicit `AnimationOwner::ViewEvaluates` vs `HostPrecomputed` prevents duplicate graph evaluation. HostPrecomputed clears packet.graph so caller supplies its already evaluated Pose/baked sample; ViewEvaluates requires a stable nonzero ID for graph-bearing assets. Child assets with their own animation Graph are intentionally rejected by the static attachment helper: submit a separate View Object with its own source ID and single player.
- No editor/FPS-specific authored child workflow was changed in this stage, only the common library. Stage 154 must integrate actual imported child/model authoring with real host-owned lifetimes and keep every subsequent implementation stage's handoff + status table. Native compilation/tests deferred per user request.



## MotionWeave / Universal View — Stage 154 ModelView imported attachment editor contract

- Read [Stage 154 standalone handoff](../../docs/agent-handoffs/animation-stage154-modelview-attachment-workflow-2026-11-19.md) and [ModelView attachments guide](../../docs/modelview-attachments.md). Source code commits `18b964b1`, `a8ce597b`, `d2c6f055`, `297966cd`, `7c043380`, `6305345d` on `feature/universal-ecs-animation-pipeline`. PR #22 remains Draft. Native compiler/CMake/CTest/current green CI/Metal/Vulkan/GLES/sanitizers and perf are **NOT RUN**, according to user's feature-first full-suite-last instruction.
- `apps/modelview/main.cpp` is the FIRST REAL native asset-authoring/preview consumer of `ImportedAttachmentAuthoring`. `--attach child.glb@SocketName` and `--attachments-file layout.json` import real static child Models into ModelAssetProvider, publish child AppearanceAssetRegistry entries, compile named sockets and render parent Animator precomputed pose+child ModelDraw through common `View::submitOne`. The Attachments ImGui window supports add, toggle, Detach, Rebuild and Save; changes publish at the NEXT pre-Device-frame owner boundary, after prior draw-scoped CPU ModelReadLeases release.
- Core MotionWeave/View has NO genre dependencies. ModelView existing Animator remains ONE owner of the parent pose; `HostPrecomputed` clears any Graph before View packet draw. Provider/ModelResourceCache retain CPU/GPU Model assets; per-frame `Prepared` owns only owner-thread short-lived read leases and material snapshots. Detach removes composition but does not destroy GPU-resident assets in-flight. For on-disk Model hot reimport, a separate GPU completion and lease-safe transaction is STILL needed; the current Rebuild only rebuilds layout over current cached revisions.
- This is **ModelView**, not yet AIVERSE Studio Modeling/AnimationGraph/Rig editor integration. Stage 155 should coordinate a correct editor-owned Model resource path, full attachment persistence and source reimport; never cross-borrow an unleased direct editor Model into the native ModelResourceCache. Continue a separate handoff and user-visible readiness table per stage, and do not auto-rebase/merge/force-push peer branches.



## MotionWeave / Universal View — Stage 155 Studio authoring and staged Model-reimport contract

- [Stage 155 handoff and required readiness table](../../docs/agent-handoffs/animation-stage155-studio-attachment-staged-reimport-2026-11-20.md), [Studio attachment guide](../../docs/studio-attachment-authoring.md). Code commits `37d866bc` (new auto-registered Studio window), `7f76a677` and `44237cd8` (Modeling/Graph navigation), `144dfc23` (GPU-device generation lease). PR #22 remains Draft on `feature/universal-ecs-animation-pipeline`. Native CMake/C++/CTest/current green CI/Metal/Vulkan/GLES/fence/sanitizer/perf are **NOT RUN**, per user's feature-first/full-tests-last rule.
- New `apps/editor/windows/AttachmentAuthoringWindow.cpp` uses a **dedicated** native `ModelAssetProvider` and `AppearanceAssetRegistry` to stage/reimport real source and child models before committing generic named-socket `ImportedAttachmentAuthoring` bindings. It MUST NOT borrow another editor panel's `unique_ptr<Model>` into this ModelResourceCache. The direct Modeling/Graph/Rig preview `AnimationGraphInstance` remains its own sole writer.
- Studio's new Look/Graphics **MotionWeave — Attachments** window supports project-relative parent/child paths, add/toggle/Detach, Load/Save JSON and an explicit **Reimport & Publish**. A COMPLETE new provider is built before any old session changes; a definitive `waitForResourceIdle()` is required before old GPU owner shutdown. This is **blocking** authoring, not a background reload, nor a native lifetime-less `Model*` replacement. On no GPU completion proof keep scratch/old provider alive (fail-closed leak) instead of freeing in-flight GPU handles. Bind every staged provider to `ed.gpuDeviceLease()`.
- This Studio tab currently AUTHORS/VALIDATES but does not render child Models in a Studio 3D viewport or save live scene prefabs. The earlier ModelView tab still has real visual attachments but no source-file hot-reimport beyond cached-layout rebuild. Next Stage 156: safe independent 3D preview with single graph owner, GPU fence-based retirement, ModelView source hot reimport and further generic retarget/LOD parity. Add separate handoff and **user-visible readiness table** after each step; never put RTS/FPS/other genre semantics in MotionWeave or View.


**Stage 155 correction:** source commit `6074a10c7c8f6d859db7568c01db0fb7f9b32303` schedules Studio `Reimport & Publish` to the next `EditorWindow::update` BEFORE ImGui window draws, rather than waiting on GPU inside the button's `draw()` callback. Verify the actual graphics Device-frame ownership and blocking GPU idle semantics in the eventual native build; source readback does not establish runtime correctness.


## MotionWeave / Universal View — Stage 156 Studio preview and deferred resource-owner contract

- Read [Stage 156 independent handoff and readiness table](../../docs/agent-handoffs/animation-stage156-studio-attachment-preview-deferred-retirement-2026-11-20.md). Branch `feature/universal-ecs-animation-pipeline`, source commits `ff2d5e7d` and `9a3f5cd1`. PR #22 is Draft, not merged. Native compiler/CMake/CTest/current CI green/Metal/Vulkan/GLES/sanitizers/benchmarks **NOT RUN** per the user's finish-functions-before-final-tests workflow.
- The **Studio Attachments** window owns a dedicated renderer, offscreen Viewport and independent ModelAssetProvider parent+real imported children. It samples a simple preview clip from that owner, composes sockets with `ImportedAttachmentAuthoring::prepare(...HostPrecomputed)`, and invokes common `View::submitOne`; the existing Modeling/Graph/other genre hosts are never borrowed or double-ticked. CPU read leases stay alive through synchronous Renderer3D rendering; imported Models/texture lifetimes and GPU target retirement remain host-owned.
- Studio reimport now publishes a successful NEW independent provider without `waitForResourceIdle` at every swap; prior providers and failed scratch uploads go to `retiredSessions_` (max advisory 8 before a full GPU-idle cleanup). **This is bounded deferred ownership, not a fully GPU-fence-driven, zero-stall or zero-leak solution.** `ModelAssetProvider::shutdown` still mandates full idle. On unavailable completion, retain the old owner rather than destroy in-flight GPU assets. At shutdown Editor already proves idle. Avoid unnecessary model copies and do not mix separate Device generation leases.
- Stage 157: safely reimport changed source files into ModelView using staging and complete Animator/provider rebind; design genuinely per-provider GPU token retirement, advanced morph/rig and Studio scene authoring. Keep animation core entirely genre-free; after every subsequent stage commit standalone handoff and print a status table. Never claim CTest/Metal/GLES/Vulkan passing until actually run.



## MotionWeave / Universal View — Stage 157 atomic ModelView disk reimport

- Continue from [Stage 157 standalone handoff + readiness table](../../docs/agent-handoffs/animation-stage157-modelview-atomic-model-file-reimport-2026-11-20.md) and [ModelView attachments user guide](../../docs/modelview-attachments.md). Stage 157 source commits `20188ec0` (replaceable native owner), `dd153a91` (shared layout compiler), `7f8f0473` (staged entire-scene disk reimport), `73b6d14b` (watcher/UI/retirement), `4e92ec50` (failed idle quarantine), guide `61a9512d`. Feature branch `feature/universal-ecs-animation-pipeline`, PR #22 Draft. **NOT RUN:** CMake/C++/CTest/current green CI/real Metal/Vulkan/GLES GPU, sanitizer/benchmarks.
- Native ModelView reimport must NEVER replace a single parent Model* while `Instance::Animator` and published compiled socket models borrow the old source. Stage a NEW `ModelAssetProvider`, replacement `Instance` Animators, `AppearanceAssetRegistry` and ALL imported child/compiled socket bindings as ONE complete generation; only publish when all succeed. Compatible clip name + normalized layer0 phase is the only portable Animator continuity. Missing clip restarts at bind pose. No gameplay state, root motion or native solver transfer.
- UI **Reload model files** and `--watch-model-files` (once-per-second render-owner timestamp polling) schedule whole reimport before `Device::beginFrame`. Old `RetiredNativeScene` retains parent Animator instances, source/child appearance metadata and provider-owned GPU resources until explicit GPU idle proof; advisory cap 8, full shutdown barrier, fail-closed quarantine on unavailable proof. GPU tokens are NOT implemented for complete provider shutdown; do not claim zero-stall or real GPU validation.
- MotionWeave, common View, retarget/attachment components MUST remain genre-free and have exactly one graph/pose evaluator per animated source; ModelView precomputes pose and sends `HostPrecomputed` with graph null. **Next Stage 158:** true GPU-token provider retirement, complex morph/rig mapping, animated children, scene/prefab persistence. Follow user's complete-function-first, final coordinated Mac tests, and separate per-stage handoff + readiness table. Do not rebase/merge/force-push diverged peer branches without integration review.


**Stage 157 final correction:** `aa3f2300843610374fd3a393ded02f8d82d28624` activates provider-backed ModelView reload on `--watch-model-files` even without authored child attachments. The same staged provider+Animator swap works for an empty compiled socket layout. Source readback only, not a passing native test.

## MotionWeave / Universal View — Stage 158 attachment document and transforms

- Read [Stage 158 independent handoff / readiness matrix](../../docs/agent-handoffs/animation-stage158-universal-attachment-layout-transform-2026-11-20.md) and [generic attachment layout JSON schema](../../docs/attachment-layout.md). Commits `fa6d5667`, `f016d19a`, `da19d85e`, `ff173710`, `2dc8d06d`, `29ab06b6`, `e900fa82`, `ecd222d3` on `feature/universal-ecs-animation-pipeline`. PR #22 remains Draft/unmerged. Native CMake/C++/CTest/current CI green/GPU/ASan-TSan/VRAM-perf **NOT RUN** under user feature-first single-suite policy.
- Shared `engine/view/AttachmentLayout.h` defines completely genre-free `AttachmentLayoutItem` with `model`, `socket`, `enabled`, and full affine `render::mat4 local` + `childWorld`. `AttachmentLayoutCodec::read` is last-good transactional and rejects missing/invalid names, nonfinite, malformed or non-affine 16-number matrices; missing transform fields are identity for legacy files. `write` validates and serializes all transforms as column-major. It has NO filesystem/GPU/ECS/graph ownership.
- `ImportedAttachmentAuthoring::childFromLayout` is the canonical genre-neutral translation from authored item plus published child Appearance snapshot into a compiled imported child request. ModelView and Studio use the shared codec + runtime mapper; ModelView can open a parent directly from a serialized attachment JSON file; Studio edits local and child affine basis and offsets. The host STILL owns Model/GPU/texture leases, project paths and single-writer animation source identity.
- Stage 158 does NOT implement scene/prefab ECS instantiate/restore, child animations or tokenized nonblocking ModelAssetProvider shutdown. GPU audit: `ModelResourceCache::shutdown` and image rollback drain require full idle; do not treat a completed token as authorization to invoke unchanged shutdown without blocking or prove other queues safe. Stage 159 should close actual ECS prefab/scene runtime and graphics ownership. After each stage, write separate handoff and **user-visible readiness table**. Do not merge/rebase/force-push unrelated concurrent branches; Mac full suite only after feature freeze.

## MotionWeave / universal ECS attachment scenes — Stage 159

- [Stage 159 standalone handoff and mandatory status matrix](../../docs/agent-handoffs/animation-stage159-presentation-ecs-attachment-prefab-restore-2026-11-20.md). Source commits `b0266c3d` and `1f35c040` on `feature/universal-ecs-animation-pipeline`; PR #22 remains Draft. Native build/CTest, current passing CI, Metal/Vulkan/GLES, ASan/TSan/fence/performance **NOT RUN**; user's feature-first single comprehensive Mac pass is still pending.
- `engine/view/EcsAttachmentScene.h` is a **genre-independent presentation ECS bridge**, NEVER a default authoritative gameplay/world simulation. Its `SceneAttachmentRootComponent` attaches to the host-owned parent Entity; `SceneAttachmentChildComponent` adds one real child Entity per authored layout entry, even disabled, with parent generation ID, authored index, unique instance revision, model/socket, enabled and full `local/childWorld` matrices. Parent Entity must remain owned by host.
- `EcsAttachmentScene::publish` validates the entire JSON/matrix layout and named bones/published model/cache leases BEFORE making ECS children; commits a revised root only after candidate children exist; destroys ONLY old revision-matching child handles. Failed preflight/creation preserves previous instance/root; no concurrent structural World changes or COW gameplay snapshot use. `restore` rehydrates fresh child Entity handles from pointer-free attachment JSON; `save` emits ONLY source-neutral JSON, never serialized raw Entity IDs/Model pointers/GPU handles. `valid/prepare` reject stale destroyed/reused parent or child handles before HostPrecomputed View submission. `forget` removes only the exact owned root/children, NEVER the parent or foreign entities.
- Studio now owns an independent presentation `World` in each attachment Session, builds its parent and real child entities during staged asset publication, uses `EcsAttachmentScene::prepare` in the 3D preview, and calls `forget` before old provider resource retirement. Parent preview Animator remains the SINGLE pose owner; static children never receive a graph player.
- The peer `engine/scene` SceneLoadCoordinator is **NOT IN THIS BRANCH** (GitHub directory returned 404). Do not pull/auto-merge/force-push unrelated scene branches merely to claim automatic scene runtime integration. Stage 160 requires reviewed adapters at prefab activation/unload/restore boundaries, stable child source identity, and remaining GPU-token/retarget work. Maintain separate handoff and user-visible readiness table every stage; final Mac native tests only after all features close.

## MotionWeave / Universal View — Stage 160 stable child identity and scene host lifecycle

- Start with [the Stage 160 independent handoff/status table](../../docs/agent-handoffs/animation-stage160-scene-attachment-host-stable-identity-2026-11-20.md) and [SceneAttachmentHost native integration contract](../../docs/scene-attachment-host.md). Source commits `a981b9d1`, `ea24e0b2`, `42377b45`, `6d175d17`, `8089ac28`, `7dfa1d81`, `e1369058`, `b66b40e5`, `64896de8`, `d1d136ac` on `feature/universal-ecs-animation-pipeline`; PR #22 is Draft. **NOT RUN:** native Mac compiler/CTest/current green CI/Metal/Vulkan/GLES/ASan-TSan/VRAM/perf.
- Shared `AttachmentLayoutItem` appends optional `id` for a child authored key (nonempty, unique in one document, <=128 characters). Legacy positional entries without an ID remain valid. `AttachmentLayoutCodec` verifies duplicates/type/length transactionally before replacing the old authored document. Studio/ModelView retain these IDs through authoring and import; ModelView catches invalid Save BEFORE truncating valid JSON and validates full layout before GPU imports.
- `SceneAttachmentHost` is genre-neutral and bound to ONE cosmetic presentation `World`, NEVER to authoritative `Simulation::world()`. `activate` maps `{nonzero scene instance ID, persistent object key}` to a host-supplied visual parent, validated imported Model/socket/affine child layouts and real `EcsAttachmentScene` entities. `deactivate/unload/clear` delete only owned child entities, not the host parent/gameplay. `saveScene` exports pointer-free authored keys, never serialized ECS handles. `resolveChild(scene,object,childId)` looks up a FRESH valid-generation Entity after each restore/reimport; old Entity handles MUST NOT be cached.
- Studio attachment preview now uses the new host adapter (`{1,"preview"}`) and still owns its ModelAssetProvider, separate preview World and one host pose writer. New scene source branches identified: `feature/scene-runtime-multiworld` `SceneLoadCoordinator::SpawnPrefab`, `feature/ecs-static-prefab-scene-integration` `PrefabStaticSceneBinding`. Neither branch was merged/modified and `engine/scene` is ABSENT from animation branch. The future native callback adapter must map the authoritative SceneObjectAsset::id to an EXTERNAL visual parent and call `SceneAttachmentHost::activate` only at a presentation structural barrier, with unload/clear before GPU Model release.
- DO NOT label SceneLoadCoordinator direct binding, independently animated child Graph sources, or complete GPU-token ModelAssetProvider shutdown as done. Stage 161 should implement explicit child source identity/one-graph-writer and coordinate reviewed cross-branch integration. Native full testing only after actual feature closure; every stage requires separate handoff and **user-visible readiness table**.

## MotionWeave / Universal View — Stage 161 independent animated child source contract

- Start with [Stage 161 handoff and readiness matrix](../../docs/agent-handoffs/animation-stage161-independent-animated-child-graph-sources-2026-11-20.md) and [native animated scene attachments guide](../../docs/animated-scene-attachments.md). Feature branch `feature/universal-ecs-animation-pipeline`, source commits `7fa7cba2`, `5efa0a99`, `36a1508f`, `04778255`, `d3fab4d1`, `cc572856`, `42849691`, `1671c702`, `5f4b6b93`, `55bab054`, `ed90f778`. PR #22 Draft, unmerged; native CMake/compiler/CTest/current green CI/Metal-Vulkan-GLES/ASan-TSan/GPU fault/performance **NOT RUN**.
- AttachmentLayoutItem appends `animated=false` and `animationGraph` asset key. Enabled animated entries MUST have stable unique `id` and nonempty Graph path. Stage 159 EcsAttachmentScene still instantiates a child ECS Entity but MUST NOT submit it as a static parent-pose socket ModelAttachment. Static children remain the previous code path; animated child requires its OWN published immutable child Model+Graph with nonzero publication epoch and stable scene/object/child source identity.
- The new `view::AnimatedSceneAttachmentSources` owns dedicated independent MotionWeave presentation ECS `World` and `MotionWeaveSourceBridge`. Call `sync` exactly ONCE on the presentation owner thread with full child source input span BEFORE any rendering, while parent/child models are cache-read-leased. Every child has monotonic source ID and current ECS Entity.packed() logical generation; reimport restarts the correct source. `prepare` verifies model epochs, named parent socket, current parent-child ECS identity and child's sole evaluated Pose; returns move-only parent/child ModelReadLease and a GRAPHLESS `View::Object`. NEVER call View::update on those prepared child objects or run the same child Graph a second time; use an isolated child render-only View to avoid shared visual-ID cache collision with parent.
- Studio now publishes real animated child Model+Graph snapshots using `AppearanceAssetRegistry::Request.animationGraph`/graphReader; its `EditorWindow::update` steps all child players exactly once before ImGui draw, while 3D viewport only consumes graphless prepared child packets and the existing parent pose. Clear the child source bridge BEFORE replacing old Model/Graph provider generations. Missing/bad Graph fails staged publication and preserves last-good session.
- ModelView only saves/loads new child fields and deliberately rejects enabled animated children rather than incorrectly drawing them static; it needs its own child source host in Stage 162. SceneLoadCoordinator direct binding on other branches, fully GPU-fenced provider shutdown, advanced morph/skeleton retarget and native validation remain incomplete. Keep shared animation genre-independent, one writer per animation source, independent stage handoff and user-visible readiness table after every stage.

## VIVID universal digital humans (2026-11-19)

**Feature branch:** `feature/vivid-digital-humans`. **Canonical contract:** `docs/vivid.md`.
**Mandatory stage-by-stage handoff:** `docs/agent-handoffs/vivid.md`.
**Local ownership:** `engine/character/vivid/AGENTS.md`, `engine/character/vivid/*`, `tests/vivid/*`.

VIVID is genre-independent and presentation-only. It provides a pure C++20 facial
controller (`AIVERSE::vivid`), `AIVERSE::vivid_render` legacy morph binding
and `AIVERSE::vivid_gpu` extended sparse morph compute.
MotionWeave owns the final presentation skeleton pose and final graph/retarget output.
VIVID applies optional facial channels afterwards. Do not duplicate MotionWeave
workers, IK, animation graphs or LOD policies. Never alter the legacy eight-target
renderer ABI without a staged GPU parity test. Every completed stage MUST have
a separate committed handoff with SHA, executed tests, risks, and next step.

## MotionWeave + VIVID combined Studio checkpoint (2026-11-20)

Integration branch `integration/motionweave-studio-facial-stage184`; durable status: `docs/agent-handoffs/motionweave-vivid-integration-2026-11-20.md`. Code `4a719af8c1c5a97b381c768155e28fd858877903` closes Studio facial preview shared-owner adoption: ModelAssetProvider takePrepared/publishPrepared allows pre-GPU rig validation; one Animator, async CPU import, frame ModelReadLease, renderer cache invalidation and fenced retirement. Keep project texture caches isolated and stale CPU revisions unpublished. Do not regress to direct per-bind upload/release or claim all backend/visual parity from scoped Metal tests. User requires all builds/logs/artifacts on `$BUILD_VOLUME/AIVERSE-builds/motionweave-vivid/`. See Studio handoff 84 and actual passing commands in the joint log.

## MotionWeave captured walk — loops, stance data, run-time stance lock (2026-11-30, branch `museum/mh-full`)

- `retargetBvhWalkCycle` finds the single gait period first; `BvhWalkCycleOptions::cycles` (1..4) then
  closes the loop on that many whole cycles (±10 %), never on a half step; too short a capture throws.
  `humanMocapWalk` asks for 2 cycles and falls back to 1. Stance detection uses a ±`stanceWindowSeconds`
  velocity window, joins planted runs split by short gaps and smooths the weights (CMU 120 Hz marker
  noise made the stance flicker and the baked lock re-anchor mid-stance).
- Results carry `stance[2]` / `keyTime` (and `HumanMocapWalk::legs`). `BvhWalkStanceLock` is the run-time
  adapter for hosts that turn the root along a path: it holds planted ankles in world space with the existing
  `solveTwoBoneIK`, correction capped by `maxOffset`. It is not a second contact solver: graph-driven
  characters keep using `AnimationContacts`.
- Handoff with measurements: `docs/handoffs/museum-mh-full-2026-11-30.md` (stage B).

## MotionWeave captured walk — seam cross-fade, full stance hold, toe pivot, loop metric (2026-12-05, branch `feature/walk-cycle-dec05`)

- Measure before changing walk code: `render::measureWalkLoop` (`engine/render/WalkLoopQuality.h`) and
  `aiverse_vivid_mocap_walk_measure <bvh-dir> [--dump DIR]` (CMU clips staged by `tools/renderbench/museum_mocap.py`,
  never committed). Compare against the `previous` configuration it prints (ankle-only lock, lock = stance weight,
  linear closure); do not tune a metric threshold to make a configuration pass.
- `retargetBvhWalkCycle` defaults: `loopBlendSeconds` 0.25 (cross-fade into the pre-loop frames; the search keeps that
  lead-in), `lockFullAt` 0.5 (planted keys held fully), `lockToes` on (toe pivot after heel-off; toe ground level from
  the walk, not the rest frame). Results carry `toeStance`, `toeNode`, `toeLocal`, `seamBlendKeys`.
- `BvhWalkStanceLock` (run-time, curved paths) still holds ankles only; a run-time toe pivot is not implemented.
- Handoff with Mac measurements: `docs/agent-handoffs/motionweave-walk-cycle-loop.md`.

## Motion Director — guided animation (release 4.1.0, started 2026-12-12)

Editor-side guided animation in the spirit of a sequencer plus constraint-driven motion generation: timeline tracks,
effector target points, spline root paths, key poses, retarget to the project skeleton, and an abstract **motion
provider** (input: prompt, path, key poses, targets, duration; output: skeleton clip). No learned model ships yet; the
built-in `director.stub` provider will interpolate poses, follow the path and solve targets with the existing IK.

Owner rules:
- Lives under MotionWeave: `engine/animation/director/` (header-only core), tests `tests/animation/motion_director_*`,
  manifest `docs/features/motion-director.json`, handoffs `docs/agent-handoffs/motion-director-*.md`.
- Reuse, do not fork: clips/sampling (`engine/render/Animation.h`), `solveTwoBoneIK`, `FullBodyIK`, `AnimationRig`,
  `AnimationContacts`, `PoseInertialization`, `GenericRetarget` / `HumanoidRetarget`, the Studio animation timeline and
  the `animation_*` authoring transaction. Curve formulas come from `engine/core/CurveKernels.h`, shared with the
  deterministic `FixedCurves.h` (whose results stay bit-identical; `animation_motion_director_core` pins them).
- Presentation only: float math, never simulation state, never a genre dependency.
- Build flag `AIVERSE_MOTION_DIRECTOR` (CMake, default ON since 4.1.0; OFF in 4.0.0): gates editor operations, MCP tools
  and the Studio panel. An OFF build drops them and otherwise behaves the same (`animation_motion_director_flag_off`). The header-only core and its tests build in every configuration.
- Stage plan: G0 manifest/roadmap/schema; G1 core document, root path, track sampling; G2 `MotionProvider` + registry +
  stub; G3 retarget/bake, editor ops and MCP `motion_*`, skill; G4 Studio sequencer panel; G5 viewport gizmos for path
  points and targets via InputFlow; G6 GPU twin of batched frame evaluation (tolerance, presentation); G7 external
  provider plugin example, docs, demo, captures.

GPU twin table:

| Algorithm | Status | Reason |
|---|---|---|
| `MotionPath::build` arc-length table | `GPU-TWIN: exempt` | Editor authoring: one path per edit, at most 1024 × 16 samples, rebuilt only when a point moves. |
| Sequence track sampling (`sampleRoot`, `sampleEffector`, `keyPoseBlendAt`) | control code | Per-frame lookups, no bulk work; the bulk per-frame pose solve gets its twin in G6. |
| `StubMotionProvider` frame evaluation (clips + key poses + root + IK per frame), CPU reference `evaluateStubFrame` | twin `GpuMotionEval.h` (`animation.director_frame_eval`, Tolerance) | One thread per frame, same steps as the CPU (clip sampling step/linear/cubic, key-pose overrides + blend, root, FK, translate / two-bone IK / rotation effectors). Bounds: translation ≤ 1e-4 m, rotation ≤ 0.02°, scale ≤ 1e-5; measured on lavapipe/llvmpipe 0 m / 0.0063° / 0. Tests `aiverse_motion_director_gpu_{vulkan,gles,metal}`. |

Provider rules (G2): providers implement `MotionProvider` (`engine/animation/director/MotionProvider.h`) and register in
`MotionProviderRegistry`; `generateMotion` validates the sequence first. A provider reports every constraint it measured
(`ConstraintReport`) and never hides a missed target. Unresolved bones or clips are errors, not silent skips. The stub
resolves bones by hierarchy path, unique name or humanoid role (when the request has no roles it calls the host's
`MotionRequest::suggestRoles`; editor ops plug in `lib::animation::suggestHumanoidRoles` — the engine never includes
`libraries/`, see layer check),
moves pelvis/root targets by translation and limb targets with `render::solveTwoBoneIK`.

Editor operations (G3, only with `AIVERSE_MOTION_DIRECTOR=ON`): `apps/editor/core/MotionDirectorOps.cpp`. Sequences are
stored as `<project>/motion/<name>.motion.json` = `{revision, document, undo, redo}` (history 32). `motion_generate` and
`motion_retarget` write clips into an authoring model only through the existing `modeling_edit` transaction (model
revision required, undo works); `dryRun` previews constraint errors without writing. Retarget reuses
`HumanoidRetargeter` (auto when both rigs have Hips and ≥10 suggested roles) or `GenericRetargetMap` (bone paths +
aliases). Shared pose → clip → authoring JSON conversion: `engine/animation/director/ClipBake.h`. With the flag OFF none
of these sources are compiled and `tools/list` has no `motion_*`; since the flag defaults ON (4.1.0) the family
`motion_director` is part of the MCP baseline in `tools/mcp/audit_registry.py`.

Studio (G4): panel id `motion_director` (`apps/studio-web/src/panels/MotionDirectorPanel.tsx`), group "animation",
on-demand (not in the default dock). It is gated: `nestedDock.ts` `GATED_PANELS` keeps it out of menus, the palette,
"Add Tab" and the panel inventory until `studio.ops {panel:"motion_director"}` returns operations, i.e. only in builds with
the flag ON. Native allowlist: group `motion_director` in `apps/studio-native/StudioTools.h` (`motion_providers` and
`motion_generate` with `dryRun` are read-only for Studio history). The timeline is the generic
`SequencerTimeline.tsx` (lanes of keys and ranges, scrub, click-to-select, arrow/Shift+arrow nudge by frames, Delete);
lane semantics live in `motionDirectorModel.ts` so camera, cutscene and event tracks reuse the same component. Keys are
edited as ordinary widgets (no pointer gesture resolver; viewport gizmos come with InputFlow in G5). Edits stay a local
draft until Save (`motion_set` with `expectedRevision`); undo/redo are the sequence history ops. The top-down overlay
uses `motion_sample` on the unsaved draft. Generate runs `motion_generate` (dry run report, then write with the model
revision).

AI and external providers (G7): the editor registers `director.stub`, `neural.locomotion` (SYNAPSE,
`NeuralLocomotionProvider.h`, target `aiverse_neural_motion`; `providerParams.model` is a project-relative `.onnx`,
resolved inside the project, absolute or escaping paths refused) and external providers from manifests
`*.provider.json` in the user's provider home (`AIVERSE_MOTION_PROVIDER_HOME`, else `~/.aiverse/MotionProviders`,
`%LOCALAPPDATA%\AIVERSE\MotionProviders`). Projects never carry provider commands; `AIVERSE_STUDIO_SAFE_MODE=1` loads
none; ids `director.*` / `neural.*` are reserved. The adapter `ExternalMotionProvider.h` speaks protocol
`aiverse.motion/1` (request JSON on stdin, reply `{"ok", "clip", "notifies"}` on stdout); the engine never starts a
process: the host passes a runner (editor: `shellOpen` without a console window, request in a temp file, watchdog for
timeout/cancel, 64 MB reply cap). Every non-stub clip is measured by the host with `StubMotionProvider::audit` (same
tolerances as the stub), so a provider cannot report a missed target as met; `motion_generate` returns `audited`.
`motion_providers {reload}` rescans manifests and lists `external` + `externalErrors`. Example provider:
`examples/animation/motion-provider/` (`sway_provider.py`, `sway.provider.json`). Studio: provider picker with Rescan,
capability badges, external badge, neural model/speed fields, JSON parameters box; the report says when Studio measured
the clip.

## Video mocap (MIMIC) — motion capture from ordinary video and a webcam (release 4.2.0, started 2026-12-12)

Owner: MotionWeave. Branch `claude/project-thread-3361bp`. Manifest `docs/features/video-mocap.json`, roadmap
`motionweave/video-mocap` (target 4.2.0). Working name MIMIC.

Rules:
- Code lives in `engine/animation/capture/` (header-only, namespace `aiverse::animation::capture`). Presentation data:
  float, no simulation state, no fixed point. GPU twins are compared by stated tolerance.
- The engine never includes `libraries/`: humanoid roles and retargeting come in through hooks (as
  `director::MotionRequest::suggestRoles`); editor ops and tests plug in `lib::animation` functions.
- Pose estimation (C7): `PoseEstimator.h` is the in-engine backend interface and registry (`registerPoseEstimator`,
  `createPoseEstimator`, string options as from MCP / Studio). Built-in backend `neural` (`NeuralPoseEstimator.h`,
  needs AIVERSE::neural): top-down network through SYNAPSE with presets `rtmpose-coco17`, `rtmpose-halpe26`,
  `rtmw-wholebody133` (face 68 + hands), `vitpose-coco17`; the ONNX file is the project's own (nothing downloaded or
  shipped); the crop tracks the previous frame's keypoints (no detector). External estimators are not backends:
  they write a keypoint file for `parseLandmarkJson` (MediaPipe, raw sets, OpenPose); the reference sidecar is
  `tools/mocap/mediapipe_landmarks.py` (MediaPipe Tasks Pose Landmarker, world or image landmarks). Only
  Apache-2.0-class models (RTMPose / RTMW, MediaPipe); no SMPL.
- Video (C7): `CaptureVideo.h` `captureFromVideo` drives an estimator over REEL `video::VideoFrameReader` (needs
  aiverse_video), honours the track's display rotation and returns an image-space track (+ face / hands for whole
  body). Image side in `PoseImage.h` (crop tensor, heatmap / SimCC decoders) with GPU twins `GpuPoseImage.h`.
  Webcam live preview goes through the normal MotionWeave pose source; it is not an InputFlow action.
- Editor ops/MCP/Studio panel are hidden behind CMake flag `AIVERSE_VIDEO_MOCAP`; its default follows
  `project(AIVERSE VERSION)` (OFF below 4.2.0, ON from 4.2.0, no manual flip at release); OFF must not change behaviour.
- Editor ops (C8, `apps/editor/core/MocapOps.cpp`, registered only with `-DAIVERSE_VIDEO_MOCAP=ON`):
  `mocap_estimators`, `mocap_list`, `mocap_import` (keypoint file or inline `document` + optional face file), `mocap_estimate` (project
  video + estimator `neural` with `options.model` / `preset`; start/end/stride/maxFrames), `mocap_get` (summary, frames
  as flat xyz + confidence, at most 600 per call), `mocap_process` (clean → lift 2D → ground/contacts/foot lock, reports
  per step; `feet.hipCentred` defaults on for MediaPipe / raw landmark files, whose world points are hip-centred),
  `mocap_solve` (onto an authoring model via `modeling_edit`, `expectedModelRevision` unless `dryRun`; roles from
  `lib::animation::suggestHumanoidRoles` or given; optional `sequence` + `expectedSequenceRevision` appends a Motion
  Director reference clip, needs `AIVERSE_MOTION_DIRECTOR`). Captures: `<project>/mocap/<name>.landmarks.json` (native
  format + `mimic` meta: origin, file, detected, steps) and `<name>.face.json`. All paths project-relative, names
  `[A-Za-z0-9_-]{1,64}`; no operation starts a process (sidecars are run by the user).
  Tests: `animation_video_mocap_ops` (flag ON, aiverse_modeling CLI), `animation_video_mocap_flag_off` (OFF, aiversemcp).
- Studio panel (C9): `video_mocap` (`apps/studio-web/src/panels/VideoMocapPanel.tsx`, pure helpers
  `videoMocapModel.ts`, Node test `tests/videoMocap.test.mjs`), gated like Motion Director: hidden unless
  `studio.ops {panel:"video_mocap"}` lists ops (native group in `apps/studio-native/StudioTools.h`). It shows the video
  picture (`mocap_frame`, display rotation, PNG data URL) under the skeleton overlay coloured by confidence, per-joint
  confidence and coverage, timeline lanes (planted feet from `mocap_get contacts:true`, frames without a person, frames
  with few joints) on the shared `SequencerTimeline`, process / solve / sequence controls and a webcam preview:
  pictures go to `mocap_estimate_picture` (session keeps the estimator's person tracking; at most 4 sessions; 8 MiB
  picture cap; nothing written), recordings are saved through `mocap_import document`. The webcam is a media source,
  not an input device: no InputFlow action involved; the timeline uses ordinary widget editing.
- Live camera (after REEL V3 CameraCapture): `LiveCapture.h` (`LiveMocap`: one estimate per newest picture, causal One
  Euro output, raw recording; `pumpCamera`), op `mocap_record_camera` (device or `file:<video>`, at most 60 s, writes an
  image-space capture). Catalog row `animation.capture_live` (exempt: streaming control).

Stages: C0 plan/roadmap/manifest; C1 landmark sets, `LandmarkTrack`, JSON import, cleanup + One Euro, bone lengths;
C2 rotation solver + canonical clip bake + retarget hook; C3 foot contacts, ground, root path, foot lock; C4 2D→3D
lifting; C5 face (52 channels in vivid::Channel order → VIVID FaceController Tracking layer / FacialControlRig parameters; LipSync stays on the FaceController Speech layer) and fingers (21-point hands → rig finger chains); C6 GPU twins (Vulkan/GLES/Metal) +
twin catalog/profiler; C7 `PoseEstimator` backends; C8 `mocap_*` ops/MCP + Motion Director reference clip; C9 Studio
panel (video overlay, confidence, contacts, webcam live); C10 docs, skill, examples, captures, devlog, web demo.

GPU twins live in `engine/animation/capture/GpuCapture.h` (one body per kernel, Vulkan / GLES 3.1 / Metal), checked by
`tests/render/video_mocap_gpu_fixture.h` (CTest `video_mocap_gpu_vulkan` / `_gles` / `_metal`, label ANIMATION).
Measured on Vulkan lavapipe (stage C6): LOESS 1.1e-5 m on a 162k-frame clip (4.4e-3 px on an image track), bones
7e-7 m, lift scale exact, body solve 3.6e-5°, fingers 4.4e-5°, hips exact, face channels exact, face smoothing 1.2e-7,
foot lock 1.3e-6 m.

| Step (catalog id) | GPU twin | Stated tolerance |
|---|---|---|
| Offline LOESS smoothing (`animation.capture_loess`) | frame × joint; fit in tau / h so float matches the CPU's double | ≤ 1e-4 m / 2e-2 px |
| Bone-length normalisation (`animation.capture_bone_normalize`) | per frame | ≤ 1e-4 m |
| Lifting frame scale (`animation.capture_lift_scale`) | per frame | relative ≤ 1e-5 |
| Rotation solver (`animation.capture_pose_solve`) | per frame: roles, limbs, FK, hips translation | ≤ 0.01°, ≤ 1e-4 m |
| Fingers (`animation.capture_fingers`) | per frame × hand, after the body solve | ≤ 0.01° |
| Face channels from 68 points (`animation.capture_face_channels`) | per frame | ≤ 1e-4 |
| Face smoothing (`animation.capture_face_smooth`) | per frame × 4 channels | ≤ 1e-4 |
| Foot lock + knee IK (`animation.capture_foot_lock`) | per frame × foot (targets from the CPU) | ≤ 1e-4 m |
| Live One Euro, outlier medians, gap runs (`animation.capture_one_euro`) | `GPU-TWIN: exempt` — per-joint recurrence over time / selection | — |
| Lifting near/far search, limb calibration (`animation.capture_lift_search`) | `GPU-TWIN: exempt` — each frame depends on the previous one, discrete choice; percentiles | — |
| Pose crop → NCHW tensor (`animation.capture_crop_tensor`) | per tensor pixel, display rotation, RGB / BGR | ≤ 1e-4 |
| Heatmap / SimCC decode (`animation.capture_heatmap_decode`, `animation.capture_simcc_decode`) | per keypoint, first maximum | ≤ 1e-4 px, equal scores |
| Ground fit, contact hysteresis, root integration, lock targets (`animation.capture_contacts`) | `GPU-TWIN: exempt` — sequential in time, one point per frame | — |
| JSON import (LandmarkJson.h, FaceJson.h), sidecar protocol, live camera loop (LiveCapture.h), ops | `GPU-TWIN: exempt — I/O and control` (rows in ComputeTwinCatalog.h) | — |

Rig and hand bind data are packed once per solve on the CPU (`gpuPackRig`, `gpuPackFingerRig`); rigs above 256 bones
use the CPU path. Rotations are compared with the angle of `a * conj(b)` in double (a float `acos(dot)` bottoms out at
0.04°). Container note: GLES runs in the cloud container after `apt-get install libegl1 libgles2 libegl-mesa0
libgl1-mesa-dri libegl-dev libgles-dev` (Mesa surfaceless); Metal needs the Mac gate. Measured C7: pose image twins
exact on Vulkan and GLES (36 crops, 4 rotations; decoders on 17 heatmaps and 133 SimCC keypoints).

Plan document: https://claude.ai/artifact/7fuLCHDLoB74RPpXHTWDzq
