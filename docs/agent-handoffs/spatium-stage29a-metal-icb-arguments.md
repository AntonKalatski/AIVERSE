# SPATIUM Stage 29A — Metal ICB argument bridge

Task #341. Branch feature/aiv341_spatium. Previous handoff 050a6763.

## Delivered
- Inspected existing `gfx::Device::prepareGpuEncodedIndexedIcb` and Metal implementation. Existing encoder requires Storage arguments, 2–256 slots, exactly 36 floats of instance data per slot, and uses the ICB slot as base instance. STRATA may produce multiple selected ranges for one primitive, so the existing per-command instance data must eventually be replicated from the exact selected transform/material owner. No second draw owner introduced.
- `StrataVulkanIndirectContract.h/.cpp` (8fe0db6a, 61a301cf): factored common strict rigid pooled preflight, preserving existing Vulkan backend/MDI gate. New `prepareMetalIcbProbeContract` requires Metal stateless single-primitive source, no raster cap or unsupported mode, and capacity <=256. Historical contract struct reused for source/offset fields only; no production authority.
- `StrataMetalIcbArguments.h` (bd607154, 75291b8e): bounded single-thread Metal compute conversion of current diagnostic selection into existing 20-byte indirect argument ABI, independent Storage output, 2–256 slots. Validates all selected token/primitive/material/reserved/count/index-span fields, duplicate nodes and overlapping spans before writing commands. Overflow/invalid/malformed frontier replaces whole packet with original primitive fallback at slot zero; all remaining commands zero. Separate diagnostic status. Caller retains borrowed buffers and pipeline through last consumer fence. No ICB token or renderer draw call.
- `tests/render/strata_metal_parity.cpp` (6f3bc64c, 28da1e3a) uses the verified mask selection and strict pooled preflight to check actual command/status/selection readbacks for multiple visible clusters, outside geometry, selection overflow and intentionally wrong token. Expected fixture aggregate 41 readbacks. CMake linkage (94663315) adds existing render routing library. Authored, not executed.
- Feature manifest/policy, STRATA documentation/skill updated (852eee53, 95ab9328, bc51f2e9, 34852c3f).

## Actual verification
- GitHub contents commits succeeded. Read existing Metal ICB implementation and selector contracts.
- Ran `git ls-remote --heads https://github.com/chromealex/AIVERSE.git refs/heads/feature/aiv341_spatium` in current Linux container: failed, Could not resolve host github.com. `uname -s` reports Linux; xcrun unavailable.
- No local native compilation, MSL shader execution, CTest, ICB execution, raster parity or measured speedup. Test assertions are expected outcomes, not PASS results. Catalog generate/check/list not run.

## Remaining limits / next
Conversion is a diagnostic borrowed-buffer bridge, not production admission. The bounded single-thread validation includes quadratic duplicate/overlap checks; performance is unknown. Need exact selector-owned current-fence command receipt, per-slot instance records, existing Metal ICB prepare/finish/execute integration in Renderer3D, exclusive fallback and real native raster A/B before any production enable. Keep Vulkan and Metal acceptance and measured cost separate. No merge to main.
