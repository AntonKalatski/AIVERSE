import { useEffect, useMemo, useRef, useState } from 'react';
import { ownerPartChanges } from '../../contributions';
import { AppWindow, ArrowLeft, Download, ExternalLink, Power, PowerOff, Puzzle, RefreshCw, Search,
  ShieldAlert, ShieldOff, Trash2, Wrench, FolderInput } from 'lucide-react';
import { invoke, nativeConnected } from '../../bridge';
import type { StudioCatalogPlugin, StudioParams, StudioPluginProgress, StudioResult } from '../../types';
import { StudioPanel, StudioBadge, StudioAlert, StudioButton, StudioEmptyState, StudioInput, StudioTabs } from '../../ui';
import { tr, useLocale, type StudioLocale } from '../../locale';
import { STUDIO_PANEL_TITLES, type StudioPanel as PanelId } from '../../nestedDock';
import { setPluginWindows } from '../pluginWindows';
import { usePluginRuntime } from '../../pluginHost';
import type { PluginRuntime } from '../../pluginRuntime';
import { blockers, dependents, descriptionBlocks, filterCounts, formatBytes, localText, pluginLogo, requirements,
  searchPlugins, type PluginFilter } from '../pluginCatalog';
import { CatalogCard, Gallery, Logo, ProgressLine, Verified } from '../catalog/CatalogParts';
import './PluginManagerPanel.css';

type Action = StudioParams['studio.pluginManager']['action'];
type Status = StudioResult['studio.pluginManager'];
const progressText: Record<Action, string> = {
  status: 'Reading plugins…', refresh: 'Checking the catalog…', install: 'Installing…', update: 'Updating…', remove: 'Removing…',
  enable: 'Enabling…', disable: 'Disabling…', devmode_on: 'Switching Dev mode…', devmode_off: 'Switching Dev mode…',
  install_local: 'Installing from folder…', reload_local: 'Reloading from folder…',
};
const changesPlugins = (action: Action) => action !== 'status' && action !== 'refresh';
const kindLabel = (p: StudioCatalogPlugin) => p.kind === 'panel' ? 'HTML window' : p.kind === 'native' ? 'Native code' : p.kind === 'plugin' ? 'Studio plugin' : '';
/** Full access needs an explicit confirmation before installation; sandboxed plugins install directly. */
const progressName = (s: Status, p?: StudioPluginProgress) => s.plugins.find(x => x.id === p?.id)?.title ?? p?.id ?? '';
const needsConsent = (p: StudioCatalogPlugin) => p.trust === 'trusted' || p.kind === 'native';

