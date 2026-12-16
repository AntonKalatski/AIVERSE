import test from 'node:test';
import assert from 'node:assert/strict';
import { bones, captureLanes, captureScale, confidenceBand, frameAt, pictureTime, projector, videoRange, recordingDocument, runs, validCaptureName } from '../src/panels/videoMocapModel.ts';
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
  assert.equal(frameAt(0.51, Array.from({ length: 100 }, (_, i) => frame(i / 30))), 15);
  assert.equal(frameAt(99, Array.from({ length: 100 }, (_, i) => frame(i / 30))), 99);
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

test('trimmed and variable-rate samples align overlays and ranges to the selected source frame', () => {
  const frames = [frame(.019), { ...frame(.091), videoTime: 3.172 }, frame(.102, 0, 0), frame(.39)];
  assert.equal(frameAt(0, frames), 0);
  assert.equal(frameAt(.071, frames), 0);
  assert.equal(frameAt(.072, frames), 1);
  assert.equal(pictureTime(frames[frameAt(.08, frames)]), 3.172);
  assert.equal(pictureTime(frames[2]), .102);
  assert.equal(frameAt(.371, frames), 3);
  const lanes = captureLanes(frames, 10, { left: '0100', right: '0000' });
  assert.equal(lanes[0].items[0].start, .091 - .019);
  assert.equal(lanes[2].items[0].end, .39 - .019);
});

test('video range preserves explicit zero, accepts an open end and rejects invalid frame counts', () => {
  assert.deepEqual(videoRange('', '', '1', ''), { start: 0, stride: 1, maxFrames: 0 });
  assert.deepEqual(videoRange('0', '0', '3', '4'), { start: 0, end: 0, stride: 3, maxFrames: 4 });
  for (const args of [['2', '1', '1', ''], ['-1', '', '1', ''], ['0', '', '0', ''], ['0', '', '1', '1.5']])
    assert.throws(() => videoRange(...args));
});

test('trimmed MOV at stride two reaches the third picture even when fps and duration round down', () => {
  const frames = [[.019, .1], [.08567, .166666], [.15233, .233333]].map(([t, videoTime]) => ({ ...frame(t), videoTime }));
  assert.ok(.13333 * 15.00004 < 2, 'the previous range could not land on frame index 2');
  const scale = captureScale(frames);
  assert.equal(scale.max, 2);
  assert.equal(scale.duration, .15233 - .019);
  for (const i of [0, 1, 2, 1, 0, scale.max]) {
    const time = scale.timeAt(i);
    assert.equal(frameAt(time, frames), i);
    assert.equal(scale.positionAt(time), i / 2);
    assert.equal(pictureTime(frames[frameAt(time, frames)]), frames[i].videoTime);
  }
  assert.equal(scale.timeAt(scale.max).toFixed(2), '0.13');
  assert.equal(pictureTime(frames[frameAt(scale.duration, frames)]), .233333);
});

test('each step and lane position uses the saved samples across short and long intervals', () => {
  const frames = [.01, .0100005, .15, .16, 1.1].map(t => frame(t));
  const scale = captureScale(frames);
  frames.forEach(({ t }, i) => {
    assert.equal(scale.timeAt(i), t - frames[0].t);
    assert.equal(frameAt(scale.timeAt(i), frames), i);
    assert.equal(scale.positionAt(scale.timeAt(i)), i / scale.max);
  });
  assert.equal(scale.timeAt(1.7), scale.timeAt(2));
  assert.equal(scale.timeAt(-1), 0);
  assert.equal(scale.timeAt(10), scale.duration);
  const mid = (scale.timeAt(3) + scale.duration) / 2;
  assert.equal(frameAt(mid, frames), 3);
  assert.ok(Math.abs(scale.positionAt(mid) - .875) < 1e-12);
  const lane = captureLanes(frames, 29.97, { left: '00110', right: '00000' })[0];
  assert.equal(scale.positionAt(lane.items[0].start), .5);
  assert.equal(scale.positionAt(lane.items[0].end), 1);
});

test('single-pose and empty takes have no extra step', () => {
  for (const frames of [[], [frame(2.45)]]) {
    const scale = captureScale(frames);
    assert.equal(scale.max, 0);
    assert.equal(scale.duration, 0);
    assert.equal(scale.timeAt(1), 0);
    assert.equal(scale.positionAt(0), 0);
  }
});
