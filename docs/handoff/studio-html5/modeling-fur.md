# 2026-12-13 · FUR in the Modeling workbench

Branch `feature/aiv20261213_fur`, implementation 9f3c05e9034467a2e6d3083d34427ea7d0916d36.
`apps/studio-web/src/panels/ModelingWorkbench.tsx` includes the new `ModelingFur.tsx` section.
The section submits full nodes through the existing revision-checked modeling_edit transaction.
Native Studio, typed bridge, save format and input routing are unchanged. See
`docs/agent-handoffs/modeling-fur-initial.md` for the CPU, MCP, Metal and preview results.

- npm run build (tsc --noEmit and Vite) passed using the external build mirror. Chunk size warning.
- npm run test:web stopped on the existing extensionless mockCloudBuild import. Running each
  suite separately with dependencies present passed dock, shell, fields, lighting, materials,
  graphs, scene, assets, bridge, human and history. Mock and facial failed native resolution.
  With a temporary node:module hook resolving missing relative .ts extensions and setting the
  JSON import attribute, the same suites passed 13 and 4 tests. No source changes to these modules.
- python3 -m unittest discover -s tools/studio -p 'test_*.py' -v ran 74, failed 3, skipped 1.
  Failures assert text for content paths in StudioScene, navigationFor in the scene viewport and
  reconcileSceneCapture ordering in StudioHost. The files and tests are unchanged from the base.
- CI, WKWebView and native walkthrough NOT RUN. The example captures show exported assets only.
  Next exercise add/update/remove, invalid fields, linked parameter editing and undo after reopen
  in wide and narrow Modeling docks. Verify the scene contract failures against the current main.

## 2026-12-13 · Clump and exposure controls

Implementation `2ceb7b9abf160181cab26aecb5aa5581343b370d` on `feature/aiv20261213_fur`.
`apps/studio-web/src/panels/ModelingFur.tsx` adds clump and exposure to
the existing node edit. The neutral default is zero for both fields.
`npm run build` passed in the external build mirror with a chunk size warning
after restoring the missing logo and editor schema in the mirror. Catalog
and persistence checks in `tests/modeling/fur_mcp.py` passed. The earlier
suite failures remain open. No new interactive or native Studio verification.
Next check that reopening the panel preserves fractional values and undo.

## 2026-12-13 · Visibility between locks

Implementation `ff021a1abd296ab698c6da753f2ad027e63bcec5` on `feature/aiv20261213_fur`.
`apps/studio-web/src/panels/ModelingFur.tsx` uses the existing modeling transaction for
occlusion, from zero to one. The external Studio Web mirror passed npm run build
with a chunk size warning. Catalog range and persistence passed the MCP fixture.
Native UI and the earlier unrelated Studio failures remain unverified. Next check
the field after undo and reopen in a narrow dock with the PC example.

## 2026-12-13 · Guard hair lift

Implementation `f3c1e718585be4d7fdae0dc9a7d5d3d97eb4cacd` on `feature/aiv20261213_fur`.
`apps/studio-web/src/panels/ModelingFur.tsx` includes guard lift in the existing
node edit transaction. Range 0 to 1, default zero. The external Studio Web
mirror passed npm run build with a chunk size warning. MCP catalog and
reopen checks passed. Native and interactive Studio checks are pending.
Next verify undo and reopen in the dock on the PC bear. Prior suite failures remain open.

## 2026-12-13 · Shadow receiver radius

Implementation `ab31e0f98b2fc0a94d7f23535ed84b1745a98ccc` on `feature/aiv20261213_fur`.
`apps/studio-web/src/panels/ModelingFur.tsx` includes the sun shadow diffusion
radius in metres in the existing node form. Zero keeps the old material.
The external mirror build passed after including the editor type data and brand
assets. MCP reopened the saved value and checked the GLB per LOD. Interactive
undo and the native inspector remain pending. See the modeling FUR handoff.

## 2026-12-13 · LOD0 lock width

Implementation `519490259b48ff41fe79068ed578085df5594447` on `feature/aiv20261213_fur`.
`apps/studio-web/src/panels/ModelingFur.tsx` includes lockWidth in the
existing node transaction, rejects widths exceeding length and displays
the curved lock count. Zero preserves the legacy geometry. The external
Studio Web mirror built with a chunk size warning. MCP passed undo, redo
and reopen. See `docs/evidence/modeling-fur-curved-locks-mac.json`.
Next test the dock interactively against the PC bear, including invalid
values, undo and reopen. Native inspector and prior suite issues remain open.

## 2026-12-13 · Three ends per curved lock

Implementation `1d4c74966c88b692e8b74a6755e41f26d29217f7` on `feature/aiv20261213_fur`.
The existing FUR panel in `apps/studio-web/src/panels/ModelingFur.tsx` now
uses StudioCheckbox for splitTips. The control is available for long
styles with positive width and a nonzero budget. The counter includes
four extra triangles per split lock at full detail. Existing node edits,
undo, persistence and MCP catalog apply. TypeScript and Vite passed
in the external mirror with a chunk size warning, 137 graph tests passed,
and server rendering checked counts and visibility. MCP checked persisted
state, undo, redo and exported counts. No live dock or native inspector
acceptance. Next verify those interactions in the native host.

### 2026-12-14 · Integration with Joints

`feature/aiv20261213_fur_integrate` at `633eabb12ae5f85bec5b47b84cfb65de55ec421a`
retains ModelingJointsPanel and ModelingFur in ModelingWorkbench.tsx.
Both catalog entries survive in Document.cpp. The existing studio.op edit
path and save format are unchanged. Mac Studio, TypeScript and Vite built.
Web 504 passed and five skipped. Studio Python 76 passed and one skipped.
The MCP FUR scenario passed creation, edit, undo, redo, reopening and export.
See `docs/evidence/modeling-fur-integration-mac.json` and the integration
section in `docs/agent-handoffs/modeling-fur-initial.md`.
Next check the controls on a selected node in the native dock, including
changing split tips, switching nodes, undo and reopening the document.
Native interaction and visual acceptance remain unverified.

### 2026-12-14 · Native WKWebView inspector check

Tested `38b435b805d7b6c16fe3cc139efd314033e3c379` on
`feature/aiv20261213_fur_integrate`. Built aiverse_studio and mounted
`apps/studio-web/src/panels/ModelingWorkbench.tsx` with its real ModelingFur
component and bridge in the Studio Mac dev WebView. A temporary page and
project exercised the controls. Confirmed nativeConnected before calling
studio.op. No bridge mock. This checks editing within the workbench, not
floating windows, docking or visual layout.

To repeat, use a temporary project and create two rigid box nodes. Give the
first a wavy coat with size 64, 64 tufts, lockWidth 0.006 and splitTips false.
Wait for the native preview image. Enable three tips, verify 288 extra triangles,
update, read revision 2 and verify splitTips. Select the second node and check
Add coat, then return to the first and check the saved value. Undo via
modeling_undo, remount the workbench and verify the toggle cleared. Redo via
modeling_redo, remount, and check revision 4 and the toggle. Remove the coat
and confirm the node no longer has fur. All passed. Results are in
`docs/evidence/modeling-fur-mac-nav-studio.log.txt`. Web tests 504 passed
and five skipped. Studio Python tests 76 passed and one skipped.
