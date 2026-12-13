# Virtual sun shadow maps — stage 02: conventional cascade authoring

Date: 2026-12-06. Branch: feature/virtual-sun-shadow-maps.
Implementation commit: `8d8ae38e170b84e9fc802f82bfe0b23e9fc305c4`.
Base: main `27dae8195f409c3747f4b013b44a7ebf23071472`.

## Delivered source (not compiled)

- `engine/render/SunShadowCascadeSettings.h`: shared validated JSON parser for radius, size and refresh. Project lighting defaults, individual map overrides, explicit zero to disable.
- `apps/client/GameClientMatch.cpp`: applies conventional cascade settings once on match load; missing configuration disables previous map's far cascade; allocation/support failure falls back to near.
- `apps/renderbench/Bench.h`: same parser replaces duplicated bench validation.
- `engine/render/Renderer3D.cpp`: conventional far cascade supported on Metal/Vulkan with the required fragment texture slot. Low and Off do not render or sample it; retained target on tier change avoids reallocation, and cached samples are invalidated. Explicit disabling retires target using existing resource retirement.
- `tests/render/sun_shadow_cascade_settings.cpp`, CMake: defaults, project values, per-key map override, invalid input rejection.
- Lighting skill, feature manifest and feature policy updated.

Example project lighting (illustrative radius, not an accepted Cooper setting):
```json
{"lighting":{"sunShadowCascade":450,"sunShadowCascadeSize":4096,"sunShadowCascadeRefresh":1}}
```

Validation requires finite numeric values and an integral refresh interval; malformed authoring now fails rather than silently coercing it. Far cascade remains optional, with radius zero for old projects. Medium/High use the authored far cascade if supported. No new VSM switch has been exposed: High still uses conventional shadows.

## Verification

- Source commits and branch ref updates: confirmed by GitHub.
- CPU tests, existing shadow/slope/museum/TerraWeave tests, skill catalog check, game player and renderbench builds: NOT RUN.
- Cooper Camden export, A/B captures, GPU timing router, pool occupancy and Mac acceptance: NOT RUN.
- Main/merged-tree quick gate: NOT RUN; branch has not been merged.

Repository API access permits file reads and commits. There is no working local checkout or Mac/Metal capture runtime in this session. These changes are not an acceptance claim.

## Next implementation stage

Wire stage 01 CPU clipmap/residency into a render-generated depth atlas with ordered page writes and sample-table publication. Use existing feedback decoder, shared page table, current render caster traversal and GPU timing router. Preserve correctness for offscreen and dynamic casters, clipmap boundaries, slope bound, and multi-view camera lifetime. Add GLSL/MSL lookup and PCF with virtual neighbor addressing, valid coarse/conventional fallback on misses, bounded allocation, QualityGovernor budget ladder, High tier activation, project VSM switch, Studio and existing MCP stats integration. Retain the current near path on GLES/WebGL: existing far cascade shader is not enabled on those backends. Do not fork shaders. Run focused CTests before the owner acceptance matrix.

Feature is in-progress, not ready for merge or publication.
