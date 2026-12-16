import { mockInvoke } from './mock';
import type { StudioMethod, StudioParams, StudioResult } from './types';

interface NativeRequest { id: number; method: string; params: unknown }
interface NativeReply { id?: number; result?: unknown; error?: string; event?: string; payload?: unknown }
type NativeHandler = { postMessage: (message: NativeRequest) => void };
declare global {
  interface Window {
    __aiverseLinux?: NativeHandler;
    webkit?: { messageHandlers?: { aiverse?: NativeHandler } };
    __aiverseReceive?: (message: NativeReply) => void;
  }
}

const pending = new Map<number, {
  resolve: (value: unknown) => void;
  reject: (reason: Error) => void;
  timer: ReturnType<typeof setTimeout> | null;
}>();
const listeners = new Set<(event: string, payload: unknown) => void>();
// Floating panel windows share the native bridge, and asynchronous replies
// reach every window, so each window draws request ids from its own range.
// A fresh range per WebView load also isolates outstanding replies after redocking or reloading.
const requestRange = window.crypto?.getRandomValues(new Uint32Array(1))[0] ??
  Math.floor(Math.random() * 0x100000000);
// Native dialog replies also round-trip IDs through the engine's Q48.16 JSON reader.
let nextId = (requestRange % 0x4000000) * 0x100000 + 1;

window.__aiverseReceive = (message: NativeReply) => {
  if (message && typeof message.event === 'string') {
    if (STICKY.has(message.event)) sticky.set(message.event, { payload: message.payload, at: Date.now() });
    listeners.forEach(listener => listener(message.event!, message.payload));
    return;
  }
  if (!message || typeof message.id !== 'number') return;
  const call = pending.get(message.id);
  if (!call) return;
  if (call.timer !== null) clearTimeout(call.timer);
  pending.delete(message.id);
  if (typeof message.error === 'string') call.reject(new Error(message.error));
  else call.resolve(message.result);
};

const nativeHandler = () => window.__aiverseLinux ?? window.webkit?.messageHandlers?.aiverse;
export const nativeConnected = (): boolean => !!nativeHandler();
/** Native window chrome actions (no reply): drag the window from the title bar, zoom on double-click. */
export function nativeWindowAction(action: 'studio.windowDrag' | 'studio.windowZoom' | 'studio.windowMinimize' | 'studio.windowClose'): void {
  const native = nativeHandler();
  try { native?.postMessage({ id: 0, method: action, params: {} }); }
  catch { /* not in the native host */ }
}
/** Start an edge resize. The button must still be down; the host runs the system size loop. */
export function nativeWindowResize(edge: 'left' | 'right' | 'top' | 'bottom' | 'top-left' | 'top-right' | 'bottom-left' | 'bottom-right'): void {
  const native = nativeHandler();
  try { native?.postMessage({ id: 0, method: 'studio.windowResize', params: { edge } }); }
  catch { /* not in the native host */ }
}
/** Events the host may send while React is still mounting (the startup project opens on didFinishNavigation):
 *  a listener added within a few seconds still gets the latest one. */
const STICKY = new Set(['project.splash', 'project.loading', 'spectrafx.packageStaged']);
const sticky = new Map<string, { payload: unknown; at: number }>();
export function onNativeEvent(listener: (event: string, payload: unknown) => void): () => void {
  listeners.add(listener);
  const now = Date.now();
  for (const [event, last] of sticky) if (now - last.at < 4000) queueMicrotask(() => { if (listeners.has(listener)) listener(event, last.payload); });
  return () => listeners.delete(listener);
}
// Only the physical Scene FIFO is deadline-bound. Programmatic viewport
// commands and long-running Studio RPC retain their existing contract.
const SCENE_INPUT_RPC_TIMEOUT_MS = 1500;
const SCENE_PHYSICAL_KINDS = new Set(['sceneCaptureAcquire','sceneCaptureHeartbeat','scenePointer','sceneKey','cameraDevice','cameraPhysical']);
// Modeling panels each call their own ops; ops that can add models or packs announce it so panels that list them
// (the package catalog) refresh. Previews, picks and listing ops stay quiet, so a refresh cannot loop or flood.
export const MODELING_CHANGED_EVENT = 'studio:modeling-changed';
const MODELING_SET_OPS = new Set(['modeling_create', 'modeling_duplicate', 'modeling_script', 'modeling_generate',
  'modeling_variants', 'modeling_fracture', 'modeling_reference', 'modeling_graph_import', 'modeling_graph_publish',
  'modeling_volume_texture_import', 'modeling_pack_save', 'modeling_pack_export']);
export async function invoke<M extends StudioMethod>(method: M, params: StudioParams[M]): Promise<StudioResult[M]> {
  const result = await invokeNative(method, params);
  if (method === 'studio.op') {
    const name = (params as { op?: unknown }).op;
    if (typeof name === 'string' && MODELING_SET_OPS.has(name))
      window.dispatchEvent(new CustomEvent(MODELING_CHANGED_EVENT, { detail: name }));
  }
  return result;
}
async function invokeNative<M extends StudioMethod>(method: M, params: StudioParams[M]): Promise<StudioResult[M]> {
  const native = nativeHandler();
  if (!native) return mockInvoke(method, params);
  return new Promise<StudioResult[M]>((resolve, reject) => {
    const id = nextId++;
    // Interactive native sheets wait for a person, including dirty-document prompts.
    const interactive = ['studio.projectMigrationApply','studio.openProject','studio.openMap','studio.newMap','studio.saveAs','studio.save','studio.assetImportPreview','studio.spectraPackageChoose','studio.wizardArt','studio.wizardCreate','studio.markupHistory'].includes(method);
    const physical = method === 'studio.viewportInput' &&
      SCENE_PHYSICAL_KINDS.has((params as StudioParams['studio.viewportInput']).kind);
    // Expire only input admission. Deleting the pending entry also makes a
    // late reply harmless. A timeout does not prove native work did not run.
    const timer = physical ? setTimeout(() => {
      if(!pending.delete(id))return;
      reject(new Error('Scene input RPC timed out'));
    }, SCENE_INPUT_RPC_TIMEOUT_MS) : interactive ? null : setTimeout(() => {
      try { native.postMessage({ id: 0, method: 'studio.webDiagnostic', params: { message: `slow native reply (>30 s): ${method}` } }); }
      catch { /* diagnostics only */ }
    }, 30000);
    pending.set(id, { resolve: resolve as (value: unknown) => void, reject, timer });
    try { native.postMessage({ id, method, params }); }
    catch (error) { if (timer !== null) clearTimeout(timer); pending.delete(id); reject(error); }
  });
}
