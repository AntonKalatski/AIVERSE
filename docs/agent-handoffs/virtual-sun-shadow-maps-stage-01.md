# Virtual sun shadow maps — Stage 1 (CPU clipmap policy), 2026-12-06

Branch: `feature/virtual-sun-shadow-maps`; implementation commit: `9cda75ab05017093f07f6a8bb8a191fdbdc8cf16`. Base main: `27dae8195f409c3747f4b013b44a7ebf23071472`.

## Source implementation (not yet verified)

- `engine/render/SunShadowClipmap.h`: eight levels of 16k virtual texels, 128x128 texels/page, stable signed light-space lattice, page-snapped toroidal windows. Finest texel 15/2048 m; level 3 is 0.05859375 m. `SunVsmFrame::at`, `sunVsmSelect` use coverage, receiver footprint and the distance-dependent quality cap. Report coverage-driven violations instead of hiding them.
- Use the existing VT feedback encoder/decoder and `VirtualTextureVisibleRegion` with mip 0 and clip levels as logical layers. `sunVsmFeedbackRequest` decodes against the immutable captured window and rejects changed light/depth revisions or coordinates outside the new window. Do not use VT mip-parent fallback for different clip levels.
- `SunVsmPageCache` wraps `gfx::VirtualTexturePageCache` without a second physical allocator or page table. It keeps absolute page identities per physical slot, invalidates outgoing aliases or changed light-space revisions, marks pending writes stale rather than recycling them, and invalidates the projected old/new bounds of moved casters. `plan` deduplicates and ranks requests, pins highest-priority ready pages during allocation and bounds new jobs by budget/capacity. `finish` publishes only accepted, nonstale completed jobs; shared `VirtualTexturePageTable` packs exact mappings from `residency()`. `planStats` reports CPU request counts, not actual shader misses/rendered GPU pages.
- `tests/render/sun_vsm_clipmap.cpp`: deterministic test of all toroidal coordinates, quality targets, shared feedback decode, stale-window rejection, budget, caching, mapping publication, movement invalidation and pending alias retirement. Registered as default CMake/CTest target `aiverse_sun_vsm_clipmap_test` / `sun_vsm_clipmap`.

## Test evidence and limits

- Source reads and Git commit/ref update succeeded. **NOT RUN**: C++ compilation, new CTest, existing shadow/slope/museum/TerraWeave regressions, feature readiness, skill catalog and Mac quick suite. The available session can read/write the repository via GitHub API; it has no local checkout or GitHub network access in the command environment and no Metal/Mac capture runtime. No push-triggered workflow was listed for the implementation commit at inspection time.
- The target texel sizes are analytic design values only. No scene rendered; no screenshots, performance, actual atlas bytes, GPU ordering, or visible-quality acceptance. No runtime switch or backend behavior has changed. No claim that VSM is active.
- Stage 1's cache assumes the owner orders/fences reads, table uploads and atlas writes before reuse. `finish` does not itself wait on a GPU fence. The eventual owner must never sample a stale GPU page table; keep a complete conventional fallback while the table/feedback/atlas is unavailable. Actual caster source completeness (streaming, deformed geometry, alpha tests, custom terrain), stable sun axes/depth range, resource retirement, cross-page PCF/PCSS and LENS per-view isolation are still open.

## Changed paths

- engine/render/SunShadowClipmap.h
- tests/render/sun_vsm_clipmap.cpp
- CMakeLists.txt
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/feature-policy.json
- docs/agents/lighting.md (stage note)
- docs/agent-handoffs/unified-test-runner.md (new CTest record)
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-01.md

## Next

Compile the focused CPU target and run `ctest -R '^sun_vsm_clipmap$'` on an actual checkout. Implement the shared RHI depth-atlas adapter (load existing atlas, clear only the physical page, set page viewport, conservative caster submission and ordered publication), then visible-pixel feedback and shader lookup with valid near/coarser fallback. Integrate quality and game lighting configuration, diagnostics and the Cooper Camden A/B acceptance from the initial record. Keep the feature manifest pending; no merge or publication.
