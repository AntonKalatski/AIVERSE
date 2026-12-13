# CI perf regressions — stage 4 (2026-12-13)

- Stage commit: 3f7131042dc37e6351f0b7610d095e8dcc14c728 (branch claude/perf-scene-path-1797189845)
- Cause: with stage 3 paths fixed, perf-regress runs 49135822544 (09e7c55a) and 49139195848 (6f519a77)
  ran renderbench (Metal) per pose, but examples/web-walk-project/scene/room.gltf is generated and
  gitignored, so each pose failed "room.gltf: file not found; no capture".
- Change: tools/perf/pose_regress.py prepare_recipe(): when the recipe's "model" file is missing, run
  the folder's make_*.py scripts (python -I, cwd = recipe folder) before capturing.
- Evidence: prepare_recipe on examples/web-walk-project/scene/scene.json wrote room.gltf (40 triangles);
  tests/perf/pose_regress_test.py ok.
- Next: next main perf-regress run green -> dispatch update_baseline=true.
