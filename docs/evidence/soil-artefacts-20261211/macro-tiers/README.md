# MACRO tiers, auto detail and ground colour — at 4a2f3c6

All runs exit 0, no warnings, `assetWarnings` empty. Top level: `macroMode` auto,
`macroAuthoredMaterials` 1, `macroThinMaterials` 0.

| Run | macroDetailDraws | macroRefusals | thin | granular | wind | focusTier |
|---|---|---|---|---|---|---|
| soil-daylight cam 3, as is | [13,0,0,0] | dynamicGi 11, lodFade 2 | [10,0,0,0] | [2,0,0,0] | [0,0,0,0] | 0 |
| soil-daylight cam 3, AUTO_DETAIL=1 | same (capture byte-identical) | same | same | same | same | 0 |
| v-r06 cam 3, as is / AUTO_DETAIL=1 | [13,0,0,0] (identical) | dynamicGi 11, lodFade 2 | [10,0,0,0] | [2,0,0,0] | [0,0,0,0] | 0 |
| cameras 0/1/2/3 (blade125, blade90, blade73, blade325), AUTO_DETAIL=1, both scenes | [12,0,0,0] / [11,0,0,0] / [12,0,0,0] / [13,0,0,0] | dynamicGi 10/9/10/11, lodFade 2 | — | [2,0,0,0] | — | 0 |

Every MACRO draw stays at the base tier in every camera, so no MACRO1/2/3 transition can be seen
in these scenes. The refusals say why: `dynamicGi` (scene enables dynamic GI) and `lodFade`.

Ground colour (soil material `Soil`, museum.gltf materials[9]; see `../scene/soil-material-museum-gltf.json`):
no `baseColorFactor` (=1), `baseColorTexture` `specimens/soil_albedo.png` (512²), MACRO `granular`,
`tileMetres` 0.04, appearance `sedimentDark` strength 0.68, chroma 0.1, grainTint 0.46.

| Source | mean sRGB | linear mean → sRGB |
|---|---|---|
| soil_albedo.png | (24.0, 14.2, 8.0) | (26.3, 15.5, 8.2) |
| soil-daylight cam 3 capture, soil pixels, lit (luma>110) | (167.0, 135.9, 99.1) | (168.4, 137.6, 101.3) |
| soil-daylight cam 3 capture, soil pixels, shadowed (luma<70) | (58.7, 44.5, 21.7) | (61.9, 47.2, 23.7) |
| v-r06 cam 3 capture, lit | (211.9, 188.9, 153.4) | (213.1, 190.6, 156.7) |
| v-r06 cam 3 capture, shadowed | (59.3, 46.3, 24.4) | (62.1, 48.4, 26.0) |

The albedo is a very dark, saturated brown (R/B ≈ 3.0); lit soil in the capture is a pale tan
(R/B ≈ 1.7 soil-daylight, 1.4 v-r06). Capture values are after lighting, auto-exposure and
tonemapping, so they are not albedo; the shift in hue (desaturation toward yellow-grey) is the
meaningful part. Soil pixels were classified by colour (R≥G≥B, lower half of the frame).
