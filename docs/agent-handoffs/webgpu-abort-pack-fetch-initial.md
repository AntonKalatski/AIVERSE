# A WebGL2 fallback aborts the WGSL pack download

Base: main at 5c16a62d29. Branch `fix/webgpu-abort-pack-fetch`, test commit 48bd618999, code commit d526448481,
records e68d748e44; test evidence recorded on e68d748e44 (same code).

## Problem

`requestWebGPUDevice` (`engine/gfx/webgpu/GfxWebGPU.cpp`) starts the `shaders.wgslpack` download in parallel with
`RequestAdapter`, on purpose (see `Pending`). When the page then gives up on WebGPU, it falls back to WebGL2:
no adapter (`navigator.gpu` present, adapter null), an adapter declined by the device policy filter, or a failed
device request. The download was `emscripten_async_wget_data`, which cannot be cancelled, so it kept running
(757 KB raw on the skirmish build) and `packArrived` still copied it
into the wasm heap before the request state was dropped.

The gain is bytes and heap only. Interleaved runs (5 ABBA pairs) of the unfixed and fixed builds on a Galaxy J5
(Mali-T830 MP1) and a Lenovo Tab M10 (PowerVR GE8320), both with a null adapter, show the same time from
index.wasm loaded to content pack mounted and the same first map frame within run-to-run spread.

## Change

- `startPackFetch`: `emscripten_async_wget2_data(kWebGPUPackUrl, "GET", "", holder, 1, packArrived, packFailed,
  nullptr)`. `Pending` keeps the request handle and the callback holder (`new std::shared_ptr<Pending>(p)`).
- `abortPackFetch(p)`: if the holder is still set, clears it, calls `emscripten_async_wget2_abort(handle)` and
  deletes the holder. An aborted request calls neither callback, so this is the only place that frees it then.
  Called first in the three give-up branches (adapter null/failed, adapter declined, device request failed).
- `packArrived` / `packFailed` (wget2 signatures) clear `p->packHolder` before deleting the holder, so a later
  `abortPackFetch` (device failing after the pack arrived) does nothing: the holder is freed exactly once.
  The holder pointer, not the handle, marks "in flight": wget2 handles start at 0.
- Unchanged: the preloaded `/shaders.wgslpack` path (never sets a holder) and the success path (pack and device
  both done, then `finish`). The download is now an XHR instead of `fetch`; same relative URL.
- `tools/web/smoke.mjs`, `platform/web/smoke.mjs`: a `net::ERR_ABORTED` on `shaders.wgslpack` is not a failed
  request any more (as `tests/build/web-exceptions/browser.mjs` already treats aborts). Without this, a smoke of a
  pack build on a browser without a WebGPU adapter could fail when the abort lands while the pack is in flight.
- `docs/webgpu.md` (W3, the pack file): names `emscripten_async_wget2_data` and the abort.

## Test

`tests/web/webgpu_pack_abort.mjs --dir $WEB_BUILD` ($WEB_BUILD: a game web build with `shaders.wgslpack` next to
index.html). Its server sends the first 64 KB of the pack and the rest after 8 s; an init script makes
`navigator.gpu.requestAdapter()` resolve null. PASS needs the pack request, the browser closing it before the
response ends, the page on WebGL2 (`using WebGL2` and a WebGL2 canvas) and no page errors. `--webgpu` (real
adapter; `--channel chrome` on Windows hosts) checks that a pack arriving after the device still starts WebGPU.

Not wired into CI: no CI job builds the web client with `AIVERSE_WEBGPU` and a pack, like `tools/webgpu/smoke.mjs`.

## Verification

Windows 11, Emscripten 6.0.13, skirmish web build (`graphics.web: "webgpu"`, recorded pack, 757,139 bytes) made
with aiversebuild `--target web --jobs 6`, once on main and once (incremental) with the fix; headless Chromium
(Playwright). The aiversebuild binary predates `--numeric-mode`, so both builds use the CMake default numeric mode
(deterministic); the current tool would pick float for this game. That does not touch the code under test.

- main: `FAIL pack download aborted`, `FAIL webgpu pack abort on fallback: requests 1, completed 1, aborted 0`
  (page on WebGL2, no page errors).
- branch: `PASS webgpu pack abort on fallback: requests 1, completed 0, aborted 1`; Playwright reports the pack
  request as `net::ERR_ABORTED`.
- branch, `--webgpu --channel chrome`: `PASS webgpu pack success path: requests 1, completed 1, aborted 0`
  (pack held 8 s after the device, page on WebGPU). The Playwright headless shell gives a null adapter on this
  host, so this mode needs the installed Chrome; a copy that also waited for the engine's first map frame log
  passed the same way. The Linux flag path of `--webgpu` was not run.
- `node tests/web/smoke_hints_test.mjs` passes; `node --check` on both smoke scripts.
- Evidence: `docs/evidence/webgpu-abort-pack-fetch-tests.json` (branch run on a clean checkout of e68d748e44).

## Not run

- The declined-adapter and failed-device branches directly (same helper as the null-adapter branch, checked by
  review only).
- Safari, Firefox, real phones with the fix (the J5 timing is from the unfixed build); Linux and macOS hosts;
  the Mac quick gate.
- `tools/web/smoke.mjs` on a pack build; the edited `requestfailed` handlers are checked with `node --check` only.
  The stock `platform/web/smoke.mjs` did not reproduce the abort race (on localhost the pack finished before the
  adapter callback). On the main and the fixed build alike it fails in a headless shell without a WebGPU adapter,
  on the existing "no WebGPU adapter ... using WebGL2" console line, not on the pack request.
- `tests/webgpu/compute_gpu_web.cpp` (the other caller) was not rebuilt; it waits for the device in an
  `emscripten_sleep` loop, so the runtime stays alive while the pack downloads without the keepalive that
  `emscripten_async_wget_data` held.
- CI's own build flags (`-DCMAKE_COMPILE_WARNING_AS_ERROR=ON`); the aiversebuild log of the fix build has no warnings.

## Next step

Review; measure the fixed build on the J5 against the matching main build; squash into main.
