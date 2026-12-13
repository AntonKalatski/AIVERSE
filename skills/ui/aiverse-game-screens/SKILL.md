---
name: aiverse-game-screens
description: Build the game's own AIVERSE screens (main menu, levels, shop, profile, settings, results, popups) and HUD with RmlUi and Lua through MCP, validated and previewed on phone profiles.
---

# Game screens and HUD

1. `ui_api` - templates and bindings; `ui_contract` - HUD documents, data bindings, events. Read `docs/ui-scripting.md`.
2. `ui_screen_create {name, template, start?, popup?}` (blank, home, levels, shop, profile, settings, result, dialog). It writes `ui/screens.json` and profile/shop data when missing; `start: true` replaces the engine main menu, `result` becomes the after-match screen.
3. Edit `ui/screens/<name>.rml`, `ui/skin.rcss`, `ui/hud.rml` with `game_file_write`; the game's `ui/` overrides the engine's. Texts are lang keys (`@lang.key`) in `lang/*.json`, never concatenated sentences.
4. `ui_validate` - fix every error.
5. `ui_preview {screen, device}` on several profiles: `device_list` (iPhone, iPad, Pixel, Galaxy, Redmi, desktop) -> `device_set {device, orientation, safeArea: true}`; check cut-outs and safe areas.
6. HUD in a match: `play_start` + `view_screenshot {window: game}`.
7. Screen list: `ui_screen_list`, `ui_screens_config`; remove with `ui_screen_delete`.

Runtime library: none. Workflow over the engine MCP UI tools.

## Reusable UI artwork

Call `ui_sprites_preview` with `{"style":"auto","scale":2}` for a new design
covering controls and resource icons. Repeat without a seed for variations.
For painted controls choose `{"style":"illustrated","variant":26,"seed":26,"expanded":true}`.
Vary the artwork with variant 1–100 and the palette with the seed. Keep
the chosen variant and expanded flag on create. Expanded packs include
50 resource icons. The 10-icon layout remains available by default via MCP.
Keep an optional accent such as `#36dace` to vary geometry around a brand color.
To save the chosen preview, send its returned `seed`, the same style, scale and
any accent override to `ui_sprites_create` with a fresh `name`. For fixed styles
choose `modern`, `flat`, `candy`, `pixel`, `relic` or `neon` and omit the seed. Link
`../sprites/<name>/sprites.rcss` from the screen. Size the `kit-button` and
`kit-coin` elements explicitly. Use one kit per document. Check the real screen
with `ui_preview`. See `docs/ui-scripting.md` and `tools/art2d/UiSprites.h`
(host target `aiverse_ui_art`). The generator never edits the screen or replaces a pack.

Use `aiverse-ui-constructor` for ten numbered previews before choosing a style.
For runtime resizing, request a component such as
`{"style":"modern","component":{"kind":"frame","horizontal":"round","vertical":"mirror","centerMode":"stretch"}}`.
Keep `patch.png` next to the exported RCSS and apply `kit-frame` to an element with explicit dimensions.
The same edge and center options work for `button`. Choose `stretch`, `repeat`, `round` or `mirror`.
Use `transparent:true` on a frame to omit the interior. Inspect more than one size.
For 16 roles in four states request `{"style":"flat","component":{"kind":"buttons"}}`.
