import test from 'node:test';
import assert from 'node:assert/strict';
import { createPluginRuntime, pluginApiVersions, STALE_START_MS, SAFE_MODE_KEY } from '../src/pluginRuntime.ts';
import { contributeMenuItem, applyMenuContributions } from '../src/contributions.ts';

class MemoryStorage {
  constructor() { this.map = new Map(); }
  getItem(k) { return this.map.has(k) ? this.map.get(k) : null; }
  setItem(k, v) { this.map.set(k, String(v)); }
  removeItem(k) { this.map.delete(k); }
}

/** A fake host: `modules` maps id -> module object (or a function returning one per load). */
function fakeHost({ plugins, modules, storage = new MemoryStorage(), safeMode = false, clock = { now: 1000 } }) {
  const log = [];
  const styles = new Map();
  const host = {
    list: async () => ({ safeMode, plugins: plugins() }),
    module: async id => ({ version: plugins().find(p => p.id === id).version, script: 'src:' + id, style: id === 'styled' ? '.x{}' : '' }),
    load: async (_script, plugin) => { const m = modules[plugin.id]; return typeof m === 'function' ? m() : m; },
    api: (plugin, track) => ({ plugin, track, contribute: item => { const d = contributeMenuItem(plugin.id, 'window', item); track(d); return d; } }),
    style: (id, css) => { if (css === null) styles.delete(id); else styles.set(id, css); },
    storage, now: () => clock.now,
    log: (message, error) => log.push(message + (error ? ': ' + (error.message ?? error) : '')),
  };
  return { host, log, styles, storage, clock };
}
const info = (id, version = '1.0.0', extra = {}) => ({ id, version, title: id, ready: true, reason: '', native: false, trust: 'trusted', permissions: [], ...extra });
const windowItems = () => applyMenuContributions([{ id: 'window', label: 'Window', items: () => [] }])[0].items().map(i => i.id);

test('activate, contributions, styles and disposal on disable', async () => {
  let installed = [info('outline'), info('styled')];
  const events = [];
  const modules = {
    outline: { activate(studio) { studio.contribute({ id: 'tools', label: 'Outline tools', run() {} }); events.push('on');
      return () => events.push('cleanup'); }, deactivate() { events.push('off'); } },
    styled: { activate() {} },
  };
  const { host, styles } = fakeHost({ plugins: () => installed, modules });
  const rt = createPluginRuntime(host);
  await rt.sync();
  assert.equal(rt.state('outline').state, 'running');
  assert.ok(windowItems().includes('outline:tools'));
  assert.equal(styles.get('styled'), '.x{}');
  installed = [info('styled')];  // disabled or removed in Plugin Manager
  await rt.sync();
  assert.deepEqual(events, ['on', 'off', 'cleanup']);
  assert.ok(!windowItems().includes('outline:tools'));
  assert.equal(rt.state('outline'), undefined);
  await rt.stopAll();
  assert.equal(styles.size, 0);
});

test('an update reloads the plugin; reload restarts it on request', async () => {
  let version = '1.0.0';
  let starts = 0;
  const { host } = fakeHost({ plugins: () => [info('a', version)], modules: { a: { activate() { starts++; } } } });
  const rt = createPluginRuntime(host);
  await rt.sync();
  await rt.sync();
  assert.equal(starts, 1);
  version = '1.1.0';
  await rt.sync();
  assert.equal(starts, 2);
  assert.equal(rt.state('a').version, '1.1.0');
  await rt.reload('a');
  assert.equal(starts, 3);
});

test('a failing or hanging activate is reported and leaves nothing behind', async () => {
  const modules = {
    broken: { activate(studio) { studio.contribute({ id: 'half', label: 'Half', run() {} }); throw new Error('boom'); } },
    empty: {},
  };
  const { host } = fakeHost({ plugins: () => [info('broken'), info('empty')], modules });
  const rt = createPluginRuntime(host);
  await rt.sync();
  assert.deepEqual(rt.state('broken'), { state: 'failed', version: '1.0.0', error: 'boom' });
  assert.match(rt.state('empty').error, /does not export activate/);
  assert.ok(!windowItems().includes('broken:half'));
});

