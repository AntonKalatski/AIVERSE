# Seed scale pigment, relief and geometry

Implementation 790646288, on PR #276 at 0fef6427e. The 4 mm review camera targets an actual projected scale face and looks across it. Each species uses one 16 mm procedural tile shared across its entire crown. Per-scale phase, species pigment and grain, vertex ageing from basal to free edge, and matching pore/fibre normal and height avoid a cloned, uniform scale appearance. The three textures are generated once per species and shared across all cones. A separate vertex-colour-only distant material avoids sampling them at overview distances.

| Species | Previous near triangles | New near triangles | Previous/new silhouette intersection over union |
|---|---:|---:|---:|
| Spruce | 45,824 | 22,768 | 98.29% |
| Pine | 28,400 | 14,056 | 98.29% |
| Fir | 37,872 | 18,840 | 98.36% |
| Larch | 18,448 | 9,080 | 96.72% |

Silhouette overlap measures the same native subject's projected triangles at 1920×1080 with the identical camera. The unchanged low mesh submits 1,536 triangles for fir and 2,304 for each other crown. Every rechecked peduncle meets its own rendered shoot within six micrometres. Three rows per scale retain the body, fold and overhanging free rim. The number of biological scales is unchanged.

[Metal comparison](../evidence/terra-cone-scale-macro/comparison.jpg) and [frame measurements](../evidence/terra-cone-scale-macro/measurements.json). The ordinary frame uses the same camera as the previous model. An additional capture pair disables only cone MACRO in both frames and removes the cone base colour texture in one; the measured in-silhouette RGB difference establishes pigment on the standard PBR path. In the 4 mm pair, both retain exactly the same normal map and pigment; removing just the cone MACRO profile drops one material height draw. MACRO normalHeight uses M2. Other scene materials can independently select M3. The relief pass has a measurable GPU cost despite the geometry savings. Thirty-frame Metal p50/p95 are included per camera with the existing desktop window and normal refresh pacing. These figures are observations on M3 Ultra, with no mobile performance claim.

The test reads the exported PBR and MACRO materials, verifies metre-based UV scale and tangent data, re-derives the complete normal image from the quantized height, and checks tree/leaf/scale ownership. [Native Mac test and all four generated glTF checks](../evidence/terra-cone-scale-macro-pr276.json). Full clean frames and recipes: $BUILD_VOLUME/AIVERSE-builds/pr276-arbor-adapter/cone-macro-final/{spruce,pine,fir,larch}. Camera 0 shows the normal cone and camera 2 its scale from 4 mm. Main quick and remaining release platforms belong to the integrator.
