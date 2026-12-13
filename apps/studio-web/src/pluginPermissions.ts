/**
 * What a sandboxed plugin may ask Studio to do (P3). A sandboxed plugin runs in an isolated frame and reaches Studio
 * only through RPC; each bridge call is checked against the permissions the user accepted at installation.
 * Anything not listed here is refused. Add a method to a permission only if the permission's name still describes it.
 */
export const PERMISSION_METHODS: Readonly<Record<string, readonly string[]>> = Object.freeze({
  // Read the open project: its state, scene, selection inspector, assets and history.
  'project.read': ['studio.project', 'studio.snapshot', 'studio.inspect', 'studio.propertiesFor', 'studio.assets',
    'studio.assetByGuid', 'studio.hierarchyGroups', 'studio.entityCatalog', 'studio.componentCatalog', 'studio.history'],
  // Change the open project through Studio's undoable edits.
  'project.write': ['studio.select', 'studio.setProperty', 'studio.setProperties', 'studio.entityCreate',
    'studio.entityDelete', 'studio.entityDuplicate', 'studio.undo', 'studio.redo'],
});

/** Every permission a package may declare: the table above and `ops:<name or prefix*>` for shared operations. */
export function knownPermission(permission: string): boolean {
  return permission in PERMISSION_METHODS || /^ops:[a-z][a-z0-9_]{0,63}\*?$/.test(permission);
}

/** `ops:outline_*` allows `studio.op` for operations whose name starts with `outline_`; `ops:outline_count` one op. */
function opAllowed(permissions: readonly string[], op: unknown): boolean {
  if (typeof op !== 'string' || !/^[a-z][a-z0-9_]{0,63}$/.test(op)) return false;
  return permissions.some(p => {
    if (!p.startsWith('ops:')) return false;
    const pattern = p.slice(4);
    return pattern.endsWith('*') ? op.startsWith(pattern.slice(0, -1)) : op === pattern;
  });
}

/** True when a sandboxed plugin with these accepted permissions may call `method` with `params`. */
export function methodAllowed(permissions: readonly string[], method: string, params: unknown): boolean {
  if (method === 'studio.op') return opAllowed(permissions, (params as { op?: unknown } | null)?.op);
  return permissions.some(p => PERMISSION_METHODS[p]?.includes(method) ?? false);
}
