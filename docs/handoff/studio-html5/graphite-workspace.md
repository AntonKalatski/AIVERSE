# Graphite workspace, 2026-12-13

Branch `feature/studio_graphite` from `06ba516f98ef80c0998a550f10c723a9d79a312d`.
Implementation `86c8634357137fa63a3b99d11767df587bff15eb`. Local stage, pending native acceptance.

## Scope

The Graphite default keeps saved themes. Window exposes the registered groups, quick picks and Maps.
The status shortcut enters the existing map catalog. The canonical bottom Assets stack collapses to a tab strip,
opens temporarily and can persist a pin by workspace. Custom layouts and detached tabs keep their own dock behavior.
Space is allocated through the split including temporary opens to respect the native scene rectangle.
Folder ranges, additive selection and descendant union use the native catalog. A visible unpinned Inspector can
host the selected asset settings. No new asset format, project save format, simulation state or renderer.
Shared graph controls add focus, branch tracing, compact previews and a minimap toggle when supported.
Specialized canvases still need separate acceptance. This stage does not redesign each domain form.

## Verification

* PASS `npm run typecheck`, `npm run build -- --outDir "$BUILD_ROOT/dist"` and `npm run test:web` in
  `apps/studio-web`. 461 passed, none skipped. The external dependency tree needed the already declared
  jsonc-parser 3.3.1. Vite still warns about bundle size. Scanned all nine output files for local paths.
* PASS `cmake --build "$BUILD_ROOT/native" --target aiverse_studio_panel_input_tests -j 4` followed by
  `ctest --test-dir "$BUILD_ROOT/native" -R studio_panel_input --output-on-failure`, one test passed.
* PASS Chromium Playwright on the production web preview. At 1440 × 900 the scene panel was 741 px tall closed
  and 559 px open. Pin survived reload, unpin and an outside click returned to 741 px. Checked Window → Assets
  in Russian, Window → Maps and the status shortcut from Types in English. At window widths 1024, 1130,
  1280, 1440 and 1600 the scene toolbar had zero horizontal overflow.
* PASS isolated component exercise with a test catalog and stubbed bridge replies. Verified Ctrl and Shift
  samples, parent plus child deduplication, two visible source folders and the Inspector portal. Checked
  1440 × 900 graph focus, restore, minimap toggle, hidden thumbnails and emphasis on three connected wires
  with one unrelated wire muted. Native intent resolution is covered separately in CTest.
* FAIL `python3 -m unittest discover -s tools/studio -p 'test_*.py'` ran 74, failed 3, skipped 1.
  Same failures on base Studio sources and test scripts from Git. The tests expect obsolete scene source strings
  in `test_real_scene_model_render_and_pick_share_instances`, `test_scene_camera_navigation_is_editor_only`
  and `test_capture_lifecycle_reconciles_external_edits_and_tool_switches`. No test exclusions were added.
* PASS structural `python3 tools/agents/check_feature.py docs/features/studio-graphite.json`.
  NOT RUN readiness, full native Studio, native captures, other desktop hosts, merged-tree Mac quick gate
  and hosted CI. This local branch has no CI run or publication. The desktop app did not register the
  additional checkout in the chat. Git has the branch and both stage commits.

## Next step

Build `aiverse_studio` against the web bundle in a dedicated compatible macOS build tree and open a project.
Check real WKWebView Ctrl-click versus the context menu, selecting directories during refresh, GPU viewport
picking after a resize, pin locks, native drop targets, focus over a live preview and maps in detached windows.
Record native captures and timings on large catalogs. Resolve the three baseline assertions with their owners
before running the readiness and integration gates.

## Affected paths

- `apps/studio-native/StudioPanelInput.h`
- `apps/studio-native/StudioPanelInputHost.h`
- `apps/studio-native/tests/StudioPanelInputTests.cpp`
- `apps/studio-web/src/App.tsx`
- `apps/studio-web/src/assetTree.ts`
- `apps/studio-web/src/components/AssetShelf.ts`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/components/NestedDockWorkspace.tsx`
- `apps/studio-web/src/components/StudioStatusBar.tsx`
- `apps/studio-web/src/graphs/GraphCanvas.tsx`
- `apps/studio-web/src/graphs/graphGeometry.ts`
- `apps/studio-web/src/locale.ts`
- `apps/studio-web/src/main.tsx`
- `apps/studio-web/src/panels/generated/ProjectPanel.tsx`
- `apps/studio-web/src/theme/appearance.ts`
- `apps/studio-web/src/theme/tokens.css`
- `apps/studio-web/src/types.ts`
- `apps/studio-web/src/ui/graphite.css`
- `apps/studio-web/src/ui/panelInput.ts`
- `apps/studio-web/tests/assetTree.test.mjs`
- `apps/studio-web/tests/graphFramework.test.mjs`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/agents/feature-policy.json`
- `docs/devlog/systems.json`
- `docs/enhanced-input.md`
- `docs/features/studio-graphite.json`
- `docs/studio-design-system.md`
- `skills/editor/studio-ui/SKILL.md`
- `skills/ui/aiverse-input/SKILL.md`

## Inspector and Hierarchy follow-up, 2026-12-13

Local branch `feature/studio_graphite`, implementation `4accec832998045debd1cd727086e396f282d3a2` on aa5d774426.
Integrated axis handles, compact numeric controls and responsive labels share the existing property editor.
A tree icon in the search toolbar hosts the native grouping select, including project choices.
The scene placeholder uses the theme canvas color in Graphite. No native rectangle changes, action changes,
project serialization changes, new packages or API changes.

* PASS `npm run build -- --outDir "$BUILD_ROOT/dist"` (includes typecheck) and `npm run test:web` (461/461).
  The large bundle warning remains. Nine generated files checked for path privacy.
* PASS Playwright on the served build. With a 237 px Inspector, each numeric input grew from 23 to 53 px.
  Verified -123.45 fits from 191 to 332 px at sampled widths, a 28 px single row at 298 px,
  and no horizontal Inspector or Hierarchy toolbar overflow through 416 px. Checked Enter, Escape,
  Tab and dragging Y from 0 to 1.9. Verified Type, Owner then type, search, reset to Scene order and
  localized Russian options. Hierarchy list starts at the toolbar edge, reclaiming the previous 32 px.
  Graphite preview canvas computed to rgb(16, 17, 18) without a gradient.
* FAIL `python3 -m unittest discover -s tools/studio -p 'test_*.py'` ran 74 with the same three baseline
  failures listed above and one skip. PASS `python3 tools/agents/check_feature.py docs/features/studio-graphite.json`.
* NOT RUN hosted CI, native WebView, merged-tree Mac quick gate or release. Local UI stage only.
  Next verify the grouping picker with a native project supplying custom groups, locked fields, mixed
  values and scaled controls in WKWebView before full host acceptance.

Changed files

- `apps/studio-web/src/components/PropertyField.tsx`
- `apps/studio-web/src/locale.ts`
- `apps/studio-web/src/panels/HierarchyPanel.css`
- `apps/studio-web/src/panels/HierarchyPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/styles.css`
- `apps/studio-web/src/theme/tokens.css`
- `apps/studio-web/src/ui/graphite.css`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/devlog/systems.json`
- `docs/features/studio-graphite.json`
- `docs/studio-design-system.md`

## Browser Transform model, 2026-12-13

Local branch `feature/studio_graphite`, implementation `41fee9b4f19852310229bc994969f4733ffe57e8` on 5041040fa3.
Demo entities now expose an optional inspector-level enabled flag and nine transform axes based on the
native map entity schema. The duplicate demo tooltip is gone. Demo history captures the field map and
selection together so an inspector refresh after undo or a pinned edit reads the restored values.
Existing desktop hosts can omit the flag. Component enabled fields, native editing, project formats
and renderer behavior are unchanged.

* PASS `npm run build -- --outDir "$BUILD_ROOT/dist"` and `npm run test:web` (463 passed).
  Two new tests exercise entity versus transform field ownership, selection, inactive entity edits,
  undo and redo. Vite bundle size warning persists. Nine output files passed local path checks.
* PASS visual check in the open browser preview. Main Camera shows its initial Y and Z coordinates.
  Environment shows Enabled above Transform, all three rows with XYZ and no redundant info badge.
* FAIL `python3 -m unittest discover -s tools/studio -p 'test_*.py'` ran 74, same three baseline
  failures as above and one skip. PASS structural `python3 tools/agents/check_feature.py docs/features/studio-graphite.json`.
* NOT RUN hosted CI, native WebView and Mac quick integration gate. Local preview only.
  Next verify the Inspector in a real project with native lights, ordinary map entities and read-only
  fields. Keep native fields driven by the host schema.

Changed files

- `apps/studio-web/src/mock.ts`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/types.ts`
- `apps/studio-web/tests/mock.test.mjs`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/devlog/systems.json`
- `docs/features/studio-graphite.json`
- `docs/studio-design-system.md`

## 2026-12-13 · Metal selection and Inspector notes

Branch `feature/studio_graphite` at `8526df3185cb84d69f8b41d294f446a059e1888a`.

* PASS portable Release `aiverse_studio` on macOS, 9 matching web files, 131 app files checked for private paths.
  The first non-portable build was interrupted to enable path stripping. Generic prefix literals in the executable
  terminate immediately and contain no local path.
* PASS `npm run build` (large bundle warning), `npm run test:web` (463), Studio Python discovery (76),
  structural feature check and diff check.
* Native UI on a disposable Triplanar stone copy with duplicate textures under Textures/Stone. Selected sculpt
  shows Position 10/0/10, Rotation 0/0/0 and Scale 1/1/1. The Mesh Renderer header exposes its rule note
  and read-only mesh. Type grouping and restore worked. Shift and Command combined three folders into
  three distinct files. A Metal pick returned from texture settings to the same sculpt and closed the temporary
  drawer. Pin retained the drawer. Lock retained texture details through another pick.
* FAIL Ctrl-click did not change selection on macOS and thumbnails painted over captions in WebKit.
  CTest passed 8/9. studio_session expects four example widgets but StudioLuaPanel now creates a fifth
  preview3d widget. Next correct the example assertion, handle Mac context clicks once and contain thumbnails.
  Hosted CI, other desktop hosts and merged-tree quick gate pending.

Changed files

- `apps/studio-web/src/components/AssetShelf.ts`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/devlog/systems.json`
- `docs/features/studio-graphite.json`
- `docs/studio-design-system.md`
- `tools/studio/test_reference_pin_zoom.py`
- `tools/studio/test_scene_tools.py`

## 2026-12-13 · Folder selection and thumbnail follow-up

Branch `feature/studio_graphite` at `c4c2038d37814accf87657355320b355a2606872`.

* PASS native Graphite Preview on macOS, 1440 × 900. On restart the Assets pin stayed on.
  Ctrl-click added and removed the nested Stone folder without duplicates. Selecting materials and
  Textures returned three files. Ctrl-click in WebKit now forwards the modified context event once
  through the native list selection owner. The first CSS containment pass prevented overlap but left
  small previews. The final pass fits square textures to the available height above both captions.
  With sculpt selected, all five Inspector views fit on a single row in the default right dock.
* PASS Release Studio with the latest web bundle, 9 dist files compared and 131 app files checked.
  The application ran with a dedicated test identity on a local copy of demos/model-triplanar.
  PASS npm build and 463 web tests. Vite still reports a large chunk. PASS 76 Studio Python checks
  against that bundle and 9 focused CTests including studio_session. The Lua example test checks all
  five widgets, including the independent 3D preview, and still checks both gizmos.
* Reproducible command and results in `docs/evidence/studio-graphite-1213.json` and
  `docs/evidence/studio-graphite-1213.log.txt`. Structural feature check passed.
* NOT RUN hosted CI, Windows, Linux, large project timing and merged-tree Mac quick gate.
  Next verify those environments and record release captures before main integration.

Changed files

