---
name: aiverse-fog-of-war
description: Configure AIVERSE fog of war per project - mode, optional memory (ghosts of last seen objects, orders on them), six look presets and every look value - through rules, Studio and MCP, checked on screenshots.
---

# fog of war

Read `docs/fog-of-war.md` (memory, looks, presets) and `docs/game-format.md` § Fog of war look and § 3D line of sight
from the engine root. Fog of war is shared engine code: never add per-game fog logic; configure it.

## Workflow

1. Open the game (`open_game`) and read the block: `rules_get {path: "fogOfWar"}`; `fog_presets` lists presets and the
   current one.
2. Simulation (affects the game): `rules_merge {path: "fogOfWar", value: {mode, shareAllies, lineOfSight}}`.
   Memory is optional and off by default: `fog_memory {memory: "structures" | "all" | "units" | "none"}`. With memory,
   players see ghosts of the last state they saw and may attack them; units walk to where it was seen, attack once
   it is in sight again, stop if it is gone. Changing memory changes saves (version 16) and checksums of that game only.
3. Look: start from a preset, `fog_preset {preset: "classic" | "memory" | "clouds" | "paper" | "tactical" | "pixel"}`
   (keeps the game keys, replaces look keys). Then tune keys with `rules_merge {path: "fogOfWar"}`: `color`,
   `unexplored`, `exploredColor`, `explored`, `pattern`, `patternScale`, `color2`, `edge {strength, color, width}`,
   `memoryGrade {desaturate, darken, tint, scanlines}`, `memoryLook {opacity, desaturate, tint}`, `style`, `softness`,
   `fade`, `noise`, `grid`. game.json `"fogOfWar"` overrides the look per build.
   3D fog is optional and off by default: `fog_volume {enabled: true, height, density, explored, color, scale,
   coverage, softness, wind, selfShadow, ambient, style: "clouds" | "shroud", edge}` adds a volumetric layer (clouds:
   lit cloud bank with a wall at the sight edge; shroud: low dark layer, darker memory, smoke on the edge) shaped by the same field
   (dense over never seen, `explored` share over remembered, clear in sight). It draws only on HDR frames (PRISMA
   Medium+ with HDR, desktop High by default); elsewhere the flat look is all there is, so tune the flat look too.
   Fog has no end: the flat sheet and the 3D layer run on past the map edge as never-explored ground (nothing to set).
4. Check: play the map (`studio.gameStart` / Studio "Посмотреть в игре") and take screenshots (`view_screenshot`) of
   never-seen, remembered and in-sight ground, and of a ghost. Heightfield maps and planets grade remembered ground
   for real; flat sheet maps wash it with the tint.
5. In code, use `GameCore::rememberedObject` / `targetInSight` for anything that must respect what a player knows;
   never read a live enemy position for a player who only remembers it.
