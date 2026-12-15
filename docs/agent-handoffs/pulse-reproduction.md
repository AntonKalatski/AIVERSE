# PULSE 5.0.0 • route checks and match reproduction

2026-12-15. Branch codex/pulse-repro-420 was named before the target
changed to 5.0.0. Base cfd89a69d9. Stage 60648e8cd0d8c91464e760722467e97426c68e30.

- apps/client/{main.cpp,GameClient.h,GameClientMatch.cpp} accept a local
  --pulse-replay alongside --map and a PULSE capture. Existing MatchFiles,
  installed map matching, Replay::playableHere and simulation playback own
  admission. Float gameplay recordings require compatible build IDs.
- tools/pulse/{survey,regression,reproduce}.py retain compact measured frame
  intervals and flag isolated or repeated over-budget spikes above p95.
  A candidate repeat must be independent and must hit the same frame.
  Legacy surveys only compare peaks. The CLI starts only explicitly trusted
  clients and optionally uses --replay with an explicitly trusted match.
  A discovery flight or --survey plus sibling lane files supplies the camera.
  Four repeat runs check pose, tick, events, quality and available identities.
  ABBA pair directions must agree beyond control variation and the larger of
  1 ms and 10 percent for a directional result. This evidence is descriptive.
  Camera-only replay does not verify simulation equivalence or visual quality.
- tests/pulse/{test_survey,test_regression,test_reproduce}.py cover the new
  CLI, synthetic process boundaries, recurrence, mismatch and old reports.
  GPU-TWIN exemption applies to offline diagnosis, process launch and file I/O.

Ran python3 -B on tests/pulse/test_{analysis,experiment,survey,regression,reproduce}.py
individually from a build-volume scratch directory. 17 + 8 + 3 + 5 + 4 passed.
git diff --cached --check passed. On the prior standalone client, ran
tools/pulse/reproduce.py against skirmish with --bounds 9 9 44 40 --rows 1
--duration 90 --fps 240 --device mac-metal. Tight diagnostic budget 4.167 ms.
Frame 64 at tick 11 took 9.089 ms, replay 7.832 / 8.536 / 8.107 / 8.318 ms.
All 90 camera poses and recorded events matched. This checks camera mode only.
Next, integrator to build and exercise --pulse-replay, include analyzer identity
fields and checksum mismatch marker, and run merged-tree gates. No push.
