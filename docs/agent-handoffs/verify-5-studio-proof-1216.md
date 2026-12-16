# Combined Studio acceptance on 2026-12-16

The local branch `codex/verify-5-studio-proof-1216` tested clean candidate
`a161f048004c58eaf3fca736879996d721f20a4e`.
Commit `3bd90158acd50ca75c15439a5a52ef0c69baa81b` adds only
`docs/evidence/combined-5-studio-proof-1216.json` and its sibling
`combined-5-studio-proof-1216.log.txt`. This stage changed no public API,
project format or runtime sources. The previous report remains available for
the earlier candidate.

## Build and scope

The test checkout matched the previous Studio, migration and web test sources.
A compiler dependency scan covered 30 native translation units. Twelve
included the updated `engine/compute/ComputeTwinCatalog.h`. Some also
included `engine/view/game/GameView.h`, `engine/render/GeometryScene.h`
and `engine/render/StrataTriangleBudget.h`. Those twelve were recompiled
serially from the local CMake compilation database with `-O0 -g0`.
StudioSession, LIQUA and the native test host were relinked after the shared
Mac build had completed their dependencies. The Mac build log was checked
for each target before using any shared artifacts. The cached frontend and
tests matched the checkout byte for byte. The application used a test bundle,
temporary projects and isolated user profiles.

## Local verification

`python3 tools/agents/evidence.py --id combined-5-studio-proof-1216`
recorded the full shell command and output. Exit code 0, Git provenance and
log SHA-256 verified. The command includes these checks.

- `python3 tools/studio/migration_audit.py --strict` found no new native
  ImGui violations. The registry check found 59 unique tool groups.
- `python3 -m unittest discover -s tools/studio -p "test_*.py"` passed
  all 77 tests against the local Vite bundle. The complete web run with
  `node --experimental-strip-types --test --test-concurrency=1` and the
  native collaboration helper passed 533 tests without skips.
  `npm run typecheck` passed.
- `"$M/session_tests"` passed `--xr`, `--project-migration`, `--splats`
  and `--pulse`. `"$M/liqua_tests"` and `python3 tests/liqua_mcp.py`
  passed preview, persistence and history checks.
- Seven native Studio input checks, eleven software XR tests, the standalone
  migration and InputFlow XR programs, `node tests/xr/webxr_pack.mjs`
  and `python3 tests/xr/mcp_recording.py` passed.
- `python3 tests/studio_plugin_manager.py`, `bash tests/studio_plugins/run_standalone.sh`
  and `python3 tests/studio_plugins/project_compatibility.py` passed. The
  standalone and linked flows checked a migration conflict without writes,
  explicit confirmation and idempotence. The native WebView exercised plugin
  API negotiation. `python3 tests/studio_plugins/input_context_warnings.py`
  passed active and inactive bindings, hand changes, revert and explicit save.

## Limits and next step

CI and hardware tests were **NOT RUN** by this focused verification task.
No external publication, headset, phone, camera or microphone was used.
Static UI counts do not establish full editor parity. The integrator should
attach this report to the applicable feature records, run their strict
readiness checks and assess the independent complete Mac gate before landing.
