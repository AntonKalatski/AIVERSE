# Stages 44.5f10e3w–x — Independent LENS receiver feedback

2026-12-07; branch feature/virtual-sun-shadow-maps.
Base: 95cbcf00b4f235a08edec807a3e6985340a99ccc.
Implementation: 4e0557f1fde3055b59d1e0fc6c89ef404b24a99b.

## w — Feedback producer
SunShadowReceiverFeedback now polls the last prepared frame without changing its projection. Snapshots carry a non-owning originating device identity; Renderer3D rejects foreign or unspecified device snapshots. Independent secondary producer is requested before draws and prepared using actual camera/sun state, then captures stored scene depth after the writer closes and before post-processing. It does not overwrite the primary feedback owner or the generic scene depth callback. No changes to caster admission.

## x — Ownership
CameraSunVsmFeedbackPool owns up to seven per-camera producers, with one attempted submission per GPU fence and stable camera identity. Next-fence collection requires actual preparation, recent capture and matching audience/world/basis/depth; skipped/removed replay is not selected. Resource slots are retained until explicit GPU-idle shutdown, not recycled during active work. On churn beyond seven distinct owners, fallback is intentional. CameraClientAdapter exposes feedback-only prepared replay and next-frame demand collection; conventional replay invalidates previous selection. The GPU allocation budget stays authoritative.

Native fixture added for independent resolved-depth capture, same-device next-fence demand, duplicate attachment and skipped replay; NOT RUN. Feature manifest and in-progress roadmap updated. No automatic GameClient activation.