- `apps/studio-native/tests/StudioSessionTests.cpp`
- `apps/studio-web/src/components/AssetsPanel.css`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/devlog/systems.json`
- `docs/features/studio-graphite.json`

## 2026-12-13 · Tab placement and shared property rows

Branch `feature/studio_graphite` at `697b8f3e305ecb71e3cf6293617b4b96997cb85c`.

* Reproduced Project dropped on Inspector opening a full-width top row. The former perimeter zone covered the tab strip. Hit-test tab insertion by midpoint, use the body for stacking or local splits, and reserve four explicit handles for workspace splits. Compute the preview from the resulting dock tree after empty stacks disappear. Guard invalid splits and support one-step layout undo only while the result is current. No scene history or layout format changes.
* Route desktop tab drags via the existing panel InputFlow host. Preserve button state in WebKit, flush the last motion before release and discard stale replies on capture loss. The browser preview uses the same placement rules with native HTML drag and drop.
* Standard Inspector components share propertyRows and PropertyVector. Numeric axes group by consistent labels, keys or explicit descriptors. Cover 2–4 axes, units, limits, mixed values, locks, ambiguous labels, independent numeric fields and menu fields. Custom editors retain their own layouts.
* PASS macOS Release Studio build, web production build and staged assets. The prior close crash (signal 11 in the gamepad timer) no longer reproduced after retaining the main window and invalidating both timers on close. Exit 0, relaunched successfully.
* PASS native macOS WebKit and Metal preview at 1440 × 900 on a disposable Triplanar stone sample. Project inserted before Inspector, empty strip insertion and both reorder directions worked. Split below Inspector and merged back via the center. Verified single-click undo after tab insertion, local split and full-height right split. Confirmed Hierarchy and the previous layout returned. Selected sculpt and checked Position (10, 0, 10), Rotation (0, 0, 0) and Scale (1, 1, 1). Additional component descriptors and cancellation covered by automated tests.
* PASS clean commit report docs/evidence/studio-graphite-dock-1213.json with 473 web, 76 Python and 9 focused native tests. Existing chunk-size and WKProcessPool deprecation warnings remain.
* NOT RUN hosted CI, Windows, Linux, large project timing and merged-tree Mac quick gate. Next check those targets, verify drag feedback and capture release frames before integration.

Changed files

- `apps/studio-native/mac/Main.mm`
- `apps/studio-web/src/App.tsx`
- `apps/studio-web/src/components/NestedDockWorkspace.css`
- `apps/studio-web/src/components/NestedDockWorkspace.tsx`
- `apps/studio-web/src/components/PropertyVector.tsx`
- `apps/studio-web/src/components/StudioStatusBar.tsx`
- `apps/studio-web/src/components/useDockDrag.tsx`
- `apps/studio-web/src/dockPlacement.ts`
- `apps/studio-web/src/locale.ts`
- `apps/studio-web/src/nativeOverlay.ts`
- `apps/studio-web/src/nestedDock.ts`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/propertyLogic.ts`
- `apps/studio-web/src/ui/compact-shell.css`
- `apps/studio-web/src/ui/first-concept.css`
- `apps/studio-web/src/ui/graphite.css`
- `apps/studio-web/src/ui/panelInput.ts`
- `apps/studio-web/tests/markupPanelInput.test.mjs`
- `apps/studio-web/tests/nested-dock.mjs`
- `apps/studio-web/tests/propertyLogic.test.mjs`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/devlog/systems.json`
- `docs/enhanced-input.md`
- `docs/features/studio-graphite.json`
- `docs/studio-design-system.md`
- `skills/editor/studio-ui/SKILL.md`
- `skills/ui/aiverse-input/SKILL.md`

## 2026-12-13 · Fast resize, renderer references and local axes

Branch `feature/studio_graphite` at `e382dcadf938e26cf389f4b8844d3738c3a790f2`.

* Docked and floating layouts share the same divider. Preserve the grab offset, preview the ratio locally at display rate and persist the release. Folder width uses the same capture. A synthetic host stall with 500 moves kept press, final held position and release. Browser range and desktop loss paths have separate regression coverage.
* The previous native OS drag trial left the material unchanged over the embedded scene. The panel host now resolves in-window reference drags. A model can still be placed through StudioHost::placeAsset. Folder drops still enter the move review. Mesh and material assignments use the existing setProperty owner. Inherited references create a per-entity override without writing rules. Type-owned procedural shapes need a mesh before accepting a material.
* PASS macOS WebKit and Metal, 1440 × 900 on a disposable Triplanar copy. Dragged the left divider from 19% to 59%, the right from 74% to 35%, the bottom from 74% to 29%, and the folder divider from 170 to 511 px. All returned to their starting positions by dragging back. A rotated Y=45° model followed its local X from (10, 0, 10) to (11.4643, 0, 8.5357). World X then moved to (13.5345, 0, 8.5357). Rendering, hit testing and movement share the cached frame. Scale stays local.
* PASS material chooser and paste, rejected invalid model path, valid catalog model paste, direct model and material drops across Metal, folder move review then Cancel, and model drop onto the ground creating a second entity. Saved and reopened the fixture with both references intact. The first object-to-slot trial exposed an empty named slot hiding the common material. Fixed precedence and verified a Hierarchy drop assigned copper to the second object's named slot. Edit menu Undo restored the default. Left the disposable review scene at Y=45° with Local active.
* PASS production web build and portable Release desktop build. Updated two source contracts for typed references and reran the suites. Clean commit report docs/evidence/studio-graphite-fields-1213.json covers 479 web tests, 77 Python checks and 13 focused native tests. Existing chunk-size warning remains.
* PASS standalone MCP registry audit for tools/list and mcp_registry. NOT RUN renderer mutation through MCP, cross-window resource transfer, hosted CI, Windows, Linux, large scenes or merged-tree Mac quick gate. Next check those workflows and release captures before integration.

Changed files

- `apps/studio-native/StudioHost.cpp`
- `apps/studio-native/StudioScene.cpp`
- `apps/studio-native/StudioSession.cpp`
- `apps/studio-native/tests/StudioSessionTests.cpp`
- `apps/studio-web/src/components/AssetReferencePicker.css`
- `apps/studio-web/src/components/AssetReferencePicker.tsx`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/components/EntityReferencePicker.tsx`
- `apps/studio-web/src/components/NestedDockWorkspace.css`
- `apps/studio-web/src/components/NestedDockWorkspace.tsx`
- `apps/studio-web/src/components/PropertyField.tsx`
- `apps/studio-web/src/components/SceneToolbar.tsx`
- `apps/studio-web/src/panels/HierarchyPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/panels/MaterialsPanel.tsx`
- `apps/studio-web/src/panels/inspectorActions.ts`
- `apps/studio-web/src/propertyLogic.ts`
- `apps/studio-web/src/referenceLogic.ts`
- `apps/studio-web/src/types.ts`
- `apps/studio-web/src/ui/panelInput.ts`
- `apps/studio-web/src/ui/useReferenceDrag.ts`
- `apps/studio-web/src/ui/useSplitter.ts`
- `apps/studio-web/tests/assetTree.test.mjs`
- `apps/studio-web/tests/markupPanelInput.test.mjs`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/devlog/systems.json`
- `docs/enhanced-input.md`
- `docs/features/studio-graphite.json`
- `docs/studio-design-system.md`
- `skills/editor/studio-ui/SKILL.md`
- `skills/ui/aiverse-input/SKILL.md`
- `tools/studio/test_reference_pin_zoom.py`
- `tools/studio/test_scene_tools.py`

## 2026-12-13 · Reference previews and location

Branch `feature/studio_graphite` at `c5c86e61c8f398b4ac27773a53146fa1a74677b3`.

Shared asset fields now display native image and model thumbnails. The material swatch approximates color, roughness, metallic and an unambiguous sRGB texture, including repeated triplanar samples. It does not evaluate arbitrary shader graphs. Choosing a preview opens the typed picker. The folder button follows exact identifiers, inherited slot values and project model paths. Inline materials without a separate file route to Materials. No search action changes scene selection or edits project data.

Mac desktop checks used disposable Triplanar copies. Verified model-copy.glb in a closed shelf, copper through an inherited slot, pinned navigation, changing the wildcard to brass, disabling location for the built-in sphere and locating models/sculpt.glb in Project files. The first cold project model retained its placeholder despite a cached PNG. Added bounded cache recovery and regression tests for early events, quiet frames, stale replies and failed renders. On a clean profile the final native capture showed the rendered sculpt in Mesh and the textured stone in both the field and the selected shelf tile. The same object remained in the inspector.

The production web build and portable Mac Studio build succeeded. The feature commit report covers 487 web tests, 77 Studio tool tests and 13 focused native checks. Other desktop hosts, hosted CI, MCP parity and the merged-tree Mac quick gate remain open. Next verify detached windows and the integration gates before squash.

Changed files

- `apps/studio-native/StudioHost.cpp`
- `apps/studio-native/StudioScene.cpp`
- `apps/studio-web/src/App.tsx`
- `apps/studio-web/src/assetNavigation.ts`
- `apps/studio-web/src/components/AssetReferencePicker.css`
- `apps/studio-web/src/components/AssetReferencePicker.tsx`
- `apps/studio-web/src/components/AssetThumb.tsx`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/components/ProjectDirectory.tsx`
- `apps/studio-web/src/components/PropertyField.tsx`
- `apps/studio-web/src/components/ReferencePreview.tsx`
- `apps/studio-web/src/components/ReferenceProvider.tsx`
- `apps/studio-web/src/components/thumbnailCache.ts`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/panels/MaterialsPanel.tsx`
- `apps/studio-web/src/propertyLogic.ts`
- `apps/studio-web/src/referenceLogic.ts`
- `apps/studio-web/tests/assetTree.test.mjs`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/devlog/systems.json`
- `docs/features/studio-graphite.json`

## 2026-12-13 · Integration with current Studio

Branch `codex/graphite-main-1213` at `cf7b70b26841ebe4748e2e091af5137e6d6e9ef6`.

Squash candidate `ff86a8da36` combines the Studio feature through `8bfe6384bb` with `e24d90f47b`. Included upstream WebGPU adjustment `f13f02e52e` on this integration branch. Kept the new XR and voice handoffs, the Studio interaction notes and both groups of roadmap registrations. The redesigned hierarchy retains collaboration selection.

The production web build passed. Existing portable Metal host with the combined web bundle captured both Triplanar stone window states through view_screenshot. The project frame in docs/devlog/media/2026-12-13-studio-graphite/inspector.png shows the selected material and object together. Site check passed with 236 entries. Editor-only demo exception applies. The standalone MCP probe passed with the previous portable server. Its global registry audit does not match the newer core. Rerun with the combined server.

FAILED npm run test:web in the combined checkout. Node could not resolve the extensionless mockCloudBuild import in apps/studio-web/src/mock.ts. Follow up with explicit ES module imports for the cloud and collaboration browser mocks, then retest. Mac quick gate running. Windows and Linux native runs not performed. Studio-specific hosted workflows are disabled.

Changed files

- `apps/studio-native/StudioHost.cpp`
- `apps/studio-native/StudioPanelInput.h`
- `apps/studio-native/StudioPanelInputHost.h`
- `apps/studio-native/StudioScene.cpp`
- `apps/studio-native/StudioSession.cpp`
- `apps/studio-native/mac/Main.mm`
- `apps/studio-native/tests/StudioPanelInputTests.cpp`
- `apps/studio-native/tests/StudioSessionTests.cpp`
- `apps/studio-web/src/App.tsx`
- `apps/studio-web/src/assetNavigation.ts`
- `apps/studio-web/src/assetTree.ts`
- `apps/studio-web/src/components/AssetReferencePicker.css`
- `apps/studio-web/src/components/AssetReferencePicker.tsx`
- `apps/studio-web/src/components/AssetShelf.ts`
- `apps/studio-web/src/components/AssetThumb.tsx`
- `apps/studio-web/src/components/AssetsPanel.css`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/components/EntityReferencePicker.tsx`
- `apps/studio-web/src/components/NestedDockWorkspace.css`
- `apps/studio-web/src/components/NestedDockWorkspace.tsx`
- `apps/studio-web/src/components/ProjectDirectory.tsx`
- `apps/studio-web/src/components/PropertyField.tsx`
- `apps/studio-web/src/components/PropertyVector.tsx`
- `apps/studio-web/src/components/ReferencePreview.tsx`
- `apps/studio-web/src/components/ReferenceProvider.tsx`
- `apps/studio-web/src/components/SceneToolbar.tsx`
- `apps/studio-web/src/components/StudioStatusBar.tsx`
- `apps/studio-web/src/components/thumbnailCache.ts`
- `apps/studio-web/src/components/useDockDrag.tsx`
- `apps/studio-web/src/dockPlacement.ts`
- `apps/studio-web/src/graphs/GraphCanvas.tsx`
- `apps/studio-web/src/graphs/graphGeometry.ts`
- `apps/studio-web/src/locale.ts`
- `apps/studio-web/src/main.tsx`
- `apps/studio-web/src/mock.ts`
- `apps/studio-web/src/nativeOverlay.ts`
- `apps/studio-web/src/nestedDock.ts`
- `apps/studio-web/src/panels/HierarchyPanel.css`
- `apps/studio-web/src/panels/HierarchyPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/panels/MaterialsPanel.tsx`
- `apps/studio-web/src/panels/generated/ProjectPanel.tsx`
- `apps/studio-web/src/panels/inspectorActions.ts`
- `apps/studio-web/src/propertyLogic.ts`
- `apps/studio-web/src/referenceLogic.ts`
- `apps/studio-web/src/styles.css`
- `apps/studio-web/src/theme/appearance.ts`
- `apps/studio-web/src/theme/tokens.css`
- `apps/studio-web/src/types.ts`
- `apps/studio-web/src/ui/compact-shell.css`
- `apps/studio-web/src/ui/first-concept.css`
- `apps/studio-web/src/ui/graphite.css`
- `apps/studio-web/src/ui/panelInput.ts`
- `apps/studio-web/src/ui/useReferenceDrag.ts`
- `apps/studio-web/src/ui/useSplitter.ts`
- `apps/studio-web/tests/assetTree.test.mjs`
- `apps/studio-web/tests/graphFramework.test.mjs`
- `apps/studio-web/tests/graphiteProfile.mjs`
- `apps/studio-web/tests/markupPanelInput.test.mjs`
- `apps/studio-web/tests/mock.test.mjs`
- `apps/studio-web/tests/nested-dock.mjs`
- `apps/studio-web/tests/propertyLogic.test.mjs`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/agents/feature-policy.json`
- `docs/devlog/entries/2026-12-13-studio-graphite.json`
- `docs/devlog/live/entries.json`
- `docs/devlog/live/site.json`
- `docs/devlog/media/2026-12-13-studio-graphite/inspector.png`
- `docs/devlog/media/2026-12-13-studio-graphite/scene.png`
- `docs/devlog/systems.json`
- `docs/enhanced-input-agent-handoff.md`
- `docs/enhanced-input.md`
- `docs/evidence/studio-graphite-1213.json`
- `docs/evidence/studio-graphite-1213.log.txt`
- `docs/evidence/studio-graphite-dock-1213.json`
- `docs/evidence/studio-graphite-dock-1213.log.txt`
- `docs/evidence/studio-graphite-fields-1213.json`
- `docs/evidence/studio-graphite-fields-1213.log.txt`
- `docs/evidence/studio-graphite-thumbs-1213.json`
- `docs/evidence/studio-graphite-thumbs-1213.log.txt`
- `docs/features/studio-graphite.json`
- `docs/handoff/studio-html5/graphite-workspace.md`
- `docs/studio-design-system.md`
- `skills/editor/studio-ui/SKILL.md`
- `skills/ui/aiverse-input/SKILL.md`
- `tools/studio/graphite_mcp.py`
- `tools/studio/test_reference_pin_zoom.py`
- `tools/studio/test_scene_tools.py`

## 2026-12-13 · Browser import verification

