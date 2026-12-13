# Shipped build size — Stage 4 handoff (automatic engine modules for every project)

Owner: build. Branch `claude/project-thread-6whn87`, commit `c4bc9030` on top of Stage 3 (`c2b3808a`).

## What changed (user decision 2026-12-12: "Всем проектам")

- `tools/aiversebuild/main.cpp` `engineModuleVars`: a missing `packaging.engineModules` now means `["auto"]` for
  every project (log line `модули движка: автоотбор …`). `["all"]` keeps the old link-everything CMake defaults;
  mixing `all` with other names is an error. The Stage 2 size-report hint about a missing list is gone.
- `apps/editor/core/Projects.cpp` and `tests/tests_editor.cpp` are back to main (the new-project-only entry is no
  longer needed).
- Studio Size card: unchecking automatic modules writes `["all"]`, checking it removes the key; `studio.buildInfo`
  reports `auto` for a missing list or `["auto"]`, `all` for `["all"]`, otherwise `custom`.
- Docs: `docs/build-size.md`, `docs/overview.md`, `docs/agents/contracts/build-testing.md` (new optional modules
  must be detected conservatively by auto), skill `aiverse-release-build` step 3f.

## Tests (real runs)

- `bash tests/build/build-size/run.sh`: PASS (`docs/evidence/build-size-stage4-contract.json`).
- `apps/studio-web` `npm run test:shell`: 70/70 (`docs/evidence/build-size-stage4-studio-web.json`); typecheck OK.
- `aiversebuild --check-engine-modules` on `demos/order-upgrade`: no list → auto (Vulkan, FX, city etc. OFF,
  the demo's game modules ON); a copy with `["all"]` → legacy defaults.
- `StudioSession.cpp` `-fsyntax-only`: OK. Not run: Mac/Android/iOS (on main after the squash, via coordinator).

## Next

Squash after the 4.0.0 tag (coordinator signal), then Mac/Android checks on main, devlog and roadmap.
