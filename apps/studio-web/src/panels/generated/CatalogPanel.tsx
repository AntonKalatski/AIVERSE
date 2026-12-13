import { useCallback, useEffect, useMemo, useState } from 'react';
import type { StudioPluginMedia, StudioProjectState, StudioSnapshot } from '../../types';
import { Copy, MapPinPlus, Package, RefreshCw, Search, Sun } from 'lucide-react';
import {
  StudioPanel, StudioSection, StudioBadge, StudioAlert, StudioEmptyState, StudioButton,
  StudioInput, StudioSelect, StudioListRow, StudioLoader
} from '../../ui';
import { invoke } from '../../bridge';
import { tr, useLocale } from '../../locale';
import { CatalogCard, Gallery, Verified } from '../catalog/CatalogParts';
import AssetThumb from '../../components/AssetThumb';
import { copyResultLine, countsLine, groupPackItems, isPackCategory, packAction, packTitle, PACK_ACTION_LABELS,
  PACK_TYPE_LABELS, projectMaps, type PackItem, type PackItemType } from '../assetPacks';
import './CatalogPanel.css';

interface PackAuthor { github?: string; name?: string; verified?: boolean }
/** One line of package_search. */
interface CatalogHit { id: string; kind?: string; category?: string; title?: string; latest?: string; size?: number; cached?: boolean;
  counts?: Record<string, number>; author?: PackAuthor }
/** package_info: the manifest plus versions.json of the package. */
interface CatalogInfo {
  id: string; title?: string; summary?: string; description?: string; license?: string; kind?: string;
  category?: string; latest?: string; minEngine?: string; previews?: string[]; readme?: string;
  dependencies?: Record<string, string>; install?: { mount?: string }; author?: PackAuthor;
  provides?: Record<string, unknown>;
  versions?: Record<string, { size?: number; minEngine?: string }>;
  [key: string]: unknown;
}
/** package_status: what the open project has. */
interface ProjectPackage { id: string; wanted?: string | null; locked?: string | null; files?: number; missing?: number | string; changed?: number | null }

const CATEGORIES = ['', 'characters', 'scenes', 'materials', 'textures', 'models', 'templates', 'audio', 'vfx', 'ui', 'scripts', 'plugins', 'tools'];
const CATEGORY_LABELS: Record<string, string> = {
  characters: 'Characters (VIVID)', scenes: 'Scenes', materials: 'Materials', textures: 'Textures', models: 'Models',
  templates: 'Templates', audio: 'Audio', vfx: 'Effects', ui: 'Interface', scripts: 'Scripts', plugins: 'Plugins', tools: 'Tools',
};
const categoryLabel = (c: string) => CATEGORY_LABELS[c] ?? c;

function size(n?: number): string {
  if (!n) return '';
  return n >= 1048576 ? `${(n / 1048576).toFixed(n >= 104857600 ? 0 : 1)} MB` : `${Math.max(1, Math.round(n / 1024))} KB`;
}

async function op<T>(name: string, params: Record<string, unknown>): Promise<T> {
  return (await invoke('studio.op', { op: name, params })).result as T;
}

/** A manifest text in the Studio language (title-ru, summary-ru, ...) with the English fallback. */
function text(info: CatalogInfo, key: string, locale: string): string {
  const local = info[key + '-' + locale];
  return typeof local === 'string' && local ? local : (typeof info[key] === 'string' ? info[key] as string : '');
}

/** Package catalog (AIVERSE-PACKAGES): search, a page per package, install into the open project in one click, and the
 *  items of installed asset packs (VIVID characters, scenes) with copy / add-to-project actions.
 *  Every action runs Workspace ops (package_*, pack_*: tools/pkg/aiverse_pkg.py); React never writes files. */
