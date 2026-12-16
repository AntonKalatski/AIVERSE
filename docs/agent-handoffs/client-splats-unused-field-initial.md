# Client splats: unused private field in Release builds

Base: main at 7d8b7b3cdd. Branch `fix/client-splats-unused-field`, code commit
398b07a4c2cf64b23a5cee92fe92777697588e0f.

## Problem

Commit 0ca3cacdf1 ("Splat scans in the client") added `bool auditReported_` to `ClientSplats`
(`apps/client/ClientSplats.h`). `ClientSplats::runSystem` (`apps/client/ClientSplats.cpp`) reads and writes it only
inside `#if !defined(NDEBUG)`, so in every clang Release build the field is unused and `-Werror` stops the build:

```
apps/client/ClientSplats.h:67:10: error: private field 'auditReported_' is not used [-Werror,-Wunused-private-field]
```

Seen in the Emscripten web build of `aiverse_client` on main 7d8b7b3cdd (GitHub Actions run 49392042770, which built
another branch based on that main).

## Change

- `ClientSplats::auditReported_` is `[[maybe_unused]]`, with a comment that names the reason.
- No behaviour change: the debug access audit and its `NDEBUG` guard are unchanged.

## Test

No automated test beyond the `-Werror` build itself.

CI, GitHub Actions on the fork:
- run 49395647779: web (Emscripten Release, `-Werror`) build + Chromium smoke passed; linux-clang build of
  `aiverse_client` passed (its test step ran the whole CTest list without the other executables built, so those
  tests could not start; not related to this change).
- run 49395653009: web build + Chromium smoke of this fix merged with the single-sample canvas branch passed.

## Not run

- macOS and iOS (also clang, likely the same warning in Release); the Mac quick gate.

## Next step

Wait for the CI builds; review; squash into main.