Branch `codex/graphite-main-1213` at `45ae5e5080c11717cffb6163b0d5dc74bf901b01`.

Explicit module extensions and a JSON import attribute allow Node to load the same demo used by Vite. Production web build succeeded. PASS 15 mock tests, 492 of 497 web tests with five native collaboration checks skipped until the interop host builds. PASS all 77 Python Studio tests and site check on 236 entries. See docs/evidence/graphite-integration-web-esm-1213.json for commands and raw results.

Performance smoke on the Mac during the parallel native build, Node with exposed GC. Five warmups and 50 measured iterations. Computing a 1,000-node graph with a moved node, its port index and a 999-link branch took 0.89 ms median and 1.55 ms p95. Filtering and sorting three selected folders from 10,000 files across 100 folders took 4.13 ms median and 16.88 ms p95. Peak sampled JS heap growth 6.67 and 7.98 MiB respectively. The graph computation fits inside a 16.7 ms frame in this measurement. Folder changes are discrete, not per-frame. The list operation can exceed one frame under load. Maps and arrays are rebuilt per query or changed graph. No GPU compute change. This measures the data model only, excluding WebKit layout, catalog I/O and GPU thumbnail latency.

Next run the combined native server audit, the collaboration tests and Mac quick suite. The local macOS verification scope covers native Metal with the HTML5 interface. The hosted Studio-specific validation and desktop workflows were disabled. No changes were made to workflow settings. Windows and Linux remain unverified.

Changed files

- `apps/studio-web/src/mock.ts`
- `apps/studio-web/src/mockCloudBuild.ts`
- `docs/features/studio-graphite.json`

## 2026-12-13 · Combined host and collaboration checks

Branch `codex/graphite-main-1213` at `c9196e03d571ff7062a2031ffb9ac4de55305b1e`.

Included the upstream WebGPU documentation through `2730b18d7f`. Feature work in `ff86a8da36` and `45ae5e5080` is unchanged.

PASS 497 of 497 Studio web tests, including all browser collaboration checks with aiverse_collab_web_host. PASS the combined aiversemcp server tools/list and mcp_registry audit against docs/features/studio-graphite.json. Ran tools/studio/graphite_mcp.py on a disposable Triplanar copy. Verified material_list identity, map_open, entity_update of the StaticModel component block, map_get, undo, redo, map_save, and reopen in a second process. This tests map serialization through existing operations. Picker validation and native image presentation are exercised in Studio. The earlier portable server was replaced for these checks. Contract routing, layer audit and genre registry passed. Commands and outputs are in docs/evidence/graphite-studio-native-1213.json and its log.

Site build generated both language variants, the Studio diary and system cards, roadmap item and devlog data. Both frames were byte-identical to their source captures. Remaining gate is the Mac quick suite and publication after the single main commit.

Changed files

- `docs/webgpu.md`

## 2026-12-13 · Roadmap correction and panel input API coverage

Branch `codex/graphite-main-1213` at `9c11f73f5eeef07a13eb8ad396b91c969ecfe529`.

The workspace entry belongs to Studio. Moved it out of Build and regenerated the site feed. On 2730b18d7faebebbece26c34e060b29d124e657a the unmodified registry has 160 roadmap errors. After the move the workspace passed strict per-manifest validation with Git evidence. The combined audit also identified three panel input API paths requiring their existing owner record.

Built aiverse_enhanced_input_config_tests from tests/libraries. Ran it and aiverse_studio_panel_input_tests from the combined build plus the seven markupPanelInput tests. PASS modifiers through InputFlow, separate owners, profile round trip, focus loss and release at the final position after 500 moves with the host blocked. See docs/evidence/graphite-input-1213.json. No changes to profile storage or bindings. Next check both manifests and finish Mac CTest.

Changed files

- `apps/studio-native/StudioHost.cpp`
- `apps/studio-native/StudioPanelInput.h`
- `apps/studio-native/StudioPanelInputHost.h`
- `apps/studio-native/StudioScene.cpp`
- `apps/studio-native/StudioSession.cpp`
- `apps/studio-native/mac/Main.mm`
- `apps/studio-native/tests/StudioPanelInputTests.cpp`
- `apps/studio-native/tests/StudioSessionTests.cpp`
- `apps/studio-web/src/App.tsx`
- `apps/studio-web/src/assetNavigation.ts`
- `apps/studio-web/src/assetTree.ts`
- `apps/studio-web/src/components/AssetReferencePicker.css`
- `apps/studio-web/src/components/AssetReferencePicker.tsx`
- `apps/studio-web/src/components/AssetShelf.ts`
- `apps/studio-web/src/components/AssetThumb.tsx`
- `apps/studio-web/src/components/AssetsPanel.css`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/components/EntityReferencePicker.tsx`
- `apps/studio-web/src/components/NestedDockWorkspace.css`
- `apps/studio-web/src/components/NestedDockWorkspace.tsx`
- `apps/studio-web/src/components/ProjectDirectory.tsx`
- `apps/studio-web/src/components/PropertyField.tsx`
- `apps/studio-web/src/components/PropertyVector.tsx`
- `apps/studio-web/src/components/ReferencePreview.tsx`
- `apps/studio-web/src/components/ReferenceProvider.tsx`
- `apps/studio-web/src/components/SceneToolbar.tsx`
- `apps/studio-web/src/components/StudioStatusBar.tsx`
- `apps/studio-web/src/components/thumbnailCache.ts`
- `apps/studio-web/src/components/useDockDrag.tsx`
- `apps/studio-web/src/dockPlacement.ts`
- `apps/studio-web/src/graphs/GraphCanvas.tsx`
- `apps/studio-web/src/graphs/graphGeometry.ts`
- `apps/studio-web/src/locale.ts`
- `apps/studio-web/src/main.tsx`
- `apps/studio-web/src/mock.ts`
- `apps/studio-web/src/mockCloudBuild.ts`
- `apps/studio-web/src/nativeOverlay.ts`
- `apps/studio-web/src/nestedDock.ts`
- `apps/studio-web/src/panels/HierarchyPanel.css`
- `apps/studio-web/src/panels/HierarchyPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/panels/MaterialsPanel.tsx`
- `apps/studio-web/src/panels/generated/ProjectPanel.tsx`
- `apps/studio-web/src/panels/inspectorActions.ts`
- `apps/studio-web/src/propertyLogic.ts`
- `apps/studio-web/src/referenceLogic.ts`
- `apps/studio-web/src/styles.css`
- `apps/studio-web/src/theme/appearance.ts`
- `apps/studio-web/src/theme/tokens.css`
- `apps/studio-web/src/types.ts`
- `apps/studio-web/src/ui/compact-shell.css`
- `apps/studio-web/src/ui/first-concept.css`
- `apps/studio-web/src/ui/graphite.css`
- `apps/studio-web/src/ui/panelInput.ts`
- `apps/studio-web/src/ui/useReferenceDrag.ts`
- `apps/studio-web/src/ui/useSplitter.ts`
- `apps/studio-web/tests/assetTree.test.mjs`
- `apps/studio-web/tests/graphFramework.test.mjs`
- `apps/studio-web/tests/graphiteProfile.mjs`
- `apps/studio-web/tests/markupPanelInput.test.mjs`
- `apps/studio-web/tests/mock.test.mjs`
- `apps/studio-web/tests/nested-dock.mjs`
- `apps/studio-web/tests/propertyLogic.test.mjs`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/agents/feature-policy.json`
- `docs/devlog/entries/2026-12-13-studio-graphite.json`
- `docs/devlog/live/entries.json`
- `docs/devlog/live/site.json`
- `docs/devlog/media/2026-12-13-studio-graphite/inspector.png`
- `docs/devlog/media/2026-12-13-studio-graphite/scene.png`
- `docs/devlog/systems.json`
- `docs/enhanced-input-agent-handoff.md`
- `docs/enhanced-input.md`
- `docs/evidence/graphite-integration-web-esm-1213.json`
- `docs/evidence/graphite-integration-web-esm-1213.log.txt`
- `docs/evidence/graphite-studio-native-1213.json`
- `docs/evidence/graphite-studio-native-1213.log.txt`
- `docs/evidence/studio-graphite-1213.json`
- `docs/evidence/studio-graphite-1213.log.txt`
- `docs/evidence/studio-graphite-dock-1213.json`
- `docs/evidence/studio-graphite-dock-1213.log.txt`
- `docs/evidence/studio-graphite-fields-1213.json`
- `docs/evidence/studio-graphite-fields-1213.log.txt`
- `docs/evidence/studio-graphite-thumbs-1213.json`
- `docs/evidence/studio-graphite-thumbs-1213.log.txt`
- `docs/features/studio-graphite.json`
- `docs/handoff/studio-html5/graphite-workspace.md`
- `docs/studio-design-system.md`
- `skills/editor/studio-ui/SKILL.md`
- `skills/ui/aiverse-input/SKILL.md`
- `tools/studio/graphite_mcp.py`
- `tools/studio/test_reference_pin_zoom.py`
- `tools/studio/test_scene_tools.py`

## 2026-12-13 · Panel integration metadata validation

Branch `codex/graphite-main-1213` at `0638cb0eb15b57329ca889186682e48053a8a724`.

The native and browser tests passed. Strict validation of the panel input record found a missing consumer ID in studio_panels. AssetsPanel.tsx invokes studio.panelInput with panel assets and viewport folders. Add that consumer and repeat the two readiness checks and the audit against main.

Changed files

- `apps/studio-native/StudioHost.cpp`
- `apps/studio-native/StudioPanelInput.h`
- `apps/studio-native/StudioPanelInputHost.h`
- `apps/studio-native/StudioScene.cpp`
- `apps/studio-native/StudioSession.cpp`
- `apps/studio-native/mac/Main.mm`
- `apps/studio-native/tests/StudioPanelInputTests.cpp`
- `apps/studio-native/tests/StudioSessionTests.cpp`
- `apps/studio-web/src/App.tsx`
- `apps/studio-web/src/assetNavigation.ts`
- `apps/studio-web/src/assetTree.ts`
- `apps/studio-web/src/components/AssetReferencePicker.css`
- `apps/studio-web/src/components/AssetReferencePicker.tsx`
- `apps/studio-web/src/components/AssetShelf.ts`
- `apps/studio-web/src/components/AssetThumb.tsx`
- `apps/studio-web/src/components/AssetsPanel.css`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/components/EntityReferencePicker.tsx`
- `apps/studio-web/src/components/NestedDockWorkspace.css`
- `apps/studio-web/src/components/NestedDockWorkspace.tsx`
- `apps/studio-web/src/components/ProjectDirectory.tsx`
- `apps/studio-web/src/components/PropertyField.tsx`
- `apps/studio-web/src/components/PropertyVector.tsx`
- `apps/studio-web/src/components/ReferencePreview.tsx`
- `apps/studio-web/src/components/ReferenceProvider.tsx`
- `apps/studio-web/src/components/SceneToolbar.tsx`
- `apps/studio-web/src/components/StudioStatusBar.tsx`
- `apps/studio-web/src/components/thumbnailCache.ts`
- `apps/studio-web/src/components/useDockDrag.tsx`
- `apps/studio-web/src/dockPlacement.ts`
- `apps/studio-web/src/graphs/GraphCanvas.tsx`
- `apps/studio-web/src/graphs/graphGeometry.ts`
- `apps/studio-web/src/locale.ts`
- `apps/studio-web/src/main.tsx`
- `apps/studio-web/src/mock.ts`
- `apps/studio-web/src/mockCloudBuild.ts`
- `apps/studio-web/src/nativeOverlay.ts`
- `apps/studio-web/src/nestedDock.ts`
- `apps/studio-web/src/panels/HierarchyPanel.css`
- `apps/studio-web/src/panels/HierarchyPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/panels/MaterialsPanel.tsx`
- `apps/studio-web/src/panels/generated/ProjectPanel.tsx`
- `apps/studio-web/src/panels/inspectorActions.ts`
- `apps/studio-web/src/propertyLogic.ts`
- `apps/studio-web/src/referenceLogic.ts`
- `apps/studio-web/src/styles.css`
- `apps/studio-web/src/theme/appearance.ts`
- `apps/studio-web/src/theme/tokens.css`
- `apps/studio-web/src/types.ts`
- `apps/studio-web/src/ui/compact-shell.css`
- `apps/studio-web/src/ui/first-concept.css`
- `apps/studio-web/src/ui/graphite.css`
- `apps/studio-web/src/ui/panelInput.ts`
- `apps/studio-web/src/ui/useReferenceDrag.ts`
- `apps/studio-web/src/ui/useSplitter.ts`
- `apps/studio-web/tests/assetTree.test.mjs`
- `apps/studio-web/tests/graphFramework.test.mjs`
- `apps/studio-web/tests/graphiteProfile.mjs`
- `apps/studio-web/tests/markupPanelInput.test.mjs`
- `apps/studio-web/tests/mock.test.mjs`
- `apps/studio-web/tests/nested-dock.mjs`
- `apps/studio-web/tests/propertyLogic.test.mjs`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/agents/feature-policy.json`
- `docs/devlog/entries/2026-12-13-studio-graphite.json`
- `docs/devlog/live/entries.json`
- `docs/devlog/live/site.json`
- `docs/devlog/media/2026-12-13-studio-graphite/inspector.png`
- `docs/devlog/media/2026-12-13-studio-graphite/scene.png`
- `docs/devlog/systems.json`
- `docs/enhanced-input-agent-handoff.md`
- `docs/enhanced-input.md`
- `docs/evidence/graphite-input-1213.json`
- `docs/evidence/graphite-input-1213.log.txt`
- `docs/evidence/graphite-integration-web-esm-1213.json`
- `docs/evidence/graphite-integration-web-esm-1213.log.txt`
- `docs/evidence/graphite-studio-native-1213.json`
- `docs/evidence/graphite-studio-native-1213.log.txt`
- `docs/evidence/studio-graphite-1213.json`
- `docs/evidence/studio-graphite-1213.log.txt`
- `docs/evidence/studio-graphite-dock-1213.json`
- `docs/evidence/studio-graphite-dock-1213.log.txt`
- `docs/evidence/studio-graphite-fields-1213.json`
- `docs/evidence/studio-graphite-fields-1213.log.txt`
- `docs/evidence/studio-graphite-thumbs-1213.json`
- `docs/evidence/studio-graphite-thumbs-1213.log.txt`
- `docs/features/studio-graphite.json`
- `docs/features/studio-panel-input.json`
- `docs/handoff/studio-html5/graphite-workspace.md`
- `docs/studio-design-system.md`
- `skills/editor/studio-ui/SKILL.md`
- `skills/ui/aiverse-input/SKILL.md`
- `tools/studio/graphite_mcp.py`
- `tools/studio/test_reference_pin_zoom.py`
- `tools/studio/test_scene_tools.py`

