# PULSE 5.0.0 • Chromium harness

2026-12-15. Branch codex/pulse-repro-420. Stage 986a6a0fba660a98ac7525104e1c210b2afa4ecb
adds tests/pulse/web-pre.js and tests/pulse/web.mjs. Only link the pre-js into
a test build. It selects a fresh MEMFS recording, a deterministic seed and
16 measured intervals. Chromium requests map 0 in spectate mode on loopback.
Read after the completion log, using the exposed fixed-file accessor.
Check WebGL2, measured map frames, timings, fingerprints and the analyzer.
The build owner coordinates the actual game and CI. No workflow edits here.

- node --check on both scripts and git diff --cached --check passed.
- No local prebuilt WASM client with the PULSE capture switch was found in the
  checked build directories. Compiled unmodified tests/pulse/recorder.cpp and
  tests/pulse/route.cpp from c3c6c1da20937849a1b13501798e02cd0bfe2ecb with
  Emscripten 3.1.74, C++20, web environment, exceptions, memory growth, modular
  output and EXIT_RUNTIME. The initial source selection included an absent
  extension. Corrected the archive selection. Shortened the Playwright socket
  directory and passed a copy of the arguments because that runtime mutates
  argv during startup. The final Playwright CLI browser run on headless Chrome
  159 returned zero for recorder, recorder --emit and route. Analyzing the
  emitted JSONL showed four synthetic frames, frame 3 at 45 ms, trigger 3
  and rain. These are known fixture values.
- Separately exercised the new browser harness through a temporary synthetic
  host with the real ClientPulse.h from 59bf704e57, platform/web/shell.html,
  --pre-js and a small preload. Corrected a temporary fixture declaration
  and selected the installed Chromium executable for the local Playwright
  package. Chrome 160 returned 16 measured frames for each visit and the
  analyzer accepted them. The synthetic host checks the harness only.

Next run the full Emscripten game with -DAIVERSE_WEB_PRE_JS pointing to
tests/pulse/web-pre.js, then node tests/pulse/web.mjs build/web web-pulse-smoke.
Record first-frame and cache data on the integrated game. No push.
