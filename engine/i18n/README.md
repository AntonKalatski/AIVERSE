# engine/i18n — localization

Presentation-only. Nothing here may feed the simulation: translated text is never hashed, compared
or stored in sim state, and the client localizes its own display copy of `Rules`.

## Files

| File | What |
|---|---|
| `Localization.{h,cpp}` | string tables, fallback chain, `{placeholders}`, CLDR plural rules, pseudo-locale, `check()` |
| `GameLanguage.{h,cpp}` | `game.json` languages, choosing the language (saved → OS → source), loading engine + game tables |
| `SystemLanguage.cpp` | OS languages: CoreFoundation (macOS/iOS), `GetUserPreferredUILanguages` (Windows), `navigator.languages` (web), system properties (Android), `LANGUAGE`/`LANG` (Linux). `AIVERSE_LANG=de` overrides everywhere |
| `engine/i18n/SourceStrings.{h,cpp}` | `mapStem()` and `collectSourceStrings()` read project JSON without game rules. GPU-TWIN: exempt — infrequent project JSON and string processing. |
| `engine/game/Localize.{h,cpp}` | `localizeRules()` and localized player names for the game client |
| `Translation.{h,cpp}` | agent translation: `pendingStrings` / `pendingBatch` (what to translate, with rules), `applyTranslations` (validated, in-place patch of the table), `languageStatus`; site languages |
| `ProjectLocalization.{h,cpp}` | a project's tables (game or engine scope), `extractTable`, `addLanguages`, font check, width estimate |
| `TextDirection.{h,cpp}` | RTL languages, UTF-8, Arabic shaping, simplified Unicode bidi (`toVisual`) — library `aiverse_text` |
| `FontSet.{h,cpp}` | fallback chain of TrueType fonts: missing glyphs, shaped text width, suggested Noto font per language — library `aiverse_text` |
| `tools/i18n` | `aiverse_i18n check` / `extract` / `languages` / `status` / `pending` / `apply` / `fonts` / `fit` |
| `apps/editor/core/LocalizationOps.cpp` | MCP / Studio ops `i18n_*` (docs/localization.md) |
| `engine/assets/lang/<tag>.json` | engine/client strings (`en` is the base; the 9 site languages) |
| `<project>/lang/<tag>.json` | a game's strings; may also override engine keys |

## Table format

```jsonc
{
  "@language": "Русский",                 // name of the language in itself (language menu)
  "menu": { "map": "Карта" },             // nested objects flatten to "menu.map"
  "notice.built": "Построено: {name}",    // dotted keys work too
  "hud": {
    "wave_in": { "one": "Волна через {count} секунду", "few": "… секунды", "many": "… секунд", "other": "… секунды" }
  }
}
```

- Placeholders: `{name}`; `{{` / `}}` for literal braces. Unknown placeholders stay visible.
- Plurals: an object whose keys are only `zero/one/two/few/many/other` (with `other`). The form is
  chosen by the `count` argument (or the first numeric argument). `requiredPlurals(lang)` lists the
  forms a language needs (ru/uk: one, few, many, other; en: one, other; ja/zh: other).
- Lookup chain: `pt-BR` → `pt` → game source language → `en` → caller's fallback → the key itself.

## Using it in code

```cpp
i18n::Localization loc;
i18n::loadGameLocalization(loc, reader, i18n::readGameLanguages(manifest), tag);
loc.tr("notice.built", i18n::Args().str("name", type.name));
loc.tr("hud.wave_in", i18n::Args().num("count", seconds));
loc.trOr("type.footman", "Footman");          // data text as the fallback
loc.text("@campaign.intro");                  // "@key" in data → lookup
```

In RmlUi documents (`engine/assets/ui/*.rml`, or a game's `ui/*.rml` override), static text uses
the `tr` transform of the client's data model:

```html
<h2>{{ 'menu.map' | tr(lang) }}</h2>
```

`lang` is only there so the text is re-evaluated when the player switches language (no document
reload). Text with values (`Health {hp} / {max}`) is formatted in C++ and bound as a variable.
`aiverse_i18n check` reports unknown keys and hard-coded words in documents.

Every user-facing string goes through `tr()`; add the key to `engine/assets/lang/en.json` **and**
`ru.json` in the same change (`aiverse_tests` fails if `ru` misses a key or a placeholder differs).
The other languages fall back to English until `aiverse_i18n pending/apply --engine-tables` translates them.
Never build sentences by concatenation (`"Built: " + name`) — word order differs between languages;
put the whole sentence in the table with placeholders.

## Game data keys

Names in `rules.json`/maps stay in the game's `sourceLanguage` and need no change. Translations live
under derived keys: `game.name`, `map.<stem>.title|name|player.<n>`, `resource.<id>`, `type.<id>`,
`tech.<id>`, `faction.<id>`, `ability.<id>`. A name written as `"@my.key"` uses that key instead.

```sh
aiverse_i18n extract --project templates/skirmish --lang de --write   # creates/updates lang/de.json, // TODO marks new keys
aiverse_i18n check   --project templates/skirmish                     # errors: bad placeholders/plurals; warnings: untranslated
```

## Testing

- `--lang ru` on the client command line, or `AIVERSE_LANG=ru`.
- `--lang qps`: pseudo-locale — every string accented and ~35% longer in `[ ]`. Text that shows up
  plain is hard-coded; text that gets clipped needs a wider layout.

## Fonts and text direction

The default UI font (Noto Sans) covers Latin, Cyrillic and Greek. CJK, Arabic, Hebrew, Thai, Hindi
need their own font: a table names it with `"@font"` (several separated by `,`). The client
(`engine/ui/UiLanguage.h`) loads it into the UI as a per-glyph fallback (`UiLayer::addFallbackFont`),
and registers the other languages' fonts lazily (`addLazyFallbackFont`, read on the first glyph no
loaded font has) so the language picker shows every language's own name. `aiverse_i18n fonts` lists
missing glyphs per language and suggests a Noto font.

Right-to-left languages (`isRtlLanguage`: ar, he, fa, ur, ps, sd, yi, dv, ug, ckb; `"@direction"`
overrides) are shaped (Arabic presentation forms, lam-alef) and reordered per line by the UI font
engine (`i18n::toVisual`, simplified UAX #9). Every document gets class `rtl`. The ImGui editor does
neither (Studio is HTML).

## Text fit

`UiLayer::textOverflows()` lists text wider/taller than its box or cut by a clipping ancestor or the
screen. With `AIVERSE_UI_TEXT_REPORT=<file>` and `AIVERSE_EXIT_AFTER_FRAMES=N` the client writes it
as JSON in its last frames; the `i18n_fit_check` op runs that per language and device.

## GPU twins

Exempt (`GPU-TWIN: exempt`, rows in `engine/compute/ComputeTwinCatalog.h`): `TextDirection` (per-string
shaping and bidi order of short UI lines), `FontSet` (tool-side glyph lookup and widths),
`ProjectLocalization` (file and string handling) and `engine/ui/UiTextFit.cpp` (one walk of the
element tree per request). All are control or I/O code on small inputs, not bulk computation.
