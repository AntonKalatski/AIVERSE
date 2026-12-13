import test from 'node:test';
import assert from 'node:assert/strict';
import { sceneEntities, entityFields, fieldOps, moveOps, removeOps, mapName } from '../src/collab/mapView.ts';
import { apply, encodeOp, decodeOp, diff, parsePath, pathText, inverse, effectHolds, opSet, key, byId } from '../src/collab/doc.ts';
import { webAddressError } from '../src/collab/webAddress.ts';
import { sanitizePresenceState, utf8Prefix, CollabClient } from '../src/collab/client.ts';

const doc = () => ({ map: { name: 'Island', entities: [
  { id: 'e1', type: 'rock', owner: 0, pos: [1, 2] },
  { id: 'e2', type: 'tree', owner: 1, pos: [3, 4], name: 'Old oak', hp: 30, tall: true, note: 'x' },
  { type: 'legacy', pos: [0, 0] },
] }, grid: {} });
const run = (d, ops) => { const h = { doc: d }; for (const o of ops) apply(h, o); return h.doc; };

test('Hierarchy rows and Inspector fields come from the shared map', () => {
  assert.equal(mapName(doc()), 'Island');
  assert.deepEqual(sceneEntities(doc()).map(e => [e.id, e.name, e.kind]), [['e1', 'Rock e1', 'rock'], ['e2', 'Old oak', 'tree']]);
  const f = entityFields(doc(), 'e2');
  assert.deepEqual(f.map(x => x.key), ['name', 'type', 'x', 'z', 'owner', 'hp', 'tall', 'note']);
  assert.equal(f.find(x => x.key === 'type').editable, false);
  assert.equal(entityFields(doc(), 'nope'), null);
});

test('Inspector edits become id-addressed operations', () => {
  let d = run(doc(), fieldOps(doc(), 'e1', 'x', 7.256));
  assert.deepEqual(d.map.entities[0].pos, [7.26, 2]);
  d = run(d, fieldOps(d, 'e2', 'hp', 12));
  assert.equal(d.map.entities[1].hp, 12);
  d = run(d, fieldOps(d, 'e1', 'name', 'Granite'));
  assert.equal(d.map.entities[0].name, 'Granite');
  assert.equal(pathText(fieldOps(d, 'e2', 'tall', false)[0].path), '/map/entities/#e2/tall');
  assert.throws(() => fieldOps(d, 'e2', 'hp', 'many'), /type mismatch/);
  assert.throws(() => fieldOps(d, 'e2', 'type', 'x'), /cannot be edited/);
  assert.throws(() => fieldOps(d, 'e1', 'owner', 1.5), /whole number/);
  assert.throws(() => fieldOps(d, 'gone', 'x', 1), /removed/);
});

test('reorder and delete', () => {
  let d = run(doc(), moveOps(doc(), 'e2', 'e1', 'before'));
  assert.deepEqual(d.map.entities.map(e => e.id ?? '-'), ['e2', 'e1', '-']);
  d = run(d, removeOps(['e1']));
  assert.deepEqual(d.map.entities.map(e => e.id ?? '-'), ['e2', '-']);
});

test('document ops: paths, encode/decode, inverse, diff', () => {
  assert.equal(pathText(parsePath('/a~1b/#x~0y/~2hash')), '/a~1b/#x~0y/~2hash');
  assert.equal(parsePath('/#'), null);
  const op = opSet([...key('map', 'entities'), byId('e1'), { key: 'pos', byId: false }], [9, 9]);
  const back = decodeOp(JSON.parse(JSON.stringify(encodeOp(op))));
  assert.deepEqual(back, op);
  const d0 = doc();
  const inv = inverse(d0, op);
  const d1 = run(structuredClone(d0), [op]);
  assert.ok(effectHolds(d1, op));
  assert.deepEqual(run(d1, inv), d0);
  const target = structuredClone(d1);
  target.map.entities.reverse();
  target.map.entities = target.map.entities.filter(e => e.id);
  target.map.entities.push({ id: 'n', type: 'new' });
  target.map.name = 'Isle';
  assert.deepEqual(run(structuredClone(d1), diff(d1, target)), target);
});

test('presence keeps only known keys; names are cut on code points', () => {
  assert.deepEqual(sanitizePresenceState({ selection: ['a', '', 5], bogus: 1, panel: 'p', camera: { pos: [1, 2], target: [0, 0, 0] } }),
    { selection: ['a'], panel: 'p' });
  assert.equal(utf8Prefix('ééé', 3), 'é');
});

test('client: own change is rebased under a remote one', () => {
  const c = new CollabClient('Me');
  c.onLine(JSON.stringify({ t: 'welcome', protocol: 1, actor: 2, resume: 'r', seq: 0, acked: 0, doc: doc(), peers: [], self: { color: '#112233' } }));
  const line = c.edit(fieldOps(c.document(), 'e1', 'name', 'Mine'), 'Rename');
  assert.match(line, /"t":"change"/);
  c.onLine(JSON.stringify({ t: 'op', seq: 1, change: { actor: 1, cs: 1, base: 0, label: 'Move', ops: [{ k: 'set', p: '/map/entities/#e1/pos', v: [5, 5] }] } }));
  assert.equal(c.document().map.entities[0].name, 'Mine');
  assert.deepEqual(c.document().map.entities[0].pos, [5, 5]);
  c.onLine(JSON.stringify({ t: 'op', seq: 2, change: { actor: 2, cs: 1, base: 1, label: 'Rename', ops: [{ k: 'set', p: '/map/entities/#e1/name', v: 'Mine' }] } }));
  assert.equal(c.pendingCount(), 0);
  // The other side overwrote my rename: undo skips it.
  c.onLine(JSON.stringify({ t: 'op', seq: 3, change: { actor: 1, cs: 2, base: 2, label: 'Rename', ops: [{ k: 'set', p: '/map/entities/#e1/name', v: 'Theirs' }] } }));
  const u = c.undo();
  assert.equal(u.done, false); assert.equal(u.skipped, 1);
  assert.equal(c.document().map.entities[0].name, 'Theirs');
});

test('typed addresses for the browser', () => {
  assert.equal(webAddressError('relay+wss://r.example/abcdef0123456789', 'https:'), '');
  assert.match(webAddressError('relay+ws://r.example:47391/abcdef0123456789', 'https:'), /HTTPS/);
  assert.equal(webAddressError('ws://127.0.0.1:47390', 'https:'), '');
  assert.match(webAddressError('ftp://x', 'http:'), /Use ws/);
});
