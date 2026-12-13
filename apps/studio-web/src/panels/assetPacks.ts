/** Pure logic of asset packs (catalog categories characters / scenes) for the Catalog window: item grouping, the
 * action each item type offers, localized titles and the copy result line. Files are written only by the
 * Workspace ops pack_copy / scene_add_from_pack (tools/pkg/asset_packs.py). */

export type PackItemType = 'looks' | 'characters' | 'wardrobe' | 'scenes' | 'prefabs' | 'environments' | 'models' | 'materials';
export const PACK_CATEGORIES = ['characters', 'scenes'] as const;
export const PACK_TYPE_ORDER: readonly PackItemType[] = ['scenes', 'characters', 'looks', 'wardrobe', 'environments', 'prefabs', 'models', 'materials'];

/** One row of pack_assets. */
export interface PackItem {
  pack: string; packVersion?: string; type: PackItemType; id: string; title?: string; path: string;
  thumbnail?: string; look?: string; slot?: string; present?: boolean; [key: string]: unknown;
}
/** What the item's button does: copy (editable local copy), scene (new map), apply (to a chosen map), none (used in place). */
export type PackAction = 'copy' | 'scene' | 'apply' | 'rules' | 'none';

export function isPackCategory(category?: string): boolean {
  return !!category && (PACK_CATEGORIES as readonly string[]).includes(category);
}

export function packAction(type: PackItemType): PackAction {
  if (type === 'scenes') return 'scene';
  if (type === 'environments') return 'apply';
  if (type === 'prefabs') return 'rules';
  if (type === 'looks' || type === 'characters' || type === 'wardrobe') return 'copy';
  return 'none';
}

export const PACK_TYPE_LABELS: Record<PackItemType, string> = {
  scenes: 'Scenes', characters: 'Characters', looks: 'Looks', wardrobe: 'Wardrobe', environments: 'Environments',
  prefabs: 'Prefabs', models: 'Models', materials: 'Materials',
};

export const PACK_ACTION_LABELS: Record<Exclude<PackAction, 'none'>, string> = {
  copy: 'Make a copy', scene: 'Add to project', apply: 'Apply to map', rules: 'Add to rules',
};

/** Item title in the Studio language: title-<locale>, then title, then id. */
export function packTitle(item: { id: string; title?: string; [key: string]: unknown }, locale: string): string {
  const local = item['title-' + locale];
  return typeof local === 'string' && local ? local : item.title || item.id;
}

/** Items grouped by type in display order, each group sorted by localized title; empty groups are left out. */
export function groupPackItems(items: readonly PackItem[], locale: string, pack?: string) {
  const groups: { type: PackItemType; items: PackItem[] }[] = [];
  for (const type of PACK_TYPE_ORDER) {
    const list = items.filter(i => i.type === type && (!pack || i.pack === pack))
      .sort((a, b) => packTitle(a, locale).localeCompare(packTitle(b, locale), locale));
    if (list.length) groups.push({ type, items: list });
  }
  return groups;
}

/** Contents line of a pack card from index counts: "3 scenes · 6 environments". */
export function countsLine(counts: Record<string, number> | undefined, label: (type: PackItemType) => string): string {
  if (!counts) return '';
  return PACK_TYPE_ORDER.filter(t => counts[t] > 0).map(t => label(t) + ': ' + counts[t]).join(' · ');
}

/** The message after pack_copy / scene_add_from_pack: where the copy went. */
export function copyResultLine(result: { type?: string; path?: string; map?: string; keys?: string[]; added?: string[]; prefabs?: string[]; rules?: string }): string {
  if (result.type === 'environments') return (result.map ?? '') + ': ' + (result.keys ?? []).join(', ');
  if (result.type === 'prefabs') return (result.rules ?? 'rules') + ': ' + ((result.added ?? []).join(', ') || '—');
  const extra = result.prefabs?.length ? ' + ' + result.prefabs.join(', ') : '';
  return (result.path ?? '') + extra;
}

/** Maps the project lists in game.json order: environments are applied to one of them. */
export function projectMaps(game: { maps?: { file?: string; title?: string }[] } | undefined) {
  return (game?.maps ?? []).filter(m => typeof m.file === 'string' && m.file).map(m => ({ file: m.file as string, title: m.title || (m.file as string) }));
}
