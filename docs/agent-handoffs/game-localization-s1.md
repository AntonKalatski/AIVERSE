# game-localization — stage S1 handoff (agent translation, 9 engine languages, CJK/RTL, fit check)

Branch: claude/project-thread-1dp7wk. Stage commit: 6ddb6aa1e18c3c8d51b3025d20ba258452f5826f (base main fc3ce176).
Roadmap: `ui/game-localization` (in-progress, target 4.1.0). Manifest: `docs/features/game-localization.json`.
Guide: `docs/localization.md`.

## What existed and was reused
engine/i18n (Localization: tables, fallback chain, placeholders, CLDR plurals, pseudo-locale `qps`, check), GameLanguage
(game.json languages, saved choice, OS language), engine/game/Localize key scheme, RmlUi `tr` transform (live
re-evaluation), Lua `game.setLanguage` -> GameClient::applyLanguage, `aiverse_i18n check/extract`, `ui_preview`.
Nothing of that was duplicated.

## Done
- `engine/i18n/Translation.*`: `pendingBatch` (strings + placeholders + plural forms + direction + rules for the agent),
  `applyTranslations` (key exists, placeholders match, plural forms, non-empty, balanced braces; in-place line patch
  keeps comments, drops `// TODO`; re-parse and revert on failure), `languageStatus`, site languages.
- `engine/i18n/ProjectLocalization.*`: game/engine scope tables, `extractTable` (moved from the tool; now also UI
  keys), `addLanguages` ("site" = 9), `checkFonts` (game scope also scans that language's engine strings),
  `estimateFit`.
- `engine/i18n/TextDirection.*`, `FontSet.*` (library `aiverse_text`): RTL languages, Arabic shaping, simplified
  UAX #9, font fallback chain, Noto suggestion. GPU-TWIN exempt comments (per-string control work).
- `engine/ui`: per-glyph fallback fonts (`addFallbackFont`), lazy fonts of the other languages for the picker
  (`addLazyFallbackFont`, read on the first glyph no loaded font has), shaping + per-line visual order in
  GetStringWidth/GenerateString, class `rtl` on documents (+ `.rtl { text-align: right }` in theme.rcss),
  `textOverflows()` (UiTextFit.cpp), `UiLanguage.h` (applyUiLanguage, AIVERSE_UI_TEXT_REPORT writer).
- Client: initUi/applyLanguage call applyUiLanguage with picker fonts (`GameClient::pickerFonts`).
- Engine tables `engine/assets/lang/{de,fr,es,pt-BR,ja,ko,zh-CN}.json`, 571 keys each, written by
  `aiverse_i18n apply --engine-tables` (0 refused).
- `aiverse_i18n languages|status|pending|apply|fonts|fit`, Workspace/MCP ops `i18n_*` (7), Studio panel
  `localization` (HTML5), skill rewrite, docs.

## Tests (real, Linux x64)
- Recorded on 6ddb6aa1: `docs/evidence/game-localization-linux-i18n.json` — aiverse_i18n_text_tests ok, engine table
  check 0 errors (102 warnings: words equal to English such as "OK", "XP"), check_layers OK, site check 0 errors.
- Studio web: `npx tsc --noEmit -p .` clean, `npm run test:dock` 80/80 (before the commit, panel unchanged since).
- aiversemcp tools/list shows the 7 `i18n_*` tools.
- Client (AiverseGame, Vulkan lavapipe, Xvfb, demo copy with site languages + ar, fonts from the system):
  ja menu with CJK fallback, ar menu shaped and right to left, en menu with all language self-names (lazy fonts),
  live switch en -> ja after the screen loaded (`--ui-lua "game.setLanguage('ja')"`), overflow report for a German
  string in a 90dp box (`overflowX 15`). Frames and report: `docs/evidence/localization/`.
- CLI round trip on the demo copy: refused answer with an unknown placeholder, accepted after the fix; fonts check
  lists missing glyphs per language and suggests Noto fonts.
- NOT RUN: full `aiverse_tests` (building), Mac quick gate, Windows, Android, iOS, web, native Studio window,
  `i18n_fit_check` through MCP (ui_preview passes no `--gfx`, so on this Linux container the default GL capture
  is not usable; the same client run was done by hand with `--gfx vulkan`).

## Known limits
- Bidi is simplified (no explicit embeddings/isolates); layouts are not mirrored automatically (`.rtl` rules).
- Engine has no Arabic/Hebrew table; RTL games translate their own strings, engine strings fall back to English.
- The ImGui editor neither shapes RTL nor has CJK fonts (Studio is HTML).

## Next
Mac quick gate on the merged tree (coordinator), phone run of a CJK language, devlog entry + roadmap done at squash.
