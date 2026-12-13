/**
 * COLLAB document operations for the browser participant (docs/collab.md, C10): a TypeScript port of
 * engine/collab/Document.{h,cpp}. The same JSON tree, id-addressed arrays ("#<id>" path segments) and
 * operation encoding, so a browser replica applies the host's operations exactly like a native one.
 *
 * GPU-TWIN: exempt — control and I/O (operation log and merge of authored documents), no bulk numeric work.
 */

export type Json = null | boolean | number | string | Json[] | { [key: string]: Json };
export type JsonObject = { [key: string]: Json };
export interface PathSeg { key: string; byId: boolean }
export type Path = PathSeg[];
export type OpKind = 'set' | 'erase' | 'insert' | 'remove' | 'move';
export interface Op { k: OpKind; path: Path; id: string; after: string; value: Json }

export const MAX_PATH_DEPTH = 32;

const isObject = (v: Json | undefined): v is JsonObject => typeof v === 'object' && v !== null && !Array.isArray(v);
const has = (o: JsonObject, k: string): boolean => Object.prototype.hasOwnProperty.call(o, k);
export const clone = <T extends Json>(v: T): T => (v === null || typeof v !== 'object' ? v : structuredClone(v));

export function elementId(item: Json | undefined): string {
  if (!isObject(item) || !has(item, 'id')) return '';
  const id = item.id;
  if (typeof id === 'string') return id;
  if (typeof id === 'number') return String(id);
  return '';
}

export function keyedArray(array: Json | undefined): boolean {
  if (!Array.isArray(array) || array.length === 0) return false;
  const seen = new Set<string>();
  for (const item of array) {
    const id = elementId(item);
    if (!id || seen.has(id)) return false;
    seen.add(id);
  }
  return true;
}

function escapeSeg(s: PathSeg): string {
  let out = '';
  let key = s.key;
  if (!s.byId && key.startsWith('#')) { out = '~2'; key = key.slice(1); }
  for (const c of key) out += c === '~' ? '~0' : c === '/' ? '~1' : c;
  return s.byId ? '#' + out : out;
}

export function pathText(path: Path): string { return path.map(s => '/' + escapeSeg(s)).join(''); }

export function parsePath(text: string): Path | null {
  const out: Path = [];
  if (text === '') return out;
  if (text[0] !== '/') return null;
  let i = 1;
  for (;;) {
    if (out.length >= MAX_PATH_DEPTH) return null;
    let byId = false;
    if (i < text.length && text[i] === '#') { byId = true; ++i; }
    let raw = '';
    while (i < text.length && text[i] !== '/') raw += text[i++];
    let key = '';
    for (let k = 0; k < raw.length; ++k) {
      if (raw[k] !== '~') { key += raw[k]; continue; }
      if (k + 1 >= raw.length) return null;
      const e = raw[++k];
      if (e === '0') key += '~';
      else if (e === '1') key += '/';
      else if (e === '2' && k === 1 && !byId) key += '#';
      else return null;
    }
    if (byId && !key) return null;
    out.push({ key, byId });
    if (i >= text.length) return out;
    ++i;
  }
}

/** Plain member path from keys: key('map', 'name'). */
export const key = (...keys: string[]): Path => keys.map(k => ({ key: k, byId: false }));
export const byId = (id: string): PathSeg => ({ key: id, byId: true });

export const opSet = (path: Path, value: Json): Op => ({ k: 'set', path, id: '', after: '', value });
export const opErase = (path: Path): Op => ({ k: 'erase', path, id: '', after: '', value: null });
export const opInsert = (path: Path, element: Json, after = ''): Op => ({ k: 'insert', path, id: elementId(element), after, value: element });
export const opRemove = (path: Path, id: string): Op => ({ k: 'remove', path, id, after: '', value: null });
export const opMove = (path: Path, id: string, after: string): Op => ({ k: 'move', path, id, after, value: null });

function indexOf(array: Json | undefined, id: string): number {
  if (!Array.isArray(array) || !id) return -1;
  for (let i = 0; i < array.length; ++i) if (elementId(array[i]) === id) return i;
  return -1;
}
function insertPos(array: Json[], after: string): number {
  if (!after) return 0;
  const i = indexOf(array, after);
  return i < 0 ? array.length : i + 1;
}
const previousId = (array: Json[], i: number): string => (i === 0 ? '' : elementId(array[i - 1]));

