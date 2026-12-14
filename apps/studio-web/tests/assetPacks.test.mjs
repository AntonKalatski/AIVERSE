import test from 'node:test';
import assert from 'node:assert/strict';
import { copyResultLine, countsLine, groupPackItems, isPackCategory, packAction, packTitle, projectMaps,
  PACK_TYPE_LABELS } from '../src/panels/assetPacks.ts';

const items = [
  { pack: 'cast', type: 'looks', id: 'b', title: 'Bea', path: 'content/packs/cast/looks/b.json' },
  { pack: 'cast', type: 'looks', id: 'a', title: 'Ann', 'title-ru': 'Яна', path: 'content/packs/cast/looks/a.json' },
  { pack: 'nature', type: 'scenes', id: 'glade', title: 'Glade', path: 'content/packs/nature/scenes/glade/map.json' },
  { pack: 'nature', type: 'models', id: 'oak', title: 'Oak', path: 'x' },
];

test('pack categories and the action of every type', () => {
  assert.equal(isPackCategory('characters'), true);
  assert.equal(isPackCategory('scenes'), true);
  assert.equal(isPackCategory('models'), false);
  assert.equal(isPackCategory(undefined), false);
  assert.deepEqual(['looks', 'characters', 'wardrobe', 'scenes', 'environments', 'prefabs', 'models', 'materials'].map(packAction),
    ['copy', 'copy', 'copy', 'scene', 'apply', 'rules', 'none', 'none']);
});

test('items are grouped by type, scenes first, sorted by localized title', () => {
  const en = groupPackItems(items, 'en');
  assert.deepEqual(en.map(g => g.type), ['scenes', 'looks', 'models']);
  assert.deepEqual(en[1].items.map(i => i.id), ['a', 'b']);
  const ru = groupPackItems(items, 'ru', 'cast');
  assert.deepEqual(ru.map(g => g.type), ['looks']);
  assert.deepEqual(ru[0].items.map(i => packTitle(i, 'ru')), ['Яна', 'Bea']);
  assert.equal(packTitle({ id: 'x' }, 'en'), 'x');
});

test('contents line and copy results', () => {
  assert.equal(countsLine({ looks: 12, scenes: 3, characters: 0 }, t => PACK_TYPE_LABELS[t]), 'Scenes: 3 · Looks: 12');
  assert.equal(countsLine(undefined, t => t), '');
  assert.equal(copyResultLine({ type: 'scenes', path: 'maps/glade.json', prefabs: ['oak'] }), 'maps/glade.json + oak');
  assert.equal(copyResultLine({ type: 'looks', path: 'human-looks/ann_2.json' }), 'human-looks/ann_2.json');
  assert.equal(copyResultLine({ type: 'environments', map: 'maps/a.json', keys: ['preset', 'sunDir'] }), 'maps/a.json: preset, sunDir');
  assert.equal(copyResultLine({ type: 'prefabs', rules: 'rules.json', added: [] }), 'rules.json: —');
});

test('project maps for applying an environment', () => {
  assert.deepEqual(projectMaps({ maps: [{ file: 'maps/a.json', title: 'A' }, { title: 'broken' }, { file: 'maps/b.json' }] }),
    [{ file: 'maps/a.json', title: 'A' }, { file: 'maps/b.json', title: 'maps/b.json' }]);
  assert.deepEqual(projectMaps(undefined), []);
});
