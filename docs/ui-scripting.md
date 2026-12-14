# Game screens and Lua in the UI

A game can have its own screens — main menu, level select, shop, profile, settings, rewards, popups —
written as RmlUi documents (HTML/CSS) with Lua logic. Everything lives in the game folder; no engine code.
Agents build them through MCP (`ui_*` tools, below).

## Files

| File | What |
|---|---|
| `ui/screens/<name>.rml` | one screen; links `../theme.rcss`, `../screens.rcss`, `../skin.rcss`; content inside `<div class="root" data-model="meta">` |
| `ui/screens.json` | `{"start": "home", "afterMatch": "result", "screens": {"dialog": {"popup": true}}}` — `start` replaces the engine main menu, `afterMatch` opens after every match with `params.result` |
| `ui/profile.json` | default player profile (any JSON: currencies, level, unlocks); the player's copy is saved per game |
| `ui/shop.json` | `items` (bought with profile currencies), `products` (real money, ids from game.json `store.products`), `rewarded` (watch an ad, `cooldown` s) — each `{id, name, description, icon, price, give, once}` |
| `ui/main.lua` | optional: runs once at start; `require('x')` loads `ui/x.lua` |
| `lang/<language>.json` | texts: `@key` as a whole text node / attribute in documents, `game.tr('key', {n = 1})` in Lua |

Engine side: `engine/assets/ui/lib/meta.lua` (ui / profile / shop, runs before `ui/main.lua`),
`engine/assets/ui/screens.rcss` (styles), `engine/ui/templates/*.rml` (MCP templates).

## In documents

- Lua: `<script>...</script>`, `<script src="x.lua"/>`, `onclick="ui.open('shop')"` (any `on<event>`; `element`,
  `event`, `document` are set). All documents share one Lua state.
- Data model `meta` (`{{...}}`, `data-for`, `data-if`, `data-class-*`, `data-attr-*`):
  - `profile` — `{{profile.gold}}`, `{{profile.stats.wins}}`;
  - `params` — what `ui.open(name, params)` passed; `screen` — current screen;
  - `shop` — rows of `shop.list()`: `id, kind (item|product|rewarded), name, description, icon, priceText, owned, affordable, ready`;
  - `game` — `{name, maps, language, touch}`; `safe` / `safeStyle` (put `data-attr-style="safeStyle"` on `.screen`: notch, home indicator, ad banner);
  - any key set with `ui.set(key, value)` (`state` is a free table);
  - events: `data-event-click="call('shop.buy', it.id)"` (any global function by dotted name), `open('shop')`, `back()`.
- Static text: `@meta.play` (engine keys `meta.*`, `currency.*`, `price.*`, `shop.*`; the game adds its own).
  Screens reload in the new language when it changes.
- CSS (`screens.rcss`): `.screen` > `.screen-header` (`.screen-title`, `button.back`) + `.screen-body` + `.screen-footer`;
  `.currencies .currency`, `.tabs`, `.cards .card` (`.card-title .card-text .card-icon`), `.list .list-row(.locked)`,
  `.stats .stat` (`.stat-value .stat-label`), `.progress-bar > .progress-fill`, `.badge`, `.avatar`,
  `button.primary / .secondary / .big`, `.popup-bg > .popup.panel`, `.row .grow .center .muted .spacer`.
  Skins (`ui/skin.rcss`) restyle them. RmlUi has flexbox and `@media (orientation: portrait)`; no box-shadow, filters
  or `linear-gradient` (use `decorator: vertical-gradient(#a #b)`).

## Lua API

- `ui` — `open(name, params)`, `back()`, `replace`, `reset`, `home()`, `popup(name, params)`, `closePopup(name?)`,
  `current()`, `root()`, `params(name?)`, `document(name?)`, `isOpen(name)`, `set(key, value)`, `get`, `refresh`,
  `screen(name, {open = fn(params, doc), close = fn(doc), back = fn() -> handled})`, `start(name)`.
  Esc / Android back calls `ui.back()`.
- `profile` — `get(path, default)`, `set(path, v)`, `add(path, n)`, `can(costs)`, `spend(costs) -> ok, missing`,
  `give(gifts)` (numbers add, other values are set), `merge(t)`, `reset()`, `save()`, `data`. Paths are dotted
  (`"stats.wins"`); every change is saved and refreshes `{{profile...}}`.
