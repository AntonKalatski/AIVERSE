# Model and animation authoring

AIVERSE has a modeling library (`AIVERSE::lib_modeling`: sources in `libraries/modeling`, header
`<aiverselib/modeling/Modeling.h>`, in the libraries layer above the engine), shared Workspace/MCP
operations, and **Графика → Моделирование / Создание анимации** windows. Game builds
consume ordinary GLB models and the existing `view.animationGraph`. Authoring meshes,
history, caches and background jobs never become simulation state.

## FUR on a rigid model

The two brown bear documents are static walking poses. Use `examples/modeling/fur-bear-pc.json`
for PC LOD0 and `examples/modeling/fur-bear.json` for lighter exports. Both use a pair of 512²
maps shared by all coat regions in each asset. The PC version bakes visibility between
locks into colour and bends the normal toward open directions. The desktop mesh includes tapered eyelid rims, fine relief on the nose and individually shaped toes.
The ears have separate closed shells with rolled rims and shorter hair.
Each adds 2,976 surface triangles and 660 tufts. The 28 patches share the same two maps. In LOD0 the
coat includes 16,727 split locks. Counting each separated end and each
independent blade gives 144,660 tips. The straight control uses the same
vertices, materials and maps with 144,660 coat triangles. The lighter document uses nine
patches. Each coat has two native fallback levels per patch. They reduce the tips and retain the
underlying mesh. The PC file does not switch to the mobile mesh at runtime.

| Export | Surface triangles | Additional fur triangles from near to far |
| --- | ---: | ---: |
| BrownBearPC.glb | 118,592 | 211,568 / 36,144 / 0 |
| BrownBear.glb | 36,030 | 24,213 / 6,048 / 0 |
| BrownBearMobile.glb | 36,030 | 6,048 only |
| BrownBearBase.glb | 36,030 | 0 |

For a standalone mobile model use the smaller document, set each tuft count to floor(count/4)
and node `lod` to false. The fixture writes all four GLBs when `AIVERSE_MODELING_DUMP_DIR`
points to an existing output directory. Run `aiverse_modeling_texture_bake_tests --fur` and
then use the following commands in that directory. The CPU bear fixture casts five rays from each
lit vertex toward a broad key through the shared SPATIUM triangle BVH. Ambient and fill
stay visible. The studio floor uses the full triangle set in both comparisons. The
offline harness supplies bind-pose multipliers and an optional field of view through
`HeadlessModelLook`. Default thumbnail lighting and camera settings are unchanged.
The 3×3 CPU resolve and the runtime sun shadow filter are independent.

```sh
aiverse_modeling_fur_frame --check-shadow
aiverse_modeling_fur_frame BrownBearPC.glb pc.png bear left full
aiverse_modeling_fur_frame BrownBearPC.glb control.png bear left surface
aiverse_modeling_fur_frame BrownBearPC.glb reverse.png bear right full
aiverse_modeling_fur_frame BrownBearPC.glb portrait.png muzzle
aiverse_modeling_fur_frame BrownBearMobile.glb mobile.png bear
aiverse_modeling_fur_frame BrownBearBase.glb base.png bear
```

Use `surface` only with the bear exports that have a bare last LOD. It removes the
blades only from the self-shadow query. `off` skips those queries. All three modes
draw the same visible geometry. The test assumes a rigid asset with unique vertex
ranges. It does not measure runtime performance.

For a Metal comparison at 1280×720 run the following command and repeat with
`AIVERSE_MACRO_SSAA` unset for the native baseline.

```sh
AIVERSE_MACRO_SSAA=4 aiverse_modelview BrownBearPC.glb --native --keep-ground --pitch 6 --yaw 0 --distance 3.98 --quality high --shadows high --detail-shadows --lod-report --lod-fade 0
```

For the other side add `--sun-dir -0.75,0.82,0.56`. The direction points toward
the source. `--detail-shadows` fits the existing High 4096² sun map to one
unanimated rigid model in ModelView, including receiver depth to the floor.
Use positive sun elevation and a model-scale scene. The required depth padding
must fit the 100 m renderer limit. The LOD report includes world texel size.
This inspection setting does not change the default game or phone shadow budget.

For the PC bear, repeat with `--yaw -34` to check the neck silhouette and
`--yaw 25` for the muzzle from the front. Check both the shoulder hair direction
and the shorter growth on the bridge. The shape of the raised shoulders stays
in the underlying surface when the longer hairs drop out.

The optional viewer preview requests PRISMA High HDR and 2×2 or 4×4 samples per
pixel for the whole 3D scene. The HUD stays at output resolution. Check `RASTER_REPORT`
for the actual rate and resolve. The raster budget (8192 per axis, 16777216 sites) can
reduce the request to 2×2 or native. HDR can change the lighting compared with the
default path. Use this mode for PC inspection and check frame time separately.

Mesh geometry accepts optional `normals` (nonzero XYZ), `uvs` (UV) and `colors` (linear RGB
in [0,1]). Supply one tuple per vertex. Duplicate vertices at UV cuts and retain matching
normals. The muzzle and ears use painted color. The eyes, claws and nose use separate materials.

Open `examples/modeling/fur.json` for a short coat or `examples/modeling/fur-ball.json` for long hair.
In Studio Web choose Modeling → FUR, select a node and apply the coat. From MCP read `modeling_catalog.fur`
and `modeling_get`, then use `modeling_edit` with the current `expectedRevision` and a `put` of the full
node including `fur`. Undo and redo use the same document revisions. Remove the key to restore the
original material. The native entry points are `modeling::build`, `furTexel` and `GpuFur::bake`.

A small mobile starting point for the node field is

```json
{"fur":{"style":"natural","size":256,"columns":80,"rows":14,"seed":7,"flow":"-u",
        "repeat":2,"along":3,"density":0.9,"variation":0.72,"comb":0.2,"relief":0,
        "tufts":384,"length":0.03,"radius":0.0015,"lay":1.1,"taper":0.5}}
```

- Give the surface continuous UVs. Growth follows `u`, `-u`, `v` or `-v`. `repeat` scales across
  growth and `along` scales along it (defaults to repeat, both 0.125–32). Match whole repeats across
  seams. A lathe uses normalized profile length and distance around the axis in metres. Place UV
  poles away from close views. Per-face box UVs restart the pattern on each face.
- Choose `short`, `natural`, `spotted` or `wavy`. Larger `columns` gives finer fibers (8 to size/2).
  More `rows` shortens them (2 to size/4). Density, tone variation and normal relief range from 0 to 1.
  The seed is an integer from 0 to 1000000. Comb bends across growth from -1 to 1.
- `length` is nominal length in local metres (0.0001–1, randomized per root). Radius is 0.00001 to
  half the length. Lay controls the tangential component (0–3). A positive taper shortens and
  straightens the start of the UV span, a negative taper the end (up to 95%). To grade a muzzle
  into a mane, unwrap in that direction and use positive taper. Repeat changes preserve this gradient.
- `fade` darkens the vertex pigment toward the end of growth for positive values and the start
  for negative values (−1 to 1, default 0). Root pigment carries through to each tuft.
- `softness` (0–1, default 0) broadens the blade UV footprint for mip filtering and
  brings root normals and pigment closer to the tip. It applies to natural, wavy and
  spotted tufts. The short style and undercoat are unchanged. Compare 0 and 0.9 in the
  same light. Positions, triangle counts and the baked maps stay the same.
- `clump` (0–1, default 0) pulls the tips of neighbouring long blades toward a
  common centre. It also varies length and root-to-tip colour along each lock.
  Try 0.8 on shoulders and 0.2 on legs. `short` ignores this setting. Growth uses
  the repeated UVs, so fewer repeats across the surface produce wider groups.
  The setting costs no extra triangles or texture tiles. It imitates dark roots
  with vertex colour and does not compute dynamic hair shadows.
- `guard` (0–1, default 0) raises longer blades above the undercoat and lifts
  tip colour while darkening the bases. The same seeded length rank drives both
  effects. Try 0.3 on the shoulder and a lower value near the eyes. Compare the
  silhouette at native resolution to check for isolated bright hairs. This
  control keeps the blade budget and shared maps. It has no effect on `short`
  or a surface without tufts.
- `lockWidth` (metres, 0 to `length`, default 0) adds bent locks to the full
  long coat. Start near 0.004 for a coat 0.08 m long. It sets the nominal width
  at the root before taper and seeded variation. The first quarter of tufts
  stays unchanged. After that, by default every other tuft uses its three triangles
  for a tapered strip with an arched middle, dark root and brighter tip.
  The others keep their independent hairs. These locks follow increasing V
  after the flow transform and use the surface frame when UVs collapse.
  Check the silhouette under side light. Reduce width on ears and fine fur.
  Zero and `short` preserve the original geometry. Changing only lock width
  preserves baked maps, the middle LOD prefix and the final bare surface.
  Wider strips may still increase pixel work. `GPU-TWIN: exempt` applies
  to this bounded, one-time tuft connectivity and vertex setup in MeshOps.cpp.
  The undercoat bake keeps its CPU and GPU paths.
- `splitTips` (boolean, default false) changes each curved lock into an
  arched base with three pointed ends of different lengths. In Studio Web
  set a positive **LOD0 lock width** on a long coat, then enable **Three
  tips per LOD0 lock**. Try `"length":0.12,"lockWidth":0.012,"splitTips":true`
  for a shoulder and narrow the locks near the ears. A split lock shares
  nine vertices across seven triangles. With N tufts, K = ceil((N − floor(N/4))/2)
  locks add 4K triangles to the usual 3N at full detail. Mid and bare levels
  retain the same indices and vertices when toggling this flag. The flag has
  no effect on short fur or zero width. The GLB contains the generated mesh.
  `GPU-TWIN: exempt` applies to this bounded one-time connectivity setup in
  MeshOps.cpp. The bake and its GPU twin use the same maps as single ends.
- `shadowDiffusion` (metres, 0–1, default 0) softens the received sun shadow
  on medium and high shadow tiers. Start at 0.003 for a full-size coat. GLB
  stores the radius in `extras.aiverseShadowDiffusion` on each affected material.
  Patches with different radii retain shared maps and separate material factors.
  Raised triangles cast shadows even at radius zero when shadow rendering is on.
