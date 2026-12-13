# Virtual sun shadow maps — Stage 03: persistent GPU depth atlas

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Implementation commit: `89736cd5c9844e57d1258968b4408bcb89c39097`. Base main: `27dae8195f409c3747f4b013b44a7ebf23071472`.

## Source implementation

- `engine/render/SunShadowDepthAtlas.h`: bounded 2D depth target, fixed page rectangle layout (128x128 texels), shared `VirtualTexturePageCache` via the stage 01 clipmap adapter, shared `VirtualTexturePageTable` (8 RGBA8 array layers). Uses the existing device allocation ledger; no separate physical allocator. Internal capacity parameter, 1..4096 slots. Hard ceiling 8192x8192 D32 = 256 MiB estimated depth, 512 KiB table, tiny clear geometry; no selected production pool size or measured driver allocation yet. No resize on camera changes.
- New explicit RHI `supportsPersistentDepthAtlas()` and `PipelineDesc::depthAlwaysWrite`: Metal synchronous/asynchronous pipeline creation and Vulkan compare ALWAYS with depth test/write enabled. Vulkan refuses when depth-store is disabled. GLES/GL, CPU and D3D reject this opt-in pipeline; ordinary pipeline states and shaders are unchanged.
- `SunShadowDepthAtlas::update` is a once-per-GPU-frame owner operation before consumers: validate stable clip frame, invalidate old/new projected caster bounds or all pages on uncertain coverage, retire only completed pending jobs, rank and schedule a bounded batch, open one checked depth-only atlas pass, initially clear the atlas, thereafter load it and scissor-clear each changed physical tile with an indexed triangle at depth 1.0. Callback must provide all applicable casters with stable light/depth mapping and checked draw status. No Renderer3D caster producer calls this owner yet.
- Keep a job pending even on a failed or throwing callback because some commands may already have encoded. Completion uses `gpuCompletedFence()`, not CPU frame index. Invalidate stale jobs before publication. Old page-table entries disappear on eviction or invalidation; no sample binding on an incomplete table upload. The table is updated outside encoders on the same ordered graphics queue. Consumer must use only the binding returned for its current frame and use a complete conventional fallback for missing pages; no cross-camera mutable binding.
- Diagnostics distinguish encoded page count (`pagesRendered`), completed published pages, failed jobs, pre-plan requested-page misses (not shader pixel misses), pending/resident/free capacity, estimated bytes and table transfers. Asynchronous scoped GPU timings use the existing device `GpuScopeTimingRouter`; sample carries its source fence and validity. Do not equate this isolated scope with whole-frame performance.
- Resource teardown is explicit `releaseAfterIdle()` after the host's proven device-idle barrier. Allocation failure is sticky until release, to prevent retry allocation spikes. Partial allocation remains owned until safe release; report ledger charge.
- `tests/render/sun_vsm_depth_atlas.cpp` uses a mock RHI for tile rectangles, hard allocation cap, unsupported device refusal, cache reuse, actual completion fencing, dirty pending writes, partial table failure, and explicit release. Registered as default CMake/CTest `sun_vsm_depth_atlas`.

## Changed paths

- engine/gfx/Gfx.h
- engine/gfx/metal/GfxMetal.mm
- engine/gfx/vulkan/VkDevice.h
- engine/gfx/vulkan/VkDraw.cpp
- engine/gfx/gl/GfxGL.cpp
- engine/gfx/cpu/GfxCpu.cpp
- engine/gfx/d3d/GfxDirect3D.cpp
- engine/render/SunShadowDepthAtlas.h
- tests/render/sun_vsm_depth_atlas.cpp
- CMakeLists.txt
- docs/agents/feature-policy.json
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- docs/agent-handoffs/unified-test-runner.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-03.md

## Verification and limits

GitHub commit/ref update confirmed. No local checkout is available in this session. New mock fixture, compilation, existing shadow/slope/renderer regression tests, catalog check, real Metal and Vulkan depth pixel checks, Cooper captures, allocation/timing measurements and merged-tree Mac quick suite are **NOT RUN**. No runtime sampling or renderer behavior change is enabled by this owner. Depth atlas capability currently native Metal/Vulkan only; desktop GL and GLES/WebGL keep conventional behavior. Do not claim visual acceptance or merge. The real backend must prove the scissored depth overwrite preserves adjacent pages and that page-table publication/atlas reuse is ordered across in-flight frames. Large atlas load/store overhead and working-set demand remain unknown.

## Next

1. Build CPU fixtures and run a real Metal/Vulkan two-tile depth readback test (re-render one tile and verify the other remains bit-identical).
2. Connect stable sun-space transform/depth interval, certified caster bounds and existing depth/visible receiver feedback to the renderer. Preserve offscreen cast shadows, alpha masking, deformed/custom caster handling and multi-view ownership. The native producer must not publish incomplete pages from unchecked draws. Fallback on uncertified sources.
3. GLSL/MSL virtual addressing, per-tap cross-page PCF/PCSS and bounded slope, runtime config, governor budget, Studio/MCP stats and full Cooper A/B. No new public budget knob.

Status: in-progress.
