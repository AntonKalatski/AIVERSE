# MARKUP Stage 12I-B1 — verified terminal Object outcome archive

Branch feature/markup-completion, PR #342.
Base 7cdf5d6860a861b5982505a6ee2cc10fdb5016d7.
Implementation b8eec77d8e7c5652c283cc68e51f50d95602e58b.

The existing StudioMarkupObjectTransaction now issues a fixed-size terminal evidence receipt. Accept issues it only after Session::accept succeeds on a verified frame and matching state. Rollback issues it only after checksum/command restoration and verified restored readback. The receipt includes patch ID, before/final frame keys, tick, before/final checksums and command counts; it is copied without allocating on the terminal decision path. The surface exposes it only after owner release. Receipt is cleared on new transaction/capture retirement/runtime replacement, not inferred from UI phase changes.

StudioHost caches only the reviewed redacted source PNG, scrubbed edit metadata, feedback content ID and native build/project hashes in a lease-bound local archive context. Explicit Save verified Object outcome uses the receipt, rechecks project/lease/runtime/frame/tick, reuses the bounded Stage 12I-A archive and exposes its content ID. No raw image, nonce, authoritative edit payload or caller-provided outcome is persisted. Source feedback content ID links the original record if it was saved. No automatic archive on close/expiry; only latest outcome is available while its lease is active. The stored image is explicitly the reviewed before annotation, not a final frame. No external send, replay or project persistence of edited ECS fields.

Changed: apps/studio-native/StudioMarkupObjectOutcome.h, StudioMarkupObjectTransaction.h, StudioGameSurface.h/.cpp, StudioHost.h/.cpp, apps/studio-web/src/types.ts, apps/studio-web/src/panels/GameMarkup.tsx, CMakeLists.txt, tests/markup/markup_object_outcome.cpp, tests/markup/markup_object_transaction.cpp, docs/features/aiverse-markup.json, docs/devlog/systems.json, docs/markup.md.

Actual isolated verification: 15/15 in both Debug-like and -DNDEBUG -O2 GCC 14.2.0 builds, three exact Git blob hashes verified. See docs/evidence/markup/stage12ib1-outcome.log. Expanded transaction regression assertions authored but not executed. Native Studio/HTML, actual Simulation/ObjectPatchAdapter, full CTest, catalog, strict feature gate and GPU/Metal not run. Earlier acceptance backlog remains.

Next 12I-B2: explicit consent and independently reviewed redaction of the verified final/restore frame; versioned archive supporting both images without increasing quota silently. Add failure/retirement outcome semantics if useful, standalone history browsing, then agent export with explicit preview/consent. Verify real native owner flow and persistent readback before claiming readiness. Main unchanged.
