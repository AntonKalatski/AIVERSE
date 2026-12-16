import test from 'node:test';
import assert from 'node:assert/strict';
import { methodAllowed, knownPermission } from '../src/pluginPermissions.ts';
import { createSandboxRpc, openSandboxFrame, plainProps } from '../src/pluginSandbox.ts';

test('permissions: methods by permission, ops by name or prefix, everything else refused', () => {
  assert.ok(methodAllowed(['project.read'], 'studio.snapshot', {}));
  assert.ok(!methodAllowed(['project.read'], 'studio.setProperty', {}));
  assert.ok(methodAllowed(['project.write'], 'studio.setProperty', {}));
  assert.ok(!methodAllowed(['project.read', 'project.write'], 'studio.pluginManager', {}));
  assert.ok(!methodAllowed(['project.read'], 'studio.save', {}));
  assert.ok(methodAllowed(['ops:outline_*'], 'studio.op', { op: 'outline_count' }));
  assert.ok(!methodAllowed(['ops:outline_*'], 'studio.op', { op: 'terrain_raise' }));
  assert.ok(methodAllowed(['ops:outline_count'], 'studio.op', { op: 'outline_count' }));
  assert.ok(!methodAllowed(['ops:outline_count'], 'studio.op', { op: 'outline_count_all' }));
  assert.ok(!methodAllowed(['ops:outline_*'], 'studio.op', { op: '../x' }));
  assert.ok(!methodAllowed(['ops:outline_*'], 'studio.op', null));
  assert.ok(!methodAllowed([], 'studio.snapshot', {}));
  assert.ok(knownPermission('project.read') && knownPermission('ops:a_*') && !knownPermission('fs.write') && !knownPermission('ops:*'));
});

function fixture(mode = 'background', permissions = ['project.read']) {
  const posted = [], calls = [], added = [], disposed = [], store = new Map();
  const disposable = name => ({ dispose: () => disposed.push(name) });
  const rpc = createSandboxRpc({
    plugin: { id: 'outline', version: '1.0.0', title: 'Outline', permissions }, mode,
    invoke: async (method, params) => { calls.push([method, params]); return { ok: method }; },
    menus: { add: (menu, item) => { added.push([menu, item]); return disposable('menu:' + item.id); },
      override: (path, patch) => { added.push([path, patch]); return disposable('override:' + path); } },
    registerWindow: window => { added.push(['window', window]); return disposable('window:' + window); },
    addSlot: (slot, content) => { added.push(['slot', slot, content]); return disposable('slot:' + slot); },
    hidePart: part => { added.push(['part', part]); return disposable('part:' + part); },
    registerOp: (name, run) => { added.push(['op', name, run]); return disposable('op:' + name); },
    storage: { get: k => store.get(k) ?? null, set: (k, v) => store.set(k, v), remove: k => store.delete(k) },
    post: m => posted.push(m),
  });
  return { rpc, posted, calls, added, disposed, store };
}

test('rpc: allowed invoke reaches the bridge, refused one never does', async () => {
  const f = fixture();
  await f.rpc.handle({ id: 1, op: 'invoke', args: { method: 'studio.snapshot', params: {} } });
  await f.rpc.handle({ id: 2, op: 'invoke', args: { method: 'studio.entityDelete', params: { id: 'e1' } } });
  await f.rpc.handle({ id: 3, op: 'nope', args: {} });
  assert.deepEqual(f.calls, [['studio.snapshot', {}]]);
  assert.deepEqual(f.posted[0], { type: 'aiverse-plugin-reply', id: 1, result: { ok: 'studio.snapshot' } });
  assert.match(f.posted[1].error, /Permission denied: studio.entityDelete/);
  assert.match(f.posted[2].error, /Unknown plugin request/);
});

test('rpc: menus run back in the frame, only plain fields pass, handles dispose', async () => {
  const f = fixture();
  await f.rpc.handle({ id: 1, op: 'menu.add', args: { menu: 'window', item: { id: 'count', label: 'Count', onSelect: 'x', run: 'y' } } });
  const [menu, item] = f.added[0];
  assert.equal(menu, 'window');
  assert.deepEqual(Object.keys(item).sort(), ['id', 'label', 'run']);
  item.run();
  assert.deepEqual(f.posted.at(-1), { type: 'aiverse-plugin-command', id: 'count' });
  await f.rpc.handle({ id: 2, op: 'menu.override', args: { path: 'edit/dup', patch: { hidden: true, onSelect: 1 } } });
  assert.deepEqual(f.added[1], ['edit/dup', { hidden: true }]);
  await f.rpc.handle({ id: 3, op: 'window.register', args: { window: 'main' } });
  const handle = f.posted[0].result;
  await f.rpc.handle({ id: 4, op: 'dispose', args: { handle } });
  assert.deepEqual(f.disposed, ['menu:count']);
  f.rpc.dispose();
  assert.deepEqual(f.disposed.sort(), ['menu:count', 'override:edit/dup', 'window:main']);
});