- `shop` — `list(kind?)`, `buy(id) -> ok, reason` (currencies), `buyReal(productId, fn(ok, state))` (store; grants once
  per purchase token, then finishes it; late purchases arrive by themselves), `watch(id, fn(ok))` (rewarded ad,
  cooldown), `restore(fn)`, `cooldown(id)`.
- `game` — `tr(key, args)`, `hasText(key)`, `language()`, `languages()`, `setLanguage(tag)`, `name()`, `maps()`,
  `start(i, {difficulty, spectate, initialVars, ruleSets, players, deck})` (`players = {[slot] = {deck = {...}, ...}}`: per-seat start
  data merged key by key into the map's `players[slot]` before setup, as a hosted battle does with loadouts; `deck = {...}` is
  `players[<local slot>].deck`, the battle deck of in-match progression), `difficulty(n?)`, `screen()`, `pause()`, `resume()`, `menu()`, `online()`,
  `connect(address, queue?)` (join the game server the game's own matchmaker named; `"ticket:<ticket>"` claims a reserved seat; docs/native-modules.md "Remote backends"), `joinBattle(ticket, {name, compatKey})` (a hosted battle by the sealed ticket of the game's matchmaker: true, or false + reason; docs/battle-net.md "Game client"), `on('plugin', fn{plugin, event, data})` (events of native plugins),
  `howto(open?)`, `engineMenu(on?)`, `notice(text)`, `lastResult()`, `safeArea()`, `touch()`, `platform()`, `openUrl(url)` (http(s) / mailto in the system browser; false if refused),
  `preview()`, `time()`, `sendPercent(p?)` (share of a garrison a send takes, 1..100; pads and the HUD use it), `useAbility(i)` (player ability by rules index, as its HUD card: instant cast or targeting), `json('ui/x.json')`, `decode(text)`, `encode(v)`, `log(...)` (= `print`),
  `on(event, fn)`, `off(event, fn)`.
- Events: `screen` (menu | lobby | playing | paused | over), `open` / `close` `{screen}`,
  `matchEnd {won, result, seconds, map, mapTitle, difficulty, spectator, online, vars}` (`vars`: the simulation's variables at the end, `game.set_var` names -> numbers: how a game's scripts tell its screens how the match ended, e.g. a retry chosen on an in-match result panel), `language`, `purchase`, `profile`,
  `shop {id, ok, reason}`, `update (dt)`, `back`, `resize`, `battleFailed {reason, text}` (`game.joinBattle`: connect |
  disconnected | compat | error, plus the reasons joinBattle returns).
- `plugins` — `available(name)`, `call(name, method, args, fn(ok, data))`, `on(name, fn(event, data, name))` (the events
  that plugin sends with `plugins::emit`, in registration order), `off(name[, fn])`.
- `storage` — `load(name)`, `save(name, table)`, `erase(name)`: JSON files per game in the user folder.
- `online` — the online backend of game.json `online.url` (docs/online-backend.md): `available()`, `account()`,
  `signIn(fn)`, `register(name, password, fn)`, `login`, `logout`, `saves(fn)`, `save(slot, data, {label}, fn)`, `load(slot, fn)`,
  `uploadMatch(slot, fn)` / `downloadMatch(slot, fn)` (match_files saves), `leaderboard(board, limit, fn)`, `submitScore`,
  `queue(queue, {map, autoJoin}, fn)`, `match()`, `cancel(fn)`, `rating(queue, fn)`, `compatKey(map)`; parties:
  `party()`, `createParty({map}, fn)`, `joinParty(code, {map}, fn)`, `leaveParty(fn)`, `kick(account, fn)`,
  `promote(account, fn)`, `newPartyCode(fn)`, `partyVoice(fn)`; events
  `online {event = session | queue | matched | joinFailed | party}`.
- `sound` — voice handles and music, the same table as in view scripts: `play(name, {gain, pan, pitch, variant, at, loop})`,
  `set`, `stop`, `pause`, `seek`, `state`, `variants`, `length`, `music(name, fade)`, `music_gain`, `current_music`, `settings`,
  `available`, `trace` (docs/scripting.md § Sound).
