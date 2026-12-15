# PULSE 5.0.0 • device reference and CI repeat

2026-12-15. Branch codex/pulse-repro-420. Stage 23873bfc07597915fb212e08ce56ee73eeb7038d
follows the 5.0.0 playback work in 60648e8cd0d8c91464e760722467e97426c68e30.

- tools/pulse/{baseline,regression,survey}.py and tests/pulse/test_baseline.py.
  Run baseline.py on two independent, compatible survey.json files with
  their sibling lane captures. Status review provides SHA-256 values in
  argument order. The first is the reference and the second is a control.
  Both must be stable under the default thresholds in either direction.
  After explicit human approval, --approve with both reviewed hashes and
  --out pointing to a fresh directory installs survey.json, repeat.json
  and approval.json last. No replacement option. The receipt binds exact
  bytes and relies on a trusted local operator and runner filesystem.
  GPU-TWIN exemption covers offline validation and diagnostic file I/O.
- .github/workflows/perf-regress.yml runs two candidate surveys and uses
  baseline.py --verify with --candidate and --repeat. Both runner and
  PULSE opt-ins remain necessary. The extra dispatch target is restricted
  to codex/pulse-5-investigations. No automatic baseline updates.

Ran python3 -B for tests/pulse/test_{analysis,experiment,survey,regression,reproduce,baseline}.py
individually from a build-volume scratch directory. Initial baseline test failed
because it expected an OS exception on a missing receipt, which the reader
rejects as a validation error. Corrected the assertion and added a capture
replacement check. Final 17 + 8 + 3 + 5 + 4 + 6 passed. Ruby YAML.load_file
and bash -n on the PULSE job script passed. git diff --cached --check passed.
All approval tests used disposable synthetic files. No device baseline was
installed. No remote workflow or push. Next, integrator to combine the
changes, register test_baseline.py and verify the merged tree.
