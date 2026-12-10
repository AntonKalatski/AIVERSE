# MinGW: headers and libraries only from the MinGW sysroot

Base: main at 27dae8195f. Code commit 664d405519 (`platform/cmake/mingw-w64.cmake`).

## Problem

The MinGW cross build stops in `aiversemcp`:

```
/usr/include/features-time64.h:20:10: fatal error: bits/wordsize.h: No such file or directory
```

(from `apps/studio-native/StudioAssetCatalog.cpp`, through `<filesystem>` and the host `/usr/include/errno.h`). The compile line has `-isystem /usr/include`. It comes from `find_package(SQLite3 QUIET)` in the standalone MCP Asset History block (`CMakeLists.txt`, `AIVERSE_MCP_ASSET_HISTORY`): it found the Linux host `sqlite3.h` and `libsqlite3`. The toolchain file sets `CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY` and `..._LIBRARY ONLY` but no `CMAKE_FIND_ROOT_PATH`, and with an empty root path CMake searches the host paths.

## Change

`platform/cmake/mingw-w64.cmake`: when the caller gives no `CMAKE_FIND_ROOT_PATH`, it is set to `<dir>/<triple>` next to the compiler's real `bin` directory (Debian/Ubuntu `mingw-w64`: `/usr/x86_64-w64-mingw32`; Homebrew: `.../toolchain-x86_64/x86_64-w64-mingw32`).

Effect on MCP: the MinGW sysroot has no SQLite, so `aiversemcp` is built without Asset History and CMake prints the existing warning "Standalone MCP Asset History unavailable". When the Studio is built in the same tree, its SQLite amalgamation (`SQLite::SQLite3`) is used as before.

## Tests

No new test: the MinGW build is the check.

Fork CI, Windows MinGW (cross, Wine), this branch + #326 (-Werror fixes) + #335 (pulse.dll), run 47648794103:
- ✅ builds; `aiverse_tests` under Wine: 275,783 checks, 0 failed.
- The Asset History warning above is printed.

Before (run 47645905851, the same without this change): the build stopped at the `bits/wordsize.h` error.

## Not run

Homebrew `mingw-w64` on macOS; the CTest suite under Wine (the fork job runs `aiverse_tests` only).

## Next step

Owner decision: MCP Asset History on MinGW without the Studio (the Studio's SQLite amalgamation could be used for `aiversemcp` too). Mac quick gate on the merged tree.
