import test from 'node:test';
import assert from 'node:assert/strict';
import { MODES, modeChanges, protectionDiff, protectionMode, protectionNotes, protectionSettings, validKeyServer } from '../src/panels/buildProtectionLogic.ts';

test('protection defaults match the build tool: off, strip on, offline key, offline start allowed', () => {
  assert.deepEqual(protectionSettings(undefined), {encryptAssets:false,stripSymbols:true,keySource:'derived',keyServer:'',offlineAfterActivation:true,antiDebug:false,obfuscateCode:true});
  assert.equal(protectionMode(protectionSettings(null)), 'off');
  assert.equal(protectionSettings({keySource:'bogus'}).keySource, 'derived');
});

test('mode selector maps to game.json fields and back, keeping the other settings', () => {
  const base = protectionSettings({stripSymbols:false,antiDebug:true,keyServer:'https://k.example/a'});
  for (const mode of ['off','basic','strengthened']) {
    const next = {...base, ...modeChanges(mode)};
    assert.equal(protectionMode(next), mode);
    assert.equal(next.stripSymbols, false);
    assert.equal(next.antiDebug, true);
    assert.equal(next.keyServer, 'https://k.example/a');
  }
  assert.ok(MODES.basic.does && MODES.basic.outcome && MODES.basic.cost);
  assert.ok(MODES.strengthened.cost.includes('CORS'));
});

test('key server rule mirrors validKeyServerUrl', () => {
  for (const ok of ['https://keys.example.com/activate','https://k.example:8443','http://localhost','http://localhost:8790/activate','http://127.0.0.1:8790'])
    assert.ok(validKeyServer(ok), ok);
  for (const bad of ['','http://example.com/a','https://','https:///x','http://localhost.evil.com','ftp://x','https://a b','https://a"b','https://ключи.рф'])
    assert.ok(!validKeyServer(bad), bad);
});

test('notes warn about Debug, the Web key server CORS and a missing server', () => {
  const strengthened = protectionSettings({encryptAssets:true,keySource:'server'});
  const notes = protectionNotes(strengthened,'web','Debug');
  assert.equal(notes.length, 3);
  assert.ok(notes.some(n => n.includes('CORS')));
  assert.deepEqual(protectionNotes({...strengthened,keyServer:'https://k.example'},'android','Release'), []);
  assert.deepEqual(protectionNotes(protectionSettings({}),'web','Debug'), []);
});

test('only changed fields are sent', () => {
  const saved = protectionSettings({});
  assert.deepEqual(protectionDiff(saved, saved), {});
  assert.deepEqual(protectionDiff(saved, {...saved, ...modeChanges('strengthened'), keyServer:'https://k.example'}),
    {encryptAssets:true,keySource:'server',keyServer:'https://k.example'});
});
