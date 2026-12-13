import type { StudioMenuItem } from './ui/StudioContextMenu';
import { knownPart, PROTECTED_PARTS } from './studioSurfaces.ts';

/**
 * Studio contribution registry: the one place where menu items, menu overrides and slot content come from
 * besides the built-in menu definitions. Built-in Studio UI and plugins use the same registry, so a plugin
 * can add to anything that is registered here and change or hide built-in menu items by their stable path.
 *
 * Every contribution has an owner (`studio` or a plugin id). `disposeOwner` removes everything an owner added,
 * which is how a plugin is disabled or reloaded without restarting Studio.
 */
export interface Disposable { dispose(): void }

/** `studio` or a plugin id, the same rule as plugin ids in the native host. */
const OWNER = /^(studio|[a-z0-9][a-z0-9-]{1,62})$/;
const LOCAL_ID = /^[A-Za-z0-9][A-Za-z0-9_.-]{0,63}$/;
/** Menu path: a top menu id, then submenu item ids (`window`, `window/appearance`). */
const MENU_PATH = /^[A-Za-z0-9][A-Za-z0-9_.:-]{0,63}(\/[A-Za-z0-9][A-Za-z0-9_.:-]{0,127}){0,3}$/;

export interface MenuItemContribution {
  /** Local id; the registered item id is `<owner>:<id>`. */
  id: string;
  label: string;
  shortcut?: string;
  separator?: boolean;
  danger?: boolean;
  checked?: () => boolean;
  disabled?: () => boolean;
  /** Place before or after a sibling id (built-in `save`, or `<owner>:<id>`); default is the end. */
  before?: string;
  after?: string;
  run: () => void;
}

/** Changes to an existing item. `hidden` removes it from the menu and the command palette; `disabled` can only
 * disable, never enable an item Studio disabled for its own state. */
export interface MenuItemOverride { label?: string; hidden?: boolean; disabled?: boolean }

export interface SlotContribution<P = unknown> {
  /** Local id; the registered id is `<owner>:<id>`. */
  id: string;
  /** Lower first; ties keep registration order. */
  order?: number;
  render: (props: P) => unknown;
}

/**
 * Change to a built-in part of a Studio window (P4, `<StudioPart>`). `hidden` removes the part; `replace` renders
 * instead of it (it receives the default content, to reuse or ignore); `wrap` renders around it. Several plugins
 * may wrap the same part (lower `order` is inner); only the last registered `replace` applies.
 */
export interface PartOverride<P = unknown> {
  /** Local id; the registered id is `<owner>:<id>`. */
  id: string;
  order?: number;
  hidden?: boolean;
  replace?: (props: P, original: unknown) => unknown;
  wrap?: (props: P, inner: unknown) => unknown;
}
export interface RegisteredPart { owner: string; key: string; order: number; seq: number; override: PartOverride<never> }
/** How `<StudioPart>` renders a part: hidden, or the default with an optional replacement and wraps (inner first). */
export interface PartPlan { hidden: boolean; replace?: RegisteredPart; wraps: readonly RegisteredPart[] }

interface MenuEntry { owner: string; menu: string; item: MenuItemContribution; seq: number }
interface OverrideEntry { owner: string; path: string; patch: MenuItemOverride; seq: number }
export interface RegisteredSlot { owner: string; key: string; order: number; seq: number; render: (props: never) => unknown }

let menuItems: MenuEntry[] = [];
let overrides: OverrideEntry[] = [];
const slots = new Map<string, RegisteredSlot[]>();
const parts = new Map<string, RegisteredPart[]>();
let seq = 0;
let revision = 0;
const listeners = new Set<() => void>();

function changed() {
  revision++;
  for (const listener of [...listeners]) listener();
}
function checkOwner(owner: string) {
  if (!OWNER.test(owner)) throw new Error('Invalid contribution owner: ' + owner);
}
function once(remove: () => void): Disposable {
  let live = true;
  return { dispose() { if (live) { live = false; remove(); changed(); } } };
}

