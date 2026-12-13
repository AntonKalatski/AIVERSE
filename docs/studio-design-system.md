# AIVERSE Studio UI — Visual Design System v1

## Window layout in HTML5 Studio

Each docked, floating and standalone tool uses its available panel width as the layout boundary. Place file actions near the document name, keep primary controls reachable in narrow docks and allow long forms to scroll. At wider sizes, keep the model preview alongside its properties. A tool with a GPU preview owns the drawable in its own window so artists can keep working in Scene independently.

### Graphite workspace update (2026-12-13)

Graphite is the default for fresh profiles. Window → Appearance keeps the previous themes and accent
choices. The Studio shell shares the same controls and tokens across panels. The scene and graphs receive
the space reclaimed by compact tabs, wrapping tool groups and the collapsible dock.

* Window lists common tools first and groups registered windows by task. Maps opens the Project map
  catalog. The status bar provides the same shortcut. Frame Capture remains a separate diagnostics tool.
* Drag a tab to the insertion line in another tab strip or to reorder the same strip. Holding at the
  end of an overflowing strip scrolls it. The center joins a group. A side previews a split within
  that group. The four short outer handles dock against the entire workspace. The accent fill shows
  the resulting area after removal of an empty source stack. Release outside a target to cancel,
  or drag clear of the desktop window to float. The tab menu also offers named destinations.
  Undo panel move in the status bar restores the previous layout until the next layout change.
* In Hierarchy, the list-tree icon next to the search field selects scene order, grouping by type,
  owner then type, or a grouping defined by the project. Its tooltip names the current mode.
* In Inspector, each transform axis has an integrated drag handle and a right-aligned numeric value.
  Narrow panels place the property name above the axes. Hover a number for its full draft value.
  Every component uses the same property grouping. A numeric pair or set with distinct axes, such as
  Size X/Y/Z or Minimum X/Z, keeps its keys, constraints and mixed values. Explicit descriptor metadata
  `vector: {label: 'Offset', axis: 'X'}` also works with unrelated storage keys. Use `vector: false`
  for a standalone field. A duplicate axis or single number keeps its full label.
  In the browser preview, Enabled belongs to the entity header. Transform contains Position,
  Rotation in degrees and Scale. Only display an object toggle when the inspector explicitly exposes
  entity enablement. Component-specific switches retain their own scope. Hover the component
  header for its note. Assistive technology can read the same description on the disclosure button.
  Enter commits a valid edit and Escape cancels. Graphite uses neutral controls and an accent focus border.
* Click Assets in the default bottom stack. Drag the existing split to resize. Pin to keep it open when
  returning to the scene and across reloads. Unpin and click the scene to close. Moved stacks use normal
  docking. The temporary shelf reflows the native viewport to keep its picking rectangle accurate.
  Native scene picks close it after selection completes. Selecting the same entity again returns the
  unlocked Inspector to the scene. The drawer pin and the import settings lock work independently.
* The left tree contains folders. A single folder shows immediate subfolders and files in the center.
  Ctrl or Command toggles folders, Shift selects a range and combining both extends the selection.
  Multiple folders show the union of descendant files once per content path. Select one destination
  before importing. Clicking a file uses the main Inspector when available and the local settings view
  when a pinned entity, gameplay or a detached window owns the Inspector.
* On shared graph canvases, select a node and toggle Trace branch to follow incoming and outgoing
  connections. Compact nodes hides thumbnails. Minimap is optional on canvases with enhanced navigation.
  Focus graph expands the canvas to the current window. Restore graph returns to the previous dock size.

### Earlier visual reference

> **Previous visual baseline: First Cinematic Concept (2026-11-20).** The user selected the FIRST, more atmospheric AIVERSE Studio design, not the later stricter/flat variant. For layout, screen-level rules, palette and visual acceptance criteria, read [Visual Direction](studio-visual-direction.md). For file paths, panel generation and agent steps, read [UI Agent Guide](studio-ui-agent-guide.md).
>
> This document specifies the **existing code library**. A chosen reference design is not proof that every window has already been migrated to it.

**Location:** apps/studio-web/src/ui/ (shared) and apps/studio-web/src/theme/tokens.css (values).
**Scope:** reusable for every editor panel, every genre, future Metal/Vulkan/GLES hosts.
**Imports:** `import { StudioPanel, StudioButton, ... } from '../ui';` (relative to a file directly in `src/panels`), or `../../ui` from `src/panels/generated`. The `src/ui/index.ts` barrel export is already present.

## Principle
One coherent **cinematic navy-blue game-editor** design, not a set of one-off windows. The first approved concept balances an expansive real 3D Scene, softly elevated deep-navy panes, subtle gradients and carefully glowing blue selection states; text remains crisp and legible. Icons: `lucide-react`. Design for dock panes as narrow as 240px.

## How to use

