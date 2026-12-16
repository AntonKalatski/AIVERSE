# PULSE 5.0.0 • isolated GL survey and replay controls

2026-12-15. Branch codex/pulse-repro-420. Stage 5b7e3827d7f3c0cb85c93582de1c855d402a940f.

- tools/pulse/{survey,reproduce,regression,baseline}.py and the corresponding
  tests/pulse/test_{survey,reproduce,regression,baseline}.py.
- --isolated-gl explicitly selects --gfx gl and AIVERSE_PULSE_GPU=isolated
  for a dedicated Linux or Windows run. Default launches retain the selected
  renderer with AIVERSE_PULSE_GPU=1. The requested gpuMode is distinct from
  measured gpuSamples. Existing surveys without the mode use the old default.
  Mixed modes fail on repeat, reproduction and reference preparation.
- An explicit --replay pins AIVERSE_PULSE_REPLAY_SHA256 to the trusted file
  digest for every child. This uses the native guard in 40e9873107.
  GPU-TWIN exemption applies to offline process control and file checks.

Ran python3 -B individually on tests/pulse/test_{analysis,experiment,survey,
regression,reproduce,baseline}.py in a separate build-volume scratch directory.
17 + 8 + 4 + 6 + 5 + 7 passed. Ruby YAML.load_file and bash -n on the
workflow job passed. git diff --cached --check passed. Synthetic launchers
covered command line and platform checks. No GL hardware timing was measured
here. Next, integrator to combine with native backend support, verify the
standalone client and exercise a GL-capable environment when available.
No push or remote workflow.