/** Adds an item to a menu (`file`, `edit`, `window`) or to a submenu (`window/appearance`). */
export function contributeMenuItem(owner: string, menu: string, item: MenuItemContribution): Disposable {
  checkOwner(owner);
  if (!MENU_PATH.test(menu)) throw new Error('Invalid menu path: ' + menu);
  if (!LOCAL_ID.test(item.id)) throw new Error('Invalid menu item id: ' + item.id);
  if (!item.label || item.label.length > 160) throw new Error('Invalid menu item label');
  const key = owner + ':' + item.id;
  if (menuItems.some(e => e.menu === menu && e.owner + ':' + e.item.id === key)) throw new Error('Duplicate menu item: ' + key);
  const entry: MenuEntry = { owner, menu, item, seq: ++seq };
  menuItems = [...menuItems, entry];
  changed();
  return once(() => { menuItems = menuItems.filter(e => e !== entry); });
}

/** Changes or hides an existing item by path: `edit/dup`, `window/appearance/dark`, `window/<owner>:<id>`. */
export function overrideMenuItem(owner: string, path: string, patch: MenuItemOverride): Disposable {
  checkOwner(owner);
  if (!MENU_PATH.test(path) || !path.includes('/')) throw new Error('Invalid menu item path: ' + path);
  if (patch.label !== undefined && (!patch.label || patch.label.length > 160)) throw new Error('Invalid menu item label');
  const entry: OverrideEntry = { owner, path, patch: { ...patch }, seq: ++seq };
  overrides = [...overrides, entry];
  changed();
  return once(() => { overrides = overrides.filter(e => e !== entry); });
}

/** Adds content to a named slot of a Studio window (`inspector.sections`, `statusbar.right`, ...). */
export function contributeSlot<P>(owner: string, slot: string, content: SlotContribution<P>): Disposable {
  checkOwner(owner);
  if (!LOCAL_ID.test(slot)) throw new Error('Invalid slot id: ' + slot);
  if (!LOCAL_ID.test(content.id)) throw new Error('Invalid slot content id: ' + content.id);
  const key = owner + ':' + content.id;
  const list = slots.get(slot) ?? [];
  if (list.some(e => e.key === key)) throw new Error('Duplicate slot content: ' + key);
  const entry: RegisteredSlot = { owner, key, order: content.order ?? 0, seq: ++seq, render: content.render as (props: never) => unknown };
  slots.set(slot, [...list, entry].sort((a, b) => a.order - b.order || a.seq - b.seq));
  changed();
  return once(() => {
    const rest = (slots.get(slot) ?? []).filter(e => e !== entry);
    if (rest.length) slots.set(slot, rest); else slots.delete(slot);
  });
}

/** Wraps, replaces or hides a built-in part (`inspector.component`, `window.console`, ...); see studioSurfaces.ts. */
export function overridePart<P>(owner: string, part: string, override: PartOverride<P>): Disposable {
  checkOwner(owner);
  if (!LOCAL_ID.test(part) || !knownPart(part)) throw new Error('Unknown Studio part: ' + part);
  if (PROTECTED_PARTS.includes(part)) throw new Error('This part cannot be changed by plugins: ' + part);
  if (!LOCAL_ID.test(override.id)) throw new Error('Invalid part override id: ' + override.id);
  const kinds = [override.hidden === true, typeof override.replace === 'function', typeof override.wrap === 'function'].filter(Boolean).length;
  if (kinds !== 1) throw new Error('A part override sets exactly one of hidden, replace or wrap');
  const key = owner + ':' + override.id;
  const list = parts.get(part) ?? [];
  if (list.some(e => e.key === key)) throw new Error('Duplicate part override: ' + key);
  const entry: RegisteredPart = { owner, key, order: override.order ?? 0, seq: ++seq, override: override as PartOverride<never> };
  parts.set(part, [...list, entry].sort((a, b) => a.order - b.order || a.seq - b.seq));
  changed();
  return once(() => {
    const rest = (parts.get(part) ?? []).filter(e => e !== entry);
    if (rest.length) parts.set(part, rest); else parts.delete(part);
  });
}

const NO_PLAN: PartPlan = Object.freeze({ hidden: false, wraps: Object.freeze([]) as readonly RegisteredPart[] });
export function partPlan(part: string): PartPlan {
  const list = parts.get(part);
  if (!list) return NO_PLAN;
  let replace: RegisteredPart | undefined;
  for (const e of list) if (e.override.replace && (!replace || e.seq > replace.seq)) replace = e;
  return { hidden: list.some(e => e.override.hidden), replace, wraps: list.filter(e => e.override.wrap) };
}