/** Window → Plugin Manager: searchable catalog list and a page per plugin with media, version and dependencies. */
export default function PluginManagerPanel(_: { projectPath?: string } = {}) {
  const locale = useLocale();
  const t = (text: string) => tr(locale, text);
  const [state, setState] = useState<Status>();
  const [busy, setBusy] = useState<{ action: Action; id?: string }>();
  const [checking, setChecking] = useState(false);
  const changes = useRef(0);
  const [progress, setProgress] = useState<StudioPluginProgress>();
  const [error, setError] = useState('');
  const [message, setMessage] = useState('');
  const [confirm, setConfirm] = useState('');
  const [consent, setConsent] = useState('');
  const [query, setQuery] = useState('');
  const [filter, setFilter] = useState<PluginFilter>('all');
  const [selected, select] = useState<string>();
  const [devConsent, setDevConsent] = useState(false);
  const [folder, setFolder] = useState('');
  const runtime = usePluginRuntime();
  // Leaving a page clears its result, error and pending confirmations.
  const setSelected = (id?: string) => { setError(''); setMessage(''); setConfirm(''); setConsent(''); select(id); };
  const mac = !!window.webkit?.messageHandlers?.aiverse && !window.__aiverseLinux;

  async function run(action: Action, id?: string, quiet = false, path?: string) {
    // A quiet catalog check runs in the background: buttons stay usable, and the manager does not lock the plugin
    // folder for the download. If the user changed something meanwhile, its reply is stale: reread local state.
    const background = quiet && action === 'refresh';
    const started = changes.current;
    if (background) setChecking(true); else setBusy({ action, id });
    if (!background) { setConfirm(''); setConsent(''); }
    if (!quiet) { setError(''); setMessage(''); }
    try {
      const before = state;
      let next = await invoke('studio.pluginManager', path ? { action, path } : id ? { action, id } : { action });
      if (background && changes.current !== started) next = await invoke('studio.pluginManager', { action: 'status' });
      if (changesPlugins(action)) changes.current++;
      setState(next);
      setPluginWindows(next.windows);
      // Trusted UI plugins start, stop or reload at once (P2); other Studio windows follow through setPluginWindows.
      if (changesPlugins(action)) void runtime.sync();
      // A folder install names its plugin only in plugin.json: open the folder plugin that is new or changed.
      const fromFolder = action === 'install_local' ? next.plugins.find(p => p.local
        && before?.plugins.find(o => o.id === p.id)?.installed !== p.installed) ?? next.plugins.find(p => p.local) : undefined;
      if (fromFolder) select(fromFolder.id);
      const plugin = next.plugins.find(p => p.id === (fromFolder?.id ?? id));
      if ((action === 'install_local' || action === 'reload_local') && plugin) setMessage(plugin.title + ' ' + plugin.installed + ' · '
        + t('Installed from a folder on this computer.'));
      if (action === 'devmode_off') setMessage(t('Turning Dev mode off disables plugins installed from a folder.'));
      if ((action === 'install' || action === 'update') && plugin) setMessage(installedMessage(plugin, next, locale));
      if (action === 'remove' && plugin) setMessage(plugin.title + (locale === 'ru' ? ' удалён. ' : ' removed. ') + t('Project files are kept.'));
      if ((action === 'enable' || action === 'disable') && plugin) setMessage(plugin.title + ' · ' + t(action === 'enable' ? 'Enabled' : 'Disabled')
        + (plugin.restart ? ' · ' + t('Restart Studio and any running MCP servers to apply the change.') : ''));
      if (action === 'refresh' && !quiet && !next.plugins.some(p => p.update)) setMessage(t('No newer releases found.'));
    } catch (e) {
      if (!quiet) setError(e instanceof Error ? e.message : String(e));
    } finally { if (background) setChecking(false); else { setBusy(undefined); setProgress(undefined); } }
  }
  useEffect(() => {
    if (!nativeConnected()) return;
    // Local state first, then the live catalog so the list matches the website.
    void run('status').then(() => run('refresh', undefined, true));
  }, []);
  // Download progress: the install runs on one worker, this polls the manager's progress file on another.
  const downloading = busy?.action === 'install' || busy?.action === 'update';
  useEffect(() => {
    if (!downloading) return;
    let live = true;
    const poll = () => invoke('studio.pluginProgress', {}).then(p => { if (live) setProgress(p.active ? p : undefined); }).catch(() => {});
    void poll();
    const timer = window.setInterval(poll, 200);
    return () => { live = false; window.clearInterval(timer); };
  }, [downloading]);

  const s = state;
  const shown = useMemo(() => s ? searchPlugins(s.plugins, query, filter, locale) : [], [s, query, filter, locale]);
  const counts = s ? filterCounts(s.plugins) : undefined;
  const current = s?.plugins.find(p => p.id === selected);
  const theme = document.documentElement.dataset.theme;
  const filters: { id: PluginFilter; label: string }[] = [
    { id: 'all', label: t('All') + (counts ? ' · ' + counts.all : '') },
    { id: 'installed', label: t('Installed') + (counts ? ' · ' + counts.installed : '') },
    { id: 'updates', label: t('Updates') + (counts ? ' · ' + counts.updates : '') },
    { id: 'available', label: t('Not installed') + (counts ? ' · ' + counts.available : '') },
  ];

  return <StudioPanel title={t('Plugin Manager')} className="plugin-manager" data-mac-window={mac || undefined}
    eyebrow="STUDIO" subtitle={t('Installed for this user across all projects')}>
    <div className="pm-stack">
      {!nativeConnected() ? <StudioAlert title={t('Desktop Studio required')}>{t('Open this panel in the desktop app to manage plugins.')}</StudioAlert> :
        <div className="pm-toolbar">
          <label className="pm-search">
            <Search size={14} aria-hidden/>
            <StudioInput type="search" value={query} placeholder={t('Search plugins')} aria-label={t('Search plugins')}
              onChange={e => setQuery(e.target.value)}/>
          </label>
          <StudioButton disabled={!!busy || checking} onClick={() => run(s ? 'refresh' : 'status')}><RefreshCw size={14}/>{s ? t('Check for updates') : t('Reload')}</StudioButton>
          {s && <StudioButton variant={runtime.safeMode() ? 'primary' : undefined} aria-pressed={runtime.safeMode()}
            title={t('Safe mode: no plugin code runs in Studio windows until you turn it off.')}
            onClick={() => void runtime.setSafeMode(!runtime.safeMode())}><ShieldOff size={14}/>{t('Safe mode')}</StudioButton>}
          {s && <StudioButton variant={s.devMode ? 'primary' : undefined} aria-pressed={!!s.devMode} disabled={!!busy}
            title={t('Dev mode: plugins install from a folder on this computer without the catalog, signatures or review, full-access ones included. Turn it on only for plugins you write or trust.')}
            onClick={() => s.devMode ? void run('devmode_off') : setDevConsent(true)}><Wrench size={14}/>{t('Dev mode')}</StudioButton>}
        </div>}
      {devConsent && !s?.devMode && <StudioAlert tone="warning" title={t('Dev mode')}>
        <ShieldAlert size={14}/> {t('Dev mode: plugins install from a folder on this computer without the catalog, signatures or review, full-access ones included. Turn it on only for plugins you write or trust.')}
        <div className="pm-row pm-confirm">
          <StudioButton onClick={() => setDevConsent(false)}>{t('Cancel')}</StudioButton>
          <StudioButton variant="primary" onClick={() => { setDevConsent(false); void run('devmode_on'); }}>{t('Turn on Dev mode')}</StudioButton>
        </div>
      </StudioAlert>}
      {s?.devMode && <form className="pm-dev" onSubmit={e => { e.preventDefault(); if (folder.trim()) void run('install_local', undefined, false, folder.trim()); }}>
        <StudioBadge tone="accent">{t('Dev mode')}</StudioBadge>
        <StudioInput value={folder} placeholder={t('Plugin folder (full path)')} aria-label={t('Plugin folder (full path)')}
          spellCheck={false} onChange={e => setFolder(e.target.value)}/>
        <StudioButton type="submit" disabled={!!busy || !folder.trim()} loading={busy?.action === 'install_local'}>
          <FolderInput size={14}/>{t('Install from folder')}</StudioButton>
        <small>{t('Run sdk.py digest after editing, then reload.')} {t('Turning Dev mode off disables plugins installed from a folder.')}</small>
      </form>}
      {nativeConnected() && <span className="pm-status" role="status">{busy && !downloading ? t(progressText[busy.action]) : checking && !message ? t(progressText.refresh) : message}</span>}
      {runtime.safeMode() && <StudioAlert tone="warning" title={t('Safe mode')}>{t('Safe mode: no plugin code runs in Studio windows until you turn it off.')}</StudioAlert>}
      {error && <StudioAlert tone="danger" title={t('Plugin operation failed')}>{error}</StudioAlert>}
      {s?.warning && <StudioAlert tone="warning" title={t('Check installation')}>{s.warning}</StudioAlert>}
      {s && !s.plugins.length && <StudioEmptyState title={t('No plugins in the catalog yet.')}/>}
      {s && s.plugins.length > 0 && <StudioTabs items={filters} selected={filter} onChange={setFilter} label={t('Filter plugins')}/>}
      {s && s.plugins.length > 0 && <div className={'pm-browser' + (current ? ' has-detail' : '')}>
        <ul className="pm-list" aria-label={t('Plugins')}>
          {shown.map(p => <li key={p.id}>
            <button type="button" className="pm-item" aria-current={p.id === selected || undefined} onClick={() => setSelected(p.id)}>
              <Logo src={pluginLogo(p, theme)} size={36}/>
              <span className="pm-item__text">
                <span className="pm-item__title">{p.title}{p.verified && <Verified author={p.author} authorName={p.authorName} locale={locale}/>}</span>
                <span className="pm-item__summary">{localText(p.summary, locale)}</span>
              </span>
              <span className="pm-item__meta">
                <StatusBadge plugin={p} locale={locale}/>
                <span>{p.local ? tr(locale, 'Local') + ' · ' : ''}{p.installed || p.latest || '—'}</span>
              </span>
            </button>
            {busy?.id === p.id && downloading && <ProgressLine progress={progress} name={progressName(s, progress)} locale={locale}/>}
          </li>)}
          {!shown.length && <li><StudioEmptyState title={t('No plugins match the search.')}/></li>}
        </ul>
        {current && <PluginPage runtime={runtime} plugin={current} state={s} locale={locale} theme={theme} busy={busy} progress={progress}
          confirm={confirm === current.id} consent={consent === current.id}
          onBack={() => setSelected(undefined)} onOpen={setSelected} onRun={run}
          onConfirm={value => setConfirm(value ? current.id : '')} onConsent={value => setConsent(value ? current.id : '')}/>}
        {!current && <div className="pm-placeholder"><StudioEmptyState icon={<Puzzle size={22}/>} title={t('Select a plugin')}
          description={t('Its description, screenshots, versions and requirements open here.')}/></div>}
      </div>}
      {s?.source && <small>{t('Source')}: {s.source} · {s.target}</small>}
    </div>
  </StudioPanel>;
}

