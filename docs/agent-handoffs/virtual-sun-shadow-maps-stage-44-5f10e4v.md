# Stage 44.5f10e4v — Atlas-preserving completed-view detachment

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `8ff162e47388d51202d622d9671626a364d8329a`.
Implementation: `86f4fd9e89c7bb5f09fb506b77f32876bc83e546`.

- Renderer3D: factor existing CPU submission/root clearing from broad discard; add explicit completed-view barrier requiring main encoding, resolved post, closed colour/caster collection, healthy device and no auxiliary/RT/capture readers. Caller certifies closed encoders and external readers. Clear CPU replay roots without suspending primary VSM page owner. Existing broad graph image detachment still revokes publication. No render/replay of detached view before beginScene.
- GeometryScene: use narrow completed-view barrier before marking pool tickets detached and invalidating alias caches.
- Native resident fixture: reject early finish, finish exact checked view, require original publication readable, then execute a third checked camera using the same publication, matched cohort, actual STRATA receiver draws, no extra writes and final fence drain.
- Roadmap, feature manifest, STRATA contract and skill updated.

Verification: inspected exact source anchors and GitHub diff, parsed JSON, pushed without force. Compilation, CTest, Metal/Vulkan, actual pixels/performance, catalog and feature checker NOT RUN. The narrow barrier is an explicit CPU-reader contract, not a GPU fence or a proof for arbitrary custom consumers. GameClient opt-in still absent at this commit. No triangle reduction. Main unchanged and not synchronized.

Next: hook the explicit checked benchmark LENS path at the closed-pass/post completion boundary, retain fallback and capture diagnostics, and validate actual host compilation and native lifetime tests before any production activation.
