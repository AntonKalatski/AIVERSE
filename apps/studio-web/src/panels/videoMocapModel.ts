// Video mocap (MIMIC) panel model: pure helpers for overlays, timeline lanes and webcam recordings.
// Engine data comes from the mocap_* operations; nothing here estimates or smooths poses.
import type { Lane, LaneItem } from './motionDirectorModel';

export interface CaptureFrameData { t: number; videoTime?: number; p: number[]; c: number[]; face?: number[] }
export interface CaptureSummary {
  name: string; space: 'image' | 'world'; frames: number; fps: number; duration: number; source: string;
  image?: [number, number]; coverage: Record<string, number>; face: boolean;
  meta: { origin?: string; file?: string; video?: string; start?: number; end?: number; stride?: number; maxFrames?: number; detected?: string; estimator?: string; steps?: string[] };
}
export interface Contacts { left: string; right: string }
export type Point2 = [number, number];

/** Confidence bands used by the overlay and the joint list (same threshold as the engine's coverage, 0.3). */
export const confidenceBand = (c: number): 'hi' | 'mid' | 'lo' | 'none' => c >= 0.7 ? 'hi' : c >= 0.3 ? 'mid' : c > 0 ? 'lo' : 'none';

/** Bones of the capture skeleton from its parent table (joint, parent); roots are skipped. */
export function bones(parents: number[]): [number, number][] {
  const out: [number, number][] = [];
  parents.forEach((p, j) => { if (p >= 0) out.push([j, p]); });
  return out;
}

/** The playhead starts at the first saved frame. The source movie can have irregular timestamps. */
export function frameAt(time: number, frames: CaptureFrameData[]): number {
  const first = frames[0]?.t ?? 0;
  const tolerance = Number.EPSILON * Math.max(1, Math.abs(first), Math.abs(time));
  let lo = 0, hi = frames.length;
  while (lo < hi) {
    const mid = Math.floor((lo + hi) / 2);
    if (frames[mid].t - first <= time + tolerance) lo = mid + 1;
    else hi = mid;
  }
  return Math.max(0, lo - 1);
}

/** An integer range keeps every saved pose reachable, including a rounded or irregular last interval.
 *  Interpolate ruler ticks and lane boundaries between the same sample positions as the thumb. */
export function captureScale(frames: CaptureFrameData[]) {
  const max = Math.max(0, frames.length - 1);
  const first = frames[0]?.t ?? 0;
  const timeAt = (index: number) => (frames[Math.max(0, Math.min(max, Math.round(index)))]?.t ?? first) - first;
  const duration = timeAt(max);
  const positionAt = (time: number) => {
    if (time <= 0) return 0;
    if (time >= duration) return 1;
    const i = frameAt(time, frames);
    const start = timeAt(i), end = timeAt(i + 1);
    return (i + (end > start ? (time - start) / (end - start) : 0)) / max;
  };
  return { max, duration, timeAt, positionAt };
}

/** Older captures and external keypoints have no per-picture timestamp. */
export const pictureTime = (frame: CaptureFrameData) => frame.videoTime ?? frame.t;

export function videoRange(start: string, end: string, stride: string, maxFrames: string) {
  const first = Number(start), last = end === '' ? undefined : Number(end);
  if (!Number.isFinite(first) || first < 0 || (last !== undefined && (!Number.isFinite(last) || last < first)))
    throw new Error('Use non-negative seconds and an end at or after the start.');
  const step = Number(stride), limit = Number(maxFrames);
  if (!Number.isInteger(step) || step < 1 || step > 2147483647 || !Number.isInteger(limit) || limit < 0 || limit > 2147483647)
    throw new Error('Use a positive whole frame step and a non-negative whole frame limit.');
  return { start: first, ...(last === undefined ? {} : { end: last }), stride: step, maxFrames: limit };
}

/** Joint j of a frame as [x, y, z]. */
export const joint = (f: CaptureFrameData, j: number): [number, number, number] => [f.p[j * 3], f.p[j * 3 + 1], f.p[j * 3 + 2]];

/** Projection of capture joints into an overlay of size w x h. Image captures (Y up, pixels) map back onto the picture.
 *  World captures use a front view that follows the subject: the scale fits the largest body extent over all frames,
 *  the view is centred on the given frame (so a walker crossing several metres stays in view). */
