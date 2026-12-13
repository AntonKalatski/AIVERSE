# Stage 44.5f10e4s — Exact original receiver receipt

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `ae6a26948dc892f39b5ad1ff35251670aa8fc535`.
Implementation: `28298b872f9c769db986a27b545305b988dd4af9`.

- `engine/render/StrataPortableRender.h/.cpp`: expose existing pre-upload leaf proof preparation for native source owners, refuse modification of a staged source. Seal exact-original receipt only for force-finest complete resident selection with all pre-upload oriented leaf proofs and validated GPU ranges. Equal index count alone is insufficient. Verify exact source identity, camera, instance transform, first pass projection/size/clip convention and live submission fence. Certified packet drops unproved cooked meshlet table metadata. No renderer shader admission yet.
- `tests/render/strata_portable.cpp`: recorder supplies logical buffer sizes and tests valid exact receipt versus reversed winding with equal counts, coarse packet, changed view/viewport/clip, post-upload proof replacement refusal and material revision invalidation.
- `docs/agents/strata.md`, `docs/devlog/systems.json`, `docs/features/virtual-sun-shadow-maps.json`: update contracts and evidence.

Verification: inspected source and exact replacement anchors, parsed both JSON documents, reviewed commit diff and pushed without force. Compilation, CTest, native GPU, catalog and feature checker NOT RUN. The receipt relies on the existing immutable pre-upload source and owner lifetime contract; no source buffer ownership transferred. No host routing, defaults, save format or main changes; main not synchronized.

Next: restricted native Renderer3D checked borrower entry point that captures the original full-resolution caster and submits only the exact packet alias, with explicit per-item receipt and ordinary fallback. Keep unproved and coarse aliases on ordinary route. Validate actual GPU colour and page-write counts before production integration.
