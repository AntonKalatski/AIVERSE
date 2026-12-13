/** Motion Director sequence documents (engine/animation/director/MotionSequence.h, *.motion.json) and the generic
 *  sequencer lane model the timeline renders. Pure functions, no React: covered by tests/motionDirector.test.mjs. */

export type Vec3 = [number, number, number];
export type Quat = [number, number, number, number];

export interface TimingKey { t: number; d: number }
export interface RootTrack {
  path: Vec3[]; interpolation?: 'linear' | 'catmullRom'; closed?: boolean; timing?: TimingKey[];
  facing?: 'path' | 'fixed' | 'lookAt'; yaw?: number; yawOffset?: number; lookAt?: Vec3;
}
export interface EffectorKey { t: number; position: Vec3; rotation?: Quat; weight?: number; contact?: boolean }
export interface EffectorTrack { id: string; bone?: string; role?: string; space?: 'world' | 'root'; fade?: number; keys: EffectorKey[] }
export interface KeyPoseBone { bone: string; rotation: Quat; translation?: Vec3 }
export interface KeyPose { id: string; t: number; hold?: number; bones?: KeyPoseBone[]; sourceClip?: string; sourceTime?: number }
export interface PromptSegment { start: number; end: number; text: string }
export interface ClipReference { clip: string; start: number; offset?: number; speed?: number; weight?: number; loop?: boolean }
export interface SequenceNotify { t: number; name: string }
export interface MotionDoc {
  version: number; name?: string; duration: number; fps: number; skeleton?: string; profile?: string; seed?: number;
  provider: string; providerParams?: Record<string, unknown>; root?: RootTrack; effectors?: EffectorTrack[];
  keyPoses?: KeyPose[]; prompts?: PromptSegment[]; clips?: ClipReference[]; notifies?: SequenceNotify[];
}
export interface Diagnostic { path: string; message: string }

/** Generic sequencer lane: the same timeline renders animation constraints today and camera/event tracks later. */
export type LaneKind = 'root' | 'effector' | 'keyPose' | 'prompt' | 'clip' | 'notify';
export interface LaneItem { index: number; start: number; end?: number; label: string; flag?: 'contact' | 'hold' }
export interface Lane { id: string; kind: LaneKind; label: string; track?: number; items: LaneItem[] }
export interface Selection { lane: string; item: number }

export const HUMANOID_EFFECTOR_ROLES = ['LeftHand', 'RightHand', 'LeftFoot', 'RightFoot', 'Head', 'Hips'] as const;

export function emptyDoc(name: string, skeleton = '', duration = 3, fps = 30): MotionDoc {
  return { version: 1, name, duration, fps, skeleton, provider: 'director.stub' };
}

export function lanes(doc: MotionDoc): Lane[] {
  const out: Lane[] = [];
  if (doc.root) out.push({ id: 'root', kind: 'root', label: 'Root path', items: (doc.root.timing ?? []).map((k, index) => ({ index, start: k.t, label: k.d.toFixed(2) + ' m' })) });
  (doc.effectors ?? []).forEach((e, track) => out.push({
    id: 'effector:' + e.id, kind: 'effector', track, label: e.id + (e.role ? ' · ' + e.role : e.bone ? ' · ' + e.bone.split('/').pop() : ''),
    items: e.keys.map((k, index) => ({ index, start: k.t, label: k.position.map(v => v.toFixed(2)).join(', '), flag: k.contact ? 'contact' : undefined })),
  }));
  if (doc.keyPoses?.length) out.push({ id: 'keyPoses', kind: 'keyPose', label: 'Key poses', items: doc.keyPoses.map((k, index) => ({
    index, start: k.t, end: k.hold ? k.t + k.hold : undefined, label: k.id, flag: k.hold ? 'hold' : undefined })) });
  if (doc.prompts?.length) out.push({ id: 'prompts', kind: 'prompt', label: 'Prompt', items: doc.prompts.map((p, index) => ({ index, start: p.start, end: p.end, label: p.text })) });
  if (doc.clips?.length) out.push({ id: 'clips', kind: 'clip', label: 'Reference clips', items: doc.clips.map((c, index) => ({ index, start: c.start, end: doc.duration, label: c.clip })) });
  if (doc.notifies?.length) out.push({ id: 'notifies', kind: 'notify', label: 'Events', items: doc.notifies.map((n, index) => ({ index, start: n.t, label: n.name })) });
  return out;
}