export default function CatalogPanel({ snapshot }: { snapshot: StudioSnapshot | null }) {
  const locale = useLocale();
  const t = (s: string) => tr(locale, s);
  const projectLoaded = Boolean(snapshot?.project.path);
  const [query, setQuery] = useState('');
  const [category, setCategory] = useState('');
  const [hits, setHits] = useState<CatalogHit[] | null>(null);
  const [installed, setInstalled] = useState<Record<string, ProjectPackage>>({});
  const [packItems, setPackItems] = useState<PackItem[]>([]);
  const [maps, setMaps] = useState<{ file: string; title: string }[]>([]);
  const [targetMap, setTargetMap] = useState('');
  const [selected, setSelected] = useState<string | null>(null);
  const [info, setInfo] = useState<CatalogInfo | null>(null);
  const [busy, setBusy] = useState<string | null>(null);
  const [error, setError] = useState<string | null>(null);
  const [note, setNote] = useState<string | null>(null);

  const refreshInstalled = useCallback(async () => {
    if (!projectLoaded) { setInstalled({}); setPackItems([]); return; }
    try {
      const r = await op<{ packages?: ProjectPackage[] }>('package_status', {});
      const map: Record<string, ProjectPackage> = {};
      for (const p of r.packages ?? []) map[p.id] = p;
      setInstalled(map);
    } catch { setInstalled({}); }
    try { setPackItems((await op<{ items?: PackItem[] }>('pack_assets', {})).items ?? []); } catch { setPackItems([]); }
    try {
      const list = projectMaps(await invoke('studio.project', {}) as StudioProjectState);
      setMaps(list);
      setTargetMap(prev => list.some(m => m.file === prev) ? prev : list[0]?.file ?? '');
    } catch { setMaps([]); }
  }, [projectLoaded]);

  const search = useCallback(async () => {
    setBusy('search'); setError(null);
    try {
      const params: Record<string, unknown> = { query };
      if (category) params.category = category;
      setHits(await op<CatalogHit[]>('package_search', params));
    } catch (e) { setError((e as Error).message); setHits([]); }
    finally { setBusy(null); }
  }, [query, category]);

  useEffect(() => { if (projectLoaded) { void search(); void refreshInstalled(); } }, [projectLoaded, category]);   // eslint-disable-line react-hooks/exhaustive-deps

  useEffect(() => {
    if (!selected) { setInfo(null); return; }
    let live = true;
    op<CatalogInfo>('package_info', { id: selected }).then(r => { if (live) setInfo(r); }).catch(e => { if (live) setError((e as Error).message); });
    return () => { live = false; };
  }, [selected]);

  const act = async (kind: 'add' | 'remove' | 'install', id?: string, force = false) => {
    setBusy(kind + (id ?? '')); setError(null); setNote(null);
    try {
      if (kind === 'add') {
        const r = await op<{ version: string; files: number; dependencies?: { id: string }[] }>('package_add', { id });
        const deps = (r.dependencies ?? []).map(d => d.id);
        setNote(`${id} ${r.version} · ${r.files} ${t('files')}${deps.length ? ` · ${t('with')} ${deps.join(', ')}` : ''}`);
      } else if (kind === 'remove') {
        const r = await op<{ removedFiles: number }>('package_remove', force ? { id, force } : { id });
        setNote(`${id}: ${t('removed')} (${r.removedFiles} ${t('files')}).`);
      } else {
        await op('package_install', {});
        setNote(t('Every package of the project was restored from aiverse.lock.'));
      }
      await refreshInstalled();
    } catch (e) { setError((e as Error).message); }
    finally { setBusy(null); }
  };

  const usePackItem = async (item: PackItem) => {
    const action = packAction(item.type);
    setBusy('item' + item.pack + item.type + item.id); setError(null); setNote(null);
    try {
      const r = action === 'scene'
        ? await op<Record<string, unknown>>('scene_add_from_pack', { pack: item.pack, scene: item.id })
        : await op<Record<string, unknown>>('pack_copy', { pack: item.pack, type: item.type, item: item.id,
          ...(action === 'apply' ? { map: targetMap } : {}) });
      setNote(packTitle(item, locale) + ' → ' + copyResultLine({ type: item.type, ...r }));
      await refreshInstalled();
    } catch (e) { setError((e as Error).message); }
    finally { setBusy(null); }
  };

  const problems = useMemo(() => Object.values(installed).filter(p => (Number(p.missing) || 0) > 0 || (p.changed ?? 0) > 0 || !p.locked), [installed]);
  const canInstall = (h: { kind?: string }) => h.kind === 'content';
  const typeLabel = (type: PackItemType) => t(PACK_TYPE_LABELS[type]);
  const packGroups = useMemo(() => groupPackItems(packItems, locale, info && installed[info.id] ? info.id : undefined),
    [packItems, locale, info, installed]);
  const media: StudioPluginMedia[] = (info?.previews ?? []).map(url => ({ type: 'image', url, poster: '', caption: {} }));
  const referenced = error && /still use pack/.test(error) && info && installed[info.id];

  return <StudioPanel className="studio-panel-catalog" title={t('Catalog')}
    eyebrow="PACKAGES"
    subtitle={snapshot?.project.name ?? t('No project open')}
    actions={<StudioBadge tone={projectLoaded ? 'success' : 'neutral'}>
      {projectLoaded ? `${t('Installed packages')}: ${Object.keys(installed).length}` : t('No project')}
    </StudioBadge>}>
    <div className="au-stack">
      {!projectLoaded && <StudioEmptyState icon={<Package size={22}/>} title={t('Open a project')}
        description={t('Packages are installed into the open project: its game.json lists them and aiverse.lock pins their files.')}/>}
      {projectLoaded && <>
        <div className="catalog-search">
          <StudioInput value={query} placeholder={t('Search: rocks, terrain, characters…')} aria-label={t('Search the catalog')}
            onChange={e => setQuery(e.target.value)} onKeyDown={e => { if (e.key === 'Enter') void search(); }}/>
          <StudioSelect value={category} aria-label={t('Category')} onChange={e => setCategory(e.target.value)}>
            {CATEGORIES.map(c => <option key={c} value={c}>{c ? t(categoryLabel(c)) : t('All')}</option>)}
          </StudioSelect>
          <StudioButton variant="primary" loading={busy === 'search'} onClick={() => void search()}><Search size={14}/> {t('Search')}</StudioButton>
        </div>
        {error && <StudioAlert tone="danger" title={t('Catalog')}>{error}
          {referenced && <div className="catalog-row"><StudioButton size="sm" variant="danger" loading={busy === 'remove' + info.id}
            onClick={() => void act('remove', info.id, true)}>{t('Remove anyway')}</StudioButton></div>}
        </StudioAlert>}
        {note && <StudioAlert tone="success">{note}</StudioAlert>}
        {problems.length > 0 && <StudioAlert tone="warning" title={t('Project packages need attention')}>
          {problems.map(p => p.id).join(', ')}: {t('missing or changed files.')}{' '}
          <StudioButton size="sm" loading={busy === 'install'} onClick={() => void act('install')}><RefreshCw size={12}/> {t('Restore from aiverse.lock')}</StudioButton>
        </StudioAlert>}
        <StudioSection title={hits ? `${t('Packages')} (${hits.length})` : t('Packages')}>
          {hits === null && <StudioLoader size={22} label={t('Loading the catalog')}/>}
          {hits && hits.length === 0 && <p className="catalog-muted">{t('Nothing found.')}</p>}
          <div className="catalog-list">
            {hits?.map(h => {
              const have = installed[h.id];
              const contents = isPackCategory(h.category) ? countsLine(h.counts, typeLabel) : '';
              return <StudioListRow key={h.id} selected={selected === h.id} onClick={() => setSelected(h.id)}
                leading={h.author?.verified ? <Verified author={h.author.github} authorName={h.author.name} locale={locale}/> : undefined}
                label={packTitle({ ...h, title: h.title ?? h.id } as { id: string; title?: string }, locale)}
                meta={<span className="catalog-meta">
                  <span>{contents || t(categoryLabel(h.category ?? ''))}</span><span>{size(h.size)}</span>
                  {have ? <StudioBadge tone="success">{have.locked ?? t('installed')}</StudioBadge> : <span>v{h.latest}</span>}
                </span>}/>;
            })}
          </div>
        </StudioSection>
        {info && <StudioSection title={text(info, 'title', locale) || info.id}
          actions={<>
            {info.author?.verified && <Verified author={info.author.github} authorName={info.author.name} locale={locale}/>}
            {installed[info.id]
              ? <StudioButton variant="danger" size="sm" loading={busy === 'remove' + info.id} onClick={() => void act('remove', info.id)}>{t('Remove')}</StudioButton>
              : canInstall(info) && <StudioButton variant="primary" size="sm" loading={busy === 'add' + info.id} onClick={() => void act('add', info.id)}>{t('Install')}</StudioButton>}
          </>}>
          <Gallery media={media} locale={locale}/>
          {text(info, 'summary', locale) && <p>{text(info, 'summary', locale)}</p>}
          {text(info, 'description', locale) && <p className="catalog-muted">{text(info, 'description', locale)}</p>}
          <div className="catalog-cards">
            <CatalogCard title={t('Version')}>
              <dl className="catalog-facts">
                <dt>{t('Version')}</dt><dd>{info.latest}{info.minEngine ? ` · ${t('engine')} ${info.minEngine}+` : ''}</dd>
                <dt>{t('Size')}</dt><dd>{size(info.latest ? info.versions?.[info.latest]?.size : undefined)}</dd>
                <dt>{t('Licence')}</dt><dd>{info.license}</dd>
                {info.author?.name && <><dt>{t('Author')}</dt><dd>{info.author.name}</dd></>}
                {info.install?.mount && <><dt>{t('Installs to')}</dt><dd><code>{info.install.mount}</code></dd></>}
              </dl>
            </CatalogCard>
            {info.dependencies && Object.keys(info.dependencies).length > 0 && <CatalogCard title={t('Needs')}>
              <p className="catalog-muted">{Object.keys(info.dependencies).join(', ')} · {t('installed with it')}</p>
            </CatalogCard>}
            {isPackCategory(info.category) && info.provides && <CatalogCard title={t('Contents')}>
              <p className="catalog-muted">{countsLine(Object.fromEntries(Object.entries(info.provides)
                .map(([k, v]) => [k, Array.isArray(v) ? v.length : 0])), typeLabel)}</p>
            </CatalogCard>}
          </div>
          {!canInstall(info) && <p className="catalog-muted">{t('This package is fetched into the package cache by tools; it is not copied into projects.')}</p>}
        </StudioSection>}
        {packGroups.length > 0 && <StudioSection title={info && installed[info.id] ? t('In this pack') : t('Installed asset packs')}>
          <p className="catalog-muted">{t('Pack files are read-only. Editing makes a copy in the project; models and textures stay in the pack.')}</p>
          {packGroups.some(g => g.type === 'environments') && maps.length > 0 && <label className="catalog-row">
            <Sun size={14} aria-hidden/> {t('Apply environments to')}
            <StudioSelect value={targetMap} aria-label={t('Map')} onChange={e => setTargetMap(e.target.value)}>
              {maps.map(m => <option key={m.file} value={m.file}>{m.title}</option>)}
            </StudioSelect>
          </label>}
          {packGroups.map(g => <div key={g.type} className="catalog-pack-group">
            <h4>{typeLabel(g.type)} · {g.items.length}</h4>
            <div className="catalog-pack-items">
              {g.items.map(item => {
                const action = packAction(item.type);
                const key = 'item' + item.pack + item.type + item.id;
                return <div key={key} className="catalog-pack-item">
                  {item.thumbnail?.startsWith('content/')
                    ? <AssetThumb path={item.thumbnail.slice('content/'.length)} fallback={<span className="catalog-pack-thumb"/>}/>
                    : <span className="catalog-pack-thumb"/>}
                  <span className="catalog-pack-name">{packTitle(item, locale)}<small>{item.pack}</small></span>
                  {action !== 'none' && <StudioButton size="sm" loading={busy === key}
                    disabled={!item.present || (action === 'apply' && !targetMap)} onClick={() => void usePackItem(item)}>
                    {action === 'scene' ? <MapPinPlus size={12}/> : <Copy size={12}/>} {t(PACK_ACTION_LABELS[action])}
                  </StudioButton>}
                </div>;
              })}
            </div>
          </div>)}
        </StudioSection>}
      </>}
    </div>
  </StudioPanel>;
}
