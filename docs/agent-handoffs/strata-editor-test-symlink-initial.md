# strata_editor test on Windows without symlink rights

Base: main at 27dae8195f. Code commit: see `git log -- tests/strata_editor_test.cpp` on branch `fix/strata-editor-test-symlink`.

## Problem

On Windows without Developer Mode and without administrator rights, `strata_editor` fails with exit code 0xc0000409 and prints nothing. `tests/strata_editor_test.cpp` calls `fs::create_directory_symlink` twice (the `redirect` cooked folder and the `escape` model folder). Without the symlink right that call throws `std::filesystem::filesystem_error`; nothing catches it, `std::terminate` ends the process, and the test's temp folder (`strata-editor-*`) is left behind. The last written `geometry.json` in that folder is the `"cooked":"redirect"` one, so the test reached the first symlink. CI runners run as administrator, so CI does not see it.

## Change

`tests/strata_editor_test.cpp`: both symlinks are created with `std::error_code`; the assertion that needs the symlink runs only when it was created. This is the pattern of `tests/lens_ops_test.cpp` and `tests/vfx_graph_ops_test.cpp`. No engine or editor code changes.

## Tests

- Windows 11, MSVC 2022 Release, user without symlink rights (Developer Mode off): before, `strata_editor` exits 0xc0000409 with no output and leaves its temp folder; after, passes (0.3 s), temp folder removed.
- Linux x64 gcc, fork CI run 47670537846 (symlinks allowed, all cases run): passes.

## Not run

macOS.

## Next step

Mac quick gate on the merged tree.