/** All key times (for jump-to-key and ruler ticks), sorted, deduplicated within 1 ms. */
export function keyTimes(doc: MotionDoc): number[] {
  const all = lanes(doc).flatMap(l => l.items.flatMap(i => i.end !== undefined && l.kind !== 'clip' ? [i.start, i.end] : [i.start])).sort((a, b) => a - b);
  const out: number[] = [];
  for (const t of all) if (!out.length || t - out[out.length - 1] > 0.001) out.push(t);
  return out;
}

export const snap = (t: number, fps: number) => Math.round(t * fps) / fps;
const clone = <T>(v: T): T => JSON.parse(JSON.stringify(v)) as T;
const sortBy = <T>(items: T[], key: (v: T) => number) => items.sort((a, b) => key(a) - key(b));

function uniqueId(base: string, taken: Iterable<string>): string {
  const used = new Set(taken);
  if (!used.has(base)) return base;
  for (let i = 2; ; ++i) if (!used.has(base + i)) return base + i;
}

export function addEffector(doc: MotionDoc, role: string, time: number, position: Vec3): MotionDoc {
  const next = clone(doc);
  const id = uniqueId(role.charAt(0).toLowerCase() + role.slice(1), (next.effectors ?? []).map(e => e.id));
  (next.effectors ??= []).push({ id, role, space: 'world', fade: 0.2, keys: [{ t: snap(time, doc.fps), position }] });
  return next;
}

/** Adds a key to an effector track at `time` (copying the nearest key's position), keeping keys sorted.
 *  Returns the document and the new key's index; an existing key at the same frame is reused. */
export function addEffectorKey(doc: MotionDoc, track: number, time: number): { doc: MotionDoc; index: number } {
  const next = clone(doc);
  const e = next.effectors![track];
  const t = snap(time, doc.fps);
  const same = e.keys.findIndex(k => Math.abs(k.t - t) < 0.5 / doc.fps);
  if (same >= 0) return { doc: next, index: same };
  const near = e.keys.reduce((best, k, i) => Math.abs(k.t - t) < Math.abs(e.keys[best].t - t) ? i : best, 0);
  e.keys.push({ ...clone(e.keys[near] ?? { position: [0, 1, 0] as Vec3 }), t, contact: false });
  sortBy(e.keys, k => k.t);
  return { doc: next, index: e.keys.findIndex(k => k.t === t) };
}

export function addKeyPose(doc: MotionDoc, time: number, bone: string): { doc: MotionDoc; index: number } {
  const next = clone(doc);
  const id = uniqueId('pose', (next.keyPoses ?? []).map(k => k.id));
  const t = snap(time, doc.fps);
  (next.keyPoses ??= []).push({ id, t, bones: [{ bone, rotation: [0, 0, 0, 1] }] });
  sortBy(next.keyPoses, k => k.t);
  return { doc: next, index: next.keyPoses.findIndex(k => k.id === id) };
}

export function addPrompt(doc: MotionDoc, time: number, text: string): MotionDoc {
  const next = clone(doc);
  const start = snap(Math.min(time, Math.max(0, doc.duration - 1 / doc.fps)), doc.fps);
  (next.prompts ??= []).push({ start, end: Math.min(doc.duration, start + 1), text });
  sortBy(next.prompts, p => p.start);
  return next;
}

export function addRootPath(doc: MotionDoc, length = 3): MotionDoc {
  const next = clone(doc);
  next.root = { path: [[0, 0, 0], [0, 0, length]], interpolation: 'catmullRom', facing: 'path', timing: [{ t: 0, d: 0 }, { t: doc.duration, d: length }] };
  return next;
}

export function addPathPoint(doc: MotionDoc): MotionDoc {
  const next = clone(doc);
  const p = next.root!.path;
  const last = p[p.length - 1], prev = p[p.length - 2] ?? [0, 0, 0];
  p.push([last[0] + (last[0] - prev[0]), last[1], last[2] + (last[2] - prev[2])]);
  return next;
}

/** Moves an item in a lane to a new time (frame-snapped, clamped to the sequence) and keeps the lane sorted.
 *  Returns the item's new index. Prompt segments and holds keep their length. */
