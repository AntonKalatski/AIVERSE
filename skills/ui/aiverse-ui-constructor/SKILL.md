---
name: aiverse-ui-constructor
description: Guide an AIVERSE UI constructor session. Ask for the visual style when missing, generate ten numbered sprite kits for comparison, then save the user's preferred design. Use for exploring game UI styles, frames, button sets, controls and resource icon palettes.
---

# Choose a game UI style

Use this workflow for visual exploration before assembling a screen. Reuse an existing review when the user replies with a number. Keep the conversation in the user's language.

## 1. Establish the style

Use a style already supplied for this request. Otherwise ask one question and wait for an answer before generating anything. For example, “Какой стиль нужен для интерфейса — Modern, Flat, рисованное фэнтези, научная фантастика, пиксельный, неон или свой вариант?”

Map the answer to one of these generator modes.

- `illustrated` samples artwork from all 100 designs. `fantasy` uses designs 1–50 and `sci-fi` uses 51–100. Each review samples ten different frame groups.
- `auto` varies geometry, materials and ornament by seed.
- `modern`, `flat`, `pixel`, `candy`, `relic` and `neon` keep the selected shape language and explore ten accent palettes. Explain that these are color alternatives.

For a custom brief, match it to the closest mode and explain the interpretation briefly. Preserve an optional color with `--accent '#36dace'`. It stays fixed in auto and painted modes. In fixed styles it anchors the first swatch. If the user requires both fixed geometry and a locked accent, clarify which parameter may vary.

## 2. Generate ten previews

Use Python 3 and the native host CLI. Resolve `$SKILL_DIR` to the folder containing this file, wherever the skill is installed. Locate the built CLI on PATH or in the configured AIVERSE build tree. With a configured tools checkout, build it if missing using `cmake --build "$BUILD_ROOT" --target aiverse_ui_sprites`. Never substitute fabricated previews for an unavailable baker.

Set `$REVIEW` to a new review folder on the designated build volume, outside the game and source checkout. Keep its location private. Run the helper with the chosen style, as shown below.

```sh
python3 "$SKILL_DIR/scripts/compare.py" generate --cli "$BUILD_ROOT/aiverse_ui_sprites" --style modern --out "$REVIEW"
```

A fresh review gets a random batch seed. To reproduce it, pass `--seed` with the batch seed from `choices.json` and repeat the original style and accent options in a new folder. Each candidate gets a separate folder numbered 01 through 10, an expanded 1× PNG atlas, RCSS, metadata and `recipe.json`.

Check that generation completed with ten unique previews. Inspect the offline `index.html` and share the self-contained page or a capture using a safe project-relative deliverable link. Do not expose local machine paths. Ask which number from 1 to 10 the user prefers and wait. Do not modify the game or choose a favorite on the user's behalf.

## 3. Record the choice

Use the numbered position in this review, independent of the illustrated design ID or seed. For example, for choice 3 use the following command.

```sh
python3 "$SKILL_DIR/scripts/compare.py" choose --out "$REVIEW" --number 3
```

Verify the number, recipe and PNG digest in `selection.json`. Preserve the review and return the selected kit.

## 4. Apply the selection with MCP

Start from the `recipe` object inside `selection.json`. Keep `number` and `sha256` local. Copy the selected `style`, `scale` and `accent`. Preserve `seed` for `auto` and `illustrated`, including zero, and `variant` for `illustrated`. Both fantasy and sci-fi reviews save `style` as `illustrated`. Use the candidate's seed, independent of the batch seed.

- **Exact atlas** — pass the recipe unchanged to `ui_sprites_preview`, including `expanded: true` for the 50 resources. Compare the decoded PNG's SHA-256 with the saved digest when using the same build. Across architectures, floating-point tinting can differ slightly. If the digest differs, inspect the recipe and compare decoded pixels before claiming an exact match. Preserve the selected original for byte-identical delivery.
- **Control** — remove `expanded` from a copy of the recipe and add one `component` object. Preview each requested control separately. Check its image, dimensions and `parts` metadata. The digest of the original atlas applies only to the atlas.

For example, a frame preview for an illustrated selection could use this request. Substitute the actual selection and requested overrides.

```json
{
  "style": "illustrated", "scale": 1, "accent": "#36dace", "seed": 42, "variant": 17,
  "component": {
    "kind": "frame", "width": 685, "height": 300, "border": "#c48157",
    "horizontal": "round", "vertical": "repeat", "centerMode": "mirror"
  }
}
```

Only when project export was requested, call `ui_sprites_create` with the verified preview arguments plus a fresh top-level `name` matching `^[a-zA-Z0-9_-]{1,48}$`. Use a separate name per output. Return the resulting `stylesheet` reference. This operation creates a pack under `ui/sprites/` and leaves screen files unchanged.

### Choose component settings

For single controls, use integer `width` and `height` in logical pixels from 1 to 4096 at 1× or 2048 at 2×. Optional `state` is `normal`, `hover`, `pressed` or `disabled`. Recolor available materials with `#RRGGBB` values for `border`, `ornament`, `surface` or `mark`.

| `component.kind` | Settings and output |
|---|---|
| `frame` | 17 parts covering four corners, four ornaments, eight edge strips and the center. Set `transparent: true` to omit the center fill. |
| `button` | Nine parts covering four corners, four edges and the face. |
| `checkbox`, `radio`, `switch` | Boolean `checked`, default true. |
| `slider`, `progress` | Integer `value` from 0 to 100, default 65. Tall controls fill from below. |
| `buttons` | Send `{"kind":"buttons"}` with optional colors only. The set supplies its own sizes and all four states for each of 16 roles. |

The 64 button sprites cover primary, secondary, confirm, cancel, danger, buy, tab, compact, back, next, play, pause, plus, minus, menu and close. Use classes such as `.kit-primary` for automatic state styling. Keep labels separate for localization.

### Resize frames and single buttons

Set `horizontal` for top and bottom, `vertical` for left and right, and `centerMode` for both axes of the center. Choose each independently. Defaults are `mirror` for frames and `stretch` for single buttons.

- `stretch` fits one copy to the available space.
- `repeat` tiles at natural size and clips the last copy.
- `round` adjusts the tile size to fit a whole number of copies.
- `mirror` alternates direction across an odd number of copies to preserve both endpoints.

Keep `patch.png` next to `sprites.rcss` and `sprites.png`. The generated `.kit-frame` and `.kit-button` classes use the patch source to resize at runtime. Use `.kit-frame-baked` or `.kit-button-baked` for the fixed preview. Inspect `sprites.json` for individual part filenames, source sizes and placements.

The native API is in `tools/art2d/UiSprites.h`. See `docs/ui-scripting.md` for component recipes. No runtime library. This is a workflow over the existing host CLI and MCP tools.
