# Studio HTML5 — Build panel Protection card (2026-12-12)

Architecture: `apps/studio-web/src/panels/BuildProtection.tsx` (card, shared `src/ui` controls, `<details>` like the
Game window card) and `buildProtectionLogic.ts` (pure: defaults, mode ↔ fields, key server rule mirroring
`engine/pack/ProtectedKey.cpp validKeyServerUrl`, mode texts, warnings, diff). Edits go only through the native
`studio.buildProtection {project, revision, changes}` (`apps/studio-native/StudioSession.cpp`): revision check
against `game.json` "protection", typed validation, `set_manifest`. `studio.buildInfo` adds `protection` and
`protectionRevision`. Types in `src/types.ts` (`StudioProtection`). No browser-side file writes.

Layout: full row when open, container query stacks the description at ≤360 px, long paths wrap (checked at 260 px).

Tests run: `npm run typecheck`, `npm run build`, `npm run test:shell` (68/68, new `tests/buildProtection.test.mjs`).
Captures: real component + theme in Vite/Chromium (no native host). Not run: macOS WKWebView screenshot, native
Studio build. Feature handoff: `docs/agent-handoffs/protected-build-stage4.md`.
