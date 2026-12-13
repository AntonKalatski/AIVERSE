# LIQUA: drop the unused particle position in heatPass

Base: main at da29f19d55. Branch `fix/liqua-unused-pi`, code commit b6d06dddb0.

## Problem

Commit 870ee64dc7 left `const V3 pi = p_[i];` in `Liqua::heatPass` (`engine/fluid/Liqua.h`, line 720 before the fix). Nothing reads it. Linux builds with `-Werror` fail on it:
- gcc: `-Werror=unused-but-set-variable`;
- clang: `-Werror,-Wunused-variable`.

Every target that includes `Liqua.h` fails: `engine/game/GameCore.cpp`, `engine/view/game/GameView.cpp`, `engine/view/game/GameLiquids.cpp`, `apps/editor/core/LiquaOps.cpp`. So main does not build on Linux with `-Werror`.

## Change

The line is removed. No behaviour change.

## Verification

- Before the fix: fork verify run https://github.com/VirtualMaestro/AIVERSE/actions/runs/49094980542 failed at Build on both gcc and clang with the error above.
- After the fix: Linux gcc and clang build pass, `aiverse_tests` passes on both (https://github.com/VirtualMaestro/AIVERSE/actions/runs/49096812124).
- No new test: the build itself is the test.

## Not run

- macOS and the Mac quick gate.

## Next step

Fill the verification result above, then mark the PR ready for review.
