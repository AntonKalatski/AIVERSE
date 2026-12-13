# Stages 44.5f10e3r–s — Shared page publication hardening and receiver regression

Date: 2026-12-07. Branch: `feature/virtual-sun-shadow-maps`.
Base: d2a313568a741f8742d4a74417224d6d82391a7d.
Implementation: d86c47ae14cc3379ebd3f5884f30cd5995bd9cd5.

## 44.5f10e3r — Publication integrity
`engine/render/SunShadowCasterPages.h`: prohibit copying/moving the revocable publication, including retained strong references. Pin the atlas owner to its originating device until explicit idle release. Record the encoded projection on successful binding; publication checks the exact audience, world/space revision, basis and depth interval and returns the encoded projection rather than trusting a replacement. Reject unhealthy devices. No change to shader ABI, settings, or default host activation.

## 44.5f10e3s — Same-fence receiver regression
`tests/render/sun_vsm_renderer_casters_gpu.cpp`: compile-time non-copyability checks and combined/split native renderer scenario with identical caster cohort, shifted second camera, wrong owner/world rejection, secondary mesh/model routing, zero page rendering and retained-lease revocation on discarded submission. Conventional fallback is exercised after revocation. This is a renderer routing fixture, not a LENS scheduler or visual parity result.
`docs/features/virtual-sun-shadow-maps.json`: updated source/test notes; no acceptance statuses promoted.

## Verification and limits
GitHub source diff inspected; implementation pushed to the feature branch only. Native compilation, CTest, Metal/Vulkan execution, image parity, timings, feature checker, skill catalog and merged-tree quick gate NOT RUN. No screenshots or performance evidence generated. No main integration. Main was not merged into this branch in this batch.

## Next
Run focused native renderer targets for combined/split VSM. Extend coverage to foreign device and mismatched projection publication, next-fence expiration and actual two-camera LENS output readback. Design secondary receiver-demand union with independently certified source cohort; do not activate GameClient replay until camera-dependent terrain/model LOD equivalence is proven. Preserve conventional fallbacks.
