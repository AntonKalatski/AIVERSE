import { useEffect, useMemo, useRef, useState } from 'react';
import { Camera, CameraOff, Circle, Pause, Play, Square } from 'lucide-react';
import { StudioAlert, StudioBadge, StudioButton, StudioCheckbox, StudioEmptyState, StudioInput, StudioPanel, StudioSection, StudioSelect } from '../ui';
import { invoke } from '../bridge';
import type { StudioPanel as PanelId } from '../nestedDock';
import SequencerTimeline from './SequencerTimeline';
import {
  bones, captureLanes, captureScale, confidenceBand, frameAt, joint, pictureTime, projector, videoRange, recordingDocument, validCaptureName,
  type CaptureFrameData, type CaptureSummary, type Contacts, type RecordedPicture,
} from './videoMocapModel';
import './ToolPanel.css';
import './ProjectToolPanels.css';
import './VideoMocapPanel.css';

const message = (e: unknown) => e instanceof Error ? e.message : String(e);
// eslint-disable-next-line @typescript-eslint/no-explicit-any
type OpResult = any;
const op = async (project: string, name: string, params: Record<string, unknown> = {}): Promise<OpResult> =>
  (await invoke('studio.op', { expectedProject: project, op: name, params })).result;

interface Loaded { summary: CaptureSummary; frames: CaptureFrameData[]; joints: string[]; parents: number[]; contacts?: Contacts }
interface Picture { image: string; time: number; width: number; height: number }
const fmt = (v: number, d = 2) => (Number.isFinite(v) ? v : 0).toFixed(d);
const W = 360, H = 270;
const PRESETS = ['rtmpose-coco17', 'rtmpose-halpe26', 'rtmw-wholebody133', 'vitpose-coco17'];

/** Video mocap (MIMIC): captures in mocap/*.landmarks.json — import or estimate keypoints, check them over the video,
 *  clean / lift / ground them, solve onto a model and add the clip to a Motion Director sequence. A webcam preview
 *  runs the same in-engine estimator picture by picture and can record into a capture. */
