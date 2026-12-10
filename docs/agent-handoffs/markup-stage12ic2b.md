# MARKUP Stage 12I-C2B — user-confirmed GitHub run associations

Branch feature/markup-completion; PR #342. Owner: Studio.
Base dc38b6fb6f4ed8f7276a6747b25a83627ed03aad.
Planning 4f6d9345a997ba3ab599eefff59e69d86ae36d6f.
Implementation a55281d2707a23859e74b9a3d6449633e107a80c.

Existing StudioMarkupAgentJournal remains the storage owner. Bounded AIVMARKRUN2 records add a literal user-confirmed provenance and at most eight unique exact HTTPS GitHub issue, PR or 40-character lowercase commit URLs (256 bytes max per URL). Legacy unlinked records read and encode as v1. Association validates feedback and run IDs and allows submitted/exited only. Duplicate casing is idempotent. Exit transition preserves references; no automatic agent-text parsing, remote requests, issue creation, navigation, or inferred acceptance. The typed studio.markupHistory historyAgentReference operation requires a focused native sender, checks the archive/run, asks explicit native confirmation for the full URL, then rechecks project and archive and uses the existing journal. History renders local reference kind, provenance and selectable URL; UI scope/generation guards follow existing panel pattern. No new runner or simulation authority.

Changed implementation files: apps/studio-native/StudioMarkupAgentJournal.h, apps/studio-native/StudioHost.cpp, apps/studio-web/src/types.ts, apps/studio-web/src/panels/MarkupHistoryPanel.tsx, tests/markup/markup_agent_journal.cpp, docs/features/aiverse-markup.json, docs/markup.md. Planning also changed docs/devlog/systems.json. The existing journal CTest target is retained.

Actual isolated verification: 62/62 default and -DNDEBUG -O2 with GCC 14.2.0, -Wall -Wextra -Werror, using four exact source blobs. See docs/evidence/markup/stage12ic2b-github-references.log. Full checkout DNS failure; full native/HTML/TS builds, actual native confirm/cancel/project/view-switch and real AgentRun lifecycle, CTest, catalog, strict feature gate, Mac quick gate, screenshot and GPU/Metal acceptance NOT RUN. No new skill or catalog entry; existing markup and Studio workflow skills reused, catalog regeneration/check not executed. Main not modified or merged.

Limitations: local user assertion, not remote object existence, task completion, provider provenance or visual acceptance. No verification of edited local files, no cross-process lock, no guaranteed directory power-loss durability. Older Studio binaries cannot load v2 records; no downgrade/migration tool. References are attached to a run, not to the underlying issue globally; GitHub.com only, no enterprise host or shortened SHAs. No reference removal/retention UI or GitHub issue export yet. Existing run ordering is by modification time. Native integration remains unverified.

Next 12I-C3: independent visual recheck bound to original feedback and exact new capture, with explicit pass/fail/unresolved verdict and no inference from linked issue or process exit. Follow with reference/run retention controls, existing integration backlog and merged-tree gates before main.
