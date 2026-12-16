import * as React from 'react';
import { invoke, nativeConnected, onNativeEvent } from './bridge';
import { contributeMenuItem, contributeSlot, overrideMenuItem, overridePart, setOwnerLabel, type Disposable, type MenuItemContribution,
  type MenuItemOverride, type PartOverride, type SlotContribution } from './contributions';
import { checkedPluginScript, createPluginRuntime, pluginApiVersions, type PluginInfo, type PluginRuntime } from './pluginRuntime';
import * as ui from './ui';
import { openSandboxFrame, SandboxSlot, SandboxWindow } from './pluginSandbox';
import SpectraDockViewport from './panels/SpectraDockViewport';
import AssetReferencePicker from './components/AssetReferencePicker';
import { answerPluginOp, pluginOpOwner, registerPluginOp, runPluginOp, type PluginOpHandler } from './pluginOps';

/**
 * Browser side of the trusted plugin runtime: loads module text from the native host, gives each plugin its
 * `studio` API and keeps the windows plugins register. Started once per page from App.
 */
export interface PluginWindowProps { projectPath: string }

/** The object a trusted plugin's activate(studio) receives. Everything it adds is removed when it stops. */
export interface StudioPluginApi {
  apiVersion: 1 | string;
  engineApiVersion?: string;
  plugin: { id: string; version: string; title: string };
  /** Studio's own React and UI library: plugins use these instead of bundling their own. */
  React: typeof React;
  ui: typeof ui;
  menus: {
    add(menu: string, item: MenuItemContribution): Disposable;
    override(path: string, patch: MenuItemOverride): Disposable;
  };
  slots: { add<P>(slot: string, content: SlotContribution<P>): Disposable };
  /** Built-in parts of Studio windows (studioSurfaces.ts): wrap, replace or hide them. */
  parts: {
    override<P>(part: string, override: PartOverride<P>): Disposable;
    hide(part: string): Disposable;
    wrap<P>(part: string, id: string, wrap: (props: P, inner: React.ReactNode) => React.ReactNode, order?: number): Disposable;
    replace<P>(part: string, id: string, replace: (props: P, original: React.ReactNode) => React.ReactNode): Disposable;
  };
  windows: { register(window: string, render: (props: PluginWindowProps) => React.ReactNode): Disposable };
  /**
   * Studio components that own shared page state, so a plugin must use these instead of bundling a copy:
   * NativeViewport places a native GPU surface (Scene/character/effects preview) and follows dock drags and
   * HTML overlays; AssetReferencePicker browses the project's assets.
   */
  components: { NativeViewport: typeof SpectraDockViewport; AssetReferencePicker: typeof AssetReferencePicker };
  /** Handlers of the JS operations declared in plugin.json (contributes.ops): MCP and studio.op calls reach them. */
  ops: { register(name: string, handler: PluginOpHandler): Disposable };
  /** The full Studio bridge (trusted plugins only). */
  invoke: typeof invoke;
  /** True when a native Studio host answers the bridge (false in the browser mock). */
  nativeConnected(): boolean;
  events: { on(listener: (event: string, payload: unknown) => void): Disposable };
  locale(): string;
  /** Per-plugin key/value storage in this user's Studio profile. */
  storage: { get(key: string): string | null; set(key: string, value: string): void; remove(key: string): void };
  /** Adds anything with dispose() (or a function) to what is cleaned up when the plugin stops. */
  onStop(d: Disposable | (() => void)): void;
  log: { info(...a: unknown[]): void; warn(...a: unknown[]): void; error(...a: unknown[]): void };
}

type WindowRender = (props: PluginWindowProps) => React.ReactNode;
const windowRenders = new Map<string, WindowRender>();
const windowListeners = new Set<() => void>();
const windowsChanged = () => { for (const l of [...windowListeners]) l(); };

export function pluginWindowRender(plugin: string, window: string): WindowRender | undefined {
  return windowRenders.get(plugin + '/' + window);
}
export function usePluginWindowRender(plugin: string, window: string): WindowRender | undefined {
  const [, bump] = React.useReducer((n: number) => n + 1, 0);
  React.useEffect(() => { windowListeners.add(bump); return () => { windowListeners.delete(bump); }; }, []);
  return pluginWindowRender(plugin, window);
}

