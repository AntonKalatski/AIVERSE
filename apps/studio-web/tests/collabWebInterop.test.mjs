// Browser participant against the real native host (docs/collab.md, C10). Needs the native helper
// aiverse_collab_web_host; set AIVERSE_COLLAB_WEB_HOST to its path (CTest collab_web_interop does), otherwise
// the native part is skipped and only the self-contained checks run.
import test from 'node:test';
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { createInterface } from 'node:readline';
import { aeadSeal } from '../src/collab/xchacha.ts';
import { CollabClient } from '../src/collab/client.ts';
import { ParticipantLink, parseInvite, dialTarget, lineFrames, LineReader } from '../src/collab/link.ts';
import { key, byId, opSet, opInsert, opRemove } from '../src/collab/doc.ts';

const HOST = process.env.AIVERSE_COLLAB_WEB_HOST;
const hex = b => Buffer.from(b).toString('hex');
const sleep = ms => new Promise(r => setTimeout(r, ms));
async function until(fn, ms = 10000) {
  const end = Date.now() + ms;
  while (Date.now() < end) { if (await fn()) return true; await sleep(10); }
  return false;
}

function startHost(args = []) {
  const p = spawn(HOST, args, { stdio: ['pipe', 'pipe', 'inherit'] });
  const lines = [];
  const waiters = [];
  createInterface({ input: p.stdout }).on('line', l => { const w = waiters.shift(); if (w) w(l); else lines.push(l); });
  const next = () => new Promise(r => { const l = lines.shift(); if (l !== undefined) r(l); else waiters.push(r); });
  const ask = async cmd => { p.stdin.write(cmd + '\n'); return next(); };
  return { p, next, ask, stop: () => { p.stdin.write('quit\n'); p.stdin.end(); } };
}
const json = (line, prefix) => JSON.parse(line.slice(prefix.length + 1));

test('frames: lines split over 1 MiB and reassemble; a wrong key is refused', () => {
  const k = new Uint8Array(32).fill(7);
  const line = 'x'.repeat((1 << 20) + 5);
  const frames = lineFrames(k, 'collab1|c2h|abc', line);
  assert.equal(frames.length, 2);
  const r = new LineReader();
  assert.deepEqual(r.feed(k, 'collab1|c2h|abc', frames[0]), []);
  assert.equal(r.feed(k, 'collab1|c2h|abc', frames[1])[0].length, line.length);
  assert.equal(new LineReader().feed(new Uint8Array(32).fill(8), 'collab1|c2h|abc', frames[0]), null);
  assert.equal(new LineReader().feed(k, 'collab1|h2c|abc', frames[0]), null);   // other direction
});

test('addresses: direct, relay and TLS relay for HTTPS pages', () => {
  assert.deepEqual(dialTarget('ws://10.0.0.2:47390'), { url: 'ws://10.0.0.2:47390', room: '' });
  assert.deepEqual(dialTarget('relay+ws://relay.example:47391/abcdef0123456789'), { url: 'ws://relay.example:47391', room: 'abcdef0123456789' });
  assert.deepEqual(dialTarget('relay+wss://relay.example/collab/abcdef0123456789'), { url: 'wss://relay.example/collab', room: 'abcdef0123456789' });
  assert.equal(dialTarget('relay+ws://relay.example/short'), null);
  assert.equal(dialTarget('http://x'), null);
  assert.equal(parseInvite('aiverse-collab:1:ws://h:1#' + '00'.repeat(32)), null);
  assert.equal(parseInvite('aiverse-collab:1:ws://h:1#' + 'ab'.repeat(32)).address, 'ws://h:1');
});

test('crypto matches native Monocypher', { skip: !HOST && 'AIVERSE_COLLAB_WEB_HOST not set' }, async () => {
  const h = startHost();
  await h.next();   // invite
  for (const [n, adLen] of [[0, 0], [1, 3], [15, 16], [16, 17], [17, 0], [63, 5], [64, 64], [65, 1], [1000, 33], [70000, 12]]) {
    const k = Uint8Array.from({ length: 32 }, (_, i) => (i * 7 + n) & 255);
    const nonce = Uint8Array.from({ length: 24 }, (_, i) => (i * 13 + adLen) & 255);
    const ad = Uint8Array.from({ length: adLen }, (_, i) => (i * 3) & 255);
    const plain = Uint8Array.from({ length: n }, (_, i) => (i * 31 + 1) & 255);
    const native = await h.ask(`seal ${hex(k)} ${hex(nonce)} ${adLen ? hex(ad) : '-'} ${n ? hex(plain) : '-'}`);
    assert.equal(native, 'sealed ' + hex(aeadSeal(k, nonce, ad, plain)), `n=${n} ad=${adLen}`);
  }
  h.stop();
});