export function find(doc: Json, path: Path): Json | undefined {
  let at: Json | undefined = doc;
  for (const s of path) {
    if (s.byId) {
      const i = indexOf(at, s.key);
      if (i < 0) return undefined;
      at = (at as Json[])[i];
    } else {
      if (!isObject(at) || !has(at, s.key)) return undefined;
      at = at[s.key];
    }
  }
  return at;
}

/** Structural equality where object member order does not matter. */
export function equivalent(a: Json | undefined, b: Json | undefined): boolean {
  if (a === b) return true;
  if (a === undefined || b === undefined || a === null || b === null) return a === b;
  if (Array.isArray(a)) {
    if (!Array.isArray(b) || a.length !== b.length) return false;
    for (let i = 0; i < a.length; ++i) if (!equivalent(a[i], b[i])) return false;
    return true;
  }
  if (isObject(a)) {
    if (!isObject(b)) return false;
    const ka = Object.keys(a);
    if (ka.length !== Object.keys(b).length) return false;
    for (const k of ka) if (!has(b, k) || !equivalent(a[k], b[k])) return false;
    return true;
  }
  return false;   // different primitives (=== failed)
}

/**
 * Applies one operation in place; false when it changed nothing. The root document is passed in a holder so
 * a root Set can replace it: { doc }.
 */
export function apply(holder: { doc: Json }, op: Op): boolean {
  switch (op.k) {
    case 'set': {
      if (op.path.length === 0) { if (equivalent(holder.doc, op.value)) return false; holder.doc = clone(op.value); return true; }
      let at: Json = holder.doc;
      for (let i = 0; i + 1 < op.path.length; ++i) {
        const s = op.path[i];
        if (s.byId) {
          const k = indexOf(at, s.key);
          if (k < 0) return false;
          at = (at as Json[])[k];
        } else {
          if (!isObject(at)) return false;
          if (!has(at, s.key)) at[s.key] = {};
          at = at[s.key];
        }
      }
      const last = op.path[op.path.length - 1];
      if (last.byId) {
        const k = indexOf(at, last.key);
        if (k < 0 || !isObject(op.value) || elementId(op.value) !== last.key) return false;
        const arr = at as Json[];
        if (equivalent(arr[k], op.value)) return false;
        arr[k] = clone(op.value);
        return true;
      }
      if (!isObject(at)) return false;
      if (has(at, last.key) && equivalent(at[last.key], op.value)) return false;
      at[last.key] = clone(op.value);
      return true;
    }
    case 'erase': {
      if (op.path.length === 0 || op.path[op.path.length - 1].byId) return false;
      const parent = find(holder.doc, op.path.slice(0, -1));
      const k = op.path[op.path.length - 1].key;
      if (!isObject(parent) || !has(parent, k)) return false;
      delete parent[k];
      return true;
    }
    case 'insert': {
      const array = find(holder.doc, op.path);
      if (!Array.isArray(array) || !op.id || elementId(op.value) !== op.id) return false;
      if (indexOf(array, op.id) >= 0) return false;
      array.splice(insertPos(array, op.after), 0, clone(op.value));
      return true;
    }
    case 'remove': {
      const array = find(holder.doc, op.path);
      const i = indexOf(array, op.id);
      if (i < 0) return false;
      (array as Json[]).splice(i, 1);
      return true;
    }
    case 'move': {
      const array = find(holder.doc, op.path);
      if (!Array.isArray(array) || op.id === op.after) return false;
      const i = indexOf(array, op.id);
      if (i < 0) return false;
      if (previousId(array, i) === op.after) return false;
      if (op.after && indexOf(array, op.after) < 0 && i + 1 === array.length) return false;
      const [element] = array.splice(i, 1);
      array.splice(insertPos(array, op.after), 0, element);
      return true;
    }
  }
  return false;
}

/** Operations that undo `op`, computed on `doc` BEFORE `op` is applied; empty when `op` is a no-op. */
export function inverse(doc: Json, op: Op): Op[] {
  const probe = { doc: clone(doc) };
  if (!apply(probe, op)) return [];
  switch (op.k) {
    case 'set':
    case 'erase': {
      const old = find(doc, op.path);
      if (old !== undefined) return [opSet(op.path, clone(old))];
      let created = op.path;
      for (let n = 1; n <= op.path.length; ++n) {
        const prefix = op.path.slice(0, n);
        if (find(doc, prefix) === undefined) { created = prefix; break; }
      }
      return [opErase(created)];
    }
    case 'insert': return [opRemove(op.path, op.id)];
    case 'remove': {
      const array = find(doc, op.path) as Json[];
      const i = indexOf(array, op.id);
      return [opInsert(op.path, clone(array[i]), previousId(array, i))];
    }
    case 'move': {
      const array = find(doc, op.path) as Json[];
      const i = indexOf(array, op.id);
      return [opMove(op.path, op.id, previousId(array, i))];
    }
  }
  return [];
}

