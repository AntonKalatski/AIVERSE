# SPATIUM: loose tree regions without signed overflow at the int64 limits

Base: main at 02bd7efda8. Branch `fix/spatial-tree-loose-region-overflow`, code commit 98e2cd6fbb.

## Problem

`SpatialTree<N, Id, true>::region()` in `engine/spatial/SpatialTree.h` pads a node's cell by half its size and clamps the result to the int64 range. To decide whether the clamp is needed, it computes `b.min[i] - INT64_MIN` and `INT64_MAX - b.max[i]` in signed int64 and casts the result to uint64.
- `b.min[i] - INT64_MIN` overflows for every coordinate of 0 or more.
- `INT64_MAX - b.max[i]` overflows for every negative coordinate.

That is undefined behaviour. With gcc ASan+UBSan (`-fno-sanitize-recover`), `spatium_trees_lists` stops at `SpatialTree.h:32:43`: "signed integer overflow: 0 - -9223372036854775808". Today's compilers wrap the value, so the results were right, but the optimizer is free to break this.

## Change

Both distances are computed in uint64: `uint64_t(b.min[i]) - uint64_t(lo)` and `uint64_t(hi) - uint64_t(b.max[i])`. These are the same values the old code got after wrapping, so tree layout and query results are unchanged.

`spatium_trees_lists` has a new check, "loose octree parity at the int64 limits": a loose octree whose root spans the whole int64 range, with boxes at both limits and in between, queried against brute force.

## Verification

- `tests/libraries/spatium_trees_lists.cpp` built with clang-cl and `-fsanitize=undefined -fno-sanitize-recover=all` on Windows:
  - with the fix: `SPATIUM trees/lists OK`;
  - against the old header: stops at `SpatialTree.h:32:43` with the overflow above.
- The same test built with MSVC 2022 (`/O2 /W4`): `SPATIUM trees/lists OK`.
- The overflow was first seen in a fork verify run, Linux gcc, `sanitize=address` (ASan+UBSan), on main c0a419c7cf, in `spatium_trees_lists`.

## Not run

- Linux gcc and clang builds of this branch.
- macOS and the Mac quick gate.

## Next step

Review, then squash into main.
