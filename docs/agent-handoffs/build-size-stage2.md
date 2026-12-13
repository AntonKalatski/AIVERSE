# Shipped build size — Stage 2 handoff

Owner: build. Branch `claude/project-thread-6whn87`: stage commit `2d802067` on top of Stage 1 (`a7dc4c66`). Not on main yet: the
squash waits until the 4.0.0 tag (coordinator), then Mac/Android checks run on main.

## What changed

- New projects (`apps/editor/core/Projects.cpp` `createProject`): `game.json` gets
  `packaging.engineModules: ["auto"]` unless the template already chose modules. Existing projects are not
  touched (user decision card pending: new projects only is the recommended option and what is implemented).
- `aiversebuild` size report: a hint line when `packaging.engineModules` is missing (all optional modules linked),
  and a line when `optimizeSize` is off for a Release build.
- Studio Build panel **Size** card (`apps/studio-web/src/panels/BuildSize.tsx`, logic `buildSizeLogic.ts`):
  optimise Release size, select engine modules automatically (only offered when the list is missing or exactly
  `["auto"]`; a custom list is never rewritten), Android `x86_64` for the emulator (Android target only).
  Native `studio.buildSize` in `apps/studio-native/StudioSession.cpp` (revision check like `studio.buildProtection`,
  writes `packaging` through `set_manifest`); `studio.buildInfo` returns `size` and `sizeRevision`.

## Tests

- `apps/studio-web`: `npm run typecheck` (via `npm run build`) PASS, `npm run build` PASS, `npm run test:shell`
  70/70 including `tests/buildSize.test.mjs` (2 tests).
- `c++ -fsyntax-only` on `StudioSession.cpp` and `Projects.cpp`: OK. `aiversebuild` rebuilt with no warnings.
- `tests/tests_editor.cpp` `project_file_create_resolve_migrate` gained a check for the new blank project's
  `engineModules`; NOT RUN here (editor test binary not built in this container); runs in the Mac gate on main.
- Captures of the card rendered from the real component and theme (Vite + Chromium, no console errors):
  `docs/evidence/build-size/studio-size-{all-modules,auto-android,off}.png`. Web smoke of the Stage 1 demo build:
  `docs/evidence/build-size/web-stage1-smoke.png` (first map frame reached; the `[pack] mounted` console error
  the smoke script flags is pre-existing on main too).

## Next

Stage 3: web transfer size in the report and precompressed copies; then GLSL text out of Metal-only Apple builds.

## Superseded by Stage 4

The user chose automatic engine modules for every project, not only new ones. Stage 4 removed the new-project
`engineModules` entry in `Projects.cpp`, its `tests_editor.cpp` check and the size-report hint (both files are back
to main); see `docs/agent-handoffs/build-size-stage4.md`.
