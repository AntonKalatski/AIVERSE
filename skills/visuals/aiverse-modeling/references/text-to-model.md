# Model from a description (stage M7)

Turn a request such as "a wooden chair with a tall back" into an editable model document. Work in this order and
do not skip the checks: a model that looks right in one preview can still float, sink or have wrong proportions.

## 1. Plan in numbers

Write down the object's real size in metres before any geometry, then the parts with their sizes and positions.
Typical sizes (adjust to the request):

| Object | Size (W × H × D, m) | Notes |
|---|---|---|
| Dining chair | 0.45 × 0.9 × 0.45 | seat at 0.45, back 0.4–0.5 above seat |
| Table | 1.2–1.6 × 0.75 × 0.8 | top 0.03–0.04 thick |
| Desk lamp | 0.25 × 0.45 × 0.25 | |
| Door | 0.9 × 2.1 × 0.04 | handle at 1.0 |
| Crate | 0.5–0.8 cube | |
| Barrel | ⌀0.6 × 0.9 | |
| Mug | ⌀0.085 × 0.1 | |
| Bookshelf | 0.9 × 1.8 × 0.3 | shelves every 0.3–0.35 |
| Car wheel | ⌀0.65 × 0.2 | |
| Adult human (for scale) | 0.5 × 1.75 × 0.3 | |

Decompose into parts (seat, legs, back…). Repeated parts become loops; reusable assemblies become `part{}` or a
built-in part (`modeling_catalog` lists them); curved bodies are `lathe` (turned), `sweep` (a profile along a path)
or `volumeCsg` with smooth booleans (organic).

Before writing geometry, check whether a generator covers the request (houses, rooms, stairs, fences, trees, bushes,
rocks): `modeling_generators` lists them with their parameter ranges. Map the description to the parameters it fixes
("a three-storey house with a hip roof" -> `building {floors:3, style:2}`), leave the rest to the seed, compare a few
seeds with `modeling_variants`, then save one with `modeling_generate`. Combine generators with hand-made nodes in a
script with `generator{}`.

## 2. Write a Lua script

Use `modeling_script` (see `docs/modeling.md`). Conventions that avoid most mistakes:

- Y is up, metres, objects rest on y = 0. Primitives are centred on their node: a box of height h stands on the ground
  at `translation = {0, h/2, 0}`; a cylinder's axis is Y.
- `lathe` profile points are `{radius, height}` from the node origin (start and end at radius 0 to close it);
  `extrude` extrudes an XY profile along Z by `height`; `sweep` moves an XY profile along `path`.
- Rotations are quaternions `{x, y, z, w}`: 90° about X is `{0.7071068, 0, 0, 0.7071068}`. For combined turns write a
  small `qmul` (see `examples/modeling/scripts/crate.lua`).
- Make every size a `parameter("name", default)` that a user would want to change; derive the rest from them.
- Give parts that touch a little overlap (1–2 mm) rather than an exact gap.
- Materials: `material{id = "wood", preset = "wood"}` (presets in `modeling_catalog`), override `color`.
- Keep it deterministic: no `os`, no time; for variety use a seeded generator (`examples/modeling/scripts/bookshelf.lua`).

## 3. Check numbers, then pictures

1. `modeling_describe {name}`: compare `size` and each part's `center`/`size` with the plan. Fix every warning:
   floating parts (not connected to the ground through touching parts), tiny parts, a bottom off y = 0.
2. `modeling_preview` from at least two sides (`yaw` 0.65 and 2.4, `pitch` 0.4) and from the top for layouts.
3. Change the script and run it again with `expectedRevision` until both are right. For a single tweak use
   `modeling_edit`, `modeling_gizmo` or parameters instead of rewriting.

## 4. Finish

Add `unwrap` before texturing, a `lod` chain for many copies, then `modeling_export` / `modeling_apply`. To show it on
a paused game use `modeling_live_packet` → `livepatch_propose`.

## Examples

`examples/modeling/scripts/`: chair, table, lamp, crate, barrel, bookshelf, rocket, mug, cart (built-in parts). Each
one is run, built and checked by `modeling_describe` in the test `modeling_examples`; start from the closest one.
