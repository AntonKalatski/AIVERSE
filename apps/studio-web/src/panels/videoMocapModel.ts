// Video mocap (MIMIC) panel model: pure helpers for overlays, timeline lanes and webcam recordings.
// Engine data comes from the mocap_* operations; nothing here estimates or smooths poses.
import type { Lane, LaneItem } from './motionDirectorModel';

export interface CaptureFrameData { t: number; p: number[]; c: number[]; face?: number[] }
export interface CaptureSummary {
  name: string; space: 'image' | 'world'; frames: number; fps: number; duration: number; source: string;
  image?: [number, number]; coverage: Record<string, number>; face: boolean;
  meta: { origin?: string; file?: string; video?: string; detected?: string; estimator?: string; steps?: string[] };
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

/** Frame index at a time (nearest earlier frame) for a capture sampled at `fps` from t = 0. */
export const frameAt = (time: number, fps: number, frames: number) => Math.max(0, Math.min(frames - 1, Math.floor(time * fps + 1e-6)));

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
export function runs(bits: string, fps: number, label: string): LaneItem[] {
  const out: LaneItem[] = [];
  let start = -1;
  for (let i = 0; i <= bits.length; ++i) {
    const on = i < bits.length && bits[i] === '1';
    if (on && start < 0) start = i;
    if (!on && start >= 0) { out.push({ index: out.length, start: start / fps, end: i / fps, label, flag: 'contact' }); start = -1; }
  }
  return out;
}

/** Timeline lanes: planted feet (from the engine's contact detection) and frames without a person / with weak joints. */
export function captureLanes(frames: CaptureFrameData[], fps: number, contacts?: Contacts): Lane[] {
  const lanes: Lane[] = [];
  if (contacts) {
    lanes.push({ id: 'contact:left', kind: 'clip', label: 'Left foot planted', items: runs(contacts.left, fps, '') });
    lanes.push({ id: 'contact:right', kind: 'clip', label: 'Right foot planted', items: runs(contacts.right, fps, '') });
  }
  const missing = frames.map(f => f.c.every(c => c <= 0) ? '1' : '0').join('');
  const weak = frames.map(f => { const n = f.c.filter(c => c > 0).length; return n > 0 && n < f.c.length * 0.6 ? '1' : '0'; }).join('');
  lanes.push({ id: 'missing', kind: 'notify', label: 'No person', items: runs(missing, fps, 'no person') });
  lanes.push({ id: 'weak', kind: 'notify', label: 'Few joints', items: runs(weak, fps, 'few joints') });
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
