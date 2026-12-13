import test from 'node:test';
import assert from 'node:assert/strict';
import {
  emptyDoc, lanes, keyTimes, addRootPath, addEffector, addEffectorKey, addKeyPose, addPrompt, moveItem, removeItem, pathPolyline, topDown, snap,
  parseProviderParams, setProviderParam, planeView, overlayHandles, pickHandle, moveHandle,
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

test('provider parameters: JSON object only, empty clears; single params set and drop', () => {
  assert.deepEqual(parseProviderParams(' '), { ok: true, value: undefined });
  assert.deepEqual(parseProviderParams('{"speed": 1.5}'), { ok: true, value: { speed: 1.5 } });
  assert.equal(parseProviderParams('[1]').ok, false);
  assert.equal(parseProviderParams('{"speed":').ok, false);
  const doc = emptyDoc('walk', 'hero');
  const withModel = setProviderParam(doc, 'model', 'neural/walk.onnx');
  assert.deepEqual(withModel.providerParams, { model: 'neural/walk.onnx' });
  assert.equal(doc.providerParams, undefined, 'edits never mutate the input');
  assert.equal(setProviderParam(withModel, 'model', '').providerParams, undefined, 'last param removed drops the object');
});

test('overlay gizmos: plane views invert, handles pick and move only the view axes', () => {
  let doc = addRootPath(emptyDoc('walk', 'hero', 3, 30), 4);
  doc = addEffector(doc, 'RightHand', 1, [1, 1.2, 2]);
  doc = { ...doc, effectors: [...doc.effectors, { id: 'local', role: 'Head', space: 'root', keys: [{ t: 1, position: [0, 1.6, 0] }] }] };
  const handles = overlayHandles(doc);
  assert.equal(handles.filter(h => h.handle.kind === 'path').length, doc.root.path.length);
  assert.equal(handles.filter(h => h.handle.kind === 'target').length, 1, 'root-space targets are not dragged in world views');
  const pts = handles.map(h => h.position);
  for (const view of ['top', 'side']) {
    const v = planeView(pts, 260, 200, view);
    const [x, y] = v.project([1, 1.2, 2]);
    const back = v.inverse(x, y);
    assert.ok(Math.abs(back[0] - 1) < 1e-9 && Math.abs(back[1] - (view === 'top' ? 2 : 1.2)) < 1e-9, view + ' inverse');
    assert.deepEqual(pickHandle(doc, v.project, x + 2, y - 2), { kind: 'target', track: 0, key: 0 });
    assert.equal(pickHandle(doc, v.project, -100, -100), null);
  }
  const top = moveHandle(doc, { kind: 'target', track: 0, key: 0 }, 'top', [1.5004, -0.25]);
  assert.deepEqual(top.effectors[0].keys[0].position, [1.5, 1.2, -0.25], 'top view keeps the height');
  const side = moveHandle(doc, { kind: 'target', track: 0, key: 0 }, 'side', [0.5, -1]);
  assert.deepEqual(side.effectors[0].keys[0].position, [0.5, 0, 2], 'side view keeps depth and clamps to the ground');
  const path = moveHandle(doc, { kind: 'path', index: 1 }, 'top', [3, 3]);
  assert.deepEqual([path.root.path[1][0], path.root.path[1][2]], [3, 3]);
  assert.deepEqual(doc.effectors[0].keys[0].position, [1, 1.2, 2], 'edits never mutate the input');
});
