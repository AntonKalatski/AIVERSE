# The shaderWarmup settings test is in the repository

Base: main at 9803bfd4c3. Branch `fix/web-shader-warmup-test`, code commit b6c1e1a4a9.

## Problem

Commit eb1f8dff77 (#427, web shader warmup option) added the workflow `.github/workflows/web-shader-warmup-contract.yml`, which compiles and runs `tests/build/web-shader-warmup/settings.cpp`. The file was never committed: the `build/` rule in `.gitignore` also matches `tests/build/`, so `git add` skipped it silently (the other files in `tests/build/` were added with `git add -f`). The workflow fails with "tests/build/web-shader-warmup/settings.cpp: No such file or directory" on every pull request that touches its paths, for example `tools/aiversebuild/main.cpp`.

## Change

- `tests/build/web-shader-warmup/settings.cpp`: new test, written after `tests/build/web-exceptions/settings.cpp`; it is not the original file, which was lost. It checks `tools/aiversebuild/WebShaderWarmup.h` unchanged:
  - no setting, or a setting for another target, gives `all`;
  - each of `all`, `visible`, `after-first-frame` is read from `packaging.targets.web.shaderWarmup`;
  - the `--shader-warmup` override wins over game.json and works without it;
  - the exact `webShaderWarmupCmakeVars` string;
  - non-string values, unknown strings and invalid overrides throw `std::runtime_error`.
- `.gitignore`: `!/tests/build/` after `build/`, so new files in `tests/build/` are no longer hidden. No ignored file existed under `tests/build/` in a working tree before the change.

## Verification

- Fork run of the workflow on this branch (`workflow_dispatch`, ubuntu-24.04, `c++ -std=c++20 -Wall -Wextra -Werror`): passes, prints "PASS Web shader warmup packaging settings". https://github.com/VirtualMaestro/AIVERSE/actions/runs/48960978630

## Not run

Windows and macOS: the workflow runs on Linux only; the test has no platform code. Mac quick gate.

## Next step

Review, then squash into main. Open pull requests that touch the workflow paths go green after they merge main.