- `occlusion` (0–1, default 0) estimates light blocked by neighbouring locks in the
  natural, wavy and spotted undercoat. Try 0.7 with `relief` near 0.2. Keep the
  same value across patches to share tiles. Inspect a lit shoulder from two angles
  and check the distant level without tufts. The darkening is baked into the colour.
  The normal map responds to changing light when the renderer supports normal maps.
  The approximation ignores individual blade intersections and other body parts.
  The short style ignores this control.
- `exposure` (−2 to 2 EV, default 0) adjusts the undercoat before sRGB encoding.
  For linear tone t and gain g = 2^exposure the output is t g / (1 + (g − 1) t).
  Black and white stay fixed. Keep this value consistent across patches to share
  maps. Use vertex colours to localize light areas on a single tile.
- `select` uses the face selection from mesh operations and limits only the 0–2048 protruding tufts.
  The opaque coat covers the whole node. Use separate nodes to leave eyes and noses bare.
  Skins, construction nodes, transmission, alpha and a simultaneous texture bake are unsupported.
  Geometry references copy the surface before fur. A derived material keeps the tint and replaces
  base and normal textures. No fur simulation, per-frame baking, shell passes or alpha blending.
- The CPU authoring path filters subpixel coverage and color before sRGB encoding. Repeated settings
  share a tile per document build. Sizes 64/128/256/512 have a combined limit of 1048576 texels.
  A 256² RGBA8 tile occupies 256 KiB before mipmaps. Relief adds a second tile.
- `modeling_build.fur` reports the extra triangles and texture index. Each tuft adds four (short) or nine (long coat) vertices
  and three triangles (seven for a split lock) to the same primitive. With tufts the native LOD chain keeps a quarter at
  320 projected pixels and only the undercoat at 112. Counts below four omit the middle step.
  This replaces document decimation for that node. Set node `lod:false` to keep full detail.
  Readers ignoring the AIVERSE GLB LOD extension see full detail. Compare `tufts:0` to the full
  asset and profile fragment time on the target device. Opaque triangles can still overlap.

## Start through MCP

```json
{"name":"robot","preset":"robot"}
```

Call `modeling_create` with these arguments, then:

1. `modeling_preview {name:"robot",expectedRevision:1,clip:"Walk",time:0.25}`.
   Through the running editor/MCP link this returns a PNG and the rendered revision.
2. `modeling_get {name:"robot"}` to inspect the complete source.
3. `modeling_edit {name:"robot",expectedRevision:1,commands:[
   {op:"parameters",values:{legLength:1.0}}]}`. The response has revision 2.
4. `animation_preview {name:"robot",expectedRevision:2,clip:"Death",time:0.85}`.
5. `modeling_apply {name:"robot",expectedRevision:2,type:"footman",replaceView:true}`.

`replaceView:true` deliberately replaces the target's view block. Without it, apply
rejects existing model-dependent animation/attachment/LOD bindings rather than
silently leaving references to the previous model's bones and clips. To retain
specific presentation settings, edit the resulting view with `rules_merge`.
Use existing `material_set`, `texture_generate`, `material_apply` for game-level
material libraries/textures. Authoring materials themselves currently export PBR
factors, emissive colour and double-sided/alpha settings, not image textures.

The robot is original procedural content: 34 named nodes, six articulated legs,
a turret/muzzle, three materials and Idle/Walk/Attack/Death clips. It is a mechanical
animation example, not a physically balanced locomotion controller.

## Source and revisions

`models/source/<name>.model.json` contains `{revision,document,undo,redo}`. Names use
letters, digits, `_`, `-` and are confined to the opened project. Export writes
`models/<name>.glb`. The packager excludes `models/source/*` from game content. Every edit validates a complete candidate before replacing the
source file. Failed validation keeps the previous file and revision. Undo/redo also
increase the revision. Mutation calls require `expectedRevision`; reacquire the
source after a conflict. Do not treat revision as a replay/simulation tick.

One file holds source and bounded history (32 edits, 32 MiB target); temporary files
are renamed after successful writes. A per-asset directory lock excludes concurrent
writers, including separate processes. An interrupted process may leave a `.lock`
or `.writing` path: inspect and remove it only after confirming that no writer is
running. Asset history does not replace the map's existing undo history. Applying
an exported file and updating rules are separate file operations, not a multi-file
filesystem transaction; an export can remain if applying rules fails.

### Document version 1

```json
{
  "version": 1,
  "parameters": {"length": 1.5},
  "materials": [{"id":"steel","color":[0.25,0.3,0.35,1],"metallic":0.8,"roughness":0.3}],
  "nodes": [
    {"id":"root"},
    {"id":"body","parent":"root","material":"steel",
     "translation":[0,1,0],"rotation":[0,0,0,1],"scale":[1,1,1],
     "geometry":{"kind":"bevelBox","size":[1,0.5,{"param":"length"}],"bevel":0.08}}
  ],
  "skins": [],
  "clips": [],
  "graph": null
}
```

Coordinates are Y up, +Z forward, metres. Node rotations are normalized xyzw
quaternions. Positive node scales only; use a mirror geometry modifier for reflected
geometry. Any numeric parameter expression is `{param,scale?:1,offset?:0}`. It is
resolved before geometry, transforms and graph compilation. IDs survive changes of
parameters and geometry. A meshless node serves as a bone, pivot or attachment socket.

Edit commands:

- `put {collection,id,value}` replaces/adds an entire node/material/skin/clip.
- `remove {collection,id}` deletes it; dangling references reject the transaction.
- `parameters {values}` updates named scalar parameters.
- `graph {value}` changes the existing AnimationGraph definition.
- `replace {document}` validates and replaces the complete source.

All commands use an `op` field and are passed in one `commands` array (max 256).
`modeling_duplicate {node,prefix,translation?}` clones a rigid subtree, preserving
internal parent links with prefixed IDs. Skinned copies require explicit skin remapping.

## Geometry

| kind | Parameters |
|---|---|
| `box` | `size:[x,y,z]` |
| `bevelBox` | `size`, `bevel`, `steps` (2–16) |
| `sphere` | `radius`, `segments`, `rings` |
| `cylinder`, `cone` | `radius`, `height`, `segments`, cylinder `topRadius` |
| `lathe` | `profile` curve of `[radius,y]` (open by default), `segments` (3–256), `angle` (degrees, default 360), `caps`, `smooth` |
| `extrude` | `profile` curve (closed), `height` along Z |
| `sweep` | `profile` 2D curve, `path` 3D curve, `twist` (degrees), `scale`, `up`, `caps`, `smooth` |
| `loft` | `sections:[{profile, at, rotate, scale}]` (2–64), `samples`, `smooth`, `steps`, `caps`, `smoothNormals` |
| `cable` | `anchors:[[x,y,z],...]`, `sag`, `radius`, `segments`, `sides`, `strands`, `spacing`, `bundleAxis`, `down`, `uvRepeat`, `caps`; see [cables](cables.md) |
| `mesh` | `vertices:[[x,y,z],...]`, triangle `indices:[...]` |
| `boolean` | `a`, `b` preceding node IDs; `operation:union|subtract|intersect` |
| `text` | `text` (lines split by `\n`), `font` (`inter-semibold` default, `inter`, or a project `.ttf`/`.otf`/`.ttc` path), `size` (cap height, m), `letterSpacing`, `lineSpacing`, `align`, `tolerance` + extrusion keys; see "3D text and logos" |
| `svg` | inline `svg` or project `file`, `width` or `height` (m) + extrusion keys |
| `outline` | `contours:[[[x,y],...],...]` (nesting gives holes) + extrusion keys |

Profiles and paths are curves (see "Curves" below); a plain point list is a polyline. Closed profiles support
concavity and are triangulated with ear clipping. Holes and self-intersections are not supported
(use `outline` for holes). Lathe profiles
are open radius/height paths by default; include points on the axis to close the ends, or pass a closed curve
(a ring revolves into a torus). Sweep uses transported local frames; it does not automatically resolve
self-intersection at sharp bends.

### Curves (4.1.0, stage M9)

A curve is a point list (polyline) or an object with `type`:

| type | Keys |
|---|---|
| `polyline` | `points`, `closed`, `round` (corner radius, arcs with `samples` steps) |
| `catmullRom` | `points` (the curve passes through each), `closed`, `samples` per span (1–64, default 8); centripetal, no loops or cusps |
| `bezier` | `points` = anchor, handle, handle, anchor, ... (3k+1 open, 3k closed), `samples` per segment (default 12) |
| `circle` | `radius`, `samples` (default 32), `angle` (degrees; below 360 an open arc), `center` |
| `rect` | `size:[w,h]`, `radius` (rounded corners), `samples` per corner, `center` |

Every type takes `resample: N` (N points evenly spaced by arclength) and `offset: d` (stage M10: a parallel curve at
signed distance d with mitred corners, limit 4×; 2D curves in x/y, 3D curves in x/z with y kept; positive is to the
right of travel, i.e. outward for a counter-clockwise closed curve). Profiles are 2D, paths 3D (`circle` and
`rect` paths lie in the XZ plane). A closed profile is made counter-clockwise. At most 4,096 path samples and 512
profile samples. `modeling_curve {curve, dimensions: 2|3}` returns the sampled points, `closed` and `length`.

- `sweep`: the profile's x and y follow the path's transported frame (`up:[x,y,z]` keeps the profile's +Y towards
  `up` instead, e.g. roads and rails). `twist` turns the profile over the path length; `scale` is a number, `[start,
  end]` or `[[sx,sy],[sx,sy]]`, linear in path length. A closed path (for example a `circle`) makes a ring without
  caps and with a seamless join. An open profile (`closed: false`) makes a ribbon. `caps` (default true) closes the
  ends of an open path.
- `loft`: each section places its profile in its own plane: `at` (default `[0,0,index]`), `rotate` (degrees, XYZ;
  the profile's +Z is its normal), `scale`. All profiles are resampled to `samples` points (default the largest
  count) starting nearest +X of their centre, so a square can loft into a circle. With three or more sections and
  `smooth` (default true) the surface passes through every section on Catmull-Rom curves with `steps` rings per span.
- `lathe`: `angle` below 360 makes a partial revolution whose cut faces are capped (`caps`). A `catmullRom`
  profile whose end lies on the axis meets it at a right angle (a dome instead of a point; `axisEnds: false` keeps
  the plain end tangent).
