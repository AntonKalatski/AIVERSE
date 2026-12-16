# LIQUA F22 · native GPU execution

Plan on `claude/project-thread-tf8bqe` at
`8a962b6f337e3c7699853ba0c7032e1040155e2e`, including main
`cec3f65ba5` and F21. Existing Linux jobs compile the GPU test runners
but exclude their GPU labels. Add a narrow opt-in filter to the native
runners, reuse the four LIQUA fixtures and require all results on each
requested backend. Verify unsupported, partial and failing cases.
No change to the CI workflow, shader code, simulation or game runtime.
All four roadmap items remain in progress. Native Linux parity is pending
until the Linux runners execute on the selected backend.

## Implementation and verification

Plan `57afcb3a4d385f0c23dd00a2679741f9d7f601de`.
Code and numeric device evidence `959042f178e95fa66ff28813e7d86e1dd4d3d7b6`.

`tests/render/compute_gpu_fixture.h` and `compute_gpu_liqua_fixture.h`
reuse the normal fixture order. The Vulkan, GLES and Metal entry points
in the same directory accept `--liqua-5`. Require four storage buffers
before the focused path. The default suite still permits partial device
support. No shader, game runtime, CI or CTest selection change.
See `docs/liqua.md` for setup and commands.

`tools/compute/check_liqua_gpu.py` requires both Vulkan and surfaceless
GLES by default, or Metal with an explicit option. Seven tests in
`tests/fluid/liqua_gpu_runner_test.py` passed, including unavailable
backends, nonzero exits, missing rows, repeated fixtures, error limits
and replay of the three device measurements. Invalid native option
rejected with exit 2. `docs/evidence/liqua-gpu-f22.json` records tests,
the repeated Metal run and compute catalog check on the code commit.

`docs/evidence/liqua-gpu-f22-device.json` stores only the numeric
fixture results, backend, binary digests and exit codes. Galaxy A05s
ran the two native arm64 executables offscreen without an APK. NDK
API 26, -O2 -DNDEBUG, linked to the existing matching glslang and
SPIRV-Tools libraries. Only the two temporary executables were staged,
checked by SHA-256 and removed. The Metal runner used its existing
backend object with unchanged sources. All three returned zero.

- All backends matched both 385-element flood masks. This validates
  classification, not the complete hydrology of a game map.
- D3Q19 and smoke matched exactly for 24 fixed steps. Maximum float
  error 2.48455e-7 across all three backends.
- Both Android backends matched all mesh indices and 184 active edges,
  maximum combined error 1.36054e-6. Metal measured 5.62095e-6.
- FLIP and APIC matched all 12 fixed steps on 288 particles. Float
  maxima on Android were 5.56201e-7 and 5.81212e-7 respectively.
  On Metal they were 3.79945e-7 and 5.66253e-7.

Scope is the four LIQUA 5.0 compute fixtures. Linux host execution,
other twin families, full Mac, CI, user-facing frames and publication
were outside this stage. Next measure production-scale lattice and
FLIP/APIC budgets, compare particle counts with PBF, add NEREID port
authoring and whole-map tests, then integrate the mesh with the view
and verify all rendering passes. All four items remain in progress.