- `store` — `available()`, `provider()`, `products(fn(list, err))`, `buy(id, fn(p))`, `finish(token)`, `restore(fn)`;
  `ads` — `available()`, `ready(fmt)`, `preload(fmt)`, `show('rewarded' | 'interstitial', fn({shown, rewarded, error}), placement)`,
  `banner(show, top)`, `enabled(on?)` (engine/services, docs/plugins.md).
- `rmlui` — RmlUi's own Lua API (`document:GetElementById(id).inner_rml = ...`, `element:SetClass(...)`, ...).

## Sandbox

Game content is untrusted code (games are downloaded data): base (without `dofile` / `loadfile`), `string`
(without `dump`), `table`, `math`, `utf8`, `coroutine`, `os.time / clock / date / difftime`. No `io`, `package`,
`debug`, `os.execute` and friends. Every chunk is loaded as text: precompiled bytecode is refused.
`game.json` reads only `ui/*.json`; `storage` names are `[A-Za-z0-9_-]`. Tests: `ui_lua_sandbox`, `ui_lua_meta_and_templates`.

## Generated UI sprites

Open **Branding → UI sprites** in Studio. **Generate a style** starts with a
fresh seed. Click **New style** to change the palette, silhouettes, edges,
relief, surface treatment and ornaments across the whole pack.
Set an accent to keep it through subsequent variations. **Reset** lets the
generator choose it again. Choose 1× or 2× and inspect the actual atlas.
To recreate a pack, restore its **Style seed**, scale and any accent override.
Fixed styles include Modern, Flat, Candy, Pixel, Relic and Neon.

For painted art choose **Illustrated · 100 designs**. **New design** changes
the end ornaments, button, bars and palette. Each group of five uses one of
20 matching frames for panels and slots. **New palette** keeps the design.
An explicit accent stays locked until Reset. The numbered designs use four
sheets of original painted buttons, one frame sheet and one shared set of 50
resource illustrations. Building a pack recolors artwork and generates the
control states locally. See [artwork sources](../tools/art2d/artwork.md).
The offline example shows all 100 buttons. Select a thumbnail to use its
design number as both the variant and initial palette seed.

**Resources** defaults to **All 50 icons** in Studio and the offline example.
**Basic 10 icons** keeps the original 640 × 224 layout. Expanded packs append
four 64 px rows, bringing the 1× atlas to 640 × 480. The 9 initial controls
and 10 original icons keep their coordinates. At 2×, all measurements double.
Native, CLI and MCP recipes default to basic for compatibility.

For an atlas, **Create sprite pack** adds three files under `ui/sprites/<name>/`. Existing directories
are refused. This is a file export outside map Undo. Link one kit per document.
Change the stylesheet link to restyle a screen without renaming its elements.

A screen in `ui/screens/` using a pack named `inventory` can include

```html
<rml>
<head>
  <link type="text/rcss" href="../sprites/inventory/sprites.rcss"/>
  <style>
    .currency { display: block; width: 40dp; height: 40dp; }
    .play { display: block; width: 180dp; height: 64dp; background-color: transparent; }
  </style>
</head>
<body>
  <div class="kit-coin currency"></div>
  <button class="kit-button play">@meta.play</button>
</body>
</rml>
```

The PNG uses straight alpha. The RCSS supplies nine-patch controls and aspect-preserving
icons. Size each element in the screen. The default `kit-button` selector includes hover,
active and disabled rules. The explicit `kit-hover`, `kit-pressed` and `kit-disabled`
classes also work independently. Other controls are `kit-panel`, `kit-slot`,
`kit-selected`, `kit-track` and `kit-fill`. Resource names use the same `kit-` prefix
with `coin`, `gem`, `energy`, `heart`, `star`, `wood`, `stone`, `potion`, `shield` and `leaf`.
Extra rows use the same prefix. For instance, `kit-iron-ore` selects iron ore.

| Row | Resource names from left to right |
|---|---|
| Raw materials | coal, iron-ore, copper-ore, gold-ore, crystal, salt, clay, sand, oil, water |
| Food | wheat, apple, carrot, berries, mushroom, fish, bread, meat, cheese, honey |
| Crafting | planks, brick, ingot, cloth, leather, rope, gear, battery, chip, fuel |
| Valuables | key, crown, scroll, book, pouch, ticket, pearl, rune, feather, orb |

