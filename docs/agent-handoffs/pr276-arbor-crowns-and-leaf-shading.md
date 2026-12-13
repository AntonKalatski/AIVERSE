# Arbor rendering of ten botanical presets

Native export/import and attachment oracle: `9c2bfb9ad`. Native cluster envelope, full-axis sprouts and screen-size LOD: `1e2fce9c0`. Continuous two-sided chart frames and shaped blades: `1e8499892`. Radial spruce, forward pine fascicles and raised larch rosettes: `4a78e9577`. The latter two stages were tested together with the common botanical leaf and metric bark materials. Geometry lives in `engine/world/TerraWeaveArborShoots.h`, `tools/renderbench/terra_apple_geometry.py` and the TAR3 assets. The GLTF exporter writes tangent parity, and the verifier checks orthogonality, both handedness signs, positive vertex/face alignment, closed edges and reconnection of every petiole to actual support geometry.

Native Metal evidence under `$BUILD_VOLUME/AIVERSE-builds/pr276-arbor-adapter`:

- `gallery-final/spruce` includes overview/group camera comparisons against the identical scene with the tree LOD links removed. Native overview changed in 306,750 pixels by more than five 8-bit levels. Group images matched byte-for-byte.
- `leaf-smooth-review/paired-geometry.jpg` compares each of ten generated specimens against its old geometry with identical new material, light, exposure settings and camera. Each directory includes source glTF, native result JSON and full-size PPM. The formerly angular willow and poplar highlights are continuous. Individual fir needles retain their longitudinal wax lines and have rounded shoulders. Maple and oak still have broad glossy highlights.
- `gallery-leaf-smooth/{species}/{overview,fork,group}.ppm` contains 30 Metal scene views. The ten material, topology and geometry checks each passed with at most 1,646,762 scene triangles. `conifer-shoots/{species}` supersedes the four conifer group captures after the final attachment-layout stage. All four glTF verifiers passed. Spruce has 9,310 individually attached needles in the native bake and 370,532 tree triangles.
- For the original 60 × 90 mm bark chart, the median V-to-world metric over lower trunk triangles ranged from 0.994 to 1.033 across the ten trees. U ranged from 0.864 to 0.975. The newer 240 × 360 mm texture chart scales both UV coordinates by one fourth. This preserves the local UV derivative in metres.

The standalone C++ `tests/terraweave_arbor_test.cpp` passed. The merged-tree Mac quick gate remains with integration. Following work reviews maple opposite buds and differentiation of long and short larch shoots.

## Native shoot generation, Acer and Larix

Stage `e8f00d8a1` updates the native shoot layout, its C++ regression and the maple / larch TAR3 bakes. The Red Maple reference describes opposite leaves and paired lateral buds. Pennsylvania's identification plate gives the corresponding opposite twig pattern. The larch reference describes sparse solitary leaves on long growth and 30–40 leaves around a short shoot. [Penn State Extension](https://extension.psu.edu/native-plants-of-pa-red-maple-acer-rubrum), [Pennsylvania DCNR, Common Trees of Pennsylvania](https://elibrary.dcnr.pa.gov/PDFProvider.ashx?PromptToSave=False&Size=3233245&ViewerMode=2&overlay=0&revision=0), [International Dendrology Society](https://www.treesandshrubsonline.org/articles/larix/larix-decidua/).

In the shipped age-55 native maple, 882 axes carry one opposite pair, and 96 carry two crossed pairs. 17,150 leaves remain attached. Larch has 150 extensions carrying 9–13 separated needles and 223 compact spurs carrying 30–40, totaling 9,545 physical needles. The seed-2718 C++ regression passed for every preset, covering repeatability, ownership, orientation and positions. Its first run caught secondary maple buds using a former spiral station; the correction was applied before the bake. The final asset checks passed at 1,645,186 maple and 1,586,982 larch scene triangles. Render LOD continues to use the native spray replacement at distance.

[Native Metal shoot views](../evidence/macro-sand-grass-20261202/terra-maple-larch-shoot-types.jpg) show the maple fork/group and separate larch short/long shoots. All six main 1920×1080 camera results plus the two larch-specific cameras completed on Metal. Full capture inputs, result JSON and PPM are under `$BUILD_VOLUME/AIVERSE-builds/pr276-arbor-adapter/botanical-growth`. A generated larch recipe, `larch/scene-growth-types.json`, exposes the latter two in order. Parent/station continuity and paired nodes are verified in the mesh and native test independently of visibility in these photographs. The next integration gate is the merged-tree Mac quick run.