function PluginPage({ runtime, plugin: p, state: s, locale, theme, busy, progress, confirm, consent, onBack, onOpen, onRun, onConfirm, onConsent }: {
  runtime: PluginRuntime; plugin: StudioCatalogPlugin; state: Status; locale: StudioLocale; theme?: string;
  busy?: { action: Action; id?: string }; progress?: StudioPluginProgress; confirm: boolean; consent: boolean;
  onBack: () => void; onOpen: (id: string) => void; onRun: (action: Action, id?: string) => void;
  onConfirm: (value: boolean) => void; onConsent: (value: boolean) => void;
}) {
  const t = (text: string) => tr(locale, text);
  const description = localText(p.description, locale) || localText(p.summary, locale);
  const requires = requirements(p, s.plugins);
  const requiredBy = dependents(p, s.plugins);
  const mine = busy?.id === p.id;
  const blocked = blockers(p, s.plugins);
  const disableBlocked = p.enabled && blocked.disable.length > 0;
  const downloading = mine && (busy?.action === 'install' || busy?.action === 'update');
  return <article className="pm-page" aria-label={p.title}>
    <button type="button" className="pm-back" onClick={onBack}><ArrowLeft size={14}/>{t('All plugins')}</button>
    <header className="pm-page__header">
      <Logo src={pluginLogo(p, theme)} size={56}/>
      <div className="pm-page__title">
        <h2>{p.title}{p.verified && <Verified author={p.author} authorName={p.authorName} locale={locale}/>}</h2>
        <div className="pm-row">
          <StatusBadge plugin={p} locale={locale}/>
          {p.status === 'preview' && <StudioBadge tone="accent">{t('Preview')}</StudioBadge>}
          {p.local && <StudioBadge tone="accent">{t('Local')}</StudioBadge>}
          {p.kind && <span>{t(kindLabel(p))}</span>}
          {p.trust && <span>{t(p.trust === 'trusted' ? 'Full access' : 'Sandboxed')}</span>}
          {/* A folder copy of a catalog plugin says which catalog version exists; other plugins only flag a missing listing. */}
          {p.local && p.listed ? <span>{t('In the catalog') + (p.latest ? ' ' + p.latest : '')}</span>
            : !p.listed && <span>{t('Not in the catalog')}</span>}
          {p.author && <span>{t('Author')}: {p.authorName && p.authorName !== p.author ? p.authorName + ' (' + p.author + ')' : p.author}{p.verified ? ' · ' + t('Verified author') : ''}{p.signed ? ' · ' + t('Signed by the author') : ''}</span>}
        </div>
        <div className="pm-row">
          {p.repository && <a className="pm-link" href={p.repository} target="_blank" rel="noreferrer"><ExternalLink size={13}/>{t('Website')}</a>}
          {p.release && <a className="pm-link" href={p.release} target="_blank" rel="noreferrer"><ExternalLink size={13}/>{t('Release notes')}</a>}
        </div>
      </div>
    </header>

    {confirm ? <StudioAlert tone="warning" title={t('Remove') + ' ' + p.title + '?'}>
      {t('Project files are kept.')}
      <div className="pm-row pm-confirm">
        <StudioButton onClick={() => onConfirm(false)}>{t('Cancel')}</StudioButton>
        <StudioButton variant="danger" onClick={() => onRun('remove', p.id)}>{t('Confirm removal')}</StudioButton>
      </div>
    </StudioAlert> : consent ? <StudioAlert tone="warning" title={t('Full access to Studio and this computer')}>
      <ShieldAlert size={14}/> {t('This plugin runs inside Studio and can change any window, project and file your user account can reach. Install it only if you trust its author.')}
      {' '}{p.verified ? t('Author') + ': ' + (p.authorName || p.author) + ' · ' + t('Verified author') + '.'
        : t('The author is not verified.')}
      {s.signing && !p.signed && ' ' + t('This build is not signed by its author, so Studio will refuse to install it with full access.')}
      <div className="pm-row pm-confirm">
        <StudioButton onClick={() => onConsent(false)}>{t('Cancel')}</StudioButton>
        <StudioButton variant="primary" onClick={() => onRun('install', p.id)}>{t('Install anyway')}</StudioButton>
      </div>
    </StudioAlert> : <div className="pm-row pm-actions">
      {p.available && !p.installed && <StudioButton disabled={!!busy} variant="primary" loading={downloading}
        onClick={() => needsConsent(p) ? onConsent(true) : onRun('install', p.id)}>
        <Download size={14}/>{t('Install') + (p.size > 0 ? ' · ' + formatBytes(p.size) : '')}</StudioButton>}
      {p.update && <StudioButton disabled={!!busy} variant="primary" loading={downloading} onClick={() => onRun('update', p.id)}>
        {(locale === 'ru' ? 'Обновить до ' : 'Update to ') + p.latest}</StudioButton>}
      {p.local && s.devMode && <StudioButton disabled={!!busy} variant="primary" loading={mine && busy?.action === 'reload_local'}
        onClick={() => onRun('reload_local', p.id)}><FolderInput size={14}/>{t('Reload from folder')}</StudioButton>}
      {p.installed && <StudioButton disabled={!!busy || disableBlocked} onClick={() => onRun(p.enabled ? 'disable' : 'enable', p.id)}>
        {p.enabled ? <PowerOff size={14}/> : <Power size={14}/>}{t(p.enabled ? 'Disable' : 'Enable')}</StudioButton>}
      {p.installed && <StudioButton disabled={!!busy || blocked.remove.length > 0} onClick={() => onConfirm(true)}><Trash2 size={14}/>{t('Remove')}</StudioButton>}
      {p.installed && blocked.remove.length > 0 && <small className="pm-blocked">
        {t('Required by') + ' ' + blocked.remove.join(', ') + '. ' + t(disableBlocked ? 'Remove or disable it first.' : 'Remove it first.')}</small>}
    </div>}
    {downloading && <ProgressLine progress={progress} name={progressName(s, progress)} locale={locale}/>}
    {mine && !downloading && busy && <span className="pm-status" role="status">{t(progressText[busy.action])}</span>}

    {p.warning && <StudioAlert tone="warning" title={t('Check installation')}>{p.warning}</StudioAlert>}
    {p.loadError && <StudioAlert tone="danger" title={t('Plugin did not load')}>{p.loadError}</StudioAlert>}
    <RuntimeStatus runtime={runtime} plugin={p} locale={locale}/>
    {!p.available && !p.installed && <StudioAlert>{t('Not available for this platform')} ({s.target})</StudioAlert>}
    {p.restart && <StudioAlert tone="warning" title={t('Restart required')}>{t('Restart Studio and any running MCP servers to apply the change.')}</StudioAlert>}

    {!!p.media?.length && <Gallery key={p.id} media={p.media} locale={locale}/>}
    {description && <section className="pm-description">
      {descriptionBlocks(description).map((block, i) => block.kind === 'ul'
        ? <ul key={i}>{block.lines.map((line, j) => <li key={j}>{line}</li>)}</ul> : <p key={i}>{block.lines[0]}</p>)}
    </section>}

    <div className="pm-cards">
      <CatalogCard title={t('Version')}>
        <dl>
          <dt>{t('Installed version')}</dt><dd>{p.installed || '—'}</dd>
          {p.kind && p.kind !== 'panel' && <><dt>{t('Running')}</dt><dd>{runningVersion(runtime, p) || '—'}</dd></>}
          <dt>{t('Available')}</dt><dd>{p.latest || '—'}</dd>
          {p.size > 0 && <><dt>{t('Download size')}</dt><dd>{formatBytes(p.size)}</dd></>}
          <dt>{t('Platform')}</dt><dd>{p.platform || (p.kind === 'panel' || p.kind === 'plugin' ? t('Any') : s.target)}</dd>
          {p.license && <><dt>{t('License')}</dt><dd>{p.license}</dd></>}
          {p.trust && <><dt>{t('Access')}</dt><dd>{t(p.trust === 'trusted' ? 'Full access' : 'Sandboxed')}</dd></>}
          {p.trust === 'sandboxed' && <><dt>{t('Permissions')}</dt><dd>{p.permissions.length ? <code>{p.permissions.join(', ')}</code> : t('none')}</dd></>}
        </dl>
      </CatalogCard>
      <CatalogCard title={t('Dependencies')}>
        <dl>
          <dt>{t('Requires')}</dt>
          <dd>{requires.length ? <ul className="pm-deps">{requires.map(r => <li key={r.id}>
            <button type="button" className="pm-link" onClick={() => onOpen(r.id)}>{r.title}</button>
            <StudioBadge tone={r.state === 'ready' ? 'success' : r.state === 'disabled' ? 'neutral' : 'accent'}>
              {t(r.state === 'ready' ? 'Installed' : r.state === 'disabled' ? 'Disabled' : 'Installs with it')}</StudioBadge>
          </li>)}</ul> : t('Nothing')}</dd>
          <dt>{t('Required by')}</dt>
          <dd>{requiredBy.length ? <ul className="pm-deps">{requiredBy.map(r => <li key={r.id}>
            <button type="button" className="pm-link" onClick={() => onOpen(r.id)}>{r.title}</button></li>)}</ul> : t('Nothing')}</dd>
        </dl>
      </CatalogCard>
      {(p.installed || !!p.extends?.length) && <CatalogCard title={t('Windows')}>
        <p>{windowList(p, s, locale)}</p>
      </CatalogCard>}
    </div>
    {localText(p.note, locale) && <small>{localText(p.note, locale)}</small>}
    {p.credit && <small>{p.credit}</small>}
  </article>;
}

