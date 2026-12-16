# Studio 5.0 difficulty and PULSE verification

Branch feature/aiv20261216_tuning at 411d3a578f79b08e2f259fa1b3d71e083741c68b.

The complete changed paths are enumerated by docs/features/difficulty-curve-editor.json
and docs/features/pulse-autotune-lod-textures.json. Balance stays in the existing dock.
apps/studio-native/StudioTools.h grants its three Workspace operations. Read and
preview are read-only, save produces a document revision. The panel uses
studio.op with the expected project and studio.panelInput with a dedicated
balance/difficulty context. Editor gestures never enter game input.

On macOS arm64, npm run build completed with the existing large-chunk warning.
npm run test:web passed 524 tests. Initial isolated staging lacked jsonc-parser,
the editor type table, branding and sibling native sources. Restored those
declared dependencies to the external test tree before the successful run.
Playwright drove the actual DifficultyPanel in a focused Chromium page at
580 and 260 CSS pixels. A local fixture forwarded actions to compiled
StudioPanelInput and StudioSession, with a second run via standalone MCP.
A drag expanded three control points to nine, undo/redo restored the stroke,
and a ten-level plan saved on a disposable project. Converted to bands,
saved and reopened. Read-only calls returned changed=false and both project
edits returned changed=true. The native PULSE snapshot fed the actual
Experiment component. Captures contain only the tested panels.

![Difficulty](../../evidence/detail-curve-wide.png)
![Intervals](../../evidence/detail-curve-bands.png)
![PULSE](../../evidence/detail-curve-pulse.png)

An early range save left the draft marked modified after serialization.
The editor now adopts the returned spec. The chart derives width from the
dock, preserving label proportions. One short browser wait expired while
running native operations under build load. The instrumented rerun completed.
No full packaged editor, other operating systems or integrated quick suite
claimed. These editor tools have no standalone game web demo. Use the frames
above and record that limit for the site when landing on main.
