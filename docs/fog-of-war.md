# Fog of war: memory and looks

Fog of war is shared engine code (no genre): the simulation computes per player which cells are never seen, explored
or in sight (`engine/game/Vision.cpp`, docs/terrain.md § Vision); the view draws it. Since 4.2.0 two things are added,
both configured per project in rules.json `"fogOfWar"` (game.json may override the look) and in Studio
(**Туман войны** window in the native editor, **Fog of war** panel in the web Studio):

- **Memory** (optional, off by default): each player remembers the last state it saw of other players' objects.
- **Looks**: six presets over one style function used by every fog renderer, every value adjustable.

## Memory

```json
"fogOfWar": { "memory": "structures" }    // none (default) | structures | all (structures and units) | units; true = structures
```

- What a player remembers: for every object of another player (or neutral) that it sees, a record of its type,
  owner, position, facing, health, construction progress and the tick (`GameState::fogMemory`, per player, sorted by
  entity). Own and allied objects are always known and never recorded.
- Update: after each vision pass (every 5 ticks) objects in sight refresh their records; a record whose cell is in
  sight but whose object was not seen there is dropped: the player has now seen that it is gone, moved or hidden.
  Records of destroyed objects stay until then. Code: `engine/game/FogMemory.cpp`.
- View: on explored ground out of sight the record is drawn instead of the live object, as a **ghost** (tinted,
  greyed, faded: `memoryLook`), with the remembered health and build progress and no live state (no animation,
  production, target). Objects that no longer exist are drawn from the record too, until the player looks again.
  Ghosts appear on flat maps and planets; they are never selectable.
- **Orders on ghosts**: an attack (or a smart / right-click order) on a remembered object is aimed at the record,
  never at the live position: units walk to where it was last seen. Once the object is in sight again the order
  becomes a normal attack; if the player sees the spot and the object is not there, the order ends. A non-hostile
  ghost turns a smart order into a move to that spot. (`Order::remembered`, `GameCore::runOrder`.)
- Determinism: integer state in the simulation, sorted records, saved (save version 16, written only by matches
  with memory) and hashed only when enabled, so games without memory keep their checksums and replays.
- Not the same as the map environment key `environment.fog.memory` (docs/game-format.md § Map environment), which
  turns cells that leave sight back into unexplored.
- GPU twin: exempt (catalog row `game.fog_memory` in `engine/compute/ComputeTwinCatalog.h`) — per-object bookkeeping over the match's objects every 5 ticks (a merge of two sorted lists), no
  bulk per-cell work; the per-cell vision it reads has its twin (`GpuVisionFlat`).
- API: `GameCore::rememberedObject(sim, player, entity)`, `GameCore::targetInSight(sim, player, entity)`,
  `SceneObject::remembered`, `SceneObject::targetable()`; MCP `fog_memory {memory}`.

## Looks

```json
"fogOfWar": {
  "preset": "tactical",                  // classic | memory | clouds | paper | tactical | pixel
  "color": [8, 16, 36], "unexplored": 0.96,          // cover over never-seen ground
  "exploredColor": [6, 20, 40], "explored": 0.2,     // wash over explored ground
  "pattern": "tactical",                 // flat | clouds | paper | tactical | pixel (cover)
  "patternScale": 4, "color2": [40, 120, 180], "patternContrast": 0.8,
  "edge": {"strength": 0.7, "color": [40, 170, 240], "width": 0.05},   // rim on the sight / explored boundaries
  "memoryGrade": {"desaturate": 1, "darken": 0.1, "tint": [115, 230, 255], "scanlines": 0.25},   // remembered ground
  "memoryLook": {"opacity": 0.75, "desaturate": 1, "tint": [128, 230, 255]},                    // ghosts
  "style": "smooth", "softness": 2, "fade": 0.3, "noise": 0, "height": 1.3,
  "grid": {"show": "fog", "alpha": 0.15}
}
```

| Preset | Never seen | Remembered (explored, out of sight) |
|---|---|---|
| `classic` | dark cover | dimmed (the look before 4.2.0) |
| `memory` | near-black | greyed, cold, darker; ghosts grey |
| `clouds` | drifting shaded clouds, noisy edges | light haze |
| `paper` | parchment with hatching, ink rim | sepia |
| `tactical` | dark grid | cyan hologram with scanlines, glowing rim |
| `pixel` | hard cells, dithered edges | darker cells |

A preset fills every key; explicit keys override it (`fog_preset` in MCP and the preset buttons in Studio replace the
look keys and keep the game keys `mode`, `shareAllies`, `lineOfSight`, `rockHeight`, `ellipse`, `memory`, `show`).

Renderers: the draped Fog Sheet of flat maps (`engine/view/VisibilityField.cpp`), heightfield terrain
(`GameTerrainShaders.h`) and planets (`GamePlanetShaders.h`) all call `aiverseFogCover` / `aiverseFogGrade` from
`engine/view/FogStyle.h` (GLSL for Vulkan / GL / WebGL, MSL for Metal), packed by `packFogStyle` into seven vec4.
Terrain and planets grade the remembered ground for real (desaturate, tint, darken); the sheet is an alpha overlay
and cannot read the colour under it, so it washes remembered ground with the memory tint instead. Weak GPUs drop
noise and animation. Rendering only: no simulation input, no GPU twin needed.

