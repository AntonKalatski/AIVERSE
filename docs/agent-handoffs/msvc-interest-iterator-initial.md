# MSVC: missing <iterator> in SPATIUM InterestManagement.h

Base: main at e564f53ccb. Code: `engine/spatial/InterestManagement.h` (branch `fix/msvc-interest-iterator`).

## Problem

Since e564f53ccb (SPATIUM stage 42) the CI job "Windows MSVC" fails with:

```
engine/spatial/InterestManagement.h(80): error C2039: 'back_inserter': is not a member of 'std'
engine/spatial/InterestManagement.h(83): error C2039: 'back_inserter': is not a member of 'std'
```

in the target `aiverse_spatium_interest_tests`. The header uses `std::back_inserter` but includes only `<algorithm>`, `<tuple>` and `<vector>`. libstdc++ and libc++ pull in `<iterator>` through those; the MSVC standard library does not.

## Change

Add `#include <iterator>`. No other header in `engine/spatial` uses `back_inserter` without it.

## Tests

- Run (Windows, Visual Studio 2022, cl `/std:c++20 /W4 /WX`): a file that includes only this header fails with the two C2039 errors above on the old header and compiles on the new one.
- Not run: the CI "Windows MSVC" job on this branch (it runs on the PR), the Mac quick gate.

## Next step

Confirm the Windows MSVC CI job on the PR gets past `aiverse_spatium_interest_tests`. Together with #381 (C4146 in `Random.h`), the job should build again.
