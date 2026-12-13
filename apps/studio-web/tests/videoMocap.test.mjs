import test from 'node:test';
import assert from 'node:assert/strict';
import { bones, captureLanes, confidenceBand, frameAt, projector, recordingDocument, runs, validCaptureName } from '../src/panels/videoMocapModel.ts';
import { availableStudioPanels, gatedPanels, panelAvailable, setPanelAvailable, STUDIO_PANELS } from '../src/nestedDock.ts';

const frame = (t, y = 0.9, c = 1) => ({ t, p: Array.from({ length: 26 * 3 }, (_, i) => (i % 3 === 1 ? y + i * 0.001 : (i % 3 === 0 ? (i % 7) * 0.05 : 0))), c: Array(26).fill(c) });

test('planted-flag strings become timeline ranges in seconds', () => {
  assert.deepEqual(runs('0011100011', 10, 'planted').map(r => [r.start, r.end]), [[0.2, 0.5], [0.8, 1.0]]);
  assert.deepEqual(runs('', 30, 'x'), []);
});

test('lanes: feet from the engine, frames without a person and with few joints', () => {
  const frames = [frame(0), frame(1 / 30, 0.9, 0), { ...frame(2 / 30), c: [...Array(5).fill(1), ...Array(21).fill(0)] }];
  const lanes = captureLanes(frames, 30, { left: '110', right: '011' });
  assert.deepEqual(lanes.map(l => l.id), ['contact:left', 'contact:right', 'missing', 'weak']);
  assert.equal(lanes[2].items.length, 1);
  assert.equal(lanes[2].items[0].start, 1 / 30);
  assert.equal(lanes[3].items[0].start, 2 / 30);
  assert.equal(captureLanes(frames, 30).length, 2, 'no contact lanes without contacts (2D capture)');
});

test('image captures map back onto the picture (Y up -> rows down); world fits the frames', () => {
  const map = projector({ space: 'image', image: [640, 480] }, [], 320, 240);
  assert.deepEqual(map(0, 480), [0, 0]);
  assert.deepEqual(map(640, 0), [320, 240]);
  const frames = [frame(0), frame(0.1, 1.2)];
  for (const f of frames) for (let j = 0; j < 26; ++j) {
    const world = projector({ space: 'world' }, frames, 200, 200, f);
    const [x, y] = world(f.p[j * 3], f.p[j * 3 + 1]);
    assert.ok(x >= 0 && x <= 200 && y >= 0 && y <= 200);
  }
});

test('skeleton bones, frame lookup, confidence bands, names', () => {
  assert.deepEqual(bones([-1, 0, 1, 0]), [[1, 0], [2, 1], [3, 0]]);
  assert.equal(frameAt(0.51, 30, 100), 15);
  assert.equal(frameAt(99, 30, 100), 99);
  assert.deepEqual([0.9, 0.5, 0.1, 0].map(confidenceBand), ['hi', 'mid', 'lo', 'none']);
  assert.ok(validCaptureName('take_1-a') && !validCaptureName('../x') && !validCaptureName(''));
});

test('webcam recordings become raw-set image documents for mocap_import', () => {
  const doc = recordingDocument('coco17', 8, 320, 240, [{ t: 0, landmarks: [[10, 20, 0.9]] }, { t: 0.125, landmarks: [] }]);
  assert.equal(doc.format, 'landmarks');
  assert.equal(doc.space, 'image');
  assert.deepEqual(doc.image, [320, 240]);
  assert.deepEqual(doc.frames[0].points, [[10, 20, 0, 0.9]]);
  assert.deepEqual(doc.frames[1].points, []);
});

test('video mocap panel is hidden until the host reports its operations', () => {
  assert.ok(STUDIO_PANELS.includes('video_mocap'));
  assert.ok(gatedPanels().includes('video_mocap'));
  assert.equal(panelAvailable('video_mocap'), false);
  setPanelAvailable('video_mocap', true);
  assert.ok(availableStudioPanels().includes('video_mocap'));
  setPanelAvailable('video_mocap', false);
});

test('world view follows a subject that crosses several metres', () => {
  const walker = x0 => ({ t: 0, p: Array.from({ length: 78 }, (_, i) => (i % 3 === 0 ? x0 + (i % 2) * 0.3 : i % 3 === 1 ? (i / 78) * 1.7 : 0)), c: Array(26).fill(1) });
  const frames = [walker(0), walker(8)];
  const far = projector({ space: 'world' }, frames, 200, 200, frames[1]);
  const [x] = far(8.15, 0.85);
  assert.ok(Math.abs(x - 100) < 20, 'the current frame stays centred: ' + x);
});
