/**
 * Named places in built-in Studio windows that plugins extend (P4). Ids here are part of the plugin API:
 * renaming or removing one is a breaking change. Slot and part props are plain data (JSON) so sandboxed plugins
 * receive the same values as trusted ones.
 *
 * - A slot adds content at a place (`contributeSlot`, `<ExtensionSlot>`).
 * - A part is built-in content that a plugin may wrap, replace or hide (`overridePart`, `<StudioPart>`).
 */
export interface SurfaceInfo {
  id: string;
  /** Where it is and what its props hold. */
  description: string;
  /** Sandboxed plugins may put a frame here (not in per-row slots, which would need one frame per row). */
  frames?: boolean;
}

export const STUDIO_SLOTS: readonly SurfaceInfo[] = Object.freeze([
  { id: 'inspector.header', frames: true, description: 'Inspector, under the entity name. Props: {entityId, kind, name, components}.' },
  { id: 'inspector.sections', frames: true, description: 'Inspector, after the component cards. Props: {entityId, kind, name, components}.' },
  { id: 'hierarchy.toolbar', description: 'Hierarchy toolbar, after Create entity. Props: {projectPath, selectedIds}.' },
  { id: 'hierarchy.row', description: 'Each Hierarchy row, before the visibility flags. Props: {entityId, name, kind}.' },
  { id: 'assets.toolbar', description: 'Assets toolbar, before Reload. Props: {projectPath, folder}.' },
  { id: 'scene.toolbar', description: 'Scene viewport toolbar, after Scene actions. Props: {projectPath, selectedId}.' },
  { id: 'statusbar.left', frames: true, description: 'Status bar, after the map and build status. Props: {projectPath, selectedId, playing}.' },
  { id: 'statusbar.right', frames: true, description: 'Status bar, before the host indicator. Props: {projectPath, selectedId, playing}.' },
]);

/** `window.<kind>` covers every built-in window kind listed in the Window menu. */
export const STUDIO_PARTS: readonly SurfaceInfo[] = Object.freeze([
  { id: 'window.<kind>', description: 'A whole built-in window (`window.inspector`, `window.console`, ...). Props: {panel, projectPath}.' },
  { id: 'inspector.component', description: 'One Inspector component card. Props: {entityId, component, title}.' },
  { id: 'inspector.addComponent', description: 'The Add component control. Props: {entityId}.' },
  { id: 'hierarchy.toolbar', description: 'The Hierarchy toolbar (search and Create entity). Props: {projectPath, selectedIds}.' },
  { id: 'statusbar', description: 'The whole status bar. Props: {projectPath, selectedId, playing}.' },
]);

/** Parts no plugin may wrap, replace or hide: the user must always reach Plugin Manager to undo a plugin. */
export const PROTECTED_PARTS: readonly string[] = Object.freeze(['window.plugin_manager']);

export function knownSlot(id: string): SurfaceInfo | undefined { return STUDIO_SLOTS.find(s => s.id === id); }
export function knownPart(id: string): boolean {
  return STUDIO_PARTS.some(p => p.id === id) || /^window\.[a-z0-9_]{1,48}$/.test(id);
}