## 2026-12-13 · Combined gate diagnostics

Branch `codex/graphite-main-1213` at `48cc3110d24ae6d5b1e47a97d2640112264521ca`.

Both feature manifests validate individually with verified Git evidence. The two --ready runs and audit_compliance.py --base origin/main report 159 pre-existing roadmap errors vs 160 at 2730b18d7faebebbece26c34e060b29d124e657a. No new errors. Studio panel input is now covered. Site output includes the entry and both matching captures in English and Russian.

The first Mac quick run failed at aiverse_remote_tests (the 2 GiB partial download timed out) and skill_audit (the scanner misses the literal range-for registration for modeling_undo in apps/editor/core/ModelingOps.cpp). Neither path changed with the workspace. Next cover direct range-for registrations with positive and negative parser tests and rerun the full suite with sparse file support in temporary storage.

Changed files

- `apps/studio-native/StudioHost.cpp`
- `apps/studio-native/StudioPanelInput.h`
- `apps/studio-native/StudioPanelInputHost.h`
- `apps/studio-native/StudioScene.cpp`
- `apps/studio-native/StudioSession.cpp`
- `apps/studio-native/mac/Main.mm`
- `apps/studio-native/tests/StudioPanelInputTests.cpp`
- `apps/studio-native/tests/StudioSessionTests.cpp`
- `apps/studio-web/src/App.tsx`
- `apps/studio-web/src/assetNavigation.ts`
- `apps/studio-web/src/assetTree.ts`
- `apps/studio-web/src/components/AssetReferencePicker.css`
- `apps/studio-web/src/components/AssetReferencePicker.tsx`
- `apps/studio-web/src/components/AssetShelf.ts`
- `apps/studio-web/src/components/AssetThumb.tsx`
- `apps/studio-web/src/components/AssetsPanel.css`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/components/EntityReferencePicker.tsx`
- `apps/studio-web/src/components/NestedDockWorkspace.css`
- `apps/studio-web/src/components/NestedDockWorkspace.tsx`
- `apps/studio-web/src/components/ProjectDirectory.tsx`
- `apps/studio-web/src/components/PropertyField.tsx`
- `apps/studio-web/src/components/PropertyVector.tsx`
- `apps/studio-web/src/components/ReferencePreview.tsx`
- `apps/studio-web/src/components/ReferenceProvider.tsx`
- `apps/studio-web/src/components/SceneToolbar.tsx`
- `apps/studio-web/src/components/StudioStatusBar.tsx`
- `apps/studio-web/src/components/thumbnailCache.ts`
- `apps/studio-web/src/components/useDockDrag.tsx`
- `apps/studio-web/src/dockPlacement.ts`
- `apps/studio-web/src/graphs/GraphCanvas.tsx`
- `apps/studio-web/src/graphs/graphGeometry.ts`
- `apps/studio-web/src/locale.ts`
- `apps/studio-web/src/main.tsx`
- `apps/studio-web/src/mock.ts`
- `apps/studio-web/src/mockCloudBuild.ts`
- `apps/studio-web/src/nativeOverlay.ts`
- `apps/studio-web/src/nestedDock.ts`
- `apps/studio-web/src/panels/HierarchyPanel.css`
- `apps/studio-web/src/panels/HierarchyPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/panels/MaterialsPanel.tsx`
- `apps/studio-web/src/panels/generated/ProjectPanel.tsx`
- `apps/studio-web/src/panels/inspectorActions.ts`
- `apps/studio-web/src/propertyLogic.ts`
- `apps/studio-web/src/referenceLogic.ts`
- `apps/studio-web/src/styles.css`
- `apps/studio-web/src/theme/appearance.ts`
- `apps/studio-web/src/theme/tokens.css`
- `apps/studio-web/src/types.ts`
- `apps/studio-web/src/ui/compact-shell.css`
- `apps/studio-web/src/ui/first-concept.css`
- `apps/studio-web/src/ui/graphite.css`
- `apps/studio-web/src/ui/panelInput.ts`
- `apps/studio-web/src/ui/useReferenceDrag.ts`
- `apps/studio-web/src/ui/useSplitter.ts`
- `apps/studio-web/tests/assetTree.test.mjs`
- `apps/studio-web/tests/graphFramework.test.mjs`
- `apps/studio-web/tests/graphiteProfile.mjs`
- `apps/studio-web/tests/markupPanelInput.test.mjs`
- `apps/studio-web/tests/mock.test.mjs`
- `apps/studio-web/tests/nested-dock.mjs`
- `apps/studio-web/tests/propertyLogic.test.mjs`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/agents/feature-policy.json`
- `docs/devlog/entries/2026-12-13-studio-graphite.json`
- `docs/devlog/live/entries.json`
- `docs/devlog/live/site.json`
- `docs/devlog/media/2026-12-13-studio-graphite/inspector.png`
- `docs/devlog/media/2026-12-13-studio-graphite/scene.png`
- `docs/devlog/systems.json`
- `docs/enhanced-input-agent-handoff.md`
- `docs/enhanced-input.md`
- `docs/evidence/graphite-input-1213.json`
- `docs/evidence/graphite-input-1213.log.txt`
- `docs/evidence/graphite-integration-web-esm-1213.json`
- `docs/evidence/graphite-integration-web-esm-1213.log.txt`
- `docs/evidence/graphite-studio-native-1213.json`
- `docs/evidence/graphite-studio-native-1213.log.txt`
- `docs/evidence/studio-graphite-1213.json`
- `docs/evidence/studio-graphite-1213.log.txt`
- `docs/evidence/studio-graphite-dock-1213.json`
- `docs/evidence/studio-graphite-dock-1213.log.txt`
- `docs/evidence/studio-graphite-fields-1213.json`
- `docs/evidence/studio-graphite-fields-1213.log.txt`
- `docs/evidence/studio-graphite-thumbs-1213.json`
- `docs/evidence/studio-graphite-thumbs-1213.log.txt`
- `docs/features/studio-graphite.json`
- `docs/features/studio-panel-input.json`
- `docs/handoff/studio-html5/graphite-workspace.md`
- `docs/studio-design-system.md`
- `skills/editor/studio-ui/SKILL.md`
- `skills/ui/aiverse-input/SKILL.md`
- `tools/studio/graphite_mcp.py`
- `tools/studio/test_reference_pin_zoom.py`
- `tools/studio/test_scene_tools.py`

## 2026-12-13 · Studio integration and skill registration retest

Branch `codex/graphite-main-1213` at `c220910c180395fbd66248b16de4f80ad25852ec`.

First Mac quick run interrupted after 571 results. The command audit now recognizes literal range-for registrations only when add receives the loop variable. PASS three parser tests and strict skill audit on the full tree. On this commit, 497/497 browser tests with native collaboration, 77 Python Studio tests, live MCP registry and model/material persistence, layer checks, genre registry and 236 site entries passed. The 1,000-node and 10,000-asset workloads measured p95 0.97 ms and 5.02 ms respectively. Evidence in docs/evidence/graphite-combined-1213.json supersedes the earlier browser and MCP reports for the expanded scope.

A temporary sparse image could not be attached. Use the existing external build storage and retest aiverse_remote_tests with no timeout changes. Next run the complete Mac quick suite and recheck main before squash.

Changed files

- `apps/studio-native/StudioHost.cpp`
- `apps/studio-native/StudioPanelInput.h`
- `apps/studio-native/StudioPanelInputHost.h`
- `apps/studio-native/StudioScene.cpp`
- `apps/studio-native/StudioSession.cpp`
- `apps/studio-native/mac/Main.mm`
- `apps/studio-native/tests/StudioPanelInputTests.cpp`
- `apps/studio-native/tests/StudioSessionTests.cpp`
- `apps/studio-web/src/App.tsx`
- `apps/studio-web/src/assetNavigation.ts`
- `apps/studio-web/src/assetTree.ts`
- `apps/studio-web/src/components/AssetReferencePicker.css`
- `apps/studio-web/src/components/AssetReferencePicker.tsx`
- `apps/studio-web/src/components/AssetShelf.ts`
- `apps/studio-web/src/components/AssetThumb.tsx`
- `apps/studio-web/src/components/AssetsPanel.css`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/components/EntityReferencePicker.tsx`
- `apps/studio-web/src/components/NestedDockWorkspace.css`
- `apps/studio-web/src/components/NestedDockWorkspace.tsx`
- `apps/studio-web/src/components/ProjectDirectory.tsx`
- `apps/studio-web/src/components/PropertyField.tsx`
- `apps/studio-web/src/components/PropertyVector.tsx`
- `apps/studio-web/src/components/ReferencePreview.tsx`
- `apps/studio-web/src/components/ReferenceProvider.tsx`
- `apps/studio-web/src/components/SceneToolbar.tsx`
- `apps/studio-web/src/components/StudioStatusBar.tsx`
- `apps/studio-web/src/components/thumbnailCache.ts`
- `apps/studio-web/src/components/useDockDrag.tsx`
- `apps/studio-web/src/dockPlacement.ts`
- `apps/studio-web/src/graphs/GraphCanvas.tsx`
- `apps/studio-web/src/graphs/graphGeometry.ts`
- `apps/studio-web/src/locale.ts`
- `apps/studio-web/src/main.tsx`
- `apps/studio-web/src/mock.ts`
- `apps/studio-web/src/mockCloudBuild.ts`
- `apps/studio-web/src/nativeOverlay.ts`
- `apps/studio-web/src/nestedDock.ts`
- `apps/studio-web/src/panels/HierarchyPanel.css`
- `apps/studio-web/src/panels/HierarchyPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/panels/MaterialsPanel.tsx`
- `apps/studio-web/src/panels/generated/ProjectPanel.tsx`
- `apps/studio-web/src/panels/inspectorActions.ts`
- `apps/studio-web/src/propertyLogic.ts`
- `apps/studio-web/src/referenceLogic.ts`
- `apps/studio-web/src/styles.css`
- `apps/studio-web/src/theme/appearance.ts`
- `apps/studio-web/src/theme/tokens.css`
- `apps/studio-web/src/types.ts`
- `apps/studio-web/src/ui/compact-shell.css`
- `apps/studio-web/src/ui/first-concept.css`
- `apps/studio-web/src/ui/graphite.css`
- `apps/studio-web/src/ui/panelInput.ts`
- `apps/studio-web/src/ui/useReferenceDrag.ts`
- `apps/studio-web/src/ui/useSplitter.ts`
- `apps/studio-web/tests/assetTree.test.mjs`
- `apps/studio-web/tests/graphFramework.test.mjs`
- `apps/studio-web/tests/graphiteProfile.mjs`
- `apps/studio-web/tests/markupPanelInput.test.mjs`
- `apps/studio-web/tests/mock.test.mjs`
- `apps/studio-web/tests/nested-dock.mjs`
- `apps/studio-web/tests/propertyLogic.test.mjs`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/agents/feature-policy.json`
- `docs/devlog/entries/2026-12-13-studio-graphite.json`
- `docs/devlog/live/entries.json`
- `docs/devlog/live/site.json`
- `docs/devlog/media/2026-12-13-studio-graphite/inspector.png`
- `docs/devlog/media/2026-12-13-studio-graphite/scene.png`
- `docs/devlog/systems.json`
- `docs/enhanced-input-agent-handoff.md`
- `docs/enhanced-input.md`
- `docs/evidence/graphite-input-1213.json`
- `docs/evidence/graphite-input-1213.log.txt`
- `docs/evidence/graphite-integration-web-esm-1213.json`
- `docs/evidence/graphite-integration-web-esm-1213.log.txt`
- `docs/evidence/graphite-studio-native-1213.json`
- `docs/evidence/graphite-studio-native-1213.log.txt`
- `docs/evidence/studio-graphite-1213.json`
- `docs/evidence/studio-graphite-1213.log.txt`
- `docs/evidence/studio-graphite-dock-1213.json`
- `docs/evidence/studio-graphite-dock-1213.log.txt`
- `docs/evidence/studio-graphite-fields-1213.json`
- `docs/evidence/studio-graphite-fields-1213.log.txt`
- `docs/evidence/studio-graphite-thumbs-1213.json`
- `docs/evidence/studio-graphite-thumbs-1213.log.txt`
- `docs/features/studio-graphite.json`
- `docs/features/studio-panel-input.json`
- `docs/handoff/studio-html5/graphite-workspace.md`
- `docs/studio-design-system.md`
- `skills/editor/studio-ui/SKILL.md`
- `skills/ui/aiverse-input/SKILL.md`
- `tests/skills/audit_test.py`
- `tools/skills/audit.py`
- `tools/studio/graphite_mcp.py`
- `tools/studio/test_reference_pin_zoom.py`
- `tools/studio/test_scene_tools.py`

## 2026-12-13 · Large file fixture diagnosis

Branch `codex/graphite-main-1213` at `3d558e67b24b99e75c658c073fb60069fd41a040`.

