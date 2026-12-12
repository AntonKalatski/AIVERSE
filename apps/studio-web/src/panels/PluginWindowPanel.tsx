import { Component, useEffect, useRef, useState, type ReactNode } from 'react';
import { invoke, nativeConnected } from '../bridge';
import { isLocaleRequest, localeMessage, tr, useLocale } from '../locale';
import type { PluginPanel } from '../nestedDock';
import { StudioAlert, StudioButton, StudioEmptyState, StudioPanel } from '../ui';
import { discover, StudioExtension } from '../StudioExtension';
import { knownPluginWindowTitle, pluginWindowInfo, usePluginWindows } from './pluginWindows';
import { usePluginRuntime, usePluginWindowRender } from '../pluginHost';
import './PluginWindowPanel.css';

/** A window added by an installed plugin. HTML packages run in a sandboxed frame with no access to Studio,
 * the project or the bridge; the only channel is the locale protocol. Native extensions mount their script. */
export default function PluginWindowPanel({ panel, projectPath }: { panel: PluginPanel; projectPath: string }) {
  const locale = useLocale();
  const windows = usePluginWindows();
  const info = pluginWindowInfo(windows, panel);
  const [plugin, window_] = panel.slice('plugin:'.length).split('/');
  if (!nativeConnected()) return <StudioPanel title={info?.title ?? plugin}>
    <StudioAlert title={tr(locale, 'Desktop Studio required')}>{tr(locale, 'Open this panel in the desktop app to manage plugins.')}</StudioAlert>
  </StudioPanel>;
  if (!windows) return <div className="plugin-window__loading" role="status">{tr(locale, 'Loading plugin…')}</div>;
  if (!info) return <MissingWindow plugin={plugin} panel={panel}/>;
  if (info && !info.ready) return <StudioPanel title={info.title}><StudioAlert tone="warning" title={tr(locale, 'Restart required')}>{info.reason}</StudioAlert></StudioPanel>;
  if (info?.kind === 'plugin') return <RuntimeWindow plugin={plugin} window={window_} projectPath={projectPath} title={info.title}/>;
  if (info?.kind === 'extension') return <ExtensionWindow plugin={plugin} projectPath={projectPath} title={info.title}/>;
  return <HtmlWindow plugin={plugin} window={window_}/>;
}

/** A tab whose plugin adds no window now: say whether the plugin is off or gone (local status, no catalog fetch). */
function MissingWindow({ plugin, panel }: { plugin: string; panel: string }) {
  const locale = useLocale();
  const [why, setWhy] = useState<'off' | 'removed' | 'other'>();
  const [pluginTitle, setPluginTitle] = useState('');
  useEffect(() => {
    let live = true;
    invoke('studio.pluginManager', { action: 'status' })
      .then(s => { const p = s.plugins.find(x => x.id === plugin); if (live) { setPluginTitle(p?.title ?? ''); setWhy(!p?.installed ? 'removed' : p.enabled ? 'other' : 'off'); } })
      .catch(() => { if (live) setWhy('other'); });
    return () => { live = false; };
  }, [plugin]);
  const ru = locale === 'ru';
  const text = why === 'off' ? (ru ? 'Плагин выключен. Включите его в менеджере плагинов.' : 'The plugin is off. Turn it on in Plugin Manager.')
    : why === 'removed' ? (ru ? 'Плагин не установлен. Установите его в менеджере плагинов.' : 'The plugin is not installed. Install it in Plugin Manager.')
    : (ru ? 'Плагин сейчас не добавляет это окно. Проверьте его в менеджере плагинов.' : 'The plugin does not add this window now. Check it in Plugin Manager.');
  return <StudioPanel title={knownPluginWindowTitle(panel) || pluginTitle || plugin}>
    {why === undefined ? <div className="plugin-window__loading" role="status">{tr(locale, 'Loading plugin…')}</div>
      : <StudioEmptyState title={tr(locale, why === 'off' ? 'Plugin is off' : 'Plugin window unavailable')} description={text}/>}
  </StudioPanel>;
}

