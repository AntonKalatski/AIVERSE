---
name: aiverse-localization
description: Localize an AIVERSE game or engine UI - add languages, translate string tables as an agent (pending/apply with placeholder and plural checks), fonts for CJK/Arabic/Hebrew, right-to-left text, check that text fits on phone screens, live language switch.
---

# Localization

Guide: `docs/localization.md`. Runtime and table format: `engine/i18n/README.md`. Engine strings live in
`engine/assets/lang/<tag>.json` (the 9 site languages: en, ru, zh-CN, ja, ko, es, pt-BR, de, fr); a game's in its
`lang/<tag>.json`, which may also override engine keys.

1. Every user-facing text is a key: RML uses `{{ 'key' | tr(lang) }}` or `@key`, data uses lang keys (briefings,
   objectives, dialogs, unit names). Never concatenate sentences - one key per full sentence with placeholders.
2. Add languages: MCP `i18n_languages_add {"languages": ["site"]}` (or tags such as `"ar"`), CLI
   `aiverse_i18n languages --project <game> --add site`. Writes `game.json` "languages" and `lang/<tag>.json` with every
   translatable key (game data and UI keys); new keys carry the source text and `// TODO`.
3. Translate in batches - this is the agent step:
   - `i18n_pending {"lang": "<tag>", "limit": 50}` returns strings with their placeholders, the plural forms the
     language needs, direction and rules.
   - Translate for a game UI: short, natural register, length close to the source. Keep `{placeholders}` (they may
     move), `{{ }}`, markup, `\n`, printf specifiers (`%d`, `%.3f`). Plural keys: an object with every listed form
     (ja/ko/zh: only `other`; ru: one/few/many/other).
   - `i18n_apply {"lang": "<tag>", "translations": {"key": "text", ...}}`. It validates each answer (key exists,
     placeholders match, plural forms, non-empty) and patches the file in place; refused answers come back with the
     reason - fix and apply them again. Repeat until `i18n_status` shows no TODO.
   - Engine tables: the same ops with `"scope": "engine"` (CLI `--engine-tables`). A new engine key goes into
     `en.json` and `ru.json` in the same change; the other languages fall back to English until translated.
4. Fonts: `i18n_fonts` lists characters no UI font has, per language (engine strings in that language count). Fix:
   put a font into the game (Noto Sans SC/JP/KR/Arabic/Hebrew... as suggested) and add `"@font": "fonts/x.ttf"` to that
   language's table. It is used per glyph only where the game font lacks one; other languages' fonts load lazily for
   the language picker.
5. Right-to-left (ar, he, fa, ur...): shaping and bidi reordering are automatic; documents get class `rtl` (default
   theme right-aligns). Mirror custom layouts with `.rtl` rules. `"@direction"` overrides.
6. Fit: `i18n_fit_estimate` (instant, real font widths vs source) then `i18n_fit_check` (real client per language on
   a small phone incl. pseudo-locale `qps`; reports text overflowing its box or clipped; `"screenshots": true`).
   Shorten translations or give the layout room until both are clean. Needs a display.
7. Check tables and documents: `aiverse_i18n check --project <game>` (or `ui_validate`) - missing keys, placeholder
   mismatches, hard-coded RML text, missing `@language`. Exit 1 on errors; fix all errors.
8. Look: `ui_preview {"lang": "<tag>", "device": "iphone-se"}` for screens that matter. Live switch in game:
   `game.setLanguage(tag)` (Lua) or the engine menu picker; `--lang <tag>` / `AIVERSE_LANG` force one for tests.
9. Documentation translations follow `skills/workflow/aiverse-docs-upkeep`.

Runtime library: `aiverse_i18n` (engine/i18n) + `aiverse_text` (TextDirection, FontSet). Tooling: the `aiverse_i18n`
executable (`tools/i18n`), Workspace ops in `apps/editor/core/LocalizationOps.cpp`, Studio panel **Localization**.
