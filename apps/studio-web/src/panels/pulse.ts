import type {PulseOp, PulseSummary, PulseDetail, PulseComparison, PulseLocation, PulseSnapshotOp, PulseSurvey, PulseExperiment, PulseReproduction} from '../types';

export type PulseResult = PulseSummary | PulseDetail | PulseComparison;
export function frameId(input: string): number | undefined {
  const id = Number(input);
  return /^\d+$/.test(input) && Number.isSafeInteger(id) ? id : undefined;
}

const validDigest = (v:string) => typeof v === 'string' && /^[a-f0-9]{64}$/.test(v);
const count = (v:number) => Number.isSafeInteger(v) && v >= 0;
const duration = (v:number) => Number.isFinite(v) && v >= 0;
const optionalDuration = (v:number|null) => v === null || duration(v);

export const ms = (value?:number|null) => value == null ? '—' : value.toFixed(2) + ' ms';
export const delta = (value:number|null) => value == null ? '—' : (value > 0 ? '+' : '') + ms(value);
export const heat = (peak:number, budget:number) => peak > 2 * budget ? 'danger' : peak > budget ? 'warning' : 'success';
export function bytes(value:number|null, signed=false) {
  if (value == null) return '—';
  const power = Math.max(0, Math.min(3, Math.floor(Math.log2(Math.abs(value)) / 10)));
  return (signed && value > 0 ? '+' : '') + (value / 1024**power).toFixed(power ? 2 : 0) + ' ' + ['B','KiB','MiB','GiB'][power];
}

// A changed file in between queries could make an unrelated frame look like
// the selected hotspot. Bind drill-downs to the actual bytes of the overview.
export function readPulse(op: PulseOp, report: unknown, digest?: string, frame?: number): PulseResult {
  const r = report as PulseResult;
  if (r?.schema !== 1 || r.snapshotOnly !== true || !validDigest(r.captureSha256)
     || 'pulse_' + r.view !== op || !r.summary || !r.coverage || !count(r.summary.worstFrame))
    throw new Error('incompatible');
  if (digest && r.captureSha256 !== digest) throw new Error('changed');
  if (r.view === 'summary' && (!Array.isArray(r.hotspots) || !Array.isArray(r.situations)
      || r.worst?.f !== r.summary.worstFrame || !r.contrast
      || [...r.hotspots, ...r.situations].some(g => !Number.isSafeInteger(g.worstFrame))))
    throw new Error('incompatible');
  if (r.view === 'summary') {
    const {timeline=[],resources=[],memory={}}=r;
    if (!Array.isArray(timeline) || timeline.length > 120 || timeline.some((b,i) =>
        !count(b.firstFrame) || !count(b.worstFrame) || !count(b.lastFrame) ||
        b.firstFrame>b.worstFrame || b.worstFrame>b.lastFrame || (i>0 && timeline[i-1].lastFrame>=b.firstFrame) ||
        !count(b.frames) || !b.frames || !count(b.overBudget) || b.overBudget>b.frames ||
        !duration(b.ms) || !optionalDuration(b.gpuMs) || !count(b.gpuSamples) || b.gpuSamples>b.frames ||
        (b.memoryBytes!==null && (!count(b.memoryBytes) || typeof b.memoryMetric!=='string'))))
      throw new Error('incompatible');
    if (!Array.isArray(resources) || resources.some(item => item.confidence!=='association' ||
        !count(item.worstFrame) || !duration(item.lostMs) || !optionalDuration(item.peakMs)) ||
        Object.values(memory).some(item=>!count(item.peakFrame)))
      throw new Error('incompatible');
  }
  if (r.view === 'frame' && (!r.contrast || r.frame?.f !== frame)) throw new Error('incompatible');
  if (r.view === 'compare' && (!r.compare?.baseline || !validDigest(r.baselineSha256)))
    throw new Error('incompatible');
  return r;
}

// Compress large unobserved gaps without allocating a dense world grid.
function axis(indices: number[]) {
  const values = [...new Set(indices)].sort((a,b) => a - b);
  const span = values.at(-1)! - values[0] + 1;
  if (!values.length || span > 12) return values;
  return Array.from({length: span}, (_, i) => values[0] + i);
}

export function projectCells(groups: PulseLocation[], layer: number | null) {
  const all = groups.flatMap((g,index) => g.cell ? [{index, x:g.cell[0], y:g.cell[1], z:g.cell[2], peak:g.peakMs}] : []);
  const rows = all.filter(r => layer === null || layer === r.y);
  const cells = new Map<string, typeof rows[number]>();
  for (const row of rows) {
    const key = row.x + ',' + row.z;
    if (!cells.has(key) || cells.get(key)!.peak < row.peak) cells.set(key, row);
  }
  return {
    xs: axis(rows.map(r => r.x)), zs: axis(rows.map(r => r.z)), cells,
    layers: [...new Set(all.map(r => r.y))].sort((a,b) => a - b),
  };
}

// An operator snapshot has its own identity, independent of the current trace.
// Only the exact bytes for a single survey lane can be used to inspect its frames.
export function laneFrame(lane:PulseSurvey['lanes'][number], capture?:string) {
  return validDigest(lane.captureSha256) && lane.captureSha256 === capture ? lane.worstFrame : undefined;
}

