import { disposeOwner, type Disposable } from './contributions.ts';
import type { StudioPluginRuntimeInfo } from './types.ts';

/**
 * Trusted plugin runtime (P2). A trusted aiverse-studio-plugin-1 package with `entry.ui` is an ES module that
 * exports `activate(studio)` and optionally `deactivate()`. It runs in Studio's page with the `studio` API, so it
 * can add windows, menu items and slot content and change or hide built-in items (see contributions.ts).
 *
 * Every page (main window and floating windows) runs its own runtime. Installing, updating, enabling or disabling a
 * plugin reloads it here without a restart. A plugin whose start never finished (the page died or hung during
 * activate) is skipped on the next start until the user tries it again; safe mode skips every plugin.
 * This module has no browser or bridge dependency: pluginHost.ts supplies them.
 */
export type PluginInfo = StudioPluginRuntimeInfo['plugins'][number];
// The native loader owns compatibility. Numeric 1 is the contract of undeclared packages.
export function pluginApiVersions(plugin: Pick<PluginInfo, 'minApiVersion' | 'engineApiVersion'>) {
  const {minApiVersion, engineApiVersion} = plugin;
  if (minApiVersion !== undefined && !engineApiVersion) throw new Error('Missing host API version.');
  return {apiVersion: minApiVersion === undefined ? 1 as const : engineApiVersion!, engineApiVersion};
}

export function checkedPluginScript(plugin: PluginInfo, source: {version: string; revision?: string; script: string}) {
  if (source.version !== plugin.version || (source.revision !== undefined && source.revision !== plugin.revision) ||
      (plugin.minApiVersion !== undefined && !source.revision))
    throw new Error('The plugin changed during startup. Reload it in Plugin Manager.');
  return source.script;
}

export interface PluginModule {
  activate?: (studio: unknown) => unknown;
  deactivate?: () => unknown;
}
export type PluginState =
  | { state: 'running'; version: string }
  | { state: 'failed'; version: string; error: string }
  | { state: 'skipped'; version: string; error: string }
  | { state: 'off'; version: string; error: string };

export interface RuntimeHost {
  list(): Promise<StudioPluginRuntimeInfo>;
  module(id: string): Promise<{ version: string; revision?: string; script: string; style: string }>;
  /** Evaluates module text: in the page for trusted plugins, in an isolated frame for sandboxed ones. */
  load(script: string, plugin: PluginInfo): Promise<PluginModule>;
  /** The `studio` object for one plugin; `track` keeps what it returns for disposal. */
  api(plugin: PluginInfo, track: (d: Disposable | (() => void)) => void): unknown;
  style(id: string, css: string | null): void;
  storage: Pick<Storage, 'getItem' | 'setItem' | 'removeItem'>;
  now(): number;
  log(message: string, error?: unknown): void;
}

export const ACTIVATE_TIMEOUT_MS = 10000;
/** An activation that has not finished after this long is a hang or a crash of an earlier page. */
export const STALE_START_MS = 30000;
const STARTS_KEY = 'aiverse.plugins.starting';
const SKIP_KEY = 'aiverse.plugins.skipped';
export const SAFE_MODE_KEY = 'aiverse.plugins.safeMode';

interface Running { version: string; revision: string; module: PluginModule; disposables: (Disposable | (() => void))[] }

