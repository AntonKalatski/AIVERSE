# Stages 44.5f10e3z–44.5f10e4b — Game benchmark integration and reuse

2026-12-07; branch feature/virtual-sun-shadow-maps.
Base: 2d26a5e334ec3b1d74d7c5c10564c1611f44887f.
Roadmap/plan: 4d3f25eae489c5622344a6b620f2b02e2749467f.
Implementation: 0bb20044d19845abe48ad1fabbda02e6d99cb5df.
Cache preservation and packet regression: 1aefc9d1de9acce58427c4d14b2df60c8431b671.

## z — Model replay
CameraModelSnapshot now owns node masks in addition to material/pose data. Optional canSubmitFinalizedModels/submitFinalizedModels bypasses View LOD reselection only when renderer LOD, MDI and GPU-authored selection are disabled, the snapshot did not drop packets and no view-specific GPU indexed selections are present. Geometry replay is separately callable. Default camera colour replay is unchanged. This is a model packet mechanism, not a complete caster certificate: terrain CDLOD, streamed/custom geometry, omitted sources, source lifetime and actual final primitive identity still need proof.

## 4a — Existing GameClient benchmark
GameClient collects next-fence LENS receiver demand after the existing primary admission and before geometry draws, then uses feedback-only secondary replay if the actual primary caster roster is complete and not refused. Skipped replay invalidates previous selection. Ordinary secondary camera LOD and conventional shadows are unchanged. Existing production admission excludes active LENS, and GameView also explicitly rejects production plus deferred LENS; neither guard was removed. Thus automatic integration applies only to the already eligible native deferred terrain benchmark, not ordinary multi-camera games. Explicit prepared feedback-only pass keeps same-fence primary caster history; no additional atlas binding or write, local cache still follows its existing suspension path. Unrequested/restricted cameras may still invalidate history.

## 4b — Feedback reuse
CameraSunVsmFeedbackPool supports bounded owner count (default seven). A stale unselected slot may be reassigned only after the actual completed fence covers its attempt, its age exceeds the feedback TTL, no external strong reference remains, and pending readback has been drained. Reset producer history while retaining GPU targets and budget. No production wait/idle. A failed initialization is still retained and cannot be reused by this path. Added native test for capacity-one reuse after completed fences, plus source device and primary preservation checks. Existing camera_model_snapshot CPU fixture checks node-mask ownership, dropped packet refusal, LOD/MDI/GPU selection gate.

## Verification and next
Source anchors and GitHub diff inspected. No native compile, CTest, Metal/Vulkan, actual game benchmark, screenshots, timing, skill catalog or manifest checker run. No claim of production multi-camera support, visual equivalence or measured improvement. Main unchanged; not synced into branch in this batch. Roadmap remains in progress.
Next: prove finite terrain shadow cohort across cameras independently of receiver CDLOD; prove complete model/source/omission receipts and native production deferred-LENS publication before enabling borrowing; test mixed conventional/certified cameras, native multi-camera output parity, memory and GPU performance.