Standalone aiverse_remote_tests reproduced both failures at lines 286 and 287 of tests/remote_tests.cpp with the original fixture on the designated external storage. The filesystem can defer work on an extended file until its last handle closes. A separate 2 GiB + 4096 byte probe took 0.21 seconds through resize, seek and last byte read but 37.76 seconds through final close. This exceeds the existing 30 second HTTP deadline before a request can reach the loopback server. Next verify the exact length and close the fixture before starting the timed request. Keep the 30 second bound and existing Range and completion requirements.

Changed files

- `apps/studio-native/StudioHost.cpp`
- `apps/studio-native/StudioPanelInput.h`
- `apps/studio-native/StudioPanelInputHost.h`
- `apps/studio-native/StudioScene.cpp`
- `apps/studio-native/StudioSession.cpp`
- `apps/studio-native/mac/Main.mm`
- `apps/studio-native/tests/StudioPanelInputTests.cpp`
- `apps/studio-native/tests/StudioSessionTests.cpp`
- `apps/studio-web/src/App.tsx`
- `apps/studio-web/src/assetNavigation.ts`
- `apps/studio-web/src/assetTree.ts`
- `apps/studio-web/src/components/AssetReferencePicker.css`
- `apps/studio-web/src/components/AssetReferencePicker.tsx`
- `apps/studio-web/src/components/AssetShelf.ts`
- `apps/studio-web/src/components/AssetThumb.tsx`
- `apps/studio-web/src/components/AssetsPanel.css`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/components/EntityReferencePicker.tsx`
- `apps/studio-web/src/components/NestedDockWorkspace.css`
- `apps/studio-web/src/components/NestedDockWorkspace.tsx`
- `apps/studio-web/src/components/ProjectDirectory.tsx`
- `apps/studio-web/src/components/PropertyField.tsx`
- `apps/studio-web/src/components/PropertyVector.tsx`
- `apps/studio-web/src/components/ReferencePreview.tsx`
- `apps/studio-web/src/components/ReferenceProvider.tsx`
- `apps/studio-web/src/components/SceneToolbar.tsx`
- `apps/studio-web/src/components/StudioStatusBar.tsx`
- `apps/studio-web/src/components/thumbnailCache.ts`
- `apps/studio-web/src/components/useDockDrag.tsx`
- `apps/studio-web/src/dockPlacement.ts`
- `apps/studio-web/src/graphs/GraphCanvas.tsx`
- `apps/studio-web/src/graphs/graphGeometry.ts`
- `apps/studio-web/src/locale.ts`
- `apps/studio-web/src/main.tsx`
- `apps/studio-web/src/mock.ts`
- `apps/studio-web/src/mockCloudBuild.ts`
- `apps/studio-web/src/nativeOverlay.ts`
- `apps/studio-web/src/nestedDock.ts`
- `apps/studio-web/src/panels/HierarchyPanel.css`
- `apps/studio-web/src/panels/HierarchyPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/panels/MaterialsPanel.tsx`
- `apps/studio-web/src/panels/generated/ProjectPanel.tsx`
- `apps/studio-web/src/panels/inspectorActions.ts`
- `apps/studio-web/src/propertyLogic.ts`
- `apps/studio-web/src/referenceLogic.ts`
- `apps/studio-web/src/styles.css`
- `apps/studio-web/src/theme/appearance.ts`
- `apps/studio-web/src/theme/tokens.css`
- `apps/studio-web/src/types.ts`
- `apps/studio-web/src/ui/compact-shell.css`
- `apps/studio-web/src/ui/first-concept.css`
- `apps/studio-web/src/ui/graphite.css`
- `apps/studio-web/src/ui/panelInput.ts`
- `apps/studio-web/src/ui/useReferenceDrag.ts`
- `apps/studio-web/src/ui/useSplitter.ts`
- `apps/studio-web/tests/assetTree.test.mjs`
- `apps/studio-web/tests/graphFramework.test.mjs`
- `apps/studio-web/tests/graphiteProfile.mjs`
- `apps/studio-web/tests/markupPanelInput.test.mjs`
- `apps/studio-web/tests/mock.test.mjs`
- `apps/studio-web/tests/nested-dock.mjs`
- `apps/studio-web/tests/propertyLogic.test.mjs`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/agents/feature-policy.json`
- `docs/devlog/entries/2026-12-13-studio-graphite.json`
- `docs/devlog/live/entries.json`
- `docs/devlog/live/site.json`
- `docs/devlog/media/2026-12-13-studio-graphite/inspector.png`
- `docs/devlog/media/2026-12-13-studio-graphite/scene.png`
- `docs/devlog/systems.json`
- `docs/enhanced-input-agent-handoff.md`
- `docs/enhanced-input.md`
- `docs/evidence/graphite-combined-1213.json`
- `docs/evidence/graphite-combined-1213.log.txt`
- `docs/evidence/graphite-input-1213.json`
- `docs/evidence/graphite-input-1213.log.txt`
- `docs/evidence/graphite-integration-web-esm-1213.json`
- `docs/evidence/graphite-integration-web-esm-1213.log.txt`
- `docs/evidence/graphite-studio-native-1213.json`
- `docs/evidence/graphite-studio-native-1213.log.txt`
- `docs/evidence/studio-graphite-1213.json`
- `docs/evidence/studio-graphite-1213.log.txt`
- `docs/evidence/studio-graphite-dock-1213.json`
- `docs/evidence/studio-graphite-dock-1213.log.txt`
- `docs/evidence/studio-graphite-fields-1213.json`
- `docs/evidence/studio-graphite-fields-1213.log.txt`
- `docs/evidence/studio-graphite-thumbs-1213.json`
- `docs/evidence/studio-graphite-thumbs-1213.log.txt`
- `docs/features/studio-graphite.json`
- `docs/features/studio-panel-input.json`
- `docs/handoff/studio-html5/graphite-workspace.md`
- `docs/studio-design-system.md`
- `skills/editor/studio-ui/SKILL.md`
- `skills/ui/aiverse-input/SKILL.md`
- `tests/skills/audit_test.py`
- `tools/skills/audit.py`
- `tools/studio/graphite_mcp.py`
- `tools/studio/test_reference_pin_zoom.py`
- `tools/studio/test_scene_tools.py`

## 2026-12-13 · Combined verification with the large file prepared before download

Branch `codex/graphite-main-1213` at `c893eb4ca676599882a0515206f120bf6cdfa2a4`.

The HTTP test checks the fixture size and drops its last handle before the download starts. Neither the download implementation nor the timeout changed. The rebuilt aiverse_remote_tests passed standalone (112 checks including the new size assertion), in the evidence run and as test 194 of the full Mac suite. This target was rebuilt before that test ran. All other native source in this candidate matches the tree at the start of the second build, 3d558e67b24b99e75c658c073fb60069fd41a040.

PASS 497 browser tests with native interop, 77 Python Studio tests, three scanner tests, strict skill audit, MCP registry and persistence, layer checks and site validation. 1,000 graph nodes p95 0.84 ms and 10,000 files p95 5.31 ms. See docs/evidence/graphite-verified-1213.json. Next finish CTest and recheck both readiness records and the exact diff against origin/main.

Changed files

- `apps/studio-native/StudioHost.cpp`
- `apps/studio-native/StudioPanelInput.h`
- `apps/studio-native/StudioPanelInputHost.h`
- `apps/studio-native/StudioScene.cpp`
- `apps/studio-native/StudioSession.cpp`
- `apps/studio-native/mac/Main.mm`
- `apps/studio-native/tests/StudioPanelInputTests.cpp`
- `apps/studio-native/tests/StudioSessionTests.cpp`
- `apps/studio-web/src/App.tsx`
- `apps/studio-web/src/assetNavigation.ts`
- `apps/studio-web/src/assetTree.ts`
- `apps/studio-web/src/components/AssetReferencePicker.css`
- `apps/studio-web/src/components/AssetReferencePicker.tsx`
- `apps/studio-web/src/components/AssetShelf.ts`
- `apps/studio-web/src/components/AssetThumb.tsx`
- `apps/studio-web/src/components/AssetsPanel.css`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/components/EntityReferencePicker.tsx`
- `apps/studio-web/src/components/NestedDockWorkspace.css`
- `apps/studio-web/src/components/NestedDockWorkspace.tsx`
- `apps/studio-web/src/components/ProjectDirectory.tsx`
- `apps/studio-web/src/components/PropertyField.tsx`
- `apps/studio-web/src/components/PropertyVector.tsx`
- `apps/studio-web/src/components/ReferencePreview.tsx`
- `apps/studio-web/src/components/ReferenceProvider.tsx`
- `apps/studio-web/src/components/SceneToolbar.tsx`
- `apps/studio-web/src/components/StudioStatusBar.tsx`
- `apps/studio-web/src/components/thumbnailCache.ts`
- `apps/studio-web/src/components/useDockDrag.tsx`
- `apps/studio-web/src/dockPlacement.ts`
- `apps/studio-web/src/graphs/GraphCanvas.tsx`
- `apps/studio-web/src/graphs/graphGeometry.ts`
- `apps/studio-web/src/locale.ts`
- `apps/studio-web/src/main.tsx`
- `apps/studio-web/src/mock.ts`
- `apps/studio-web/src/mockCloudBuild.ts`
- `apps/studio-web/src/nativeOverlay.ts`
- `apps/studio-web/src/nestedDock.ts`
- `apps/studio-web/src/panels/HierarchyPanel.css`
- `apps/studio-web/src/panels/HierarchyPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/panels/MaterialsPanel.tsx`
- `apps/studio-web/src/panels/generated/ProjectPanel.tsx`
- `apps/studio-web/src/panels/inspectorActions.ts`
- `apps/studio-web/src/propertyLogic.ts`
- `apps/studio-web/src/referenceLogic.ts`
- `apps/studio-web/src/styles.css`
- `apps/studio-web/src/theme/appearance.ts`
- `apps/studio-web/src/theme/tokens.css`
- `apps/studio-web/src/types.ts`
- `apps/studio-web/src/ui/compact-shell.css`
- `apps/studio-web/src/ui/first-concept.css`
- `apps/studio-web/src/ui/graphite.css`
- `apps/studio-web/src/ui/panelInput.ts`
- `apps/studio-web/src/ui/useReferenceDrag.ts`
- `apps/studio-web/src/ui/useSplitter.ts`
- `apps/studio-web/tests/assetTree.test.mjs`
- `apps/studio-web/tests/graphFramework.test.mjs`
- `apps/studio-web/tests/graphiteProfile.mjs`
- `apps/studio-web/tests/markupPanelInput.test.mjs`
- `apps/studio-web/tests/mock.test.mjs`
- `apps/studio-web/tests/nested-dock.mjs`
- `apps/studio-web/tests/propertyLogic.test.mjs`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/agents/feature-policy.json`
- `docs/devlog/entries/2026-12-13-studio-graphite.json`
- `docs/devlog/live/entries.json`
- `docs/devlog/live/site.json`
- `docs/devlog/media/2026-12-13-studio-graphite/inspector.png`
- `docs/devlog/media/2026-12-13-studio-graphite/scene.png`
- `docs/devlog/systems.json`
- `docs/enhanced-input-agent-handoff.md`
- `docs/enhanced-input.md`
- `docs/evidence/graphite-combined-1213.json`
- `docs/evidence/graphite-combined-1213.log.txt`
- `docs/evidence/graphite-input-1213.json`
- `docs/evidence/graphite-input-1213.log.txt`
- `docs/evidence/graphite-integration-web-esm-1213.json`
- `docs/evidence/graphite-integration-web-esm-1213.log.txt`
- `docs/evidence/graphite-studio-native-1213.json`
- `docs/evidence/graphite-studio-native-1213.log.txt`
- `docs/evidence/studio-graphite-1213.json`
- `docs/evidence/studio-graphite-1213.log.txt`
- `docs/evidence/studio-graphite-dock-1213.json`
- `docs/evidence/studio-graphite-dock-1213.log.txt`
- `docs/evidence/studio-graphite-fields-1213.json`
- `docs/evidence/studio-graphite-fields-1213.log.txt`
- `docs/evidence/studio-graphite-thumbs-1213.json`
- `docs/evidence/studio-graphite-thumbs-1213.log.txt`
- `docs/features/studio-graphite.json`
- `docs/features/studio-panel-input.json`
- `docs/handoff/studio-html5/graphite-workspace.md`
- `docs/studio-design-system.md`
- `skills/editor/studio-ui/SKILL.md`
- `skills/ui/aiverse-input/SKILL.md`
- `tests/remote_tests.cpp`
- `tests/skills/audit_test.py`
- `tools/skills/audit.py`
- `tools/studio/graphite_mcp.py`
- `tools/studio/test_reference_pin_zoom.py`
- `tools/studio/test_scene_tools.py`

## 2026-12-13 · Integrate Mac sculpt fixes and diagnose native Studio tests

Branch `codex/graphite-main-1213` at `b70bce5e10acbec398c16714ea19792856f3cf74`.

Integrated 6da5600909682b177d22fa337cddd82de60407a6 without conflicts. Web production build passed. Both verified manifests have zero local errors, with 159 inherited registry errors vs 160 on the base.

The second Mac gate reached a video_core timeout at 120 seconds. Unchanged binary passed in 116.73 seconds standalone. Using local Debug -Og on aiverse_video and aiverse_video_core_test with assertions enabled, this passed in 4.19 seconds. The Studio topology test assumes eight structures even for industrial-steel, which defines five. Studio lighting validation accepts shadowMode but LightOps drops this field. Next verify actual catalog entries against the shipped definitions, persist per-light mode through the shared authoring path and repeat the combined Mac gate.

Changed files

