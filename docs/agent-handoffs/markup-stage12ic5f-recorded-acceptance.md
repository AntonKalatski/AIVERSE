# MARKUP Stage 12I-C5F — register verified formal Mac automated evidence

Branch feature/markup-completion; PR #342.
Tested source fdbea60ed0d41fcfe5baba4387ec51d09a2247a0.
Owner evidence commit 7a14105dd26a8d3a1c84cd7db5e032dfe78dd437 (direct child of tested source, two evidence files only).
Report: docs/evidence/markup-stage12ic5e-mac.json
Log: docs/evidence/markup-stage12ic5e-mac.log.txt

The owner ran the repository evidence recorder with bash tools/markup-stage12-mac.sh --automated-only. Report exit_code 0. Independently fetched the committed log in base64, decoded 93745 original bytes, computed SHA-256 2923b8fda7ad65e1d08340fdd1161fcbb982fdd16396789f4860228aa6915ddd and matched the report exactly. Verified direct parent and evidence-only commit diff. No execution of Mac binaries by this agent.

| Verified recorded step | Result |
| --- | --- |
| TypeScript and Vite | PASS |
| Studio web tests (13 suites) | 399/399, 0 skipped |
| Debug native Studio and aiversemcp | Built |
| Focused CTest | 24/24, 0 failed |
| markup_opaque_metal | PASS, 0.16 s |
| Catalog | 315 skills and isolated library mappings validated |

Register only the new report in the active manifest. Keep old historical reports retired; do not rewrite their digests. Tests dimension records scoped automated acceptance; documentation dimension records the reviewed existing stage instructions and this current status; handoff remains pass. The other dimensions remain not_run, including skill workflow completeness, live MCP registry audit, interactive Studio/inspector, platform/device and performance acceptance, implementation and architecture review, dependencies, examples, graphs, headless and publishing decisions. No claim that every optional dimension applies; classify against actual scope and policy during subsequent review. No feature readiness or main merge.

Interactive acceptance still needed on real Studio:
1. Open a disposable local project, show Game and Scene. Start MARKUP, annotate and redact, preview/save, reopen immutable archive; test close/cancel and stale frame.
2. Prepare and cancel a reviewed agent request; then submit a real local run and observe exit, restart/reopen and state. No assumption of fix from process exit.
3. Associate a GitHub reference; validate exact URL, scope, confirmation cancellation and readback.
4. Arm a new native capture, reproduce and save reviewed image; verify receipt, comparison and user-confirmed pass/fail/unresolved verdict; exercise timeout and project/view switch.
5. Exercise dependency-protected archive removal, active/pending-run refusal, verdict-before-receipt removal and orphan cleanup. Confirm no game/project mutation or remote deletion.

Other outstanding acceptance: live MCP audit, existing packaged Debug/Release and device bridge coverage, applicable performance and platform verification; strict feature gate and mandatory merged-tree Mac quick suite. A local clean-checkout gate rerun can identify remaining diagnostics, but it does not replace these checks.

Changed only manifest and handoff, preserving tested source paths and original published evidence bytes. No new runtime modifications. Strict gate NOT RUN in this environment.
