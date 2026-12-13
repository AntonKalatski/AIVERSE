import test from 'node:test';
import assert from 'node:assert/strict';
import { blockers, dependents, descriptionBlocks, filterCounts, formatBytes, localText, pluginLogo, progressPercent, requirements,
  searchPlugins } from '../src/panels/pluginCatalog.ts';

const plugin = (id, extra = {}) => ({ id, title: id.replace(/-/g, ' '), summary: {}, note: {}, repository: '', kind: 'panel',
  requires: [], installed: '', active: '', latest: '1.0.0', size: 0, update: false, available: true, listed: true,
  restart: false, warning: '', enabled: false, trust: '', permissions: [], ...extra });
const all = [
  plugin('medical-sdk', { summary: { en: 'Anatomy in 3D', ru: 'Анатомия в 3D' }, installed: '1.5.3', enabled: true, kind: 'native' }),
  plugin('hospital-sdk', { requires: ['medical-sdk'], description: { en: 'Ward calls and shift handovers' }, installed: '0.2.0', enabled: false, update: true }),
  plugin('vision-sdk', { summary: { en: 'Warehouse cameras' } }),
  plugin('windows-only', { available: false }),
];

test('search matches every word in title, id, summary and description, title matches first', () => {
  assert.deepEqual(searchPlugins(all, '', 'all', 'en').map(p => p.id), ['medical-sdk', 'hospital-sdk', 'vision-sdk', 'windows-only']);
  assert.deepEqual(searchPlugins(all, 'ward', 'all', 'en').map(p => p.id), ['hospital-sdk']);
  assert.deepEqual(searchPlugins(all, 'АНАТОМИЯ', 'all', 'ru').map(p => p.id), ['medical-sdk']);
  assert.deepEqual(searchPlugins(all, 'sdk 3d', 'all', 'en').map(p => p.id), ['medical-sdk']);
  assert.deepEqual(searchPlugins(all, 'vision', 'all', 'en').map(p => p.id), ['vision-sdk']);
  // A title match beats a description match.
  const ordered = searchPlugins([plugin('a', { description: { en: 'camera tools' } }), plugin('camera')], 'camera', 'all', 'en');
  assert.deepEqual(ordered.map(p => p.id), ['camera', 'a']);
  assert.deepEqual(searchPlugins(all, 'nothing-like-this', 'all', 'en'), []);
});

test('filters and their counts', () => {
  assert.deepEqual(searchPlugins(all, '', 'installed', 'en').map(p => p.id), ['medical-sdk', 'hospital-sdk']);
  assert.deepEqual(searchPlugins(all, '', 'updates', 'en').map(p => p.id), ['hospital-sdk']);
  assert.deepEqual(searchPlugins(all, '', 'available', 'en').map(p => p.id), ['vision-sdk']);
  assert.deepEqual(filterCounts(all), { all: 4, installed: 2, updates: 1, available: 1 });
});

test('requirements and dependents', () => {
  assert.deepEqual(requirements(all[1], all), [{ id: 'medical-sdk', title: 'medical sdk', state: 'ready' }]);
  assert.deepEqual(requirements(plugin('x', { requires: ['hospital-sdk', 'gone'] }), all),
    [{ id: 'hospital-sdk', title: 'hospital sdk', state: 'disabled' }, { id: 'gone', title: 'gone', state: 'missing' }]);
  assert.deepEqual(dependents(all[0], all), [{ id: 'hospital-sdk', title: 'hospital sdk' }]);
  assert.deepEqual(dependents(all[2], all), []);
});

test('text, size, logo and progress formatting', () => {
  assert.equal(localText({ en: 'Hello', ru: 'Привет' }, 'ru'), 'Привет');
  assert.equal(localText({ en: 'Hello' }, 'ru'), 'Hello');
  assert.equal(localText({ de: 'Hallo' }, 'ru'), 'Hallo');
  assert.equal(localText(undefined, 'en'), '');
  assert.equal(formatBytes(0), '0 B');
  assert.equal(formatBytes(512), '512 B');
  assert.equal(formatBytes(2048), '2 KB');
  assert.equal(formatBytes(7965515), '7.6 MB');
  assert.equal(formatBytes(300 << 20), '300 MB');
  assert.equal(pluginLogo(plugin('a', { logo: 'L', logoDark: 'D' }), 'dark'), 'D');
  assert.equal(pluginLogo(plugin('a', { logo: 'L' }), 'dark'), 'L');
  assert.equal(pluginLogo(plugin('a', { logoDark: 'D' }), 'light'), 'D');
  assert.equal(pluginLogo(plugin('a'), 'light'), '');
  assert.equal(progressPercent(undefined), undefined);
  assert.equal(progressPercent({ active: true, phase: 'download', received: 0, total: 0 }), undefined);
  assert.equal(progressPercent({ active: true, phase: 'download', received: 1, total: 3 }), 33);
  assert.equal(progressPercent({ active: true, phase: 'download', received: 9, total: 3 }), 100);
  assert.equal(progressPercent({ active: true, phase: 'install', received: 0, total: 3 }), 100);
});

test('description paragraphs and lists', () => {
  assert.deepEqual(descriptionBlocks('First line\nsame paragraph\n\n- one\n- two\n\n\nLast'), [
    { kind: 'p', lines: ['First line same paragraph'] }, { kind: 'ul', lines: ['one', 'two'] }, { kind: 'p', lines: ['Last'] }]);
  assert.deepEqual(descriptionBlocks(''), []);
});

test('removal and disabling are blocked by installed and enabled dependents; search finds the author', () => {
  const medical = all[0];
  assert.deepEqual(blockers(medical, all), { remove: ['hospital sdk'], disable: [] });
  const enabled = all.map(p => p.id === 'hospital-sdk' ? { ...p, enabled: true } : p);
  assert.deepEqual(blockers(medical, enabled), { remove: ['hospital sdk'], disable: ['hospital sdk'] });
  assert.deepEqual(blockers(all[1], all), { remove: [], disable: [] });
  const authored = [plugin('a', { author: 'chromealex', authorName: 'AIVERSE', verified: true }), plugin('b')];
  assert.deepEqual(searchPlugins(authored, 'chromealex', 'all', 'en').map(p => p.id), ['a']);
  assert.deepEqual(searchPlugins(authored, 'aiverse', 'all', 'en').map(p => p.id), ['a']);
});
