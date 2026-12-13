# CI on main stable — stage 7 (2026-12-13)

- Stage commit: c668967ca18da6f52a08d0819d7a80a1fba021c3 (branch claude/mac-cache-i18n-1797169723)
- Stage 6 result: main CI 49107539083 (6ec0c503) macOS job on aiverse-mac built arm64 with Makefiles
  from scratch in 23 min (12:13-12:36) and passed all CTest cases (12:36-12:43); the runner then lost
  its connection to GitHub (runner moved/restarted), so the job shows failure.
- Cause 1: perf-regress 49107539180 failed at configure: the kept build/perf CMakeCache.txt named the
  previous checkout folder after the runner moved. New .github/scripts/drop-moved-cmake-tree.sh removes
  a kept tree whose CMAKE_HOME_DIRECTORY is not the current checkout; called in perf-regress.yml and
  for the own-Mac macOS trees in ci.yml.
- Cause 2: Linux gcc / arm64 / clang / MinGW failed on tools/i18n/main.cpp: unused quote()
  (-Werror=unused-function). Removed.
- Evidence: script checked in a temp dir (moved tree removed, matching tree kept); shellcheck and
  actionlint clean; g++ -std=c++20 -Wall -Wextra -Werror -fsyntax-only tools/i18n/main.cpp OK.
- Next: next main run: perf poses captured -> dispatch update_baseline.
