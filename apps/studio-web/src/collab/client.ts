/**
 * COLLAB session participant for the browser (docs/collab.md, C10): a TypeScript port of collab::Client in
 * engine/collab/Session.{h,cpp}. Same JSON lines: hello / welcome / change / op / reject / presence / leave /
 * error. Own pending changes are shown on top of the confirmed document and re-applied after every remote
 * change (rebase); undo is per participant and skips steps someone else overwrote.
 *
 * GPU-TWIN: exempt — control and I/O (session protocol), no bulk numeric work.
 */
import { apply, clone, decodeOp, diff, effectHolds, encodeOp, equivalent, inverse, type Json, type JsonObject, type Op } from './doc.ts';

export const PROTOCOL = 1;
export const LIMITS = { maxOpsPerChange: 4096, maxLabelBytes: 256, maxPresenceBytes: 4096, maxSelection: 256, maxNameBytes: 64 };
const MAX_UNDO = 256, MAX_RECENT = 64;
const PALETTE = ['#4f8cff', '#ff6b5b', '#34c47c', '#f5b83d', '#b06bff', '#20c5d6', '#ff7ac6', '#8bc34a', '#ff9f43', '#5c6bc0', '#26a69a', '#ec407a'];
export const defaultColor = (actor: number): string => PALETTE[actor % 12];

const isObject = (v: unknown): v is JsonObject => typeof v === 'object' && v !== null && !Array.isArray(v);
const str = (v: unknown, def = ''): string => (typeof v === 'string' ? v : def);
const int = (v: unknown, def = 0): number => (typeof v === 'number' && Number.isFinite(v) ? Math.trunc(v) : def);
const isColor = (c: string): boolean => /^#[0-9a-fA-F]{6}$/.test(c);

/** UTF-8 prefix of at most `max` bytes that does not cut a code point (utf8Prefix in Session.cpp). */
export function utf8Prefix(s: string, max: number): string {
  const bytes = new TextEncoder().encode(s);
  if (bytes.length <= max) return s;
  let n = max;
  while (n > 0 && (bytes[n] & 0xc0) === 0x80) --n;
  return new TextDecoder().decode(bytes.subarray(0, n));
}

export interface Presence { actor: number; name: string; color: string; kind: 'human' | 'agent'; state: JsonObject; online: boolean }
export interface Change { actor: number; cs: number; base: number; label: string; by: string; ops: Op[] }
export interface Recent { seq: number; actor: number; by: string; label: string }

const strings = (a: unknown, max: number): string[] =>
  Array.isArray(a) ? a.filter((v): v is string => typeof v === 'string' && v.length > 0 && v.length <= 256).slice(0, max) : [];
const numbers = (a: unknown, n: number): boolean => Array.isArray(a) && a.length === n && a.every(v => typeof v === 'number');

/** Keeps only the known presence keys within the limits (sanitizePresenceState). */
export function sanitizePresenceState(s: unknown): JsonObject {
  const out: JsonObject = {};
  if (!isObject(s)) return out;
  const c = s.cursor;
  if (isObject(c) && typeof c.x === 'number' && typeof c.y === 'number' && typeof c.z === 'number') out.cursor = { x: c.x, y: c.y, z: c.z };
  const p = s.pointer;
  if (isObject(p) && typeof p.panel === 'string' && p.panel.length <= 64 && typeof p.x === 'number' && typeof p.y === 'number')
    out.pointer = { panel: p.panel, x: p.x, y: p.y };
  if (Array.isArray(s.selection)) out.selection = strings(s.selection, LIMITS.maxSelection);
  if (Array.isArray(s.lease)) out.lease = strings(s.lease, LIMITS.maxSelection);
  const cam = s.camera;
  if (isObject(cam) && numbers(cam.pos, 3) && numbers(cam.target, 3)) {
    const o: JsonObject = { pos: cam.pos, target: cam.target };
    if (typeof cam.fov === 'number') o.fov = cam.fov;
    out.camera = o;
  }
  const ag = s.agent;
  if (isObject(ag) && typeof ag.name === 'string') {
    const o: JsonObject = { name: utf8Prefix(ag.name, LIMITS.maxNameBytes) };
    if (typeof ag.status === 'string') o.status = utf8Prefix(ag.status, 256);
    out.agent = o;
  }
  for (const k of ['panel', 'field', 'status']) if (typeof s[k] === 'string') out[k] = utf8Prefix(s[k] as string, 256);
  if (new TextEncoder().encode(JSON.stringify(out)).length > LIMITS.maxPresenceBytes) { delete out.selection; delete out.lease; }
  return out;
}

function decodePresence(j: unknown): Presence {
  const o = isObject(j) ? j : {};
  const actor = Math.max(0, int(o.actor));
  return {
    actor,
    name: utf8Prefix(str(o.name), LIMITS.maxNameBytes),
    color: isColor(str(o.color)) ? str(o.color) : defaultColor(actor),
    kind: o.kind === 'agent' ? 'agent' : 'human',
    state: sanitizePresenceState(o.state),
    online: typeof o.online === 'boolean' ? o.online : true,
  };
}