test('not ready plugins stay off with the native reason; safe mode turns everything off', async () => {
  const storage = new MemoryStorage();
  let starts = 0;
  const { host } = fakeHost({ storage, plugins: () => [info('a'), info('n', '1.0.0', { ready: false, reason: 'Restart Studio to load this plugin\'s native code.' })],
    modules: { a: { activate() { starts++; } } } });
  const rt = createPluginRuntime(host);
  await rt.sync();
  assert.equal(rt.state('n').state, 'off');
  assert.match(rt.state('n').error, /Restart Studio/);
  await rt.setSafeMode(true);
  assert.equal(storage.getItem(SAFE_MODE_KEY), '1');
  assert.equal(rt.safeMode(), true);
  assert.equal(rt.state('a').state, 'off');
  await rt.setSafeMode(false);
  assert.equal(rt.state('a').state, 'running');
  assert.equal(starts, 2);
});

test('a start that never finished in an earlier page skips that version until tried again', async () => {
  const storage = new MemoryStorage();
  const clock = { now: 1000 };
  // The earlier page stamped a start and died.
  storage.setItem('aiverse.plugins.starting', JSON.stringify({ 'a@1.0.0': [1000] }));
  let starts = 0;
  const { host } = fakeHost({ storage, clock, plugins: () => [info('a')], modules: { a: { activate() { starts++; } } } });
  // A fresh stamp may belong to another window starting the same plugin right now: not a crash.
  const rt = createPluginRuntime(host);
  clock.now = 1000 + STALE_START_MS - 1;
  await rt.sync();
  assert.equal(rt.state('a').state, 'running');
  await rt.stopAll();

  storage.setItem('aiverse.plugins.starting', JSON.stringify({ 'a@1.0.0': [1000] }));
  clock.now = 1000 + STALE_START_MS + 1;
  const next = createPluginRuntime(host);
  await next.sync();
  assert.equal(next.state('a').state, 'skipped');
  await next.sync();
  assert.equal(next.state('a').state, 'skipped');
  await next.reload('a');
  assert.equal(next.state('a').state, 'running');
  assert.equal(starts, 2);
  assert.deepEqual(JSON.parse(storage.getItem('aiverse.plugins.starting')), {});
});

test('a changed revision with the same version restarts the plugin (Dev mode reload)', async () => {
  let revision = 'aaa:';
  let starts = 0;
  const { host } = fakeHost({ plugins: () => [info('dev', '1.0.0', { revision })], modules: { dev: { activate() { starts++; } } } });
  const rt = createPluginRuntime(host);
  await rt.sync();
  await rt.sync();
  assert.equal(starts, 1);
  revision = 'bbb:';
  await rt.sync();
  assert.equal(starts, 2);
  assert.equal(rt.state('dev').state, 'running');
});

test('API negotiation preserves unversioned plugins and reports the native version for opt-ins', () => {
  assert.equal(pluginApiVersions({}).apiVersion,1);
  assert.deepEqual(pluginApiVersions({engineApiVersion:'5.2'}),{apiVersion:1,engineApiVersion:'5.2'});
  assert.deepEqual(pluginApiVersions({engineApiVersion:'5.2',minApiVersion:'5.0'}),{apiVersion:'5.2',engineApiVersion:'5.2'});
  assert.throws(() => pluginApiVersions({minApiVersion:'5.0'}), /host API/);
});

test('a different API declaration at module load prevents script execution even at the same package version', async () => {
  const current = info('dev','1.0.0',{revision:'hash::5.0',minApiVersion:'5.0',engineApiVersion:'5.0'});
  let starts = 0;
  const {host} = fakeHost({plugins:() => [current], modules:{dev:{activate(){starts++;}}}});
  host.module = async () => ({version:'1.0.0',revision:'hash::',script:'stale',style:''});
  const rt=createPluginRuntime(host);
  await rt.sync();
  assert.equal(starts,0);
  assert.match(rt.state('dev').error,/changed during startup/);
  host.module = async () => ({version:'1.0.0',revision:current.revision,script:'reviewed',style:''});
  await rt.sync();
  assert.equal(starts,1);
});