for (const mode of ['direct', 'relay']) {
  test(`browser participant joins a native session (${mode})`, { skip: !HOST && 'AIVERSE_COLLAB_WEB_HOST not set' }, async () => {
    const h = startHost(mode === 'relay' ? ['--relay'] : []);
    const inviteLine = await h.next();
    assert.match(inviteLine, /^invite aiverse-collab:1:/);
    const invite = parseInvite(inviteLine.slice(7));
    const client = new CollabClient('Bo (web)');
    const link = new ParticipantLink(client, invite);
    link.start();
    assert.ok(await until(() => link.state === 'joined'), 'joined: ' + link.error);
    assert.equal(client.document().map.entities[1].name, 'Old oak');
    assert.equal([...client.peers.values()][0].name, 'Anna');

    // Browser edit reaches the host and the native participant.
    link.send(client.edit([opSet([...key('map', 'entities'), byId('e1'), { key: 'pos', byId: false }], [5.5, 6])], 'Move rock'));
    assert.ok(await until(async () => json(await h.ask('doc'), 'doc').map.entities[0].pos[0] === 5.5));
    assert.ok(await until(async () => json(await h.ask('nativedoc'), 'nativedoc').map.entities[0].pos[0] === 5.5));

    // Native edit of another field of the same entity merges in the browser.
    await h.ask(`native Rename ${JSON.stringify([{ k: 'set', p: '/map/entities/#e1/name', v: 'Granite' }])}`);
    assert.ok(await until(() => client.document().map.entities[0].name === 'Granite'));
    assert.equal(client.document().map.entities[0].pos[0], 5.5);

    // Insert / remove by id; undo restores only the browser's own step.
    link.send(client.edit([opInsert(key('map', 'entities'), { id: 'w1', type: 'well', owner: 0, pos: [9, 9] }, 'e2')], 'Add well'));
    link.send(client.edit([opRemove(key('map', 'entities'), 'e2')], 'Remove oak'));
    assert.ok(await until(async () => { const d = json(await h.ask('doc'), 'doc'); return d.map.entities.map(e => e.id).join() === 'e1,w1'; }));
    link.send(client.undo().line);
    assert.ok(await until(async () => { const d = json(await h.ask('doc'), 'doc'); return d.map.entities.map(e => e.id).join() === 'e1,e2,w1'; }));
    assert.equal(json(await h.ask('doc'), 'doc').map.entities[0].name, 'Granite');

    // Presence reaches the host with the selection.
    link.send(client.setPresence({ selection: ['w1'], panel: 'hierarchy', bogus: 1 }));
    assert.ok(await until(async () => {
      const peers = json(await h.ask('peers'), 'peers');
      const me = peers.find(p => p.name === 'Bo (web)');
      return me && me.state.selection?.[0] === 'w1' && !('bogus' in me.state);
    }));

    // All three replicas converge.
    assert.ok(await until(async () => {
      const host = json(await h.ask('doc'), 'doc'), nat = json(await h.ask('nativedoc'), 'nativedoc');
      return JSON.stringify(host) === JSON.stringify(nat) && client.pendingCount() === 0 &&
        JSON.stringify(client.document()) === JSON.stringify(host);
    }));
    link.stop();
    h.stop();
  });
}

test('a wrong invite key never joins', { skip: !HOST && 'AIVERSE_COLLAB_WEB_HOST not set' }, async () => {
  const h = startHost();
  const invite = parseInvite((await h.next()).slice(7));
  invite.key = invite.key.map(b => b ^ 1);
  const client = new CollabClient('Mallory');
  const link = new ParticipantLink(client, invite);
  link.start();
  assert.ok(await until(() => link.reconnects > 0, 5000));
  assert.equal(client.everJoined, false);
  assert.match(link.error, /invite key/);
  link.stop();
  assert.equal(json(await h.ask('peers'), 'peers').length, 1);
  h.stop();
});

test('browser Studio (mock routing) joins and edits the shared map', { skip: !HOST && 'AIVERSE_COLLAB_WEB_HOST not set' }, async () => {
  const { WebCollabSession } = await import('../src/collab/webSession.ts');
  const { webCollabInvoke } = await import('../src/collab/webCollabMock.ts');
  const events = [];
  const s = new WebCollabSession(e => events.push(e));
  const h = startHost();
  const invite = (await h.next()).slice(7);
  assert.equal(webCollabInvoke('studio.snapshot', {}, s), undefined);   // not in a session: DEMO scene
  assert.equal(webCollabInvoke('studio.collabJoin', { invite, name: 'Web' }, s).active, true);
  assert.ok(await until(() => webCollabInvoke('studio.collabStatus', {}, s).link === 'joined'));
  let snap = webCollabInvoke('studio.snapshot', {}, s);
  assert.equal(snap.scene.name, 'Interop');
  assert.deepEqual(snap.scene.entities.map(e => e.id), ['e1', 'e2']);
  snap = webCollabInvoke('studio.select', { id: 'e2' }, s);
  assert.equal(snap.inspector.name, 'Old oak');
  webCollabInvoke('studio.setProperty', { entityId: 'e2', key: 'x', value: 8 }, s);
  assert.ok(await until(async () => json(await h.ask('doc'), 'doc').map.entities[1].pos[0] === 8));
  assert.ok(await until(async () => json(await h.ask('peers'), 'peers').some(p => p.name === 'Web' && p.state.selection?.[0] === 'e2')));
  await h.ask(`native Remove ${JSON.stringify([{ k: 'remove', p: '/map/entities', id: 'e1' }])}`);
  assert.ok(await until(() => webCollabInvoke('studio.snapshot', {}, s).scene.entities.length === 1));
  assert.ok(events.includes('document.changed') && events.includes('collab.changed'));
  webCollabInvoke('studio.undo', {}, s);
  assert.ok(await until(async () => json(await h.ask('doc'), 'doc').map.entities[0].pos[0] === 3));
  assert.throws(() => webCollabInvoke('studio.collabHost', {}, s), /cannot host/);
  assert.equal(webCollabInvoke('studio.collabLeave', {}, s).active, false);
  h.stop();
});