## Broadleaf camber and epidermal shading

Stage `21203fd6c` replaces the width-normalized repeated curl on broadleaf lobes with shallow metric camber. The broadleaf upper and lower surfaces now have their own one-sided differential shading frames at the attached margin. The coarse blade uses the same order of physical thickness. The authored plant pigments, midrib relief, normal textures and material roughness stay active. The binary arrays for position, normal, UV and indices of all three leaf variants were identical before/after for each of the four needle species.

| Species | Out-of-plane span before / after, mm | Interior normal angle, p95 before / after |
|---|---:|---:|
| Maple | 10.15 / 1.79 | 24.9° / 3.6° |
| Oak | 7.64 / 1.57 | 16.4° / 3.1° |
| Poplar | 5.81 / 1.10 | 21.9° / 3.3° |
| Willow | 1.70 / 0.77 | 9.3° / 1.8° |
| Apple | 3.79 / 0.80 | 13.0° / 2.6° |
| Birch | 4.31 / 0.88 | 16.3° / 2.7° |

Span measures the peak-to-peak deviation of both skins from their least-squares plane over the body of the selected specimen. The interior normal measurement uses the innermost 44% of its local cross section. All six full exported scenes passed their attachment/mesh/material and new shape checks. The previous maple scene failed the new broadleaf shape check.

The Metal A/B fixes specimen, camera, sample time, material, exposure and lighting across each pair. Views include [front](../evidence/macro-sand-grass-20261202/terra-broadleaf-lamina-front.webp), [edge](../evidence/macro-sand-grass-20261202/terra-broadleaf-lamina-edge.webp) and [grazing light](../evidence/macro-sand-grass-20261202/terra-broadleaf-lamina-grazing.webp). For maple and poplar, additional grazing-light images removed tangent/height relief, flattened the surface shading normals, and set roughness to one in separate controls. For maple, flattening vertex normals on the no-relief control changed the old affected pixels by a mean 17.1/255 and the revised sample by 5.0/255. The roughness control changed them by 6.8 and 2.3/255 respectively. The normal/height relief remains visibly present. Each figure uses pixels where the production and rough controls differ by over three levels in at least one channel in its own version. These figures describe affected pixels, not full-frame errors or additive light components.

The 48 complete native 1920×1080 camera records are under `$BUILD_VOLUME/AIVERSE-builds/pr276-arbor-adapter/lamina-physics`. The stage's six generated scenes and actual gate logs are in `lamina-scenes` alongside them. The merged-tree Mac quick gate remains with integration.

## Broadleaf margin highlight

Stage `ed0d3e4fc` changes the outward normal component at the cut edge of the detailed epidermis from 0.28 to 0.025. The former value introduced a roughly 16° shaded bevel on otherwise continuous flat leaf tissue. The small residual outward bias keeps normals in the hemisphere of the attached sidewall. Mesh positions, outline, thickness, vein maps, cuticle roughness and transmission inputs are identical across each A/B. The physical highlight on the round petiole is still visible. [Maple lobe and petiole, direct and grazing daylight](../evidence/macro-sand-grass-20261202/terra-maple-lobe-petiole-rim.webp).

All 60 controlled 1920×1080 Metal captures completed at fixed exposure. For maple, the 95th-percentile luminance decrease in the first 1–8 pixels inside the silhouette was 11.2/255 under direct illumination and 8.3/255 under grazing illumination. Oak measured 21.4 and 13.1. In the 18 direct/grazing/backlit pairs for six species, the sampled interior at least 25 pixels into the plant-colour mask had zero luminance MAE. Full A/Bs, including edge-on, are in `$BUILD_VOLUME/AIVERSE-builds/pr276-arbor-adapter/lamina-edge-reflection`.

The regression pairs outer/adjacent normals by real chart station, lateral side and epidermis. All six regenerated scene checks passed. The former maple failed `glossy broadleaf bevel leaf` with the same verifier. The branch stage is ready for integration and the merged-tree Mac quick gate.
