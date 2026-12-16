# MIMIC C12 playback and scrub review, 2026-12-16

Branch `claude/project-thread-3361bp` synchronized with main
`affc2c4b13399ef2a48d1397e686e646b932b2d8` in
`d0d503d8b2972be5fd5ba8cc9f0b5bf1d9ac1134`.
Implementation `a8a15d26b1cee14ba5d36fae02a176c2597a8fe6` fixes
the unreachable last pose on the same timeline shared with Motion Director.

The original native WebView run reported 0.07 s at the end of a three-picture
MOV selection starting at 0.081 s with stride 2. At 15.00004 fps, 0.13333 s
is less than two complete nominal steps. WebKit could round the maximum down.
The new opt-in range uses integer indices and native arrow-key steps.
Source timestamps remain in seconds. Track positions interpolate between
the same saved samples as the slider. Playback ends at the last saved offset.
The overlay, ruler and accessible value use a one-based counter.
Motion Director keeps its seconds-based slider and existing frame numbering.
There is no new input resolver, API, save format, simulation state, estimator
or compute kernel.

## Paths and evidence

- `apps/studio-web/src/panels/SequencerTimeline.tsx` accepts an optional sampled scale.
- `apps/studio-web/src/panels/VideoMocapPanel.tsx` and
  `apps/studio-web/src/panels/videoMocapModel.ts` provide the scale and playback end.
- `apps/studio-web/tests/videoMocap.test.mjs`, `docs/video-mocap.md` and
  `docs/features/video-mocap.json` cover regressions, controls and feature status.

The full commands and output are in `docs/evidence/video-mocap-c12-scrub-mac.json`
and `docs/evidence/video-mocap-c12-scrub-mac.log.txt` from the implementation SHA.
Node ran the two suites with `--experimental-strip-types --test --test-concurrency=1`.
All 12 MIMIC and 8 Motion Director tests passed, including closely spaced
samples, irregular intervals, a single pose and an empty take.
An in-memory TypeScript transpilation of the production TSX exercised the
React range properties and callbacks for 1, 2, 3, 2, 1, 3. It recovered
0.13 s and frame 3/3. The default 24 fps Motion Director path, including a
lane click, passed. This callback test does not synthesize physical key presses.
The TypeScript no-emit API checked 511 files with zero diagnostics using
the read-only dependency cache. Python Studio discovery passed 76 tests
and skipped one because the frontend distribution was absent here.
The strict UI migration audit and structural feature check passed.
This scoped test did not run Vite, WebView, external CI or device capture.
The integrator owns the fresh native build and visual acceptance.

| Subsystem | Status | Remaining work |
|---|---|---|
| Sample selection and playback | implemented in source | Verify the last picture and native arrow steps in the refreshed WebView. |
| Motion Director timeline | implemented in source | Check the default ruler in a live window during integration. |
| Native video and Inspector | partial | Reopen the test take and confirm overlay times 0.100000, 0.166666 and 0.233333 s. |
| Camera and microphone | not tested | Outside this file-only stage. |
| Release | partial | Integrator runs Vite, Mac gate, CI and publication checks. |
