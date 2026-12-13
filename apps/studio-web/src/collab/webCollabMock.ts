/**
 * Browser-mode routing for the web participant (docs/collab.md, C10). mockInvoke asks here first: the
 * studio.collab* methods always go to the browser's own session, and while a session is active the scene
 * methods (snapshot, select, inspect, setProperty, undo / redo, entityMove, entity(ies)Delete) read and edit the
 * shared map instead of the DEMO scene. Returns undefined for everything it does not handle.
 */
import { webCollab, type WebCollabSession } from './webSession.ts';
import type { StudioParams, StudioSnapshot } from '../types';

const SCENE_METHODS = new Set(['studio.snapshot', 'studio.select', 'studio.inspect', 'studio.propertiesFor', 'studio.setProperty',
  'studio.undo', 'studio.redo', 'studio.entityMove', 'studio.entityDelete', 'studio.entitiesDelete']);

export function webSnapshot(s: WebCollabSession, selected: string[]): StudioSnapshot {
  const entities = s.entities();
  const live = selected.filter(id => s.hasEntity(id));
  const primary = live.length ? live[live.length - 1] : null;
  const properties = primary ? s.fields(primary) : [];
  const snap: StudioSnapshot = {
    project: { name: 'Collaboration session', path: 'SESSION / browser participant', dirty: false },
    scene: { name: s.sceneName(), entities },
    selectedId: primary,
    selectedIds: live,
    properties,
    logs: [{ level: 'info', text: s.joined ? 'Editing the shared map of a native Studio session.' : 'Joining the session…', time: 'session' }],
    mode: 'edit',
    history: { canUndo: s.canUndo(), canRedo: s.canRedo() },
  };
  if (primary) snap.inspector = inspector(s, primary);
  return snap;
}

function inspector(s: WebCollabSession, id: string): NonNullable<StudioSnapshot['inspector']> {
  const e = s.entities().find(x => x.id === id);
  if (!e) throw new Error('Someone removed this object');
  return { id, name: e.name, kind: e.kind, nameEditable: true,
    components: [{ id: 'Entity', title: 'Map entity', note: 'Shared map of the session: edits merge with the others.',
      properties: s.fields(id).filter(f => f.key !== 'name') }] };
}

let selected: string[] = [];

/** undefined = not handled here (the DEMO mock continues). */
export function webCollabInvoke(method: string, params: unknown, s: WebCollabSession = webCollab): unknown {
  if (method.startsWith('studio.collab')) {
    switch (method) {
      case 'studio.collabStatus': return s.status();
      case 'studio.collabJoin': {
        const p = params as StudioParams['studio.collabJoin'] & { address?: string };
        selected = [];
        return s.join(p.invite, p.name ?? '', p.address ?? '');
      }
      case 'studio.collabLeave': selected = []; return s.leave();
      case 'studio.collabPresence': s.presence((params as StudioParams['studio.collabPresence']).state ?? {}); return {};
      case 'studio.collabHistory': return s.history((params as StudioParams['studio.collabHistory']).limit ?? 200);
      case 'studio.collabHost': throw new Error('A browser cannot host a session: start it in the desktop Studio and join it here with the invite');
      case 'studio.collabFollow': throw new Error('Following a camera needs the Scene viewport of the desktop Studio');
      case 'studio.collabDiscardRecovery': return s.status();
    }
    return undefined;
  }
  if (!s.active || !SCENE_METHODS.has(method)) return undefined;
  switch (method) {
    case 'studio.inspect': return inspector(s, (params as StudioParams['studio.inspect']).entityId);
    case 'studio.propertiesFor': return s.fields((params as StudioParams['studio.propertiesFor']).entityId);
    case 'studio.select': {
      const p = params as StudioParams['studio.select'];
      if ('previewRef' in p) throw new Error('Unknown preview reference');
      const ids = p.ids?.length ? [...p.ids] : p.id ? [p.id] : [];
      for (const id of ids) if (!s.hasEntity(id)) throw new Error('Unknown entity: ' + id);
      selected = ids;
      s.select(ids);
      break;
    }
    case 'studio.setProperty': {
      const p = params as StudioParams['studio.setProperty'];
      s.setField(p.entityId, p.key, p.value);
      break;
    }
    case 'studio.undo': s.undo(false); break;
    case 'studio.redo': s.undo(true); break;
    case 'studio.entityMove': {
      const p = params as StudioParams['studio.entityMove'];
      s.move(p.entityId, p.targetId, p.placement ?? 'before');
      selected = [p.entityId];
      break;
    }
    case 'studio.entityDelete': s.remove([(params as StudioParams['studio.entityDelete']).entityId]); break;
    case 'studio.entitiesDelete': s.remove((params as StudioParams['studio.entitiesDelete']).entityIds); break;
  }
  selected = selected.filter(id => s.hasEntity(id));
  return webSnapshot(s, selected);
}
