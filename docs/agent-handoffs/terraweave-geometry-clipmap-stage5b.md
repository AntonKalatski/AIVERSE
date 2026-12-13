# TerraWeave Geometry Clipmap — stage 5b handoff

Branch: feature/terraweave-geometry-clipmap-20261130
Previous stage: cf0e32ff0e7f51720b94e3a616806fc149103544

## Source commits / changed files

- 364f2f2dac8e02bd03629b4b5935a095e7dc02e7 — engine/render/TerrainControlPbrBinding.h: immutable material publication, stable palette binding, world-origin UV phase tables and bounded GPU leases.
- 6cc821568be410da75a5543ce57614bba3b4488e — engine/render/GeometryClipmapPbrShaders.h: shared direct-array GLSL/MSL PBR fragment, inverse normal rotation, far material fade, canonical GGX/sun-shadow integration.
- c3d26600f8feb3e1023ab9fc879ae631a2390482 — material resource pinning separated from pass binding.
- a67eea43b0fdee4f00d8aa57289ad7978cda158c — engine/render/GeometryClipmapGpuRenderer.h: optional PBR color variants, preflight, full/masked/seam draws and fence-safe pipeline destruction.
- e44e56e2b7e665339e1953313e0ef141e810cb23 — engine/render/Renderer3D.h: canonical custom sun frame binding without point-light slot collision.
- 88710415e2830ce29bcacad97fb448016fe1a0fa and 07f83918932cd3921268a04c449cc11f0e91aa9c — engine/render/GeometryClipmapRenderer3DBridge.h and engine/world/TerraWeaveClipmapHybrid.h: optional material lease through native diagnostic routes.
- 0c5c04e3fb14a00a8b3bb68303a3620750924976 — tests/geometry_clipmap_gpu_test.cpp: mock RHI material publication, phase reuse, shadow/height slot separation and masked/seam PBR.
- 6f2258e1d34c0f6a8211faa9887c57f0c076cada — avoid coarse mip reads on fully near fragments.
- 288666c1e91d71401af98d3e6b57627f688a166a — clarify diagnostic bridge scope.
- 31a9a561e5c224854aeff8d5a2534dd9386c23d3 — tests/terrain_control_map_test.cpp: phase table and shared GLSL/MSL source contract.
- a30fd3bb545c9640119172cf50730305203bb3e2 and da37a43a473f0a115a43c018d2874824f90cb598 — terrain docs and skill.

## Architecture / API

TerrainControlPhasePool uses the existing Device allocation ledger,
GPU completion fences and immutable per-view leases. Its 384x32
RGBA32F nearest table stores all 32*16*8 material/rotation/scale
combinations, with three texels per entry: UV gradient rows, local
phase, signed detile patch high/low parts. Logical table payload is
196608 bytes per allocated slot. Unchanged origin/repeat keys reuse
their tables; publication failure keeps the material unavailable.

TerrainControlPbrAssets is supplied by the existing host asset owner.
The owner retains immutable texture content, certifies repeat sampling,
resolves stable IDs to direct-array layers and implements markUsed
against actual GPU submission fences. This is not a second asset
loader. TerrainControlPbrLease retains control/phase and material
resource publications. prepareTerrainControlPbr validates metadata
and current control stamp; preparePbr preflights all needed pipeline
variants and same observer/origin before callbacks are registered.
Each GPU read pins resources again; post-registration GPU/asset failure
is a diagnostic frame failure, not production success.

One PBR color fragment implementation is shared by regular and seam
geometry. U0 geometry, U1 existing Renderer3D sun frame, U2 576-byte
material data. tex0 sun shadow, tex1 geometry height, tex2 control,
tex3/4/5 material arrays, tex6 UV phase. Existing depth shaders and
geometry are unchanged. Reuse shared terrainDielectricPbr, shadowAt
and scene HDR/LDR encode/tone/fog functions. The normal frame includes
inverse detile and authored rotation. Outside local control atlas use
the explicitly authored default word; fade subpixel detail or large
local UV extent to coarse resident mip. The UV extent guard is
origin-relative, not final far-material streaming. No authoritative
height, physics, collision, navmesh or ECS change.

## Verification

Executed independent JavaScript numerical reference:
- 24576 phase table entries, including extreme signed world origins.
- 245040 local UV samples within the defined detail range; maximum
  error 0.00017070770263671875 texture periods in the checked cases.
- 4096 inverse authored/detile normal rotation cases.
- 36 far-fade cases.

These are mathematical checks, not native C++ execution or actual
GLSL/MSL compilation. Extended existing terrain_control_map and
geometry_clipmap_gpu_contract native test source. Current direct
git ls-remote attempt in container failed DNS (Could not resolve
host: github.com). Native build, CTest, catalog/feature gates, hardware
Metal/Vulkan/GL/GLES rendering and visual/performance acceptance:
NOT RUN. Source commits made through the authenticated repository
connector. No measured GPU performance claim.

Focused Mac verification, using the existing compatible configuration:

```bash
git fetch origin
git switch feature/terraweave-geometry-clipmap-20261130
git pull --ff-only
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap
cmake --build $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap --target aiverse_terrain_control_map_test aiverse_geometry_clipmap_gpu_test aiverse_terraweave_review_fixes_test -j 8
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap -R '^(terrain_control_map|geometry_clipmap_gpu_contract|terraweave_review_fixes)$' --output-on-failure
python3 tools/skills/catalog.py check
```

Not executed here. Default production terrain remains unchanged.
No main merge.

## Next: stage 5c

Virtual Texture integration remains open. Adapt canonical
VirtualTextureSampling and existing streamer/page-table/feedback
contracts, including logical material layer resolution, fallback
mips, resource leases and actual GPU feedback. Do not duplicate the
VT subsystem. Far painted controls require streaming pages beyond
the local window. Production asset loading, full lighting/GI/RT/
motion/capture/spot-shadow parity, Studio/MCP and actual project
persistence remain pending. Stage 6 displacement/MACRO follows.
Temporal snap smoothing and native visual/performance QA are still
required.
