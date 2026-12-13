/**
 * The browser Studio's own COLLAB participant (docs/collab.md, C10). The HTML5 Studio without a native host
 * joins a session that a native Studio hosts: it holds a replica of the shared map, shows its entities in
 * Hierarchy / Inspector, sends edits, its own undo and its selection, and lists the others. It cannot host
 * (a browser cannot accept connections) and has no Scene viewport or project files.
 *
 * mock.ts routes studio.collab* and the scene methods here while a session is active.
 */
import { CollabClient } from './client.ts';
import { ParticipantLink, parseInvite, type SocketFactory } from './link.ts';
import { webAddressError } from './webAddress.ts';
import { entityFields, fieldOps, mapName, moveOps, removeOps, sceneEntities } from './mapView.ts';
import type { Op } from './doc.ts';
import type { FieldDescriptor } from '../propertyLogic.ts';
import type { StudioCollabStatus, StudioCollabHistoryEntry } from '../types';

type Emit = (event: string) => void;
const defaultEmit: Emit = event => {
  const receive = (globalThis as { __aiverseReceive?: (m: { event: string; payload: unknown }) => void }).__aiverseReceive;
  receive?.({ event, payload: { source: 'collab-web' } });
};

export class WebCollabSession {
  private client: CollabClient | null = null;
  private link: ParticipantLink | null = null;
  private address = '';
  private selection: string[] = [];
  private lastDocRevision = 0;
  private revision = 0;
  private readonly emit: Emit;
  private readonly factory?: SocketFactory;

  constructor(emit: Emit = defaultEmit, factory?: SocketFactory) { this.emit = emit; this.factory = factory; }

  get active(): boolean { return !!this.client; }
  get joined(): boolean { return !!this.client?.everJoined; }
  /** Moves every time the shared document changes (Hierarchy / Inspector refresh). */
  get docRevision(): number { return this.revision; }

  /** `address` optionally replaces the invite's address, e.g. relay+wss://... for a page served over HTTPS. */
  join(invite: string, name: string, address = ''): StudioCollabStatus {
    if (this.client) throw new Error('Already in a session; leave it first');
    const parsed = parseInvite(invite);
    if (!parsed) throw new Error('This is not an AIVERSE collaboration invite');
    const target = address.trim() || parsed.address;
    const problem = webAddressError(target);
    if (problem) throw new Error(problem);
    this.client = new CollabClient(name.trim().slice(0, 64) || 'Browser Studio');
    this.address = target;
    this.selection = [];
    this.link = new ParticipantLink(this.client, parsed, this.factory, target);
    this.link.onChange = () => this.changed();
    this.link.start();
    return this.status();
  }

  leave(): StudioCollabStatus {
    this.link?.stop();
    this.link = null;
    this.client = null;
    this.address = '';
    this.selection = [];
    this.revision++;
    this.emit('collab.changed');
    this.emit('document.changed');
    return this.status();
  }

  private changed(): void {
    const c = this.client;
    if (!c) return;
    if (c.takeChanged()) this.revision++;
    if (this.revision !== this.lastDocRevision) { this.lastDocRevision = this.revision; this.emit('document.changed'); }
    this.emit('collab.changed');
  }

  status(): StudioCollabStatus {
    const c = this.client, l = this.link;
    if (!c || !l) return { active: false };
    return {
      active: true, hosting: false, address: this.address, online: c.peers.size + (c.joined ? 1 : 0),
      link: l.state === 'joined' ? 'joined' : l.state === 'connecting' ? 'connecting' : 'offline',
      actor: c.actor, seq: c.seq, pending: c.pendingCount(), canUndo: c.canUndo(), canRedo: c.canRedo(), undoLabel: c.undoLabel(),
      recent: c.recent.slice(-20).map(r => ({ seq: r.seq, actor: r.actor, label: r.label, ...(r.by ? { by: r.by } : {}) })),
      peers: [...c.peers.values()].map(p => ({ actor: p.actor, name: p.name, color: p.color, kind: p.kind, online: p.online, state: p.state })),
      ...(c.lastError || l.error ? { error: l.error || c.lastError } : {}),
    };
  }

  history(limit = 200): { entries: StudioCollabHistoryEntry[] } {
    const c = this.client;
    if (!c) return { entries: [] };
    const names = new Map([...c.peers.values()].map(p => [p.actor, p.name]));
    names.set(c.actor, 'You');
    return { entries: c.recent.slice(-limit).reverse().map(r => ({ seq: r.seq, actor: r.actor, name: names.get(r.actor) ?? `Participant ${r.actor}`,
      label: r.label, ...(r.by ? { by: r.by } : {}) })) };
  }

  private requireJoined(): CollabClient {
    if (!this.client?.everJoined) throw new Error('Waiting for the session; try again when you have joined');
    return this.client;
  }

  private commit(ops: Op[], label: string): void {
    const c = this.requireJoined();
    this.link?.send(c.edit(ops, label));
    this.revision++;
    this.lastDocRevision = this.revision;
    this.emit('collab.changed');
  }

  sceneName(): string { return this.client?.everJoined ? mapName(this.client.document()) : 'Joining session…'; }
  entities() { return this.client?.everJoined ? sceneEntities(this.client.document()) : []; }
  fields(id: string): FieldDescriptor[] { return (this.client && entityFields(this.client.document(), id)) || []; }
  hasEntity(id: string): boolean { return !!this.client && entityFields(this.client.document(), id) !== null; }

  setField(id: string, field: string, value: string | number | boolean): void {
    const c = this.requireJoined();
    this.commit(fieldOps(c.document(), id, field, value), field === 'name' ? 'Rename' : `Set ${field}`);
  }
  move(id: string, target: string | null | undefined, placement: string): void {
    const c = this.requireJoined();
    this.commit(moveOps(c.document(), id, target, placement), 'Reorder');
  }
  remove(ids: string[]): void { this.commit(removeOps(ids), ids.length > 1 ? `Delete ${ids.length} objects` : 'Delete'); }

  undo(redo = false): void {
    const c = this.requireJoined();
    const r = redo ? c.redo() : c.undo();
    if (!r.done && !r.label) throw new Error(redo ? 'Nothing to redo' : 'Nothing to undo');
    if (!r.done) throw new Error(`Someone else changed everything "${r.label}" touched; nothing to ${redo ? 'redo' : 'undo'}`);
    this.link?.send(r.line);
    this.revision++;
    this.lastDocRevision = this.revision;
    this.emit('collab.changed');
  }
  canUndo(): boolean { return !!this.client?.canUndo(); }
  canRedo(): boolean { return !!this.client?.canRedo(); }

  select(ids: string[]): void {
    this.selection = ids.slice(0, 256);
    this.presence({});
  }
  presence(extra: { panel?: string; field?: string; status?: string }): void {
    const c = this.client;
    if (!c) return;
    const state = { ...c.ownPresence(), ...extra, selection: this.selection };
    this.link?.send(c.setPresence(state));
  }
}

export const webCollab = new WebCollabSession();