- Smooth surfaces share one vertex per grid point (indexed), flat ones keep a vertex per triangle corner.
- UVs run along the profile (0–1) and along the path in metres. `smooth` normals default to on when the profile or
  path is a smooth curve type (`catmullRom`, `bezier`, `circle`, rounded `polyline`).

GPU twin: none, by exemption (catalog `modeling.curves`): curves and the surfaces they drive are authoring-time
construction from a bounded description, built once per document build and cached; the frame transport along a
path is sequential. Bulk work on the result (smoothing, displacement, remeshing) runs through the twinned mesh
operations.

Boolean operands use their **local geometry**, including its modifiers. Node
transforms are not applied to boolean operands; use a geometry `transform` for
positioning them. `construction:true` keeps an operand editable without drawing it.
CSG uses bounded BSP clipping, requires closed consistently wound operands, and has
an absolute plane tolerance of `1e-5` metres. It is not an exact-arithmetic CAD kernel.
Input is limited to 10,000 triangles per operand, tree depth 256, 2 million splits.
Empty results and exhausted budgets are explicit errors.

Modifiers are applied in order in `geometry.modifiers`:

| kind | Behavior |
|---|---|
| `transform` | `translation`, positive `scale`, Euler XYZ `rotation` in radians |
| `mirror` | adds reflected copy about `axis:x|y|z`, reverses winding |
| `array` | `count` 1–64, repeated `offset:[x,y,z]` |
| `bevel` | chamfers all noncoplanar edges of a convex closed mesh by `amount` |
| `subdivide` | linear triangle subdivision, `levels` 1–4 |
| `smoothSubdivision` | Loop subdivision, `levels` 1–4, positional welding, new box UVs |
| `simplify` | vertex clustering with `cell` of at least 0.00001; inspect shape/topology afterwards |
| `normals` | area-weighted vertex normals (welding is not implicit) |
| `uv` | `mode:box|planar|cylindrical`, `scale` |
| `uvAtlas` | one nonoverlapping chart per triangle, `padding` as tile fraction |
| `weld` | merges vertices closer than `distance` (default 0.00001, at most 1 m), drops collapsed triangles, recomputes normals |
| `smooth` | Taubin smoothing on welded topology: `iterations` 1–200 (10), `lambda` (0.5), `mu` (−0.53; 0 gives plain Laplacian smoothing, which shrinks), `pinBoundary` (true) |
| `displace` | moves welded vertices along their normals by integer value noise: `amplitude` (m), `frequency`, `seed`, `octaves` 1–8 (each octave doubles the frequency, halves the weight) |
| `solidify` | thickens a surface inward by `thickness` (0–10 m): inner copy with reversed winding plus rim faces on open edges |
| `decimate` | quadric simplification (meshoptimizer): `ratio` 0.01–1 of the triangles, `error` as a fraction of the mesh extent, `lockBorder` |
| `extrude` | selection extrude / inset / pocket, see "Parts and instances" |
| `unwrap` | seam-aware UV atlas (xatlas), see "Surface: UVs, materials and LOD" |
| `remesh` | voxel remesh: closed input → mesh distance field (`dimension` 4–128) → even surface at `resolution` 8–256 over the bounds |

Mesh operations (stage M2) weld by position first, so split UV and normal seams move together and stay closed.
GPU twins: `GpuMeshOps.h` for `smooth` and for the per-vertex offsets of `displace` and `solidify` (catalog
`modeling.mesh_smooth`, `modeling.mesh_displace`, Tolerance); `remesh` runs on the volume twins; `decimate` and `unwrap` are
`GPU-TWIN: exempt` (meshoptimizer, the same simplifier AutoLOD and STRATA use, and xatlas, the light baker's; weld and solidify rims are topology
construction).

`uvAtlas` trades many seams and imperfect area utilization for predictable layout;
it is not a seam-minimizing production unwrap. General concave edge bevel, sculpting and texture painting
are not supplied by these operations (selection-based edits arrive with parts in stage M3). `bevel` rejects
unsupported topology rather than presenting a different operation as a bevel.

The CPU geometry cache reuses unchanged geometry definitions, including resolved
parameters, across builds. It is bounded to 500,000 cached vertices; models remain
independent of cache lifetime. Each document is limited to 512 nodes, 500,000 visible
vertices, 1.5 million indices and 1 million generated construction vertices. Reports
include geometry counts, estimated draws, bind bounds, local surface area and
number of degenerate triangles. They do not certify absence of self-intersections.

`modeling_lod {name,expectedRevision,target,cell}` creates a separate editable source
and GLB with the same node/clip names. It rejects explicit vertex weights, which must
be regenerated after topology changes. Add resulting paths to the existing `view.lod`
array with desired distances. Vertex clustering is a basic reduction method; verify
silhouette, thin features, UV seams and skinning before shipping a LOD.

## Parts and instances (4.1.0, stage M3)

A **part** is a reusable node list with its own numeric parameters. A node with `instance` expands into the part's
nodes before document parameters are resolved: ids become `<instance>.<node>` (with a pattern
`<instance>.<copy>.<node>`), part nodes without a parent hang under the instance node, and references between part
nodes (`parent`, boolean `a`/`b`/`operands`, `ref` `node`) are renamed with them. Expansion is limited to 512 nodes and
8 nesting levels; a part that instances itself is rejected.

```json
{"id":"rim","translation":[0,0.4,0],
 "instance":{"part":"bolt","material":"steel",
             "parameters":{"length":{"param":"boltLength"},"headRadius":0.025},
             "pattern":{"kind":"radial","count":6,"radius":0.15,"axis":"y"}}}
```

- `parameters` override the part defaults; a value may be a document parameter reference (`{"param":..,"scale":..,
  "offset":..}`), so one document slider drives every copy. Unknown part parameters are errors.
- `material` applies to part nodes that name none. Parts may declare `materials`; missing ones are added.
- `pattern`: `linear` (`count` 1–256, `offset` per copy) or `radial` (`count`, `radius`, `axis` x/y/z, optional `angle`
  sweep in radians; a full turn spaces copies evenly, a partial sweep includes both ends). Copies are group nodes.
- Document parts live in `parts` (edit with the `parts` collection of `modeling_edit`); they shadow built-in parts with
  the same id. `modeling_catalog` lists the built-in library: `panel`, `pipe`, `bolt`, `wheel`, `column`, `stairs`.

Geometry graph additions: `{"kind":"ref","node":"x","modifiers":[...]}` reuses an earlier node's built mesh
(node-local coordinates) with further modifiers; booleans accept `"operands":["a","b","c",...]` (2–32, folded left to
right with one operation) instead of `a`/`b`.

Selection edits: the `extrude` modifier picks triangles with `select` (`normal` + `angle` in degrees, and/or a centroid
box `min`/`max`; omitted selects everything). Each connected selected region moves by `distance` along its mean normal
(or `direction`) and scales by `scale` about its centroid; walls close the border. `distance` 0 with `scale` < 1 is an
inset; a negative distance makes a pocket. Selection extrude, like weld and solidify rims, is topology construction
(`GPU-TWIN: exempt`, MeshOps.cpp).

## Surface: UVs, materials and LOD (4.1.0, stage M4)

