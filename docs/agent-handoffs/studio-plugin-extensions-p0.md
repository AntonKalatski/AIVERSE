# studio-plugin-extensions — P0 contribution registry

Branch: claude/project-thread-yjy40b
Tested SHA: 30a408c042f55f756cf5eec909eadaad26c4b402

## What changed
- `apps/studio-web/src/contributions.ts`: registry of menu items, menu overrides and slot content with owners,
  stable ids, disposables and `disposeOwner`.
- `apps/studio-web/src/components/ExtensionSlot.tsx`: `ExtensionSlot` with a per-contribution error boundary and
  `useContributionRevision`.
- `apps/studio-web/src/App.tsx`: the menu bar and command palette apply the registry.
- `apps/studio-web/tests/contributions.test.mjs` in `npm run test:dock`.
- Design and API: `docs/handoff/studio-html5/plugin-extensions.md`; skill note in `aiverse-editor-extension`.

## Tests (Linux container)
`python3 tools/agents/evidence.py --id studio-plugin-extensions-p0-linux -- bash -c "cd apps/studio-web && npx tsc --noEmit && npm run test:dock"`
→ exit 0, 49/49 tests pass (docs/evidence/studio-plugin-extensions-p0-linux.json). `vite build` also succeeded.
NOT RUN: desktop WKWebView, Mac quick gate.

## Limits
No built-in window has a slot yet and no plugin code calls the registry; Studio behaves as before.

## Next
P1: manifest `aiverse-studio-plugin-1`, enable/disable state, permissions consent, generic native loader.
