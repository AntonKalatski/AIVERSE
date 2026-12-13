/**
 * The session's map as the browser Studio shows it (docs/collab.md, C10). Pure: reads the COLLAB document
 * ({"map": MapDoc JSON, "grid": tiles, "files": ...}, apps/editor/core/MapCollab.h) and turns Hierarchy /
 * Inspector actions into document operations. Tested in tests/collabMapView.test.mjs.
 */
import { byId, find, key, opMove, opRemove, opSet, type Json, type JsonObject, type Op } from './doc.ts';
import type { FieldDescriptor } from '../propertyLogic.ts';

export interface WebEntity { id: string; name: string; kind: string; visible: boolean; owner?: number }

const isObject = (v: unknown): v is JsonObject => typeof v === 'object' && v !== null && !Array.isArray(v);
const ENTITIES = key('map', 'entities');
/** Members shown as their own fields (pos is split into X / Z); everything else scalar is listed after them. */
const RESERVED = new Set(['id', 'type', 'name', 'owner', 'pos', 'at']);

export function mapEntities(doc: Json): JsonObject[] {
  const list = find(doc, ENTITIES);
  return Array.isArray(list) ? list.filter(isObject) : [];
}

export function mapName(doc: Json): string {
  const n = find(doc, key('map', 'name'));
  return typeof n === 'string' && n ? n : 'Shared map';
}

const label = (e: JsonObject): string => {
  if (typeof e.name === 'string' && e.name) return e.name;
  const type = typeof e.type === 'string' && e.type ? e.type : 'entity';
  return `${type[0].toUpperCase()}${type.slice(1)} ${String(e.id ?? '')}`.trim();
};

/** Hierarchy rows: only entities with an id (the session addresses them by id). */
export function sceneEntities(doc: Json): WebEntity[] {
  return mapEntities(doc)
    .filter(e => typeof e.id === 'string' && e.id)
    .map(e => ({ id: e.id as string, name: label(e), kind: typeof e.type === 'string' ? e.type : 'Entity', visible: true,
      ...(typeof e.owner === 'number' ? { owner: e.owner } : {}) }));
}

const entity = (doc: Json, id: string): JsonObject | null => {
  const e = find(doc, [...ENTITIES, byId(id)]);
  return isObject(e) ? e : null;
};
const titleCase = (k: string): string => k.replace(/([a-z])([A-Z])/g, '$1 $2').replace(/^./, c => c.toUpperCase());

/** Inspector fields of one entity; null when it is gone (someone removed it). */
export function entityFields(doc: Json, id: string): FieldDescriptor[] | null {
  const e = entity(doc, id);
  if (!e) return null;
  const out: FieldDescriptor[] = [
    { key: 'name', label: 'Name', type: 'text', value: typeof e.name === 'string' ? e.name : '' },
    { key: 'type', label: 'Type', type: 'text', value: typeof e.type === 'string' ? e.type : '', editable: false },
  ];
  if (Array.isArray(e.pos) && e.pos.length >= 2 && typeof e.pos[0] === 'number' && typeof e.pos[1] === 'number') {
    out.push({ key: 'x', label: 'Position X', type: 'number', value: e.pos[0], step: 0.1 });
    out.push({ key: 'z', label: 'Position Z', type: 'number', value: e.pos[1], step: 0.1 });
  }
  if (typeof e.owner === 'number') out.push({ key: 'owner', label: 'Owner', type: 'number', value: e.owner, integer: true, min: 0, step: 1 });
  for (const [k, v] of Object.entries(e)) {
    if (RESERVED.has(k)) continue;
    if (typeof v === 'string') out.push({ key: k, label: titleCase(k), type: 'text', value: v });
    else if (typeof v === 'number') out.push({ key: k, label: titleCase(k), type: 'number', value: v });
    else if (typeof v === 'boolean') out.push({ key: k, label: titleCase(k), type: 'boolean', value: v });
  }
  return out;
}

/** The operations of one Inspector edit; throws on an unknown entity, field or a value of the wrong type. */
export function fieldOps(doc: Json, id: string, field: string, value: string | number | boolean): Op[] {
  const e = entity(doc, id);
  if (!e) throw new Error('Someone removed this object');
  const at = [...ENTITIES, byId(id)];
  if (field === 'x' || field === 'z') {
    if (typeof value !== 'number' || !Number.isFinite(value)) throw new Error('Position must be a number');
    if (!Array.isArray(e.pos) || e.pos.length < 2) throw new Error('This object has no flat position');
    const pos = [...e.pos] as Json[];
    pos[field === 'x' ? 0 : 1] = Math.round(value * 100) / 100;   // MapDoc writes positions with 2 decimals
    return [opSet([...at, { key: 'pos', byId: false }], pos)];
  }
  if (field === 'id' || field === 'type' || field === 'pos' || field === 'at') throw new Error(`${field} cannot be edited here`);
  const current = e[field];
  if (field === 'name') {
    if (typeof value !== 'string') throw new Error('Name must be text');
    return [opSet([...at, { key: 'name', byId: false }], value)];
  }
  if (current === undefined) throw new Error('Unknown property: ' + field);
  if (typeof current !== typeof value) throw new Error('Property type mismatch');
  if (field === 'owner' && (!Number.isInteger(value) || (value as number) < 0)) throw new Error('Owner must be a whole number');
  return [opSet([...at, { key: field, byId: false }], value)];
}

/** Hierarchy drag: entity goes before / after the target (or last). */
export function moveOps(doc: Json, entityId: string, targetId: string | null | undefined, placement: 'before' | 'after' | string): Op[] {
  const ids = mapEntities(doc).map(e => String(e.id ?? ''));
  if (!ids.includes(entityId)) throw new Error('Unknown entity: ' + entityId);
  const rest = ids.filter(i => i !== entityId);
  let to = targetId ? rest.indexOf(targetId) : rest.length;
  if (to < 0) to = rest.length; else if (targetId && placement === 'after') to += 1;
  const after = to === 0 ? '' : rest[to - 1];
  return [opMove(ENTITIES, entityId, after)];
}

export const removeOps = (entityIds: string[]): Op[] => entityIds.map(id => opRemove(ENTITIES, id));