- `apps/studio-native/StudioHost.cpp`
- `apps/studio-native/StudioPanelInput.h`
- `apps/studio-native/StudioPanelInputHost.h`
- `apps/studio-native/StudioScene.cpp`
- `apps/studio-native/StudioSession.cpp`
- `apps/studio-native/mac/Main.mm`
- `apps/studio-native/tests/StudioPanelInputTests.cpp`
- `apps/studio-native/tests/StudioSessionTests.cpp`
- `apps/studio-web/src/App.tsx`
- `apps/studio-web/src/assetNavigation.ts`
- `apps/studio-web/src/assetTree.ts`
- `apps/studio-web/src/components/AssetReferencePicker.css`
- `apps/studio-web/src/components/AssetReferencePicker.tsx`
- `apps/studio-web/src/components/AssetShelf.ts`
- `apps/studio-web/src/components/AssetThumb.tsx`
- `apps/studio-web/src/components/AssetsPanel.css`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/components/EntityReferencePicker.tsx`
- `apps/studio-web/src/components/NestedDockWorkspace.css`
- `apps/studio-web/src/components/NestedDockWorkspace.tsx`
- `apps/studio-web/src/components/ProjectDirectory.tsx`
- `apps/studio-web/src/components/PropertyField.tsx`
- `apps/studio-web/src/components/PropertyVector.tsx`
- `apps/studio-web/src/components/ReferencePreview.tsx`
- `apps/studio-web/src/components/ReferenceProvider.tsx`
- `apps/studio-web/src/components/SceneToolbar.tsx`
- `apps/studio-web/src/components/StudioStatusBar.tsx`
- `apps/studio-web/src/components/thumbnailCache.ts`
- `apps/studio-web/src/components/useDockDrag.tsx`
- `apps/studio-web/src/dockPlacement.ts`
- `apps/studio-web/src/graphs/GraphCanvas.tsx`
- `apps/studio-web/src/graphs/graphGeometry.ts`
- `apps/studio-web/src/locale.ts`
- `apps/studio-web/src/main.tsx`
- `apps/studio-web/src/mock.ts`
- `apps/studio-web/src/mockCloudBuild.ts`
- `apps/studio-web/src/nativeOverlay.ts`
- `apps/studio-web/src/nestedDock.ts`
- `apps/studio-web/src/panels/HierarchyPanel.css`
- `apps/studio-web/src/panels/HierarchyPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/panels/MaterialsPanel.tsx`
- `apps/studio-web/src/panels/generated/ProjectPanel.tsx`
- `apps/studio-web/src/panels/inspectorActions.ts`
- `apps/studio-web/src/propertyLogic.ts`
- `apps/studio-web/src/referenceLogic.ts`
- `apps/studio-web/src/styles.css`
- `apps/studio-web/src/theme/appearance.ts`
- `apps/studio-web/src/theme/tokens.css`
- `apps/studio-web/src/types.ts`
- `apps/studio-web/src/ui/compact-shell.css`
- `apps/studio-web/src/ui/first-concept.css`
- `apps/studio-web/src/ui/graphite.css`
- `apps/studio-web/src/ui/panelInput.ts`
- `apps/studio-web/src/ui/useReferenceDrag.ts`
- `apps/studio-web/src/ui/useSplitter.ts`
- `apps/studio-web/tests/assetTree.test.mjs`
- `apps/studio-web/tests/graphFramework.test.mjs`
- `apps/studio-web/tests/graphiteProfile.mjs`
- `apps/studio-web/tests/markupPanelInput.test.mjs`
- `apps/studio-web/tests/mock.test.mjs`
- `apps/studio-web/tests/nested-dock.mjs`
- `apps/studio-web/tests/propertyLogic.test.mjs`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/agents/feature-policy.json`
- `docs/devlog/entries/2026-12-13-studio-graphite.json`
- `docs/devlog/live/entries.json`
- `docs/devlog/live/site.json`
- `docs/devlog/media/2026-12-13-studio-graphite/inspector.png`
- `docs/devlog/media/2026-12-13-studio-graphite/scene.png`
- `docs/devlog/systems.json`
- `docs/enhanced-input-agent-handoff.md`
- `docs/enhanced-input.md`
- `docs/evidence/graphite-combined-1213.json`
- `docs/evidence/graphite-combined-1213.log.txt`
- `docs/evidence/graphite-input-1213.json`
- `docs/evidence/graphite-input-1213.log.txt`
- `docs/evidence/graphite-integration-web-esm-1213.json`
- `docs/evidence/graphite-integration-web-esm-1213.log.txt`
- `docs/evidence/graphite-studio-native-1213.json`
- `docs/evidence/graphite-studio-native-1213.log.txt`
- `docs/evidence/graphite-verified-1213.json`
- `docs/evidence/graphite-verified-1213.log.txt`
- `docs/evidence/studio-graphite-1213.json`
- `docs/evidence/studio-graphite-1213.log.txt`
- `docs/evidence/studio-graphite-dock-1213.json`
- `docs/evidence/studio-graphite-dock-1213.log.txt`
- `docs/evidence/studio-graphite-fields-1213.json`
- `docs/evidence/studio-graphite-fields-1213.log.txt`
- `docs/evidence/studio-graphite-thumbs-1213.json`
- `docs/evidence/studio-graphite-thumbs-1213.log.txt`
- `docs/features/studio-graphite.json`
- `docs/features/studio-panel-input.json`
- `docs/handoff/studio-html5/graphite-workspace.md`
- `docs/studio-design-system.md`
- `skills/editor/studio-ui/SKILL.md`
- `skills/ui/aiverse-input/SKILL.md`
- `tests/remote_tests.cpp`
- `tests/skills/audit_test.py`
- `tools/skills/audit.py`
- `tools/studio/graphite_mcp.py`
- `tools/studio/test_reference_pin_zoom.py`
- `tools/studio/test_scene_tools.py`

## 2026-12-13 · Native lighting and building catalog verification

Branch `codex/graphite-main-1213` at `c4d5ee0ba86bff45ec58ef86dcdea397cf9ee493`.

Integrated 870ee64dc7e1aecc88e51615efd5d48a0835915e after 6352aa5b14d756d71206a006694b8a78048d1f99. The shared light authoring API stores validated shadowMode before committing an edit. Studio verifies every catalog structure ID and the minima of four roles for scifi, five for industrial-steel and eight for the other packs. Rebuilt native lighting persistence and topology tests passed, with 497 browser tests, 77 Python Studio tests, three parser tests, 112 network checks, MCP registry and persistence in docs/evidence/graphite-studio-gate-1213.json.

The second suite ended with three failures out of 992 (video_core timeout and the two earlier Studio binaries). All three passed after rebuilding. Next integrate the upstream instant-click regression and verify with a fresh Mac quick run.

Changed files

- `apps/client/MarkupDebugHost.h`
- `apps/editor/core/LightOps.cpp`
- `apps/studio-native/StudioHost.cpp`
- `apps/studio-native/StudioPanelInput.h`
- `apps/studio-native/StudioPanelInputHost.h`
- `apps/studio-native/StudioScene.cpp`
- `apps/studio-native/StudioSession.cpp`
- `apps/studio-native/mac/Main.mm`
- `apps/studio-native/tests/StudioBuildingTopologyTests.cpp`
- `apps/studio-native/tests/StudioPanelInputTests.cpp`
- `apps/studio-native/tests/StudioSessionTests.cpp`
- `apps/studio-web/src/App.tsx`
- `apps/studio-web/src/assetNavigation.ts`
- `apps/studio-web/src/assetTree.ts`
- `apps/studio-web/src/components/AssetReferencePicker.css`
- `apps/studio-web/src/components/AssetReferencePicker.tsx`
- `apps/studio-web/src/components/AssetShelf.ts`
- `apps/studio-web/src/components/AssetThumb.tsx`
- `apps/studio-web/src/components/AssetsPanel.css`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/components/EntityReferencePicker.tsx`
- `apps/studio-web/src/components/NestedDockWorkspace.css`
- `apps/studio-web/src/components/NestedDockWorkspace.tsx`
- `apps/studio-web/src/components/ProjectDirectory.tsx`
- `apps/studio-web/src/components/PropertyField.tsx`
- `apps/studio-web/src/components/PropertyVector.tsx`
- `apps/studio-web/src/components/ReferencePreview.tsx`
- `apps/studio-web/src/components/ReferenceProvider.tsx`
- `apps/studio-web/src/components/SceneToolbar.tsx`
- `apps/studio-web/src/components/StudioStatusBar.tsx`
- `apps/studio-web/src/components/thumbnailCache.ts`
- `apps/studio-web/src/components/useDockDrag.tsx`
- `apps/studio-web/src/dockPlacement.ts`
- `apps/studio-web/src/graphs/GraphCanvas.tsx`
- `apps/studio-web/src/graphs/graphGeometry.ts`
- `apps/studio-web/src/locale.ts`
- `apps/studio-web/src/main.tsx`
- `apps/studio-web/src/mock.ts`
- `apps/studio-web/src/mockCloudBuild.ts`
- `apps/studio-web/src/nativeOverlay.ts`
- `apps/studio-web/src/nestedDock.ts`
- `apps/studio-web/src/panels/HierarchyPanel.css`
- `apps/studio-web/src/panels/HierarchyPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/panels/MaterialsPanel.tsx`
- `apps/studio-web/src/panels/generated/ProjectPanel.tsx`
- `apps/studio-web/src/panels/inspectorActions.ts`
- `apps/studio-web/src/propertyLogic.ts`
- `apps/studio-web/src/referenceLogic.ts`
- `apps/studio-web/src/styles.css`
- `apps/studio-web/src/theme/appearance.ts`
- `apps/studio-web/src/theme/tokens.css`
- `apps/studio-web/src/types.ts`
- `apps/studio-web/src/ui/compact-shell.css`
- `apps/studio-web/src/ui/first-concept.css`
- `apps/studio-web/src/ui/graphite.css`
- `apps/studio-web/src/ui/panelInput.ts`
- `apps/studio-web/src/ui/useReferenceDrag.ts`
- `apps/studio-web/src/ui/useSplitter.ts`
- `apps/studio-web/tests/assetTree.test.mjs`
- `apps/studio-web/tests/graphFramework.test.mjs`
- `apps/studio-web/tests/graphiteProfile.mjs`
- `apps/studio-web/tests/markupPanelInput.test.mjs`
- `apps/studio-web/tests/mock.test.mjs`
- `apps/studio-web/tests/nested-dock.mjs`
- `apps/studio-web/tests/propertyLogic.test.mjs`
- `docs/agent-handoffs/modeling-sculpt.md`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/agents/feature-policy.json`
- `docs/devlog/entries/2026-12-13-studio-graphite.json`
- `docs/devlog/live/entries.json`
- `docs/devlog/live/site.json`
- `docs/devlog/media/2026-12-13-studio-graphite/inspector.png`
- `docs/devlog/media/2026-12-13-studio-graphite/scene.png`
- `docs/devlog/systems.json`
- `docs/enhanced-input-agent-handoff.md`
- `docs/enhanced-input.md`
- `docs/evidence/graphite-combined-1213.json`
- `docs/evidence/graphite-combined-1213.log.txt`
- `docs/evidence/graphite-input-1213.json`
- `docs/evidence/graphite-input-1213.log.txt`
- `docs/evidence/graphite-integration-web-esm-1213.json`
- `docs/evidence/graphite-integration-web-esm-1213.log.txt`
- `docs/evidence/graphite-studio-native-1213.json`
- `docs/evidence/graphite-studio-native-1213.log.txt`
- `docs/evidence/graphite-verified-1213.json`
- `docs/evidence/graphite-verified-1213.log.txt`
- `docs/evidence/modeling-sculpt-s4-panel-input-52e8fd6e.json`
- `docs/evidence/modeling-sculpt-s4-panel-input-52e8fd6e.log.txt`
- `docs/evidence/studio-graphite-1213.json`
- `docs/evidence/studio-graphite-1213.log.txt`
- `docs/evidence/studio-graphite-dock-1213.json`
- `docs/evidence/studio-graphite-dock-1213.log.txt`
- `docs/evidence/studio-graphite-fields-1213.json`
- `docs/evidence/studio-graphite-fields-1213.log.txt`
- `docs/evidence/studio-graphite-thumbs-1213.json`
- `docs/evidence/studio-graphite-thumbs-1213.log.txt`
- `docs/features/modeling-sculpt.json`
- `docs/features/studio-graphite.json`
- `docs/features/studio-panel-input.json`
- `docs/handoff/studio-html5/graphite-workspace.md`
- `docs/studio-design-system.md`
- `engine/gfx/vulkan/GfxVulkan.cpp`
- `skills/editor/studio-ui/SKILL.md`
- `skills/ui/aiverse-input/SKILL.md`
- `tests/remote_tests.cpp`
- `tests/skills/audit_test.py`
- `tools/skills/audit.py`
- `tools/studio/graphite_mcp.py`
- `tools/studio/test_reference_pin_zoom.py`
- `tools/studio/test_scene_tools.py`

## 2026-12-13 · Native instant click integration

Branch `codex/graphite-main-1213` at `bbf1a20d280f1d916825aec12fc72a3fc5402103`.

Integrated native instant click handling and Android capture changes through d01e073436f1026a6ba018b18ec8109531f42cd4. All three previously failing CTest cases passed in the full rerun. PASS 497 web tests, native panel capture and modifier tests, profile round trip, seven browser input tests, topology, lighting persistence, 112 network checks, 77 Python Studio tests, skill audit and MCP persistence. See docs/evidence/graphite-studio-complete-1213.json. Next integrate the web half of the upstream click fix, rebuild web resources and repeat affected checks.

Changed files