The version 1 JSON stores the resolved style, accent and scale, the image filename,
and top-left pixel rectangles with uniform border in source pixels (zero for icons).
At 2×, multiply physical image dimensions by two and keep the same layout in dp.

For MCP, call `ui_sprites_preview` with `{"style":"auto","scale":2}`.
Omitting the seed requests a fresh design. Copy the returned `seed` into
`ui_sprites_create` with the original scale, any accent override and a new
`name`. For example, if the seed was 7, send
`{"style":"auto","scale":2,"seed":7,"name":"inventory"}`.
The exported `sprites.json` includes the resolved accent, seed and design
parameters for auto. Both auto and illustrated accept seeds (integers from
0 to 4294967295). A painted preview can use
`{"style":"illustrated","variant":26,"seed":26,"expanded":true}`.
Use variant 1–100 to keep the drawing while changing the palette seed.
Omitting the variant derives it from the seed. Repeat the resolved variant,
seed, scale, expansion setting and any custom accent for export.
Native callers can set `UiRecipe::style` to `"auto"` and leave `seed` empty.
The default native recipe still produces Candy.

For a host tool link `aiverse_ui_art` and include `tools/art2d/UiSprites.h`.
Call `aiverse::art2d::bakeUiSprites` before `exportUiSprites`. The latter requires an
existing parent and a vacant destination. The CLI target is `aiverse_ui_sprites`.

```sh
cmake --build "$BUILD_ROOT" --target aiverse_ui_sprites
"$BUILD_ROOT/aiverse_ui_sprites" auto "$BUILD_ROOT/fresh"
"$BUILD_ROOT/aiverse_ui_sprites" auto "$BUILD_ROOT/style-7" 2 - 7
"$BUILD_ROOT/aiverse_ui_sprites" illustrated "$BUILD_ROOT/dragons" 1 - 26 26 --expanded
"$BUILD_ROOT/aiverse_ui_sprites" neon "$BUILD_ROOT/hud" 2 '#5feacc'
```

With Emscripten active, run
`bash examples/ui-sprites/build.sh "$BUILD_ROOT/ui-example"`. Open the resulting
`generator.html` locally. Its embedded WebAssembly calls the same baker.
It keeps the last six recipes for this session and downloads PNG, RCSS and
JSON separately. It also exports an individual resource as PNG. Keep the three original filenames together for RmlUi.

The [offline gallery](../examples/ui-sprites/index.html) ships all four 1× packs.
Open it locally to compare styles and download the three matching files.
The host baker uses the theme color validator and existing BrandImage alpha resampling and
PNG encoder. GPU-TWIN: exempt — bounded offline authoring of a fixed sprite set, never a runtime pass.
The largest expanded atlas is 1280 × 960 (4,915,200 bytes), plus authoring assets,
temporary tile, resampling and encoding storage. GPU-TWIN: exempt — embedded
image slicing, tinting and gallery assembly are bounded offline authoring work.
Painted source components are decoded and cached on demand per host process. No simulation or model service is required.

### Resizable frames, buttons and controls

For a style review use the [UI constructor skill](../skills/ui/aiverse-ui-constructor/SKILL.md).
It asks for a style if missing, generates ten numbered previews and waits for a selection.
Modern has soft lighting. Flat uses solid fills. Fixed styles vary the accent across a review.

In Studio select **Output** under **UI sprites**. In the standalone generator use the
constructor tab. The same recipe works with MCP `ui_sprites_preview`, `ui_sprites_create`
(add a new `name`) and native `UiRecipe::component`. The CLI accepts the component as
its last option.

```sh
"$BUILD_ROOT/aiverse_ui_sprites" illustrated "$BUILD_ROOT/royal" 1 - 1 1 --component '{"kind":"frame","width":685,"height":300,"border":"#c48157","horizontal":"round","vertical":"repeat","centerMode":"mirror"}'
"$BUILD_ROOT/aiverse_ui_sprites" modern "$BUILD_ROOT/actions" --component '{"kind":"buttons"}'
```