/** True while the effect of an applied `op` still stands in `doc`. */
export function effectHolds(doc: Json, op: Op): boolean {
  switch (op.k) {
    case 'set': { const at = find(doc, op.path); return at !== undefined && equivalent(at, op.value); }
    case 'erase': return find(doc, op.path) === undefined;
    case 'insert': return indexOf(find(doc, op.path), op.id) >= 0;
    case 'remove': { const a = find(doc, op.path); return a === undefined || indexOf(a, op.id) < 0; }
    case 'move': {
      const a = find(doc, op.path);
      const i = indexOf(a, op.id);
      return i >= 0 && (previousId(a as Json[], i) === op.after || indexOf(a, op.after) < 0);
    }
  }
  return false;
}

function diffKeyed(a: Json[], b: Json[], at: Path, out: Op[]): void {
  const inB = new Map<string, Json>();
  for (const item of b) inB.set(elementId(item), item);
  const order: string[] = [];
  const inA = new Map<string, Json>();
  for (const item of a) {
    const id = elementId(item);
    if (inB.has(id)) { order.push(id); inA.set(id, item); }
    else out.push(opRemove([...at], id));
  }
  let prev = '';
  b.forEach((item, want) => {
    const id = elementId(item);
    const pos = order.indexOf(id);
    if (pos < 0) {
      out.push(opInsert([...at], clone(item), prev));
      order.splice(want, 0, id);
    } else {
      if (pos !== want) {
        out.push(opMove([...at], id, prev));
        order.splice(pos, 1);
        order.splice(want, 0, id);
      }
      at.push(byId(id));
      diffInto(inA.get(id)!, item, at, out);
      at.pop();
    }
    prev = id;
  });
}

function diffInto(a: Json, b: Json, at: Path, out: Op[]): void {
  if (isObject(a) && isObject(b)) {
    for (const k of Object.keys(a)) if (!has(b, k)) out.push(opErase([...at, { key: k, byId: false }]));
    for (const k of Object.keys(b)) {
      at.push({ key: k, byId: false });
      if (!has(a, k)) out.push(opSet([...at], clone(b[k])));
      else diffInto(a[k], b[k], at, out);
      at.pop();
    }
    return;
  }
  if (Array.isArray(a) && Array.isArray(b) && at.length > 0 && keyedArray(a) && keyedArray(b) && at.length < MAX_PATH_DEPTH) {
    diffKeyed(a, b, at, out);
    return;
  }
  if (!equivalent(a, b)) out.push(opSet([...at], clone(b)));
}

/** Operations that turn `a` into `b` (objects member by member, id-keyed arrays element by element). */
export function diff(a: Json, b: Json, at: Path = []): Op[] {
  const out: Op[] = [];
  diffInto(a, b, [...at], out);
  return out;
}

export function encodeOp(op: Op): JsonObject {
  const j: JsonObject = { k: op.k, p: pathText(op.path) };
  if (op.k === 'remove' || op.k === 'move') j.id = op.id;
  if (op.k === 'insert' || op.k === 'move') j.after = op.after;
  if (op.k === 'set' || op.k === 'insert') j.v = op.value;
  return j;
}

/** Hostile input: validates everything. Returns an error text instead of an op on failure. */
export function decodeOp(j: Json): Op | string {
  if (!isObject(j)) return 'op is not an object';
  const k = j.k;
  if (k !== 'set' && k !== 'erase' && k !== 'insert' && k !== 'remove' && k !== 'move') return 'unknown op kind';
  const path = typeof j.p === 'string' ? parsePath(j.p) : null;
  if (!path) return 'bad op path';
  switch (k) {
    case 'set':
      if (!has(j, 'v')) return 'set without value';
      return opSet(path, j.v);
    case 'erase':
      if (path.length === 0 || path[path.length - 1].byId) return 'erase needs a member path';
      return opErase(path);
    case 'insert': {
      const v = has(j, 'v') ? j.v : null;
      if (!elementId(v)) return 'insert needs an element with an id';
      if (typeof j.after !== 'string') return 'insert needs an anchor';
      return opInsert(path, v, j.after);
    }
    case 'remove':
    case 'move': {
      if (typeof j.id !== 'string' || !j.id) return 'op needs an element id';
      if (k === 'remove') return opRemove(path, j.id);
      if (typeof j.after !== 'string') return 'move needs an anchor';
      return opMove(path, j.id, j.after);
    }
  }
}
