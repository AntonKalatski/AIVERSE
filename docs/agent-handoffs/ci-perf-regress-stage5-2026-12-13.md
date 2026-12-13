# CI perf regressions — stage 5 (2026-12-13)

- Stage commit: f164b81089373929a8c8684040d768392820cfd1
- Cause: run 49153338895 (7381c568) generated room.gltf (stage 4) and loaded the scene; every pose then failed
  "--walk needs renderbench built with the physics library": perf-regress.yml configured without AIVERSE_ENABLE_PHYSICS.
- Change: -DAIVERSE_ENABLE_PHYSICS=ON in the perf build (as docs/renderbench-walk-web.md).
- Evidence: none beyond the CI log; the Metal walk capture runs only on aiverse-mac.
- Next: green run -> dispatch update_baseline=true.