function HtmlWindow({ plugin, window: id }: { plugin: string; window: string }) {
  const locale = useLocale();
  const frame = useRef<HTMLIFrameElement>(null);
  const [html, setHtml] = useState<string>();
  const [error, setError] = useState('');
  useEffect(() => {
    let live = true;
    invoke('studio.pluginWindow', { plugin, window: id })
      .then(r => { if (live) setHtml(r.html); })
      .catch(e => { if (live) setError(e instanceof Error ? e.message : String(e)); });
    return () => { live = false; };
  }, [plugin, id]);
  // Locale protocol: answer requests from this frame only, and push every change.
  const post = () => frame.current?.contentWindow?.postMessage(localeMessage(locale), '*');
  useEffect(() => {
    const listen = (event: MessageEvent) => {
      if (event.source === frame.current?.contentWindow && isLocaleRequest(event.data)) post();
    };
    window.addEventListener('message', listen);
    return () => window.removeEventListener('message', listen);
  });
  useEffect(post, [locale, html]);
  if (error) return <StudioAlert tone="danger" title={tr(locale, 'Plugin window unavailable')}>{error}</StudioAlert>;
  if (html === undefined) return <div className="plugin-window__loading" role="status">{tr(locale, 'Loading plugin…')}</div>;
  // Opaque origin: no same-origin access to Studio, its storage or the native bridge.
  return <iframe ref={frame} className="plugin-window__frame" title={plugin} srcDoc={html} onLoad={post}
    sandbox="allow-scripts allow-forms allow-modals allow-popups allow-downloads allow-pointer-lock"
    allow="fullscreen"/>;
}

function ExtensionWindow({ plugin, projectPath, title }: { plugin: string; projectPath: string; title: string }) {
  const locale = useLocale();
  const [mod, setMod] = useState<Awaited<ReturnType<typeof discover>>>();
  const [error, setError] = useState('');
  useEffect(() => {
    if (!projectPath) return;
    let live = true;
    discover('modeling', plugin, projectPath).then(m => { if (live) setMod(m); })
      .catch(e => { if (live) setError(e instanceof Error ? e.message : String(e)); });
    return () => { live = false; };
  }, [plugin, projectPath]);
  if (!projectPath) return <StudioPanel title={title}><StudioEmptyState title={tr(locale, 'Open a project first')}/></StudioPanel>;
  if (error) return <StudioAlert tone="danger" title={tr(locale, 'Plugin window unavailable')}>{error}
    <StudioButton size="sm" onClick={() => { setError(''); setMod(undefined); }}>{tr(locale, 'Reload')}</StudioButton></StudioAlert>;
  if (!mod) return <div className="plugin-window__loading" role="status">{tr(locale, 'Loading plugin…')}</div>;
  return <div className="plugin-window__extension"><StudioExtension plugin={mod} slot="package" projectPath={projectPath}/></div>;
}

/** A window a trusted plugin registered in activate(studio). The plugin renders with Studio's React. */
function RuntimeWindow({ plugin, window: id, projectPath, title }: { plugin: string; window: string; projectPath: string; title: string }) {
  const locale = useLocale();
  const runtime = usePluginRuntime();
  const render = usePluginWindowRender(plugin, id);
  const state = runtime.state(plugin);
  if (render) return <div className="plugin-window__runtime"><RuntimeBoundary key={plugin + '/' + id + '/' + (state?.version ?? '')} title={title} locale={locale}>{render({ projectPath })}</RuntimeBoundary></div>;
  if (state && state.state !== 'running') return <StudioPanel title={title}><StudioAlert tone="warning" title={tr(locale, 'Plugin did not load')}>
    {state.error}
    <StudioButton size="sm" onClick={() => void runtime.reload(plugin)}>{tr(locale, 'Try again')}</StudioButton></StudioAlert></StudioPanel>;
  if (state?.state === 'running') return <StudioPanel title={title}><StudioEmptyState title={tr(locale, 'Plugin window unavailable')}
    description={tr(locale, 'The plugin did not register this window.')}/></StudioPanel>;
  return <div className="plugin-window__loading" role="status">{tr(locale, 'Loading plugin…')}</div>;
}

class RuntimeBoundary extends Component<{ title: string; locale: ReturnType<typeof useLocale>; children: ReactNode }, { error?: string }> {
  state: { error?: string } = {};
  static getDerivedStateFromError(error: unknown) { return { error: error instanceof Error ? error.message : String(error) }; }
  render() {
    if (this.state.error) return <StudioAlert tone="danger" title={tr(this.props.locale, 'Plugin window unavailable')}>{this.state.error}
      <StudioButton size="sm" onClick={() => this.setState({ error: undefined })}>{tr(this.props.locale, 'Reload')}</StudioButton></StudioAlert>;
    return this.props.children;
  }
}