| Component | Available settings |
|---|---|
| `frame` | 17 parts including fixed corners, four ornaments, eight rails and a center. Set `transparent:true` to skip the center. |
| `button` | Nine parts with independent edge and face treatment. |
| `checkbox`, `radio`, `switch` | Set `checked` to a boolean. Default on. |
| `slider`, `progress` | Set integer `value` from 0 to 100. Default 65. Tall controls fill from the bottom. |
| `buttons` | 16 roles with normal, hover, pressed and disabled artwork for each. Includes primary, secondary, confirm, cancel, danger, buy, tab, compact, back, next, play, pause, plus, minus, menu and close. |

Single components accept integer `width` and `height` in logical pixels and optional
`state` (`normal`, `hover`, `pressed`, `disabled`). The output limit per side is 4096
physical pixels, or 2048 logical at 2×. The button set uses its own sizes and states.
Use hex colors like `#36dace` for `border`, `ornament`, `surface` or `mark` where present.
The check, value and state options describe the visual asset. Bind actual interactions
through the existing UI widgets. Keep labels separate for localization.

The standalone ZIP includes `sprites.rcss`, `sprites.json`, the preview `sprites.png`
and a PNG per part. The manifest gives each part's index, file, source size, destination
rectangle, scale and mapping mode. A frame or single button also includes `patch.png`.
Keep it beside the stylesheet. The generated `.kit-frame` and `.kit-button` classes
use this source at runtime. For a fixed size preview use `.kit-frame-baked` or
`.kit-button-baked`. A button set uses `.kit-primary` etc. with hover, active and
disabled selectors. Use distinct sprite and class names if combining overlapping packs.

### Runtime patch decorator

The UI layer registers `patch` alongside RmlUi's original `ninepatch`. Set the
element size as usual. For example, with the royal pack linked above, override
its selector to change modes without rebaking.

To reproduce [the comparison screen](../examples/ui-sprites/patches.rml), export two illustrated packs with seed 1 and variant 1, using component kinds `frame` and `button` and output folders `ui/frame` and `ui/button`. Copy the example to `ui/screens/patches.rml` and preview the `patches` screen. The example uses separate stylesheets and keeps the text outside the images.

```css
.kit-frame {
  width: 70%;
  height: 240dp;
  decorator: patch(kit-frame-outer, kit-frame-inner, round, mirror, hidden, kit-frame-crest, kit-frame-fill);
}
```

The first two arguments are the full sprite and its inner rectangle on one
spritesheet. `patch(outer, inner)` defaults to stretch. Subsequent arguments
control the top and bottom (`horizontal`), left and right (`vertical`) and the
interior (`centerMode`, both axes). Frame recipes default to mirror on all three.
Single button recipes default to stretch. Use `hidden` only for the RCSS center.

| Mode | Result |
|---|---|
| `stretch` | Fit one copy. Useful for smooth gradients. |
| `repeat` | Repeat at natural size and crop the final copy. Use seamless patterns. |
| `round` | Adjust the period to fit a whole number of copies. |
| `mirror` | Alternate direction with an odd number of copies, preserving both endpoints. |

Optionally supply a crest rectangle strictly inside the inner rectangle. Its X
span protects the middle ornament on horizontal edges and its Y span protects
the ornaments on vertical edges. The remaining rails use double the natural
period. An optional seventh sprite supplies a separate center sample, useful
for avoiding shadows near the edges. Use integer pixel rectangles from one
sheet. Corners shrink uniformly on small elements. Both the baker and engine
use `engine/ui/UiPatch.h` for placement and UV mapping. Texture filtering on a
device can differ from offline resampling.

GPU-TWIN: exempt — bounded UI layout runs on decorator creation and resize.
The existing UI renderer draws one cached textured mesh per visible patch.
Each band is limited to 64 copies per axis (63 for mirror). Beyond that,
repeat fits 64 copies to bound geometry. The maximum is 4,616 quads with a
protected crest. GPU-TWIN: exempt — offline component baking and PNG export
are host authoring operations. A 4096² RGBA preview alone occupies 64 MiB
before source, temporary, part and encoding buffers.

## MCP tools

