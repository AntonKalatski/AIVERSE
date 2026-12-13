# MACRO Stage 15A — exact screen-sample coverage resolve

Branch: `feature/macro-microgeometry-20261130`.
Base: `871d9f5e64d09645193beee1e77f3b6658d14253` (Stage 14b).
Implementation, tests, docs and manifest through `b481811b61dca3bd5c0175eddb400c48e0e8ebee`.
Concurrent work in the branch was reconciled in place, no force push.

## Delivered
- MacroScreenResolve.h: exact pixel-major 1/4/16-sample groups using the
  existing ScreenGrid, screenPixelSampleId and resolveScreenPixelAt.
  Reject coarse stride grids. 80-byte sample ABI includes source/candidate
  scene-linear colour/depth, owner tokens, separate global sample IDs,
  readiness and source eligibility. Wrong source site or missing base
  invalidates the entire pixel. Wrong candidate site, owner, eligibility,
  depth or colour falls back to that exact base lane.
- ScreenResolvedPixel: 48-byte output, linear equal-area colour average,
  exact selection/geometry masks, geometry/MACRO coverage, selected depth
  range, independent uniform depth and owner diagnostics. Keep original
  records and selected mask for per-sample depth. No averaged mixed depth
  and no authority to write an unrelated single-sample depth attachment.
- MacroScreenResolveShaders.h: equivalent Metal/Vulkan compute kernels,
  including exact uint32 site verification from viewport width and pixel ID.
- MacroGpuScreen.h/.cpp: existing GpuScreenEvaluator owns the optional
  resolve pipeline under the same RenderDeviceLifetime lease and budget;
  validates range, full groups, sample cap, nonaliasing borrowed buffers,
  capacities and submission fence. Charge attempted sample work, no
  persistent point cloud, allocation or readback. 16-byte resolve params.
- tests/render/macro_screen.cpp, macro_gpu_screen.cpp, macro_gpu_screen_native.cpp:
  CPU fixtures, recording RHI budget/lifetime and optional native compute
  parity at all rates, wrong owner/site, ineligible/background, incomplete
  base, HDR colour, mixed depth and maximum global site ID.
- Roadmap, manifest, docs/macro.md and registered aiverse-macro skill updated.

Key commits:
- `5c9f2047d7a00d94b008282914819d0d152a04e8`, `dedefa68facf8278abc4ae1ca7ab0fe0f2636abd`: plan and manifest.
- `901d8ca903c2040e4e56f714b6555ca501ef2c97`, `faf62603e0be842fe98e37e91f64cea0b9e0d1b6`: existing screen compute owner and resolve dispatch.
- `caa1f60541b47ffc6e8938392d6bfcf3fd55d70f`, `8ec30f3971e3cda6e8be9b980531d7294477e3d2`, `fb08915580add76625951a94351dbee99bb3d8d1`, `91f44a25dc4320b70cdb5d80576991d42fb45bb9`: checked sample ABI and GPU site validation.
- `327b70154827e02ffb972a2d4fb0327a301cc41c`, `3b0ba9b8046320f8e3367853d624b6891733b160`: checked CPU and optional native fixtures.
- `d7205c3d7aa2809fbf941fe9e88cec3cc188b4db`, `9a754c958530ddd625c0fdc6fa1002376b89e3c2`, `b481811b61dca3bd5c0175eddb400c48e0e8ebee`: docs, skill and evidence.

## Actual verification
At `3b0ba9b8046320f8e3367853d624b6891733b160`, exact extracted C++
resolve core (5120 bytes, FNV-1a 1259839004) and GLSL compute source
(2981 bytes, FNV-1a 4280867411) matched repository source.

- Temporary isolated harness: clang++ -std=c++20 -Wall -Wextra -Werror -O2
  verify.cpp -o verify; ./verify. PASS: exhaustive 65,554 coverage masks,
  1,048,642 lanes, exact colour/selected-depth range and transactional
  incomplete base checks. Only the extracted core was compiled, not the
  full engine or ScreenGrid wrapper.
- Temporary Python ctypes EGL surfaceless compute harness on Mesa 25.0.7-2
  llvmpipe GL 4.5 (LLVM 19.1.7): GLSL compiled/linked, dispatched and read
  back. Binding-only adaptation removed Vulkan set qualifiers and mapped
  push constants to a std140 UBO; resolve logic unchanged. PASS 268 pixel
  groups: 67 each at 13x7 1x1, 2x2, 4x4, and 16384x16384 4x4 tail,
  including global site ID 4294967295. Exact masks and reference colours/
  depth ranges matched, including rejected wrong sites and incomplete groups.
  This is software OpenGL execution, NOT native Metal/Vulkan RHI parity.
- Independent second isolated harness at the same stamped ABI commit:
  the exact full resolve header excerpt (6874 bytes, FNV-1a 4188089387)
  compiled with clang++ C++20, -Wall -Wextra -Werror -O2, with a minimal
  isolated grid-location stub. PASS 12288 deterministic pixel groups
  (4096 each for 1/4/16 lanes), 9424 malformed or incomplete groups
  rejected transactionally. All expected masks, depth ranges and linear
  colours matched. The corresponding adapted GLSL compute kernel
  executed on Mesa llvmpipe GL 4.5: all 12288 output records matched the
  48-byte CPU outputs byte-for-byte; an excess workgroup left output
  guard bytes unchanged. Recorded in manifest commit
  8a00c89515856da002baaff3659fe21d6b54db74. These checks are isolated,
  not full engine or native Metal/Vulkan verification.
- Full checkout unavailable: git ls-remote failed DNS for github.com.
  Full repository C++/CTest, native Metal/Vulkan, catalog check, feature
  audit, integrated scene captures and measured performance NOT RUN.
  Main synchronization/merged-tree gate could not be verified here;
  no main merge or release publishing. No synthetic screenshots.

Focused verification in a compatible configured BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_screen_tests aiverse_macro_gpu_screen_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(screen|gpu_screen)$' --output-on-failure
python3 tools/skills/catalog.py check
```
For the optional native target configure with AIVERSE_MACRO_GPU_TESTS=ON;
build aiverse_macro_gpu_screen_metal and run macro_gpu_screen_metal on Mac.

## Remaining / next
Stage 15B: wire the live Renderer3D/STRATA frontmost sample producer and
same-ray composite hit evaluation into bounded transient tiles, then
integrate render-target colour/depth consumption with the existing scene
owner. Current resolve consumes externally supplied already shaded and
exactly covered records. It does NOT generate visibility, evaluate the
analytic grain rays, enable live multisampling or change scene attachments.
The host must guarantee view/frame generation and same-ray provenance.
Temporal history belongs to the existing PRISMA path; no separate TAA.
No claim of silhouette/auxiliary pass parity or eliminated camera flicker.
Keep resource ownership, stable grain IDs and per-sample occlusion intact.