- `apps/editor/core/LightOps.cpp`
- `apps/studio-native/StudioHost.cpp`
- `apps/studio-native/StudioPanelInput.h`
- `apps/studio-native/StudioPanelInputHost.h`
- `apps/studio-native/StudioScene.cpp`
- `apps/studio-native/StudioSession.cpp`
- `apps/studio-native/mac/Main.mm`
- `apps/studio-native/tests/StudioBuildingTopologyTests.cpp`
- `apps/studio-native/tests/StudioPanelInputTests.cpp`
- `apps/studio-native/tests/StudioSessionTests.cpp`
- `apps/studio-web/src/App.tsx`
- `apps/studio-web/src/assetNavigation.ts`
- `apps/studio-web/src/assetTree.ts`
- `apps/studio-web/src/components/AssetReferencePicker.css`
- `apps/studio-web/src/components/AssetReferencePicker.tsx`
- `apps/studio-web/src/components/AssetShelf.ts`
- `apps/studio-web/src/components/AssetThumb.tsx`
- `apps/studio-web/src/components/AssetsPanel.css`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/components/EntityReferencePicker.tsx`
- `apps/studio-web/src/components/NestedDockWorkspace.css`
- `apps/studio-web/src/components/NestedDockWorkspace.tsx`
- `apps/studio-web/src/components/ProjectDirectory.tsx`
- `apps/studio-web/src/components/PropertyField.tsx`
- `apps/studio-web/src/components/PropertyVector.tsx`
- `apps/studio-web/src/components/ReferencePreview.tsx`
- `apps/studio-web/src/components/ReferenceProvider.tsx`
- `apps/studio-web/src/components/SceneToolbar.tsx`
- `apps/studio-web/src/components/StudioStatusBar.tsx`
- `apps/studio-web/src/components/thumbnailCache.ts`
- `apps/studio-web/src/components/useDockDrag.tsx`
- `apps/studio-web/src/dockPlacement.ts`
- `apps/studio-web/src/graphs/GraphCanvas.tsx`
- `apps/studio-web/src/graphs/graphGeometry.ts`
- `apps/studio-web/src/locale.ts`
- `apps/studio-web/src/main.tsx`
- `apps/studio-web/src/mock.ts`
- `apps/studio-web/src/mockCloudBuild.ts`
- `apps/studio-web/src/nativeOverlay.ts`
- `apps/studio-web/src/nestedDock.ts`
- `apps/studio-web/src/panels/HierarchyPanel.css`
- `apps/studio-web/src/panels/HierarchyPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/panels/MaterialsPanel.tsx`
- `apps/studio-web/src/panels/generated/ProjectPanel.tsx`
- `apps/studio-web/src/panels/inspectorActions.ts`
- `apps/studio-web/src/propertyLogic.ts`
- `apps/studio-web/src/referenceLogic.ts`
- `apps/studio-web/src/styles.css`
- `apps/studio-web/src/theme/appearance.ts`
- `apps/studio-web/src/theme/tokens.css`
- `apps/studio-web/src/types.ts`
- `apps/studio-web/src/ui/compact-shell.css`
- `apps/studio-web/src/ui/first-concept.css`
- `apps/studio-web/src/ui/graphite.css`
- `apps/studio-web/src/ui/panelInput.ts`
- `apps/studio-web/src/ui/useReferenceDrag.ts`
- `apps/studio-web/src/ui/useSplitter.ts`
- `apps/studio-web/tests/assetTree.test.mjs`
- `apps/studio-web/tests/graphFramework.test.mjs`
- `apps/studio-web/tests/graphiteProfile.mjs`
- `apps/studio-web/tests/markupPanelInput.test.mjs`
- `apps/studio-web/tests/mock.test.mjs`
- `apps/studio-web/tests/nested-dock.mjs`
- `apps/studio-web/tests/propertyLogic.test.mjs`
- `docs/agent-handoffs/modeling-sculpt.md`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/agents/feature-policy.json`
- `docs/devlog/entries/2026-12-13-studio-graphite.json`
- `docs/devlog/live/entries.json`
- `docs/devlog/live/site.json`
- `docs/devlog/media/2026-12-13-studio-graphite/inspector.png`
- `docs/devlog/media/2026-12-13-studio-graphite/scene.png`
- `docs/devlog/systems.json`
- `docs/enhanced-input-agent-handoff.md`
- `docs/enhanced-input.md`
- `docs/evidence/graphite-combined-1213.json`
- `docs/evidence/graphite-combined-1213.log.txt`
- `docs/evidence/graphite-input-1213.json`
- `docs/evidence/graphite-input-1213.log.txt`
- `docs/evidence/graphite-integration-web-esm-1213.json`
- `docs/evidence/graphite-integration-web-esm-1213.log.txt`
- `docs/evidence/graphite-studio-gate-1213.json`
- `docs/evidence/graphite-studio-gate-1213.log.txt`
- `docs/evidence/graphite-studio-native-1213.json`
- `docs/evidence/graphite-studio-native-1213.log.txt`
- `docs/evidence/graphite-verified-1213.json`
- `docs/evidence/graphite-verified-1213.log.txt`
- `docs/evidence/modeling-sculpt-s5-web-e7ad58f1.json`
- `docs/evidence/modeling-sculpt-s5-web-e7ad58f1.log.txt`
- `docs/evidence/studio-graphite-1213.json`
- `docs/evidence/studio-graphite-1213.log.txt`
- `docs/evidence/studio-graphite-dock-1213.json`
- `docs/evidence/studio-graphite-dock-1213.log.txt`
- `docs/evidence/studio-graphite-fields-1213.json`
- `docs/evidence/studio-graphite-fields-1213.log.txt`
- `docs/evidence/studio-graphite-thumbs-1213.json`
- `docs/evidence/studio-graphite-thumbs-1213.log.txt`
- `docs/features/modeling-sculpt.json`
- `docs/features/studio-graphite.json`
- `docs/features/studio-panel-input.json`
- `docs/handoff/studio-html5/graphite-workspace.md`
- `docs/studio-design-system.md`
- `skills/editor/studio-ui/SKILL.md`
- `skills/ui/aiverse-input/SKILL.md`
- `tests/remote_tests.cpp`
- `tests/skills/audit_test.py`
- `tools/skills/audit.py`
- `tools/studio/graphite_mcp.py`
- `tools/studio/test_reference_pin_zoom.py`
- `tools/studio/test_scene_tools.py`

## 2026-12-13 · Combined Studio web and panel verification

Branch `codex/graphite-main-1213` at `0417be3333fb43ced9626f607b2c5075c51de77a`.

Integrated 66d390a30027b239f1ecb2e5aa3acbe90630cb09. The only overlap was two tests appended at the same location. Kept all eight tests. The native source matches the full Mac run started on bbf1a20d280f1d916825aec12fc72a3fc5402103. Built the updated production frontend and staged it into the Studio application through aiverse_studio_web_assets.

PASS 498 web tests with native collaboration, eight focused panel input tests. Native panel input, profile round trip, building topology, lighting persistence, 112 network checks, 77 Python Studio tests, skill audit and real MCP persistence checks passed. Graph geometry p95 1.73 ms for 1,000 nodes, folder union p95 9.03 ms for 10,000 files. See docs/evidence/graphite-studio-accepted-1213.json. Next integrate the upstream site record and check the full suite.

Changed files

- `apps/editor/core/LightOps.cpp`
- `apps/studio-native/StudioHost.cpp`
- `apps/studio-native/StudioPanelInput.h`
- `apps/studio-native/StudioPanelInputHost.h`
- `apps/studio-native/StudioScene.cpp`
- `apps/studio-native/StudioSession.cpp`
- `apps/studio-native/mac/Main.mm`
- `apps/studio-native/tests/StudioBuildingTopologyTests.cpp`
- `apps/studio-native/tests/StudioPanelInputTests.cpp`
- `apps/studio-native/tests/StudioSessionTests.cpp`
- `apps/studio-web/src/App.tsx`
- `apps/studio-web/src/assetNavigation.ts`
- `apps/studio-web/src/assetTree.ts`
- `apps/studio-web/src/components/AssetReferencePicker.css`
- `apps/studio-web/src/components/AssetReferencePicker.tsx`
- `apps/studio-web/src/components/AssetShelf.ts`
- `apps/studio-web/src/components/AssetThumb.tsx`
- `apps/studio-web/src/components/AssetsPanel.css`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/components/EntityReferencePicker.tsx`
- `apps/studio-web/src/components/NestedDockWorkspace.css`
- `apps/studio-web/src/components/NestedDockWorkspace.tsx`
- `apps/studio-web/src/components/ProjectDirectory.tsx`
- `apps/studio-web/src/components/PropertyField.tsx`
- `apps/studio-web/src/components/PropertyVector.tsx`
- `apps/studio-web/src/components/ReferencePreview.tsx`
- `apps/studio-web/src/components/ReferenceProvider.tsx`
- `apps/studio-web/src/components/SceneToolbar.tsx`
- `apps/studio-web/src/components/StudioStatusBar.tsx`
- `apps/studio-web/src/components/thumbnailCache.ts`
- `apps/studio-web/src/components/useDockDrag.tsx`
- `apps/studio-web/src/dockPlacement.ts`
- `apps/studio-web/src/graphs/GraphCanvas.tsx`
- `apps/studio-web/src/graphs/graphGeometry.ts`
- `apps/studio-web/src/locale.ts`
- `apps/studio-web/src/main.tsx`
- `apps/studio-web/src/mock.ts`
- `apps/studio-web/src/mockCloudBuild.ts`
- `apps/studio-web/src/nativeOverlay.ts`
- `apps/studio-web/src/nestedDock.ts`
- `apps/studio-web/src/panels/HierarchyPanel.css`
- `apps/studio-web/src/panels/HierarchyPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/panels/MaterialsPanel.tsx`
- `apps/studio-web/src/panels/generated/ProjectPanel.tsx`
- `apps/studio-web/src/panels/inspectorActions.ts`
- `apps/studio-web/src/propertyLogic.ts`
- `apps/studio-web/src/referenceLogic.ts`
- `apps/studio-web/src/styles.css`
- `apps/studio-web/src/theme/appearance.ts`
- `apps/studio-web/src/theme/tokens.css`
- `apps/studio-web/src/types.ts`
- `apps/studio-web/src/ui/compact-shell.css`
- `apps/studio-web/src/ui/first-concept.css`
- `apps/studio-web/src/ui/graphite.css`
- `apps/studio-web/src/ui/panelInput.ts`
- `apps/studio-web/src/ui/useReferenceDrag.ts`
- `apps/studio-web/src/ui/useSplitter.ts`
- `apps/studio-web/tests/assetTree.test.mjs`
- `apps/studio-web/tests/graphFramework.test.mjs`
- `apps/studio-web/tests/graphiteProfile.mjs`
- `apps/studio-web/tests/markupPanelInput.test.mjs`
- `apps/studio-web/tests/mock.test.mjs`
- `apps/studio-web/tests/nested-dock.mjs`
- `apps/studio-web/tests/propertyLogic.test.mjs`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/agents/feature-policy.json`
- `docs/devlog/entries/2026-12-13-studio-graphite.json`
- `docs/devlog/live/entries.json`
- `docs/devlog/live/site.json`
- `docs/devlog/media/2026-12-13-studio-graphite/inspector.png`
- `docs/devlog/media/2026-12-13-studio-graphite/scene.png`
- `docs/devlog/systems.json`
- `docs/enhanced-input-agent-handoff.md`
- `docs/enhanced-input.md`
- `docs/evidence/graphite-combined-1213.json`
- `docs/evidence/graphite-combined-1213.log.txt`
- `docs/evidence/graphite-input-1213.json`
- `docs/evidence/graphite-input-1213.log.txt`
- `docs/evidence/graphite-integration-web-esm-1213.json`
- `docs/evidence/graphite-integration-web-esm-1213.log.txt`
- `docs/evidence/graphite-studio-complete-1213.json`
- `docs/evidence/graphite-studio-complete-1213.log.txt`
- `docs/evidence/graphite-studio-gate-1213.json`
- `docs/evidence/graphite-studio-gate-1213.log.txt`
- `docs/evidence/graphite-studio-native-1213.json`
- `docs/evidence/graphite-studio-native-1213.log.txt`
- `docs/evidence/graphite-verified-1213.json`
- `docs/evidence/graphite-verified-1213.log.txt`
- `docs/evidence/studio-graphite-1213.json`
- `docs/evidence/studio-graphite-1213.log.txt`
- `docs/evidence/studio-graphite-dock-1213.json`
- `docs/evidence/studio-graphite-dock-1213.log.txt`
- `docs/evidence/studio-graphite-fields-1213.json`
- `docs/evidence/studio-graphite-fields-1213.log.txt`
- `docs/evidence/studio-graphite-thumbs-1213.json`
- `docs/evidence/studio-graphite-thumbs-1213.log.txt`
- `docs/features/studio-graphite.json`
- `docs/features/studio-panel-input.json`
- `docs/handoff/studio-html5/graphite-workspace.md`
- `docs/studio-design-system.md`
- `skills/editor/studio-ui/SKILL.md`
- `skills/ui/aiverse-input/SKILL.md`
- `tests/remote_tests.cpp`
- `tests/skills/audit_test.py`
- `tools/skills/audit.py`
- `tools/studio/graphite_mcp.py`
- `tools/studio/test_reference_pin_zoom.py`
- `tools/studio/test_scene_tools.py`

## 2026-12-13 · Mac quick and upstream feed verification

Branch `codex/graphite-main-1213` at `ede9a1955371f47b827f159b4aed4eb35644482b`.

Mac quick passed configure, build and CTest with 986 passed, 6 skipped, 0 failed out of 992 in 850.14 seconds. Command ./run-tests.sh --quick --debug-info none --jobs 20 --ctest-jobs 8 --build-dir "$GATE". Debug assertions enabled. Used local -Og on aiverse_video and aiverse_video_core_test for the x86_64 toolchain. All timeouts unchanged. Skipped museum_range_assets, material_technique_frame, model_triplanar_frame, prisma_compositor_metal, quake3_bsp_frame and lens_metal_frame. Previous failures and verification are recorded above.

Native source is byte identical to bbf1a20d280f1d916825aec12fc72a3fc5402103. Rebuilt and staged the two upstream web input changes at 0417be3333fb43ced9626f607b2c5075c51de77a, with 498/498 Studio web tests passing. Merged site-only update ec27ae693c92fdb95ee9634efb85edbf128e55fc and regenerated the feed. Site check passed 237 entries. Both feature manifests passed validation including Git evidence. The two --ready commands and strict compliance audit still return 160 existing roadmap errors, compared with 161 on the base, and introduce none. Windows and Linux native hosts were not tested.

