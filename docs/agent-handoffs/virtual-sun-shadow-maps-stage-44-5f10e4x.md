# Stage 44.5f10e4x — Bounded coarse resident frontier receipt

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `589654b34656a87b8cc40e1ea7eda24e13116b85`.
Implementation: `5ecc0da1dedf606c88e7ee86065b09badd38743d`.

- StrataPortableRender: extend the existing pre-upload exact leaf proof with independently bounded inspection of parent index ranges. Require every parent vertex to belong to the same original primitive's referenced vertex set and be contained by finite cluster bounds. Keep exact leaf proof valid on a coarse-only refusal. Seal a separate coarse receipt only for a complete resident immutable sidecar, exact leaf proof, valid ranges, single current view and strictly fewer selected node-referenced triangles. Report original/selected triangle counts. Strip unproved meshlet metadata for certified indexed packets.
- Recorder fixture: synthetic planar quad with four original triangles and two parent triangles; foreign parent vertex with equal index count, exact leaf independence, no-saving selection and stale view/fence refusal.
- Roadmap, feature manifest, STRATA contract and skill updated.

Verification: inspected exact source anchors and GitHub diff, parsed both JSON documents, pushed without force. Compilation, CTest, Metal/Vulkan, actual host benchmark, catalog and feature checker NOT RUN. The receipt is not a geometric error or pixel parity certificate. Parent proof follows the existing immutable pre-upload asset contract; the separate parent scan budget is 3 Mi indices. No new GPU allocations. Renderer and GameClient coarse submission remain disabled; no measured GPU speedup. Main unchanged and not synchronized.

Next: split ordinary shadow-only original submission from camera-only simplified receiver while preserving full original VSM caster capture. Ensure original shadow-only cannot leak into reflection/other colour passes and coarse receiver cannot cast ordinary or VSM shadows. Add actual native 4-to-2 indexed triangle and shadow depth/fallback parity fixture; integrate under a separate opt-in only after source review and native validation.