test('rpc: a window frame may read and call but not add menus; storage is per plugin', async () => {
  const f = fixture('window');
  await f.rpc.handle({ id: 1, op: 'menu.add', args: { menu: 'window', item: { id: 'x', label: 'X' } } });
  assert.match(f.posted[0].error, /Only activate/);
  await f.rpc.handle({ id: 2, op: 'storage.set', args: { key: 'k', value: 5 } });
  await f.rpc.handle({ id: 3, op: 'storage.get', args: { key: 'k' } });
  assert.equal(f.posted[2].result, '5');
});

test('rpc: slots only where frames are allowed, height bounded; parts hide; slot frames add nothing', async () => {
  const f = fixture();
  await f.rpc.handle({ id: 1, op: 'slot.add', args: { slot: 'inspector.sections', content: { id: 'stats', order: 2, height: 9999, render: 'x' } } });
  await f.rpc.handle({ id: 2, op: 'slot.add', args: { slot: 'hierarchy.row', content: { id: 'badge' } } });
  await f.rpc.handle({ id: 3, op: 'slot.add', args: { slot: 'my.slot', content: { id: 'x' } } });
  await f.rpc.handle({ id: 4, op: 'slot.add', args: { slot: 'statusbar.right', content: { id: 'tiny', height: 1 } } });
  await f.rpc.handle({ id: 5, op: 'part.hide', args: { part: 'inspector.addComponent' } });
  assert.deepEqual(f.added, [
    ['slot', 'inspector.sections', { id: 'stats', order: 2, height: 480 }],
    ['slot', 'statusbar.right', { id: 'tiny', order: 0, height: 16 }],
    ['part', 'inspector.addComponent'],
  ]);
  assert.match(f.posted[1].error, /cannot add to slot hierarchy.row/);
  assert.match(f.posted[2].error, /cannot add to slot my.slot/);
  const s = fixture('slot');
  await s.rpc.handle({ id: 1, op: 'slot.add', args: { slot: 'inspector.sections', content: { id: 'x' } } });
  await s.rpc.handle({ id: 2, op: 'part.hide', args: { part: 'statusbar' } });
  await s.rpc.handle({ id: 3, op: 'invoke', args: { method: 'studio.inspect', params: {} } });
  assert.match(s.posted[0].error, /Only activate/);
  assert.match(s.posted[1].error, /Only activate/);
  assert.deepEqual(s.calls, [['studio.inspect', {}]]);
});

test('slot props cross into frames as plain JSON only', () => {
  assert.deepEqual(plainProps({ entityId: 'e1', components: ['Transform'], run: () => 1, nested: { at: undefined } }),
    { entityId: 'e1', components: ['Transform'], nested: {} });
  assert.equal(plainProps(undefined), null);
  const loop = {}; loop.self = loop;
  assert.equal(plainProps(loop), null);
});

test('rpc: JS operations register from activate and run in the frame', async () => {
  const f = fixture();
  await f.rpc.handle({ id: 1, op: 'op.register', args: { name: 'outline_count' } });
  const [, name, run] = f.added[0];
  assert.equal(name, 'outline_count');
  const pending = run({ depth: 2 });
  const sent = f.posted.at(-1);
  assert.equal(sent.type, 'aiverse-plugin-op');
  assert.deepEqual([sent.name, sent.args], ['outline_count', { depth: 2 }]);
  await f.rpc.handle({ id: 2, op: 'op.result', args: { call: sent.call, result: { count: 7 } } });
  assert.deepEqual(await pending, { count: 7 });
  const failing = run({});
  await f.rpc.handle({ id: 3, op: 'op.result', args: { call: f.posted.at(-1).call, error: 'no project' } });
  await assert.rejects(failing, /no project/);
  const orphan = run({});
  f.rpc.dispose();
  await assert.rejects(orphan, /stopped/);
  assert.ok(f.disposed.includes('op:outline_count'));
  const w = fixture('window');
  await w.rpc.handle({ id: 1, op: 'op.register', args: { name: 'outline_count' } });
  assert.match(w.posted[0].error, /Only activate/);
});

test('sandbox initialization transports the negotiated API without granting permissions', () => {
  const oldDocument=globalThis.document, oldWindow=globalThis.window;
  try {
    globalThis.window={addEventListener(){},removeEventListener(){}};
    for (const apiVersion of [1,'5.2']) {
      let init, load;
      const frame={style:{},setAttribute(){},addEventListener(_type,fn){load=fn;},remove(){},
        contentWindow:{postMessage(message){init=message;}}};
      globalThis.document={documentElement:{dataset:{}},createElement(){return frame;}};
      const opened=openSandboxFrame({parent:{appendChild(){load();}},hidden:true,script:'',locale:'en',
        context:{mode:'background',plugin:{id:'demo',version:'1.0.0',title:'Demo',permissions:['project.read'],
          apiVersion,engineApiVersion:'5.2'}}});
      assert.equal(init.apiVersion,apiVersion);
      assert.equal(init.engineApiVersion,'5.2');
      assert.deepEqual(init.plugin,{id:'demo',version:'1.0.0',title:'Demo'});
      opened.close();
    }
  } finally {
    if (oldWindow===undefined) delete globalThis.window; else globalThis.window=oldWindow;
    if (oldDocument===undefined) delete globalThis.document; else globalThis.document=oldDocument;
  }
});