export function slotContributions(slot: string): readonly RegisteredSlot[] { return slots.get(slot) ?? []; }

export type PartChange = 'replace' | 'wrap' | 'hide';
const changeOf = (e: RegisteredPart): PartChange => (e.override.hidden ? 'hide' : e.override.replace ? 'replace' : 'wrap');
/** Who changes a built-in part and how (for markers on windows a plugin replaced or wrapped). */
export function partChanges(part: string): readonly { owner: string; change: PartChange }[] {
  return (parts.get(part) ?? []).map(e => ({ owner: e.owner, change: changeOf(e) }));
}
/** Every built-in part one owner changes (Plugin Manager lists them). */
export function ownerPartChanges(owner: string): readonly { part: string; change: PartChange }[] {
  const out: { part: string; change: PartChange }[] = [];
  for (const [part, list] of parts) for (const e of list) if (e.owner === owner) out.push({ part, change: changeOf(e) });
  return out.sort((a, b) => a.part.localeCompare(b.part));
}
const ownerLabels = new Map<string, string>();
/** Display name of an owner ("Human Creator 0.1.0"); the plugin host sets it when a plugin starts. */
export function setOwnerLabel(owner: string, label: string): void { ownerLabels.set(owner, label.slice(0, 120)); }
export function ownerLabel(owner: string): string { return ownerLabels.get(owner) ?? owner; }

/** Removes everything one owner contributed (disable or reload a plugin). */
export function disposeOwner(owner: string): void {
  let removed = false;
  const keep = <T extends { owner: string }>(list: T[]) => { const next = list.filter(e => e.owner !== owner); removed ||= next.length !== list.length; return next; };
  menuItems = keep(menuItems);
  overrides = keep(overrides);
  for (const [slot, list] of slots) {
    const next = keep(list);
    if (next.length) slots.set(slot, next); else slots.delete(slot);
  }
  for (const [part, list] of parts) {
    const next = keep(list);
    if (next.length) parts.set(part, next); else parts.delete(part);
  }
  if (removed) changed();
}

export function contributionRevision(): number { return revision; }
export function subscribeContributions(listener: () => void): () => void {
  listeners.add(listener);
  return () => { listeners.delete(listener); };
}

function toItem(entry: MenuEntry): StudioMenuItem {
  const { item } = entry;
  return { id: entry.owner + ':' + item.id, label: item.label, shortcut: item.shortcut, separator: item.separator,
    danger: item.danger, checked: item.checked?.(), disabled: item.disabled?.(), onSelect: item.run };
}

function place(items: StudioMenuItem[], add: MenuEntry[]): StudioMenuItem[] {
  const out = [...items];
  for (const entry of add) {
    const item = toItem(entry);
    const anchor = entry.item.before ?? entry.item.after;
    const at = anchor === undefined ? -1 : out.findIndex(i => i.id === anchor);
    if (at < 0) out.push(item);
    else out.splice(entry.item.before !== undefined ? at : at + 1, 0, item);
  }
  return out;
}

function apply(path: string, items: StudioMenuItem[]): StudioMenuItem[] {
  const added = menuItems.filter(e => e.menu === path).sort((a, b) => a.seq - b.seq);
  const out: StudioMenuItem[] = [];
  for (const item of place(items, added)) {
    const itemPath = path + '/' + item.id;
    const mine = overrides.filter(o => o.path === itemPath);
    if (mine.some(o => o.patch.hidden)) continue;
    let next = item;
    for (const o of mine) next = { ...next, ...(o.patch.label !== undefined ? { label: o.patch.label } : {}),
      ...(o.patch.disabled ? { disabled: true } : {}) };
    if (next.children) next = { ...next, children: apply(itemPath, next.children) };
    out.push(next);
  }
  return out;
}

/** Built-in menus with every registered contribution and override applied. Menus keep lazy items. */
export function applyMenuContributions<M extends { id: string; items: () => StudioMenuItem[] }>(menus: M[]): M[] {
  return menus.map(menu => ({ ...menu, items: () => apply(menu.id, menu.items()) }));
}
