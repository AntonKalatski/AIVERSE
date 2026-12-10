# MARKUP Stage 12I-C5D — owner-reported focused Mac acceptance

Branch feature/markup-completion; PR #342.
Parent 3774b98fb6330e5733fc7a677b70421e5fbd3b23. No implementation changes in this evidence-only stage.

Owner supplied the terminal excerpt stored in docs/evidence/markup/stage12ic5d-mac-user-reported.log: 24/24 CTest PASS (including real Metal case at 2.30 seconds, six LIVEPATCH-labeled cases and the Scene capture generation contract), no missing mandatory case according to runner, catalog 315 skills validated. The fail-fast script reached its final focused automated pass line. The final strict gate rejected the checkout as dirty. Expected tested commit is the parent revision above; exact source HEAD is absent from excerpt, so no formal test report or pass status is asserted. Need exact git rev-parse HEAD and JUnit output for formal evidence.

Read tools/agents/evidence.py at the parent revision: checkout_errors calls git status --porcelain --untracked-files=all. The runner checks tracked changes only before this step, so untracked nonignored files are a likely cause. Inspect git status --short --untracked-files=all; do not delete, stash, commit, or ignore unrelated user work automatically. Once clean, rerun only python3 tools/agents/check_feature.py docs/features/aiverse-markup.json --ready. Even with clean checkout, manifest still contains not_run dimensions; do not waive the strict gate or fabricate evidence. Full interactive acceptance, device/platform coverage, relevant formal evidence, and merged-tree Mac quick gate remain open.

Changed only manifest, user-reported evidence excerpt, and this handoff. Main unchanged. No new test execution in this turn.
