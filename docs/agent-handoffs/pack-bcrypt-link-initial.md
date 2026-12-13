# Windows: aiversebuild links again (bcrypt for aiverse_pack)

PR pending.

## Problem

Since protected build Stage 2 (45c8b39ecd) `engine/pack/PackCrypto.cpp` calls `BCryptGenRandom` on Windows. Only `aiverse_net` links `bcrypt`, so targets that link `aiverse_pack` without `aiverse_net` fail on MSVC:

```
aiverse_pack.lib(PackCrypto.obj) : error LNK2019: unresolved external symbol BCryptGenRandom
aiversebuild.exe : fatal error LNK1120: 1 unresolved externals
```

## Change

`aiverse_pack` links `bcrypt` itself under `if(WIN32)`, the same condition as the `_WIN32` branch in `PackCrypto.cpp`. `PRIVATE` on a static library still passes the library to everything that links it.

## Verification

See the PR body.

## Next

Nothing.
