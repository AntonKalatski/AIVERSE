# Repeated Android build into the same folder on Windows

Base: main at 27dae8195f. Code commits on branch `fix/aiversebuild-long-paths`: f36194e7cf (fix), then the MSVC-only gate (see `git log -- tools/aiversebuild/ShellPath.h`).

## Problem

On Windows a second `aiversebuild --target android` into the same `--out` stops at the first step:

```
==> Android: генерация Gradle-проекта
ОШИБКА: remove_all: The directory is not empty.
```

`buildAndroid` removes the old Gradle project in `<out>/.temp/build/android/<game>` with `fs::remove_all`. After a full build that project holds files whose absolute path is 260 characters or more (deepest: `app/build/intermediates/desugar_graph/release/dexBuilderRelease/out/currentProject/jar_<64 hex>_bucket_10/graph.bin`). In the reproduction the output folder path was about 55 characters long and 16 files passed 260. `remove_all` with a plain path cannot open them, stops half way and throws. No file was read-only; stopping the Gradle daemon did not help. The only workaround was to delete the folder by hand or use a new `--out`.

## Change

- `tools/aiversebuild/ShellPath.h`: `removeTree(path[, ec])`. With MSVC (the toolchain of the released Windows `aiversebuild`, `release.yml`) it makes the path absolute and normal and removes it in the `\\?\` form (`\\?\UNC\` for network shares), which has no 260 character limit. Everywhere else it is `std::filesystem::remove_all` as before. The throwing overload keeps the old `remove_all` error text.
- MinGW keeps the plain path: in the first fork CI round the `\\?\` form under MinGW (Wine) created the tree but `remove_all` failed on it; the error code was not printed, so the cause is not known. A MinGW `aiversebuild` therefore still has the 260 character limit; Win32 calls (`FindFirstFileW`/`DeleteFileW`/`RemoveDirectoryW`) would cover it if one ships.
- `tools/aiversebuild/main.cpp`: the four places that delete a Gradle project or an old intermediate folder use it (`buildAndroid` project, `keepProject` twice, the old `_build`/`_pack`/`_audio`/`_estimate` folders). The three `ec` calls could fail silently before and leave old files behind.
- `tests/tests_world.cpp`: `aiversebuild_remove_tree_long_paths`. With MSVC it builds a tree with a path over 300 characters and removes it through a path given with `/` and a trailing separator; elsewhere a short tree of the same shape. It checks that a missing tree is not an error and prints the error code on failure.

## Tests

- Windows 11, MSVC 2022 Release: before, the second Android build into the same `--out` fails as above (16 files of 260+ characters left). After, the same command passes the Gradle project step; the old `app/build` and `app/.cxx` are gone and no file of 260+ characters is left. The build was stopped at the `gradle wrapper` step, the APK itself was not rebuilt.
- Windows 11, MSVC 2022 Release: `aiverse_tests aiversebuild_remove_tree` passes (5 checks).
- First fork CI round (fix for all Windows compilers, `-Werror` off because main does not build with it): Linux gcc passes; MinGW (Wine) fails the new test at the removal checks. Hence the MSVC-only gate.
- After the gate, fork CI run 47707499570 (`-Werror` off): Linux x64 gcc `aiverse_tests` passes; MinGW (Wine) `aiverse_tests` passes (275788 checks, 0 failed; the new test uses the short tree there). No warnings in the changed lines.
- The real rebuild above ran with the first version of the fix (before the MSVC-only gate); the MSVC code path is the same.

## Not run

macOS. The full `aiverse_tests` run on Windows MSVC (only the new case). The `\\?\UNC\` branch (output on a network share) has no test.

## Not changed

`ToolchainInstall.cpp` also removes folders with `remove_all` (toolchain downloads); no failure was seen there. CMake warns that the `.cxx` object folders come close to its 250 character object path limit, so a much longer `--out` may still break the native build itself.

## Next step

Mac quick gate on the merged tree.
