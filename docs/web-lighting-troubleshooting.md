# Web walk lighting: symptoms, checks and owners

For indoor / outdoor scenes in the web walk (renderbench `--walk`, WebGL2). Each row maps something you
see to the recipe key that owns it, how to confirm it with a still from a fixed pose, and the WebGL2
limit involved. Check stills with named poses (`walk.poses`, `?start=<name>&capture`) and compare runs with
`tools/web/walk_regress.mjs` (see [renderbench-walk-web.md](renderbench-walk-web.md#regression-captures)).
`aiverse_scene_check --profile <p> scene.json` reports keys that the chosen profile ignores before you build.

| You see | Likely cause | Owning key / API | How to confirm | WebGL2 note |
|---|---|---|---|---|
| Interior is flat, rear wall does not respond to the sun | No indirect light yet, or GI still converging | `dynamicGI` (`indirectIntensity`, `showWhileConverging`, `maxProbesPerFrame`); engine/render/DynamicGiHost.h | Console `[dynamicGI] … %` reaches 100%; capture with `indirectIntensity` 0 and 2 from the same pose and compare | Converges over frames; the cost per frame is bounded by `maxProbesPerFrame` |
| Rooms without open sky glow with sky colour | Sky ambient reaches enclosed rooms | `interiorVolumes` (engine/render/InteriorVolumes.h), `enclosedLightCells` | Capture inside with and without the volume | Works on all profiles |
| Outdoor haze or fog tints the interior | Global fog / volumetric sun applies everywhere | `fogDensity`, `volumetricLight` (profile full), local overrides in `prismaVolumes` | Capture the interior with `volumetricLight.density` 0 | `volumetricLight` needs profile full; `steps` 4..32 sets cost |
| Exterior through a window or breach is blown out or the interior is black | Exposure follows the bright exterior | PRISMA `autoExposure` (`minEV`, `maxEV`, `darkAdaptation`, `darkEV`), `autoExposureEnabled` | Same pose with `autoExposureEnabled` false | See [bright-sun-and-interiors.md](../skills/visuals/aiverse-prisma/references/bright-sun-and-interiors.md) |
| Coloured rings fill the frame in daylight | `lensFlare` threshold below HDR sun radiance | PRISMA `lensFlare.threshold` | `aiverse_scene_check` warns; raise to 25+ | — |
| Black corners after barrel distortion | Distortion without enough overscan | PRISMA `lensDistortion.autoScale` | `aiverse_scene_check` warns | — |
| Wet floor / puddles stop reflecting the hall | Reflection path clipped or off for this profile | `planarMirrors` (not in profile low), `modelReflections` (screen-space, profile full), `reflectionProbes` | Capture with `?profile=full` and with the mirror removed; screen-space reflections lose what is off screen | `modelReflections` is screen-space and loses what is off screen; `planarMirrors` render the mirrored view |
| Shadows soft, missing or blocky | Shadow map size or softness, profile low | `shadowMapSize`, `shadowSoftness`, `sunShadowCascade` | Same pose on `?profile=hdr` and `full` | See [shadows-ao-webgl2.md](../skills/visuals/aiverse-prisma/references/shadows-ao-webgl2.md) |
| Frame time jumps when a rough surface fills the screen | Expensive per-pixel path on large rough materials | `materialQuality`, `?tier=0..2` (walk graphics tier), `postfx` effects | `walk_regress.mjs` p95 per pose; `gpuPasses` in the report when GPU timing is supported | GPU timer queries are optional in browsers: the report says `gpuTimingSupported` |
| Old lighting after a geometry edit | Baked light reused for changed geometry | `staticPointLightGrid` light cache (apps/renderbench/GeometryInputs.h) | Console `light cache: stale geometry …`, report `lightCacheChangedInputs` | Baked on load when the cache misses |

## What an edit invalidates

| Edit | Rebuilt |
|---|---|
| Shader or C++ change | Relink (web: `cmake --build … --target aiverse_renderbench`); content unchanged |
| `scene.json` value (post, look, cameras, walk, poses) | Relink only (content is packaged at link time); baked light kept unless the key is part of the light recipe |
| Light recipe (sun, point lights, `staticLightCellSize`, model list or materials except roughness / mesh AO) | Static light grid rebaked (light cache key, apps/renderbench/LightCacheKey.h) |
| Geometry file content (`.gltf` / `.glb` / `.bin`, including a same-size vertex reorder) | Static light grid rebaked; the console names the changed files |
| Anything at all | Dynamic GI and shadow maps: rebuilt at runtime each load (not cached) |
