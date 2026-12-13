# Stage 44.5f10e4o — Isolated resident STRATA auxiliary frontier

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `7b3d4ba8ed859b86b3bea483244407705e883306`.
Implementation: `2828720796438ad31e904bea8eb4a21e64ca9eea`.

## Changes
- `engine/render/StrataPortableRender.h`, `engine/render/StrataPortableRender.cpp`: add `PortableSource::prepareResidentViewAlias`. Reuse the same portable selector over a complete, fully resident immutable sidecar, with independent host-owned Model metadata. Refuse streaming, compact selection, partial, missing sidecar, original output object, or stale source. Suppress primary capture invalidation, debug/statistics publication, MACRO receipts; no temporal history or GPU buffer allocation/upload. Existing prepareModel API and behaviour remain intact. Caller must retain distinct output and source/sidecar through all consumers. This is not a GPU lifetime lease or receiver authorization.
- `tests/render/strata_portable.cpp`: recorder fixture checks differing coarse/fine frontier metadata, shared immutable VB/IB, preserved primary capture and debug state, unchanged statistics, buffer bytes and allocation counts, invalid input and stale handles. Streaming and compacted sources must refuse. Fixture's coarse/fine sample has equal index counts; proves selection isolation, not triangle savings.
- `docs/agents/strata.md`, `skills/visuals/aiverse-strata/SKILL.md`, `docs/devlog/systems.json`, `docs/features/virtual-sun-shadow-maps.json`: document API, explicit exclusions and in-progress status.

## Evidence and limits
Inspected implementation, exact replacement anchors and commit diff; parsed both JSON documents, checked unique manifest paths and confirmed branch update. C++ compilation, CTest, native Metal/Vulkan, actual GameClient integration, screenshots, performance, catalog and feature checker NOT RUN. The recorder assertions are not executed evidence. No changes to runtime draw routing, VSM admission, default settings, save format or main. STRATA alias colour receiver currently explicitly rejected by Renderer3D; cannot claim full multi-view LOD or triangle reduction.

## Next
Build and run `aiverse_strata_portable_tests` / `ctest -R '^strata_portable$'` on a compatible build. Establish bounded per-camera alias storage and owner retirement after the covering GPU fence (including renderer cache detachment); only then certify receiver material/index/geometry bindings and compare full original versus alias VSM colour and fallback on native GPU. Keep original complete caster cohort and conventional fallback, and reject mutable streaming/compaction until their own lifetime proof. Keep production guard until measured acceptance.