const WINDOW_ID = /^[a-z0-9][a-z0-9_-]{0,31}$/;
/** The bridge, except that studio.op of a running plugin's JS operation runs in this page. */
const localInvoke = (async (method: string, params: unknown) => {
  const p = params as { op?: unknown; params?: unknown } | undefined;
  if (method === 'studio.op' && pluginOpOwner(p?.op) !== undefined)
    return { op: String(p!.op), result: await runPluginOp(String(p!.op), p?.params), changed: false };
  return invoke(method as never, params as never);
}) as typeof invoke;
function makeApi(plugin: PluginInfo, track: (d: Disposable | (() => void)) => void): StudioPluginApi {
  const owner = plugin.id;
  setOwnerLabel(owner, (plugin.title || plugin.id) + ' ' + plugin.version);
  const keep = <T extends Disposable>(d: T): T => { track(d); return d; };
  const prefix = 'aiverse.plugin.' + owner + '.';
  const tag = '[' + owner + ']';
  return Object.freeze({
    ...pluginApiVersions(plugin),
    plugin: Object.freeze({ id: plugin.id, version: plugin.version, title: plugin.title }),
    React, ui,
    menus: Object.freeze({
      add: (menu: string, item: MenuItemContribution) => keep(contributeMenuItem(owner, menu, item)),
      override: (path: string, patch: MenuItemOverride) => keep(overrideMenuItem(owner, path, patch)),
    }),
    slots: Object.freeze({ add: <P,>(slot: string, content: SlotContribution<P>) => keep(contributeSlot(owner, slot, content)) }),
    parts: Object.freeze({
      override: <P,>(part: string, override: PartOverride<P>) => keep(overridePart(owner, part, override)),
      hide: (part: string) => keep(overridePart(owner, part, { id: 'hide.' + part, hidden: true })),
      wrap: <P,>(part: string, id: string, wrap: (props: P, inner: React.ReactNode) => React.ReactNode, order?: number) =>
        keep(overridePart(owner, part, { id, order, wrap: wrap as PartOverride<P>['wrap'] })),
      replace: <P,>(part: string, id: string, replace: (props: P, original: React.ReactNode) => React.ReactNode) =>
        keep(overridePart(owner, part, { id, replace: replace as PartOverride<P>['replace'] })),
    }),
    windows: Object.freeze({
      register(window: string, render: WindowRender) {
        if (!WINDOW_ID.test(window)) throw new Error('Invalid window id: ' + window);
        const key = owner + '/' + window;
        if (windowRenders.has(key)) throw new Error('Window already registered: ' + window);
        windowRenders.set(key, render);
        windowsChanged();
        let live = true;
        return keep({ dispose() { if (live && windowRenders.get(key) === render) { live = false; windowRenders.delete(key); windowsChanged(); } } });
      },
    }),
    components: Object.freeze({ NativeViewport: SpectraDockViewport, AssetReferencePicker }),
    nativeConnected: () => nativeConnected(),
    invoke: localInvoke,
    ops: Object.freeze({ register: (name: string, handler: PluginOpHandler) => keep(registerPluginOp(owner, plugin.ops ?? [], name, handler)) }),
    events: Object.freeze({ on: (listener: (event: string, payload: unknown) => void) => { const off = onNativeEvent(listener); return keep({ dispose: () => { off(); } }); } }),
    locale: () => document.documentElement.lang || 'en',
    storage: Object.freeze({
      get: (key: string) => { try { return localStorage.getItem(prefix + key); } catch { return null; } },
      set: (key: string, value: string) => { try { localStorage.setItem(prefix + key, value); } catch { /* full */ } },
      remove: (key: string) => { try { localStorage.removeItem(prefix + key); } catch { /* blocked */ } },
    }),
    onStop: (d: Disposable | (() => void)) => track(d),
    log: Object.freeze({
      info: (...a: unknown[]) => console.info(tag, ...a),
      warn: (...a: unknown[]) => console.warn(tag, ...a),
      error: (...a: unknown[]) => console.error(tag, ...a),
    }),
  });
}

function setStyle(id: string, css: string | null) {
  const selector = 'style[data-studio-plugin="' + id + '"]';
  document.head.querySelector(selector)?.remove();
  if (css === null) return;
  const el = document.createElement('style');
  el.dataset.studioPlugin = id;
  el.textContent = css;
  document.head.appendChild(el);
}

async function loadModule(script: string) {
  const url = URL.createObjectURL(new Blob([script], { type: 'text/javascript' }));
  try { return await import(/* @vite-ignore */ url); }
  finally { URL.revokeObjectURL(url); }
}

/** A sandboxed plugin as a runtime module: activate opens its hidden frame, deactivate closes it. The frame acts
 * through the plugin's own owner-bound API, so everything it adds is removed with it (see pluginSandbox.ts). */