export function encodeChange(c: Change): JsonObject {
  const j: JsonObject = { actor: c.actor, cs: c.cs, base: c.base, label: c.label };
  if (c.by) j.by = c.by;
  j.ops = c.ops.map(encodeOp);
  return j;
}

export function decodeChange(j: unknown, maxOps = LIMITS.maxOpsPerChange): Change | string {
  if (!isObject(j)) return 'change is not an object';
  const cs = int(j.cs), base = int(j.base), actor = int(j.actor);
  if (cs < 1 || base < 0 || actor < 0 || actor > 0xffffffff) return 'bad change counters';
  const ops = j.ops;
  if (!Array.isArray(ops) || ops.length === 0) return 'change has no operations';
  if (ops.length > maxOps) return 'too many operations in one change';
  const out: Op[] = [];
  for (const o of ops) {
    const op = decodeOp(o);
    if (typeof op === 'string') return op;
    out.push(op);
  }
  return { actor, cs, base, label: utf8Prefix(str(j.label), LIMITS.maxLabelBytes), by: utf8Prefix(str(j.by), LIMITS.maxNameBytes), ops: out };
}

interface Step { forward: Op; inverse: Op[] }
interface Entry { label: string; steps: Step[] }
export interface UndoResult { line: string; label: string; applied: number; skipped: number; done: boolean }

const parseLine = (line: string): JsonObject | null => {
  try { const j = JSON.parse(line); return isObject(j) && typeof j.t === 'string' ? j : null; } catch { return null; }
};

export class CollabClient {
  readonly name: string;
  readonly kind: 'human' | 'agent';
  color: string;
  joined = false;
  everJoined = false;
  actor = 0;
  seq = 0;
  lastError = '';
  peers = new Map<number, Presence>();
  recent: Recent[] = [];
  private changed = false;
  private token = '';
  private clientSeq = 0;
  private confirmedDoc: Json = {};
  private visible: Json = {};
  private pending: { cs: number; change: Change }[] = [];
  private undoStack: Entry[] = [];
  private redoStack: Entry[] = [];
  private presence: JsonObject = {};

  constructor(name: string, kind: 'human' | 'agent' = 'human', color = '') {
    this.name = utf8Prefix(name, LIMITS.maxNameBytes);
    this.kind = kind === 'agent' ? 'agent' : 'human';
    this.color = isColor(color) ? color : '';
  }

  document(): Json { return this.visible; }
  confirmed(): Json { return this.confirmedDoc; }
  pendingCount(): number { return this.pending.length; }
  canUndo(): boolean { return this.undoStack.length > 0; }
  canRedo(): boolean { return this.redoStack.length > 0; }
  undoLabel(): string { return this.undoStack.at(-1)?.label ?? ''; }
  /** True once after remote changes, a rebase or a welcome changed document(). */
  takeChanged(): boolean { const c = this.changed; this.changed = false; return c; }
  disconnected(): void { this.joined = false; }

  helloLine(): string {
    const h: JsonObject = { t: 'hello', protocol: PROTOCOL, name: this.name, kind: this.kind };
    if (this.color) h.color = this.color;
    if (this.token) h.resume = this.token;
    return JSON.stringify(h);
  }

  private send(c: Change): string { return JSON.stringify({ t: 'change', change: encodeChange({ ...c, base: this.seq }) }); }

  private rebase(): void {
    const h = { doc: clone(this.confirmedDoc) };
    for (const p of this.pending) for (const op of p.change.ops) apply(h, op);
    this.visible = h.doc;
  }