export function moveItem(doc: MotionDoc, lane: Lane, index: number, time: number): { doc: MotionDoc; index: number } {
  const next = clone(doc);
  const t = Math.max(0, Math.min(doc.duration, snap(time, doc.fps)));
  const reorder = <T>(items: T[], at: (v: T) => number, set: (v: T, t: number) => void) => {
    const item = items[index];
    set(item, t);
    sortBy(items, at);
    return items.indexOf(item);
  };
  switch (lane.kind) {
  case 'root': return { doc: next, index: reorder(next.root!.timing!, k => k.t, (k, v) => { k.t = v; }) };
  case 'effector': return { doc: next, index: reorder(next.effectors![lane.track!].keys, k => k.t, (k, v) => { k.t = v; }) };
  case 'keyPose': return { doc: next, index: reorder(next.keyPoses!, k => k.t, (k, v) => { k.t = v; }) };
  case 'prompt': return { doc: next, index: reorder(next.prompts!, p => p.start, (p, v) => { const len = p.end - p.start; p.start = Math.min(v, doc.duration - len); p.end = p.start + len; }) };
  case 'clip': return { doc: next, index: reorder(next.clips!, c => c.start, (c, v) => { c.start = v; }) };
  case 'notify': return { doc: next, index: reorder(next.notifies!, n => n.t, (n, v) => { n.t = v; }) };
  }
}

/** Removes an item; empty effector tracks and empty lanes disappear. */
export function removeItem(doc: MotionDoc, lane: Lane, index: number): MotionDoc {
  const next = clone(doc);
  switch (lane.kind) {
  case 'root': next.root!.timing!.splice(index, 1); break;
  case 'effector': {
    const keys = next.effectors![lane.track!].keys;
    keys.splice(index, 1);
    if (!keys.length) next.effectors!.splice(lane.track!, 1);
    break;
  }
  case 'keyPose': next.keyPoses!.splice(index, 1); break;
  case 'prompt': next.prompts!.splice(index, 1); break;
  case 'clip': next.clips!.splice(index, 1); break;
  case 'notify': next.notifies!.splice(index, 1); break;
  }
  return next;
}

/** Top-down (X/Z) projection of the root path, effector targets and the sampled root into a width x height box. */
export function topDown(points: Vec3[], width: number, height: number, pad = 14) {
  const xs = points.map(p => p[0]), zs = points.map(p => p[2]);
  if (!points.length) return (p: Vec3): [number, number] => [width / 2 + p[0], height / 2 - p[2]];
  const minX = Math.min(...xs), maxX = Math.max(...xs), minZ = Math.min(...zs), maxZ = Math.max(...zs);
  const span = Math.max(maxX - minX, maxZ - minZ, 1);
  const k = Math.min(width - 2 * pad, height - 2 * pad) / span;
  const cx = (minX + maxX) / 2, cz = (minZ + maxZ) / 2;
  return (p: Vec3): [number, number] => [width / 2 + (p[0] - cx) * k, height / 2 - (p[2] - cz) * k];
}

/** Polyline through the path as the engine draws it (Catmull-Rom with reflected open ends), for the overlay only. */
export function pathPolyline(root: RootTrack, samplesPerSegment = 12): Vec3[] {
  const p = root.path;
  if (p.length < 2) return p.slice();
  const n = p.length, segs = root.closed ? n : n - 1;
  const at = (i: number): Vec3 => root.closed ? p[((i % n) + n) % n] : p[Math.max(0, Math.min(n - 1, i))];
  const ctrl = (i: number, o: number): Vec3 => {
    if (root.closed) return at(i + o);
    const j = i + o;
    if (j < 0) return [2 * p[0][0] - p[1][0], 2 * p[0][1] - p[1][1], 2 * p[0][2] - p[1][2]];
    if (j >= n) return [2 * p[n - 1][0] - p[n - 2][0], 2 * p[n - 1][1] - p[n - 2][1], 2 * p[n - 1][2] - p[n - 2][2]];
    return p[j];
  };
  const out: Vec3[] = [];
  for (let s = 0; s < segs; ++s) for (let k = 0; k < samplesPerSegment || (s === segs - 1 && k === samplesPerSegment); ++k) {
    const t = k / samplesPerSegment, a = ctrl(s, -1), b = at(s), c = at(s + 1), d = ctrl(s, 2);
    if (root.interpolation === 'linear') { out.push([b[0] + (c[0] - b[0]) * t, b[1] + (c[1] - b[1]) * t, b[2] + (c[2] - b[2]) * t]); continue; }
    const t2 = t * t, t3 = t2 * t;
    const h = (i: 0 | 1 | 2) => b[i] * (2 * t3 - 3 * t2 + 1) + (c[i] - a[i]) * 0.5 * (t3 - 2 * t2 + t) + c[i] * (3 * t2 - 2 * t3) + (d[i] - b[i]) * 0.5 * (t3 - t2);
    out.push([h(0), h(1), h(2)]);
  }
  return out;
}
