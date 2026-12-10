# SPATIUM Stage 24A — Renderer3D/GeometryScene diagnostic entry

Task #341. Branch feature/aiv341_spatium. Previous handoff 2601f465.

## Delivered
- Renderer3D.h / StrataRendererPreview.cpp (a3eeb654, 8f44d90c): `strataSpatialDiagnosticPass` captures current main or near-sun matrix, actual target dimensions and backend clip convention; checks device, health, frame/fence, encoder-safe update point and bounds on threshold/capacity. Explicitly refuses SpotShadow and PlanarReflection (their callers must supply exact auxiliary pass). Does not certify per-pass caster/material eligibility.
- Renderer3D.h/.cpp / StrataRendererPreview.cpp (4704cde7, 443fef24, ad087150): current frame stamp at beginScene, invalidation on discardSceneSubmission/shutdown; stale captures refuse without modifying output.
- GeometryScene.h/.cpp (67e8e992, df9119e7): explicit scene-owned `dispatchStrataSpatialDiagnostic` and separate readback. Reuses existing staged metadata and source instance collector, checks exact staged asset, existing diagnostic flags, device, epochs and frame. Adapter allocates lazily with existing 4096-instance/8 MiB acceleration limits and plan-derived maintenance work. Host supplies independent parity and comparable workload identity. At most one explicit request per scene per GPU frame. Ordinary draw and GPU indirect routes unchanged. Scene retirement settles adapter before releasing metadata, refuses incomplete fences, and excludes it from deferred retirement. No new draw owner.
- tests/render/strata_metal_depth_multiview_parity.cpp (624acd2d): authored native assertions for current main/sun matrices, extents, depth convention, stale frame, unsupported auxiliary capture, output preservation and cap rejection. Not executed.
- Feature manifest (6af8adc2), docs/strata.md (e92b2691), STRATA skill (28dbf665) updated.

## Actual verification
GitHub contents writes succeeded. Inspected relevant source APIs and CMake linkage. `git ls-remote --heads https://github.com/chromealex/AIVERSE.git refs/heads/feature/aiv341_spatium` actually executed and exited 128: Could not resolve host: github.com. No full checkout, native compilation, shader acceptance, CTest or performance measurement performed. Catalog generate/check/list not run. Earlier CPU evidence is not a new verification of these changes.

## Remaining limits / next
Explicit diagnostic host API only; no automatic invocation in Renderer3D::render, no production indirect handoff, no automatic owner/backend parity certification. Near sun capture does not represent far/VSM cascades. Exact auxiliary view configs can be supplied manually; spot/reflection eligibility and dedicated per-pass adaptive history remain pending. Current scene collector uses sequential ordinals over static source instances; host must advance source/workload epochs on identity or policy changes. Budget is acceleration logical bytes only. Add owner-backed independent A/B parity/readback evidence and host integration test, validate real Metal and Vulkan fixtures, then design production path with existing exclusive draw/fallback contracts. Reconcile main and verify skills/catalog/layer gates before merge.
