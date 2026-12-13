// AIVERSE XR stage X9a: packs mock XRFrames with engine/platform/web/webxr.js and checks the layout; with
// --write it refreshes tests/xr/fixtures/webxr_frames.json, which the C++ decoder test (xr_webxr_protocol) reads.
// Usage: node tests/xr/webxr_pack.mjs [--write]
import { createRequire } from 'node:module';
import { writeFileSync, readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
const require = createRequire(import.meta.url);
const here = path.dirname(fileURLToPath(import.meta.url));
const wx = require(path.join(here, '../../engine/platform/web/webxr.js'));
const assert = (c, m) => { if (!c) { console.error('webxr pack failed: ' + m); process.exit(1); } };

const pose = (x, y, z, q = [0, 0, 0, 1], extra = {}) => ({ transform: { position: { x, y, z }, orientation: { x: q[0], y: q[1], z: q[2], w: q[3] } }, ...extra });
const ref = {};
function makeHand(baseX) {
  const spaces = new Map(wx.JOINT_NAMES.map((n, i) => [n, { joint: n, i }]));
  return { get: (n) => spaces.get(n), baseX };
}
function makeFrame(session, poses, extra = {}) {
  return {
    session, predictedDisplayTime: extra.time ?? 1000,
    getViewerPose: () => poses.viewer,
    getPose: (space) => poses.spaces.get(space) ?? null,
    getJointPose: (space) => {
      // Joint i of a hand at baseX: a straight hand along −Z, 2 cm per joint, radius 8 mm.
      const hand = poses.hands.find((h) => h.get(space.joint) === space);
      return hand ? pose(hand.baseX, 1.2, -0.3 - space.i * 0.02, [0, 0, 0, 1], { radius: 0.008 }) : null;
    },
    ...extra,
  };
}

// --- VR frame: right controller (xr-standard), left tracked hand, a gaze source ---
const listeners = {};
const right = { handedness: 'right', targetRayMode: 'tracked-pointer', gripSpace: { g: 'R' }, targetRaySpace: { a: 'R' },
  gamepad: { mapping: 'xr-standard', buttons: [{ value: 0.7, pressed: false, touched: true }, { value: 1, pressed: true, touched: true },
    { value: 0, pressed: false, touched: false }, { value: 0, pressed: true, touched: true }, { value: 1, pressed: true, touched: true }],
    axes: [0, 0, 0.5, -0.8] } };
const leftHand = makeHand(-0.2);
const left = { handedness: 'left', targetRayMode: 'tracked-pointer', gripSpace: { g: 'L' }, targetRaySpace: { a: 'L' }, hand: leftHand };
const gaze = { handedness: 'none', targetRayMode: 'gaze', targetRaySpace: { a: 'G' } };
const vrSession = { environmentBlendMode: 'opaque', inputSources: [right, left, gaze], addEventListener: (t, f) => { listeners[t] = f; } };
const vrState = wx.createState(vrSession);
listeners.selectstart({ inputSource: gaze });
const vrSpaces = new Map([[right.gripSpace, pose(0.2, 1.1, -0.3)], [right.targetRaySpace, pose(0.2, 1.1, -0.35, [0, 0.38268343, 0, 0.92387953])],
  [left.gripSpace, pose(-0.2, 1.2, -0.3)], [left.targetRaySpace, pose(-0.2, 1.2, -0.3)], [gaze.targetRaySpace, pose(0, 1.6, 0)]]);
const vrFrame = makeFrame(vrSession, { viewer: pose(0, 1.6, 0), spaces: vrSpaces, hands: [leftHand] }, { time: 1000 });
const vrOut = new Float32Array(wx.frameSize(vrFrame));
const vrLen = wx.pack(vrFrame, ref, vrState, vrOut);
assert(vrLen === wx.HEADER + 3 * wx.SOURCE, 'vr length ' + vrLen);
assert(vrOut[0] === wx.MAGIC && vrOut[3] === 1 && vrOut[12] === 3, 'vr header');
const r0 = wx.HEADER;
assert(vrOut[r0] === 2 && vrOut[r0 + 1] === 1 && vrOut[r0 + 2] === (1 | 2 | 4), 'right source flags ' + vrOut[r0 + 2]);
const l0 = wx.HEADER + wx.SOURCE;
assert(vrOut[l0] === 1 && vrOut[l0 + 2] === (1 | 2 | 8), 'left hand flags ' + vrOut[l0 + 2]);
const g0 = wx.HEADER + 2 * wx.SOURCE;
assert(vrOut[g0] === 0 && vrOut[g0 + 1] === 0 && (vrOut[g0 + 2] & 16), 'gaze selecting');

// --- AR frame (phone): a screen tap, a floor and a wall, light estimate ---
const tap = { handedness: 'none', targetRayMode: 'screen', targetRaySpace: { a: 'T' } };
const floor = { orientation: 'horizontal', planeSpace: { p: 'F' }, polygon: [{ x: -1, y: 0, z: -1 }, { x: 1, y: 0, z: -1 }, { x: 1, y: 0, z: 1 }, { x: -1, y: 0, z: 1 }] };
const wall = { orientation: 'vertical', planeSpace: { p: 'W' }, polygon: [{ x: -0.5, y: 0, z: 0.5 }, { x: 0.5, y: 0, z: 0.5 }, { x: 0.5, y: 0, z: -0.5 }, { x: -0.5, y: 0, z: -0.5 }] };
const arListeners = {};
const arSession = { environmentBlendMode: 'alpha-blend', inputSources: [tap], addEventListener: (t, f) => { arListeners[t] = f; } };
const arState = wx.createState(arSession);
arListeners.selectstart({ inputSource: tap });
const arSpaces = new Map([[tap.targetRaySpace, pose(0, 1.4, 0, [-0.38268343, 0, 0, 0.92387953])],
  [floor.planeSpace, pose(0, 0, -1)], [wall.planeSpace, pose(0, 1, -3, [0.70710678, 0, 0, 0.70710678])]]);
const arFrame = makeFrame(arSession, { viewer: pose(0, 1.4, 0), spaces: arSpaces, hands: [] }, { time: 5000, detectedPlanes: new Set([floor, wall]) });
const light = { primaryLightIntensity: { x: 2, y: 1.8, z: 1.6 }, primaryLightDirection: { x: 0, y: 1, z: 0 } };
const arOut = new Float32Array(wx.frameSize(arFrame));
const arLen = wx.pack(arFrame, ref, arState, arOut, light);
assert(arLen === arOut.length, 'ar length ' + arLen + ' vs ' + arOut.length);
assert(arOut[3] === 2, 'ar mode');
// Second frame keeps plane ids stable.
const arOut2 = new Float32Array(wx.frameSize(arFrame));
wx.pack(arFrame, ref, arState, arOut2, light);
const planesAt = wx.HEADER + wx.SOURCE + wx.AR_HEADER;
assert(arOut2[planesAt] === arOut[planesAt] && arOut[planesAt] === 1, 'stable plane id');

const fixture = { generator: 'tests/xr/webxr_pack.mjs', vr: Array.from(vrOut.slice(0, vrLen)), ar: Array.from(arOut.slice(0, arLen)) };
const file = path.join(here, 'fixtures/webxr_frames.json');
const text = JSON.stringify(fixture) + '\n';
if (process.argv.includes('--write')) writeFileSync(file, text);
else assert(readFileSync(file, 'utf8').replace(/\r\n/g, '\n') === text, 'fixture out of date: run node tests/xr/webxr_pack.mjs --write');
console.log('webxr pack: layout, flags, select state, hand joints, AR planes, light, stable ids passed');