export const outcomes:Record<PulseReproduction['summary']['status'],string>={
  withinBudget:'Original frame within budget', notReproduced:'Not reproduced', unstable:'Inconsistent repeats',
  reproduced:'Reproduced', improved:'Improved', regressed:'Regressed', unchanged:'Unchanged',
};
export type SnapshotResult=PulseSurvey|PulseExperiment|PulseReproduction;
export function readSnapshot(op:PulseSnapshotOp, report:unknown):SnapshotResult {
  const r=report as SnapshotResult;
  if (r?.schema!==1 || r.snapshotOnly!==true || !validDigest(r.reportSha256) ||
      !r.summary || 'pulse_'+r.view+'_report'!==op) throw new Error('incompatible');
  if (r.view==='survey') {
    const {rows,frames,overBudget,fps}=r.summary;
    if (!Array.isArray(r.lanes) || !count(rows) || rows<1 || rows>32 || rows!==r.lanes.length ||
        !count(frames) || !count(overBudget) || !duration(fps) || fps===0 ||
        r.lanes.some(l=>!validDigest(l.captureSha256) || !count(l.row) || !count(l.worstFrame) ||
          !count(l.frames) || !l.frames || !count(l.overBudget) || l.overBudget>l.frames ||
          ![l.startX,l.endX,l.z].every(Number.isFinite) || ![l.p95Ms,l.peakMs,l.lostMs].every(duration)) ||
        r.lanes.reduce((sum,l)=>sum+l.frames,0)!==frames || r.lanes.reduce((sum,l)=>sum+l.overBudget,0)!==overBudget)
      throw new Error('incompatible');
  } else if (r.view==='reproduction') {
    // The operator query computes the verdict. Never infer one from the displayed, rounded rows.
    const s=r.summary;
    if (!Object.hasOwn(outcomes,s.status) || s.confidence!=='descriptive' || s.sameObservedRoute!==true ||
        ![r.clientSha256,r.candidateSha256,r.captureSha256].every(validDigest) ||
        s.sameBuild!==(r.clientSha256===r.candidateSha256) || (r.replaySha256!==null && !validDigest(r.replaySha256)) ||
        s.mode!==(r.replaySha256?'matchAndCamera':'camera') || !count(s.row) || s.row>31 || !count(s.frame) || !s.frame ||
        !count(s.frames) || s.frames<60 || !duration(s.ms) || !duration(s.maxControlDeltaMs) || !duration(s.budgetMs) || !s.budgetMs ||
        !Array.isArray(r.runs) || r.runs.length!==4 || r.runs.some((run,i)=>
          run.variant!=='ABBA'[i] || !count(run.frame) || !run.frame || !validDigest(run.captureSha256) ||
          ![run.ms,run.p95Ms,run.peakMs].every(duration) || run.peakMs<Math.max(run.ms,run.p95Ms)) ||
        !Array.isArray(r.pairs) || r.pairs.length!==2 || r.pairs.some((p,i)=>
          p.baseline!==[1,4][i] || p.candidate!==[2,3][i] || !Number.isFinite(p.deltaMs) || !Number.isFinite(p.deltaP95Ms)))
      throw new Error('incompatible');
  } else {
    const {order,setting,a,b,confidence,sameObservedRoute,pairs,control,visual}=r.summary;
    const detail=['lod','textures'].includes(setting);
    if (detail && ([a,b].includes('off') || !visual ||
        ![visual.pairRatios,visual.controlRatios].every(v=>Array.isArray(v)&&v.length===2&&
          v.every(ratio=>Number.isFinite(ratio)&&ratio>=0&&ratio<=1)))) throw new Error('incompatible');
    if (!detail && visual!==undefined) throw new Error('incompatible');
    if (order!=='ABBA' || confidence!=='descriptive' || sameObservedRoute!==true ||
        (!detail && !['shadows','postfx'].includes(setting)) || a===b || ![a,b].every(v=>['off','low','medium','high'].includes(v)) ||
        !Array.isArray(r.runs) || r.runs.length!==4 || r.runs.some(({variant,summary:s},i)=>
          variant!==order[i] || !count(s.frames) || s.frames<30 || s.frames!==r.runs[0].summary.frames ||
          !count(s.gpuSamples) || s.gpuSamples>s.frames || !duration(s.p95Ms) ||
          (s.gpuSamples ? !duration(s.gpuP95Ms!) : s.gpuP95Ms!==null)) ||
        !Array.isArray(pairs) || pairs.length!==2 || pairs.some((p,i)=>
          p.baseline!==[1,4][i] || p.candidate!==[2,3][i] || !Number.isFinite(p.deltaP95Ms) ||
          (p.deltaGpuP95Ms!==null && !Number.isFinite(p.deltaGpuP95Ms))) ||
        !Number.isFinite(control?.aDeltaP95Ms) || !Number.isFinite(control?.bDeltaP95Ms)) throw new Error('incompatible');
  }
  return r;
}