  /** A line from the host; returns the lines to send back. */
  onLine(text: string): string[] {
    const msg = parseLine(text);
    if (!msg) { this.lastError = 'malformed message from host'; return []; }
    const t = msg.t;
    if (t === 'welcome') {
      if (int(msg.protocol) !== PROTOCOL) { this.lastError = 'protocol mismatch'; return []; }
      this.actor = Math.max(0, int(msg.actor));
      this.token = str(msg.resume);
      this.seq = Math.max(0, int(msg.seq));
      const acked = Math.max(0, int(msg.acked));
      this.confirmedDoc = msg.doc === undefined ? null : msg.doc;
      while (this.pending.length && this.pending[0].cs <= acked) this.pending.shift();
      if (this.pending.length) this.clientSeq = Math.max(this.clientSeq, this.pending.at(-1)!.cs);
      this.peers.clear();
      for (const p of Array.isArray(msg.peers) ? msg.peers : []) {
        const pr = decodePresence(p);
        if (pr.actor !== 0 && pr.actor !== this.actor) this.peers.set(pr.actor, pr);
      }
      if (isObject(msg.self)) this.color = str(msg.self.color, this.color);
      this.joined = this.everJoined = true;
      this.rebase();
      this.changed = true;
      const out = this.pending.map(p => this.send(p.change));
      if (Object.keys(this.presence).length) out.push(JSON.stringify({ t: 'presence', state: this.presence }));
      return out;
    }
    if (!this.everJoined) { this.lastError = 'message before welcome'; return []; }
    if (t === 'op') {
      const c = decodeChange(msg.change, Number.MAX_SAFE_INTEGER);
      if (typeof c === 'string') { this.lastError = c; return []; }
      this.seq = Math.max(0, int(msg.seq));
      const h = { doc: this.confirmedDoc };
      for (const op of c.ops) apply(h, op);
      this.confirmedDoc = h.doc;
      this.recent.push({ seq: this.seq, actor: c.actor, by: c.by, label: c.label });
      while (this.recent.length > MAX_RECENT) this.recent.shift();
      if (c.actor === this.actor && this.pending.length && this.pending[0].cs === c.cs) {
        this.pending.shift();   // own change confirmed: visible already holds it
        if (!this.pending.length && !equivalent(this.visible, this.confirmedDoc)) { this.rebase(); this.changed = true; }
      } else if (!this.pending.length) {
        const v = { doc: this.visible };
        for (const op of c.ops) apply(v, op);
        this.visible = v.doc;
        this.changed = true;
      } else {
        this.rebase();
        this.changed = true;
      }
      return [];
    }
    if (t === 'reject') {
      const cs = Math.max(0, int(msg.cs));
      this.lastError = str(msg.error, 'change rejected');
      const i = this.pending.findIndex(p => p.cs === cs);
      if (i >= 0) { this.pending.splice(i, 1); this.rebase(); this.changed = true; }
      return [];
    }
    if (t === 'presence') {
      const p = decodePresence(msg.p);
      if (p.actor !== 0 && p.actor !== this.actor) { this.peers.set(p.actor, p); this.changed = true; }
      return [];
    }
    if (t === 'leave') {
      this.peers.delete(Math.max(0, int(msg.actor)));
      this.changed = true;
      return [];
    }
    if (t === 'error') { this.lastError = str(msg.error, 'host error'); return []; }
    return [];
  }

  /** A local edit: applied at once and recorded for undo. Returns the line to send ("" offline or no-op). */
  edit(ops: Op[], label: string): string {
    if (!this.everJoined) { this.lastError = 'not joined'; return ''; }
    const entry: Entry = { label: utf8Prefix(label, LIMITS.maxLabelBytes), steps: [] };
    const v = { doc: this.visible };
    for (const op of ops) {
      const inv = inverse(v.doc, op);
      if (!apply(v, op)) continue;
      entry.steps.push({ forward: op, inverse: inv });
    }
    this.visible = v.doc;
    if (!entry.steps.length) return '';
    this.redoStack.length = 0;
    const c: Change = { actor: this.actor, cs: ++this.clientSeq, base: 0, label: entry.label, by: '', ops: entry.steps.map(s => s.forward) };
    this.pending.push({ cs: c.cs, change: c });
    this.undoStack.push(entry);
    while (this.undoStack.length > MAX_UNDO) this.undoStack.shift();
    return this.joined ? this.send(c) : '';
  }

  /** The same from a whole edited document (diff against document()). */
  commit(after: Json, label: string): string { return this.edit(diff(this.visible, after), label); }

  undo(): UndoResult { return this.step(this.undoStack, this.redoStack); }
  redo(): UndoResult { return this.step(this.redoStack, this.undoStack); }

  private step(from: Entry[], to: Entry[]): UndoResult {
    const r: UndoResult = { line: '', label: '', applied: 0, skipped: 0, done: false };
    if (!from.length || !this.everJoined) return r;
    const e = from.pop()!;
    r.label = e.label;
    const back: Entry = { label: e.label, steps: [] };
    const v = { doc: this.visible };
    for (let i = e.steps.length - 1; i >= 0; --i) {
      const s = e.steps[i];
      if (!effectHolds(v.doc, s.forward)) { ++r.skipped; continue; }
      for (const inv of s.inverse) {
        const again = inverse(v.doc, inv);
        if (!apply(v, inv)) continue;
        back.steps.push({ forward: inv, inverse: again });
      }
      ++r.applied;
    }
    this.visible = v.doc;
    if (!back.steps.length) return r;
    const c: Change = { actor: this.actor, cs: ++this.clientSeq, base: 0, label: e.label, by: '', ops: back.steps.map(s => s.forward) };
    this.pending.push({ cs: c.cs, change: c });
    to.push(back);
    while (to.length > MAX_UNDO) to.shift();
    r.done = true;
    r.line = this.joined ? this.send(c) : '';
    return r;
  }

  /** Presence: returns the line to send ("" when unchanged or offline). */
  setPresence(state: unknown): string {
    const s = sanitizePresenceState(state);
    if (equivalent(s, this.presence)) return '';
    this.presence = s;
    if (!this.joined) return '';
    return JSON.stringify({ t: 'presence', state: this.presence });
  }
  ownPresence(): JsonObject { return this.presence; }
}
