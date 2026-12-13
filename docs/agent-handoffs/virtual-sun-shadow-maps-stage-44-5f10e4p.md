# Stage 44.5f10e4p — Immutable auxiliary STRATA view receipt

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `7503be15c00095f47627d1f2bef0d5b2133e8236`.
Implementation: `87a8219010d8cdaa690f0f805b8ad7b77593df8b`.

- `engine/render/StrataPortableRender.h/.cpp`: add non-copyable ResidentViewPacket with privately owned immutable Model alias, original buffer binding, view identity, exact transform and ordered pass parameters, and native submission fence. Verify current uncompleted fence, live device/source proof and original buffer/offset/revision binding before use. Isolated selection rejects nonfinite projection matrices. Existing ordinary selection unchanged. No new GPU resource ownership or receiver admission.
- `tests/render/strata_portable.cpp`: recorder adds controllable submission/completion fences and checks valid receipt, changed camera/transform/viewport/force flag, nonfinite projection, foreign device, changed original handle and completed/advanced fence refusal; original alias isolation remains checked.
- `docs/agents/strata.md`, `docs/devlog/systems.json`, `docs/features/virtual-sun-shadow-maps.json`: update contracts and evidence.

Verification: fetched base source, checked exact replacement anchors, parsed both JSON documents, reviewed commit diff and pushed without force. Compilation, CTest, native GPU, catalog and feature checker NOT RUN. The packet does not keep source/sidecar GPU resources alive; the existing owner must retain them. No production draw routing or save/API breaking changes. Main unchanged and not synchronized.

Next: bounded host-side packet retention through explicit completed fences and CPU consumer detachment; then actual receiver qualification and native A/B. Do not equate packet validity with caster completeness or GPU acceptance.
