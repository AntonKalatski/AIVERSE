import test from 'node:test';
import assert from 'node:assert/strict';
import { MARKUP_RELEASE_RISKS, canEnableMarkupRelease, markupReleaseNotes } from '../src/panels/buildMarkupLogic.ts';
import { protectionNotes, protectionSettings } from '../src/panels/buildProtectionLogic.ts';

test('MARKUP in Release names its risks: live edits, the bridge, no protection', () => {
  const text = MARKUP_RELEASE_RISKS.join(' ');
  assert.match(text, /LivePatch/);
  assert.match(text, /Agent Bridge/);
  assert.match(text, /protection/);
  assert.match(text, /Never publish/);
});

test('MARKUP in Release and protection exclude each other', () => {
  assert.equal(canEnableMarkupRelease(true), false);
  assert.equal(canEnableMarkupRelease(false), true);
  assert.equal(markupReleaseNotes(true, true, 'Release').length, 1);
  assert.deepEqual(markupReleaseNotes(true, false, 'Release'), []);
  assert.deepEqual(markupReleaseNotes(false, true, 'Release'), []);
  assert.match(markupReleaseNotes(true, false, 'Debug')[0], /Debug builds always have MARKUP/);
  const basic = protectionSettings({encryptAssets: true});
  assert.ok(protectionNotes(basic, 'android', 'Release', true).some(n => /MARKUP in Release is on/.test(n)));
  assert.ok(!protectionNotes(basic, 'android', 'Release', false).some(n => /MARKUP/.test(n)));
  assert.deepEqual(protectionNotes(protectionSettings({}), 'android', 'Release', true), []);
});
