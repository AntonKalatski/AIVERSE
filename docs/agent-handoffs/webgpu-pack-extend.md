# Incremental WGSL packaging for the 5.0 WebGPU twin suite

Code a7b2cf899b6434855578028730211776f0aa8411 on claude/project-thread-ewbez9,
based on main 5e16bb0805. Files in docs/features/gpu-twins-webgpu.json.
This stage changes tools/webgpu/wgsl_pack.py, tests/web/webgpu_pack_extend_test.py,
CMakeLists.txt and docs/webgpu.md. Input format and game runtime are unchanged.

docs/evidence/webgpu-pack-extend.json and its log cover the five incremental
pack regressions, the Python launcher, flags and verdict tests, site check,
and Chrome on Metal. Extending the old web build with 43 compute translations
preserved all 181 program mappings of the earlier manually combined pack.
Identical text now shares 15 modules, reducing it from 1805729 to 1760669 bytes.
Reapplying the translations produced the same bytes. The browser passed all
21 groups without skips or misses. This tests the new packaging tool with the
browser fixture binary from the audio verification (ab9920de4c), including
its corrected note shader. No platform binary or generated pack is tracked.

Next combine with the audio correction in the integration branch, recheck
native Vulkan and GLES on devices, then refresh packs for distribution.
