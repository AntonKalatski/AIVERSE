# MARKUP Stage 12I-C5E — refresh active evidence without rewriting history

Branch feature/markup-completion; PR #342.
Parent 7037a1bcc4f7c8d000cf3f5e4076b57898ac1945.
Owner confirmed tested revision 3774b98fb6330e5733fc7a677b70421e5fbd3b23 and focused CTest 24/24 including real Metal 2.30 s, catalog 315 skills. Strict --ready rerun on clean parent reported 40 errors: 18 not_run checks and 11 stale report trees plus 11 digest mismatches. The earlier untracked-file blocker was resolved by the owner.

## Changes

- Remove stale reports from the active test_reports index only. Historical files and original digest fields are unchanged and remain in the repository. Do not repair mismatches by generating a new hash for old content.
- Add the existing verified aiverse-markup-bridge skill link; keep its readiness dimension unverified until current workflow coverage is reviewed.
- Mark handoff dimension pass with actual handoffs as evidence; remaining unverified dimensions stay not_run. No feature readiness claim.
- Runner accepts an explicit --automated-only mode for recording a successful automated run with tools/agents/evidence.py. Default still runs strict --ready. Require clean checkout including untracked files before and after the run. Print the tested commit SHA.

## Retired historical reports (not current acceptance evidence)

- docs/evidence/markup/stage4a-mac-20cc1cb53.json
- docs/evidence/markup/stage5-8-mac-895b6da742.json
- docs/evidence/markup/stage9a-mac-a523568bec.json
- docs/evidence/markup/stage10b-linux-f2f027fa.json
- docs/evidence/markup/stage11a-ui-coverage.json
- docs/evidence/markup/stage11b-ui-alpha.json
- docs/evidence/markup/stage11c-reactive-stats.json
- docs/evidence/markup/stage11d-post-execution.json
- docs/evidence/markup/stage12a-studio-capture.json
- docs/evidence/markup/stage12b-studio-pointer-geometry.json
- docs/evidence/markup/stage12c-scene-capture.json

## New formal evidence

From a clean checkout after pulling the C5E revision, reuse the existing external CMake build directory and record one current focused automated run:
```sh
export BUILD_ROOT="$BUILD_VOLUME/AIVERSE-test"
python3 tools/agents/evidence.py --id markup-stage12ic5e-mac -- bash tools/markup-stage12-mac.sh --automated-only
```
The repository recorder stores stdout, exit code, current SHA and SHA256 in docs/evidence/markup-stage12ic5e-mac.log.txt and docs/evidence/markup-stage12ic5e-mac.json. Inspect both, including private paths and secrets, before publishing. The runner must exit 0; a failed report must not be added as passing evidence. Reuse the native build cache, not stale binaries. The recorder requires a clean checkout, so commit reviewed evidence before rerunning strict readiness.

## Verification and next

Inspected the strict gate, evidence recorder, existing report schema, catalog entry and runner at the parent. User output confirms the above prior focused results. New runner, formal recording, structural/strict gate and remaining acceptance NOT RUN here. No main changes.

Next: obtain the fresh report and log; register them, review the remaining dimensions using actual source, catalog/MCP audits and acceptance evidence. The interactive Studio workflow, platform/device and performance gaps, publishing policy, and merged-tree Mac quick gate remain open. No bypass of strict readiness.