export function createPluginRuntime(host: RuntimeHost) {
  const running = new Map<string, Running>();
  const states = new Map<string, PluginState>();
  const listeners = new Set<() => void>();
  let safeMode = false;
  let queue: Promise<void> = Promise.resolve();
  const notify = () => { for (const l of [...listeners]) l(); };

  const readJson = <T,>(key: string, fallback: T): T => {
    try { const v = host.storage.getItem(key); return v ? JSON.parse(v) as T : fallback; } catch { return fallback; }
  };
  const writeJson = (key: string, value: unknown) => { try { host.storage.setItem(key, JSON.stringify(value)); } catch { /* full or blocked */ } };
  // Unfinished starts by plugin@version: timestamps. Pages share storage, so each start removes only its own stamp.
  const starts = () => readJson<Record<string, number[]>>(STARTS_KEY, {});
  const skipped = () => readJson<Record<string, string>>(SKIP_KEY, {});

  function beginStart(key: string): number {
    const at = host.now();
    const all = starts();
    all[key] = [...(all[key] ?? []), at];
    writeJson(STARTS_KEY, all);
    return at;
  }
  function endStart(key: string, at: number) {
    const all = starts();
    const rest = (all[key] ?? []).filter(t => t !== at);
    if (rest.length) all[key] = rest; else delete all[key];
    writeJson(STARTS_KEY, all);
  }

  async function stop(id: string) {
    const r = running.get(id);
    if (!r) return;
    running.delete(id);
    try { await r.module.deactivate?.(); } catch (e) { host.log('Plugin ' + id + ' deactivate failed', e); }
    for (const d of r.disposables.reverse()) {
      try { typeof d === 'function' ? d() : d.dispose(); } catch (e) { host.log('Plugin ' + id + ' dispose failed', e); }
    }
    disposeOwner(id);
    host.style(id, null);
  }

  async function start(plugin: PluginInfo) {
    const key = plugin.id + '@' + plugin.version;
    if (skipped()[plugin.id] === plugin.version) {
      states.set(plugin.id, { state: 'skipped', version: plugin.version, error: 'Skipped: Studio closed or froze while this plugin was starting.' });
      return;
    }
    // A stamp older than the timeout was left by a page that died or hung while starting this version.
    if ((starts()[key] ?? []).some(t => host.now() - t > STALE_START_MS)) {
      writeJson(SKIP_KEY, { ...skipped(), [plugin.id]: plugin.version });
      const all = starts(); delete all[key]; writeJson(STARTS_KEY, all);
      states.set(plugin.id, { state: 'skipped', version: plugin.version, error: 'Skipped: Studio closed or froze while this plugin was starting.' });
      return;
    }
    const disposables: (Disposable | (() => void))[] = [];
    const entry: Running = { version: plugin.version, revision: plugin.revision ?? '', module: {}, disposables };
    const stamp = beginStart(key);
    try {
      const source = await host.module(plugin.id);
      const module = await host.load(checkedPluginScript(plugin, source), plugin);
      if (typeof module.activate !== 'function') throw new Error('The module does not export activate(studio).');
      entry.module = module;
      running.set(plugin.id, entry);
      if (source.style) host.style(plugin.id, source.style);
      const api = host.api(plugin, d => disposables.push(d));
      let timer: ReturnType<typeof setTimeout> | undefined;
      const result = await Promise.race([
        Promise.resolve(module.activate(api)),
        new Promise((_, reject) => { timer = setTimeout(() => reject(new Error('activate(studio) did not finish in ' + ACTIVATE_TIMEOUT_MS / 1000 + ' s.')), ACTIVATE_TIMEOUT_MS); }),
      ]).finally(() => clearTimeout(timer));
      if (typeof result === 'function') disposables.push(result as () => void);
      else if (result && typeof (result as Disposable).dispose === 'function') disposables.push(result as Disposable);
      states.set(plugin.id, { state: 'running', version: plugin.version });
      host.log('Plugin ' + plugin.title + ' ' + plugin.version + ' active');
    } catch (e) {
      const error = e instanceof Error ? e.message : String(e);
      host.log('Plugin ' + plugin.id + ' did not start', e);
      if (running.get(plugin.id) === entry) await stop(plugin.id);
      else { disposeOwner(plugin.id); host.style(plugin.id, null); }
      states.set(plugin.id, { state: 'failed', version: plugin.version, error });
    } finally {
      endStart(key, stamp);
    }
  }

  /** Brings the page in line with the installed plugins: stops removed or changed ones, starts new ones. */
  async function sync(force: string[] = []) {
    let info: StudioPluginRuntimeInfo;
    try { info = await host.list(); }
    catch (e) { host.log('Plugin list unavailable', e); return; }
    safeMode = info.safeMode || host.storage.getItem(SAFE_MODE_KEY) === '1';
    const wanted = new Map(info.plugins.map(p => [p.id, p]));
    for (const id of [...running.keys()]) {
      const p = wanted.get(id);
      if (safeMode || !p || !p.ready || p.version !== running.get(id)!.version || (p.revision ?? '') !== running.get(id)!.revision || force.includes(id)) await stop(id);
    }
    for (const id of [...states.keys()]) if (!wanted.has(id)) states.delete(id);
    for (const p of info.plugins) {
      if (running.has(p.id)) continue;
      if (safeMode) { states.set(p.id, { state: 'off', version: p.version, error: 'Safe mode: plugins are off.' }); continue; }
      if (!p.ready) { states.set(p.id, { state: 'off', version: p.version, error: p.reason }); continue; }
      await start(p);
    }
    notify();
  }

  // One sync at a time; later calls wait for the running one.
  const serial = (work: () => Promise<void>) => (queue = queue.then(work, work));

  return {
    /** Starts or reloads plugins to match what is installed and enabled. */
    sync: () => serial(() => sync()),
    /** Stops and starts one plugin again; also clears a skip after a failed start. */
    reload: (id: string) => serial(() => {
      const s = skipped();
      if (id in s) { delete s[id]; writeJson(SKIP_KEY, s); }
      return sync([id]);
    }),
    /** Safe mode for this user: no plugin code runs until it is turned off. */
    setSafeMode: (on: boolean) => serial(() => {
      if (on) host.storage.setItem(SAFE_MODE_KEY, '1'); else host.storage.removeItem(SAFE_MODE_KEY);
      return sync();
    }),
    stopAll: () => serial(async () => { for (const id of [...running.keys()]) await stop(id); notify(); }),
    state: (id: string) => states.get(id),
    /** Every plugin's state in this page, for the native host (studio_plugin_runtime "page"). */
    states: () => [...states].map(([id, s]) => ({ id, version: s.version, state: s.state, error: 'error' in s ? s.error : '' })),
    safeMode: () => safeMode,
    subscribe(listener: () => void) { listeners.add(listener); return () => { listeners.delete(listener); }; },
  };
}
export type PluginRuntime = ReturnType<typeof createPluginRuntime>;
