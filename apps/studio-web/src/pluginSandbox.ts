import * as React from 'react';
import type { Disposable } from './contributions.ts';
import { methodAllowed } from './pluginPermissions.ts';
import { knownSlot } from './studioSurfaces.ts';

/**
 * Sandboxed plugins (P3). A sandboxed aiverse-studio-plugin-1 module runs in an opaque-origin frame
 * (`sandbox="allow-scripts"`): no access to Studio's page, storage or the native bridge. It talks to Studio only by
 * postMessage RPC, and every bridge call is checked against the permissions accepted at installation.
 *
 * Module contract:
 *   export function activate(studio)            // hidden background frame: menus, window registration
 *   export function mount(window, element, studio)  // one visible frame per open plugin window
 *   export function mountSlot(slot, element, studio, props)  // one frame per slot place (P4)
 * `studio` in the frame: apiVersion, plugin, locale(), invoke(method, params), menus.add/override (background),
 * windows.register(id), slots.add(slot, {id, order, height}), parts.hide(part) and ops.register(name, handler)
 * (background; handler(args) answers a declared JS operation, P5),
 * slot.onProps(listener) (slot frames), theme()/onTheme(listener) ('dark' | 'light'; the frame document also gets
 * data-theme and CSS variables --aiverse-text/-muted/-accent/-surface/-border), storage.get/set/remove, log.
 * Calls return promises.
 */
export const SANDBOX_ATTR = 'allow-scripts';

