# 3D text and logos (4.1.0)

Geometry kinds `text`, `svg` and `outline` extrude closed 2D outlines along Z (front towards +Z, centred on z = 0).
Reference: `docs/modeling.md` → "3D text and logos".

1. Check the spec first: `modeling_outline {geometry:{kind:"text", text:"BAKERY", size:0.18, depth:0.02,
   bevel:0.003, bevelProfile:"round"}}`. Read `size` (metres), `regions`, `holes`, the applied `bevel` and
   `warnings` (missing glyphs, skipped SVG elements, reduced bevel). The answer also lists the built-in fonts.
2. Text: `size` is the cap height; `\n` starts a new line, `align` left/center/right, `letterSpacing` and
   `lineSpacing` in em. Fonts: `inter-semibold` (default), `inter`, or a project font path such as
   `fonts/Brand.ttf` (TTF/OTF/TTC; the user's font must be in the project).
3. Logos: inline `svg` text or project `file`; set `width` or `height` in metres. Only filled shapes become geometry;
   convert strokes and text in the SVG to paths first (the warnings say what was skipped).
4. Bevel: `chamfer` for signs and plates, `round` with 3–4 `bevelSegments` for soft lettering. Keep the bevel under
   about a third of the thinnest stroke; if the answer says "bevel reduced", lower it or make the text larger.
5. Place it: `anchor:"center"` and a translation on the surface, overlapping it by about 1 mm (see
   `examples/modeling/scripts/shop_sign.lua`, `logo_badge.lua`). Rotate the node for text on the floor or a side.
6. Check with `modeling_view {name, view:"front"}` (readable, no missing letters) and `modeling_describe`.

Outline from a picture: `modeling_reference` returns an `outline` geometry of the picture's silhouette (see
`image-to-model.md`).
