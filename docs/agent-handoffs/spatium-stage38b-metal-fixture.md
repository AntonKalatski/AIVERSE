# SPATIUM Stage 38B — native GPU fixture compile fix

Owner-provided Stage 37 log for `7d050cb61b95` reports CPU CTest 45/45, 279206 checks in aiverse_tests with zero failures, and Metal build failure in `tests/render/spatium_gpu_maintenance_fixture.h:48`. The Bunker Wars external-game subcase was skipped because AIVERSE_BW_GAME_DIR was unset. These results do not certify the integrated tree.

Fix `bdb08c7a9ae9f09d475970e8ae85e9baa778b83c`: explicitly type the empty first element of `std::array<gfx::BufferHandle,4>` as `gfx::BufferHandle{}` to avoid aggregate brace elision interpreting it as initialization of the underlying array. All four intended handles, dirty counts, GPU algorithms and checks remain unchanged. Shared fixture covers Metal/Vulkan/GLES consumers. No API or skill catalog changes.

Native compile and hardware rerun NOT RUN through connector. Next: exact clean integration HEAD, run `tools/spatial/native_acceptance.py` in Metal mode on Mac, including CPU, native GPU parity and benchmark; then Vulkan/GLES and merged-tree quick gate before merge. Do not treat Stage 37 CPU receipt as Stage 38 acceptance.
