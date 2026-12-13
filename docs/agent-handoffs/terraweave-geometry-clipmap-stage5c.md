# TerraWeave Geometry Clipmap — stage 5c handoff

Branch: feature/terraweave-geometry-clipmap-20261130
Previous stage: b49117c571fa0ac9ed532e5a36f03f9258ff2c90

## Source commits / changed files

- 7333554f43cd6b6f0905860e8f4531847eb37012 and f48a61ff5e7514229954e2538a211c6502a25275 — TerrainControlVirtualBinding.h: three canonical indexed file-streamer domains, stable per-channel palette IDs, explicit direct fallback, layout constraints and feedback schedule.
- 72e96532d9e449c4294bf86849b8c0facb3b033a — TerrainControlPbrBinding.h: Direct/Auto/Virtual mode and retained virtual publication.
- 4d2bc139ad46b977d31941d0e454ef1c5e6f9b3e — GeometryClipmapVirtualShaders.h: canonical trilinear VT and exact RGBA8 feedback source, shared transformed detile taps.
- 9bef575700bf9377daf266c75a354b83e17dd8b9 and d4b26a7dded9189227ab2dd4f754f7e1cef379cb — GeometryClipmapGpuRenderer.h: regular/masked/seam virtual color and feedback variants, warmed readiness, fallback and fences.
- 4544012142c4826dd27c71af233cb87a720d2380 and 9b23a7f33bdc86040de4d7b468567bcdad9e4b45 — TerrainControlVirtualFeedback.h: bounded per-observer canonical feedback passes and streamer dispatch, explicit ownership barriers.
- a934faa4518a704f7454d47e925e181bf6a6996f and ea25f8a1bf0a7b8bcd0e4fd4d66df0f921a63170 — canonical VirtualTextureFileStreamer device/resource epoch and stale domain validation.
- 96189dab36731b800416415b352985084dff86ad and fa80f9450ee2ecb6f4d39583053744f0e46b9fa6 — existing Renderer3D and TerraWeave diagnostic routes forward optional feedback capture.
- 9649d1658d89625d9994fb8b9046ac16bd2a279a — terrain_control_map native contract source: layout, complete schedule and shared shader composition.
- 01c63b7892e7698829a5b2ce4fe6c4a9b9f099ee and 3324163016673135a18c785104ffade38f8d1c31 — geometry_clipmap_gpu_contract mock RHI test extended with real canonical file streamers and synthetic async readback; existing thread dependency in CMake.
- 06c9ae4dcb256ae3741e54a85156228ccd28ef4d and 6d088b35dec016410785690afc9bba480a4d8144 — terrain docs and skill.

## API and ownership

TerrainControlVirtualAssets borrows three existing VirtualTextureFileStreamer
domains, one per packed PBR channel. Each material can independently map to
a virtual layer or -1 direct fallback. Current contract requires indexed,
square power-of-two mip-zero grids, full mip pyramid, <=16 layers per
domain, linear RGBA8 repeat-gutter pages and live matching Device metadata.
Do not replace the canonical page table, file worker or texture cache.
The asset owner retains its immutable domain identity and supplies markUsed
(real GPU submission fence) and canPump (shared mutation barrier).
File streamer resourceEpoch changes on shutdown/reinitialize; old views
cannot silently alias reused numeric handles.

TerrainControlPbrAssets.textureMode: Direct (default), Auto (prefer usable
VT with direct-array fallback), Virtual (require compatible VT publication
and warmed pipelines, before suppressing ordinary terrain). Individual
unmapped or missing pages use direct material channel samples, including
in Virtual mode. Existing slots 0..6 and U0/U1/U2 are unchanged; six
extra slots 7..12 and a 640-byte U3 are used for VT color. Vertex geometry,
terrain GGX/shadows and material blend are reused. The depth path is
unchanged. Existing direct arrays stay resident as fallback. Current
shader evaluates direct fallback per tap even when a virtual page exists.

TerrainControlVirtualFeedbackSession uses existing VirtualTextureFeedbackPass
and FileStreamer, one target per channel/observer, linear RGBA8 plus depth.
Initialize in a recording frame before a pass. Optional TerrainControlFeedbackCapture
on native diagnostic submission repeats exact full/masked/seam geometry.
The 48 accepted-capture schedule covers channel, base/overlay, anchor and
lower/upper mip, with actual scene derivative rescaling. A busy/refused
capture leaves the color route intact and does not advance the schedule.
Other scene occluders are not replayed; this may over-request pages.
Host calls updateStreaming at the real shared mutation barrier, which
delegates readback/decoder/prefetch and file-to-GPU publication to the
canonical owners. No implicit waits in normal operation. Explicit shutdown
after GPU completion; streamers are not destroyed by the feedback session.
Conservative mutation barriers may delay uploads during continuous in-flight
work. No native throughput or memory-performance claim.

## Verification

Executed independent JS checks on actual fetched shader source anchors
and the six appended VT slots; 48 unique capture choices and 37,324
virtual page/feedback addressing cases with signed/wrapped UV, detile taps
and canonical feedback ID layout. This is not shader compilation.

Native test sources cover layout rejection, source composition, regular/
seam color+feedback submission, stable slot mapping, actual canonical
disk/prefetch worker driven by a synthetic RGBA8 readback, fence refusal,
and Auto fallback after a resource epoch changes. Those C++ tests have
NOT RUN. Direct git ls-remote in the container again failed DNS for
github.com. Source commits made through the authenticated repository
connector. Native build, CTest, catalog/feature gates, actual hardware
Metal/Vulkan/GL/GLES rendering and visual/performance acceptance:
NOT RUN. Default renderer unchanged, no main merge.

Suggested Mac focused verification (not executed here):

```bash
git fetch origin
git switch feature/terraweave-geometry-clipmap-20261130
git pull --ff-only
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap
cmake --build $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap --target aiverse_terrain_control_map_test aiverse_geometry_clipmap_gpu_test aiverse_virtual_texture_file_streamer_test aiverse_virtual_texture_feedback_pass_test aiverse_terraweave_review_fixes_test -j 8
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap -R '^(terrain_control_map|geometry_clipmap_gpu_contract|virtual_texture_file_streamer|virtual_texture_feedback_pass|terraweave_review_fixes)$' --output-on-failure
python3 tools/skills/catalog.py check
```

## Remaining / next

Far painted Control Map pages outside the local atlas are not implemented
by this material VT adapter. They still use the authored default word.
Stage 5d: revisioned categorical nearest control pages, bounded residency
and exact packed-ID publication; never filter/average IDs as PBR colors.
Then stage 6 geometry displacement/MACRO. Actual host asset import,
production scheduling/default switch, scene-wide occlusion feedback,
GI/RT/motion/capture/spot-shadow parity, editor/MCP/persistence,
temporal snap continuity and native visual/performance QA remain open.
