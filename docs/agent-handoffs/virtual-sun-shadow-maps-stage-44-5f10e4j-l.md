# Stages 44.5f10e4j–l — Resident scene source replay

2026-12-07; branch feature/virtual-sun-shadow-maps.
Base: 1b6edf843bd581aadf45c701f5543535d8013fcb.
Implementation: 0b48f3ad66d2dc1256cc57ce231a9ce9eaa76c05.
Regression and fallback hardening: 2c0083bfc36262469a2ef2dbd202db89b4b16a34.

## j — Resident GeometryScene ownership
GeometryScene captures the complete original caster independently of its camera-selected colour draw. Mark those colour packets in the existing model snapshot tap; checked replay replaces only tagged packets, preserving all other model/mesh submissions. New submitCheckedSunVsmReplay independently re-enumerates the complete authored resident instances, checks device and model policy and submits each original caster and full original colour model once. No new GPU atlas or source geometry upload. GameView validates the exact authored instance count, current published visual epoch and owner revision before calling the lane. No longer restricted to zero static GeometryScene instances. Ordinary replay unchanged.

## k — Resident STRATA originals
The same lane can replay full retained original models of eligible resident STRATA sources, including where disk-streamed sidecars provide primary page selections. It intentionally does not reuse camera-specific compact index aliases or dispatch a secondary streaming update. Does not support missing/nonresident original geometry or certify an arbitrary streamed frontier. The secondary uses full original colour geometry; potential triangle overhead and visual parity are not measured. Existing HLOD, surface proxy, GPU selection and other unsupported owner guards remain.

## l — Restricted host integration and regressions
GameClient fixed-terrain checked benchmark uses the replacement-aware model packet gate and independently enumerates the GeometryScene owner; preflight occurs before replacement, so failure uses conventional existing replay without duplicating an already submitted owner. Actual checked cohort comparison still controls the atlas lease. The new capture-only flag is appended to ModelDraw for existing aggregate compatibility. Camera snapshot CPU regression checks tagged packet replacement, including a tagged GPU-selected packet, preserving unrelated packets. Native fixture adds mismatched expected count refusal and matching resident source replay with no extra atlas page rendering; invoked for ordinary, resident STRATA, and disk-sidecar STRATA fixtures. Roadmap and feature manifest updated.

## Verification and limits
GitHub source diffs inspected. Compilation, CTest, Metal/Vulkan, actual game benchmark, pixel parity, GPU timings, VRAM and catalog/manifest checker NOT RUN. No visual captures. Main unchanged; branch not synced from main. The production guard is NOT removed; this is the same explicit fixed-terrain benchmark opt-in. Nonresident original geometry, world/forest/cavern/custom owners and ordinary production multi-camera still need independent source and lifetime proof, native verification, and performance acceptance. Next: compile and run the focused CPU/native fixtures before further activation; audit actual streamed source availability and benchmark full-original colour costs; add production-specific owner receipts only after measured validation.