/** The frame document: receives the module once, then runs it. Kept self-contained (no Studio code inside). */
export const FRAME_BOOTSTRAP = `<!DOCTYPE html><html><head><meta charset="utf-8"><meta name="color-scheme" content="dark light"><style>:root{--aiverse-text:#dfe6f3;--aiverse-muted:#9aa7bb;--aiverse-accent:#6ea8ff;--aiverse-surface:#1b2230;--aiverse-border:#2c3547;color-scheme:dark}:root[data-theme=light]{--aiverse-text:#1d2533;--aiverse-muted:#5b6678;--aiverse-accent:#2f6fdb;--aiverse-surface:#f4f6fa;--aiverse-border:#d5dbe6;color-scheme:light}html,body{margin:0;height:100%;font:13px system-ui,sans-serif;color:var(--aiverse-text);background:transparent}</style></head><body><script type="module">
let token = null, seq = 0;
const pending = new Map(), commands = new Map(), propsListeners = new Set(), opHandlers = new Map(), themeListeners = new Set();
let theme = 'dark';
const applyTheme = next => { theme = next === 'light' ? 'light' : 'dark'; document.documentElement.dataset.theme = theme; };
const send = message => parent.postMessage(Object.assign({ token }, message), '*');
const call = (op, args) => new Promise((resolve, reject) => { const id = ++seq; pending.set(id, { resolve, reject }); send({ type: 'aiverse-plugin-rpc', id, op, args }); });
const handle = promise => ({ dispose() { promise.then(h => call('dispose', { handle: h })).catch(() => {}); } });
addEventListener('message', async event => {
  const m = event.data;
  if (event.source !== parent || !m || typeof m !== 'object') return;
  if (m.type === 'aiverse-plugin-init' && token === null) {
    token = m.token;
    applyTheme(m.theme);
    const studio = Object.freeze({
      apiVersion: m.apiVersion, engineApiVersion: m.engineApiVersion, plugin: Object.freeze(m.plugin), locale: () => m.locale,
      theme: () => theme, onTheme: listener => { themeListeners.add(listener); return { dispose: () => themeListeners.delete(listener) }; },
      invoke: (method, params) => call('invoke', { method, params: params ?? {} }),
      menus: Object.freeze({
        add(menu, item) {
          commands.set(item.id, item.run);
          const { run, ...plain } = item;
          return handle(call('menu.add', { menu, item: plain }));
        },
        override: (path, patch) => handle(call('menu.override', { path, patch })),
      }),
      windows: Object.freeze({ register: window => handle(call('window.register', { window })) }),
      slots: Object.freeze({ add: (slot, content) => handle(call('slot.add', { slot, content: content ?? {} })) }),
      parts: Object.freeze({ hide: part => handle(call('part.hide', { part })) }),
      ops: Object.freeze({ register(name, fn) { opHandlers.set(name, fn); return handle(call('op.register', { name })); } }),
      slot: Object.freeze({ onProps: listener => { propsListeners.add(listener); return { dispose: () => propsListeners.delete(listener) }; } }),
      storage: Object.freeze({ get: key => call('storage.get', { key }), set: (key, value) => call('storage.set', { key, value: String(value) }), remove: key => call('storage.remove', { key }) }),
      log: Object.freeze({ info: (...a) => console.info('[' + m.plugin.id + ']', ...a), warn: (...a) => console.warn('[' + m.plugin.id + ']', ...a), error: (...a) => console.error('[' + m.plugin.id + ']', ...a) }),
    });
    try {
      // Blob URL first; an engine that cannot read Blob URLs from an opaque-origin frame gets a data: URL. The probe
      // only reads the URL, so a module that throws while it runs is reported, never loaded twice.
      let url = URL.createObjectURL(new Blob([m.script], { type: 'text/javascript' }));
      try { await (await fetch(url)).text(); } catch {
        URL.revokeObjectURL(url);
        const bytes = new TextEncoder().encode(m.script);
        let bin = ''; for (let i = 0; i < bytes.length; i += 0x8000) bin += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
        url = 'data:text/javascript;base64,' + btoa(bin);
      }
      const module = await import(url);
      if (url.startsWith('blob:')) URL.revokeObjectURL(url);
      if (m.mode === 'slot') {
        if (typeof module.mountSlot !== 'function') throw new Error('The module does not export mountSlot(slot, element, studio, props).');
        await module.mountSlot(m.slot, document.body, studio, m.props);
      } else if (m.mode === 'window') {
        if (typeof module.mount !== 'function') throw new Error('The module does not export mount(window, element, studio).');
        await module.mount(m.window, document.body, studio);
      } else {
        if (typeof module.activate !== 'function') throw new Error('The module does not export activate(studio).');
        await module.activate(studio);
      }
      send({ type: 'aiverse-plugin-ready' });
    } catch (e) { send({ type: 'aiverse-plugin-error', error: e && e.message ? e.message : String(e) }); }
    return;
  }
  if (m.token !== token) return;
  if (m.type === 'aiverse-plugin-reply') {
    const p = pending.get(m.id); if (!p) return; pending.delete(m.id);
    if ('error' in m) p.reject(new Error(m.error)); else p.resolve(m.result);
  } else if (m.type === 'aiverse-plugin-op') {
    let outcome;
    try {
      const fn = opHandlers.get(m.name);
      if (!fn) throw new Error('No handler for ' + m.name);
      const result = await fn(m.args || {});
      outcome = { call: m.call, result: result === undefined ? null : result };
    } catch (e) { outcome = { call: m.call, error: e && e.message ? e.message : String(e) }; }
    call('op.result', outcome).catch(() => {});
  } else if (m.type === 'aiverse-plugin-theme') {
    applyTheme(m.theme);
    for (const listener of [...themeListeners]) { try { listener(theme); } catch (e) { console.error(e); } }
  } else if (m.type === 'aiverse-plugin-props') {
    for (const listener of [...propsListeners]) { try { listener(m.props); } catch (e) { console.error(e); } }
  } else if (m.type === 'aiverse-plugin-command') {
    try { await commands.get(m.id)?.(); } catch (e) { console.error(e); }
  }
});
</script></body></html>`;

