# TerraWeave Geometry Clipmap — stage 5a handoff

Branch: feature/terraweave-geometry-clipmap-20261130
Previous stage: 42abbbdb49cfaf4f6ac25086c63357fb96ea5e5e

## Source commits / changed files

- 83b28910e0610b5a798b25f8df03e254b0936013 — engine/world/TerrainControlMap.h: 32-bit packed material fields, stable 32-slot palette, sparse transactional authoring, undo/replay, snapshot/restore epochs.
- dfa624eb4de0ccea006d5cb291f2a9d54f6a082c — engine/render/TerrainControlMapRhi.h: fixed-resolution toroidal window, dirty uploads, budget and failure handling.
- bbdba6edc9081d16225c1e290f7ac103e1813c8a — engine/render/TerrainControlMaterial.h: direct-array material resolver, height weight, UV phase, stable detile hash.
- c4f7f4668bff355584b496dd63e2d5af8f38b9dc — engine/render/TerrainControlAtlasPool.h: bounded GPU atlas allocation and leases.
- a33b0b3e796f755f88e93522497789c716f7c78e — engine/render/TerrainControlSamplingShaders.h: reusable GLSL/MSL packed decode, direct-array sampling, gradient-based detiling and height blend.
- 4344cef67cf6a2d3cdf850df35c41d7630ec6546 and 994eaf3ff9bf6a3373acb6471f872fdd5baf3453 — tests/terrain_control_map_test.cpp and CMake CTest registration.
- cf8cf2973cf14e0b331252cfee8d612a941ddf92 and 74c4d3ee2f1bc0966c81f7b7ab27d83bae742fa2 — docs/terrain/geometry-clipmap.md and existing TerraWeave skill.

## Architecture / API

New opt-in material control source, independent of geometry LOD, camera
and terrain elevation. Schema 1 words: base/overlay 5 bits each, blend 8,
rotation 4, scale 3, noDetile 1 and 6 reserved bits. The two palette IDs
must resolve; invalid words/slots reject an entire edit transaction.
TerrainControlMap::apply uses expected stamp and old values, no duplicate
cells, bounded staging nodes, no-op revision preservation and dirty bounds.
snapshot/restore is a versioned in-memory API, not project serialization.
Restore increments epoch even if revision matches.

TerrainControlWindow is a fixed-spacing world-grid presentation descriptor.
Control words are stored as explicit little-endian bytes in RGBA8 linear,
nearest, one mip. prepareTerrainControlBatch publishes only entering cells
and dirty rectangle texels for the last known complete revision transition.
Unknown history/restore refreshes the whole window. No categorical mip
averaging. AtlasPool uses the existing Device allocation ledger, bounded
per-observer slots, immutable leases, GPU completion before mutable reuse,
and explicit shutdown. Failed writes invalidate publication. No new RHI
backend or second texture asset owner.

TerrainControlMaterial resolves existing assets into validated sampled
Texture2DArray layer indices (base/AO, normal/roughness, scalar height).
Host retains texture residency, repeat samplers and asset ownership.
TerrainControlSamplingShaders contains direct-array GLSL/MSL helper source,
not an active renderer pipeline. Numerical helpers cover height contrast,
world rotation/scale, rebased UV phase, stable hash and four-anchor detiling.
No actual VT adapter yet; use existing VirtualTextureSampling in stage 5b.
No default renderer or existing splat, physics, navmesh or ECS changes.

## Verification

Executed independent JavaScript mathematical oracle:
- 1,572,864 packed field combinations, including normalized RGBA8 decoding.
- 40 toroidal window cases, 3,365,371 updated texels; positive/negative scroll,
  dirty cells, exact mirror and non-overlapping rectangle coverage.
- 20,480 height-weight samples: bounded, monotone and exact endpoints.
- 1,024 UV-axis rebase cases including large signed origins.
- 1,680 detile boundary cases using periodic analytic colour and rotated
  normal components.

These are not execution of repository C++ or native GLSL/MSL.
Native CMake/CTest terrain_control_map (including mock RHI), catalog and
feature gates, hardware Metal/Vulkan/GL/GLES shader and visual acceptance:
NOT RUN. Direct git ls-remote in container still fails DNS for github.com;
source commits were made through the authenticated repository connector.
No measured performance or GPU acceptance.

Focused Mac verification with the existing compatible configuration:

```bash
git fetch origin
git switch feature/terraweave-geometry-clipmap-20261130
git pull --ff-only
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap
cmake --build $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap --target aiverse_terrain_control_map_test -j 8
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap -R '^terrain_control_map$' --output-on-failure
python3 tools/skills/catalog.py check
```

Not executed here. Default renderer remains unchanged; no main merge.

## Next: stage 5b

Wire control atlas leases, palette array bindings and rebased GPU UV-phase
table into the existing GeometryClipmap main and transition color passes.
Reuse shared TerrainPbrShaders GGX, correct normal frame and shadow receiving;
later GI/RT/motion/capture parity. Add canonical VT sampler adapter with
existing page table/feedback/streamer, not a second VT system. Provide
far-control policy (outside local atlas), actual texture asset loader,
Studio/MCP paint tools, project persistence and native acceptance. Existing
material fallback must remain valid until production parity is established.
