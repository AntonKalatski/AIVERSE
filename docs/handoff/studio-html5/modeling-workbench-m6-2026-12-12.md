# Modeling workbench (modeling library M6) — 2026-12-12

- Panel: `apps/studio-web/src/panels/ModelingWorkbench.tsx` (+ layout-only `ModelingWorkbench.css`), shown in the
  Modeling tool panel instead of the raw operation list (toggle **Graph** / **Workbench** in `ToolPanel.tsx`).
- Uses Studio UI v1 components and `--au-*` tokens only. Native calls go through `studio.op` with the allowlisted
  modeling operations (`modeling_list/get/edit/undo/redo/catalog/preview/pick/gizmo/script`; the new ones are added
  to the `modeling` panel list in `apps/studio-native/StudioTools.h`).
- Preview pointer input: `createPanelInput` → `studio.panelInput` (owner `modeling`, viewport `modeling-preview`).
  Select → `modeling_pick`; drag (Orbit or no selection) changes yaw/pitch locally; drag with Move/Rotate/Scale →
  `modeling_gizmo`; undo/redo/delete → model history / node removal. No device-to-action decisions in the page.
- Checks run: `npx tsc --noEmit`, `npm run build` PASS. `tools/studio` unittest: 3 failures, identical on the
  unmodified tree (scene/reference-pin contracts, unrelated). NOT RUN: WKWebView/Mac screenshot, interactive QA.
- Next: screenshot in the native host; live parameter sliders that send `modeling_live_packet` to a paused play-test.
