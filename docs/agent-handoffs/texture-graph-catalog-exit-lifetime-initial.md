# texture-graph-catalog-exit-lifetime — initial handoff

Branch `fix/texture-graph-catalog-exit-lifetime`, base `main` at 4d75bdacb2. Code commit: 037be8090d; test commit
after the docs commit.

## Problem

`livepatch::CpuTextureJob` (`engine/livepatch/TextureAuto.h`) runs a CPU texture bake on a detached thread; `cancel()`
only discards delivery, the computation may finish later (as documented there). `render::texture_graph::catalog()`
(`engine/render/graph/TextureGraph.h`) kept the op table in a function-local `static const std::vector<Op>`. When the
process exits while a cancelled bake is still compiling its graph, exit destroys that vector and the worker reads freed
memory. `tests/livepatch/material_patch.cpp` does exactly this (`job.start(graph); job.cancel();` near the end of
`main`). Under ThreadSanitizer on main:

```
WARNING: ThreadSanitizer: heap-use-after-free
  Read of size 8 ... by thread T2:
    #0 aiverse::render::texture_graph::op(...) engine/render/graph/TextureGraph.h:44:81
    #1 aiverse::render::texture_graph::compileResolved(...)
    #3 aiverse::livepatch::evaluateCpuTextureSet(...) engine/livepatch/TextureAuto.h:24:18
  Previous write of size 8 ... by main thread:
    #6 std::vector<aiverse::render::texture_graph::Op>::~vector()
    #8 aiverse::render::texture_graph::catalog() engine/render/graph/TextureGraph.h:23:5
```

Without a sanitizer the same race is a possible crash when an app quits during a LivePatch texture bake.

## Change

- `catalog()` keeps the table in `*new std::vector<Op>{...}` bound to a static reference: built once, never destroyed.
  Same contents and signature. It stays reachable through the static, so LeakSanitizer does not report it.

## Test

The race itself depends on timing: a ThreadSanitizer run of `livepatch_material` on main reported it once and passed
once. `tests/livepatch/material_patch.cpp` therefore gains a deterministic check: a function-local static object built
before the first `catalog()` call reads `op("add")` in its destructor, which runs after the catalog's own static
destructor would.

Linux CI on the fork, clang with AddressSanitizer, `aiverse_livepatch_material_tests`:

- main + the new check (without the fix): fails.

  ```
  ERROR: AddressSanitizer: heap-use-after-free
    #0 aiverse::render::texture_graph::op(...) engine/render/graph/TextureGraph.h
    #1 CatalogReadAtExit::~CatalogReadAtExit() tests/livepatch/material_patch.cpp:15:53
  ```

- with the fix: `livepatch_material` passes; under ThreadSanitizer it passes too.

## Not run

- Windows, macOS, iOS, Android, web; the Mac quick gate.

## Next step

Review; squash into main.