export default function VideoMocapPanel({ projectPath, showPanel }: { projectPath: string; showPanel: (p: PanelId) => void }) {
  const [names, setNames] = useState<string[]>([]);
  const [models, setModels] = useState<string[]>([]);
  const [sequences, setSequences] = useState<string[] | null>(null);
  const [loaded, setLoaded] = useState<Loaded | null>(null);
  const [time, setTime] = useState(0);
  const [playing, setPlaying] = useState(false);
  const [picture, setPicture] = useState<Picture | null>(null);
  const [videoPath, setVideoPath] = useState('');
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState('');
  const [notice, setNotice] = useState('');
  // Get keypoints.
  const [newName, setNewName] = useState('');
  const [importFile, setImportFile] = useState('');
  const [modelPath, setModelPath] = useState('');
  const [rangeStart, setRangeStart] = useState('0');
  const [rangeEnd, setRangeEnd] = useState('');
  const [stride, setStride] = useState('1');
  const [limit, setLimit] = useState('');
  const [preset, setPreset] = useState(PRESETS[0]);
  // Process.
  const [live, setLive] = useState(false);
  const [height, setHeight] = useState(1.7);
  const [report, setReport] = useState<OpResult>(null);
  // Solve.
  const [model, setModel] = useState('');
  const [clip, setClip] = useState('');
  const [rootMotion, setRootMotion] = useState('full');
  const [sequence, setSequence] = useState('');
  const [solved, setSolved] = useState<OpResult>(null);

  const refresh = () => op(projectPath, 'mocap_list').then(r => setNames(r.captures ?? []));
  useEffect(() => {
    if (!projectPath) return;
    void refresh().catch(e => setError(message(e)));
    void op(projectPath, 'modeling_list').then(r => setModels(r.models ?? [])).catch(() => setModels([]));
    void op(projectPath, 'motion_list').then(r => setSequences(r.sequences ?? [])).catch(() => setSequences(null));
  }, [projectPath]);

  const openReq = useRef(0);
  const open = async (name: string) => {
    const request = ++openReq.current;
    setPlaying(false); setError(''); setReport(null); setSolved(null); setPicture(null);
    try {
      const head = await op(projectPath, 'mocap_get', { name, contacts: true });
      const frames: CaptureFrameData[] = [];
      let joints: string[] = [], parents: number[] = [];
      for (let from = 0; from < head.frames; from += 600) {   // the op returns at most 600 frames per call
        const r = await op(projectPath, 'mocap_get', { name, from, count: 600 });
        frames.push(...(r.frameData ?? [])); joints = r.joints ?? joints; parents = r.parents ?? parents;
      }
      if (request !== openReq.current) return;
      setLoaded({ summary: head as CaptureSummary, frames, joints, parents, contacts: head.contacts });
      setVideoPath(v => head.meta?.video ?? v); setTime(0); setClip(name);
    } catch (e) { if (request === openReq.current) setError(message(e)); }
  };

  const scale = useMemo(() => captureScale(loaded?.frames ?? []), [loaded]);
  // Playback at the capture's own rate.
  useEffect(() => {
    if (!playing || !loaded) return;
    const start = performance.now() - time * 1000;
    let id = 0;
    const tick = () => {
      const t = (performance.now() - start) / 1000;
      if (t >= scale.duration) { setTime(scale.duration); setPlaying(false); return; }
      setTime(t); id = requestAnimationFrame(tick);
    };
    id = requestAnimationFrame(tick);
    return () => cancelAnimationFrame(id);
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [playing, loaded, scale]);

  const summary = loaded?.summary;
  const frameIndex = loaded ? frameAt(time, loaded.frames) : 0;
  const frame = loaded?.frames[frameIndex];
  const lanes = useMemo(() => loaded ? captureLanes(loaded.frames, loaded.summary.fps, loaded.contacts) : [], [loaded]);
  const sourceTime = frame && summary?.space === 'image' ? pictureTime(frame) : undefined;

  // Fetch only the exact sampled picture. Invalidate pending requests on play, scrub or source change.
  useEffect(() => {
    setPicture(null);
    if (sourceTime === undefined || !videoPath || playing) return;
    let active = true;
    const timer = setTimeout(() => {
      op(projectPath, 'mocap_frame', { video: videoPath, time: sourceTime, maxSize: 640 })
        .then(r => { if (active) setPicture({ image: r.image, time: r.time, width: r.sourceWidth, height: r.sourceHeight }); })
        .catch(e => { if (active) setError(message(e)); });
    }, 120);
    return () => { active = false; clearTimeout(timer); };
  }, [sourceTime, videoPath, playing, projectPath]);

  const run = async (fn: () => Promise<void>) => {
    setBusy(true); setError(''); setNotice('');
    try { await fn(); } catch (e) { setError(message(e)); } finally { setBusy(false); }
  };
  const importKeypoints = () => run(async () => {
    if (!validCaptureName(newName)) throw new Error('Capture names use letters, digits, "-" and "_".');
    const r = await op(projectPath, 'mocap_import', { name: newName, file: importFile });
    setNotice(r.summary); await refresh(); await open(newName);
  });
  const estimate = () => run(async () => {
    if (!validCaptureName(newName)) throw new Error('Capture names use letters, digits, "-" and "_".');
    const r = await op(projectPath, 'mocap_estimate', { name: newName, video: videoPath, ...videoRange(rangeStart, rangeEnd, stride, limit), estimator: 'neural', options: { model: modelPath, preset } });
    setNotice(r.summary); await refresh(); await open(newName);
  });
  const process = () => run(async () => {
    if (!loaded) return;
    const r = await op(projectPath, 'mocap_process', { name: loaded.summary.name, clean: { live }, lift: { subjectHeight: height } });
    setReport(r); await open(loaded.summary.name); setReport(r);
  });
  const solve = (dryRun: boolean) => run(async () => {
    if (!loaded || !model) return;
    const params: Record<string, unknown> = { name: loaded.summary.name, model, clip: clip || loaded.summary.name, rootMotion, dryRun };
    if (!dryRun) {
      params.expectedModelRevision = Number((await op(projectPath, 'modeling_get', { name: model })).revision);
      if (sequence) { params.sequence = sequence; params.expectedSequenceRevision = Number((await op(projectPath, 'motion_get', { name: sequence })).revision); }
    }
    setSolved(await op(projectPath, 'mocap_solve', params));
  });

  if (!projectPath) return <StudioPanel title="Video mocap"><StudioEmptyState title="No project" description="Open a project to capture motion from video."/></StudioPanel>;

  return <StudioPanel title="Video mocap" subtitle={summary ? `${summary.name} · ${summary.space === 'image' ? '2D picture' : '3D world'} · ${summary.frames} frames` : 'Animation from ordinary video'} flush className="vm-panel">
    <div className="ptp vm">
      <div className="ptp__edhead vm__head">
        <div className="tbrush__chips">{names.map(n => <button key={n} type="button" className={n === summary?.name ? 'is-on' : ''} onClick={() => void open(n)}>{n}</button>)}</div>
      </div>
      {error && <StudioAlert tone="danger" title="Video mocap">{error}</StudioAlert>}
      {notice && <StudioAlert tone="success">{notice}</StudioAlert>}

      <StudioSection title="Get keypoints">
        <div className="vm__grid">
          <label className="vm__row"><span>Capture name</span><StudioInput aria-label="New capture name" placeholder="walk_take1" value={newName} onChange={e => setNewName(e.target.value)}/></label>
          <label className="vm__row"><span>Keypoint file</span><StudioInput aria-label="Keypoint file" placeholder="capture/walk.json" value={importFile} onChange={e => setImportFile(e.target.value)}/></label>
          <div className="vm__btns"><StudioButton size="sm" onClick={() => void importKeypoints()} disabled={busy || !importFile}>Import file</StudioButton></div>
          <label className="vm__row"><span>Video</span><StudioInput aria-label="Project video" placeholder="video/take1.mp4" value={videoPath} onChange={e => setVideoPath(e.target.value)}/></label>
          <label className="vm__row"><span>Pose model</span><StudioInput aria-label="Pose model file" placeholder="models/rtmpose.onnx" value={modelPath} onChange={e => setModelPath(e.target.value)}/></label>
          <label className="vm__row"><span>Layout</span><StudioSelect aria-label="Model layout" value={preset} onChange={e => setPreset(e.target.value)}>{PRESETS.map(p => <option key={p} value={p}>{p}</option>)}</StudioSelect></label>
          <label className="vm__row"><span>Start (s)</span><StudioInput aria-label="Video start in seconds" type="number" min={0} step="any" value={rangeStart} onChange={e => setRangeStart(e.target.value)}/></label>
          <label className="vm__row"><span>End (s)</span><StudioInput aria-label="Video end in seconds" type="number" min={0} step="any" placeholder="End of video" value={rangeEnd} onChange={e => setRangeEnd(e.target.value)}/></label>
          <label className="vm__row"><span>Frame step</span><StudioInput aria-label="Frame step" type="number" min={1} step={1} value={stride} onChange={e => setStride(e.target.value)}/></label>
          <label className="vm__row"><span>Frame limit</span><StudioInput aria-label="Frame limit" type="number" min={0} step={1} placeholder="All" value={limit} onChange={e => setLimit(e.target.value)}/></label>
          <div className="vm__btns"><StudioButton size="sm" variant="primary" onClick={() => void estimate()} disabled={busy || !videoPath || !modelPath}>Estimate from video</StudioButton></div>
        </div>
        <p className="vm__hint">Files are paths inside the project. External estimators (MediaPipe: <code>tools/mocap/mediapipe_landmarks.py</code>) write a keypoint file to import.</p>
      </StudioSection>

      {loaded && summary && frame && <>
        <div className="vm__body">
          <figure className="vm__overlay">
            <svg viewBox={`0 0 ${W} ${H}`} role="img" aria-label={`Keypoints at ${fmt(time)} seconds`}>
              {picture && !playing && summary.space === 'image' && <image href={picture.image} x={0} y={0} width={W} height={H} preserveAspectRatio="xMidYMid meet"/>}
              <Skeleton summary={summary} frames={loaded.frames} frame={frame} parents={loaded.parents}/>
            </svg>
            <figcaption className="ptp__meta">
              {fmt(time)} s · frame {frameIndex + 1}/{loaded.frames.length}
              {summary.space === 'world' ? ' · camera view (metres)' : picture ? ` · picture ${fmt(picture.time)} s` : videoPath ? '' : ' · set a video to see the picture'}
            </figcaption>
          </figure>
          <div className="vm__side">
            <h4>Capture</h4>
            <dl className="vm__facts">
              <dt>Source</dt><dd>{summary.meta?.detected ?? summary.source}{summary.meta?.estimator ? ' · ' + summary.meta.estimator : ''}</dd>
              <dt>Rate</dt><dd>{fmt(summary.fps, 1)} fps · {fmt(scale.duration)} s</dd>
              {summary.meta?.start !== undefined && <><dt>Source range</dt><dd>{summary.meta.start} s – {summary.meta.end === undefined ? 'end' : summary.meta.end + ' s'} · step {summary.meta.stride ?? 1}</dd></>}
              <dt>Steps</dt><dd>{summary.meta?.steps?.length ? summary.meta.steps.join(' → ') : 'none yet'}</dd>
              <dt>Face</dt><dd>{summary.face ? 'blendshape track' : 'no'}</dd>
            </dl>
            <h4>Joints <small>confidence now · share of frames</small></h4>
            <ul className="vm__joints">{loaded.joints.map((name, j) => <li key={name} className={'vm__joint vm__joint--' + confidenceBand(frame.c[j] ?? 0)}>
              <span>{name}</span><b>{fmt((frame.c[j] ?? 0) * 100, 0)}%</b><i>{fmt((summary.coverage?.[name] ?? 0) * 100, 0)}%</i></li>)}</ul>
          </div>
        </div>
        <div className="vm__transport">
          <StudioButton size="sm" variant="primary" onClick={() => { if (time >= scale.duration) setTime(0); setPlaying(!playing); }}>{playing ? <Pause size={13}/> : <Play size={13}/>}{playing ? 'Pause' : 'Play'}</StudioButton>
        </div>
        <SequencerTimeline label={'Capture ' + summary.name} lanes={lanes} duration={scale.duration} fps={summary.fps} time={time}
          samples={{ ...scale, value: frameIndex }} selection={null}
          onScrub={t => { setPlaying(false); setTime(t); }} onSelect={sel => { if (sel) { const item = lanes.find(l => l.id === sel.lane)?.items[sel.item]; if (item) { setPlaying(false); setTime(item.start); } } }}/>

        <StudioSection title="Clean up">
          <div className="vm__genrow">
            <StudioCheckbox label="Live filter (One Euro) instead of offline smoothing" checked={live} onChange={e => setLive(e.target.checked)}/>
            {summary.space === 'image' && <label className="vm__row vm__row--inline"><span>Subject height (m)</span>
              <StudioInput type="number" aria-label="Subject height" min={0.4} max={2.9} step={0.01} value={height} onChange={e => setHeight(Number(e.target.value))}/></label>}
            <StudioButton size="sm" variant="primary" onClick={() => void process()} disabled={busy}>{summary.space === 'image' ? 'Clean, lift to 3D, fix feet' : 'Clean and fix feet'}</StudioButton>
          </div>
          {report && <ProcessReport report={report}/>}
        </StudioSection>

        <StudioSection title="Put on a model">
          {summary.space === 'image' ? <p className="vm__hint">This capture is still 2D. Run Clean up first to lift it to 3D.</p> : <>
            <div className="vm__genrow">
              <label className="vm__row vm__row--inline"><span>Model</span><StudioSelect aria-label="Target model" value={model} onChange={e => setModel(e.target.value)}>
                <option value="">—</option>{models.map(m => <option key={m} value={m}>{m}</option>)}</StudioSelect></label>
              <label className="vm__row vm__row--inline"><span>Clip</span><StudioInput aria-label="Clip id" value={clip} onChange={e => setClip(e.target.value)}/></label>
              <label className="vm__row vm__row--inline"><span>Root</span><StudioSelect aria-label="Root motion" value={rootMotion} onChange={e => setRootMotion(e.target.value)}>
                <option value="full">Moves through the scene</option><option value="inPlace">In place</option><option value="none">No root</option></StudioSelect></label>
              {sequences && <label className="vm__row vm__row--inline"><span>Sequence</span><StudioSelect aria-label="Motion Director sequence" value={sequence} onChange={e => setSequence(e.target.value)}>
                <option value="">(none)</option>{sequences.map(s => <option key={s} value={s}>{s}</option>)}</StudioSelect></label>}
            </div>
            <div className="vm__btns">
              <StudioButton size="sm" onClick={() => void solve(true)} disabled={busy || !model}>Check (dry run)</StudioButton>
              <StudioButton size="sm" variant="primary" onClick={() => void solve(false)} disabled={busy || !model}>Write clip</StudioButton>
              {solved && !solved.dryRun && <StudioButton size="sm" variant="ghost" onClick={() => showPanel('animation')}>Open in Animation</StudioButton>}
              {solved && !solved.dryRun && sequence && <StudioButton size="sm" variant="ghost" onClick={() => showPanel('motion_director')}>Open sequence</StudioButton>}
            </div>
            {solved && <p className="vm__report">{solved.dryRun ? 'Dry run: ' : ''}{solved.frames} frames, {solved.keys} keys, scale {fmt(solved.scale, 3)}
              {solved.missingRoles?.length ? <> · <StudioBadge tone="warning">not driven: {solved.missingRoles.join(', ')}</StudioBadge></> : ''}</p>}
          </>}
        </StudioSection>
      </>}

      <Webcam projectPath={projectPath} modelPath={modelPath} preset={preset} onSaved={async name => { await refresh(); await open(name); }} onError={setError}/>
      <EngineCamera projectPath={projectPath} modelPath={modelPath} preset={preset} onSaved={async name => { await refresh(); await open(name); }} onError={setError}/>
    </div>
  </StudioPanel>;
}

function Skeleton({ summary, frames, frame, parents }: { summary: CaptureSummary; frames: CaptureFrameData[]; frame: CaptureFrameData; parents: number[] }) {
  const project = useMemo(() => projector(summary, frames, W, H, frame), [summary, frames, frame]);
  const edges = useMemo(() => bones(parents), [parents]);
  const pts = frame.c.map((_, j) => { const [x, y] = joint(frame, j); return project(x, y); });
  return <g className="vm__skel">
    {edges.map(([a, b]) => frame.c[a] > 0 && frame.c[b] > 0 &&
      <line key={a} x1={pts[a][0]} y1={pts[a][1]} x2={pts[b][0]} y2={pts[b][1]} className={'vm__bone vm__bone--' + confidenceBand(Math.min(frame.c[a], frame.c[b]))}/>)}
    {pts.map(([x, y], j) => frame.c[j] > 0 && <circle key={j} cx={x} cy={y} r={3} className={'vm__pt vm__pt--' + confidenceBand(frame.c[j])}/>)}
  </g>;
}

function ProcessReport({ report }: { report: OpResult }) {
  return <ul className="vm__steps">
    {report.clean && <li>Clean: jitter {fmt(report.clean.jitterBefore, 4)} → {fmt(report.clean.jitterAfter, 4)}, {report.clean.filled} gaps filled, {report.clean.rejected} outliers removed{report.clean.missing ? `, ${report.clean.missing} still missing` : ''}</li>}
    {report.lift && <li>Lift to 3D: mean distance {fmt(report.lift.meanDepth)} m, focal {fmt(report.lift.focalPixels, 0)} px{report.lift.mirrored ? ', facing flipped' : ''}</li>}
    {report.feet && <li>Feet: {report.feet.groundOk ? 'ground found' : <StudioBadge tone="warning">ground not found</StudioBadge>}, {report.feet.contactSegments} contacts,
      slide {fmt(report.feet.slideBefore, 3)} → {fmt(report.feet.slideAfter, 3)} m/s, penetration {fmt(report.feet.penetration, 3)} m{report.feet.hipCentred ? ', root path rebuilt from steps' : ''}</li>}
  </ul>;
}

/** Webcam preview: pictures go to the engine's estimator (mocap_estimate_picture) at a few per second; a recording is
 *  saved as a capture through mocap_import. The camera is opened only after the button press and closed on unmount. */
function Webcam({ projectPath, modelPath, preset, onSaved, onError }: { projectPath: string; modelPath: string; preset: string; onSaved: (name: string) => Promise<void>; onError: (e: string) => void }) {
  const video = useRef<HTMLVideoElement>(null);
  const stream = useRef<MediaStream | null>(null);
  const [on, setOn] = useState(false);
  const [points, setPoints] = useState<[number, number, number][]>([]);
  const [size, setSize] = useState<[number, number]>([320, 240]);
  const [recording, setRecording] = useState(false);
  const [take, setTake] = useState<RecordedPicture[]>([]);
  const [set, setSet] = useState('');
  const [name, setName] = useState('webcam_take');
  const [rate, setRate] = useState(0);
  const rec = useRef<{ on: boolean; start: number; pictures: RecordedPicture[] }>({ on: false, start: 0, pictures: [] });

  const stop = () => { stream.current?.getTracks().forEach(t => t.stop()); stream.current = null; setOn(false); setPoints([]); };
  useEffect(() => stop, []);
  const start = async () => {
    if (!modelPath) { onError('Choose a pose model file (Get keypoints) for the webcam preview.'); return; }
    try {
      stream.current = await navigator.mediaDevices.getUserMedia({ video: { width: 640, height: 480 }, audio: false });
      if (video.current) { video.current.srcObject = stream.current; await video.current.play(); }
      setOn(true);
    } catch (e) { onError('Camera: ' + message(e)); }
  };
  useEffect(() => {
    if (!on) return;
    let live = true, count = 0;
    const canvas = document.createElement('canvas');
    const began = performance.now();
    const loop = async (reset: boolean) => {
      while (live && video.current && video.current.videoWidth) {
        const v = video.current, k = Math.min(1, 320 / Math.max(v.videoWidth, v.videoHeight));
        canvas.width = Math.round(v.videoWidth * k); canvas.height = Math.round(v.videoHeight * k);
        canvas.getContext('2d')!.drawImage(v, 0, 0, canvas.width, canvas.height);
        const t = performance.now();
        try {
          const r = await op(projectPath, 'mocap_estimate_picture', { image: canvas.toDataURL('image/jpeg', 0.8), estimator: 'neural', options: { model: modelPath, preset }, session: 'studio-webcam', reset });
          reset = false;
          if (!live) return;
          setSize([r.width, r.height]); setSet(r.set); setPoints(r.person ? r.points : []);
          if (rec.current.on) rec.current.pictures.push({ t: (t - rec.current.start) / 1000, landmarks: r.person ? r.landmarks : [] });
          ++count; setRate(count / ((performance.now() - began) / 1000));
        } catch (e) { onError(message(e)); stop(); return; }
      }
    };
    void loop(true);
    return () => { live = false; };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [on, modelPath, preset, projectPath]);

  const toggleRecord = () => {
    if (!recording) { rec.current = { on: true, start: performance.now(), pictures: [] }; setTake([]); setRecording(true); return; }
    rec.current.on = false; setTake(rec.current.pictures); setRecording(false);
  };
  const save = async () => {
    if (!validCaptureName(name)) { onError('Capture names use letters, digits, "-" and "_".'); return; }
    const duration = take.length > 1 ? take[take.length - 1].t - take[0].t : 1;
    const fps = Math.max(1, Math.round((take.length - 1) / Math.max(duration, 1e-3)));
    try { await op(projectPath, 'mocap_import', { name, document: recordingDocument(set, fps, size[0], size[1], take) }); setTake([]); await onSaved(name); }
    catch (e) { onError(message(e)); }
  };
  const [w, h] = size;
  return <StudioSection title="Webcam" actions={on
    ? <StudioButton size="sm" variant="ghost" onClick={stop}><CameraOff size={13}/>Stop camera</StudioButton>
    : <StudioButton size="sm" onClick={() => void start()}><Camera size={13}/>Start camera</StudioButton>}>
    {!on && !take.length && <p className="vm__hint">Live preview through the same in-engine pose model, a few pictures per second. Recordings become captures.</p>}
    {on && <div className="vm__cam">
      <div className="vm__camview" style={{ aspectRatio: `${w} / ${h}` }}>
        <video ref={video} muted playsInline aria-label="Webcam"/>
        <svg viewBox={`0 0 ${w} ${h}`} aria-hidden="true">{points.map(([x, y, c], j) => c > 0 && <circle key={j} cx={x} cy={y} r={3} className={'vm__pt vm__pt--' + confidenceBand(c)}/>)}</svg>
      </div>
      <div className="vm__btns">
        <StudioButton size="sm" variant={recording ? 'danger' : 'primary'} onClick={toggleRecord}>{recording ? <Square size={13}/> : <Circle size={13}/>}{recording ? 'Stop recording' : 'Record'}</StudioButton>
        <span className="vm__hint">{fmt(rate, 1)} pictures/s{points.length ? '' : ' · no person'}</span>
      </div>
    </div>}
    {!on && <video ref={video} hidden muted/>}
    {!!take.length && !recording && <div className="vm__genrow">
      <span className="vm__hint">{take.length} pictures recorded</span>
      <StudioInput aria-label="Capture name for the recording" value={name} onChange={e => setName(e.target.value)}/>
      <StudioButton size="sm" variant="primary" onClick={() => void save()}>Save as capture</StudioButton>
      <StudioButton size="sm" variant="ghost" onClick={() => setTake([])}>Discard</StudioButton>
    </div>}
  </StudioSection>;
}

/** Engine camera: the engine opens the camera itself (REEL CameraCapture: webcams, phone cameras, or a project clip
 *  replayed as a camera) and records a capture through the same pose model (mocap_record_camera). Works where the
 *  Studio web view has no camera access. */
function EngineCamera({ projectPath, modelPath, preset, onSaved, onError }: { projectPath: string; modelPath: string; preset: string; onSaved: (name: string) => Promise<void>; onError: (e: string) => void }) {
  const [cameras, setCameras] = useState<{ id: string; name: string }[] | null>(null);
  const [device, setDevice] = useState('');
  const [clip, setClip] = useState('');
  const [seconds, setSeconds] = useState(5);
  const [name, setName] = useState('camera_take');
  const [busy, setBusy] = useState(false);
  const [done, setDone] = useState('');
  const list = async () => {
    try { setCameras(((await op(projectPath, 'camera_list'))?.cameras ?? []) as { id: string; name: string }[]); }
    catch (e) { onError(message(e)); }
  };
  const record = async () => {
    if (!modelPath) { onError('Choose a pose model file (Get keypoints) to record from a camera.'); return; }
    if (!validCaptureName(name)) { onError('Capture names use letters, digits, "-" and "_".'); return; }
    setBusy(true); setDone('');
    try {
      const r = await op(projectPath, 'mocap_record_camera', { name, device: device === 'file' ? 'file:' + clip : device, seconds,
        options: { model: modelPath, preset } });
      setDone(r?.summary ?? ''); await onSaved(name);
    } catch (e) { onError(message(e)); }
    finally { setBusy(false); }
  };
  return <StudioSection title="Engine camera" actions={cameras === null
    ? <StudioButton size="sm" variant="ghost" onClick={() => void list()}><Camera size={13}/>Find cameras</StudioButton> : undefined}>
    {cameras === null && <p className="vm__hint">The engine records from a camera itself (or replays a project video as a camera) through the same pose model.</p>}
    {cameras !== null && <div className="vm__form">
      <label className="vm__row"><span>Camera</span><StudioSelect aria-label="Engine camera" value={device} onChange={e => setDevice(e.target.value)}>
        <option value="">First camera</option>
        {cameras.map(c => <option key={c.id} value={c.id}>{c.name || c.id}</option>)}
        <option value="file">Project video as a camera</option>
      </StudioSelect></label>
      {device === 'file' && <label className="vm__row"><span>Video</span><StudioInput aria-label="Video replayed as a camera" value={clip} placeholder="video/take.mov" onChange={e => setClip(e.target.value)}/></label>}
      <label className="vm__row"><span>Seconds</span><StudioInput aria-label="Seconds to record" type="number" min={1} max={60} value={seconds} onChange={e => setSeconds(Math.min(60, Math.max(1, Number(e.target.value) || 1)))}/></label>
      <label className="vm__row"><span>Capture</span><StudioInput aria-label="Capture name for the camera recording" value={name} onChange={e => setName(e.target.value)}/></label>
      <div className="vm__btns">
        <StudioButton size="sm" variant="primary" onClick={() => void record()} disabled={busy || (device === 'file' && !clip)}><Circle size={13}/>{busy ? `Recording ${seconds} s…` : 'Record'}</StudioButton>
        {done && <span className="vm__hint">{done}</span>}
      </div>
    </div>}
  </StudioSection>;
}