Next confirm the final combined checkout with the same Debug binaries and all 992 checks, squash into main and verify Site publication.

Changed files

- `apps/editor/core/LightOps.cpp`
- `apps/studio-native/StudioHost.cpp`
- `apps/studio-native/StudioPanelInput.h`
- `apps/studio-native/StudioPanelInputHost.h`
- `apps/studio-native/StudioScene.cpp`
- `apps/studio-native/StudioSession.cpp`
- `apps/studio-native/mac/Main.mm`
- `apps/studio-native/tests/StudioBuildingTopologyTests.cpp`
- `apps/studio-native/tests/StudioPanelInputTests.cpp`
- `apps/studio-native/tests/StudioSessionTests.cpp`
- `apps/studio-web/src/App.tsx`
- `apps/studio-web/src/assetNavigation.ts`
- `apps/studio-web/src/assetTree.ts`
- `apps/studio-web/src/components/AssetReferencePicker.css`
- `apps/studio-web/src/components/AssetReferencePicker.tsx`
- `apps/studio-web/src/components/AssetShelf.ts`
- `apps/studio-web/src/components/AssetThumb.tsx`
- `apps/studio-web/src/components/AssetsPanel.css`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/components/EntityReferencePicker.tsx`
- `apps/studio-web/src/components/NestedDockWorkspace.css`
- `apps/studio-web/src/components/NestedDockWorkspace.tsx`
- `apps/studio-web/src/components/ProjectDirectory.tsx`
- `apps/studio-web/src/components/PropertyField.tsx`
- `apps/studio-web/src/components/PropertyVector.tsx`
- `apps/studio-web/src/components/ReferencePreview.tsx`
- `apps/studio-web/src/components/ReferenceProvider.tsx`
- `apps/studio-web/src/components/SceneToolbar.tsx`
- `apps/studio-web/src/components/StudioStatusBar.tsx`
- `apps/studio-web/src/components/thumbnailCache.ts`
- `apps/studio-web/src/components/useDockDrag.tsx`
- `apps/studio-web/src/dockPlacement.ts`
- `apps/studio-web/src/graphs/GraphCanvas.tsx`
- `apps/studio-web/src/graphs/graphGeometry.ts`
- `apps/studio-web/src/locale.ts`
- `apps/studio-web/src/main.tsx`
- `apps/studio-web/src/mock.ts`
- `apps/studio-web/src/mockCloudBuild.ts`
- `apps/studio-web/src/nativeOverlay.ts`
- `apps/studio-web/src/nestedDock.ts`
- `apps/studio-web/src/panels/HierarchyPanel.css`
- `apps/studio-web/src/panels/HierarchyPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/panels/MaterialsPanel.tsx`
- `apps/studio-web/src/panels/generated/ProjectPanel.tsx`
- `apps/studio-web/src/panels/inspectorActions.ts`
- `apps/studio-web/src/propertyLogic.ts`
- `apps/studio-web/src/referenceLogic.ts`
- `apps/studio-web/src/styles.css`
- `apps/studio-web/src/theme/appearance.ts`
- `apps/studio-web/src/theme/tokens.css`
- `apps/studio-web/src/types.ts`
- `apps/studio-web/src/ui/compact-shell.css`
- `apps/studio-web/src/ui/first-concept.css`
- `apps/studio-web/src/ui/graphite.css`
- `apps/studio-web/src/ui/panelInput.ts`
- `apps/studio-web/src/ui/useReferenceDrag.ts`
- `apps/studio-web/src/ui/useSplitter.ts`
- `apps/studio-web/tests/assetTree.test.mjs`
- `apps/studio-web/tests/graphFramework.test.mjs`
- `apps/studio-web/tests/graphiteProfile.mjs`
- `apps/studio-web/tests/markupPanelInput.test.mjs`
- `apps/studio-web/tests/mock.test.mjs`
- `apps/studio-web/tests/nested-dock.mjs`
- `apps/studio-web/tests/propertyLogic.test.mjs`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/agents/feature-policy.json`
- `docs/devlog/entries/2026-12-13-studio-graphite.json`
- `docs/devlog/live/entries.json`
- `docs/devlog/live/site.json`
- `docs/devlog/media/2026-12-13-studio-graphite/inspector.png`
- `docs/devlog/media/2026-12-13-studio-graphite/scene.png`
- `docs/devlog/systems.json`
- `docs/enhanced-input-agent-handoff.md`
- `docs/enhanced-input.md`
- `docs/evidence/graphite-combined-1213.json`
- `docs/evidence/graphite-combined-1213.log.txt`
- `docs/evidence/graphite-input-1213.json`
- `docs/evidence/graphite-input-1213.log.txt`
- `docs/evidence/graphite-integration-web-esm-1213.json`
- `docs/evidence/graphite-integration-web-esm-1213.log.txt`
- `docs/evidence/graphite-studio-accepted-1213.json`
- `docs/evidence/graphite-studio-accepted-1213.log.txt`
- `docs/evidence/graphite-studio-complete-1213.json`
- `docs/evidence/graphite-studio-complete-1213.log.txt`
- `docs/evidence/graphite-studio-gate-1213.json`
- `docs/evidence/graphite-studio-gate-1213.log.txt`
- `docs/evidence/graphite-studio-native-1213.json`
- `docs/evidence/graphite-studio-native-1213.log.txt`
- `docs/evidence/graphite-verified-1213.json`
- `docs/evidence/graphite-verified-1213.log.txt`
- `docs/evidence/studio-graphite-1213.json`
- `docs/evidence/studio-graphite-1213.log.txt`
- `docs/evidence/studio-graphite-dock-1213.json`
- `docs/evidence/studio-graphite-dock-1213.log.txt`
- `docs/evidence/studio-graphite-fields-1213.json`
- `docs/evidence/studio-graphite-fields-1213.log.txt`
- `docs/evidence/studio-graphite-thumbs-1213.json`
- `docs/evidence/studio-graphite-thumbs-1213.log.txt`
- `docs/features/studio-graphite.json`
- `docs/features/studio-panel-input.json`
- `docs/handoff/studio-html5/graphite-workspace.md`
- `docs/studio-design-system.md`
- `skills/editor/studio-ui/SKILL.md`
- `skills/ui/aiverse-input/SKILL.md`
- `tests/remote_tests.cpp`
- `tests/skills/audit_test.py`
- `tools/skills/audit.py`
- `tools/studio/graphite_mcp.py`
- `tools/studio/test_reference_pin_zoom.py`
- `tools/studio/test_scene_tools.py`

## 2026-12-13 · Final combined checkout confirmation

Branch `codex/graphite-main-1213` at `8929d85523edbdd879336175eab5551cace2bee4`.

On the clean combined checkout based on ec27ae693c92fdb95ee9634efb85edbf128e55fc, ./run-tests.sh --quick --no-build --debug-info none --jobs 20 --ctest-jobs 8 --build-dir "$GATE" passed CTest in 917.52 seconds. Reused the complete Debug build and verified that the application contains the updated web bundle. All 992 tests accounted for, 986 passed, 0 failed. The same six skips are listed in the preceding record. The previously failing HTTP resume, skill audit, video core, building topology and lighting tests all passed. Next squash this tree into main, verify the remote SHA and check the Site workflow.

Changed files

- `apps/editor/core/LightOps.cpp`
- `apps/studio-native/StudioHost.cpp`
- `apps/studio-native/StudioPanelInput.h`
- `apps/studio-native/StudioPanelInputHost.h`
- `apps/studio-native/StudioScene.cpp`
- `apps/studio-native/StudioSession.cpp`
- `apps/studio-native/mac/Main.mm`
- `apps/studio-native/tests/StudioBuildingTopologyTests.cpp`
- `apps/studio-native/tests/StudioPanelInputTests.cpp`
- `apps/studio-native/tests/StudioSessionTests.cpp`
- `apps/studio-web/src/App.tsx`
- `apps/studio-web/src/assetNavigation.ts`
- `apps/studio-web/src/assetTree.ts`
- `apps/studio-web/src/components/AssetReferencePicker.css`
- `apps/studio-web/src/components/AssetReferencePicker.tsx`
- `apps/studio-web/src/components/AssetShelf.ts`
- `apps/studio-web/src/components/AssetThumb.tsx`
- `apps/studio-web/src/components/AssetsPanel.css`
- `apps/studio-web/src/components/AssetsPanel.tsx`
- `apps/studio-web/src/components/EntityReferencePicker.tsx`
- `apps/studio-web/src/components/NestedDockWorkspace.css`
- `apps/studio-web/src/components/NestedDockWorkspace.tsx`
- `apps/studio-web/src/components/ProjectDirectory.tsx`
- `apps/studio-web/src/components/PropertyField.tsx`
- `apps/studio-web/src/components/PropertyVector.tsx`
- `apps/studio-web/src/components/ReferencePreview.tsx`
- `apps/studio-web/src/components/ReferenceProvider.tsx`
- `apps/studio-web/src/components/SceneToolbar.tsx`
- `apps/studio-web/src/components/StudioStatusBar.tsx`
- `apps/studio-web/src/components/thumbnailCache.ts`
- `apps/studio-web/src/components/useDockDrag.tsx`
- `apps/studio-web/src/dockPlacement.ts`
- `apps/studio-web/src/graphs/GraphCanvas.tsx`
- `apps/studio-web/src/graphs/graphGeometry.ts`
- `apps/studio-web/src/locale.ts`
- `apps/studio-web/src/main.tsx`
- `apps/studio-web/src/mock.ts`
- `apps/studio-web/src/mockCloudBuild.ts`
- `apps/studio-web/src/nativeOverlay.ts`
- `apps/studio-web/src/nestedDock.ts`
- `apps/studio-web/src/panels/HierarchyPanel.css`
- `apps/studio-web/src/panels/HierarchyPanel.tsx`
- `apps/studio-web/src/panels/InspectorPanel.css`
- `apps/studio-web/src/panels/InspectorPanel.tsx`
- `apps/studio-web/src/panels/MaterialsPanel.tsx`
- `apps/studio-web/src/panels/generated/ProjectPanel.tsx`
- `apps/studio-web/src/panels/inspectorActions.ts`
- `apps/studio-web/src/propertyLogic.ts`
- `apps/studio-web/src/referenceLogic.ts`
- `apps/studio-web/src/styles.css`
- `apps/studio-web/src/theme/appearance.ts`
- `apps/studio-web/src/theme/tokens.css`
- `apps/studio-web/src/types.ts`
- `apps/studio-web/src/ui/compact-shell.css`
- `apps/studio-web/src/ui/first-concept.css`
- `apps/studio-web/src/ui/graphite.css`
- `apps/studio-web/src/ui/panelInput.ts`
- `apps/studio-web/src/ui/useReferenceDrag.ts`
- `apps/studio-web/src/ui/useSplitter.ts`
- `apps/studio-web/tests/assetTree.test.mjs`
- `apps/studio-web/tests/graphFramework.test.mjs`
- `apps/studio-web/tests/graphiteProfile.mjs`
- `apps/studio-web/tests/markupPanelInput.test.mjs`
- `apps/studio-web/tests/mock.test.mjs`
- `apps/studio-web/tests/nested-dock.mjs`
- `apps/studio-web/tests/propertyLogic.test.mjs`
- `docs/agent-handoffs/studio-graphite-initial.md`
- `docs/agents/feature-policy.json`
- `docs/devlog/entries/2026-12-13-studio-graphite.json`
- `docs/devlog/live/entries.json`
- `docs/devlog/live/site.json`
- `docs/devlog/media/2026-12-13-studio-graphite/inspector.png`
- `docs/devlog/media/2026-12-13-studio-graphite/scene.png`
- `docs/devlog/systems.json`
- `docs/enhanced-input-agent-handoff.md`
- `docs/enhanced-input.md`
- `docs/evidence/graphite-combined-1213.json`
- `docs/evidence/graphite-combined-1213.log.txt`
- `docs/evidence/graphite-input-1213.json`
- `docs/evidence/graphite-input-1213.log.txt`
- `docs/evidence/graphite-integration-web-esm-1213.json`
- `docs/evidence/graphite-integration-web-esm-1213.log.txt`
- `docs/evidence/graphite-studio-accepted-1213.json`
- `docs/evidence/graphite-studio-accepted-1213.log.txt`
- `docs/evidence/graphite-studio-complete-1213.json`
- `docs/evidence/graphite-studio-complete-1213.log.txt`
- `docs/evidence/graphite-studio-gate-1213.json`
- `docs/evidence/graphite-studio-gate-1213.log.txt`
- `docs/evidence/graphite-studio-native-1213.json`
- `docs/evidence/graphite-studio-native-1213.log.txt`
- `docs/evidence/graphite-verified-1213.json`
- `docs/evidence/graphite-verified-1213.log.txt`
- `docs/evidence/studio-graphite-1213.json`
- `docs/evidence/studio-graphite-1213.log.txt`
- `docs/evidence/studio-graphite-dock-1213.json`
- `docs/evidence/studio-graphite-dock-1213.log.txt`
- `docs/evidence/studio-graphite-fields-1213.json`
- `docs/evidence/studio-graphite-fields-1213.log.txt`
- `docs/evidence/studio-graphite-thumbs-1213.json`
- `docs/evidence/studio-graphite-thumbs-1213.log.txt`
- `docs/features/studio-graphite.json`
- `docs/features/studio-panel-input.json`
- `docs/handoff/studio-html5/graphite-workspace.md`
- `docs/studio-design-system.md`
- `skills/editor/studio-ui/SKILL.md`
- `skills/ui/aiverse-input/SKILL.md`
- `tests/remote_tests.cpp`
- `tests/skills/audit_test.py`
- `tools/skills/audit.py`
- `tools/studio/graphite_mcp.py`
- `tools/studio/test_reference_pin_zoom.py`
- `tools/studio/test_scene_tools.py`