- `unwrap` modifier: seam-aware UV atlas with xatlas (the light baker's copy). Charts follow the welded surface and are
  packed into [0,1]² at `resolution` 64–8192 texels (default 1024) with `padding` 0–32 texels (default 4). Hard-edge
  normals and all other corner attributes stay; only `uv` changes. Use it before texturing or baking; the older `uv`
  projections and `uvAtlas` (one chart per triangle) remain for quick previews.
- Material presets: a material with `"preset":"steel"` gets the preset's color, metallic, roughness (and transmission);
  keys written next to it win. `modeling_catalog` lists `materialPresets` (steel, aluminium, copper, gold, chrome, plastic,
  rubber, wood, concrete, ceramic, fabric, paint, glass).
- Part material slots: part nodes name slot materials (for example `body`, `trim`); an instance maps them with
  `"materials":{"body":"red","trim":"gold"}` and fills nodes without a material from `material`.
- LOD chain: a document-level `"lod":{"levels":[{"ratio":0.5,"maxPixels":300},{"ratio":0.15,"maxPixels":80}]}` (1–4
  levels; `maxPixels` must decrease; `error` defaults to 0.02 × level) decimates every visible, unskinned node into
  coarser meshes that runtime LOD selection uses. A node opts out with `"lod":false`. GLB export writes them as
  `extras.aiverseLods` (the loader's preferred key; the older `rtsLods` key is still read). `modeling_lod` keeps making
  a separate simplified asset.

## Lua scripts and live edits on pause (4.1.0, stage M5)

- `modeling_script {source, parameters?, name?, expectedRevision?}` runs a Lua 5.4 model script and returns the model
  document it builds (with `name` it is saved as the next revision, or created; an existing model needs
  `expectedRevision`). Functions: `node{...}`, `material{...}`, `part{...}`, `clip{...}`, `skin{...}` append one entry
  (same keys as the document; a missing `id` becomes `node1`, `material2`, …) and return its id;
  `instance(id, part, parameters?, nodeKeys?)` places a part; `parameter(name, default)` reads a caller parameter (or
  the default) and records it under `parameters`, so `{param=name}` references keep working; `set(key, value)` sets a
  document key such as `lod`; `print(...)` lines come back in `log`; `parts` is the built-in part library (read only).
  `curve(spec, dims?)` (stage M9) returns the sampled points of a curve and its length, the same sampling `sweep`,
  `loft` and `lathe` use, so seams, rivets or cables can be placed exactly on a curve-driven surface.
  A script may also `return {...}` document keys. Lists are Lua sequences, objects are string-keyed tables (written
  in sorted key order, so the text is the same on every run).
- Sandbox: base, string, table, math and utf8 only (no `load`, `dofile`, `require`, `os`, `io`, `string.dump`), 256 KiB
  of source, 64 MiB of memory and 50 million VM instructions. Floats are allowed: a model script is authoring, not
  simulation. The result is validated like any document (ids, references, parts, parameters) before it is returned.
- `modeling_live_packet {name | document, target, parameters?}` builds the model, exports GLB and frames it as a
  LivePatch Model packet (`LPMDL1`, see `docs/livepatch.md`) for `target` `model:TYPE[:INDEX]`. Pass the returned
  `kind`, `target` and `payload_base64` to `livepatch_propose`: the paused game validates the GLB with the engine
  importer and hot-reloads that type's model through the LivePatch preview/accept flow.
  `parameters` override the document's own for this packet only, so an agent can try sizes on a paused game before
  saving them with `modeling_edit`.
- The game build never links the modeling library: the device receives an ordinary GLB, as with `pack_asset.py`.
- Library API: `runModelingScript(source, parameters, &log)`, `livePatchModelPacket(glb)`, `liveModelTarget(target)`
  in `<aiverselib/modeling/Modeling.h>`. Test: `aiverse_modeling_script_tests` (also checks that the engine's
  `parseModelPacket` and model importer accept the packet).

## Studio workbench, picking and gizmos (4.1.0, stage M6)

- The Studio **Modeling** panel opens on the **Workbench** (the graph and the raw operation cards stay one click
  away): pick a model, see its preview, select a face, drag with **Orbit**, **Move**, **Rotate** or **Scale**,
  **Extrude face** (adds an `extrude` modifier with the picked face's selection), edit document parameters, add
  built-in parts and run a Lua script (**Run and save**). Undo/redo/delete in the preview act on the model.
- Pointer input on the preview goes through InputFlow (`studio.panelInput`, owner `modeling`, viewport
  `modeling-preview`); the page only forwards samples and keeps the user's rebinding. Every change is an ordinary MCP
  operation, so revisions, undo and validation are the same as for agents.
- `modeling_pick {name | document, x, y, yaw?, pitch?}`: ray pick of the preview image (x, y in 0..1, y down; same
  framing as `modeling_preview` in the bind pose) returning `node`, `triangle`, `position`, `normal` and `select`
  (node-local normal cone ready for the `extrude` modifier).
- `modeling_gizmo {name, expectedRevision, node, mode, dx, dy, yaw?, pitch?}`: `translate` moves in the view plane (a
  full view of drag = the visible extent at the model centre), `rotate` turns half a turn per view around the view's
  up (dx) and right (dy) axes, `scale` multiplies by e^(−2·dy). Parent transforms are respected; a value bound to a
  parameter is refused. Saves the next revision.
- Library API: `previewCamera`, `pickModel`, `pickJson`, `gizmoEdit` (`libraries/modeling/Viewport.cpp`); the Studio
  preview renderer uses the same `previewCamera`. Picking and gizmos are interactive control code (one ray, one node),
  so they have no GPU twin. Test: `aiverse_modeling_viewport_tests`.

## Edges, symmetry and snapping (4.1.0, stage M10)

- `bevelEdges` modifier `{amount, segments, angle, convex, concave, min, max}`: replaces every sharp edge (faces meet at
  more than `angle` degrees, default 30) of any closed, consistently wound mesh with a strip: `segments: 1` (default) is
  a flat chamfer, more segments a circular fillet (a rational Bezier arc, exact for equal offsets). `fillet` is the same
  with 4 segments by default. Faces pull back by `amount` on both sides, corners where three or more sharp edges meet
  get a patch, convex and concave edges both work (`convex:false` / `concave:false` filter them), `min`/`max` limit the
  edges by their midpoint. `amount` is clamped to 45% of the narrowest triangle next to a beveled edge. A selected
  edge whose end meets only unselected edges tapers to zero there. The older `bevel` (convex meshes only) is unchanged.
- `symmetrize {axis, keep: positive|negative, at}` cuts the mesh at the plane and mirrors the kept half (seam vertices
  snap to the plane; nearly in-plane seam normals are flattened so smooth surfaces join without a crease).
  `reflect {axis}` mirrors in place with the winding flipped.
- `mirrorNode` / MCP `modeling_mirror {name, expectedRevision, node, newId, axis}` / Lua `mirror(id, newId, axis)`:
  a mirrored copy of a top-level node across its parent's plane (translation and rotation reflected, geometry gets a
  `reflect` modifier); children are not copied.
- Instance `pattern {kind: "curve", curve, count, align, up}`: copies at equal arclength along a 3D curve; with
  `align` (default) a copy's +Z follows the tangent and +Y stays toward `up`.
- Snapping: `snapPoint(model, point, {targets, radius, grid, node, exclude})` / MCP `modeling_snap` returns the nearest
  vertex, edge point or face point within `radius` (targets in priority order, default vertex, edge, face, grid) or the
  point rounded to `grid`. `modeling_gizmo` takes `snap {move: metres, angle: degrees, scale: step}`; the Studio
  workbench has **Move step** and **Turn step** fields and **Chamfer edges**, **Round edges**, **Symmetrize X** and
  **Mirrored copy** buttons for the picked node.
- Placement: `placeOnSurface(document, node, onto, {origin, direction, offset, align, forward, spin})` / MCP
  `modeling_place` / Lua `place(id, onto, options)` casts a ray from `origin` along `direction` (or takes the nearest
  surface point) onto node `onto`, puts the node there (+ `offset` along the normal) and, with `align` (default), turns
  its +Y to the normal and +Z toward `forward`, then `spin` degrees around the normal. Lua `place` builds the document
  so far (node meshes cached between calls) and returns the new translation.
- Lua rotation helpers (quaternions `{x, y, z, w}`, degrees): `euler(x, y, z)` (X, then Y, then Z), `axisAngle(axis,
  deg)`, `qmul(a, b)` (a after b), `lookAt(dir, up?)` (+Z toward dir), `qrotate(q, v)`.
- GPU twin: exempt (catalog `modeling.edges`): bevel, symmetrize and reflect are topology construction, linear in the
  input and run once per build; snapping and placement are single interactive queries like picking.
  Test: `aiverse_modeling_edges_tests` (`modeling_edges`).

## Moving parts and joints (4.1.0)

A node with a `joint` key moves relative to its parent: lids, doors, drawers, wheels, levers, knobs.

```json
{"id":"lid","parent":"body","translation":[0,0.275,0],"geometry":{"kind":"box","size":[1,0.05,0.6]},
 "joint":{"type":"hinge","axis":[-1,0,0],"pivot":[0,0.25,-0.3],"limits":[0,110],"value":{"param":"open"},
          "physics":{"density":300,"motor":{"speed":30,"maxTorque":20}}}}
```

| key | meaning |
|---|---|
| `type` | `hinge` (turns about `axis`), `slider` (moves along `axis`), `ball` (free rotation about `pivot`), `fixed` (welded; only for physics) |
| `axis` | parent-space axis, normalized (default +Y). Right-hand rule: positive hinge values turn counter-clockwise looking down the axis |
| `pivot` | parent-space point the part turns about (default: the node's own translation); sliders ignore it |
| `limits` | `[min, max]`: hinge degrees (within −360..360), slider metres |
| `cone` | ball joints: largest swing of `axis` in degrees (0–180) |
| `value` | current value: hinge degrees, slider metres, ball `[x, y, z]` Euler degrees (X, then Y, then Z); must lie inside the limits |
| `physics` | `motor {speed (deg/s or m/s), maxTorque / maxForce}`, `spring {hertz, damping, target}`, `collide` (bodies of the joint collide), `density` |

- Every number may be a parameter reference, so one parameter can open a door. `build()` bakes the value into the node
  transform (joint(value) · TRS in parent space), so previews, picking, describe, GLB export, LivePatch packets and
  runtime models all see the posed part; the node keeps its own translation and rotation in the source.
- Animation: a clip channel `{"node":"lid","path":"joint","times":[0,1],"values":[0,90],"interpolation":"linear"}`
  animates the value. Build turns it into ordinary rotation / translation channels (keys every 5 degrees at most, so the
  pivot stays put under linear interpolation; `step` keeps the keys as given). A node animated by its joint may not also
  have rotation / translation channels in the same clip. AnimationGraph, retargeting and the game runtime use the
  result like any other clip.
- Physics: `jointPhysics` / `modeling_joint_physics` returns a scene for `engine/physics` `World`: one box body per rigid
  group (the root parts and each jointed subtree, fitted in the group's frame; a group without geometry gets a small
  sphere), one joint per jointed node with a world `pivot` and `axis`, `value`, limits (radians / metres), motor and
  spring. The root group is static by default (`root`), moving parts dynamic (`motion`). `jointNodes[i]` names the node
  of scene joint `i`; a game reads `World::jointValue(i)` (radians / metres) and writes it back as the node's joint value
  in degrees / metres. Hinge limits beyond ±178° are clamped for Box3D with a warning.
- Range check: `jointSweep` / `modeling_joint_sweep {node, samples, from, to, tolerance, spacing, against}` swings a
  hinge or slider through its range (default its limits) and reports, per sample, the clearance between its moving
  subtree and the rest of the model and the points that penetrate deeper than `tolerance` (default 2 mm), plus
  `freeRange` around the current value and `hitBelow` / `hitAbove`. Touching is not penetration, so a closed lid lying on
  its box is free. Test points cover the surfaces on a grid of `spacing` (default 1/32 of the model diagonal); inside
  tests need closed meshes.
- Tools: `modeling_joints` (list with world pivot / axis, moving nodes, bound parameter), `modeling_joint_set {node, joint}`
  (add / replace / `null` removes; `pivotWorld` / `axisWorld` give model-space values such as a picked point),
  `modeling_joint_pose {values, clamp?, save?}` (clamped to the limits; a value bound to a parameter sets the parameter),
  `modeling_joint_clip {clip, keys: {node: [[t, v], ...]}, interpolation?}`, `modeling_joint_physics`,
  `modeling_joint_sweep`. Lua: pass `joint = {...}` to `node{}` and `clip{}` channels with `path = "joint"`.
- Studio: Modeling → Workbench → **Moving parts and joints**: per joint a value slider (saves one revision on release),
  **Check range** (sweep, shows the free range and where the part hits), **Open/close clip**; a form to add or change the
  joint of the picked part (type, axis, limits) with **Pivot at picked point**; **Physics scene** shows the Box3D JSON.
- Library: `<aiverselib/modeling/Joints.h>` (`parseJoints`, `jointMatrix`, `applyJoints`, `jointList`, `setJointValues`,
  `setJoint`, `jointClip`, `jointPhysics`, `jointSweep`, `jointCatalog`). Example: `examples/modeling/scripts/chest.lua`
  (lid hinge on a parameter, drawer slider with a physics spring, swinging handles, an `Open` clip).
- GPU twin: the sweep's per-point work (nearest-triangle distance and ray-crossing parity per sample and point,
  `JointSweep.h`) has the twin `GpuJointSweep.h` (catalog `modeling.joint_sweep`, Tolerance: distances within
  1e-5 + 1e-5·d, inside flags equal on ≥ 99.9 % of the points). Joint parsing, clip expansion and the physics export are
  `GPU-TWIN: exempt` (`modeling.joints`): control code over at most 512 nodes, once per edit. Joints are authoring data in
  float; the simulation state is Box3D's (float mode), not the modeling library's.
- Tests: `modeling_joints` (bind pose, limits, parameters, clamping, clips vs posed builds, Lua, sweep, physics export
  and, with `AIVERSE_ENABLE_PHYSICS`, the exported scene in a real Box3D World: the lid falls shut onto its limit, the
  drawer settles at its spring target), `modeling_authoring` (MCP), `physics_runtime` (world-axis hinge, slider, motor,
  weld, values after restore), the GPU fixture in `compute_gpu_vulkan` / `compute_gpu_gles`.

## Models from a description (4.1.0, stage M7)

- Agent workflow: `skills/visuals/aiverse-modeling/references/text-to-model.md` (plan real sizes → Lua script →
  `modeling_describe` and previews → fix loop → finish). Example scripts: `examples/modeling/scripts/` (chair, table,
  lamp, crate, barrel, bookshelf, rocket, mug, cart from built-in parts).
- `modeling_describe {name | document, parameters?}` returns the overall `size`/`min`/`max`, per-node world bounds,
  material and triangles (bind pose), `floating` parts and `warnings`: parts not connected to the ground through
  touching bounds, parts smaller than 0.2 % of the model, and a model bottom off y = 0. Library: `describeModel`.
- Test `modeling_examples` runs every example script twice (same document), builds it and requires no describe
  warnings.

## 3D text and logos (4.1.0)

Geometry kinds `text`, `svg` and `outline` turn closed 2D outlines into a solid extruded along Z (centred on
z = 0, front face towards +Z). Common extrusion keys: `depth` (m, default 0.05; 0 gives a flat double-sided sheet),
`bevel` (m), `bevelProfile` `chamfer` (default) or `round`, `bevelSegments` (round, 1–16, default 3),
`smoothAngle` (degrees, default 35: side edges sharper than this stay hard), `front`/`back` caps, and `anchor`
`bottom` (default: lowest point at y = 0, centred in x), `baseline` (text as laid out) or `center`.

- **Text**: glyph outlines from stb_truetype (TrueType quadratic and CFF cubic curves, kerning). Built-in fonts are
  Inter SemiBold and Inter Regular (SIL OFL, `third_party/fonts/inter`), embedded in the library. A project font is a
  project-relative path (no `..`, must stay inside the project). `size` is the cap height (the height of "H").
  Missing glyphs are skipped with a warning naming the code point.
- **SVG**: a small built-in reader: `path` (all commands incl. arcs), `rect` (with `rx`), `circle`, `ellipse`,
  `polygon`, `polyline`, `g`, `transform` (matrix/translate/scale/rotate/skewX/skewY), `viewBox`. Filled shapes only:
  `fill="none"`, strokes, text, images, `<use>`, gradients and CSS are skipped with warnings. The logo is scaled to
  `width` or `height` (else 1 m tall), centred, flipped to Y up.
- **Holes**: contours nest by even-odd containment (letter counters, a filled circle inside a star cuts a hole).
  Regions are triangulated with hole bridging and ear clipping. Self-intersecting outlines are not supported.
- **Bevel**: every contour is offset inward by mitered normals; runs of edges that would turn inside out (tight
  curves, thin strokes) collapse to a point, and the caps are re-triangulated on the inset outline. When the strokes
  are thinner than about twice the bevel the bevel is halved until the caps stay valid, with the warning "bevel
  reduced from X to Y m". The bevel is clamped to half the depth.
- `modeling_outline {geometry}` checks a spec before adding it: `size`, `regions`, `holes`, `points`, `triangles`,
  the applied `bevel`, `warnings`, and the built-in `fonts`.
- GPU twin: the per-vertex ring placement of the extrusion (`GpuOutline.h`, catalog `modeling.outline_extrude`,
  Tolerance; lavapipe/llvmpipe give error 0). Outline parsing, nesting and triangulation are
  `GPU-TWIN: exempt` (`modeling.outline_triangulate`): sequential, topology construction, run once per edit.
- Examples: `examples/modeling/scripts/shop_sign.lua` (rounded lettering on a board),
  `examples/modeling/scripts/logo_badge.lua` (inline SVG with a hole, chamfered).

## Models from a picture (4.1.0)

The agent builds the model with the usual parts and scripts, then compares it with the picture from the same view
and fixes what differs. Agent workflow: `skills/visuals/aiverse-modeling/references/image-to-model.md`.

- `modeling_reference {picture | picturePath, height?, samples?, tolerance?, mode?, background?, threshold?,
  minArea?, keepLargest?, fillHoles?}` reads the picture's silhouette (transparent PNG, or a plain background found
  from the border colour): bounding `box`, `aspect`, `fill`, a 10-band `widthProfile`, `notes`, a mask preview, ready
  `outline` geometry (contours in metres scaled to `height`, for a flat cut-out or a front plate) and a `lathe`
  geometry (profile around the mean vertical axis, flat bottom and top rims) for turned objects.
- `modeling_view {name | document, parameters?, view, yaw?, pitch?, projection?, fov?, width?, height?, margin?,
  outline?}` renders the model on the CPU (no window, no GPU needed): `front`/`back`/`left`/`right`/`top`/`bottom`
  orthographic or `iso`/`custom` perspective; returns the PNG and `camera` (which world axis is screen right and up,
  `metresPerPixel`). With `picture`/`picturePath` it also compares silhouettes: `match.iou`, `scale` along screen
  right/up, per-band widths in metres (`bands`, default 10), `hints` sorted by importance ("1.20-1.40 m from the
  bottom: picture is 18% wider ...") and an overlay PNG (red: only in the picture, blue: only in the model).
  `fit` `height` (default), `width` or `stretch` says how the picture is scaled onto the model.
- Studio: Modeling → Workbench → **Model from a picture** (load a picture, choose the view, Compare, Add extruded
  silhouette or Add turned shape) and **3D text and logos** (text, font, size, depth, bevel, SVG file).
- GPU twins (`GpuImageMatch.h`): view rasterization (`modeling.view_raster`, Tolerance: same coverage and triangle
  ids, depth error 0 on lavapipe/llvmpipe) and silhouette classification + mask comparison
  (`modeling.silhouette_match`, BitExact). Contour tracing, Douglas-Peucker and lathe sampling are
  `GPU-TWIN: exempt` (`modeling.image_contour`): sequential boundary following, once per picture.
- Limits: one object per picture, viewed straight from the side you name; perspective photos and busy backgrounds
  need a cut-out (transparent PNG) or `mode:"color"` with `background`. The comparison checks outlines only, not
  colours or inner detail. Example: `examples/modeling/reference/vase.png` → `examples/modeling/scripts/vase_from_picture.lua`
  (front view IoU 0.989).
- Library: `<aiverselib/modeling/ImageMatch.h>` (`renderView`, `extractSilhouette`, `matchSilhouettes`,
  `silhouetteContours`, `latheProfile`), `<aiverselib/modeling/Outline.h>` (`textOutlines`, `svgOutlines`,
  `extrudeOutlines`, `outlineGeometry`). Tests: `modeling_image_text`, `modeling_image_text_mcp`, GPU fixture in
  `aiverse_compute_gpu_vulkan` / `aiverse_compute_gpu_gles`.

## Collisions and pre-fractured pieces (4.1.0, stage M8)

- `modeling_collision {name | document, mode?, motion?, prefix?, origin?}` fits Box3D shapes for the physics wrapper
  (`docs/physics.md`): per part the smallest of a box in the part's own frame, a sphere and a capsule along the
  longest axis (`excess` = how much larger than the closed mesh), plus one `whole` shape; `mode:"mesh"` adds the
  welded world mesh (≤ 65536 vertices) for static bodies. `bodies` are ready entries for a physics scene's `bodies`:
  static scenery gets one body per part (or the mesh), a dynamic or kinematic object one body from `whole` (the
  wrapper has one shape per body).
- `modeling_fracture {name, expectedRevision, node, pieces 2..32, seed}` splits a node into Voronoi pieces that stay
  editable: the node becomes a construction node, each cell a construction mesh node, each piece a boolean intersect
  of the two (a child of the original, same material). Pieces the shape does not reach are dropped. `bonds` list
  pieces whose cells share a face with the shared cell-face area: author FRACTURE `Member`s per piece and `Bond`s from
  this list (`skills/world/aiverse-fracture`). Same seed, same cut.
- `destruction_bake {name, expectedRevision, node, pieces, seed, options}` does the same fracture and writes
  `models/<name>.destruction.json`, a SHATTER destruction asset (`docs/agents/destruction.md`, engine loader
  `engine/destruction/Asset.h`): an intact root chunk with the pieces as children, per-piece bounds, health from
  volume, bond strength from shared area, bottom pieces anchored. Library: `destructionAsset`.
- `destruction_inspect {name}` summarises that asset (levels, anchors, mass, warnings); `destruction_preview {name,
  shots, ticks, debris, runtimeFracture}` runs it headless through the game's SHATTER tick (shots on a chunk id or an
  area `{at, radius, amount}`) and reports every chunk's state, runtime split pieces, debris and a checksum. The asset
  may carry an optional `runtimeFracture {pieces, grid, maxLevel, minSize, bondPerFace}` (leaf chunks split into
  Voronoi pieces when they break).
- Limits: booleans use the BSP CSG (convex operands up to ~250 faces, e.g. a sphere of 16×8 segments); fitting and
  fracture are authoring-time and rare, so they have no GPU twin. Library: `collisionShapes`, `physicsBodies`,
  `fractureDocument`. Test `modeling_physics` (fits, bodies, and, when the build has `AIVERSE_ENABLE_PHYSICS`, balls
  dropped in a real Box3D scene on a table, a mesh body and a falling dynamic sphere; fracture volumes, bonds, seeds).

## Sculpting (4.1.0)

- Brushes: **pull** («вытянуть») and **push** («вдавить») move the surface along the stroke's surface normal,
  **smooth** («сгладить») relaxes towards the neighbours, **flatten** («сплющить») pulls towards the dab's tangent
  plane, **mask** / **unmask** («маска») protect or free vertices, **maskInvert** and **maskClear** act on the whole node.
  Weight per vertex: `strength × pressure × (1 − (d/r)²)² × (1 − mask)`; pull/push move `0.1 × r × weight` per dab.
- Symmetry: any of the node-local planes x = 0, y = 0, z = 0 (`"symmetry":"x"`, `"xz"`, `"xyz"`). Each dab is mirrored
  and the mesh is split at the planes, so a vertex is moved by exactly one dab of a mirrored set and the halves stay
  equal (exact for mirror-symmetric topology away from smoothing at the seam).
- Storage: strokes live in the node's geometry as the modifier
  `{"kind":"sculpt","strokes":[{brush, radius, strength, spacing, symmetry, points:[[x,y,z,nx,ny,nz,pressure],...]}],
  "showMask":false}` (node-local metres; dabs every `spacing × radius` along the polyline). Every build replays them on
  the welded mesh, so the sculpt follows parameter changes of the base shape, a stroke is one revision and
  `modeling_undo` / `modeling_redo` remove and restore strokes. `showMask` tints masked vertices for authoring views.
  Limits: 4096 strokes and 65536 dabs per modifier, 4096 points per stroke, welded vertices × dabs ≤ 5·10⁸.
- Resolution: brushes move existing vertices. Give low-poly nodes vertices first (a `remesh` modifier, or Studio's
  **Prepare mesh for sculpting**); a stroke after another modifier starts a new sculpt modifier.
- `modeling_sculpt {name, expectedRevision, brush, strength?, spacing?, symmetry?, ...}` saves one stroke:
  either `points` drawn on the preview (`[x, y, pressure?]` in 0..1, y down, `yaw`/`pitch` as `modeling_preview`;
  `radiusView` as a fraction of the view or `radius` in node-local metres; the node is the first hit or `node`;
  samples that miss are dropped and a stroke that misses entirely is refused) or a node-local `stroke` with `node`.
  Returns the revision, `node`, `used` and `dropped`.
- Studio: the Workbench's **Sculpt** tool (brush, radius, strength, mirror X/Y/Z, invert/clear/show mask, prepare
  mesh). Strokes are InputFlow drags from `studio.panelInput`; a pen's pressure is a raw sample resolved by the
  panel's `Pressure` action (absolute pointer axis, mapping id 16) and reaches the page as `amount` on drag events.
  The stroke is drawn over the preview and saved on release.
