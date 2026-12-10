# MARKUP Stage 12I-C5A — independent portable recheck and focused Mac acceptance runner

Owner Studio; branch feature/markup-completion; PR #342.
Base and tested source revision ef3966d7279de2fce1f72209790b065a743e2e41.
Runner and evidence commit b431ca2e713d2facbde7201c66378878b8a9a157.

No runtime behavior changed. Independently reconstructed seven exact Git blobs from the base revision, verified each with git hash-object, ran the fresh native capture intent fixture 55/55 in default and optimized GCC 14.2.0 builds, two isolated Node 22.16.0 web fixtures 7/7 combined and strict TypeScript 5.8.3 on the two standalone pure modules. See docs/evidence/markup/stage12ic5a-isolated-recheck.log. Previous journal results are not independently re-executed in this stage. Full repository clone still fails DNS. CI 47814167616 for the base was observed with twelve queued jobs and Linux arm64 gcc in progress, no completed results. Existing studio-html5-web and studio-validation workflows contain actual native and web builds; no result for those workflows is asserted.

Added tools/markup-stage12-mac.sh (exact tested script blob d0555a85c8400650204c1be07ef28710eda010ce). Run from a clean branch checkout with BUILD_ROOT set to the designated external directory dedicated to this worktree:
```sh
bash tools/markup-stage12-mac.sh
```
The script requires macOS and Node 22+, builds web assets from the committed snapshot on the external volume, enables Debug native Studio, MCP and local Object transactions, builds 24 existing focused test targets (plus Studio and MCP), executes filtered CTest and rejects missing/skipped cases including markup_opaque_metal. It checks the skill catalog and then the strict feature gate. Bash syntax and Linux refusal (exit 2) passed; names were checked against root and Studio CMake declarations. The runner was not executed on macOS, so neither its full execution nor any integrated result is claimed. It does not repair feature manifest evidence, run the live MCP registry audit or launch the GUI automatically. A strict gate failure is expected until all existing missing acceptance evidence is supplied. Do not waive it.

Remaining manual acceptance on actual Studio/Metal:
- Start Game and Scene MARKUP, verify capture readiness, stale-frame refusal, redaction preview, save and reopen of content-addressed single and paired images.
- Confirm/cancel a reviewed agent request; observe a real native launch and exit, refusal and interrupted/unresolved records after restart. Check the original feedback ID and the correct run, not only exit code.
- Confirm a GitHub association, verify reopen, malformed URL rejection and no implicit remote operation.
- Arm a fresh recheck after exit, capture and save within the allowed lease/deadline. Verify the receipt is not a verdict, compare exact images, confirm pass/fail/unresolved and reopen. Repeat with cancelled/expired intent, stale frame, view retirement and project change.
- Verify dependency-blocked image removal, active-run refusal, verdict-before-receipt removal, orphan recovery, native cancellation and no silent deletion. Exercise damaged journal refusal.
- Perform previously outstanding packaged Debug client, device/bridge/LivePatch and GPU checks recorded in the existing manifest. Rebuild and audit live MCP/Studio operations where applicable. Record actual test evidence, update manifest, then run strict gate and merged-tree Mac quick suite before squash integration.

Changed files: tools/markup-stage12-mac.sh, docs/features/aiverse-markup.json, docs/evidence/markup/stage12ic5a-isolated-recheck.log, this handoff. Existing runtime and main unchanged. Full native/HTML/TS, CTest, real Metal and interactive tests, catalog, strict feature gate and merged-tree suite remain NOT RUN here.

Next C5B: execute focused runner on real Mac, collect exact failing targets/logs, fix failures and complete live acceptance. Do not mark the feature ready or merge before mandatory evidence.
