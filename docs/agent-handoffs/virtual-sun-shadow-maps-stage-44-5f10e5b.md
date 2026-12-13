# Stage 44.5f10e5b — Actual auxiliary reflection and shadow-map A/B fixture

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `de078aa03e3e9cead5f1bac0b6f7985fcf698776`.
Implementation: `3b843ba144151bd47ddda26dbc120122c2992e45`.

- `engine/render/Renderer3D.h/.cpp`: diagnostic asynchronous far shadow depth readback only for a newly rendered current far cascade, not a reused map.
- `engine/render/Lights.h/.cpp`: diagnostic asynchronous selected spot depth readback; existing RHI packed Depth32Float callback, no additional owner/target, no sync GPU wait. Caller closes the render encoders before requesting either.
- `tests/render/sun_vsm_renderer_casters_gpu.cpp`: auxiliary split/original/empty A/B with culling on/off. Wait for a readable same-fence primary publication if a previous ordinary view suspended it. Use the genuine LDR water reflection RTT (the existing diagnostic intentionally refuses HDR). Compare split and original colour within one channel unit; require different empty-model control. Check actual spot/far packed depth byte equality and non-clear finite coverage, plus checked indexed role/triangle counters. Report unavailable far slot lane explicitly; restore prior culling, quality, water reflection, cascade and refresh settings.
- Updated STRATA contract/skill and VSM manifest/roadmap.

Verification: GitHub diff and source API anchors inspected, JSON parsed, expected-ref non-force update. C++ compilation, CTest, Metal/Vulkan, actual GPU readback, depth/colour parity, skill catalog and feature checker NOT RUN. The far lane is capability-dependent; no GPU/CPU speedup claimed. Probe/mirror native execution remains open. Production and automatic host coarse sampling disabled. Main unchanged and not synchronized.

Focused commands from an existing configured native build with AIVERSE_BUILD_STRATA=ON and caller-provided BUILD_DIR:

```sh
cmake --build "$BUILD_DIR" --target aiverse_strata_portable_tests aiverse_sun_vsm_renderer_casters_metal --parallel
ctest --test-dir "$BUILD_DIR" --output-on-failure -R '^(strata_portable|sun_vsm_renderer_casters_metal)$'
python3 tools/skills/catalog.py check
python3 tools/agents/check_feature.py docs/features/virtual-sun-shadow-maps.json --ready
```

For native Vulkan use `aiverse_sun_vsm_renderer_casters_vulkan` and corresponding CTest name. A skipped backend is not acceptance.

Next: compile and execute the three accumulated stages; fix real native failures before enabling any host route. Add native probe and planar mirror source isolation, then bounded GeometryScene coarse packet owner/retirement and explicit GameClient benchmark opt-in only after native gates. Preserve exact and coarse permissions and counters separately; benchmark actual indexed triangles, CPU submission/GPU timing, memory and page writes.