| Tool | What |
|---|---|
| `ui_api` | this reference as JSON (+ `full: true` for this file) |
| `ui_screen_list` | screens, `screens.json`, which data files exist, templates |
| `ui_screen_create` | `{name, template, title?, start?, popup?, overwrite?}` — blank, home, levels, shop, profile, settings, result, dialog; writes `screens.json` / `profile.json` / `shop.json` when missing |
| `ui_screen_delete` | removes a screen and its config entries |
| `ui_screens_config` | `{start, afterMatch, popups}` |
| `ui_validate` | Lua syntax (files, `<script>`, `on*` attributes), screen links, missing texts per language, JSON |
| `ui_preview` | `{screen?, params?, profile?, device?, landscape?, width?, height?, lang?, lua?}` → PNG from the real client (safe area applied, cut-out drawn) + Lua / RmlUi log; the player's save is never touched |

Edit files with `game_file_read` / `game_file_write`, images with `asset_import`. Typical loop:
`ui_api` → `ui_screen_create` → `game_file_write ui/screens/<name>.rml` → `ui_validate` → `ui_preview` → repeat.

Client flags behind `ui_preview`: `AiverseGame --ui-screen <name> [--ui-params json] [--ui-profile json] [--ui-lua code]`
with `AIVERSE_UI_SAVE_DIR` (scratch saves) and `AIVERSE_UI_SAFE_AREA=l,t,r,b`.

## Engine side

- Lua 5.4.7: `third_party/lua` (target `aiverse_lua`, guarded so the engine-wide scripting module can own it).
- RmlUi Lua plugin: `third_party/rmlui/Source/Lua` (`aiverse_rmlui_lua`), text-only chunk loading patched in.
- `engine/ui/UiLua.h`: `luaSandbox`, `luaRunFile`, `luaRunString`, `luaPushJson`, `luaToJson`;
  `UiLayer::attachLua(L)` after `init()`, before loading documents; the caller closes the state after `shutdown()`.
