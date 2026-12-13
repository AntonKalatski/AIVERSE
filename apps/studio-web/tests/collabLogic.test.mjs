import test from 'node:test';
import assert from 'node:assert/strict';
import { relayError, ago, historyRow, recoveryText, filesSummary, peerLeases, parseInvite, maskInvite, safeColor, initials, linkState, onlinePeers, peerActivity, selectionIndex, changeAuthor, recentChanges, canFollow } from '../src/panels/collabLogic.ts';

const KEY = 'ab'.repeat(32);
const status = {active:true, hosting:true, link:'joined', actor:1, invite:`aiverse-collab:1:192.168.1.5:47390#${KEY}`,
  recent:[{seq:3,actor:2,label:'Move tree'},{seq:5,actor:1,by:'Claude',label:'Agent · entity_create'},{seq:4,actor:1,label:'Paint'}],
  peers:[
    {actor:1,name:'Me',color:'#000000',kind:'human',online:true,state:{}},
    {actor:2,name:'Anna Petrova',color:'#ff6b5b',kind:'human',online:true,state:{selection:['entity:@tree_1','entity:@rock_1'],camera:{pos:[1,2,3],target:[0,0,0]}}},
    {actor:3,name:'Claude',color:'bad',kind:'agent',online:true,state:{selection:['entity:@tree_1'],agent:{name:'Claude',status:'Placing trees'}}},
    {actor:4,name:'Gone',color:'#123456',kind:'human',online:false,state:{selection:['entity:@x']}}]};

test('invite validation accepts the host format and rejects damaged invites', () => {
  assert.deepEqual(parseInvite(` aiverse-collab:1:10.0.0.2:47390#${KEY}\n`), {ok:true, address:'10.0.0.2:47390'});
  assert.deepEqual(parseInvite(`aiverse-collab:1:[::1]:5#${KEY}`), {ok:true, address:'[::1]:5'});
  assert.equal(parseInvite('').ok, false);
  assert.match(parseInvite('https://example.com').error, /not an AIVERSE/);
  assert.match(parseInvite(`aiverse-collab:1:#${KEY}`).error, /no address/);
  assert.match(parseInvite(`aiverse-collab:1:host#${KEY.slice(2)}`).error, /damaged/);
  assert.match(parseInvite(`aiverse-collab:1:ho st#${KEY}`).error, /not valid/);
});

test('the displayed invite hides the key', () => {
  const masked = maskInvite(status.invite);
  assert.ok(!masked.includes(KEY.slice(0, 8)) && masked.startsWith('aiverse-collab:1:192.168.1.5:47390#'));
});

test('colours, initials and link labels', () => {
  assert.equal(safeColor('#AbCdEf'), '#AbCdEf');
  assert.equal(safeColor('red', 1), '#ff6b5b');
  assert.equal(safeColor(undefined, 13), '#ff6b5b');
  assert.equal(initials('Anna Petrova'), 'AP');
  assert.equal(initials('claude'), 'CL');
  assert.equal(initials('  '), '?');
  assert.deepEqual(linkState(null), {tone:'neutral', label:'Not in a session'});
  assert.equal(linkState(status).label, 'Hosting · 2 other participants');
  assert.equal(linkState({...status, hosting:false, peers:[status.peers[1]]}).label, 'Joined · 1 other participant');
  assert.equal(linkState({...status, link:'connecting'}).tone, 'warning');
  assert.equal(linkState({...status, link:'offline'}).tone, 'danger');
});

test('peers exclude self and offline; activity prefers agent status', () => {
  assert.deepEqual(onlinePeers(status).map(p => p.actor), [2, 3]);
  assert.deepEqual(onlinePeers({active:false, peers:status.peers}), []);
  assert.equal(peerActivity(status.peers[2]), 'Placing trees');
  assert.equal(peerActivity(status.peers[1]), '2 objects selected');
  assert.equal(peerActivity({...status.peers[1], state:{camera:{pos:[0,0,1],target:[0,0,0]}}}), 'Looking around');
  assert.equal(peerActivity({...status.peers[1], state:{}}), 'Idle');
  assert.equal(canFollow(status.peers[1]), true);
  assert.equal(canFollow(status.peers[2]), false);
});

