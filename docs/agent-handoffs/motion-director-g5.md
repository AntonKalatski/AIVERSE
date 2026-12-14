# Motion Director — stage G5 handoff (2026-12-13): drag gizmos in the overlay through InputFlow

Branch `claude/project-thread-jxw6nw`. Area file: `docs/agents/motionweave.md` (Motion Director, Studio).

## What landed
- `motionDirectorModel.ts`: `planeView` (top X/Z and side X/Y fit + inverse), `overlayHandles`, `pickHandle`,
  `moveHandle` (only the view's two axes change, millimetre rounding, side view clamps to the ground, input not mutated).
  Root-space targets are not dragged in world views (they move with the character; edited in the inspector).
- `MotionDirectorPanel.tsx`: `DirectorView` top and side SVG views. Input goes through `createPanelInput`
  (`panel: motion_director`, one viewport per view, gesture-only): the DOM forwards samples, the native
  `studio.panelInput` owner resolves Select / Drag / Cancel with the user's InputFlow bindings. Select picks a target and
  selects its key in the timeline; a drag edits the local draft with the projection frozen at drag start; Cancel or
  focus/capture loss restores the document from before the drag.
- Capture `docs/evidence/motion-director-g5-gizmos.png` (target dragged in the top view, then raised in the side view;
  position fields updated, draft unsaved) and `docs/evidence/motion-director-g7-external-audit.png` (example external
  provider, dry-run report measured by Studio). Capture harness: temporary Vite entry with the real panel, Playwright
  shim forwarding `studio.op` to the headless `aiverse_modeling` workspace and a capture-only stand-in for the native
  panel input owner (press + 4 px = drag).

## Tests actually run
- `node --test tests/motionDirector.test.mjs` (new gizmo test), `npm run typecheck`, `npm run test:web`, `npm run build`: PASS.
- Not run: native Studio WebView on macOS/Windows (real InputFlow owner), Mac gate.
