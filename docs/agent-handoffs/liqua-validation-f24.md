# LIQUA F24 · larger validation fixtures

2026-12-16 on claude/project-thread-tf8bqe at
8c65997890e8c9c3befd3c9319ea7eb19f7d4fb1, including main 25a0faacfc.
The existing liqua-flip-apic, liqua-lattice-boltzmann and liqua-shallow-water
roadmap entries remain in progress. Extend their existing test executables
in tests/fluid with an equal-volume PBF/FLIP/APIC comparison, a large D3Q19
smoke grid and the NEREID full 16384-cell routing budget. Verify volume
and numerical invariants separately from host timings. No new solver,
authoring API, persistence or CI changes. F23 browser evidence covers the
existing small compute fixtures only. Larger cases pending.

## F24 results · 2026-12-16

Plan a8776d7a066d6641b69c1ed3b62c0e3575f835a0.
Test changes 7ef5921dcef1a92f1fcd98ba4f66b9ec0c98748a.
See docs/evidence/liqua-validation-f24.json and its .log.txt for commands
and results. Use the existing Mac build under $L/mac and scratch space $B.
The ten selected Debug CTests passed without skips, including gamecore,
the real scene snapshot and native Metal. Seven GPU runner regressions,
the Compute catalog, skills catalog and layer checks passed.

For timings, the three test translation units used Clang -O2 -DNDEBUG
-fno-fast-math linked to the Debug engine archive. The hot solvers are
inline. These short runs include host load. No wall-time assertions.

- tests/fluid/liqua_flip_test.cpp keeps a 0.125 m kernel and 0.244140625 m³
  initial volume. One warm-up and 12 timed steps. PBF used 1000 particles,
  FLIP and APIC 512 each at a coarser spacing. Fixed means were 3.7513,
  0.0671, 0.3154 ms/step respectively. FloatReal means were 1.3827,
  0.0257, 0.0957. All particles stayed in bounds. Front positions differ
  (about 0.673, 0.648 and 0.644 m). This comparison cannot establish
  equal accuracy. ECS migration, continuation, rollback and retry passed.
- tests/fluid/liqua_lattice_test.cpp checks a sealed 32 × 16 × 16 D3Q19
  box. One warm-up and eight timed steps. Fixed and FloatReal averaged
  6.6800 and 3.2131 ms/step. Live and scratch payload total 2654208 bytes,
  excluding allocator overhead. No tracer crossed the wall. Mass and tracer
  tolerance zero for Fixed and 1e-8 for FloatReal. Save and rollback passed.
- tests/fluid/liqua_nereid_test.cpp exercises 128 × 128 cells. A short
  classification mask triggered CPU fallback. Seven particles entered the
  ledger, including fractional carry. The closed barrier stopped routing.
  Eight reopened steps moved 2304 column cm at 0.8423 ms/step with exact
  total volume. The smaller exchange still passed return, save and replay.

Metal ran the smaller device fixtures. Fixed FLIP, APIC and D3Q19 passed
bit for bit. Both numeric modes matched 385 flood classifications exactly.
The flood device kernel classifies particles. NEREID owns CPU routing.
Mesh topology matched at all 184 edges. The separate Chrome WebGPU run
in docs/evidence/liqua-mesh-f23-compute.json covers these kernels on Metal.
No new GPU timing claim for the larger CPU workloads. No change to native
interfaces, Studio, MCP, saves or the common WGSL pack. No phone, Linux
device, full Mac, CI, merge to main or publication in this stage.

Next retain the bounded mesh preview evidence in the mesh handoff.
Authored NEREID ports, production GPU scale and final merged-tree gates
remain open. Keep all four roadmap entries in progress.

## Local gate at 464843137854db7b21a0418d9ca6657bb2b7ec67

F24 report commit 6316937d93e0ec38bd93a6bf1db276320111ad31.
Frame report and four PNGs in 464843137854db7b21a0418d9ca6657bb2b7ec67.
Both are local to claude/project-thread-tf8bqe. Main sync
14cdcd33557ad1c698a8ea1954c4630c9b7603a1 contains origin/main
25a0faacfc5449aeab361aedf61a7bbc0989a699. No integration branch edits.

- git diff --check origin/main...HEAD and the added-line privacy scan
  passed. The PNGs contain only image and pixel density chunks.
- python3 tools/skills/audit.py --strict passed without warnings.
- python3 tools/agents/audit_compliance.py --base origin/main --allow-partial
  passed for four manifests.
- python3 tools/agents/check_feature.py docs/features/liqua-flip-apic.json
  docs/features/liqua-lattice-boltzmann.json --ready passed for both.
- Running --ready over the four manifests gave nine open checks. Both
  liqua-shallow-water and liqua-mesh-surface still have MCP, Studio,
  inspector and graph work. The mesh also lacks publication.
- Strict branch compliance against origin/main reported 23 diagnostics,
  including repeated readiness checks and two dependency blockers. The
  remaining three concern older API ownership. The six LIQUA catalog
  entries in engine/compute/ComputeTwinCatalog.h need compute-profiler
  coverage. engine/fluid/Liqua.h and engine/fluid/LiquaEcs.h need
  liqua-fluids coverage. These changes already existed at the supplied
  F22 revision d4d3580da5360dd9aade40b4afbfcc9f21044153. The F23/F24
  diff adds no catalog rows or solver header changes beyond the main sync.
  Reconcile the two broader manifests with their owners on the combined
  tree. Do not copy the focused test verdict to the whole profiler or
  the base fluid feature. The final merged Mac gate remains mandatory.
