# CI perf regressions — stage 6 (2026-12-14)

- Stage commit: 179df41483c1fe7e724a13a2669760ade51fe212
- Cause: with physics on (stage 5) the walk starts, but every pose failed "dynamicGI receiver admission failed":
  engine/render/DynamicGiHost.h attach() returned false while converging on the GPU backend even with
  showWhileConverging (the web-walk recipe sets it for WebGL2/CPU).
- Change: attach() presents the GPU atlas when gpu.canPresent(), otherwise clears the overlay; CPU before the
  first publish clears instead of failing. Also cloud_build: AIVERSE_GH *.py runs with Python (Windows test).
- Evidence: header compiles (g++ -fsyntax-only); cloud_build tests OK incl. the forced .py path. Metal walk
  only on aiverse-mac.
- Note: captures may happen before GI converges; if stills vary between runs, capture after convergence.
- Next: green perf run -> update_baseline.
