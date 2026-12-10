# MARKUP Stage 12I-C5G — surface and acceptance audit

Reviewed HEAD dfff17e25ef612a3efd997dff094490fe0cefc38; tested source fdbea60ed0d41fcfe5baba4387ec51d09a2247a0; original formal report docs/evidence/markup-stage12ic5e-mac.json, log docs/evidence/markup-stage12ic5e-mac.log.txt. The prior audit independently checked the original digest. Subsequent commits were evidence-only. This stage is a source review and interpretation of actual recorded tests, not a new native run.

## Verified boundaries

- Native core: `engine/markup/MarkupSession.h` owns normalized frame-keyed annotation, not simulation/network/storage; `MarkupPauseGate.h` models local pause. `StudioMarkupCapture.h` bounds per-device capture and waits for submitted GPU completion. `StudioMarkupInspectorGate.h` accepts only same-frame complete opaque entity candidates. `StudioMarkupObjectTransaction.h` uses existing LivePatch Session/Adapter instead of adding a simulation authority. Native Debug Studio and targeted API fixtures built and passed in the recorded Mac run. Typed methods and native dispatch are present for `studio.gameMarkup`, `studio.sceneMarkup`, `studio.markupHistory`. Native API PASS is scoped to these compiled contracts, not actual interactive/device acceptance.
- Local persistence: `StudioMarkupHistory.h` content-addressed SHA256 redacted archive, v1/v2 single/pair records, bounded 32 records and 64 MiB. `StudioMarkupAgentJournal.h` v1-v4 run/receipt/verdict metadata, bounded 128 runs, dependency-aware removal. `tests/markup/markup_history.cpp` uses real files for save/reopen/dedup/invalid/truncated records/quota/delete; `markup_agent_journal.cpp` tests durable reopens and retention refusal on stale snapshot/protected run/dependent receipt/corruption. Both passed on Mac. Persistence PASS covers MARKUP-owned local formats and their explicit single-process scope; it is not proof of multi-process atomicity or remote SQLite/GUI acceptance.
- Headless reproduction: `tests/markup/markup_repro.cpp` is CPU-only, builds an actual ECS Simulation with registered writers and validates replay/edits. The real Mac CTest case passed. Headless core PASS does not certify the separately owned bridge transport.
- Existing Skills: exact catalog and frontmatter IDs `aiverse-markup-bridge`, `studio-ui`, `aiverse-input`. Bridge skill covers device workflow; the current local History workflow needs an explicit recipe. Catalog verification alone does not close the feature-specific skill dimension.

## Concrete architecture blocker

`apps/client/MarkupDebugHost.h::event` reads raw platform KeyDown F9/F10/Escape, repeat and TouchBegin to dispatch enter, leave and clip toggle. `apps/studio-web/src/panels/GameMarkup.tsx` implements drawing admission and gesture capture from DOM pointer events. The mandatory InputFlow consumer rule requires semantic actions with owner-scoped contexts, canonical adapter, focus/capture-loss cancellation, remapping and no gameplay leakage. Ordinary text editing and widget controls are allowed; physical shortcuts and tool gesture resolution are not exceptions. Fix these two consumers using existing InputFlow and Studio panel-input adapter, not an independent resolver. Architecture FAIL is a confirmed contract violation, not a claim that the 24 executed tests failed. No implementation changes in this audit.

## MCP integration boundary

`tools/agent_bridge/server.py` has actual @server.tool decorators for markup_list_feedback, markup_wait_feedback, markup_get_feedback, markup_get_screenshot and markup_history, guarded by session credentials and the existing Store. Record those exact source names in manifest. They belong to the Python Agent Bridge MCP server. `tools/mcp/audit_registry.py` launches aiversemcp and checks Workspace tools/list + mcp_registry, not the bridge. Source inspection of Workspace.cpp, StudioSession.cpp and tools/mcp/main.cpp did not establish these five as aiversemcp tools. A standard registry audit cannot substitute for bridge registration/transport verification. Resolve the dual-server audit/adapter contract with the integrator rather than exposing unredacted archives, user confirmations or destructive operations to an unrestricted MCP client. Existing `tests/agent_bridge/test_gateway.py` uses loopback TLS and an optional real MCP SDK, plus `test_store.py` and `test_device_http.py`; verify installed SDK so the scripted MCP case is not silently skipped. No MCP audit or bridge suite executed here.

## Remaining categories and decisions

| Category | Audit disposition | Next evidence |
| --- | --- | --- |
| Implementation | NOT RUN | InputFlow fix and interactive complete chain |
| Architecture | FAIL | Migrate raw shortcut/gesture admission; verify context ownership, focus and rebind |
| Native API | PASS | Recorded compiled contracts; live acceptance tracked under Studio/platforms |
| Skill | NOT RUN | Extend existing local workflow recipe and regenerate/check |
| MCP | NOT RUN | Actual standalone and bridge registration/loopback tests; resolve server scope |
| Studio | NOT RUN | Game/Scene capture, archive, actual agent, confirmation, new capture and retention |
| Inspector | NOT RUN | Real marked opaque entity, current field readback and verified accept/rollback |
| Persistence | PASS | Local native file/journal contracts; GUI and separately owned bridge remain open |
| Graphs | NOT RUN | Applicable existing graph-owner proposal/preview/rollback; no second graph |
| Performance | NOT RUN | Real workload, CPU/GPU/memory, capture/clip overhead vs baseline |
| Platforms | NOT RUN | Mac Metal case green; device, packaging and non-Metal evidence pending |
| Dependencies | NOT RUN | Optional bridge/livepatch dependency policy and pinned SDK lock/notices review |
| Headless | PASS | Recorded CPU reproduction using real simulation |
| Examples | NOT RUN | Disposable runnable demo/project; actual repeatable workflow |
| Tests | PASS | Existing formal focused report; no scope change |
| Handoff | PASS | Existing and new handoff |
| Documentation | PASS | Existing reviewed stage documents |
| Publishing | NOT RUN | Real Studio screenshots/devlog; editor-only web-demo exception, privacy-safe evidence |

The feature policy currently lists no mandatory prerequisites. Agent Bridge and LivePatch are separate unready feature manifests, reused by optional MARKUP paths. Do not infer either global dependency or complete independence without integrator review. Publishing remains blocked: existing owner-published raw test log contains external-volume path strings on three lines, no explicit credential-like strings detected by the limited scan. Do not quote the paths, rewrite the historical digest, or silently rewrite branch history. Generate a fresh privacy-safe recorded run after code changes and address the old current-tree copy separately. The source checks in this audit do not certify every path or that there are no other leaks.

Next bounded implementation: InputFlow migration, feature skill update and actual regression tests. Then headless Agent Bridge and live MCP registry checks, focused real Studio workflow, platform/benchmark and publishing evidence. Strict Feature Gate and merged-tree Mac quick gate remain blocked. No new runtime tests, no merge, no claim of strict readiness.