- Library: `Sculpt.h` (`sculptDabs`, `sculptDab`, `sculptApply`; CPU reference), `GpuSculpt.h` (GPU twin, catalog
  `modeling.sculpt`, Tolerance), `SculptDocument.h` / `Sculpt.cpp` (`sculptStroke`, `sculptDocument`,
  `sculptScreenStroke`, modifier replay). VIVID's face sculpt (`studio.humanSculpt*`) is a landmark morph on digital
  human faces, not this mesh brush. Tests: `modeling_sculpt`, `modeling_authoring` (MCP), the GPU fixture in
  `compute_gpu_vulkan` / `compute_gpu_gles`, `studio_panel_input` (pen pressure).

## Texture baking (4.1.0)

A visible node with a `"bake"` key gets textures baked from a detailed **source** node into its own UVs (unwrap it
first, for example with the `unwrap` modifier). The source is usually a construction node (a volume CSG with grooves,
bolts and dents, a subdivided or sculpted mesh); without `source` the node bakes from itself (occlusion, curvature,
wear on its own surface). With `"lods":true` every level of the document `lod` chain is baked too, from the same source
into the level's own geometry, so a decimated level keeps the detail in its normal map.

```json
"bake": {"source": "detail", "resolution": 1024, "distance": 0.04, "aoSamples": 32, "aoDistance": 0.12,
         "maps": ["normal", "occlusion", "curvature"], "lods": true, "wear": {"preset": "paintedMetal", "seed": 7}}
```