export interface SandboxPlugin {
  id: string; version: string; title: string; permissions: readonly string[];
  revision?: string; apiVersion: 1 | string; engineApiVersion?: string;
}
/** What the RPC handler may use on Studio's side; `api` is the owner-bound trusted API (P2) of this plugin. */
export interface SandboxContext {
  plugin: SandboxPlugin;
  mode: 'background' | 'window' | 'slot';
  invoke(method: string, params: unknown): Promise<unknown>;
  menus: { add(menu: string, item: { id: string; label: string; run: () => void } & Record<string, unknown>): Disposable;
    override(path: string, patch: Record<string, unknown>): Disposable };
  registerWindow(window: string): Disposable;
  /** Puts a frame of this plugin into a built-in slot that allows frames (studioSurfaces.ts). */
  addSlot(slot: string, content: { id: string; order: number; height: number }): Disposable;
  hidePart(part: string): Disposable;
  /** Registers a declared JS operation whose calls run in this frame (`run` sends them there). */
  registerOp(name: string, run: (args: unknown) => Promise<unknown>): Disposable;
  storage: { get(key: string): string | null; set(key: string, value: string): void; remove(key: string): void };
  /** Sends a message into the frame. */
  post(message: Record<string, unknown>): void;
}

/** Slot frame height in CSS pixels: default and bounds (a frame cannot size itself across origins). */
export const SLOT_HEIGHT = 32, SLOT_MIN_HEIGHT = 16, SLOT_MAX_HEIGHT = 480;

const MENU_FIELDS = ['id', 'label', 'shortcut', 'separator', 'danger', 'before', 'after'] as const;
const PATCH_FIELDS = ['label', 'hidden', 'disabled'] as const;
const pick = (value: unknown, fields: readonly string[]) => {
  const out: Record<string, unknown> = {};
  if (value && typeof value === 'object') for (const f of fields) if (f in value) out[f] = (value as Record<string, unknown>)[f];
  return out;
};

/** Studio's side of one frame's RPC: checks each request and keeps the handles of what the frame added. */
export function createSandboxRpc(ctx: SandboxContext) {
  const handles = new Map<number, Disposable>();
  let next = 0;
  const keep = (d: Disposable) => { handles.set(++next, d); return next; };
  const opCalls = new Map<number, { resolve: (v: unknown) => void; reject: (e: Error) => void }>();
  let nextCall = 0;
  const runInFrame = (name: string) => (args: unknown) => new Promise<unknown>((resolve, reject) => {
    const id = ++nextCall;
    opCalls.set(id, { resolve, reject });
    ctx.post({ type: 'aiverse-plugin-op', call: id, name, args: args ?? {} });
  });
  const background = () => { if (ctx.mode !== 'background') throw new Error('Only activate(studio) may add menus, windows, slots and part changes.'); };

  async function run(op: string, args: Record<string, unknown>): Promise<unknown> {
    switch (op) {
      case 'invoke': {
        const method = String(args.method ?? '');
        if (!methodAllowed(ctx.plugin.permissions, method, args.params))
          throw new Error('Permission denied: ' + method + ' is not allowed for ' + ctx.plugin.id + '.');
        return ctx.invoke(method, args.params ?? {});
      }
      case 'menu.add': {
        background();
        const item = pick(args.item, MENU_FIELDS) as { id: string; label: string };
        const id = String(item.id);
        return keep(ctx.menus.add(String(args.menu ?? ''), { ...item, id, label: String(item.label ?? ''),
          run: () => ctx.post({ type: 'aiverse-plugin-command', id }) }));
      }
      case 'menu.override': background(); return keep(ctx.menus.override(String(args.path ?? ''), pick(args.patch, PATCH_FIELDS)));
      case 'window.register': background(); return keep(ctx.registerWindow(String(args.window ?? '')));
      case 'slot.add': {
        background();
        const slot = String(args.slot ?? '');
        if (!knownSlot(slot)?.frames) throw new Error('Sandboxed plugins cannot add to slot ' + slot + '.');
        const content = (args.content && typeof args.content === 'object' ? args.content : {}) as Record<string, unknown>;
        const height = Math.round(Number(content.height ?? SLOT_HEIGHT));
        return keep(ctx.addSlot(slot, { id: String(content.id ?? ''), order: Number.isFinite(Number(content.order)) ? Number(content.order) : 0,
          height: Number.isFinite(height) ? Math.min(SLOT_MAX_HEIGHT, Math.max(SLOT_MIN_HEIGHT, height)) : SLOT_HEIGHT }));
      }
      case 'part.hide': background(); return keep(ctx.hidePart(String(args.part ?? '')));
      case 'op.register': { background(); const name = String(args.name ?? ''); return keep(ctx.registerOp(name, runInFrame(name))); }
      case 'op.result': {
        const pendingCall = opCalls.get(Number(args.call));
        if (!pendingCall) return null;
        opCalls.delete(Number(args.call));
        if ('error' in args) pendingCall.reject(new Error(String(args.error))); else pendingCall.resolve(args.result);
        return null;
      }
      case 'dispose': { const h = handles.get(Number(args.handle)); handles.delete(Number(args.handle)); h?.dispose(); return null; }
      case 'storage.get': return ctx.storage.get(String(args.key ?? ''));
      case 'storage.set': ctx.storage.set(String(args.key ?? ''), String(args.value ?? '')); return null;
      case 'storage.remove': ctx.storage.remove(String(args.key ?? '')); return null;
      default: throw new Error('Unknown plugin request: ' + op);
    }
  }

  return {
    /** Answers one `aiverse-plugin-rpc` message from the frame. */
    async handle(message: { id?: unknown; op?: unknown; args?: unknown }) {
      const id = message.id;
      try {
        const result = await run(String(message.op ?? ''), (message.args && typeof message.args === 'object' ? message.args : {}) as Record<string, unknown>);
        ctx.post({ type: 'aiverse-plugin-reply', id, result });
      } catch (e) {
        ctx.post({ type: 'aiverse-plugin-reply', id, error: e instanceof Error ? e.message : String(e) });
      }
    },
    /** Removes everything the frame added. */
    dispose() {
      for (const h of handles.values()) h.dispose();
      handles.clear();
      for (const c of opCalls.values()) c.reject(new Error('The plugin stopped'));
      opCalls.clear();
    },
  };
}

