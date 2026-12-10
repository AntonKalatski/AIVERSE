# Studio panel InputFlow · stage 3 · typecheck fix · 2026-12-05

Branch `feature/hospital-engine-dec05`. Merged `origin/main` (d84e6570), then 202d379b.

## Change

- `apps/studio-web/src/ui/panelInput.ts`: removed the unused `element` field and the unused
  `lostpointercapture` parameter (TS6133 under `noUnusedLocals`/`noUnusedParameters`).
- `apps/studio-web/src/windowGroups.ts`: `ai_graph: 'gameplay'`. Main registers the AI Graph panel in
  `STUDIO_PANELS` without a window group, which fails `tsc` (TS2741) for every branch.

## Evidence

- Mac job 46 (d21154ba1) stopped with RESULT 4: `tsc` errors above plus `jsonc-parser` missing from the linked
  `node_modules` (stale copy, not a source error), and `make` had no `aiverse_studio_panel_input_tests` target
  because the job configured without `-DAIVERSE_BUILD_TESTS=ON` (the target is inside
  `if(AIVERSE_BUILD_TESTS AND APPLE)`).
- Linux container after this commit, `npm install` of `apps/studio-web/package.json`: `tsc --noEmit` clean,
  `test:shell` 63/63. `test:dock` 40/42: both `nested-dock.mjs` failures expect `ai_graph` in the default tree;
  this branch does not touch `nestedDock.ts` or the tests, so they come from main.
- Not run: CTest `studio_panel_input`, `studio_preview_input`, `aiverse_studio` build (Mac job 52).

## Next

Mac job 52 with `-DAIVERSE_BUILD_TESTS=ON`; then MAIN squashes this branch into main after the merged-tree quick
gate, and the Hospital SDK re-pins `engine.lock.json` to that main commit.
