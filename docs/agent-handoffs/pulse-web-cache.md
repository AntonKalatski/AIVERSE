# PULSE 5.0.0 • cold and repeat browser metrics

2026-12-15. Branch codex/pulse-repro-420. Stage 7a30edae4b8186855d2aba120a1aca8fe7c8cea1.
tests/pulse/web.mjs now uses one fresh temporary Chromium profile for both
visits. Measure navigation to the first map frame marker separately from the
duration the client logs. Inspect increasing frame times, simulation tick
progress and interval coverage. The server counts requests. The browser
records total local transferSize, WASM and data sizes, requiring one server
request per asset over both visits and no body transfer on the second visit.
Files cold-metrics.json and repeat-metrics.json supplement the existing
recordings, analyzer reports and images. No workflow changes in this stage.

node --check and git diff --cached --check passed. Tested via Playwright
with installed Chrome 160 on loopback and SwiftShader. Used the temporary
synthetic host described in pulse-web-harness.md with real ClientPulse.h
from 59bf704e57, the shipped HTML shell, the test pre-js, synthetic tick
progression and a fixture frame marker. Both visits produced 16 measured
frames and advanced from tick 0 to tick 15. Chromium reported zero transferred
bytes on the second visit for both unchanged WASM and preload bodies.
The app-side timing marker and rendering came from the fixture, so no client
performance estimate is inferred. Next, run the same harness against the
integrated Release HTML5 game. No publishing or changes to shared build trees.