- `apps/client/ClientScript.cpp`: the state (to be replaced by the engine's shared one), `game` / `storage` /
  `store` / `ads`, events, then `meta.lua`, `ui/main.lua`, `ui/screens.json` start.
- `apps/editor/core/UiOps.cpp`: the MCP tools.

## Initial match variables

For local matches, `game.start(1, {initialVars={loadout_support_1=2}})` merges validated integer options into the loaded map before simulation setup. Map authors can also provide `initialVars` directly in map JSON. Values are available through simulation `game.var` before scripts load and enter normal state hashes; the map payload retains them for replay/save setup. Each launch receives its own options; absent options never reuse a previous launch. This does not transmit local UI profiles into online matches.

Allowed: at most 128 entries, names 1–128 ASCII letters/digits/underscore/dot/hyphen, integer values −1000000..1000000. Invalid options fail before starting a match; invalid map values produce readable loading errors. The game must still validate semantic choices (unlocks, card counts, player slots). UI previews validate the arguments without starting a match.

Implementation: `InitialVars.h`, setup in `GameCore`, local launch in `ClientScript.cpp` / `main.cpp`. No game-specific keys or mechanics are hardcoded in the engine.

## Clipping inside transformed elements

`overflow: hidden | auto | scroll` also clips inside elements with a `transform` (for example a whole screen scaled to
fit the window): RmlUi asks for a clip mask there, and the renderer turns each mask into the scissor rectangle of its
screen bounds (exact for rectangles under translate / scale; rotated or rounded masks clip to their bounding box,
inverse masks do not clip). Note that absolutely positioned children do not extend a scroll container's scroll area:
put the scrolled content in flow (`position: relative`). Test: `aiverse_ui_viewport_tests`.

On touch screens such a box scrolls with a finger and keeps gliding after a flick; a swipe over a button does not
click it. Give the list a height (or `max-height`) and `overflow-y: auto`; no script is needed. Details:
`docs/enhanced-input.md` § Touch scrolling in game UI.

## Font effects

The stb TrueType backend honors RmlUi `font-effect`, for example
`font-effect: outline(2dp #132a3a)` or `font-effect: shadow(2dp 3dp #00000080)`.
Effects render in their declared back/front layers, preserve text advances and
inherit element opacity. Outline/effect masks are rasterized lazily into cached
per-face atlases; shadow layers reuse the base texture. Atlas growth invalidates
text geometry, and font resource release destroys effect textures as well.
No-effect text retains one mesh. Each enabled effect adds a mesh; only unique-mask
effects allocate another atlas, bounded by the same 4096-pixel height limit as the
base atlas. Oversized masks that cannot fit omit that effect glyph. This backend
uses grayscale font masks; color-font/custom multicolor effects remain unsupported.

`aiverse_ui_viewport_tests` includes checks for outline bounds, shadow offsets,
back/base/front ordering, premultiplied opacity, handle/texture reuse, new-glyph
invalidation, unchanged text width, and resource cleanup. macOS client screenshots
verify ordinary and narrow-screen counters. Android, Windows and Web builds were
not executed for this change; no shaders were changed.

The game HUD model exposes `selectedUnits[]` with type, name, icon, subgroup, unitClass, hp, maxHp, hpFraction, energy, attackMin, attackMax, damageType, armor, armorType, invulnerable, hasInventory and selectAction. Call `act(row.selectAction)` to narrow the selection. Attack values describe the primary weapon before target mitigation. For a single selection, `selectedStatuses[]` contains active status ids. View scripts can query `view.selection()` for the current local entity handles. Set optional `view.icon`, `view.class` and `view.subgroup` on the type for project presentation.
View scripts can request `view.select({handle1, handle2})` or `view.select_add(handle)` to change the local selection. The client accepts at most 256 alive, visible, selectable entities and ignores invalid or hidden entities; these calls never write simulation state. Use the replacement entity's handle after a scripted upgrade to keep it selected.
Mobile selections receive a Move command-card button with default key `M`; armed structures receive Attack and Stop even when immobile. Passive auras appear as disabled buttons with a tooltip. `commandCard.buttons` can place `card.move`, `card.sell`, `card.deploy`, `card.reinforce` and `card.cancel_build` in explicit cells.
The stock game HUD data model also accepts `quit()` from a menu button. It requests application exit through the platform API; the pause menu includes a localized Quit game button.

### Fixed command cells and pages

Add `"cardSlot":{"column":1,"row":0,"page":"Build/Defenses"}` to a structure or unit type, research item, unit ability or script command. Coordinates start at zero. The root page is the empty string. Assigning a page without a cell uses the next free cell. The client reserves explicit cells before placing automatic buttons. When two available actions request the same cell, the later one gets a free cell.

In `game.json`, configure the number of columns and the cells for page navigation. A page button appears when the current selection has an action in that page or a descendant. Back or Escape returns to the parent. Changing selection returns to the root.

```json
{
  "commandCard": {
    "columns": 4,
    "buttons": {"card.attack":{"column":0,"row":0}},
    "pages": {
      "Build":{"label":"Build","column":2,"row":0},
      "Build/Defenses":{"label":"Defenses","column":0,"row":1}
    },
    "back":{"column":3,"row":2}
  }
}
```

Custom HUDs can read `cardPage` and each visible action's `positioned`, `page`, `column` and `row`. The stock HUD consumes the calculated `cellStyle` and `cardGridStyle`. Actions with no assigned slot keep their section on the root page.

### Local match files

The stock pause menu saves the current local match or its command recording in a new slot. Open a saved match or recording from the main menu. Playback controls pause the timeline and change its speed. The viewer checks the final simulation checksum when it reaches the recorded end tick.

Custom UI Lua can enumerate sorted names with `match_files.saves()` and `match_files.replays()`. Use `match_files.save("campaign1")` or `match_files.record("battle1")` to write or replace a named slot. Use `match_files.load("campaign1")` and `match_files.watch("battle1")` to open it. These operations return true on success or false and an error. During playback `match_files.control(paused, speed)` accepts speeds from 0.25 to 8, and `match_files.seek(tick)` jumps to a tick: back from the nearest keyframe (`engine/sim/ReplayKeyframes.h`), forward by simulating.

The per-project user data directory contains a `matches/` folder. Native server or headless `.rpl` files placed there appear in the replay list when named with letters, digits, hyphens or underscores. Opening a recording requires the matching installed map and rules. Custom client recordings retain the original seat, loadout, initial variables and rule sets.
