# Web exception test: spurious ERR_ABORTED on index.data

Base: main at e564f53ccb. Code: `tests/build/web-exceptions/browser.mjs` (branch `fix/web-exceptions-test-err-aborted`).

## Problem

The `browser-client` job of the "Web exception mode contract" workflow fails on PRs based on current main with `Error: request failed: http://127.0.0.1:<port>/index.data`. The test pushes every Playwright `requestfailed` event into its error list.

## Findings

- The error text is `net::ERR_ABORTED`.
- A diagnostic run that logged every request, response and page event showed the following sequence: `index.data` requested at +68 ms, response 200 at +68 ms, `ERR_ABORTED` at +120 ms. The page then logged `map assets ready` and loaded the map. The preloaded file system comes from `index.data`, so the page had the data. No page crash and no navigation were recorded.
- Serving with `Content-Length` instead of chunked transfer did not help: 1 of 1 runs failed.
- The failure is timing dependent. At d969c487f3 (#347) the test passed 2 of 3 runs; one run failed the same way in the Wasm broken-map scenario. At bc4bb5a288 (#350) and at every later main commit tried (dccdf23a13, f95c756d1b, ff824cc6f4, dcf6121b7a, 2a0214a9fc, 65e91ac3bb), it failed every time: 5 of 5 at bc4bb5a288. #350 changes only an Emscripten-only GL error check, which only shifts the timing.

## Change

A `net::ERR_ABORTED` request event is written to the scenario log instead of failing the run. Every other request error stays fatal. A real load failure still fails the scenario: the map milestone and new draw calls are required, and page errors and console errors stay fatal.

## Tests

- Run: fork workflow runs at bc4bb5a288 with the same tolerance: 3 of 3 passed (both exception modes, all scenarios). Without it: 5 of 5 failed.
- Not run: this exact branch. It runs in the PR checks, because the workflow triggers on `tests/build/web-exceptions/**`.

## Next step

Confirm `browser-client` is green on the PR.
