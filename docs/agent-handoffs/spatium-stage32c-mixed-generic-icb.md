# SPATIUM Stage 32C — explicit generic/SPATIUM Metal ICB coexistence

Task #341. Code commit cd82eae30b79934f2f1b9442885802fa275dcfa3; previous 1b58423e.

Renderer3DModels.cpp adds opt-in AIVERSE_SPATIUM_METAL_MIXED_GENERIC=1. Existing default exclusive SPATIUM preparation remains. Mixed requires explicit generic authored policy, GPU ICB flag, disabled renderer HiZ, no GPU LOD/fade and no adaptive group/CPU/GPU policy. Queued originals excluded from generic eligibility, cached groups and submission; ordinary grouping also stops at actually-covered generic members. Original order remains available on recoverable refusal. Existing independent per-item probe gates unchanged.

Native PBR fixture adds mixed mode with two generic static originals (0,1), two reserved static originals (2,4), and one ordinary dynamic original (3). Requires two generic eligible/encoded originals in one generic submission, two spatial probes, exact original instance counts, GPU selected/fallback statuses and exact image equality. Generic authored draws disabled on baseline. Separate CTest strata_metal_spatium_pbr_mixed_generic and environment; no automatic route change. Manifest and ledger updated.

Actual checks: source inspection of generic eligibility, signature/cache, per-item slot mapping and execution coverage; GitHub writes succeeded. Linux, no xcrun, checkout DNS exit128. Native renderer build, CTest, GPU pixels/status/timings and catalog NOT RUN. Stage 32A isolated policy tests were executed separately. Next run physical Metal single/multi/batched/mixed and cost fixtures; add scene-owned lifecycle acceptance and mixed full-path calibration before broader runtime policy. No main merge.
