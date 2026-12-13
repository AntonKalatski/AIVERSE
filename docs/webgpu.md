# WebGPU on the web (4.1.0, in progress)

Feature `webgpu-web` (manifest `docs/features/webgpu-web.json`, roadmap `render/webgpu-web`).
The web build gets a fifth RHI backend, `GfxWebGPU`, chosen at startup; browsers without WebGPU
stay on the existing WebGL2 (GLES3) backend. GPU twins (compute) run in the browser for the first time.

## Design

- **One wasm, two backends.** `platform/web/shell.html` probes `navigator.gpu.requestAdapter()` before
  the engine starts, because a canvas can hold only one context type. Adapter found: `Backend::WebGPU`;
  otherwise WebGL2 as today. Forced choice: `?gfx=webgl2|webgpu` and `game.json` `"graphics"`.
  Device creation failure or `device.lost` before the first frame restarts on a fresh canvas with WebGL2.
- **Backend over emdawnwebgpu** (Emscripten port `--use-port=emdawnwebgpu`, C API `webgpu.h`), code in
  `engine/gfx/webgpu/`. Modelled on the Vulkan backend: immutable pipelines, explicit passes, per-draw
  uniforms in a ring buffer with dynamic offsets, GPU readback only through `mapAsync`
  (`readBufferAsync`/`readTextureAsync`; synchronous `readBuffer` returns false in the browser).
- **Shaders are translated offline, never by hand and never in the wasm.** The same GLSL bodies go
  GLSL -> `translateGlsl` (Vulkan GLSL 4.50) -> glslang SPIR-V -> Tint -> WGSL on the host. Results are
  packed into `index.data`, keyed by the hash of the final GLSL. glslang + SPIRV-Tools are ~7 MB and Tint
  ~8 MB of native code, so neither ships in the browser.
- **Not in core WebGPU:** bindless texture tables, multi-draw indirect / ICB, ray queries,
  `buffer_reference`. Those passes keep their existing GLES/WebGL2 fallback paths on WebGPU.

## Shader translation tools (stage W0)

| Path | What it does |
| --- | --- |
| `engine/gfx/vulkan/VkShaderCompiler.cpp` | `AIVERSE_SHADER_CORPUS_DIR=<dir>`: a native Vulkan run writes every final GLSL program and its SPIR-V (`<fnv>.<vert|frag|comp|rq>.{glsl,spv}`). Off unless set. Set `AIVERSE_VK_SPV_DIR` to a scratch folder as well so the on-disk program cache does not hide programs. |
| `tools/webgpu/glsl_webgpu_spv.cpp` (`aiverse_glsl_webgpu_spv`) | Host tool: final GLSL -> SPIR-V prepared for Tint. Adds a prelude and textual rewrites only (below). |
| `tools/webgpu/wgsl_corpus.py` | Runs the tool and `tint --format wgsl` over a corpus, writes `<out>/*.wgsl` and `report.json`. |
| `tools/webgpu/validate_wgsl.mjs` | Compiles every WGSL module in headless Chromium on WebGPU (`createShaderModule`, plus a compute pipeline with `layout: 'auto'` on a device with the adapter's maximum limits). |
| `tests/webgpu/check_webgpu_prepare.py` (CTest `webgpu_glsl_prepare`) | CPU-only contract: the prepared SPIR-V of a fixture holds no instruction Tint rejects. |

WebGPU preparation (`tools/webgpu/glsl_webgpu_spv.cpp`), applied to every body without editing it:

| Construct | Why | Rewrite |
| --- | --- | --- |
| `isnan`, `isinf` | WGSL cannot represent NaN/Inf; Tint rejects `OpIsNan`/`OpIsInf` | bit tests on `floatBitsToUint` |
| `imulExtended`, `umulExtended`, `uaddCarry`, `usubBorrow` | no extended-arithmetic instructions in WGSL (used by `GpuInt64.h`) | 16-bit split / compare-based carry |
| `memoryBarrier*()`, `groupMemoryBarrier()` | WGSL has no standalone memory barrier | no-op; `barrier()` keeps workgroup/storage barrier semantics |
| `writeonly` storage buffer blocks | WGSL storage buffers are `read` or `read_write` | qualifier dropped (images keep `writeonly`) |
| `layout(push_constant) uniform` | no push constants in core WebGPU | std430 read-only storage buffer, `@group(3) @binding(0)` (same member offsets) |
| `uintBitsToFloat(0x7f800000u)` (+Inf) | WGSL constants must be finite | `3.402823466e38` |

Tint flags: `--allow-non-uniform-derivatives true` (WGSL uniformity analysis rejects implicit-derivative
sampling inside non-uniform branches; the directive keeps GLSL behaviour) and `--sampler-mapping 0,N:1,N`
(combined `sampler2D texN` becomes a texture at `@group(0) @binding(N)` and a sampler at `@group(1) @binding(N)`).

### W0 result (2026-12-13, main f4b9c000 + this branch)

Corpus: 590 programs recorded on Mesa lavapipe from the 35 `*_vulkan` CTests plus the Linux client on
map 0 (`AIVERSE_GFX=vulkan`, Xvfb): 152 vertex, 231 fragment, 202 compute, 5 ray-query.

| Step | Passed |
| --- | --- |
| Tint, after preparation (ray-query excluded) | 583 / 585 (99.7 %) |
| Chromium WebGPU: WGSL module validation (`createShaderModule`) | 583 / 583 |
| Chromium WebGPU on SwiftShader: compute pipeline creation as well | 573 / 583 |

The 10 compute kernels without a pipeline verdict are the largest ones (1.6k–6.6k WGSL lines): their WGSL
validates, but SwiftShader's code generator runs out of time or memory in the container. They are checked
on a hardware adapter in W4.

Remaining failures: 1 bindless texture table (`SPV_EXT_descriptor_indexing`) and 1 `buffer_reference`
compute shader — both keep their non-bindless fallback on the web; the 5 ray-query programs are out of
scope (no ray queries in WebGPU). Graphics shaders: 383 / 383.

Reproduce (cloud container, no GPU):

```sh
# 1. corpus from a native Vulkan build on lavapipe
export AIVERSE_SHADER_CORPUS_DIR=$CORPUS AIVERSE_VK_SPV_DIR=$SCRATCH VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json
ctest -R vulkan -j3
# 2. translate (Tint built from the Dawn repository, host only)
python3 tools/webgpu/wgsl_corpus.py --corpus $CORPUS --out $OUT --tint $TINT --glsl-tool $BUILD/aiverse_glsl_webgpu_spv
# 3. browser verdict
node tools/webgpu/validate_wgsl.mjs --dir $OUT --timeout 360
```

Headless Chromium exposes WebGPU on SwiftShader with `--headless=new --enable-unsafe-webgpu
--ignore-gpu-blocklist --enable-features=Vulkan,WebGPU` when the page is served from localhost.
Adapter limits there: 10 storage buffers, 16 sampled textures, 4 storage textures per stage,
`timestamp-query` and `subgroups` available.

## Stages

W0 translator spike (done) · W1 skeleton + fallback · W2 drawing · W3 WGSL pack · W4 compute and twins in
the browser · W5 GPU timers, WebGPU by default, device checks · W6 compute GI / shadows / GPU culling ·
W7 Studio, MCP, skill, devlog.
