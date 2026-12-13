# Stage 44.5f10e5e — Deterministic coarse owner and bounded pool backpressure

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `9218c06f3dfad5cb6b90a52f9d569e090adf0a56`.
Implementation: `0061bc82560b102aea6ed56a70a082e138a89af6`.

- `engine/render/StrataPortableRender.h`, `engine/render/GeometryScene.h/.cpp`: expose existing packet capacity; explicit diagnostic lower limit before pool creation, rejects zero/out-of-range or live pool replacement. Existing default max 128 unchanged. Per-instance coarse refusal counter now includes full pool, absent sidecar, unsupported path and original-only fallback. Separate packet-capacity exhaustion count (not logical-record budget). No replacement pool, new GPU allocation or automatic host route.
- `tests/render/sun_vsm_renderer_casters_gpu.cpp`: deterministic synthetic single-primitive planar four-to-two chart with known shared boundary, encoded and decoded through the real cooked archive and owner staging/pre-upload proof. Two visible instances, capacity one: one coarse directional receipt/draw, one original fallback, original shadow triangle count and no atlas writes. Early detach and pool-limit mutation refused. Another borrowed camera before the covering fence must fall back twice; after explicit detach and GPU completion the same capacity admits a new coarse ticket. Repeat across two submission rounds. Synthetic archive seam flags apply only to this fixture, not a new production certification route.
- Updated STRATA contract, skill, VSM manifest and roadmap.

Verification: GitHub source/API anchors and changed diff reviewed; modified JSON parsed; non-force expected-ref update succeeded. Compilation, CTest, Metal/Vulkan, actual cooked fixture admission/draw, backpressure and lifetime acceptance, skill catalog and feature gate NOT RUN. No measured performance; no production enablement. Main unchanged and not synchronized.

Next: compile and run accumulated native acceptance, fix any observed failures. Then expose a separate GameClient/LENS coarse benchmark opt-in using this bounded owner only after native verification; exact remains default. Benchmark actual CPU/GPU time, memory, drawn triangles and VSM page writes; do not infer speedup from receipt counts.

Focused commands from a configured native build with AIVERSE_BUILD_STRATA=ON and caller-provided BUILD_DIR:

```sh
cmake --build "$BUILD_DIR" --target aiverse_strata_portable_tests aiverse_sun_vsm_renderer_casters_metal --parallel
ctest --test-dir "$BUILD_DIR" --output-on-failure -R '^(strata_portable|sun_vsm_renderer_casters_metal)$'
python3 tools/skills/catalog.py check
python3 tools/agents/check_feature.py docs/features/virtual-sun-shadow-maps.json --ready
```

On a configured Vulkan build use the corresponding `_vulkan` target and CTest name. A skipped backend is not acceptance.
