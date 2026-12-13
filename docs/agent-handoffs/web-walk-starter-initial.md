# web-walk-starter — initial handoff

Owner: build
Branch/SHA: claude/project-thread-mm3bcr-template @ bf556ec88b3965aa50a540d8b984babe22a73077
Issues: #482, #485 item 6, #486 item 6 (agent feedback from external WebGL2 demos).

## What changed

- `examples/web-walk-project/`: a minimal external project. README walks through engine as a submodule,
  `tools/agents/consumer_check.py --engine third_party/aiverse --target web`, a generated room scene
  (`scene/make_room.py`, `scene/scene.json`), the `web-walk` preset, iteration with URL params, publishing
  and lighting pointers. `github/pages.yml` is an example GitHub Pages workflow (Emscripten 6.0.13).
- `CMakePresets.json`: preset `web-walk` (inherits `web`; RENDERBENCH + PHYSICS on, client/editor/tools/tests off,
  `AIVERSE_CONTENT_DIR=$env{AIVERSE_WALK_CONTENT}`).
- `platform/web/static/start.js`, `isolation.js`: generic loader. Cross-origin isolation through a service worker
  when the host cannot send COOP/COEP, guarded single reload, data parts fetched in parallel and checked by SHA-256.
- `tools/web/stage_static.py`: stages a built player for any static host (`start.js`, `isolation.js`, rewritten
  `index.html`, `startup/*.bin`, `startup.json`, `_headers`, `.nojekyll`; `--part-size` 1..48 MiB, default 8).
- `tools/web/serve.py`: local server with COOP/COEP, wasm MIME type and no-store (`--no-isolation` to test the
  service-worker path).
- `demos/museum/stage_website.py` reuses `split_data` from `tools/web/stage_static.py` instead of its own chunking.
- Docs: `docs/renderbench-walk-web.md` (example pointer, "Static hosting"), `docs/agents/using-aiverse.md`,
  intents `web-build` and `use-from-another-project` list the example.
- CTest `web_stage_static` (`tests/web/stage_static_test.py`).

## Evidence (real runs in this container)

- `python3 tests/web/stage_static_test.py`: `stage_static passed`.
- `cmake --preset web-walk` with `AIVERSE_WALK_CONTENT` set configures and picks up the content directory.
- Example scene built with the web renderbench (Emscripten 6.0.13), staged with `stage_static.py`, served by a
  plain static server with no COOP/COEP headers (`curl -I` shows none): headless Chromium loaded through the
  service-worker path, dynamic GI converged, `window.aiverseCapture` became ready. Capture:
  `docs/evidence/web-walk-iteration/starter-static-host.png`.
- Museum staging: `split_data` import works (9 MiB -> 2 parts).

## Not run

- GitHub Pages workflow itself (example file only, not active in this repo).
- Native platforms are unaffected (Python/web only). Mac quick gate pending through the coordinator.

## Next

Stage 8: #484 asset safety (partial loads, failed upgrades, stale geometry), regression captures, lighting recipes.
