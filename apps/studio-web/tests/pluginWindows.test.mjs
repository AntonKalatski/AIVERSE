import test from 'node:test';
import assert from 'node:assert/strict';
import {
  STUDIO_PANEL_TITLES, STUDIO_PANEL_HOME, defaultDockTree, dockStacks, isPluginPanel, isStudioPanel,
  normalizeDockTree, pluginPanels, registerPluginPanels, reopenTab, panelStack
} from '../src/nestedDock.ts';
import { isLocaleRequest, localeMessage, pickText, tr } from '../src/locale.ts';

test('plugin window ids are strict', () => {
  assert.ok(isPluginPanel('plugin:vision-sdk/main'));
  assert.ok(isPluginPanel('plugin:hospital-sdk/ward_view'));
  for (const bad of ['plugin:', 'plugin:Vision/main', 'plugin:vision-sdk', 'plugin:../x/main', 'plugin:vision-sdk/main/x', 'scene'])
    assert.equal(isPluginPanel(bad), false, bad);
  assert.ok(isStudioPanel('scene') && isStudioPanel('plugin:vision-sdk/main') && !isStudioPanel('nope'));
});

test('installed plugin windows register titles and open in the center dock', () => {
  registerPluginPanels([{ panel: 'plugin:vision-sdk/main', title: 'Vision SDK' }, { panel: 'bad', title: 'x' }]);
  assert.deepEqual(pluginPanels(), ['plugin:vision-sdk/main']);
  assert.equal(STUDIO_PANEL_TITLES['plugin:vision-sdk/main'], 'Vision SDK');
  assert.equal(STUDIO_PANEL_HOME['plugin:vision-sdk/main'], 'dock-center');
  const tree = reopenTab(defaultDockTree(), 'plugin:vision-sdk/main');
  assert.equal(panelStack(tree, 'plugin:vision-sdk/main'), 'dock-center');
  // Unregistered plugin windows keep a readable title and survive layout restore.
  assert.equal(STUDIO_PANEL_TITLES['plugin:removed-sdk/main'], 'removed-sdk');
  const restored = normalizeDockTree(JSON.parse(JSON.stringify(tree)));
  assert.ok(dockStacks(restored).some(s => s.tabs.includes('plugin:vision-sdk/main')));
  const hostile = JSON.parse(JSON.stringify(tree).replace('plugin:vision-sdk/main', 'plugin:../../etc/main'));
  assert.ok(!dockStacks(normalizeDockTree(hostile)).some(s => s.tabs.some(t => t.includes('..'))));
});

test('locale protocol messages and catalog texts', () => {
  assert.deepEqual(localeMessage('ru'), { type: 'aiverse:locale', locale: 'ru' });
  assert.ok(isLocaleRequest({ type: 'aiverse:get-locale' }));
  assert.ok(!isLocaleRequest('aiverse:get-locale') && !isLocaleRequest(null) && !isLocaleRequest({ type: 'other' }));
  assert.equal(pickText({ en: 'Hello', ru: 'Привет' }, 'ru'), 'Привет');
  assert.equal(pickText({ en: 'Hello' }, 'ru'), 'Hello');
  assert.equal(pickText(undefined, 'en', '—'), '—');
  assert.equal(tr('ru', 'Plugin Manager'), 'Менеджер плагинов');
  assert.equal(tr('en', 'Plugin Manager'), 'Plugin Manager');
  assert.equal(tr('ru', 'Untranslated label'), 'Untranslated label');
});
