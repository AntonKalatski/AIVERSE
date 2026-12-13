# human-creator-plugin — initial handoff

Owner: vivid
Branch/SHA: AIVERSE `claude/project-thread-10f1ke` (plugin API components, 1e987fe1 + docs commit);
plugin repository chromealex/AIVERSE-SDK-HumanCreator `main` 1c24737.

Architecture/API:
- `StudioPluginApi` (apps/studio-web/src/pluginHost.ts) gains `components: { NativeViewport, AssetReferencePicker }`
  and `nativeConnected()`, so a trusted plugin can render the same viewport and asset picker as built-in windows.
- The plugin bundles the engine's Human Creator / Human Appearance panel sources pinned in its `engine.lock.json`
  (revision + SHA-256 per file, plus contract files humanCreatorApi.ts, pluginHost.ts, StudioHumanCreator.h).
  Shims bind Studio's React, UI kit, bridge and components as ES live bindings at `activate(studio)`.
- `activate` replaces `window.human_creator` and `window.human_appearance` through `studio.parts.replace`.
  Disabling the plugin restores the built-in windows. Runtime, MCP and the native session stay in the engine.
- Package `dist/HumanCreator-<ver>.zip` (`aiverse-studio-plugin-1`, trust trusted, permissions project.read/write,
  studio `>=4.1.0 <5.0.0`).

Changed paths: apps/studio-web/src/pluginHost.ts, docs/handoff/studio-html5/plugin-extensions.md, docs/vivid.md,
skills/editor/aiverse-human-creator/SKILL.md, docs/features/human-creator-plugin.json, roadmap/policy entries.

Tests (Linux): studio-web typecheck, build, `npm run test:dock` 75/75. Plugin repo, clean copy of the CI flow:
`engine.py fetch` 37 files verified, build from 34 engine files, `node --test` 3/3, package, Studio's
`manager.verify` accepts the archive. Desktop Studio with the plugin installed: NOT RUN (Mac check pending).

Risks: the plugin bundles engine panel sources at a pinned revision; when the facade or panels change, re-lock
(`AIVERSE_ROOT=<checkout> python3 tools/engine.py lock`) and release. The Studio range is syntax-checked only.

Next: squash this branch to main, re-lock the plugin to that main commit, release v0.1.0, add the catalog entry
in AIVERSE-PACKAGES, Mac check in desktop Studio. Stage S2 (after the Mac check): move panel sources into the plugin
repository and drop the built-in windows from Studio.

## S1 result

PR #456 squashed to main 4790eb45. Plugin 0.1.0 released (AIVERSE-SDK-HumanCreator v0.1.0, asset 64166 bytes);
Mac 2026-12-12: built-in Creator and plugin load a MakeHuman-built character, the Age edit applies. Catalog listing
AIVERSE-PACKAGES PR #13 (released, unsigned) merges after per-plugin signatures (PACKAGES PR #14) and Mac signing.

## S2 — windows only in the plugin (user decision 2026-12-12: "Plugin only")

- Moved to the plugin repository `src/web` (same layout as apps/studio-web/src): panels/generated/HumanCreatorPanel and
  HumanAppearancePanel (+css), the Human* controls, CharacterViewport, schemas, stores, hooks, humanCreatorApi.ts;
  tests humanCreatorSchema/humanLookSchema/facade; native capture harnesses vivid*.tsx + vividReference.mjs
  (now `tests/native`, AIVERSE_ROOT serves Studio's page through Vite).
- Studio: window kinds human_creator/human_appearance removed (STUDIO_PANELS, titles, homes, default layouts, groups,
  renderer). `HUMAN_CREATOR_PANELS` maps them to `plugin:human-creator/creator` / `/appearance` in normalizeDockTree,
  so saved layouts keep their tabs; the Character workspace opens the plugin windows; their titles are seeded so tabs
  keep names before install. Missing-plugin tab text now says "not installed". Colour helpers for Lighting moved to
  `src/colorHex.ts`; the page CSS of the windows moved into the plugin.
- Native side unchanged; `tests/humanCreatorNative.test.mjs` keeps the typed-method/native-handler check in Studio.
- Plugin 0.2.0: contributes.windows creator/appearance via `studio.windows.register` (no more parts.replace).
Next: re-lock plugin to the squashed main commit, release 0.2.0, update catalog PR #13 to 0.2.0, Mac check.