/** The version running now. UI plugins (kind "plugin") run in this window, so an off, skipped (safe mode) or failed
 * plugin shows none even while its package stays installed; native plugins report what the host loaded. */
function runningVersion(runtime: PluginRuntime, p: StudioCatalogPlugin) {
  if (p.kind !== 'plugin') return p.active;
  const state = runtime.state(p.id);
  return p.installed && p.enabled && state?.state === 'running' ? state.version : '';
}

/** A trusted UI plugin's state in this Studio window: running, failed, skipped after a failed start, or off. */
function RuntimeStatus({ runtime, plugin: p, locale }: { runtime: PluginRuntime; plugin: StudioCatalogPlugin; locale: StudioLocale }) {
  const t = (text: string) => tr(locale, text);
  const state = runtime.state(p.id);
  if (!state || !p.installed) return null;
  const reload = <StudioButton size="sm" onClick={() => void runtime.reload(p.id)}><RefreshCw size={13}/>{t(state.state === 'running' ? 'Reload plugin' : 'Try again')}</StudioButton>;
  if (state.state === 'running') return <div className="pm-row"><StudioBadge tone="success">{t('Running now')}</StudioBadge>{reload}</div>;
  if (state.state === 'off') return <StudioAlert title={t('Plugin is off')}>{state.error}</StudioAlert>;
  return <StudioAlert tone={state.state === 'failed' ? 'danger' : 'warning'} title={t(state.state === 'failed' ? 'Plugin did not start' : 'Plugin skipped')}>
    {state.error}<div className="pm-row pm-confirm">{reload}</div></StudioAlert>;
}