/**
 * Creates one plugin frame, sends it the module and wires its RPC. `ready` settles when activate/mount finished.
 * `parent` receives the frame element (hidden for background frames).
 */
export function openSandboxFrame(options: {
  parent: HTMLElement; hidden: boolean; script: string; locale: string; window?: string;
  slot?: string; props?: unknown;
  context: Omit<SandboxContext, 'post'>;
}) {
  const frame = document.createElement('iframe');
  frame.setAttribute('sandbox', SANDBOX_ATTR);
  frame.title = options.context.plugin.title;
  frame.className = 'plugin-window__frame';
  if (options.hidden) { frame.hidden = true; frame.setAttribute('aria-hidden', 'true'); frame.tabIndex = -1; }
  // A frame whose color-scheme differs from the page gets an opaque (white) canvas: keep both on Studio's theme.
  const theme = () => (document.documentElement.dataset.theme === 'light' ? 'light' : 'dark');
  frame.style.colorScheme = theme();
  frame.srcdoc = FRAME_BOOTSTRAP;
  const token = (globalThis.crypto?.randomUUID?.() ?? String(Math.random()).slice(2)) + '';
  const post = (message: Record<string, unknown>) => frame.contentWindow?.postMessage({ ...message, token }, '*');
  const rpc = createSandboxRpc({ ...options.context, post });
  let settle: { resolve: () => void; reject: (e: Error) => void } | undefined;
  const ready = new Promise<void>((resolve, reject) => { settle = { resolve, reject }; });
  const listen = (event: MessageEvent) => {
    const m = event.data;
    if (event.source !== frame.contentWindow || !m || typeof m !== 'object' || m.token !== token) return;
    if (m.type === 'aiverse-plugin-rpc') void rpc.handle(m);
    else if (m.type === 'aiverse-plugin-ready') settle?.resolve();
    else if (m.type === 'aiverse-plugin-error') settle?.reject(new Error(String(m.error)));
  };
  window.addEventListener('message', listen);
  const themeWatch = typeof MutationObserver === 'undefined' ? undefined : new MutationObserver(() => {
    frame.style.colorScheme = theme();
    post({ type: 'aiverse-plugin-theme', theme: theme() });
  });
  themeWatch?.observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme'] });
  frame.addEventListener('load', () => {
    const { plugin } = options.context;
    frame.contentWindow?.postMessage({ type: 'aiverse-plugin-init', token, mode: options.context.mode, window: options.window,
      apiVersion: plugin.apiVersion, engineApiVersion: plugin.engineApiVersion,
      slot: options.slot, props: plainProps(options.props), script: options.script, locale: options.locale, theme: theme(), plugin: { id: plugin.id, version: plugin.version, title: plugin.title } }, '*');
  }, { once: true });
  options.parent.appendChild(frame);
  return {
    frame, ready,
    /** Sends new slot props to a slot frame (`studio.slot.onProps`). */
    setProps(props: unknown) { post({ type: 'aiverse-plugin-props', props: plainProps(props) }); },
    close() { window.removeEventListener('message', listen); themeWatch?.disconnect(); rpc.dispose(); frame.remove(); },
  };
}

