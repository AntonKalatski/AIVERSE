# MACRO Stage 15C3c3 — mixed Mesh/model occlusion and native depth gate

Branch: `feature/macro-microgeometry-20261130`.
Base: `e1fee9eb70aadbae20c231e05984baa19f0ea8c3`.
No merge to main.

## Delivered

- `MacroTileMeshShaders.h`: transactional GLSL/MSL source injection
  into the existing lit Mesh shader for native-centre, base and candidate
  tile passes. The original projection remains intact; crop clip xy
  only. Native/base metadata identifies an ordinary owner (state 1);
  candidate metadata is missing (state 0) but writes ordinary
  fixed-function depth. No Mesh is mislabeled as a MACRO candidate.
- `Renderer3D`: shares native Mesh draw-state packing through
  `bindMeshDrawState`; lazy three-phase FP32 scratch pipelines use the
  original MeshVertex/index ABI, exact source slot/range, original
  camera/light/texture state and checked RHI bind/indexed submission.
  Mixed supported rigid Model + ordinary opaque Mesh scenes can take
  the automatic opt-in path. Explicitly reject marked water, active
  flow bindings and incomplete/unsupported opaque sources. Pipeline
  resources are retained to confirmed idle shutdown.
- `GpuNativeTileTarget::sceneDepth` is mandatory and must be the actual
  full-view native scene depth attachment, distinct from the HDR colour
  and replay metadata. Validate handles, format and extent before dispatch.
  Both compute kernels sample depth at the exact native destination
  pixel, not the scratch tile. Compare to replay native-centre depth with
  four-ULP maximum float32 difference; reject invalid/nonfinite values
  and far/clear depth 1. Existing owner and coverage conditions remain
  mandatory. No depth write or CPU readback. Equal depth cannot by
  itself disambiguate coplanar owners.
- CPU oracle and tests updated for actual depth disagreement, clear,
  NaN, signed zero, four/five-ULP boundary. Recording RHI fixture asserts
  the original depth handle is bound. Native fixture prepares a real
  depth attachment and deliberately mismatched otherwise eligible
  metadata. Existing shader fixture now includes the three actual lit
  Mesh source permutations and fixed-function-depth assertions.

## Commits

- `c730e9e0bfc862cae494f23b70f239ea858bdb52`: Mesh shader injection.
- `f5c7dc68ef18ead129fc667ed126de365343ccb3`, `f9d1a9bafaaf12f8de7baf4e4e0a2d603d05efd3`:
  shared native Mesh draw-state binder and mixed-scene replay.
- `76ccc0b67de1e703b9f234a4a99277e16f30cdce`, `58fea545eb4887d0839ff64bc2e2b63410285ab2`,
  `d56778d1b0836844f7653cb54def45cdfa335f41`, `c3560553aab1bb852e9050850f2b491edf88d2c3`,
  `106b6246a41887187c146bc88c95459a206af85b`: CPU and GPU native depth guard.
- `1eb5708fd442f43723a5560358e6d4e484fd607e`, `f8f5b8e0c9581c595160ab26d22476000deece6c`,
  `da0b4c021a8336326ffef6b86d364bc473de4617`, `73b74f13f5e995619e0b3c47908d8cf4bb4d70e9`:
  updated fixtures.
- `81ddc1e458eb270d3f1d73ea7bf30fadc2c848d5`, `d318a7d6b0874242a650417e817f310e61a36773`,
  `c9400b62c740025618e4f3ac5d601b785b405b4d`: API documentation, docs and skill.

## Actual verification

Copied exact `matchesNativeTileDepth` predicate (including constant)
from repository source at `76ccc0b67de1e703b9f234a4a99277e16f30cdce`.
Verified 486 bytes, FNV-1a 2733837516 before execution.
The isolated C++20 harness used the same depth-range helper and an
independent reference stepping with `std::nextafter`, rather than the
implementation's bit arithmetic.

```sh
clang++ -std=c++20 -Wall -Wextra -Werror -O2 /tmp/macro15c3c3/depth_test.cpp -o /tmp/macro15c3c3/depth_test
/tmp/macro15c3c3/depth_test
```

PASS: 2500100 comparisons; 1000012 accepted, 1500088 rejected,
no mismatch against the independent oracle; symmetry checked. Included
100000 randomized float bit patterns, adjacent values in both
directions, independent random bits, signed zero, denormals, infinity,
NaN and clear depth. Inspected unique Mesh shader injection anchors
against actual lit MSL source. This is not a shader compile or GPU test.
Repository C++/GLSL/SPIR-V/native fixtures added or updated, NOT RUN.
Full engine build, CTest, catalog check/generate, feature audit, native
Metal/Vulkan graphics/compute execution, timing and merge gate NOT RUN.

## Next / remaining

Stage 15C3c4: genre-neutral exact custom opaque replay with immutable
terrain LOD/morph/texture snapshot. Inspection confirms the current
terrain renderer's custom opaque callback already captures selected
Lod values, morph distances, apron and all texture bindings.
Reuse those commands; never recull or choose another terrain LOD,
and do not add a depth-only proxy as a substitute for complete source
coverage and scene-linear base colour. Extend to terrain materials and
GPU ICB after the generic contract. This stage only supplies ordinary
Mesh occlusion, not MACRO detail on Mesh or terrain. Mixed-owner edges,
temporal stability, broad renderer combinations and real-device
acceptance remain pending. The experimental env flag remains opt-in.

Focused verification in a configured BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_screen_tests aiverse_macro_appearance_shaders_tests aiverse_macro_gpu_screen_tests aiverse_macro_gpu_screen_metal
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(screen|appearance_shaders|gpu_screen|gpu_screen_metal)$' --output-on-failure
python3 tools/skills/catalog.py check
```
Metal target requires AIVERSE_MACRO_GPU_TESTS=ON.
