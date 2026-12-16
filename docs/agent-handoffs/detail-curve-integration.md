# Diagnostics registry and final checks

Branch feature/aiv20261216_tuning at 378a449ca6116a0e468c4319dd774cbdfba92efe.
The previous stage and captures are described in detail-curve-mac.md and
docs/handoff/studio-html5/difficulty-pulse-5.md.

Registered AIVERSE_MODEL_LOD in tools/flags/runtime_flags.json and regenerated
docs/runtime-flags.md. Updated docs/pulse.md and docs/ru/pulse.md. The first
compute catalog check found an unregistered exemption in ModelLodOverride.h.
Added diagnostics.pulse_model_tier to engine/compute/ComputeTwinCatalog.h and
recorded compatibility in docs/features/compute-profiler.json. Parsing a
host setting adds no compute kernel or new profiler operation.

Exact clean-revision command and log in docs/evidence/detail-curve-integration.json
and its companion log. BUILD_ROOT points at the focused Mac binaries.
AIVERSE_TEST_MCP and AIVERSE_TEST_RECORDER select the rebuilt executables.
The repeated suite passed including all six native PULSE executables, registry
and capture pipeline, balance fitter, Workspace, Studio logic, layers, flags,
compute profile and policy, twin catalog, skills and site validation. The
registry lists 384 runtime flags and 205 compute entries. The profiler's
pre-existing unfinished delivery checks remain owned by that feature.

The strict audit before the catalog registration reported 208 existing
roadmap records marked done with pending checks and two duplicate mappings.
No unrelated statuses were edited. The full Mac quick build remains outstanding.
A compatible full tree for this checkout was unavailable and the designated
volume had about 1.7 GiB free. Other agents' build trees were left intact.
Before main, recheck the registry, run the merged-tree Mac quick suite and
complete publication from the squash as described in the previous handoff.
