import test from 'node:test';
import assert from 'node:assert/strict';
import { parseUiAutomation, pickOption, sameName, isModelDropdown } from '../src/uiAutomation.ts';

test('editor_ui payloads are validated before any DOM work', () => {
  assert.deepEqual(parseUiAutomation({ request: 3, panel: 'modeling', view: 'Workbench', model: 'robot' }),
    { request: 3, panel: 'modeling', view: 'Workbench', model: 'robot' });
  assert.deepEqual(parseUiAutomation({ request: 4, choose: [{ label: 'Licence', value: 'CC0-1.0' }, { label: 'Pack', value: '' }] }),
    { request: 4, choose: [{ label: 'Licence', value: 'CC0-1.0' }, { label: 'Pack', value: '' }] });
  for (const bad of [null, 'x', {}, { request: 0 }, { request: 1.5 }, { request: 1, panel: '' }, { request: 1, view: 7 },
    { request: 1, choose: {} }, { request: 1, choose: [{ label: '', value: 'a' }] }, { request: 1, choose: [{ label: 'a' }] },
    { request: 1, model: 'x'.repeat(201) }, { request: 1, choose: Array.from({ length: 17 }, () => ({ label: 'a', value: 'b' })) }])
    assert.equal(parseUiAutomation(bad), null, JSON.stringify(bad));
});

test('names match the way a person reads them', () => {
  assert.ok(sameName('  Model   asset ', 'model asset'));
  assert.ok(!sameName('Model', 'Model asset'));
  assert.ok(isModelDropdown('Model') && isModelDropdown('Model asset') && !isModelDropdown('Model pack'));
});

test('an option is chosen by value first, then by visible text', () => {
  const options = [{ value: '', label: 'Choose model' }, { value: 'robot', label: 'Robot (v2)' }, { value: 'Robot (v2)', label: 'Other' }];
  assert.equal(pickOption(options, 'robot'), 'robot');
  assert.equal(pickOption(options, 'Robot (v2)'), 'Robot (v2)');
  assert.equal(pickOption(options, 'choose MODEL'), '');
  assert.equal(pickOption(options, 'missing'), null);
});
