# MARKUP Stage 12I-C2A — persistent native agent run correlation

Branch feature/markup-completion, PR #342.
Base c893c06d792fc6f98d94f9a799ea24e5c33fac86.
Implementation 4ce63e8c4d7090e2ab67bbd77fea717a909523e1.

Implemented bounded, per-project run journal with local 128-bit run ID, source feedback ID, selected client, prepared/submitted/refused/exited state, and native process exit code. Journal admission precedes execution. The only process owner remains the existing AgentRun. StudioSession advances a launch serial only after AgentRun::start succeeds, then binds the journal to that exact serial. Polling, new agent requests and project switching observe terminal exit of the tracked run; old or unknown runs are not assigned a new run's outcome. Journal failure before launch refuses execution; failure after launch reports a warning, never automatically retries. Unresolved prepared/submitted records remain unresolved across restart; live running is shown only when the current native owner is running that ID. Exit zero is not defect resolution or visual acceptance.

History displays local agent runs per archived feedback with explicit Refresh runs and existing Agent panel access. Storage uses the existing staged file writer and 128-record cap, with no silent eviction. No prompt, transcript, credentials, raw PNG, provider session token or project path is stored in the run record. Deleting the feedback image/text record does not delete the minimal separate run metadata; deletion/retention UI is pending. No cross-process quota lock, authentication of locally modified files, or guarantee of power-loss directory durability. External issue/commit/PR associations and independent visual recheck remain pending.

Changed: apps/studio-native/StudioMarkupAgentJournal.h, StudioSession.cpp/.h, StudioHost.cpp; apps/studio-web/src/types.ts, panels/MarkupHistoryPanel.tsx; CMakeLists.txt, tests/markup/markup_agent_journal.cpp; docs/features/aiverse-markup.json, docs/devlog/systems.json, docs/markup.md.

Actual isolated verification: 21/21 default and -DNDEBUG -O2 GCC 14.2.0, -Wall -Wextra -Werror; four exact source blob hashes. Initial header spelling defect corrected before tests and commit. See docs/evidence/markup/stage12ic2a-agent-journal.log. Full checkout failed DNS; native/HTML/TS builds, complete CTest, actual native launch/exit correlation and GPU/Metal acceptance, catalog and strict feature gate NOT RUN.

Next 12I-C2B: durable explicit issue/commit/PR references with provenance, not inferred from arbitrary agent text. Then independent visual recheck and retention controls. Integrate and verify the prior native/Studio/GPU backlog before main.
