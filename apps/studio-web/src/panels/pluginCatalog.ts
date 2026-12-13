import type { StudioCatalogPlugin, StudioPluginProgress } from '../types';

/** Pure Plugin Manager logic: search, filters, dependencies, text and progress formatting. */
export type PluginFilter = 'all' | 'installed' | 'updates' | 'available';

function texts(value: Record<string, string> | undefined, locale: string): string[] {
  if (!value) return [];
  return [value[locale], value.en, ...Object.values(value)].filter((t): t is string => typeof t === 'string');
}

/** Localized text with the English, then any, fallback. */
export function localText(value: Record<string, string> | undefined, locale: string): string {
  return texts(value, locale)[0] ?? '';
}

function matchesFilter(p: StudioCatalogPlugin, filter: PluginFilter) {
  if (filter === 'installed') return !!p.installed;
  if (filter === 'updates') return p.update;
  if (filter === 'available') return !p.installed && p.available;
  return true;
}

/** Plugins matching every word of the query in title, id, summary or description. Catalog order is kept;
 * title matches come first. */
export function searchPlugins(plugins: readonly StudioCatalogPlugin[], query: string, filter: PluginFilter, locale: string) {
  const words = query.toLocaleLowerCase().split(/\s+/).filter(Boolean);
  const scored: { plugin: StudioCatalogPlugin; title: boolean; order: number }[] = [];
  plugins.forEach((plugin, order) => {
    if (!matchesFilter(plugin, filter)) return;
    const title = (plugin.title + ' ' + plugin.id).toLocaleLowerCase();
    const author = ((plugin.author ?? '') + ' ' + (plugin.authorName ?? '')).toLocaleLowerCase();
    const body = [...texts(plugin.summary, locale), ...texts(plugin.description, locale), author].join(' ').toLocaleLowerCase();
    if (!words.every(w => title.includes(w) || body.includes(w))) return;
    scored.push({ plugin, title: words.length > 0 && words.every(w => title.includes(w)), order });
  });
  return scored.sort((a, b) => Number(b.title) - Number(a.title) || a.order - b.order).map(s => s.plugin);
}

export function filterCounts(plugins: readonly StudioCatalogPlugin[]): Record<PluginFilter, number> {
  return {
    all: plugins.length,
    installed: plugins.filter(p => p.installed).length,
    updates: plugins.filter(p => p.update).length,
    available: plugins.filter(p => !p.installed && p.available).length,
  };
}

export interface DependencyRow { id: string; title: string; state: 'ready' | 'disabled' | 'missing' }

/** What the plugin requires, with the local state of each requirement. */
export function requirements(plugin: StudioCatalogPlugin, all: readonly StudioCatalogPlugin[]): DependencyRow[] {
  return plugin.requires.map(id => {
    const other = all.find(p => p.id === id);
    return { id, title: other?.title ?? id, state: !other?.installed ? 'missing' : other.enabled ? 'ready' : 'disabled' };
  });
}

/** Installed plugins that require this one. */
export function dependents(plugin: StudioCatalogPlugin, all: readonly StudioCatalogPlugin[]): { id: string; title: string }[] {
  const ids = new Set(plugin.requiredBy ?? []);
  for (const other of all) if (other.installed && other.requires.includes(plugin.id)) ids.add(other.id);
  return [...ids].map(id => ({ id, title: all.find(p => p.id === id)?.title ?? id }));
}

/** Installed plugins that stop this one being removed, and enabled ones that stop it being disabled. */
export function blockers(plugin: StudioCatalogPlugin, all: readonly StudioCatalogPlugin[]): { remove: string[]; disable: string[] } {
  const users = dependents(plugin, all).map(d => all.find(p => p.id === d.id)).filter((p): p is StudioCatalogPlugin => !!p?.installed);
  return { remove: users.map(p => p.title), disable: users.filter(p => p.enabled).map(p => p.title) };
}

export function formatBytes(bytes: number): string {
  if (!Number.isFinite(bytes) || bytes <= 0) return '0 B';
  if (bytes < 1024) return bytes + ' B';
  if (bytes < 1048576) return (bytes / 1024).toFixed(0) + ' KB';
  return (bytes / 1048576).toFixed(bytes < 10 * 1048576 ? 1 : 0) + ' MB';
}

/** Percent 0..100 of the running download, or undefined when the size is unknown. */
export function progressPercent(p: StudioPluginProgress | undefined): number | undefined {
  if (!p?.active || !p.total) return undefined;
  if (p.phase === 'install') return 100;
  return Math.min(100, Math.max(0, Math.floor((p.received ?? 0) * 100 / p.total)));
}

/** Logo for the current theme; the light logo is the fallback. */
export function pluginLogo(p: StudioCatalogPlugin, theme: string | undefined): string {
  return (theme === 'dark' ? p.logoDark || p.logo : p.logo || p.logoDark) || '';
}

/** Description paragraphs; a paragraph whose lines all start with "- " is a list. */
export function descriptionBlocks(text: string): { kind: 'p' | 'ul'; lines: string[] }[] {
  return text.split(/\n\s*\n/).map(block => block.split('\n').map(l => l.trim()).filter(Boolean)).filter(l => l.length)
    .map(lines => lines.every(l => l.startsWith('- ')) ? { kind: 'ul' as const, lines: lines.map(l => l.slice(2)) }
      : { kind: 'p' as const, lines: [lines.join(' ')] });
}
