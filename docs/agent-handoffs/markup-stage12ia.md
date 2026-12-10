# MARKUP Stage 12I-A — reviewed feedback history

Branch feature/markup-completion, PR #342.
Base f0ba10a78f2866b4af4e06841fe9d5e6e11a20c6.
Implementation 8b7c061928cde839407c453bf34fa9be125aac2a.

Implemented explicit Game and Scene MARKUP save, list, open and delete actions using the native current reviewed preview, versioned immutable redacted annotated PNG and scrubbed text archives, SHA-256 content IDs, deduplication and integrity verification. Project namespace is derived locally from canonical project directory (not sent or stored as feedback metadata). Manifest changes do not discard history; moving the project creates a different namespace. The native store uses existing stagedWrite, refuses traversal and nonregular record files, caps text/PNG and normal single-host archive storage at 32 records / 64 MiB per namespace. No auto eviction, background archive writes, raw images, automatic AI upload, project edits or runtime restore. History is accessible during an active capture, not yet as an independent Studio panel. Typed Game/Scene RPC and shared UI actions authored. No competing authority, replay format or LivePatch command log.

Changed paths: apps/studio-native/StudioHost.cpp, apps/studio-native/StudioMarkupHistory.h, apps/studio-web/src/types.ts, apps/studio-web/src/panels/GameMarkup.tsx, CMakeLists.txt, tests/markup/markup_history.cpp, docs/features/aiverse-markup.json, docs/devlog/systems.json, docs/markup.md.

Actual isolated verification: 24/24 checks in both ordinary and -DNDEBUG -O2 GCC 14.2.0 builds with -Wall -Wextra -Werror, from five exact Git blobs. See docs/evidence/markup/stage12ia-history.log. Header-shaped PNG fixture does not establish decoded image or GPU validity. No full checkout due DNS, so integrated native Studio/HTML builds, CTest, catalog, strict gate, Mac/Windows IO and native/GPU acceptance NOT RUN.

Limitations: no cross-process quota lock, power-loss directory-fsync guarantee or stale staging cleanup. Lists verify up to the bounded archive quota synchronously on explicit request. SHA-256 is integrity/deduplication, not authentication. Project path canonicalization and namespace isolation need real host tests. Archived records are read-only and cannot restore the original world or annotations. Existing experimental Object mutation acceptance remains outstanding.

Next 12I-B: durable transaction outcome history connected to the native transaction coordinator, explicit consent and fresh redaction of verified before/after frames, no inferred acceptance from UI or disappearance of a transaction. Then standalone history browsing, export for agents and linked feedback status. Keep native/Metal acceptance checklist from C3/C4 open. Main unchanged.
