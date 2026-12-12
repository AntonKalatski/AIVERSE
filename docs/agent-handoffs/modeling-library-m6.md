# modeling-library — Stage M6 handoff (viewport picking, gizmos, Studio workbench)

Owner: studio. Branch `claude/project-thread-c1zkqs`. Stage commit `8a84ff2591c6942b829ecbaa672a26747309f98f`. Target 4.1.0; landing held until
4.0.0 is tagged.

## What changed

- `libraries/modeling/Viewport.cpp`: `previewCamera(low, high, yaw, pitch)` (moved from the Studio preview, which now
  calls it) and `previewCamera(model, yaw, pitch)` from bind-pose bounds; `pickModel` (Möller–Trumbore against the
  bind pose via `Camera::screenRay`, both faces, world and node-local normal); `pickJson` (adds an `extrude`
  selection with the node-local normal, 10°); `gizmoEdit` (translate in the view plane scaled by the visible extent,
  rotate about view up/right converted to parent space, scale e^(−2dy); refuses parameter-bound values).
- MCP `modeling_pick`, `modeling_gizmo` (`apps/editor/core/ModelingOps.cpp`); allowlisted with `modeling_script` and
  `modeling_live_packet` in the Studio `modeling` panel (`apps/studio-native/StudioTools.h`).
- Studio web: `ModelingWorkbench.tsx/.css` in the Modeling tool panel (Graph / Workbench toggle). Preview input via
  `createPanelInput` → `studio.panelInput` (InputFlow); see `docs/handoff/studio-html5/modeling-workbench-m6-2026-12-12.md`.
- No GPU twin: picking/gizmos are per-interaction control code.
- Docs: `docs/modeling.md` "Studio workbench, picking and gizmos"; skill; manifest (also lists the M5 evidence).

## Tests (real, Linux GCC Release, container)

Record `docs/evidence/modeling-library-m6-8a84ff25.json`: ctest `modeling|model_inspector|surface_proxy|
compute_twin_catalog` 13/13 PASS, including new `modeling_viewport` (23 checks: framing, gap miss, face hits with
point/normal, extrude from the pick adds geometry, child local normal, translate/lift/child translate amounts,
quarter-turn rotate, scale, errors) and `modeling_authoring` (639 checks incl. MCP pick + gizmo + stale revision).
Studio web: `npx tsc --noEmit` and `npm run build` PASS; `tools/studio` unittest 3 failures identical on the
unmodified tree. `StudioModelingPreview.h` syntax-checked with g++ only (Studio host not built here).
NOT RUN: Studio native build, WKWebView/Mac screenshot and interactive QA, Windows, Android, full suite.

## Next

M7: text-to-model agent skill (catalog-driven plan → script/document → preview → fix loop), then M8 collisions.
