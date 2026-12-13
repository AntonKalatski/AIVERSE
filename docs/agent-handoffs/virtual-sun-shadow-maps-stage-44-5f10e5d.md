# Stage 44.5f10e5d — Explicit bounded GeometryScene coarse resident owner

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `f89b7e17fe83a932fd110c8f1a06fbdff1b1a738`.
Implementation: `5536806dc82c10629c7aad747de2cf3f147e06fa`.

- `engine/render/GeometryScene.h/.cpp`: per-call `SunVsmResidentSelection` ExactOnly (default), PreferCoarseConventional, PreferCoarseDirectional. Coarse preference requires a finite camera error in (0, 64] pixels. Independently validate a reduced current immutable coarse receipt; on refusal try exact, then original once. Adopt into the existing bounded ResidentViewPacketPool before exposing pointers. Preserve explicit CPU detachment, renderer cache invalidation, completed-fence collection and scene reload/shutdown gates. No second GPU pool or automatic GameClient/LENS enablement.
- Last-call `sunVsmResidentReplayStats()` reports coarse/exact admissions, original fallback, attempted coarse refusals and original/selected receipt triangles. Receipt counts are not actual submitted GPU triangles.
- `tests/render/sun_vsm_renderer_casters_gpu.cpp`: invalid thresholds reject before ticket changes, default exact owner counts unchanged, fourth borrowed camera exercises explicit coarse preference, fallback accounting, early detach refusal when packets exist, atlas preservation and final completed-fence drain. The generated asset may have no certified reduced cut; the test does not guarantee coarse owner admission.
- STRATA contract, skill, VSM manifest and roadmap updated.

Verification: source anchors and GitHub diff inspected, JSON parsed, expected-ref non-force update. C++ compilation, CTest, Metal/Vulkan, actual probe/mirror or owner acceptance, skill catalog and feature checker NOT RUN. No performance measurement. Main unchanged and not synchronized.

Next: construct a deterministically reducible resident GeometryScene fixture, validate actual coarse owner draws and pool exhaustion/refusal on native devices. Compile and run accumulated stages before any GameClient/LENS production integration. Keep exact default and expose only a separately gated benchmark after native acceptance.

Focused commands from a configured native build with AIVERSE_BUILD_STRATA=ON and caller-provided BUILD_DIR:

```sh
cmake --build "$BUILD_DIR" --target aiverse_strata_portable_tests aiverse_sun_vsm_renderer_casters_metal --parallel
ctest --test-dir "$BUILD_DIR" --output-on-failure -R '^(strata_portable|sun_vsm_renderer_casters_metal)$'
python3 tools/skills/catalog.py check
python3 tools/agents/check_feature.py docs/features/virtual-sun-shadow-maps.json --ready
```

For native Vulkan use the corresponding `_vulkan` target and CTest name. A skipped backend is not acceptance.