test('selection index groups participants per object for Hierarchy dots', () => {
  const index = selectionIndex(status);
  assert.deepEqual(index.get('entity:@tree_1').map(m => m.actor), [2, 3]);
  assert.equal(index.get('entity:@tree_1')[1].color, safeColor('bad', 3));
  assert.deepEqual(index.get('entity:@rock_1').map(m => m.name), ['Anna Petrova']);
  assert.equal(index.has('entity:@x'), false);
  assert.equal(selectionIndex(null).size, 0);
});

test('changes are newest first with authors, agents named on behalf of their person', () => {
  const changes = recentChanges(status);
  assert.deepEqual(changes.map(c => c.seq), [5, 4, 3]);
  assert.equal(changeAuthor(changes[0], status).name, 'Claude (agent)');
  assert.equal(changeAuthor(changes[1], status).name, 'You');
  assert.equal(changeAuthor(changes[2], status).name, 'Anna Petrova');
  assert.equal(changeAuthor({seq:9, actor:2, by:'Bot', label:''}, status).name, 'Bot (agent of Anna Petrova)');
  assert.equal(changeAuthor({seq:9, actor:7, label:''}, status).name, 'Participant 7');
  assert.equal(recentChanges(status, 1).length, 1);
});

test('leases and file summary', () => {
  assert.equal(peerLeases({...status.peers[1], state:{lease:['content/models/ship.glb','content/tex/a.png','content/tex/b.png','content/x.wav']}}),
    'Editing ship.glb, a.png, b.png and 1 more');
  assert.equal(peerLeases(status.peers[1]), '');
  assert.equal(filesSummary({...status, files:{shared:12, written:3, backedUp:0}}), '12 JSON documents under content/ shared, 3 updated from others');
  assert.equal(filesSummary({...status, files:{shared:1, written:0, backedUp:0}}), '1 JSON document under content/ shared');
  assert.equal(filesSummary({active:false}), '');
});

test('crash recovery prompt and history rows', () => {
  const now = 1_000_000_000;
  assert.equal(recoveryText({active:false, recovery:{map:'maps/level.json', changes:12, lastMs:now - 5*60*1000}}, now),
    'A session on maps/level.json stopped without leaving (12 changes, last 5 min ago).');
  assert.equal(recoveryText({active:false, recovery:{map:'m', changes:1, lastMs:now - 10}}, now), 'A session on m stopped without leaving (1 change, last just now).');
  assert.match(recoveryText({active:false, recovery:{error:'damaged'}}), /cannot be restored: damaged/);
  assert.equal(recoveryText({active:true, recovery:{map:'m'}}), '');
  assert.equal(recoveryText({active:false}), '');
  assert.equal(ago(now - 3*3600*1000, now), '3 h ago');
  assert.equal(ago(undefined, now), 'at an unknown time');
  assert.equal(historyRow({seq:1, actor:2, name:'Anna', label:'Move tree'}), 'Anna · Move tree');
  assert.equal(historyRow({seq:2, actor:2, name:'Anna', by:'Claude', label:''}), 'Claude (agent of Anna) · Edit');
});

test('relay address check', () => {
  assert.equal(relayError(''), '');
  assert.equal(relayError('relay.example.org:47391'), '');
  assert.equal(relayError('ws://relay.example.org/'), '');
  assert.equal(relayError('[::1]:9'), '');
  assert.match(relayError('wss://relay.example.org'), /without TLS/);
  assert.match(relayError('relay.example.org/room'), /host:port/);
  assert.match(relayError('user@relay'), /host:port/);
  assert.match(relayError('http://x'), /host:port/);
});
