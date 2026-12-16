# Compute twins • dependency verification

Tested revision 824c601eb330467d6e23df86a8da6207c5fd178b on feature/aiv20261216_tuning. docs/features/compute-gpu-twins.json now records the arm64 headless, performance and platform runs in docs/evidence/compute-twins-tuning-mac.json and docs/evidence/compute-twins-tuning-mac.log.txt. Earlier Metal checks are in docs/agent-handoffs/compute-tuning-metal.md.

The initial mixed-cache arm64 run failed in tests/render/compute_gpu_neural_fixture.h with zero GPU calls for neural.gemm across four frames. The tuning branch adds a row to engine/compute/ComputeTwinCatalog.h before neural.gemm. Recompiling engine/neural/NeuralSession.cpp against the current catalog and relinking the same fixture restored eight timed GPU calls in four frames. Rebuild consumers of the catalog when reusing archives. No test threshold, solver or profiler change was needed.

The clean recorded run used the current Metal runners and GfxMetal.mm with ARC, rebuilt neural consumer and existing arm64 Release dependencies. The CPU noise fixture and cloth tests used standalone executables without a renderer. The four cloth GPU comparisons, twin bench, general Metal suite (including the profiler regression), light bake and catalog guard passed. Timing is local to this Mac and workload. The CPU/GPU speed ratio includes readback. Historical Vulkan and GLES runs remain linked separately.

Next check strict feature coverage on the branch and finish the combined-tree target tests. No main integration. Merged quick testing requires space on the designated build volume. No other worktree or cache was removed.
