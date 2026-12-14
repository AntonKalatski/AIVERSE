import { useEffect, useMemo, useRef, useState, type ReactNode } from 'react';
import { ChevronLeft, ChevronRight, Pause, Play, Redo2, Save, SkipBack, Undo2 } from 'lucide-react';
import { StudioAlert, StudioBadge, StudioButton, StudioCheckbox, StudioEmptyState, StudioInput, StudioPanel, StudioSelect, StudioTextarea, createPanelInput } from '../ui';
import type { PanelInputEvent } from '../ui';
import { invoke } from '../bridge';
import type { StudioPanel as PanelId } from '../nestedDock';
import SequencerTimeline from './SequencerTimeline';
import {
  HUMANOID_EFFECTOR_ROLES, addEffector, addEffectorKey, addKeyPose, addPathPoint, addPrompt, addRootPath, keyTimes, lanes as buildLanes,
  moveHandle, moveItem, overlayHandles, parseProviderParams, pathPolyline, pickHandle, planeView, removeItem, setProviderParam, snap, type Diagnostic, type MotionDoc, type OverlayHandle, type OverlayView, type Selection, type Vec3,
} from './motionDirectorModel';
import './ToolPanel.css';
import './ProjectToolPanels.css';
import './MotionDirectorPanel.css';

const message = (e: unknown) => e instanceof Error ? e.message : String(e);
// eslint-disable-next-line @typescript-eslint/no-explicit-any
type OpResult = any;
const op = async (project: string, name: string, params: Record<string, unknown> = {}): Promise<OpResult> =>
  (await invoke('studio.op', { expectedProject: project, op: name, params })).result;

interface Loaded { name: string; revision: number; saved: string; doc: MotionDoc; diagnostics: Diagnostic[] }
interface Sample {
  root?: { position: Vec3; yaw: number; distance: number; length: number };
  effectors?: { id: string; active: boolean; position: Vec3; weight: number; contact: boolean }[];
  keyPose?: { from: string; to: string; alpha: number };
  prompts?: string[];
}
interface Constraint { kind: string; id: string; time: number; error: number; met: boolean }
interface Report { audited?: boolean; provider?: string; dryRun?: boolean; keys: number; constraints: Constraint[]; maxEffectorError: number; maxKeyPoseError: number; maxRootError: number; summary?: string; clip: string }
interface ProviderCaps { prompts?: boolean; rootPath?: boolean; keyPoses?: boolean; effectors?: boolean; referenceClips?: boolean; deterministic?: boolean; remote?: boolean }
interface Provider { id: string; name: string; version: string; capabilities?: ProviderCaps; external?: boolean }
interface ProviderError { file: string; error: string }
const CAP_LABELS: [keyof ProviderCaps, string][] = [['rootPath', 'path'], ['effectors', 'targets'], ['keyPoses', 'key poses'], ['prompts', 'prompts'], ['referenceClips', 'clips'], ['deterministic', 'deterministic']];

/** Provider parameters as JSON text; commits on blur when it parses to an object. */
function ParamsBox({ value, onCommit }: { value: Record<string, unknown> | undefined; onCommit: (v: Record<string, unknown> | undefined) => void }) {
  const shown = value ? JSON.stringify(value, null, 1) : '';
  const [text, setText] = useState(shown);
  const [error, setError] = useState('');
  useEffect(() => { setText(shown); setError(''); }, [shown]);
  return <div className="md__params">
    <StudioTextarea aria-label="Provider parameters (JSON)" rows={3} spellCheck={false} value={text} placeholder='{"speed": 1.2}'
      onChange={e => setText(e.target.value)} onBlur={() => {
        const r = parseProviderParams(text);
        if (!r.ok) { setError(r.error); return; }
        setError('');
        if (JSON.stringify(r.value ?? null) !== JSON.stringify(value ?? null)) onCommit(r.value);
      }}/>
    {error && <small className="md__err">{error}</small>}
  </div>;
}

const fmt = (v: number, d = 2) => (Number.isFinite(v) ? v : 0).toFixed(d);

/** Number box that commits on blur or Enter, so typing "-0." is not rejected half way. */
function Num({ value, onCommit, step = 0.01, min, max, label }: { value: number; onCommit: (v: number) => void; step?: number; min?: number; max?: number; label: string }) {
  const [text, setText] = useState(String(value));
  useEffect(() => setText(String(Number(value.toFixed(6)))), [value]);
  const commit = () => {
    const v = Number(text);
    if (!Number.isFinite(v)) { setText(String(value)); return; }
    const clamped = Math.min(max ?? Infinity, Math.max(min ?? -Infinity, v));
    if (clamped !== value) onCommit(clamped); else setText(String(value));
  };
  return <StudioInput type="number" aria-label={label} step={step} min={min} max={max} value={text} className="md__num"
    onChange={e => setText(e.target.value)} onBlur={commit} onKeyDown={e => { if (e.key === 'Enter') commit(); }}/>;
}
const Row = ({ label, children }: { label: string; children: ReactNode }) => <label className="md__row"><span>{label}</span><div>{children}</div></label>;
function VecRow({ label, value, onCommit }: { label: string; value: Vec3; onCommit: (v: Vec3) => void }) {
  return <Row label={label}>{([0, 1, 2] as const).map(i => <Num key={i} label={label + ' ' + 'xyz'[i]} value={value[i]}
    onCommit={v => { const next = [...value] as Vec3; next[i] = v; onCommit(next); }}/>)}</Row>;
}