function sandboxModule(script: string, plugin: PluginInfo) {
  let opened: ReturnType<typeof openSandboxFrame> | undefined;
  const sandboxPlugin = { id: plugin.id, version: plugin.version, title: plugin.title,
    permissions: plugin.permissions ?? [], revision: plugin.revision, ...pluginApiVersions(plugin) };
  const moduleScript = () => invoke('studio.pluginModule', { plugin: plugin.id }).then(m => checkedPluginScript(plugin, m));
  const onlyBackground = () => { throw new Error('Only activate(studio) may add menus, windows, slots and part changes.'); };
  return {
    async activate(studio: unknown) {
      const api = studio as StudioPluginApi;
      const locale = api.locale();
      // What visible frames (windows, slots) may use: everything but adding contributions.
      const frameContext = {
        invoke: (method: string, params: unknown) => localInvoke(method as never, params as never) as Promise<unknown>,
        menus: { add: onlyBackground, override: onlyBackground },
        registerWindow: onlyBackground, addSlot: onlyBackground, hidePart: onlyBackground, registerOp: onlyBackground,
        storage: api.storage,
      };
      opened = openSandboxFrame({ parent: document.body, hidden: true, script, locale, context: {
        ...frameContext, plugin: sandboxPlugin, mode: 'background',
        menus: { add: (menu: string, item: never) => api.menus.add(menu, item), override: (path: string, patch: MenuItemOverride) => api.menus.override(path, patch) },
        registerWindow: (window: string) => api.windows.register(window, () => React.createElement(SandboxWindow, {
          plugin: sandboxPlugin, window, locale, context: frameContext, script: moduleScript })),
        addSlot: (slot: string, content: { id: string; order: number; height: number }) => api.slots.add(slot, {
          id: content.id, order: content.order,
          render: (props: unknown) => React.createElement(SandboxSlot, { plugin: sandboxPlugin, slot, height: content.height, props,
            locale, context: frameContext, script: moduleScript }) }),
        hidePart: (part: string) => api.parts.hide(part),
        registerOp: (name: string, run: (args: unknown) => Promise<unknown>) => api.ops.register(name, args => run(args)),
      } });
      await opened.ready;
    },
    deactivate() { opened?.close(); opened = undefined; },
  };
}

let runtime: PluginRuntime | undefined;
/** The page's plugin runtime, created on first use. */
export function pluginRuntime(): PluginRuntime {
  runtime ??= createPluginRuntime({
    list: () => invoke('studio.pluginRuntime', {}),
    module: id => invoke('studio.pluginModule', { plugin: id }),
    load: (script, plugin) => plugin.trust === 'sandboxed' ? Promise.resolve(sandboxModule(script, plugin)) : loadModule(script),
    api: (plugin, track) => makeApi(plugin, track),
    style: setStyle,
    storage: window.localStorage,
    now: () => Date.now(),
    log: (message, error) => (error === undefined ? console.info('[plugins]', message) : console.warn('[plugins]', message, error)),
  });
  return runtime;
}

/** Starts trusted plugins in this page; desktop only. Other Studio pages follow Plugin Manager changes. */
let started = false;
export function startPluginRuntime() {
  if (!nativeConnected() || started) return;
  started = true;
  void pluginRuntime().sync();
  // Tell the native host what activate(studio) did, so agents see a plugin that failed to start (studio_plugin_runtime).
  let reported = '';
  pluginRuntime().subscribe(() => {
    const plugins = pluginRuntime().states();
    const text = JSON.stringify(plugins);
    if (text === reported) return;
    reported = text;
    void invoke('studio.pluginRuntimeReport', { plugins }).catch(e => console.warn('[plugins] runtime report failed', e));
  });
  // Plugin Manager in another Studio window changed plugins: follow it here.
  window.addEventListener('storage', event => {
    if (event.key === 'aiverse.studio.pluginWindows.revision') void pluginRuntime().sync();
  });
  // An agent called a plugin's JS operation: the first page running that plugin answers it.
  onNativeEvent((event, payload) => {
    if (event !== 'plugin.op') return;
    void answerPluginOp(payload, {
      claim: ticket => invoke('studio.pluginOpClaim', { ticket }).then(r => r.granted),
      reply: (ticket, outcome) => invoke('studio.pluginOpReply', { ticket, ...outcome }),
    }).catch(e => console.warn('[plugins] operation reply failed', e));
  });
}
export function usePluginRuntime() {
  const r = pluginRuntime();
  const [, bump] = React.useReducer((n: number) => n + 1, 0);
  React.useEffect(() => r.subscribe(bump), [r]);
  return r;
}
