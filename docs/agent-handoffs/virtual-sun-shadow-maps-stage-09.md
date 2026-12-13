# Virtual sun shadow maps — Stage 09: bounded PCF page translation

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Base: `f6aba6924ef178dae56c2108ddbf81146be0a8c3`. Last source commit: `a8f61d01307f02653c25b1c1f5f7950bd9b055ea`. Pre-handoff record commit: `40ae7d99102a789942c28b07ae82b70a1a84f11b`. Branch was 21 commits ahead and zero behind main at entry.

## Implementation and API

- Shared GLSL/MSL source separates page translation from physical depth fetch. A 4x4 PCF attempt crosses at most 2x2 logical pages; a four-entry integer vector caches translations only for that attempt. Interior filters use one table lookup instead of up to 16; edge/corner filters use up to four. These are source-level fetch bounds, not hardware timings.
- Signed floor page origin and nonnegative local offsets preserve toroidal addressing. Each positive-weight tap still reads its actual atlas depth, in original accumulation order. Zero-weight taps do not require residency. A required missing/invalid page or depth rejects the entire level; coarser retry and conventional fallback are retained. Cache is never shared across levels, pixels or frames.
- Reject nonfinite or absolute filter centres beyond 4194300 texels before integer conversion to protect the half-texel float precision envelope. This can cause earlier coarse/conventional fallback far from origin. CPU oracle remains double precision for reference. Planetary precision is not claimed.
- No change to public API, uniform ABI, texture slots, atlas ownership, conventional filter evaluation, quality governor, or default activation. No new rendering path.

## Changed paths

- engine/render/SunShadowSamplingShaders.h
- tests/render/sun_vsm_sampling.cpp
- tests/render/sun_vsm_depth_atlas_gpu.cpp
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- docs/agent-handoffs/unified-test-runner.md
- skills/visuals/aiverse-lighting/SKILL.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-09.md

## Verification

- Independent JavaScript arithmetic check in the API session: 688128 filter origins/fraction cases across signed coordinates and near the supported magnitude envelope, every positive-weight tap compared with individual floor division for page and local texel; maximum distinct pages 4, no mismatches. This checked address algebra only, not repository source execution or shader compilation.
- CPU oracle fixture now covers four-page corners at negative/zero/positive boundaries, missing diagonal refusal and exact zero-weight taps into absent neighbours. Native fixture adds 4 RGBA8 cases: zero-weight absent neighbour accepted, positive-weight missing edge and corner refused, negative missing page refused.
- Repository checkout/build unavailable in this session. NOT RUN: C++ compile, `sun_vsm_sampling`, `sun_shadow_slope_glsl`, native `sun_vsm_depth_atlas_metal/vulkan` and renderer caster fixtures, skill catalog and manifest checks, GPU timings, Cooper Camden A/B at 4096 baseline, merged-tree Mac quick gate. No production acceptance or main integration.

## Next

Continue certified caster coverage, dynamic overlay and bounded feedback/quality budget. Optimize conventional fallback only after derivative-safe factoring and pixel equivalence tests. Integrate production settings, Studio/MCP diagnostics and native GPU routes. Complete required native A/B and regressions before main.