| key | meaning |
|---|---|
| `source` | node id of the detailed surface (must precede the node; construction nodes are fine); default the node itself |
| `resolution` | 16–2048 texels per side (default 512) |
| `maps` | any of `normal`, `occlusion`, `curvature` (default `normal`, `occlusion`) |
| `distance` | cage: how far outside and inside the target to look for the source along the target normal (default 2% of the source size) |
| `aoSamples`, `aoDistance` | occlusion rays per texel 0–256 (24) and their length (default 15% of the source size) |
| `padding` | texels grown past UV chart borders against seams (0–64, default 4) |
| `lods` | also bake every LOD level with its own material |
| `wear` | a preset name or `{preset, seed, curvatureRadius, noiseFrequency, chipFrequency, edge, dirt, chips}`; each layer `{amount, color, roughness, metallic, width}` |

How it works. Each texel of the target casts one cage ray from `distance` outside along its normal back through the
surface and takes the first source triangle that faces the ray; the source normal is written in the target's tangent
frame (tangents of the model, the convention the renderer reads). Occlusion is cosine-weighted hemisphere rays from
the source point. Curvature is the welded vertex mean curvature of the source (positive convex, negative concave).
Wear paints over the material colour: edge wear where the surface is convex (`curvatureRadius` is the bend radius that
counts as a full edge), chips where convex edges meet lattice noise, dirt in occluded and concave places. Presets
`paintedMetal`, `oldMetal`, `dustyStone` (listed by `modeling_catalog` under `textureBake`).

Results. The node gets a material copy `<material>.<node>` (and `<material>.<node>_lod<k>` per level): `normalTexture`;
`occlusionTexture` (an occlusion-only bake keeps the material factors); with wear an ORM texture (R occlusion,
G roughness, B metallic) as both `occlusionTexture` and `metallicRoughnessTexture` with the factors set to 1, and a
base colour texture (sRGB) with the colour factor set to white. `curvature` adds a mask image (R convexity, 0.5 flat;
G cavity; B edge wear; A dirt) for further texturing; it is exported but not bound. The textures go into `build()`,
GLB export (`modeling_export`) and LivePatch packets. The build report lists `textureBakes` per node and level:
coverage of the UV square, `hitRatio` (texels that found the source; raise `distance` when it is low), mean occlusion
and time. Texels with no source keep a flat normal and full occlusion.

MCP `modeling_texture_bake {name | document, node?, bake?, thumbnail?, save?, expectedRevision?}` bakes and returns the
reports with PNG thumbnails (0–512 px); `node` + `bake` set or (with `bake:null`) remove a node's key, `save:true`
stores it as the next revision. Studio: Modeling → Workbench → **Texture baking** (node, detailed source, resolution,
wear preset, maps, LOD levels; **Bake** previews, **Bake and save** stores). Example: `examples/modeling/texture-bake.json`
(volume CSG crate with grooves, bolts and dents baked onto a chamfered box and its LOD). Library:
`applyTextureBakes`, `textureBakeCatalog` in `Modeling.h`; kernels `TextureBake.h`.

Limits: one UV set; overlapping UV charts keep the first triangle per texel; UVs outside 0..1 are skipped (counted as
`uvOutsideTriangles`); non-uniform node scale bends the tangent frame slightly; at most 16 Mi texels per document and
2 million source triangles. Skinned nodes bake in the bind pose.

GPU twins: `libraries/include/aiverselib/modeling/GpuTextureBake.h` (`GpuTextureBake`) runs the per-texel trace (cage
ray, tangent-space normal, curvature, occlusion) and the wear pass on Vulkan, GLES 3.1 and Metal from one kernel body
(catalog `modeling.texture_bake_trace`, `modeling.texture_bake_wear`, Tolerance). The CPU references in `TextureBake.h`
are the same formulas over the same object-median hierarchy, direction table and integer hash; see `docs/compute-gpu.md`
for the bounds. `GPU-TWIN: exempt` (`modeling.texture_bake_setup`): rasterizing target triangles into texels, welded
source curvature, seam dilation and 8-bit encoding are linear setup and post passes in `TextureBake.cpp`; the per-texel
search runs in the twinned kernels. `build()` runs the CPU path on all cores (no device in the library); a host with a
device can run the texels through `GpuTextureBake`.

## Asset packs for the package catalog (4.1.0)

`modeling_pack_save` / `modeling_pack_export` turn a set of models into one `models` package of AIVERSE-PACKAGES
(GLB with LODs, previews, metadata, licence, editable sources); `modeling_pack_publish` opens the catalog pull
request only after the user confirmed a summary. Studio: Modeling panel → Package catalog. Details:
[modeling-packages.md](modeling-packages.md).

## Generators and seeded variants (4.1.0)

Parametric generators write ordinary model documents for objects that are tedious to place node by node:
`building` (storeys, wall openings for windows and a door, floor bands, flat / gable / hip / shed roof, chimney),
`room` (floor, walls with doors and windows, ceiling, skirting), `stairs` (straight, L, U, spiral; treads on stringers
or solid blocks; railings), `fence` (picket, rail, panel or dry stone wall along a path), `tree` (broadleaf, conifer,
low-poly, bare), `bush` (leafy or low-poly) and `rock` (boulder, slab, spire, cluster). They are generic world objects
for any project; nothing in them is tied to a genre.

- **Seed.** `seed` is an integer 0..2147483647. The same kind, parameters and seed always give the same document on
  every machine (an integer SplitMix64 stream, no platform random). A parameter you leave out is drawn from its
  variation range by the seed, so one description gives many different objects; `vary:false` keeps the defaults and
  only lets the seed change the layout (which windows, branch angles, colours). Each parameter has its own draw, so
  fixing one parameter does not reshuffle the others.
- **Generator nodes.** A document node `{"id":"house","translation":[..],"generator":{"kind":"building","seed":7,
  "parameters":{"floors":{"param":"storeys"}},"materials":{"roof":"slate"},"vary":true}}` expands at build time (before
  parts and parameters) into `house.<name>` children with materials `house.<material>` unless `materials` maps them to
  document materials. Generator parameters may reference document parameters, so a document slider drives them.
  `fence` also takes `"path"`: `[[x,z],...]` (up to 256 points) or any 2D curve from "Curves" (`catmullRom`,
  `bezier`, `circle`, rounded `rect` / `polyline`), resampled by arclength so posts keep their spacing. The spiral
  staircase handrail is a `sweep` along a Catmull-Rom curve through the post tops. At most 64 generator nodes per document.