const VIEW_W = 260, VIEW_H = 200;
/** One overlay view (top or side) of the path, targets and the sampled pose. Path points and world-space targets are
 *  dragged through InputFlow: the DOM only forwards samples (PanelInput); the native host resolves Select / Drag /
 *  Cancel with the user's bindings. A drag edits the local draft; Cancel restores the document from before it. */
function DirectorView({ view, doc, sample, onDraft, onPick }: {
  view: OverlayView; doc: MotionDoc; sample: Sample | null;
  onDraft: (next: MotionDoc) => void; onPick: (handle: OverlayHandle) => void;
}) {
  const svgRef = useRef<SVGSVGElement>(null);
  const latest = useRef({ doc, onDraft, onPick });
  latest.current = { doc, onDraft, onPick };
  const [dragging, setDragging] = useState<OverlayHandle | null>(null);
  const poly = doc.root ? pathPolyline(doc.root) : [];
  const fit = [...poly, ...overlayHandles(doc).map(h => h.position)];
  if (view === 'side') fit.push([0, 0, 0], [0, 1.8, 0]);   // ground and a person's height stay in frame
  const v = planeView(fit, VIEW_W, VIEW_H, view);
  const frozen = useRef<{ handle: OverlayHandle; origin: MotionDoc; view: ReturnType<typeof planeView> } | null>(null);
  const viewRef = useRef(v);
  viewRef.current = v;
  useEffect(() => {
    const svg = svgRef.current;
    if (!svg) return;
    const toView = (e: PanelInputEvent): [number, number] => {
      const r = svg.getBoundingClientRect();
      return [e.x * VIEW_W / Math.max(r.width, 1), e.y * VIEW_H / Math.max(r.height, 1)];
    };
    const stop = (restore: boolean) => {
      const f = frozen.current;
      frozen.current = null;
      setDragging(null);
      if (f && restore) latest.current.onDraft(f.origin);
    };
    const receive = (events: PanelInputEvent[]) => {
      for (const e of events) {
        if (e.kind === 'dragCancel' || e.kind === 'cancel') { stop(true); continue; }
        if (e.kind === 'select' || e.kind === 'dragStart') {
          const [x, y] = toView(e);
          const handle = pickHandle(latest.current.doc, viewRef.current.project, x, y);
          if (!handle) continue;
          latest.current.onPick(handle);
          if (e.kind === 'dragStart') { frozen.current = { handle, origin: latest.current.doc, view: viewRef.current }; setDragging(handle); }
        } else if ((e.kind === 'drag' || e.kind === 'dragEnd') && frozen.current) {
          const f = frozen.current;
          const [x, y] = toView(e);
          latest.current.onDraft(moveHandle(f.origin, f.handle, view, f.view.inverse(x, y)));
          if (e.kind === 'dragEnd') stop(false);
        }
      }
    };
    const input = createPanelInput((method, params) => invoke(method, params), {
      panel: 'motion_director', viewport: view, gestureOnly: true, latestPosition: true, onEvents: receive,
      onCancel: () => stop(true), onError: () => stop(true),
    });
    const detach = input.attach(svg);
    return () => { detach(); frozen.current = null; };
  }, [view]);
  const project = (frozen.current?.view ?? v).project;
  const pt = (p: Vec3) => project(p).map(n => n.toFixed(1)).join(',');
  const isDragged = (h: OverlayHandle) => !!dragging && JSON.stringify(dragging) === JSON.stringify(h);
  const label = view === 'top' ? 'Top view of the root path and targets (drag points to move them)' : 'Side view: target heights (drag to move up/down)';
  return <svg ref={svgRef} viewBox={`0 0 ${VIEW_W} ${VIEW_H}`} role="img" aria-label={label} className={'md__view md__view--' + view + (dragging ? ' is-dragging' : '')}>
    <text x={6} y={13} className="md__viewlabel">{view === 'top' ? 'Top' : 'Side'}</text>
    {view === 'side' && (() => { const [, gy] = project([0, 0, 0]); return <line x1={0} x2={VIEW_W} y1={gy} y2={gy} className="md__ground"/>; })()}
    {poly.length > 1 && <polyline points={poly.map(pt).join(' ')} className="md__path"/>}
    {doc.root?.path.map((p, i) => <circle key={'p' + i} cx={project(p)[0]} cy={project(p)[1]} r={isDragged({ kind: 'path', index: i }) ? 5 : 3.5}
      className="md__pathpt"><title>{`Path point ${i + 1}`}</title></circle>)}
    {(doc.effectors ?? []).map((e, ti) => e.space === 'root' ? null : e.keys.map((k, i) => {
      const [x, y] = project(k.position), r = isDragged({ kind: 'target', track: ti, key: i }) ? 4 : 2.5;
      return <rect key={e.id + i} x={x - r} y={y - r} width={2 * r} height={2 * r}
        className={'md__target' + (k.contact ? ' md__target--contact' : '')}><title>{`${e.id} @ ${fmt(k.t)} s`}</title></rect>;
    }))}
    {sample?.effectors?.filter(e => e.active).map(e => { const [x, y] = project(e.position); return <circle key={'s' + e.id} cx={x} cy={y} r={4} className="md__live"><title>{e.id}</title></circle>; })}
    {sample?.root && (() => {
      const [x, y] = project(sample.root.position);
      if (view === 'side') return <g className="md__root"><circle cx={x} cy={y} r={5}/></g>;
      const dx = Math.sin(sample.root.yaw) * 12, dy = -Math.cos(sample.root.yaw) * 12;
      return <g className="md__root"><circle cx={x} cy={y} r={5}/><line x1={x} y1={y} x2={x + dx} y2={y + dy}/></g>;
    })()}
  </svg>;
}

