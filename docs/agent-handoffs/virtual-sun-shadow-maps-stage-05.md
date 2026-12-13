# Virtual sun shadow maps — Stage 05: stable projection and resolved-depth feedback

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Implementation commit: `869f2bfeb078900093b25f34246975759f397f25`.

## Source implementation

- `engine/render/SunShadowProjection.h`: orthonormal absolute sun-space axes, finite authored bounds, 64 m snapped light-depth interval with margin. Shared normalized depth for all levels and per-page orthographic matrices in both native clip conventions. Camera pan does not alter the light basis or depth interval. Sun direction, depth interval and scene epoch changes issue a fresh revision. Explicit finite-world reference domain (bounds coordinates within +/-8192 m); do not infer complete caster coverage from the conventional shadow bounds or use this as a planetary-world solution.
- `engine/render/SunShadowFeedbackShaders.h`: shared GLSL/MSL selection body reconstructs visible receiver world positions from the actual resolved single-sample scene depth. At a full-HD source each feedback pixel corresponds to a source pixel. Select a covered clip level from the same distance-dependent quality cap and equal-depth adjacent-pixel light-plane footprint as the CPU oracle. The equal-depth metric deliberately avoids sampling another surface across depth discontinuities; it is not a full receiver-plane slope metric. Sky depth is rejected. Signed toroidal IDs use the existing VT encoder. Future sampling must use identical addressing/level policy and the existing slope bound. No virtual shadow shading yet.
- `VirtualTextureFeedbackRuntime::takeVisibleRegions` and the pass forwarding method let a render-produced page consumer take the existing decoder's completed visibility sample without invoking the disk-backed prefetch scheduler. Do not mix the two consumer routes on one owner.
- `engine/render/SunShadowReceiverFeedback.h`: one fixed-size 1920x1080 diagnostic feedback target and required depth attachment, charged against the existing GPU allocation ledger (about 15.82 MiB target estimate, excluding driver/staging overhead), one asynchronous capture outstanding. No allocation change on zoom. Explicitly smaller active viewport for smaller sources; larger sources are downsampled and identified. Keep captured clip windows immutable across callback delay; rebase to current coverage and reject stale light/depth/scene revisions. Expand requests by one page around receivers at lower priority; the stage 01 cache deduplicates/schedules. Halo is capped; wider filters or missing pages must use valid fallback. Counts report receiver requests and expanded entries, not shader pixel misses.
- `Renderer3D::requestSunVsmReceiverFeedback(worldEpoch)` is an explicit per-view diagnostic request after beginScene, not a game setting. Prepare at primary render on High with explicit shadow bounds and active PRISMA. Capture from the closed resolved depth in resolvePrisma before the existing depth consumer and motion pass. This uses actual final scene depth; translucent depth writes may contribute extra demand. No extra work without request. No support yet for a primary view with no resolved offscreen depth; no separate genre renderer. Shutdown follows existing GPU idle barrier. `sunVsmReceiverFeedback()` provides read-only diagnostic access to the owner, current frame and requests.
- `tests/render/sun_vsm_receiver_feedback.cpp` / default CTest `sun_vsm_receiver_feedback`: stable revisions, page matrix and native clip-depth parity, world reconstruction, 50m texel cap, stale epoch rejection, neighbor demand and shared codec source assembly.

## Changed paths

- engine/gfx/VirtualTextureFeedbackRuntime.h
- engine/gfx/VirtualTextureFeedbackPass.h
- engine/render/SunShadowProjection.h
- engine/render/SunShadowFeedbackShaders.h
- engine/render/SunShadowReceiverFeedback.h
- engine/render/Renderer3D.h
- engine/render/Renderer3D.cpp
- tests/render/sun_vsm_receiver_feedback.cpp
- CMakeLists.txt
- docs/agents/feature-policy.json
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- docs/agent-handoffs/unified-test-runner.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-05.md

## Verification and limitations

GitHub source commit and ref update confirmed. Build, all CPU and GPU CTests, actual GLSL/MSL feedback compilation/readback, native camera capture, skill audit and merged-tree quick suite **NOT RUN** (API-only repository access; no local Mac checkout/runtime). Full-HD feedback and CPU decoding are a correctness reference, not a validated production-performance route. Need measure actual cost and optimize frequency/compaction if necessary. No model or custom caster source wired to the atlas, no production VSM runtime activation or game.json switch, no user-visible quality change. No Cooper Camden capture or timing acceptance, no main integration.

## Next

Wire the diagnostic receiver demand to the bounded depth atlas with complete certified caster source snapshots and changed old/new bounds. Reuse existing renderer checked geometry and material/alpha depth paths; never publish partial depth for unsupported deformation, offscreen or streamed sources. Add real feedback ID readback parity; then shared GLSL/MSL virtual addressing/PCF, receiver-plane slope bound, coarse/conventional miss fallback, existing quality governor/page budget, authored enable/disable, Studio/MCP stats and all owner acceptance tests.

Status: in-progress.
