# Sound generation evidence (Linux x64, GCC Release, lavapipe)

- `studio-effect.png`, `studio-music.png`: the Sound Generator panel (React, Studio UI v1) rendered by Chromium at
  460 px, scale 2, with `studio.op` forwarded to the built `aiversemcp` (scratch harness, not committed): effect
  "heavy distant explosion" (three takes, `sfx.procedural`) and music "tense battle, 140 bpm, minor" (four adaptive
  stems, `music.procedural`). Not a capture of native Studio: the Linux tree has no WebKitGTK build; Mac/Windows
  Studio captures are requested from the Mac gate.
- Test reports: `docs/evidence/sound-generation-linux.json` (core, LivePatch, MCP, GPU twin on lavapipe, guards) and
  `docs/evidence/sound-generation-studio-web.json` (typecheck and Studio dock tests).
