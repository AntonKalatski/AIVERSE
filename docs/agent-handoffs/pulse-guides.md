# PULSE 5.0.0 • English and Russian investigation guides

2026-12-15. Branch codex/pulse-repro-420. Documentation stage
80fcadf7b358fd3bca97af1b15c663d3bb320984. Implementation references
checked against codex/pulse-5-investigations at 4360a0e6402c.

docs/pulse.md and docs/ru/pulse.md cover local diagnosis, source probes,
host and GPU measurement boundaries, native recovery, Studio map selection,
camera and match reproduction, ABBA comparisons, eight read-only MCP
operations, approval of paired references, repeat overhead checks and CI.

Checked 13 relative links per guide against the integration tree and found
matching sets of inline identifiers and 15 identical code examples. Ran
bash -n on every shell example, checked 20 Python invocation flag sets
against the integration scripts' --help, and compared the eight MCP names
with apps/editor/core/PulseOps.h. Compiled and ran the recorder example in
a separate scratch directory on the build volume. All passed, including
git diff --cached --check. No real client, remote workflow, baseline approval
or publication in this documentation stage. Next, integrator to combine
the guides and runtime changes and recheck any later CLI changes.