/** Slot props as plain JSON data: functions and other non-JSON values never cross into a frame. */
export function plainProps(props: unknown): unknown {
  if (props === undefined) return null;
  try { return JSON.parse(JSON.stringify(props)); } catch { return null; }
}

/** One frame of a sandboxed plugin in a built-in slot; the module's mountSlot(slot, element, studio, props) draws it. */
export function SandboxSlot(props: { plugin: SandboxPlugin; slot: string; height: number; props: unknown; script: () => Promise<string>;
  locale: string; context: Omit<SandboxContext, 'post' | 'mode' | 'plugin'> }) {
  const host = React.useRef<HTMLDivElement>(null);
  const opened = React.useRef<ReturnType<typeof openSandboxFrame> | undefined>(undefined);
  const latest = React.useRef(props.props);
  latest.current = props.props;
  const json = JSON.stringify(plainProps(props.props));
  React.useEffect(() => {
    let live = true;
    props.script().then(script => {
      if (!live || !host.current) return;
      opened.current = openSandboxFrame({ parent: host.current, hidden: false, script, locale: props.locale, slot: props.slot,
        props: latest.current, context: { ...props.context, plugin: props.plugin, mode: 'slot' } });
      opened.current.ready.catch(e => console.warn('[' + props.plugin.id + '] slot ' + props.slot + ': ' + e.message));
    }).catch(e => console.warn('[' + props.plugin.id + ']', e));
    return () => { live = false; opened.current?.close(); opened.current = undefined; };
  }, [props.plugin.id, props.plugin.version, props.plugin.revision, props.slot, props.locale]);
  React.useEffect(() => { opened.current?.setProps(latest.current); }, [json]);
  return React.createElement('div', { ref: host, className: 'plugin-slot__sandbox', style: { height: props.height } });
}

/** A visible frame for one window of a sandboxed plugin; the module's mount(window, element, studio) draws it. */
export function SandboxWindow(props: { plugin: SandboxPlugin; window: string; script: () => Promise<string>; locale: string;
  context: Omit<SandboxContext, 'post' | 'mode' | 'plugin'> }) {
  const host = React.useRef<HTMLDivElement>(null);
  const [error, setError] = React.useState('');
  React.useEffect(() => {
    let opened: ReturnType<typeof openSandboxFrame> | undefined;
    let live = true;
    props.script().then(script => {
      if (!live || !host.current) return;
      opened = openSandboxFrame({ parent: host.current, hidden: false, script, locale: props.locale, window: props.window,
        context: { ...props.context, plugin: props.plugin, mode: 'window' } });
      opened.ready.catch(e => { if (live) setError(e.message); });
    }).catch(e => { if (live) setError(e instanceof Error ? e.message : String(e)); });
    return () => { live = false; opened?.close(); };
  }, [props.plugin.id, props.plugin.version, props.plugin.revision, props.window, props.locale]);
  return React.createElement('div', { ref: host, className: 'plugin-window__sandbox' },
    error ? React.createElement('div', { role: 'alert', className: 'plugin-window__loading' }, error) : null);
}