export function projector(summary: Pick<CaptureSummary, 'space' | 'image'>, frames: CaptureFrameData[], w: number, h: number,
  current?: CaptureFrameData): (x: number, y: number) => Point2 {
  if (summary.space === 'image' && summary.image) {
    const [iw, ih] = summary.image;
    const k = Math.min(w / iw, h / ih), ox = (w - iw * k) / 2, oy = (h - ih * k) / 2;
    return (x, y) => [ox + x * k, oy + (ih - y) * k];
  }
  const extent = (f: CaptureFrameData) => {
    let minX = Infinity, maxX = -Infinity, minY = Infinity, maxY = -Infinity;
    for (let j = 0; j < f.c.length; ++j) {
      if (f.c[j] <= 0) continue;
      const x = f.p[j * 3], y = f.p[j * 3 + 1];
      minX = Math.min(minX, x); maxX = Math.max(maxX, x); minY = Math.min(minY, y); maxY = Math.max(maxY, y);
    }
    return Number.isFinite(minX) ? { minX, maxX, minY, maxY } : null;
  };
  let spanX = 0.5, spanY = 0.5;
  for (const f of frames) { const e = extent(f); if (e) { spanX = Math.max(spanX, e.maxX - e.minX); spanY = Math.max(spanY, e.maxY - e.minY); } }
  const pad = 0.15, k = Math.min(w / (spanX + pad * 2), h / (spanY + pad * 2));
  const e = (current && extent(current)) ?? { minX: -0.5, maxX: 0.5, minY: 0, maxY: 1.8 };
  const cx = (e.minX + e.maxX) / 2, cy = (e.minY + e.maxY) / 2;
  return (x, y) => [w / 2 + (x - cx) * k, h / 2 - (y - cy) * k];
}

/** Runs of '1' in a planted-flag string as timeline ranges (seconds). */
export function runs(bits: string, fps: number, label: string, frames?: CaptureFrameData[]): LaneItem[] {
  const at = (i: number) => frames?.length ? (frames[i]?.t ?? frames[frames.length - 1].t + 1 / fps) - frames[0].t : i / fps;
  const out: LaneItem[] = [];
  let start = -1;
  for (let i = 0; i <= bits.length; ++i) {
    const on = i < bits.length && bits[i] === '1';
    if (on && start < 0) start = i;
    if (!on && start >= 0) { out.push({ index: out.length, start: at(start), end: at(i), label, flag: 'contact' }); start = -1; }
  }
  return out;
}

/** Timeline lanes: planted feet (from the engine's contact detection) and frames without a person / with weak joints. */
export function captureLanes(frames: CaptureFrameData[], fps: number, contacts?: Contacts): Lane[] {
  const lanes: Lane[] = [];
  if (contacts) {
    lanes.push({ id: 'contact:left', kind: 'clip', label: 'Left foot planted', items: runs(contacts.left, fps, '', frames) });
    lanes.push({ id: 'contact:right', kind: 'clip', label: 'Right foot planted', items: runs(contacts.right, fps, '', frames) });
  }
  const missing = frames.map(f => f.c.every(c => c <= 0) ? '1' : '0').join('');
  const weak = frames.map(f => { const n = f.c.filter(c => c > 0).length; return n > 0 && n < f.c.length * 0.6 ? '1' : '0'; }).join('');
  lanes.push({ id: 'missing', kind: 'notify', label: 'No person', items: runs(missing, fps, 'no person', frames) });
  lanes.push({ id: 'weak', kind: 'notify', label: 'Few joints', items: runs(weak, fps, 'few joints', frames) });
  return lanes;
}

/** A webcam recording as a raw-set keypoint document for mocap_import (image space, rows top-down). */
export interface RecordedPicture { t: number; landmarks: [number, number, number][] }
export function recordingDocument(set: string, fps: number, width: number, height: number, pictures: RecordedPicture[]) {
  return {
    format: 'landmarks', set, space: 'image', fps, image: [width, height], source: 'studio-webcam',
    frames: pictures.map(p => ({ t: Number(p.t.toFixed(4)), points: p.landmarks.map(([x, y, c]) => [x, y, 0, c]) })),
  };
}

/** Capture names follow the engine rule. */
export const validCaptureName = (name: string) => /^[A-Za-z0-9_-]{1,64}$/.test(name);
