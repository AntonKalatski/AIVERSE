import type { Disposable } from './contributions.ts';

/**
 * JS operations of UI plugins (P5). A plugin declares them in plugin.json (`contributes.ops`, names under its own
 * prefix) and registers a handler while it runs. Studio lists them for MCP; an agent call reaches every Studio page
 * as a `plugin.op` event, the first page that claims the ticket runs the handler and replies. Calls of `studio.op`
 * from Studio pages for one of these names run here directly.
 */
export type PluginOpHandler = (args: Record<string, unknown>) => unknown;
interface Entry { owner: string; run: PluginOpHandler }
const handlers = new Map<string, Entry>();
/** Shorter than the native 60 s deadline, so the page answers before the agent link gives up. */
export const PLUGIN_OP_TIMEOUT_MS = 55_000;

/** Registers the handler of a declared operation. Refuses names the plugin did not declare or that another has. */
export function registerPluginOp(owner: string, declared: readonly string[], name: string, run: PluginOpHandler): Disposable {
  if (typeof run !== 'function') throw new Error('An operation handler must be a function');
  if (!declared.includes(name)) throw new Error('Declare ' + name + ' in plugin.json contributes.ops first');
  const current = handlers.get(name);
  if (current) throw new Error('Operation already registered: ' + name);
  const entry = { owner, run };
  handlers.set(name, entry);
  let live = true;
  return { dispose() { if (live && handlers.get(name) === entry) { live = false; handlers.delete(name); } } };
}
export function pluginOpOwner(name: unknown): string | undefined {
  return typeof name === 'string' ? handlers.get(name)?.owner : undefined;
}

/** Runs a registered operation: its result, or an error when it throws, rejects or takes too long. */
export async function runPluginOp(name: string, args: unknown, timeoutMs = PLUGIN_OP_TIMEOUT_MS): Promise<unknown> {
  const entry = handlers.get(name);
  if (!entry) throw new Error(name + ' is not running in this Studio window');
  const plain = args && typeof args === 'object' && !Array.isArray(args) ? args as Record<string, unknown> : {};
  let timer: ReturnType<typeof setTimeout> | undefined;
  try {
    return await Promise.race([
      Promise.resolve().then(() => entry.run(plain)),
      new Promise((_, reject) => { timer = setTimeout(() => reject(new Error(name + ' did not finish in time')), timeoutMs); }),
    ]);
  } finally { if (timer) clearTimeout(timer); }
}

export interface PluginOpBridge {
  claim(ticket: string): Promise<boolean>;
  reply(ticket: string, outcome: { result?: unknown; error?: string }): Promise<unknown>;
}
/** The page's answer to a native `plugin.op` event: claim the ticket if this page runs the plugin, run, reply. */
export async function answerPluginOp(payload: unknown, bridge: PluginOpBridge): Promise<'skipped' | 'lost' | 'done'> {
  const call = payload && typeof payload === 'object' ? payload as Record<string, unknown> : {};
  const ticket = String(call.ticket ?? ''), name = String(call.op ?? '');
  if (!ticket || pluginOpOwner(name) === undefined || pluginOpOwner(name) !== call.plugin) return 'skipped';
  if (!await bridge.claim(ticket)) return 'lost';
  try {
    const result = await runPluginOp(name, call.args);
    await bridge.reply(ticket, { result: result === undefined ? null : JSON.parse(JSON.stringify(result)) });
  } catch (e) {
    await bridge.reply(ticket, { error: e instanceof Error ? e.message : String(e) });
  }
  return 'done';
}