```tsx
import { FolderOpen, RefreshCw } from 'lucide-react';
import {
  StudioPanel, StudioButton, StudioIconButton, StudioBadge,
  StudioField, StudioInput, StudioSection, StudioEmptyState
} from '../ui';

export function WorldStatsPanel({name,onReload}:{name:string;onReload:()=>void}) {
  return <StudioPanel
    title="World Statistics"
    eyebrow="WORLD / ANALYTICS"
    subtitle={name}
    actions={<StudioIconButton aria-label="Refresh statistics" icon={<RefreshCw size={15}/>} onClick={onReload}/>}
    footer={<StudioBadge tone="success">Ready</StudioBadge>}>
    <div className="au-stack">
      <StudioSection title="Filters">
        <StudioField label="Name" htmlFor="world-stats-name" hint="Filter by name">
          <StudioInput id="world-stats-name" placeholder="Find objects…"/>
        </StudioField>
      </StudioSection>
      <StudioEmptyState title="Nothing to show" icon={<FolderOpen size={24}/>}
        description="Open a scene to view its statistics."/>
      <StudioButton onClick={onReload}>Refresh</StudioButton>
    </div>
  </StudioPanel>;
}
```

## Component catalogue
- **Layout:** `StudioPanel` (header, body, footer), `StudioSection`, `au-row`, `au-grid`, `au-stack`, `au-card`, `au-toolbar`, `au-divider`, `au-scroll`.
- **Actions:** `StudioButton` (primary/secondary/ghost/danger; sm/md/lg; disabled/loading), `StudioIconButton` (required `aria-label`).
- **Forms:** `StudioField` (associated label/hint/error), `StudioInput`, `StudioSelect`, `StudioTextarea`, `StudioCheckbox`. Engine values go through typed `src/bridge.ts`. Validation uses `src/propertyLogic.ts`.
- **Status and feedback:** `StudioBadge` (neutral/accent/success/warning/danger), `StudioAlert` (status or alert), `StudioEmptyState`, `StudioSkeleton` (loading), `au-spinner`, `StudioProgress`.
- **Navigation:** `StudioTabs` (controlled active ID), `StudioListRow` (selected state), `au-kbd`.

## Tokens / naming policy
- **Use `--au-*` tokens** and the stable `.au-*` class prefix in new panels. Keep all new color/spacing values in `src/theme/tokens.css`.
- Old `--studio-*` aliases are preserved because previous panels rely on them.
- Don't use raw hex colors in generated panel CSS; add a semantic token to the central palette if needed.
- Space: `--au-space-1,2,3,4,5,6,8` (4/8/12/16/20/24/32px).
- Radius: `--au-radius-xs/sm/md/lg/xl`; type: `--au-font-xs/sm/md/lg/xl/title`.
- Use `aria-label` for icon-only buttons; `StudioField htmlFor` must match the underlying input id.
- UI state: include loading, empty, error, readonly, disabled; use `StudioAlert`, `StudioEmptyState`, and `StudioSkeleton`.
- Avoid repainting the Scene HTML viewport. Keep Metal sibling layer and geometry bridge unchanged. No CSS applied globally except original tokens.

## Responsive / accessibility
Dock-safe components have `min-width:0` and scrollable bodies. `StudioButton` has visible keyboard focus, reduces motion when requested, handles loading/disabled, and never submits forms by accident. Never remove the visible focus ring. Controls use accessible semantics.

## Adding components
When adding a new reusable primitive, add it to `src/ui/StudioUI.tsx`, style it in `src/ui/studio-ui.css`, document it here, and add a test to `tools/studio/test_design_system.py`. Avoid introducing new visual libraries or duplicating existing primitives.

## Validation and scope
The new library is source-level and does not require a new npm dependency. The full React + Vite build and native WKWebView visual tests must run on Mac before declaring a design system migration complete. Legacy windows can continue using their CSS as the next agent migrates them incrementally.

Use `StudioDialog` for blocking overlays such as the welcome tour and project hub. Supply an accessible label, a layout class, a dismissal callback and the dialog contents. It opens a modal HTML dialog, restores focus on close, accepts Escape and keeps editor keyboard shortcuts out of the dialog.

## Resizing and references

- Drag a splitter anywhere along its visible edge. The divider tracks the initial grab point,
  including when crossing the scene. The preview updates at most once per display frame.
  Releasing persists the last position. Capture or focus loss discards the preview.
- In the standard Inspector, a reference row keeps the type icon, short name, browse arrow and reset in
  a single control. The tooltip carries the full value. Paste a project reference, enter a valid
  path and press Enter, browse with the arrow or drag an asset onto the field.
- Mesh references accept catalog models in GLB, glTF and OBJ format or the built-in cube and sphere.
  The reset button chooses the cube. Material slots accept library names and indexed material files.
  Reset removes that slot's override. A procedural shape needs a mesh before a material can be assigned.
  Changing a type-owned renderer creates an undoable instance override. Removing it restores the type view.
- A Hierarchy row supplies its matching renderer reference or a stable ID for an entity field.
  Ambiguous material slots and incompatible resources leave the existing value unchanged.
- Rotate a model around Y and switch between Global and Local in Move or Rotate. Global keeps fixed
  world axes. Local follows the object. Unrotated axes coincide. Scaling always follows the object axes.
