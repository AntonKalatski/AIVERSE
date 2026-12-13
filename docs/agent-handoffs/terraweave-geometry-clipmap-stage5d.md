# TerraWeave Geometry Clipmap — stage 5d handoff

Branch: feature/terraweave-geometry-clipmap-20261130
Previous stage: e1163d6e69c3343dcba4fbb4192f391bdd391a42

## Source commits / changed files

- 35b649d519e0b5a245652cf760ea3b02f9e82caf — TerrainControlMap.h read-only source override traversal.
- 2cee41325d1c41c483729253bd96c23735a3a3a7 — TerrainControlFarPages.h bounded categorical windows, direct source reduction, dirty page plans and RHI publication.
- 1c22cfeb27fd20dc5e52a8600f94901915174b19 — TerrainControlFarPool.h immutable far atlas leases, shared budget and real completion timeline.
- f16fb61113f589597c7e9c3e01e8e34215b28b0c — GeometryClipmapFarControlShaders.h exact near/far lookup in all material/feedback variants.
- add5a6288f8a5ddbe615ff07a7b211a10d8e93e3 — TerrainControlPbrBinding.h matched near/far publication and slot bindings.
- ca80dbc6138bc2684459abacd49e2f4c460c3def — GeometryClipmapGpuRenderer.h warmed optional far direct/VT/feedback pipelines for regular/seam geometry.
- d8ee81c84c009e08f2c5c719ebbaafd344118125 and a7fcce53e8cd59df1c7ca1cc12660324c0ba5b91 — terrain_control_map and geometry_clipmap_gpu_contract native regression source.
- 9f4af8ee55817cf07570368b9050c42ced3b6fa3 and ec3ec8849fe6d2107d1f9c471e3fe836ed7ddd1a — shared portable signed GLSL/MSL floor/mod in near and far addressing.
- 1cf4e26115d599b922a3de14828cf751bc4b4e34 — validate page level and packed payloads before transfer.
- 91dc23a5d1fcc15914a72f08673e03bf7e964395 and 5bbdd5f3916dcbbe6bd7f3dd2393097a0c66e9af — sufficient level-count coverage helper and test source.
- 55e8d2733941453b9dd1cdbccde25365f17e05fd and e5af33aa3d138d8fa1ff7844492241694dc47329 — terrain docs and skill.

## Architecture / API

TerrainControlFarPages uses the existing sparse authoring source and
1..24 nested, world-aligned 4x4 page windows. Each page contains 32x32
words, each successive level doubles source-cell stride. Level 0 copies
exact source words; coarser texels choose the dominant entire original
word by exact area, counting implicit default cells. Equal counts
prefer default, otherwise the lowest packed word. This preserves valid
IDs and all packed fields but can lose narrow paint features. Reduction
is directly from source, never recursive averaging. The far atlas is a
linear nearest RGBA8 128x(128*levels) single-mip texture; default 16
levels reserve 1 MiB logical payload per observer slot, 24 levels reserve
1.5 MiB. Source traversal/histogram and page transfers are bounded.
Current planner scans overrides across changed levels rather than
maintaining a spatial incremental histogram; no measured performance.

prepareTerrainControlFarBatch preserves overlapping pages on scroll
and known one-transaction dirty rect; unknown revision/restore or
failed transfer refreshes. Complete planned page list and packed payload
validate before upload. A partially failed transfer invalidates the slot.
TerrainControlFarPool selects fence-safe slots with fewest dirty pages;
immutable leases, real GPU completion and shared allocation ledger are
used. Shutdown is explicit, never wait during normal draw preparation.
terrainControlFarRequiredLevels helps the host size coverage; beyond
configured coverage the explicitly authored default word is used.

Host prepares near and far leases from the same source, stamp and
observer, then calls prepareTerrainControlPbr with the optional
farOwner/farControl arguments. The resulting material pins both
textures on actual GPU reads. Same far map is used in direct-array,
VT and feedback fragment variants, including transitions. Local exact
window wins; otherwise the finest covering far level is read by nearest
integer texel access. U4 is 400 bytes. Direct and feedback far variants
use slot 7 (eight total); VT color uses slot 13 (fourteen total). Auto
can retain far control with direct arrays under slot pressure; forced
VT refuses incompatible capabilities. Explicit far publication does not
silently downgrade to default-only due to stale/foreign resources.
Original depth path and authoritative world data are unchanged.

## Verification

Executed independent JavaScript algorithm/reference checks:
- 24 window frames: 5 full rebuilds, 19 partial/idle, 734 uploaded pages.
- 1,572,864 categorical texels compared against a dense exact source-cell
  count after camera shifts and edit/reset cases.
- 384 signed address cases and 253 nested-window containment cases.
- Six actual shader-source splice-anchor variants verified.

Extended native C++ test source covers dominant words/ties, negative
coordinates, scroll vs full rebuild, dirty ancestors, restore, budget
refusal, upload failure, observer/lease/fence safety, direct/VT/feedback
far binding and Auto fallback. These native tests were NOT RUN.
Current container git ls-remote explicitly failed with "Could not
resolve host: github.com". Source commits made through the authenticated
repository connector. Native CMake, CTest, catalog/feature gates, actual
GLSL/MSL compilation and Metal/Vulkan/GL/GLES rendering/performance
acceptance: NOT RUN. No default production switch and no main merge.

Suggested focused Mac verification (not executed here):

```bash
git fetch origin
git switch feature/terraweave-geometry-clipmap-20261130
git pull --ff-only
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap
cmake --build $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap --target aiverse_terrain_control_map_test aiverse_geometry_clipmap_gpu_test aiverse_virtual_texture_file_streamer_test aiverse_virtual_texture_feedback_pass_test aiverse_terraweave_review_fixes_test -j 8
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap -R '^(terrain_control_map|geometry_clipmap_gpu_contract|virtual_texture_file_streamer|virtual_texture_feedback_pass|terraweave_review_fixes)$' --output-on-failure
python3 tools/skills/catalog.py check
```

## Next: Stage 6

Geometry displacement + MACRO integration. Keep Earthworks/physics
authority intact, material height distinct from terrain elevation, and
displacement consistent for color/depth/seams. MACRO must generate
screen-density detail samples on the existing LOD0/STRATA surface;
do not create a separate authored macro mesh. Reuse shared material
inputs, deterministic procedural detail and camera-relative coordinates.

Production host asset import/scheduling, scene-wide occlusion feedback,
GI/RT/motion/capture/spot-shadow parity, editor/MCP/project persistence,
disk-backed categorical pages, measured optimization, temporal snap
continuity and native GPU/visual QA remain pending.
