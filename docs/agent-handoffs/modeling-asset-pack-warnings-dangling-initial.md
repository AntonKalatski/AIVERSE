# Modeling asset pack: keep the describeModel result alive while copying warnings

Base: main at 384c1f8365. Branch `fix/asset-pack-warnings-dangling`, code commit 4c86f02989.

## Problem

`buildAssetPack` (`libraries/modeling/AssetPack.cpp`) copied each model's warnings with

```cpp
for (const auto &w : describeModel(model)["warnings"].items())
```

`describeModel` returns `Json` by value and `operator[]` returns a reference into it. In C++20 a temporary in the
range initializer lives only until the end of that full expression, so the loop walked the warnings array of a
destroyed object. AddressSanitizer reports it as a heap-use-after-free in the `modeling_asset_pack` test
(`tests/modeling/asset_pack.cpp`, the `buildAssetPack` call): the vector is freed by `~Json` and then read in
`vector::begin`. Without a sanitizer the freed memory usually still holds the old values, so the bug stayed silent.

## Change

- `libraries/modeling/AssetPack.cpp`: the `describeModel` result is kept in a named local, then its warnings are
  iterated. No behaviour change.
- `tests/modeling/asset_pack.cpp`: a pack with one box lifted to y = 2 checks that the single `describeModel`
  warning reaches `report.warnings` as `"floater: <warning>"`. Before, the test did not check any warning text.

## Verification

- Before the fix: fork CI run https://github.com/VirtualMaestro/AIVERSE/actions/runs/49121299286, job "Linux x64 clang"
  with AddressSanitizer, fails `modeling_asset_pack` with the heap-use-after-free above.
- After the fix, Windows MSVC Debug, target `aiverse_modeling_pack_tests` only:
  `ctest -C Debug -R "^modeling_asset_pack$"` passes, `modeling asset pack: 139 checks passed`.
  The test calls `python` for `tools/pkg/publish_package.py`; on a host where `python` is only the Store alias it fails
  at `modeling_pack_publish` with "invalid Python response", which is unrelated to this change.
- After the fix: fork CI run https://github.com/VirtualMaestro/AIVERSE/actions/runs/49137095041 (sanitize=address,
  ASan+UBSan), Linux clang and gcc: `modeling_asset_pack` passes on both, no sanitizer report.
- The use-after-free itself is detected only under AddressSanitizer; the red and green evidence comes from the
  Linux clang sanitize runs on fork CI.

## Not run

- macOS and the Mac quick gate.

## Next step

Review and squash into main (PR #566).
