// AIVERSE XR · WebXR frame packer (roadmap xr-ar, stage X9a).
// Captures one XRFrame into a Float32Array in the layout of engine/xr/WebXrProtocol.h; the engine decodes it
// into XrFrame / ArFrame. Capture and forwarding only: no bindings or actions live here (InputFlow owns them).
// Works as a classic script (globalThis.aiverseWebXr) and as a CommonJS module (tests run it under Node).
(function (root) {
  'use strict';
  var MAGIC = 22610, VERSION = 1, HEADER = 13, MAX_BUTTONS = 8, MAX_AXES = 4, JOINTS = 25;
  var SOURCE = 3 + 7 + 7 + 1 + MAX_BUTTONS * 3 + 1 + MAX_AXES + JOINTS * 8; // 247
  var AR_HEADER = 10, MAX_PLANE_VERTICES = 64;
  // WebXR hand joint order (XRHand iteration order); the engine shifts it by one to OpenXR order (palm first).
  var JOINT_NAMES = ['wrist',
    'thumb-metacarpal', 'thumb-phalanx-proximal', 'thumb-phalanx-distal', 'thumb-tip',
    'index-finger-metacarpal', 'index-finger-phalanx-proximal', 'index-finger-phalanx-intermediate', 'index-finger-phalanx-distal', 'index-finger-tip',
    'middle-finger-metacarpal', 'middle-finger-phalanx-proximal', 'middle-finger-phalanx-intermediate', 'middle-finger-phalanx-distal', 'middle-finger-tip',
    'ring-finger-metacarpal', 'ring-finger-phalanx-proximal', 'ring-finger-phalanx-intermediate', 'ring-finger-phalanx-distal', 'ring-finger-tip',
    'pinky-finger-metacarpal', 'pinky-finger-phalanx-proximal', 'pinky-finger-phalanx-intermediate', 'pinky-finger-phalanx-distal', 'pinky-finger-tip'];
  var RAY_MODES = { 'gaze': 0, 'tracked-pointer': 1, 'screen': 2, 'transient-pointer': 3 };

  // Per-session state: select/squeeze held per input source (from selectstart/selectend events) and stable plane ids.
  function createState(session) {
    var state = { selecting: new Set(), squeezing: new Set(), planeIds: new WeakMap(), nextPlane: 1, startTime: -1 };
    if (session && session.addEventListener) {
      session.addEventListener('selectstart', function (e) { state.selecting.add(e.inputSource); });
      session.addEventListener('selectend', function (e) { state.selecting.delete(e.inputSource); });
      session.addEventListener('squeezestart', function (e) { state.squeezing.add(e.inputSource); });
      session.addEventListener('squeezeend', function (e) { state.squeezing.delete(e.inputSource); });
    }
    return state;
  }

  function writePose(out, at, pose) {
    if (!pose) { for (var i = 0; i < 6; ++i) out[at + i] = 0; out[at + 6] = 1; return at + 7; }
    var t = pose.transform, p = t.position, q = t.orientation;
    out[at] = p.x; out[at + 1] = p.y; out[at + 2] = p.z;
    out[at + 3] = q.x; out[at + 4] = q.y; out[at + 5] = q.z; out[at + 6] = q.w;
    return at + 7;
  }

  function sourceCount(session) {
    var n = 0, list = session.inputSources || [];
    for (var i = 0; i < list.length && n < 8; ++i) n++;
    return n;
  }

  // Size needed for a frame (planes included), so the host can grow its heap buffer before packing.
  function frameSize(frame) {
    var size = HEADER + sourceCount(frame.session) * SOURCE + AR_HEADER;
    if (frame.detectedPlanes) frame.detectedPlanes.forEach(function (plane) {
      size += 1 + 1 + 7 + 1 + 2 * Math.min(MAX_PLANE_VERTICES, (plane.polygon || []).length);
    });
    return size;
  }

  // Pack `frame` relative to `refSpace` into `out` (Float32Array). Returns the number of floats written.
  // `light` is an optional XRLightEstimate for this frame (from the session's XRLightProbe).
  function pack(frame, refSpace, state, out, light) {
    var session = frame.session, ar = session.environmentBlendMode && session.environmentBlendMode !== 'opaque';
    if (state.startTime < 0) state.startTime = frame.predictedDisplayTime || 0;
    var viewer = frame.getViewerPose ? frame.getViewerPose(refSpace) : null;
    var at = 0;
    out[at++] = MAGIC; out[at++] = VERSION;
    out[at++] = ((frame.predictedDisplayTime || 0) - state.startTime) / 1000;
    out[at++] = ar ? 2 : 1;
    out[at++] = viewer ? 1 : 0;
    at = writePose(out, at, viewer);
    var list = session.inputSources || [], n = sourceCount(session);
    out[at++] = n;
    for (var s = 0; s < n; ++s) {
      var src = list[s], start = at;
      var grip = src.gripSpace ? frame.getPose(src.gripSpace, refSpace) : null;
      var aim = src.targetRaySpace ? frame.getPose(src.targetRaySpace, refSpace) : null;
      var pad = src.gamepad && src.gamepad.mapping === 'xr-standard' ? src.gamepad : null;
      var hand = src.hand && frame.getJointPose ? src.hand : null;
      var flags = (grip ? 1 : 0) | (aim ? 2 : 0) | (pad ? 4 : 0) | (hand ? 8 : 0) |
        (state.selecting.has(src) ? 16 : 0) | (state.squeezing.has(src) ? 32 : 0);
      out[at++] = src.handedness === 'left' ? 1 : src.handedness === 'right' ? 2 : 0;
      out[at++] = RAY_MODES[src.targetRayMode] !== undefined ? RAY_MODES[src.targetRayMode] : 0;
      var flagsAt = at++;
      at = writePose(out, at, grip);
      at = writePose(out, at, aim);
      var buttons = pad ? pad.buttons : [], axes = pad ? pad.axes : [];
      out[at++] = Math.min(MAX_BUTTONS, buttons.length);
      for (var b = 0; b < MAX_BUTTONS; ++b) {
        var btn = buttons[b];
        out[at++] = btn ? btn.value : 0; out[at++] = btn && btn.pressed ? 1 : 0; out[at++] = btn && btn.touched ? 1 : 0;
      }
      out[at++] = Math.min(MAX_AXES, axes.length);
      for (var a = 0; a < MAX_AXES; ++a) out[at++] = a < axes.length ? axes[a] : 0;
      var handOk = !!hand;
      for (var j = 0; j < JOINTS; ++j) {
        var space = hand ? hand.get(JOINT_NAMES[j]) : null;
        var jp = space ? frame.getJointPose(space, refSpace) : null;
        if (!jp) handOk = false;
        at = writePose(out, at, jp);
        out[at++] = jp ? jp.radius : 0;
      }
      if (!handOk) flags &= ~8;
      out[flagsAt] = flags;
      at = start + SOURCE;
    }
    if (!ar) return at;
    out[at++] = viewer ? (viewer.emulatedPosition ? 1 : 2) : 0;
    out[at++] = light ? 1 : 0;
    var intensity = 1, rgb = [1, 1, 1], dir = [0, -1, 0];
    if (light) {
      var c = light.primaryLightIntensity || { x: 1, y: 1, z: 1 }, d = light.primaryLightDirection || { x: 0, y: 1, z: 0 };
      intensity = Math.max(c.x, c.y, c.z) || 1;
      rgb = [c.x / intensity, c.y / intensity, c.z / intensity];
      dir = [-d.x, -d.y, -d.z]; // WebXR points towards the light; the engine stores where light travels
    }
    out[at++] = intensity; out[at++] = rgb[0]; out[at++] = rgb[1]; out[at++] = rgb[2];
    out[at++] = dir[0]; out[at++] = dir[1]; out[at++] = dir[2];
    var countAt = at++, count = 0;
    if (frame.detectedPlanes) frame.detectedPlanes.forEach(function (plane) {
      var pose = frame.getPose(plane.planeSpace, refSpace);
      if (!pose) return;
      var id = state.planeIds.get(plane);
      if (!id) { id = state.nextPlane++; state.planeIds.set(plane, id); }
      out[at++] = id;
      out[at++] = plane.orientation === 'vertical' ? 1 : 0;
      at = writePose(out, at, pose);
      var poly = plane.polygon || [], m = Math.min(MAX_PLANE_VERTICES, poly.length);
      out[at++] = m;
      for (var v = 0; v < m; ++v) { out[at++] = poly[v].x; out[at++] = poly[v].z; }
      count++;
    });
    out[countAt] = count;
    return at;
  }

  var api = { MAGIC: MAGIC, VERSION: VERSION, HEADER: HEADER, SOURCE: SOURCE, AR_HEADER: AR_HEADER, JOINT_NAMES: JOINT_NAMES,
              createState: createState, frameSize: frameSize, pack: pack };
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  else root.aiverseWebXr = api;
})(typeof globalThis !== 'undefined' ? globalThis : this);
