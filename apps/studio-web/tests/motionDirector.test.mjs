import test from 'node:test';
import assert from 'node:assert/strict';
import {
  emptyDoc, lanes, keyTimes, addRootPath, addEffector, addEffectorKey, addKeyPose, addPrompt, moveItem, removeItem, pathPolyline, topDown, snap,
} from '../src/panels/motionDirectorModel.ts';
import { availableStudioPanels, panelAvailable, setPanelAvailable, gatedPanels, STUDIO_PANELS } from '../src/nestedDock.ts';

test('empty sequence has no lanes; root path adds a timed lane', () => {
  const doc = emptyDoc('walk', 'hero', 3, 30);
  assert.deepEqual(lanes(doc), []);
  const withRoot = addRootPath(doc, 4);
  const [root] = lanes(withRoot);
  assert.equal(root.kind, 'root');
  assert.deepEqual(root.items.map(i => i.start), [0, 3]);
  assert.equal(doc.root, undefined, 'edits never mutate the input');
});

test('effector keys stay sorted, frame-snapped and reuse a key on the same frame', () => {
  let doc = addEffector(emptyDoc('reach'), 'RightHand', 1.012, [0, 1, 0.4]);
  assert.equal(doc.effectors[0].id, 'rightHand');
  assert.equal(doc.effectors[0].keys[0].t, snap(1.012, 30));
  let r = addEffectorKey(doc, 0, 0.5); doc = r.doc;
  assert.equal(r.index, 0);
  r = addEffectorKey(doc, 0, 0.51);
  assert.equal(r.doc.effectors[0].keys.length, 2, 'same frame reuses the key');
  assert.deepEqual(doc.effectors[0].keys.map(k => k.t), [0.5, snap(1.012, 30)]);
  doc = addEffector(doc, 'RightHand', 0, [0, 1, 0]);
  assert.equal(doc.effectors[1].id, 'rightHand2');
});

test('moveItem keeps order and returns the new index; removeItem drops empty tracks', () => {
  let doc = addEffector(emptyDoc('m', '', 2), 'LeftFoot', 0.2, [0, 0, 0]);
  doc = addEffectorKey(doc, 0, 1).doc;
  const lane = lanes(doc).find(l => l.kind === 'effector');
  const moved = moveItem(doc, lane, 0, 1.5);
  assert.equal(moved.index, 1);
  assert.deepEqual(moved.doc.effectors[0].keys.map(k => k.t), [1, 1.5]);
  assert.equal(moveItem(doc, lane, 0, 99).doc.effectors[0].keys.at(-1).t, 2, 'clamped to duration');
  let gone = removeItem(doc, lane, 0);
  gone = removeItem(gone, lanes(gone).find(l => l.kind === 'effector'), 0);
  assert.equal(gone.effectors.length, 0);
});

test('prompts keep their length when moved; key poses and prompts show as lanes and key times', () => {
  let doc = addPrompt(emptyDoc('p', '', 4), 0.5, 'walk');
  doc = addKeyPose(doc, 2, 'Hips').doc;
  const prompt = lanes(doc).find(l => l.kind === 'prompt');
  const moved = moveItem(doc, prompt, 0, 3.5).doc.prompts[0];
  assert.equal(moved.end - moved.start, 1);
  assert.ok(moved.end <= 4);
  assert.deepEqual(keyTimes(doc), [0.5, 1.5, 2]);
});

test('path polyline passes through the control points and the top-down view fits the box', () => {
  const root = { path: [[0, 0, 0], [1, 0, 1], [2, 0, 0]], interpolation: 'catmullRom' };
  const poly = pathPolyline(root, 8);
  assert.deepEqual(poly[0], [0, 0, 0]);
  assert.deepEqual(poly[8].map(v => Math.round(v * 1e6) / 1e6), [1, 0, 1]);
  assert.deepEqual(poly.at(-1).map(v => Math.round(v * 1e6) / 1e6), [2, 0, 0]);
  const map = topDown(poly, 200, 100);
  for (const p of poly) { const [x, y] = map(p); assert.ok(x >= 0 && x <= 200 && y >= 0 && y <= 100); }
});

test('Motion Director panel is registered but hidden until the host reports its operations', () => {
  assert.ok(STUDIO_PANELS.includes('motion_director'));
  assert.ok(gatedPanels().includes('motion_director'));
  assert.equal(panelAvailable('motion_director'), false);
  assert.ok(!availableStudioPanels().includes('motion_director'));
  setPanelAvailable('motion_director', true);
  assert.ok(availableStudioPanels().includes('motion_director'));
  setPanelAvailable('motion_director', false);
  setPanelAvailable('scene', false);
  assert.equal(panelAvailable('scene'), true, 'only gated panels can be hidden');
});
