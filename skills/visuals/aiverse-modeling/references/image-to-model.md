# Model from a picture or sketch (4.1.0)

Turn a photo, drawing or sketch of one object into an editable model document. The picture gives proportions and
silhouettes; the parts, sizes in metres and materials are still yours to decide. Work in this order.

## 1. Read the picture

1. Decide which view the picture shows (front, side, top) and the real size of one dimension (usually the height;
   ask the user or use the size table in `text-to-model.md`).
2. `modeling_reference {picturePath | picture, height}` (`picture` is base64 or a data URL; `picturePath` is
   project-relative). Look at `mask_png_base64` first: the silhouette must be the object only. If not, retry with
   `mode:"color"` and `background:[r,g,b]`, a higher `threshold`, `keepLargest:true` (drop specks) or
   `fillHoles:true`; for photos with a busy background ask for a cut-out (transparent PNG).
3. Read `aspect` (width / height) and `widthProfile` (width per 10 % of the height from the bottom, as a fraction of
   the height): these are the proportions to keep.

## 2. Build with the usual tools

Pick the cheapest form that fits, then add parts as in `text-to-model.md`:

| Picture shows | Start from |
|---|---|
| Turned object (vase, bottle, column, lamp foot) | the returned `lathe` geometry as is |
| Flat object or a plate (sign, cookie cutter, cut-out, emblem) | the returned `outline` geometry, set `depth`, add `bevel` |
| Box-like object (furniture, machine, building) | boxes / parts sized from `widthProfile` and `aspect` |
| Organic shape | `volumeCsg` with smooth booleans, sized from the bands |

Write the model as a Lua script (`modeling_script`) with parameters, so later fixes are one number each. Paste
measured lists into the script rounded to millimetres (see `examples/modeling/scripts/vase_from_picture.lua`). For a
smooth turned body wrap the measured points in a curve: `profile = {type = "catmullRom", samples = 4, points = ...}`
(see "Curves" in `docs/modeling.md`); keep a plain point list where the picture has sharp steps (lips, rims).

## 3. Compare from the same view and fix

1. `modeling_view {name, view, picturePath}` with the view the picture shows. `camera.screenRight` /
   `camera.screenUp` say which world axes the picture's right and up are; `match.iou` is the overlap (1 = same).
2. Read `match.hints` top first; each names a height band or column in metres and says wider / narrower / missing.
   `match.scale.right` and `scale.up` are the overall factors. Look at `overlay_png_base64`: red is only in the
   picture, blue only in the model.
3. Change the parameter or the part the hint points at, run the script again (`expectedRevision`), compare again.
   Stop at IoU ≥ 0.92 for a sketch or ≥ 0.95 for a clean silhouette, or when the remaining hints are details the
   picture cannot settle.
4. Several pictures (front and side): compare each with its own view; fix depth from the side picture.
5. Render the other views (`modeling_view {view:"iso"}`, `left`, `top`) to check what the picture did not show,
   then run `modeling_describe` and fix its warnings (floating parts, bottom off y = 0).

## 4. Finish

Materials from the picture's colours (`material{color}` / presets), `unwrap`, then export as usual. Tell the user the
final IoU per view and what you guessed (depth, hidden sides).

Limits: outlines only (no colour or inner-detail match), one object per picture, straight views; a perspective
photo is compared as if it were orthographic, so use `fit:"stretch"` or a lower IoU target for it.
