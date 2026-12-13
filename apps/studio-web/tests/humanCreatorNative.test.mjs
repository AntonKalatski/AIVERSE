// Native side of the Human Creator facade (docs/vivid.md § Layers and the Human Creator facade). The windows live in
// the catalog plugin AIVERSE-SDK-HumanCreator; Studio keeps the typed studio.human* methods (src/types.ts) and their
// native handlers. The plugin repository checks its windows against these same files at its pinned revision.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';

const web = fileURLToPath(new URL('..', import.meta.url));
const native = join(web, '..', 'studio-native');

test('every typed studio.human* method has a native handler', () => {
  const types = readFileSync(join(web, 'src', 'types.ts'), 'utf8');
  const union = types.match(/export type StudioMethod = ([^;]+);/)[1];
  const methods = [...union.matchAll(/'(studio\.human\w+)'/g)].map(m => m[1]);
  assert.ok(methods.length > 30, `expected the Human Creator methods, got ${methods.length}`);
  const facade = readFileSync(join(native, 'StudioHumanCreator.cpp'), 'utf8');
  const host = readFileSync(join(native, 'StudioHost.cpp'), 'utf8');
  const handled = m => facade.includes(`"${m}"`) || host.includes(`"${m}"`) ||
    (m.startsWith('studio.humanCreator') && facade.includes('"studio.humanCreator"'));
  assert.deepEqual(methods.filter(m => !handled(m)), []);
});

test('the native session routes studio.human* to the facade only', () => {
  const session = readFileSync(join(native, 'StudioSession.cpp'), 'utf8');
  assert.ok(session.includes('dispatchHuman(method,params,reply)'));
  assert.deepEqual([...session.matchAll(/"(studio\.human\w+)"/g)].map(m => m[1]), []);
  assert.ok(!/#include "engine\/character\/vivid\//.test(session));
  assert.ok(!/#include "engine\/character\/vivid\//.test(readFileSync(join(native, 'StudioSession.h'), 'utf8')));
});

test('Studio ships no Human Creator window code', () => {
  const renderer = readFileSync(join(web, 'src', 'panels', 'StudioPanelRenderer.tsx'), 'utf8');
  assert.ok(!/HumanCreatorPanel|HumanAppearancePanel/.test(renderer));
  const dock = readFileSync(join(web, 'src', 'nestedDock.ts'), 'utf8');
  assert.ok(dock.includes("'plugin:human-creator/creator'"));
});