- **Element geometry.** Generators emit a few nodes whose geometry is a list of elements, available to any document:
  `boxes` (`[cx,cy,cz, sx,sy,sz, rx,ry,rz, taperX,taperZ, shiftX,shiftZ]`, 6/9/11/13 numbers; the top face is scaled by
  the tapers and moved by the shifts: wedges, gable ends, hip roofs), `skeleton` (`sides` 3..16, `segments`
  `[ax,ay,az, bx,by,bz, ra,rb]`: open tapered tubes for branches, posts and railings) and `foliage` (`cards`
  `[cx,cy,cz, nx,ny,nz, size, angle]`: three crossed double-sided cards per cluster). Up to 20,000 elements each.
  Conifer tiers and low-poly canopies are cone / sphere nodes with a `displace` modifier; rocks are `volumeCsg`
  nodes (ellipsoid lumps, smooth planar facets, noise, a flat bottom). Everything rests on y = 0; buildings, rooms,
  trees, bushes and rocks are centred on the origin, stairs start at it and climb along +Z, fences follow their path.
- **MCP.** `modeling_generators` (kinds, styles, parameters with defaults, limits and variation ranges),
  `modeling_generate {kind, parameters?, seed?, vary?, expanded?, path?, name?, expectedRevision?}` (returns the
  document and a summary with size and triangles; with `name` it saves through `modeling_create` /
  `modeling_edit replace`), `modeling_variants {kind, parameters?, seed?, count 1..64, summary?, expanded?}` (seeds,
  drawn parameters and sizes; compact documents with `expanded:false`).
- **Lua.** `generator{id=, kind=, seed=, parameters=, materials=, path=, vary=, translation=, ...}` adds a generator
  node; `generate(kind, parameters?, seed?, options?)` returns a generated document as a table. Examples:
  `examples/modeling/generators/` (a street of houses with trees, a fenced garden, a room with a spiral staircase),
  run by the `modeling_generators` test.
- **Studio.** The modeling workbench has a Generators section: pick a generator and seed, fill only the parameters you
  care about (the placeholders show the variation range), list 8 variants with their sizes, add one to the open model
  as a generator node or save it as a new model.
- **GPU twin.** Meshing the element lists is bulk per-vertex work: `GpuGenerators.h` runs it on Vulkan, GLES 3.1 and
  Metal from one kernel body (catalog `modeling.generator_mesh`, Tolerance: positions 1e-4 + 1e-4 |p| m, normals and
  UVs 1e-3; CPU reference `genBoxVertex` / `genTubeVertex` / `genCardVertex` in `Generators.h`). The layout code that
  decides where elements go is branching control over a few hundred elements and is exempt
  (`modeling.generator_layout`, `GPU-TWIN: exempt` in `Generators.cpp`); rocks and displaced canopies reuse the
  `modeling.sdf_field`, `modeling.volume_mesh` and `modeling.mesh_displace` twins.
- **Library.** `<aiverselib/modeling/Generators.h>`: `generatorCatalog`, `generateDocument`, `generatorVariants`,
  `expandGenerators`, `generatorGeometry`. Generators are authoring code: float geometry, no simulation state, so they
  do not use `Real`. Test `modeling_generators` (element volumes and winding, every kind × style × three seeds builds and
  rests on y = 0, determinism, variants, generator nodes with document parameters and material maps, Lua, examples).

## Rig and animation

Bones use ordinary nodes. A skin is `{id,joints:[nodeId,...]}` (1–80 joints). A mesh
node assigns `skin` and optionally `bindJoint` for rigid weighting. Explicit `weights`
has one entry per generated vertex, each `[[jointIndex,weight],...]` with 1–4 influences.
Weights are normalized and quantized to the runtime format; inverse bind matrices
are generated from the node hierarchy. `rig_auto_weights {node,skin,...}` produces
editable nearest-bone-segment weights (up to four influences, 100,000 vertices max).
This is an initial binding heuristic, not anatomical automatic rigging.

A clip is `{id,channels:[...]}`. Each channel has `node`, `path:translation|rotation|scale`,
`times`, `values`, and `interpolation:step|linear|cubic`. Times must strictly increase.
Cubic values follow glTF in-tangent/value/out-tangent triples. Quaternions are xyzw;
translation and scale use three components. Editing topology invalidates explicit
weights by design instead of silently reassigning them.

`animation_generate` produces editable clips from tracks:

```json
{
  "name":"robot","expectedRevision":2,"clip":"TurretScan","duration":2,"fps":30,
  "tracks":[{"node":"turret","path":"rotation","axis":[0,1,0],
             "wave":"sine","amplitude":0.8,"frequency":0.5,"phase":0,"offset":0}]
}
```

Waves: `sine` (gait/breathing), `spin` (wheels), `fold` (smoothstep transition),
`recoil` (short pulse). Per-leg phase offsets produce alternating mechanical gaits.
Channels are relative to the model's bind transform. Stateful aiming and IK reuse
AnimationRig/AnimationGraph, not a second animation runtime.

The existing rig adds `angularLimit {bone,min:[x,y,z],max:[x,y,z]}`: local Euler XYZ
rotation limits in radians, matching transform's Rz*Ry*Rx convention. Like other Euler
limits it is unsuitable for unrestricted rotations through the pitch singularity;
this is not a physical joint solver. Existing `limit` still clamps local translation.

- `modeling_graph_get/set/validate` reads/saves/compiles the existing graph format.
- `rig_get/edit/validate` and `animation_get/edit` use the same source transaction.
- `animation_sample {clip?,graph?,time,parameters?}` returns local TRS and world joint positions.
- `animation_bake {clip,duration,fps,graph?,parameters?,expectedRevision}` samples the
  graph sequentially into editable keys, then validates and commits it.
- Graph units, states, subgraphs, masks, traits, Motion Matching and IK keep the
  semantics and limitations documented in [animation-graphs.md](animation-graphs.md).

Baking permits at most 60 seconds, 120 FPS and 100,000 keys; sampling permits 600
seconds and reconstructs graph state in fixed 1/60-second steps. Clocks are local to
preview, not simulation. Runtime graph definitions must outlive their instances;
rebuilding a preview resets the graph before releasing its model.

## Editor and MCP

**Моделирование** provides named parts/joints, parameter editing, node definitions,
orbit preview, clip playback, wireframe, skeleton, undo/redo and GLB export. The node
JSON property editor exposes every geometry/modifier/skin option; there is no
vertex-selection gizmo or texture painting UI. **Создание анимации** provides channel
and key selection, a timeline, key insertion/removal and value editing. The graph tab publishes/opens the asset in the existing visual graph and rig editors,
which own graph-node dragging, connections, states and rig-unit editing. The source
window retains complete graph JSON editing and clip baking. Existing
`animation_graph_*`, `animation_editor_open` and `rig_editor_open` operations keep
their original animations/ asset semantics; model-source graph commands are named
`modeling_graph_get/set/validate` to avoid shadowing that API.

`modeling_graph_publish {name,expectedRevision,graphAsset?}` exports the current GLB
and saves a graph snapshot with its model path into `animations/<graphAsset>.json`.
An existing graph asset requires its exact `expectedGraph` before replacement.
Open the published asset with `animation_editor_open` or `rig_editor_open`. After
saving there, `modeling_graph_import {name,expectedRevision,graphAsset?}` validates
and imports it into model source. This explicit snapshot round trip prevents one
editor from silently overwriting another editor's draft.

`modeling_preview`/`animation_preview` accept `name`, optional `expectedRevision`,
`clip`, `time`, `yaw`, `pitch`, `wireframe`, `skeleton`, `useGraph`. Supplying
a clip previews that clip; omitting it defaults to the document graph when present. The MCP editor link returns
PNG content plus revision. A preview pins its snapshot until a new preview or a
manual open/edit, so automatic file polling cannot replace it before capture.
A simultaneous screenshot request is rejected with a retry message. Preview without
an editor returns a readable error; creation, validation, edits, sampling, export,
graph compilation and discovery work without GPU. UI-internal preview calls return
metadata; screenshot delivery belongs to the editor link.

`modeling_build {name,async:true}` returns `jobId` and source revision. Poll
`modeling_job_status {jobId}`; a completed result is consumed once. Cancel with
`modeling_job_cancel`. Cancellation is cooperative between geometry operations;
a bounded CSG/bevel operation already in progress finishes before it is observed.
At most eight queued/uncollected jobs. Progress is running/finished, not a fabricated
percentage. Async jobs never publish or overwrite a newer source revision.

The standalone `aiverse_modeling <project-dir> [engine-dir]` tool reads JSON lines
`{op,arguments}` on stdin and returns the same operation result on stdout. It uses
Workspace directly, without a GUI or Python dependency.

## Validation

Use a desktop build configured with `-DAIVERSE_BUILD_STUDIO_HTML5=ON`. The preview check launches the packaged HTML Studio and its MCP executable.

```sh
cmake --build <build> --target aiverse_modeling_tests aiverse_animation_tests aiverse_studio aiversemcp
<build>/aiverse_modeling_tests
<build>/aiverse_animation_tests
python3 tests/modeling/mcp_preview.py --build <build> --output /tmp/modeling-preview
```

The first test covers geometry volume/winding, concave triangulation, boolean volumes,
bevel/subdivision/UV bounds, GLB roundtrip through the real loader, skins/clips,
parameters, angular limits, generated motions, weights, history, failed transactions,
async results, LOD and MCP discovery. The second script launches an isolated project
in the real editor and stdio MCP, tests revision conflicts, applies a model, samples
a graph, and saves actual preview/timeline images. It needs a desktop display and
permission to open localhost sockets. Existing engine and animation tests remain
required. Platform checks and visual results are recorded in the implementation report;
passing CPU tests is not proof of mobile or web rendering.

## Verified implementation (2026-11-11)