Edge smoothness: the visibility field has one texel per map cell. The smooth styles (every preset except `pixel`)
read it with `aiverseFogSample`, a cubic B-spline lookup from four bilinear taps, so the sight edge stays round
instead of showing the cell grid as stairs. Only `style: "cells"` / `"grid"` (the `pixel` preset) use hard cells on
purpose. Before 4.2.0 the sheet switched smooth fog to hard cells on the low tier (shadows off/low, software
rasterisers); now the low tier keeps the smooth look with one bilinear tap.

## 3D fog

Optional, off by default (user decision 2026-12-14): a volumetric layer of clouds or smoke over the map, shaped by
the same field as the flat look. Never-seen ground gets the full density, remembered ground `explored` of it (0 =
clear), ground in sight none, so the layer opens where units see and hangs over the rest. The flat look still
draws underneath (it keeps never-seen ground hidden through gaps in the clouds).

```json
"fogOfWar": {
  "volume": {"enabled": true, "height": 6, "density": 2.5, "explored": 0.12, "color": [204, 209, 219],
             "scale": 5, "coverage": 0.7, "softness": 0.3, "wind": [0.35, 0.15], "selfShadow": 1, "ambient": 0.3}
}
```

`"volume": true` turns it on with these defaults. The field shapes a bank, not a sheet: `height` is the top of
the layer over never-seen ground in cells (billowing up to 1.4x with noise), remembered ground gets a low layer of
`explored` of that height and density, and at the sight edge the top slopes down to the ground, so the edge of
vision is a wall of cloud with sunlit tops and self-shadowed bases (`selfShadow`, low `ambient`). Buildings stand
in it up to their height. `color` is the scattering
albedo: light grey reads as clouds, near-black as smoke, a tint as a stylised layer.

Two styles (`"style"`):

- `"clouds"` (default): the lit cloud bank above.
- `"shroud"` (user request 2026-12-14, "like StarCraft 2", own implementation): a low dark layer that hugs the
  ground instead of a bank. Never-seen ground sits under the full layer (near black), remembered ground under
  `explored` of it (darkened, cold), ground in sight is clear; the layer fades upwards over `height`, so tall
  buildings and units rise out of it. On the sight boundary drifting smoke (`edge`, 0..10) animates with the
  wind. Shroud defaults: height 1.8, density 2.6, explored 0.45, colour near-black blue, scale 2.5, no self
  shadow, ambient 0.1, edge 0.5; explicit keys override them. Pair it with the `memory` preset so the flat look
  also greys remembered ground. On relief (heightfield) maps both styles are measured from the ground at every
  point (`FogGroundHeights`: an R8 texture of the corner heights, rebuilt when they change), so the shroud hugs
  hills and valleys and the bank sits on the relief. Demo: `demos/fog-memory` map 1 "Fog memory on hills".

Rendering: `engine/view/VisibilityVolume.h` `applyFogVolume` (called by the game client after the view updated
the field) upserts one PRISMA LocalFog box (`kFogOfWarVolumeId`) over the map with `FogVolume::fieldMask` and
hands the field texture to `Prisma::setLocalFogMask`. LocalFog (docs/local-volumetric-fog.md) ray marches it with
scene depth, sun light, sun shadow map and optional self shadowing, so buildings and relief cut into the layer.
It draws on HDR frames only (PRISMA Medium+ with `hdr: on`, High with `auto`); on the low tier and without HDR
the flat look is all there is. If the project has its own local fog enabled, its lighting settings are kept;
otherwise the layer's `ambient` / `selfShadow` apply. The layer takes one of the eight LocalFog volume slots.
Planets do not get the layer. Rendering only: no simulation input, no GPU twin needed (checked on frames).

## Past the map edge

Fog of war has no end. The flat sheet and both 3D styles run `kFogOfWarMargin` (4096 world units,
`engine/view/VisibilityField.h`) past every map edge, so the fog never breaks off where the map stops. Everything out
there reads as never explored: the field falls to "unexplored" over 1.5 cells past the edge (hard-cell styles stop
at the last cell), and the grid lines stay on the map. The 3D layer keeps the edge's floor height past the map. In
`LocalFog`, any field mask behaves the same way past its rect (`fogFieldOut` in `engine/render/LocalFogShaders.h`).
Nothing to configure.

## Studio and MCP

- Native Studio, window **Туман войны**: mode, memory (Нет / Здания / Здания и юниты), preset buttons, cover, colours,
  rim, remembered ground, ghosts, grid; "Посмотреть в игре" plays the map.
- Web Studio, **Fog of war** panel: the same settings.
- MCP: `fog_presets` (list and current), `fog_preset {preset}`, `fog_memory {memory}`, `fog_volume {enabled, ...}`; any key with
  `rules_merge {path: "fogOfWar", value: {...}}`.
