# The game's WGSL pack stays out of content.rpak

Base: main at 5c16a62d29. Branch `fix/content-pack-skip-wgslpack`, test commit 350ebd0ffa, code commit e489714de8,
docs/webgpu.md note 8af566199b; test evidence recorded on c1ce81681a (same code).

## Problem

A game that uses WebGPU on the web keeps its WGSL pack at `webgpu/shaders.wgslpack` (docs/webgpu.md, W7). The web
build copies it next to index.html (`AIVERSE_WEBGPU_PACK`), and the page fetches it only when it runs on WebGPU.
But `contentPack()` in `tools/aiversebuild/main.cpp` had no ignore rule for it, so the same file was also packed into
content.rpak, which every visitor downloads with index.data on every platform. On the skirmish web build that is
81,806 bytes stored (757,139 bytes raw) of a 3,226,367-byte pack. The loose `--no-pack` copy of desktop and mobile
builds (`placeContent` -> `copyDir`) shipped it too.

Nothing at run time reads the file from mounted content: `GfxWebGPU.cpp` (web only) reads `/shaders.wgslpack` at the
file-system root or fetches `shaders.wgslpack` next to the page, while the content pack mounts at `/content`. The
editor, Studio and MCP read the pack from the project folder through `WebGraphics.h`, not from a build.

## Change

- `contentPack`: `rules.add(aiverse::build::kWebGpuPackPath)`. A pattern with a `/` is matched against the whole
  relative path (`IgnoreRules::ignored`), so only the root `webgpu/shaders.wgslpack` is left out; a file of that name
  in another folder (for example `models/webgpu/`) stays content. Only the file is ignored, not the whole `webgpu/`
  folder: the pack is the only file the docs, the skill and the tools put there.
- `placeContent` (`--no-pack`): removes `webgpu/shaders.wgslpack` from the copied content, as it already removes
  unused engine folders "as in the pack".
- New CTest `aiversebuild_content_skips_wgslpack` (`tests/build/content_pack_wgslpack_test.py`): packs a tiny game with
  `aiversebuild --estimate --target web` (no toolchain) and reads `size-report.json`: the root pack must be missing,
  `models/webgpu/shaders.wgslpack` and an ordinary data file must stay. The `--no-pack` removal is checked in the
  source of `placeContent` only, because running it needs a full build.
- `docs/webgpu.md` (W7, project setting): one sentence that the pack is not game content.

## Verification

- Windows 11, MSVC, Release `aiversebuild`. On the test commit (main code) the test fails with
  `FAIL: pack holds webgpu/shaders.wgslpack` and `FAIL: placeContent (--no-pack) does not remove ...`; on the code
  commit it prints `content pack wgslpack: ok`, also through `ctest -R aiversebuild_content_skips_wgslpack`.
  Evidence: `docs/evidence/content-pack-skip-wgslpack-tests.json`.
- `aiversebuild --estimate --target web` on the skirmish game with its pack: content.rpak 3,144,518 bytes instead of
  3,226,367 (-81,849); every other entry has the same stored size. The fail run on main was a direct run of the
  test script, not through ctest; index.data was not rebuilt, its saving is inferred from content.rpak.

## Not run

- Linux, macOS, the Mac quick gate.
- A full web build, and a real `--no-pack` build.
- Web builds with `--no-pack` preload the whole game folder through CMake (`--preload-file` of
  `AIVERSE_CONTENT_DIR`), not through `placeContent`; they still carry the pack. That debug path is unchanged.

## Next step

Review and squash into main.