/** Motion Director: guided-animation sequences (motion/*.motion.json) on a generic sequencer timeline — root path,
 *  effector targets, key poses, prompts — with a top-down overlay, provider generation and constraint report. */
export default function MotionDirectorPanel({ projectPath, showPanel }: { projectPath: string; showPanel: (p: PanelId) => void }) {
  const [names, setNames] = useState<string[]>([]);
  const [models, setModels] = useState<string[]>([]);
  const [providers, setProviders] = useState<Provider[]>([]);
  const [providerErrors, setProviderErrors] = useState<ProviderError[]>([]);
  const [loaded, setLoaded] = useState<Loaded | null>(null);
  const [selection, setSelection] = useState<Selection | null>(null);
  const [time, setTime] = useState(0);
  const [playing, setPlaying] = useState(false);
  const [sample, setSample] = useState<Sample | null>(null);
  const [newName, setNewName] = useState('');
  const [role, setRole] = useState<string>('RightHand');
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState('');
  const [conflict, setConflict] = useState(false);
  const [report, setReport] = useState<Report | null>(null);
  const [clipId, setClipId] = useState('');
  const doc = loaded?.doc ?? null;
  const seqName = loaded?.name ?? '';
  const diagnostics = loaded?.diagnostics ?? [];
  const dirty = !!loaded && JSON.stringify(loaded.doc) !== loaded.saved;
  const laneList = useMemo(() => doc ? buildLanes(doc) : [], [doc]);
  const lane = selection ? laneList.find(l => l.id === selection.lane) : undefined;

  const refreshList = () => op(projectPath, 'motion_list').then(r => setNames(r.sequences ?? []));
  useEffect(() => {
    if (!projectPath) return;
    void refreshList().catch(e => setError(message(e)));
    void op(projectPath, 'modeling_list').then(r => setModels(r.models ?? [])).catch(() => setModels([]));
    void loadProviders(false);
  }, [projectPath]);
  function loadProviders(reload: boolean) {
    return op(projectPath, 'motion_providers', reload ? { reload: true } : {})
      .then(r => { setProviders(r.providers ?? []); setProviderErrors(r.externalErrors ?? []); })
      .catch(() => { setProviders([]); setProviderErrors([]); });
  }

  const adopt = (name: string, r: OpResult) => {
    const document = r.document as MotionDoc;
    setLoaded({ name, revision: Number(r.revision), saved: JSON.stringify(document), doc: document, diagnostics: r.diagnostics ?? [] });
    setConflict(false);
  };
  const open = async (name: string) => {
    setPlaying(false); setSelection(null); setReport(null); setError('');
    try { adopt(name, await op(projectPath, 'motion_get', { name })); setTime(0); setClipId(name); } catch (e) { setError(message(e)); }
  };
  const create = async () => {
    const name = newName.trim();
    if (!/^[A-Za-z0-9_-]{1,64}$/.test(name)) { setError('Sequence names use letters, digits, "-" and "_".'); return; }
    setBusy(true); setError('');
    try {
      const r = await op(projectPath, 'motion_create', { name, skeleton: models[0] ?? '', duration: 3, fps: 30 });
      adopt(name, r); setNewName(''); setClipId(name); setTime(0); setSelection(null); setReport(null);
      await refreshList();
    } catch (e) { setError(message(e)); } finally { setBusy(false); }
  };
  const save = async () => {
    if (!loaded || busy) return;
    setBusy(true); setError('');
    try { adopt(loaded.name, await op(projectPath, 'motion_set', { name: loaded.name, expectedRevision: loaded.revision, document: loaded.doc })); }
    catch (e) { if (message(e).includes('revision conflict')) setConflict(true); else setError(message(e)); }
    finally { setBusy(false); }
  };
  const history = async (redo: boolean) => {
    if (!loaded || busy || dirty) return;
    setBusy(true); setError('');
    try { adopt(loaded.name, await op(projectPath, redo ? 'motion_redo' : 'motion_undo', { name: loaded.name, expectedRevision: loaded.revision })); setSelection(null); }
    catch (e) { if (message(e).includes('revision conflict')) setConflict(true); else setError(message(e)); }
    finally { setBusy(false); }
  };
  const setDoc = (next: MotionDoc, sel?: Selection | null) => {
    setLoaded(l => l && { ...l, doc: next });
    if (sel !== undefined) setSelection(sel);
  };
  const edit = (fn: (d: MotionDoc) => void) => {
    if (!doc) return;
    const next = JSON.parse(JSON.stringify(doc)) as MotionDoc;
    fn(next);
    setDoc(next);
  };

  // Overlay sample of the unsaved document at the playhead (latest request wins).
  const sampleRef = useRef<{ pending?: number; running: boolean }>({ running: false });
  useEffect(() => {
    if (!doc || !projectPath) { setSample(null); return; }
    const state = sampleRef.current;
    state.pending = time;
    if (state.running) return;
    state.running = true;
    let live = true;
    void (async () => {
      while (live && state.pending !== undefined) {
        const t = state.pending; state.pending = undefined;
        try { const r = await op(projectPath, 'motion_sample', { document: doc, time: t }); if (live) setSample(r); }
        catch { if (live) setSample(null); }
      }
      state.running = false;
    })();
    return () => { live = false; state.running = false; };
  }, [doc, time, projectPath]);

  useEffect(() => {
    if (!playing || !doc || doc.duration <= 0) return;
    let last = performance.now(), raf = 0;
    const tick = (now: number) => { const dt = (now - last) / 1000; last = now; setTime(t => (t + dt) % doc.duration); raf = requestAnimationFrame(tick); };
    raf = requestAnimationFrame(tick);
    return () => cancelAnimationFrame(raf);
  }, [playing, doc]);

  const keys = useMemo(() => doc ? keyTimes(doc) : [], [doc]);
  const jump = (dir: -1 | 1) => {
    const eps = 0.5 / (doc?.fps ?? 30);
    const next = dir > 0 ? keys.find(k => k > time + eps) : [...keys].reverse().find(k => k < time - eps);
    if (next !== undefined) { setPlaying(false); setTime(next); }
  };
  const nudge = (sel: Selection, frames: number) => {
    const l = laneList.find(x => x.id === sel.lane);
    const item = l?.items.find(i => i.index === sel.item);
    if (!doc || !l || !item) return;
    const r = moveItem(doc, l, sel.item, item.start + frames / doc.fps);
    setDoc(r.doc, { lane: sel.lane, item: r.index });
    setTime(snap(Math.max(0, Math.min(doc.duration, item.start + frames / doc.fps)), doc.fps));
  };
  const remove = (sel: Selection) => {
    const l = laneList.find(x => x.id === sel.lane);
    if (doc && l) setDoc(removeItem(doc, l, sel.item), null);
  };

  const generate = async (dryRun: boolean) => {
    if (!loaded || dirty || busy) return;
    const model = loaded.doc.skeleton ?? '';
    if (!model) { setError('Choose a skeleton model first.'); return; }
    setBusy(true); setError('');
    try {
      const params: Record<string, unknown> = { name: loaded.name, model, clip: clipId || loaded.name, dryRun };
      if (!dryRun) params.expectedModelRevision = Number((await op(projectPath, 'modeling_get', { name: model })).revision);
      setReport(await op(projectPath, 'motion_generate', params));
    } catch (e) { setError(message(e)); } finally { setBusy(false); }
  };

  if (!projectPath) return <StudioPanel title="Motion Director"><StudioEmptyState title="No project" description="Open a project to direct animation sequences."/></StudioPanel>;

  const pick = (h: OverlayHandle) => {
    if (h.kind === 'target' && doc?.effectors?.[h.track]) setSelection({ lane: 'effector:' + doc.effectors[h.track].id, item: h.key });
  };
  const selectedTrack = lane?.kind === 'effector' ? doc?.effectors?.[lane.track!] : undefined;
  const effectorKey = selectedTrack && selection ? selectedTrack.keys[selection.item] : undefined;

  const actions = loaded && <div className="md__save">
    {dirty && <StudioBadge tone="warning">Unsaved</StudioBadge>}
    <StudioButton size="sm" variant="primary" onClick={() => void save()} disabled={!dirty || busy}><Save size={13}/>Save</StudioButton>
    <StudioButton size="sm" variant="ghost" aria-label="Undo sequence edit" title={dirty ? 'Save or discard first' : 'Undo'} onClick={() => void history(false)} disabled={dirty || busy}><Undo2 size={13}/></StudioButton>
    <StudioButton size="sm" variant="ghost" aria-label="Redo sequence edit" title={dirty ? 'Save or discard first' : 'Redo'} onClick={() => void history(true)} disabled={dirty || busy}><Redo2 size={13}/></StudioButton>
    {dirty && <StudioButton size="sm" variant="ghost" onClick={() => setDoc(JSON.parse(loaded.saved), null)}>Discard</StudioButton>}
  </div>;
  return <StudioPanel title="Motion Director" subtitle={loaded ? loaded.name + ' · rev ' + loaded.revision : 'Guided animation sequences'} actions={actions} flush className="md-panel">
  <div className="ptp md">
    <div className="ptp__edhead md__head">
      <div className="tbrush__chips">{names.map(n => <button key={n} type="button" className={n === loaded?.name ? 'is-on' : ''} onClick={() => void open(n)}>{n}</button>)}</div>
      <form className="md__create" onSubmit={e => { e.preventDefault(); void create(); }}>
        <StudioInput aria-label="New sequence name" placeholder="new_sequence" value={newName} onChange={e => setNewName(e.target.value)}/>
        <StudioButton size="sm" type="submit" disabled={busy || !newName.trim()}>Create</StudioButton>
      </form>
    </div>
    {conflict && loaded && <div className="tool__error" role="alert">The sequence changed since you opened it.{' '}
      <StudioButton size="sm" onClick={() => void open(loaded.name)}>Reload sequence</StudioButton></div>}
    {error && <div className="tool__error" role="alert">{error}</div>}
    {!loaded && <p className="ptp__hint md__intro">{names.length ? 'Pick a sequence or create a new one.' : 'No sequences yet (motion/*.motion.json). Create one to start.'}
      {' '}A sequence directs a character with a root path, hand and foot targets, key poses and prompts; a motion provider turns it into a clip.</p>}
    {doc && <>
      <div className="md__body">
        <figure className="md__overlay">
          <div className="md__views">
            <DirectorView view="top" doc={doc} sample={sample} onDraft={d => setDoc(d)} onPick={pick}/>
            <DirectorView view="side" doc={doc} sample={sample} onDraft={d => setDoc(d)} onPick={pick}/>
          </div>
          <figcaption className="ptp__meta">
            {sample?.root ? `${fmt(sample.root.distance)} / ${fmt(sample.root.length)} m` : 'No root path'}
            {sample?.keyPose ? ` · pose ${sample.keyPose.from} → ${sample.keyPose.to} ${fmt(sample.keyPose.alpha * 100, 0)}%` : ''}
            {sample?.prompts?.length ? ' · “' + sample.prompts.join('”, “') + '”' : ''}
          </figcaption>
        </figure>
        <div className="md__side">
          <h4>Sequence</h4>
          <Row label="Duration (s)"><Num label="Duration" value={doc.duration} min={1 / doc.fps} max={600} step={0.1} onCommit={v => edit(d => { d.duration = v; })}/></Row>
          <Row label="Frame rate"><Num label="Frame rate" value={doc.fps} min={1} max={240} step={1} onCommit={v => edit(d => { d.fps = v; })}/></Row>
          <Row label="Skeleton"><StudioSelect aria-label="Skeleton model" value={doc.skeleton ?? ''} onChange={e => { const v = e.target.value; edit(d => { d.skeleton = v; }); }}>
            <option value="">—</option>{models.map(m => <option key={m} value={m}>{m}</option>)}</StudioSelect></Row>
          <Row label="Provider"><StudioSelect aria-label="Motion provider" value={doc.provider} onChange={e => { const v = e.target.value; edit(d => { d.provider = v; }); }}>
            {!providers.some(p => p.id === doc.provider) && <option value={doc.provider}>{doc.provider}</option>}
            {providers.map(p => <option key={p.id} value={p.id}>{p.name} ({p.id})</option>)}</StudioSelect>
            <StudioButton size="sm" variant="ghost" title="Rescan external providers in the user provider home" onClick={() => void loadProviders(true)}>Rescan</StudioButton></Row>
          {(() => {
            const info = providers.find(p => p.id === doc.provider);
            if (!info) return <p className="ptp__hint">Provider not installed here: generation will fail until it is.</p>;
            return <div className="md__caps">
              {info.external && <StudioBadge tone="warning">external process</StudioBadge>}
              {CAP_LABELS.filter(([k]) => info.capabilities?.[k]).map(([k, label]) => <StudioBadge key={k}>{label}</StudioBadge>)}
            </div>;
          })()}
          {doc.provider === 'neural.locomotion' && <>
            <Row label="Model"><StudioInput aria-label="Neural model (project path)" placeholder="neural/walk.onnx" value={String(doc.providerParams?.model ?? '')}
              onChange={e => { const v = e.target.value; setDoc(setProviderParam(doc, 'model', v)); }}/></Row>
            <Row label="Speed (m/s)"><Num label="Speed" value={Number(doc.providerParams?.speed ?? 0)} min={0} max={20} step={0.1}
              onCommit={v => setDoc(setProviderParam(doc, 'speed', v || undefined))}/></Row>
          </>}
          <Row label="Parameters"><ParamsBox value={doc.providerParams} onCommit={v => edit(d => { if (v) d.providerParams = v; else delete d.providerParams; })}/></Row>
          {!!providerErrors.length && <StudioAlert tone="warning" title="External providers not loaded">
            {providerErrors.map(e => `${e.file}: ${e.error}`).join(' · ')}</StudioAlert>}
          {selection && lane && inspector()}
          {!!diagnostics.length && <>
            <h4>Diagnostics <small>saved version</small></h4>
            <ul className="md__diag">{diagnostics.map((d, i) => <li key={i}><code>{d.path}</code> {d.message}</li>)}</ul>
          </>}
        </div>
      </div>
      <div className="md__transport">
        <StudioButton size="sm" variant="ghost" aria-label="To start" onClick={() => { setPlaying(false); setTime(0); }}><SkipBack size={13}/></StudioButton>
        <StudioButton size="sm" variant="ghost" aria-label="Previous key" onClick={() => jump(-1)}><ChevronLeft size={13}/></StudioButton>
        <StudioButton size="sm" variant="primary" onClick={() => setPlaying(!playing)}>{playing ? <Pause size={13}/> : <Play size={13}/>}{playing ? 'Pause' : 'Play'}</StudioButton>
        <StudioButton size="sm" variant="ghost" aria-label="Next key" onClick={() => jump(1)}><ChevronRight size={13}/></StudioButton>
        <span className="md__sep"/>
        {!doc.root && <StudioButton size="sm" onClick={() => setDoc(addRootPath(doc))}>+ Root path</StudioButton>}
        <StudioSelect aria-label="Target role" value={role} onChange={e => setRole(e.target.value)}>{HUMANOID_EFFECTOR_ROLES.map(r => <option key={r} value={r}>{r}</option>)}</StudioSelect>
        <StudioButton size="sm" onClick={() => {
          const base = sample?.root?.position ?? [0, 0, 0];
          const next = addEffector(doc, role, time, [base[0], role.endsWith('Foot') ? 0.1 : role === 'Head' ? 1.65 : role === 'Hips' ? 0.95 : 1.1, base[2] + 0.35]);
          setDoc(next, { lane: 'effector:' + next.effectors![next.effectors!.length - 1].id, item: 0 });
        }}>+ Target</StudioButton>
        {selectedTrack && <StudioButton size="sm" onClick={() => { const r = addEffectorKey(doc, lane!.track!, time); setDoc(r.doc, { lane: lane!.id, item: r.index }); }}>+ Key at playhead</StudioButton>}
        <StudioButton size="sm" onClick={() => { const r = addKeyPose(doc, time, 'Hips'); setDoc(r.doc, { lane: 'keyPoses', item: r.index }); }}>+ Key pose</StudioButton>
        <StudioButton size="sm" onClick={() => { const next = addPrompt(doc, time, 'walk forward'); setDoc(next, { lane: 'prompts', item: next.prompts!.findIndex(p => p.start === snap(Math.min(time, Math.max(0, doc.duration - 1 / doc.fps)), doc.fps)) }); }}>+ Prompt</StudioButton>
        <StudioButton size="sm" onClick={() => edit(d => { (d.notifies ??= []).push({ t: snap(time, d.fps), name: 'event' }); d.notifies.sort((a, b) => a.t - b.t); })}>+ Event</StudioButton>
      </div>
      <SequencerTimeline label={'Sequence ' + seqName} lanes={laneList} duration={doc.duration} fps={doc.fps} time={time} selection={selection}
        onScrub={t => { setPlaying(false); setTime(t); }} onSelect={setSelection} onNudge={nudge} onDelete={remove}/>
      <div className="md__generate">
        <h4>Generate <small>{dirty ? 'save the sequence first' : 'runs the provider on the skeleton model and writes a clip'}</small></h4>
        <div className="md__genrow">
          <label className="md__row md__row--inline"><span>Clip</span><StudioInput aria-label="Clip id" value={clipId} onChange={e => setClipId(e.target.value)}/></label>
          <StudioButton size="sm" onClick={() => void generate(true)} disabled={dirty || busy || !doc.skeleton}>Check (dry run)</StudioButton>
          <StudioButton size="sm" variant="primary" onClick={() => void generate(false)} disabled={dirty || busy || !doc.skeleton}>Write clip</StudioButton>
          {report && !report.dryRun && <StudioButton size="sm" variant="ghost" onClick={() => showPanel('animation')}>Open in Animation</StudioButton>}
        </div>
        {report && <ReportView report={report}/>}
      </div>
    </>}
  </div>
  </StudioPanel>;

  function inspector() {
    if (!doc || !lane || !selection) return null;
    const i = selection.item;
    const del = <StudioButton size="sm" variant="danger" onClick={() => remove(selection)}>Delete</StudioButton>;
    const timeRow = (label: string, v: number, set: (d: MotionDoc, t: number) => void) =>
      <Row label={label}><Num label={label} value={v} min={0} max={doc.duration} step={1 / doc.fps} onCommit={t => edit(d => set(d, snap(t, d.fps)))}/></Row>;
    switch (lane.kind) {
    case 'root': {
      const root = doc.root!; const k = root.timing![i];
      return <><h4>Root path {del}</h4>
        {k && timeRow('Key time', k.t, (d, t) => { d.root!.timing![i].t = t; })}
        {k && <Row label="Distance (m)"><Num label="Distance" value={k.d} min={0} onCommit={v => edit(d => { d.root!.timing![i].d = v; })}/></Row>}
        <Row label="Curve"><StudioSelect aria-label="Path interpolation" value={root.interpolation ?? 'catmullRom'} onChange={e => { const v = e.target.value as 'linear' | 'catmullRom'; edit(d => { d.root!.interpolation = v; }); }}>
          <option value="catmullRom">Smooth (Catmull-Rom)</option><option value="linear">Linear</option></StudioSelect></Row>
        <Row label="Facing"><StudioSelect aria-label="Facing" value={root.facing ?? 'path'} onChange={e => { const v = e.target.value as 'path' | 'fixed' | 'lookAt'; edit(d => { d.root!.facing = v; if (v === 'lookAt' && !d.root!.lookAt) d.root!.lookAt = [0, 0, 0]; }); }}>
          <option value="path">Along the path</option><option value="fixed">Fixed yaw</option><option value="lookAt">Look at a point</option></StudioSelect></Row>
        {root.facing === 'lookAt' && <VecRow label="Look at" value={root.lookAt ?? [0, 0, 0]} onCommit={v => edit(d => { d.root!.lookAt = v; })}/>}
        <StudioCheckbox label="Closed loop" checked={!!root.closed} onChange={e => { const v = e.target.checked; edit(d => { d.root!.closed = v; }); }}/>
        {root.path.map((p, n) => <VecRow key={n} label={'Point ' + (n + 1)} value={p} onCommit={v => edit(d => { d.root!.path[n] = v; })}/>)}
        <div className="md__btns">
          <StudioButton size="sm" onClick={() => setDoc(addPathPoint(doc))}>+ Point</StudioButton>
          {root.path.length > 2 && <StudioButton size="sm" variant="ghost" onClick={() => edit(d => { d.root!.path.pop(); })}>− Last point</StudioButton>}
          <StudioButton size="sm" variant="ghost" onClick={() => edit(d => { (d.root!.timing ??= []).push({ t: snap(Math.min(d.duration, Math.max(0, (sample?.root ? time : 0))), d.fps), d: sample?.root?.distance ?? 0 }); d.root!.timing!.sort((a, b) => a.t - b.t); })}>+ Timing key</StudioButton>
          <StudioButton size="sm" variant="ghost" onClick={() => edit(d => { delete d.root; })}>Remove path</StudioButton>
        </div></>;
    }
    case 'effector': {
      const e = selectedTrack!; const k = effectorKey;
      if (!k) return null;
      return <><h4>Target · {e.id} {del}</h4>
        <Row label="Role"><StudioSelect aria-label="Effector role" value={e.role ?? ''} onChange={ev => { const v = ev.target.value; edit(d => { const t = d.effectors![lane.track!]; t.role = v || undefined; }); }}>
          {!e.role && <option value="">(bone {e.bone})</option>}{HUMANOID_EFFECTOR_ROLES.map(r => <option key={r} value={r}>{r}</option>)}</StudioSelect></Row>
        <Row label="Space"><StudioSelect aria-label="Target space" value={e.space ?? 'world'} onChange={ev => { const v = ev.target.value as 'world' | 'root'; edit(d => { d.effectors![lane.track!].space = v; }); }}>
          <option value="world">World</option><option value="root">Relative to root</option></StudioSelect></Row>
        <Row label="Fade (s)"><Num label="Fade" value={e.fade ?? 0} min={0} max={doc.duration} onCommit={v => edit(d => { d.effectors![lane.track!].fade = v; })}/></Row>
        {timeRow('Key time', k.t, (d, t) => { const keys = d.effectors![lane.track!].keys; keys[i].t = t; keys.sort((a, b) => a.t - b.t); })}
        <VecRow label="Position" value={k.position} onCommit={v => edit(d => { d.effectors![lane.track!].keys[i].position = v; })}/>
        <Row label="Weight"><Num label="Weight" value={k.weight ?? 1} min={0} max={1} step={0.05} onCommit={v => edit(d => { d.effectors![lane.track!].keys[i].weight = v; })}/></Row>
        <StudioCheckbox label="Contact (hold until the next key)" checked={!!k.contact} onChange={ev => { const v = ev.target.checked; edit(d => { d.effectors![lane.track!].keys[i].contact = v; }); }}/>
        {sample?.root && <div className="md__btns"><StudioButton size="sm" variant="ghost" onClick={() => edit(d => { const r = sample.root!.position; const key = d.effectors![lane.track!].keys[i]; key.position = [r[0], key.position[1], r[2] + 0.35]; })}>Snap in front of the root</StudioButton></div>}
      </>;
    }
    case 'keyPose': {
      const k = doc.keyPoses![i];
      return <><h4>Key pose · {k.id} {del}</h4>
        {timeRow('Time', k.t, (d, t) => { d.keyPoses![i].t = t; d.keyPoses!.sort((a, b) => a.t - b.t); })}
        <Row label="Hold (s)"><Num label="Hold" value={k.hold ?? 0} min={0} max={doc.duration} onCommit={v => edit(d => { d.keyPoses![i].hold = v || undefined; })}/></Row>
        <Row label="From clip"><StudioInput aria-label="Source clip" value={k.sourceClip ?? ''} placeholder="clip id (optional)" onChange={ev => { const v = ev.target.value; edit(d => { d.keyPoses![i].sourceClip = v || undefined; }); }}/></Row>
        {k.sourceClip && <Row label="Clip time (s)"><Num label="Source time" value={k.sourceTime ?? 0} min={0} onCommit={v => edit(d => { d.keyPoses![i].sourceTime = v; })}/></Row>}
        <p className="ptp__hint">{(k.bones ?? []).length} bone rotation(s): {(k.bones ?? []).map(b => b.bone).join(', ') || '—'}. Bone rotations are edited through the motion_set operation for now.</p>
      </>;
    }
    case 'prompt': {
      const p = doc.prompts![i];
      return <><h4>Prompt {del}</h4>
        {timeRow('Start', p.start, (d, t) => { d.prompts![i].start = Math.min(t, d.prompts![i].end - 1 / d.fps); })}
        {timeRow('End', p.end, (d, t) => { d.prompts![i].end = Math.max(t, d.prompts![i].start + 1 / d.fps); })}
        <Row label="Text"><StudioInput aria-label="Prompt text" value={p.text} onChange={ev => { const v = ev.target.value; edit(d => { d.prompts![i].text = v; }); }}/></Row>
        <p className="ptp__hint">Providers that understand text use prompts; the built-in provider ignores them.</p>
      </>;
    }
    case 'clip': {
      const c = doc.clips![i];
      return <><h4>Reference clip {del}</h4>
        <Row label="Clip"><StudioInput aria-label="Reference clip" value={c.clip} onChange={ev => { const v = ev.target.value; edit(d => { d.clips![i].clip = v; }); }}/></Row>
        {timeRow('Start', c.start, (d, t) => { d.clips![i].start = t; })}
        <Row label="Speed"><Num label="Speed" value={c.speed ?? 1} min={0.05} max={10} step={0.05} onCommit={v => edit(d => { d.clips![i].speed = v; })}/></Row>
        <Row label="Weight"><Num label="Clip weight" value={c.weight ?? 1} min={0} max={1} step={0.05} onCommit={v => edit(d => { d.clips![i].weight = v; })}/></Row>
        <StudioCheckbox label="Loop" checked={!!c.loop} onChange={ev => { const v = ev.target.checked; edit(d => { d.clips![i].loop = v; }); }}/>
      </>;
    }
    case 'notify': {
      const n = doc.notifies![i];
      return <><h4>Event {del}</h4>
        {timeRow('Time', n.t, (d, t) => { d.notifies![i].t = t; d.notifies!.sort((a, b) => a.t - b.t); })}
        <Row label="Name"><StudioInput aria-label="Event name" value={n.name} onChange={ev => { const v = ev.target.value; edit(d => { d.notifies![i].name = v; }); }}/></Row>
      </>;
    }
    }
  }
}

function ReportView({ report }: { report: Report }) {
  const failed = report.constraints.filter(c => !c.met);
  return <div className="md__report">
    <StudioAlert tone={failed.length ? 'warning' : 'success'} title={report.dryRun ? 'Dry run' : report.summary ?? 'Clip written'}>
      {report.keys} keys · effector error ≤ {fmt(report.maxEffectorError, 3)} m · key pose ≤ {fmt(report.maxKeyPoseError, 3)} rad · root ≤ {fmt(report.maxRootError, 3)} m
      {failed.length ? ` · ${failed.length} constraint(s) not met` : ' · all constraints met'}
      {report.audited ? ' · measured by Studio (provider reports are not trusted)' : ''}
    </StudioAlert>
    {!!report.constraints.length && <table className="md__table">
      <thead><tr><th>Constraint</th><th>Time</th><th>Error</th><th>Met</th></tr></thead>
      <tbody>{report.constraints.map((c, i) => <tr key={i} className={c.met ? '' : 'is-bad'}><td>{c.kind} · {c.id}</td><td>{fmt(c.time)} s</td><td>{fmt(c.error, 3)}</td><td>{c.met ? 'yes' : 'no'}</td></tr>)}</tbody>
    </table>}
  </div>;
}
