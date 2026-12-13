# Studio preview sessions — Stage 2b planet and primitive preparation (partial)

Base 0f8d68c8, branch feature/studio-preview-sessions.

- Extracted shared planet preparation from framePlanet: selects authored body, builds/upload surface, synchronizes document models and authored ARBOR prototypes. Independent strict preload now uses it, waiting for existing model/prototype streaming and GPU retirement under the existing deadline. Main Scene continues using the same preparation and drawing logic. Strict path rejects invalid surface, invalid/missing/truncated authored forest placements, rejected prototypes and missing resident prototype textures. Actual forest texture reads participate in asset generation checks. This is the existing coarse authored planet presentation, not a runtime planet simulation or full fidelity proof.
- Independent strict built-in cube/sphere are actual Models in the model instance list (not the fallback combined lighting proxy mesh). Shared per-instance material overrides, material library, texture loader and GPU texture audit now serve primitives as well as file-backed models. Ordinary interactive Scene retains its existing primitive/proxy behavior. The strict planet primitive uses the body tangent frame and local ground anchor; visual parity has not been measured.
- Renderer uses a combined pending predicate before capture; rejected resources do not produce successful pixel delivery.
- No native compilation, GPU test, or linked integration test executed for this change. Need real two-context fixtures for flat primitives, planet surface and authored forest, missing texture, deadline and close-in-flight; full coverage of terrain/caverns, sky, baked lighting and imported materials is still open. No main merge or Hospital pin change.

## Native acceptance fixture

Implementation: [c0f582c6](https://github.com/chromealex/AIVERSE/commit/c0f582c6b430f050be5aa4fef9721460a897faf0).

Added `studio_preview_gpu` (macOS Metal and Linux Vulkan Studio builds) using production StudioPreviewRenderer and StudioScene, two independent offscreen devices, a textured cube and unlit sphere, owner-scoped output and backpressure, stale camera and close-after-service checks, a planet surface, missing texture failure, and an authored-camera/map sentinel. It also links and exercises MapDoc::loadPreview with a real heightfield sidecar and a missing-sidecar case. Saves three PNGs if the test completes. Close-after-service logs whether an outstanding ticket was observed; it does not prove asynchronous GPU in-flight cancellation on every device. Forest GPU fixture and full StudioHost integration still pending.

Run on a configured Studio build directory (on Mac use BUILD_VOLUME):

```sh
cmake --build "$BUILD" --target aiverse_studio_preview_gpu_tests --parallel 4
ctest --test-dir "$BUILD" -R '^studio_preview_gpu$' --output-on-failure
```

This test has NOT been compiled or run in the current agent environment. No GPU capture, timing, memory measurement or PASS evidence claimed.