On macOS arm64, the primary workspace editor, MCP server and CPU authoring tool
built successfully. The authoring suite passed 618 checks and the animation suite
passed 101 checks. The full engine suite in the integration worktree passed
6,136 checks with localhost access enabled. The real editor/MCP integration script passed creation, edits,
revision conflicts, apply, graph publishing/sampling and five screenshot captures
using Metal. A packaging estimate included the exported robot GLB and excluded
`models/source/`. Skirmish and mushrooms headless smoke matches both ended with a
winner. Windows, Linux, mobile and Web rendering were not run for this change.

For distant surface replacements with baked textures instead of vertex clustering, see
[offline surface proxies](geometry.md#offline-baked-surface-proxies). `geometry_proxy_bake`
works on exported/imported model files and produces a self-contained GLB for existing LODs.
The GLB exporter now embeds CPU images and base/normal/metallic-roughness/occlusion/emissive
texture bindings and alpha-mask settings; the authoring document format is unchanged.

### Volume CSG geometry

Add a volume CSG part in Studio's Model source graph, then select the part in Geometry dependencies. Its field graph uses the same model draft, undo stack, native validation and revision-checked Save as other model parts. Pick a field to edit its parameters, connect a preceding field's output to an operand, or add a primitive or Boolean. A new primitive is combined with the current root by a union. Use Model parameters to change a numeric binding and Save to rebuild.

The example in `examples/modeling/volume-csg.json` describes a clipped, weathered sphere with a cylindrical bore and a volume density inclusion. A `volumeCsg` geometry supplies optional `min`, `max` and integer `resolution` (4–512 cells per axis, default 16). Declare 1–48 named fields in dependency order. Its `root` names the last field. Fields are positive inside their solid. The extraction domain closes at its bounds.

- Sphere uses center and radius. Box uses center and full XYZ size. Cylinder is aligned to Y and uses radius and size.y as its full height.
- Noise uses frequency, amplitude and seed. Its optional input adds noise to an existing field.
- Union, subtract and intersect take earlier field IDs in a and b. Subtract removes b from a.
- Density textures use a cubic R8 array in X-fastest order, dimension 2–64, a threshold in [0,1], center and full size. The model embeds its source texels. To bring in a binary texture, call modeling_volume_texture_import with a project-relative .spvt path and zero-based frame, then merge the returned op, dimension and texels into the field. Studio exposes this operation on a density texture node.

Library additions (4.1.0, stage M1). Resolution goes up to 512 cells per axis. Up to 64 cells the volume is one dense
lattice, exactly as before. Above 64 it is split into bricks of 16 cells; when every field is a true distance bound,
bricks whose centre is farther from the surface than their half diagonal are skipped, and the result is the same as
meshing every brick (`"skipEmpty":false` forces that for checks). Large volumes weld shared corners and must stay
within the 500,000-vertex geometry budget.

| op | Parameters | Notes |
|---|---|---|
| `roundedBox` | `center`, full `size`, `radius` (0 to half the smallest size) | exact distance |
| `capsule` | `center`, `radius`, `size.y` = length of the straight part (along Y) | exact |
| `torus` | `center`, `radius` (ring), `tube` | ring in the XZ plane |
| `cone` | `center`, `radius` (bottom), `topRadius`, `size.y` = height | capped cone, exact |
| `ellipsoid` | `center`, full `size` | distance bound only |
| `plane` | `center` | solid below the local XZ plane; rotate it for other directions |
| `mesh` | `geometry` (any closed non-volume geometry object), `dimension` 4–128 (default 48) | baked with the engine mesh distance baker; corners snapped to 10 µm first |
| `smoothUnion`, `smoothSubtract`, `smoothIntersect` | `a`, `b`, `k` (blend radius, metres, 0 < k <= 100) | quadratic smooth minimum |
| `shell` | `input`, `thickness` | hollow wall centred on the input surface |
| `offset` | `input`, `amount` | grows (positive) or shrinks (negative) the input |

Every primitive except `noise` and `densityTexture` also takes a frame: `rotation` (Euler XYZ radians, same order as
the transform modifier), `mirror` (axes such as `"x"` or `"xz"`; reflects about the volume origin planes, so the
primitive appears on both sides), `repeat` `{spacing:[x,y,z], count:[x,y,z]}` (centred copies, count 1–64 per axis,
at most 4096 in total), `twist` (radians per metre around local Y) and `bend` (radians per metre in local XY).
Ellipsoids, mesh fields, density textures, repeats, twists and bends are not exact distances, so volumes using them
mesh every brick; keep their resolution moderate.

GPU twin (stage M1): `libraries/include/aiverselib/modeling/GpuSdfField.h` (`GpuSdfField`) evaluates the compiled
field program on a lattice on Vulkan, GLES 3.1 and Metal from one kernel body (catalog `modeling.sdf_field`,
Tolerance). CPU reference: `sampleSdfLattice` in `SdfField.h`. Every operation kind, frame, density texture, baked
mesh field and the integer value noise (GpuNoise's lattice, bit-identical) run on the GPU; the check allows
`2e-4 + 2e-5 |value|` metres (measured on lavapipe and llvmpipe: 1.2e-6). Surface extraction has its own twin, `GpuVolumeMesh.h` (catalog `modeling.volume_mesh`, stage M2):
it runs the Caverns GPU mesh pipeline (one thread per crossing edge, then emission) with this volume's lattice sampler,
so chunk samples are bit-identical to the CPU mesher for the same lattice and the mesh measured identical on lavapipe
and llvmpipe (tolerance kept for drivers whose float trilinear differs in the last bit); the whole GPU volume (GPU
field, then GPU mesh) matches the CPU mesh area within 1e-3 (measured: up to 1.8e-6).

Use modeling_create or modeling_edit to persist the document and modeling_export with expectedRevision to produce models/<name>.glb. Changing a native parameter binding updates the extracted mesh on the next build.

## Import a Forma-Pipe scene

Use [Forma](https://github.com/wrong-nebula/forma) as an optional external authoring tool.
The tested CLI is 0.4.5, revision `91b530c3827dd2c85edc5704e29312062acdf361`
(GPL-3.0-or-later). Build that checkout separately with
`cargo build --locked --release --bin forma`. No Forma source, executable or Rust
dependency ships in AIVERSE or in a game. Build the AIVERSE target
`aiverse_modeling_cli` to obtain `aiverse_modeling`. Put both programs on PATH
or pass `--forma PATH --modeling PATH`.

From the engine root, use an existing project and a trusted script. Forma can load
local files, with relative paths resolved beside the script.

```sh
python3 tools/models/forma.py examples/modeling/stand.forma "$PROJECT"
```

The command runs strict scene evaluation and imports all parts. Open **Modeling →
Model asset → stand → Geometry dependencies** in Studio. Select **post** to change
its material or add a modifier. Save, then use `modeling_export` with the new
revision to refresh the game asset. MCP clients can use `modeling_list`,
`modeling_get`, `modeling_edit`, `modeling_undo` and `modeling_export` as usual.

- `models/source/stand.model.json` stores editable triangle meshes and history.
  `models/stand.glb` is the runtime asset. Use `--name other_name` for another copy.
- Keep the original Pipe file for procedural edits. To rebuild, read the current
  revision with `modeling_get`, then repeat the command with `--replace-revision N`.
  This replaces the **whole document**, including Studio changes. A stale revision
  is rejected. Source and GLB are separate commits. If only export fails, retry
  `modeling_export` at the reported revision.
- Forma converts units to metres and Z-up to Y-up. The importer accepts flat,
  baked triangles with up to 512 primitives, 500,000 vertices and 1,500,000 indices.
  The temporary GLB is limited to 10 MiB and expanded JSON to 16 MiB.
  Material splits become separate nodes. Base color, metallic and roughness
  factors transfer. Modeling rebuilds normals. UVs, textures, original construction
  operations and animation do not transfer.

The offline test uses `tests/modeling/stand.glb`, generated by
`forma eval --strict --scene --out tests/modeling/stand.glb < examples/modeling/stand.forma`.
Set `AIVERSE_FORMA` to the executable path for live evaluation in `modeling_forma`.

## Modeling library plan (4.1.0)

The library grows in stages; each stage lands with its own tests and handoff (`docs/agent-handoffs/modeling-library-*.md`).
The engine never depends on it (checked by `tools/layers/check_layers.py`).

| Stage | Scope |
|---|---|
| M0 | Core moved from `tools/modeling` to `libraries/modeling` as `AIVERSE::lib_modeling`; behaviour unchanged. Surface proxies stay a host tool (`aiverse_surface_proxy`). |
| M1 | SDF volumes: sparse bricks, smooth booleans, more primitives and domain operations, mesh to field; GPU twin for field evaluation. |
| M2 | Mesh operations: face selection, extrude/inset/bevel, loft, sweep along splines, deformers, profiles with holes. |
| M3 | Document v2: operation graph, subgraphs, selectors; part library with sockets, arrays, scattering, instances. |
| M4 | UV unwrap (xatlas), triplanar and wear masks, AO/curvature bakes, meshoptimizer LODs, STRATA for heavy models. |
| M5 | Live edits on pause: LivePatch model packets built from documents (`modeling_live_packet`), Lua model scripts (`modeling_script`). |
| M6 | Studio workbench: InputFlow preview with ray face selection and drag gizmos (`modeling_pick`, `modeling_gizmo`), extrude face, parameters, parts, Lua scripts. |
| M7 | Generation from a description: workflow reference in the modeling skill, `modeling_describe` checks, example scripts. |
| M8 | Collision shapes for Box3D (`modeling_collision`) and pre-fractured pieces with bonds for FRACTURE (`modeling_fracture`). |
| M9 | Curves: Catmull-Rom, Bezier, circles and rounded rectangles; sweep along a spline with twist, taper and closed paths, loft through sections, partial lathe (`modeling_curve`). |
| M10 | Edges and symmetry: chamfers and round fillets of sharp edges (`bevelEdges`, `fillet`), `symmetrize`, `reflect`, mirrored nodes (`modeling_mirror`); snapping (`modeling_snap`, gizmo snap steps), placement on a surface (`modeling_place`, Lua `place`), curve patterns, curve offset, Lua rotation helpers. |
| Generators | Buildings, rooms, stairs, fences, trees, bushes and rocks with seeded variants (`modeling_generate`, `modeling_variants`, Lua `generator{}`), element geometry with a GPU twin. |