function StatusBadge({ plugin: p, locale }: { plugin: StudioCatalogPlugin; locale: StudioLocale }) {
  const [tone, text] = p.restart ? ['accent', 'Restart required'] as const : p.installed && !p.enabled ? ['neutral', 'Disabled'] as const :
    p.update ? ['accent', 'Update available'] as const :
    p.installed ? ['success', 'Installed'] as const : p.available ? ['neutral', 'Not installed'] as const : ['neutral', 'Not available for this platform'] as const;
  return <StudioBadge tone={tone}>{tr(locale, text)}</StudioBadge>;
}

function windowList(p: StudioCatalogPlugin, s: Status, locale: StudioLocale) {
  const own = s.windows.filter(w => w.plugin === p.id).map(w => w.titles?.[locale] || w.title);
  const extended = (p.extends ?? []).filter((id): id is PanelId => id in STUDIO_PANEL_TITLES).map(id => STUDIO_PANEL_TITLES[id]);
  const window = tr(locale, 'Window');
  // Built-in windows a running plugin replaced or wrapped (studio.parts), named as in the Window menu.
  const changed = ownerPartChanges(p.id).filter(c => c.part.startsWith('window.') && c.change !== 'hide');
  const name = (part: string) => STUDIO_PANEL_TITLES[part.slice('window.'.length) as PanelId] ?? part;
  const replaced = changed.filter(c => c.change === 'replace').map(c => name(c.part));
  const wrapped = changed.filter(c => c.change === 'wrap').map(c => name(c.part));
  const parts = [
    ...own.map(title => window + ' → ' + title),
    ...(replaced.length ? [(locale === 'ru' ? 'Заменяет: ' : 'Replaces: ') + replaced.join(', ')] : []),
    ...([...extended, ...wrapped].length ? [(locale === 'ru' ? 'Дополняет: ' : 'Extends: ') + [...new Set([...extended, ...wrapped])].join(', ')] : []),
  ];
  return parts.length ? <span className="pm-windows"><AppWindow size={13}/>{parts.join(' · ')}</span> : '—';
}

function installedMessage(p: StudioCatalogPlugin, s: Status, locale: StudioLocale) {
  const own = s.windows.filter(w => w.plugin === p.id).map(w => w.titles?.[locale] || w.title);
  const name = p.title + (locale === 'ru' ? ' установлен.' : ' installed.');
  if (p.restart) return name + ' ' + tr(locale, 'Restart Studio and any running MCP servers to apply the change.');
  if (!own.length) return name;
  return name + (locale === 'ru' ? ' Откройте его в меню Окно → ' : ' Open it from Window → ') + own.join(', ') + '.';
}
