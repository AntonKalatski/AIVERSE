import { useCallback, useEffect, useRef, useState } from 'react';
import { Camera, Circle, Pause, Play, RefreshCw, Save, SkipBack } from 'lucide-react';
import { StudioAlert, StudioBadge, StudioButton, StudioEmptyState, StudioInput, StudioPanel, StudioSelect } from '../ui';
import { invoke } from '../bridge';
import './ToolPanel.css';
import './VideoPanel.css';

// Video (REEL): the game's video files, what is inside them (tracks, codecs, size, rotation) and whether this build
// plays them; scrub and step through the pictures, save a frame as PNG. Playback here is a preview by stepping
// video_preview a few times a second; the game itself plays through engine/video VideoPlayer. Ops: video_*
// (apps/editor/core/VideoOps.cpp). Guide: docs/video.md.
// The Camera part lists the machine's cameras (camera_list) and takes a picture from one (camera_grab), or from
// the selected video file used as a camera ("file:<path>").
// The Record part records a clip of the game (clip_record: the real game client on the start screen or a map, the
// same recorder as the player's Clip.Record key) into captures/clips and selects it in the file list.
// eslint-disable-next-line @typescript-eslint/no-explicit-any
type OpResult = any;
interface VideoFile { path: string; bytes: number }
interface Track { kind: string; codec: string; width?: number; height?: number; rotation?: number; sample_rate?: number; channels?: number; samples?: number; duration_us?: number; fps?: number; decodable?: boolean; reason?: string }
interface Info { duration_us: number; brand?: string; tracks: Track[] }
interface Picture { png_base64: string; width: number; height: number; pts_us: number; duration_us: number }
interface CameraMode { width: number; height: number; fps: number; format: string }
interface CameraDevice { id: string; name: string; facing: string; modes: CameraMode[] }
interface Clip { path: string; bytes: number; duration_us?: number; video?: string; audio?: string; width?: number; height?: number; frames?: number; png_base64?: string }
interface Shot { png_base64: string; width: number; height: number; backend: string; fps: number; out?: string }

const message = (e: unknown) => e instanceof Error ? e.message : String(e);
const op = async (project: string, name: string, params: Record<string, unknown> = {}): Promise<OpResult> =>
  (await invoke('studio.op', { expectedProject: project, op: name, params })).result;
const seconds = (us: number) => (us / 1e6).toFixed(2);
const megabytes = (b: number) => b >= 1 << 20 ? `${(b / (1 << 20)).toFixed(1)} MB` : `${Math.max(1, Math.round(b / 1024))} KB`;
const PREVIEW_STEP_US = 200000; // 5 pictures a second while previewing

export default function VideoPanel({ projectPath }: { projectPath: string }) {
  const [files, setFiles] = useState<VideoFile[]>([]);
  const [path, setPath] = useState('');
  const [info, setInfo] = useState<Info | null>(null);
  const [picture, setPicture] = useState<Picture | null>(null);
  const [time, setTime] = useState(0);
  const [playing, setPlaying] = useState(false);
  const [error, setError] = useState('');
  const [note, setNote] = useState('');
  const busy = useRef(false);

  const refresh = useCallback(async () => {
    setError('');
    try {
      const r = await op(projectPath, 'video_list');
      const list: VideoFile[] = r.videos ?? [];
      setFiles(list);
      setPath(p => p && list.some(f => f.path === p) ? p : list[0]?.path ?? '');
    } catch (e) { setError(message(e)); }
  }, [projectPath]);

  useEffect(() => { if (projectPath) void refresh(); }, [projectPath, refresh]);

  useEffect(() => {
    setInfo(null); setPicture(null); setTime(0); setPlaying(false); setNote('');
    if (!path) return;
    op(projectPath, 'video_info', { path }).then(setInfo).catch(e => setError(message(e)));
  }, [projectPath, path]);

  const wanted = useRef<number | null>(null);   // a time asked for while a preview was loading: shown next
  const show = useCallback(async (us: number) => {
    if (!path) return;
    if (busy.current) { wanted.current = us; return; }
    busy.current = true;
    try {
      for (let at: number | null = us; at !== null; at = wanted.current, wanted.current = null) {
        const p: Picture = await op(projectPath, 'video_preview', { path, time_us: Math.round(at), max_width: 640 });
        setPicture(p); setError('');
      }
    } catch (e) { setError(message(e)); setPlaying(false); }
    finally { busy.current = false; wanted.current = null; }
  }, [projectPath, path]);

  useEffect(() => { if (info) void show(time); }, [info, time, show]);

  useEffect(() => {
    if (!playing || !info) return;
    const id = window.setInterval(() => setTime(t => {
      const next = t + PREVIEW_STEP_US;
      if (next >= info.duration_us) { setPlaying(false); return t; }
      return next;
    }), PREVIEW_STEP_US / 1000);
    return () => window.clearInterval(id);
  }, [playing, info]);

  async function saveFrame() {
    if (!path || !picture) return;
    const stem = path.replace(/\.[^.]+$/, '').replace(/[^A-Za-z0-9_-]+/g, '_');
    const out = `captures/${stem}_${picture.pts_us}.png`;
    try {
      await op(projectPath, 'video_frame', { path, time_us: picture.pts_us, out });
      setNote(`Saved ${out}`);
    } catch (e) { setError(message(e)); }
  }

  if (!projectPath) return <StudioEmptyState title="No project" description="Open a game to see its video files."/>;

  const video = info?.tracks.find(t => t.kind === 'video');
  const audio = info?.tracks.find(t => t.kind === 'audio');

  return <StudioPanel title="Video" subtitle="Video files of the game: what is inside, whether this build plays them, frames" className="vid">
    <div className="vid__row">
      <label className="vid__file">File<StudioSelect value={path} onChange={e => setPath(e.target.value)} disabled={!files.length}>
        {!files.length && <option value="">No .mp4 / .mov files in the game</option>}
        {files.map(f => <option key={f.path} value={f.path}>{f.path} ({megabytes(f.bytes)})</option>)}
      </StudioSelect></label>
      <StudioButton variant="ghost" aria-label="Refresh the list" onClick={() => void refresh()}><RefreshCw size={14}/></StudioButton>
    </div>
    {error && <StudioAlert tone="danger">{error}</StudioAlert>}
    {info && <div className="vid__meta">
      <StudioBadge tone={video?.decodable ? 'success' : 'warning'}>{video?.decodable ? 'Plays in this build' : 'Needs a platform decoder'}</StudioBadge>
      <span>{seconds(info.duration_us)} s</span>
      {video && <span>{video.codec} {video.width}×{video.height}{video.fps ? ` @ ${video.fps.toFixed(1)} fps` : ''}{video.rotation ? `, turned ${video.rotation}°` : ''}</span>}
      {audio && <span>{audio.codec} {audio.sample_rate} Hz, {audio.channels} ch</span>}
      {!audio && <span>no sound</span>}
    </div>}
    {video && !video.decodable && video.reason && <StudioAlert tone="warning">{video.reason}</StudioAlert>}
    {picture && <figure className="vid__view">
      <img src={`data:image/png;base64,${picture.png_base64}`} width={picture.width} height={picture.height} alt={`Frame at ${seconds(picture.pts_us)} s`}/>
    </figure>}
    {info && <div className="vid__transport">
      <StudioButton variant="ghost" aria-label="To the start" onClick={() => { setPlaying(false); setTime(0); }}><SkipBack size={14}/></StudioButton>
      <StudioButton aria-label={playing ? 'Pause' : 'Play'} onClick={() => {
        if (!playing && time + PREVIEW_STEP_US >= info.duration_us) setTime(0);
        setPlaying(!playing);
      }}>{playing ? <Pause size={14}/> : <Play size={14}/>}</StudioButton>
      <input className="vid__scrub" type="range" min={0} max={Math.max(1, info.duration_us)} step={10000} value={time}
        aria-label="Time" onChange={e => { setPlaying(false); setTime(Number(e.target.value)); }}/>
      <span className="vid__time">{seconds(picture?.pts_us ?? time)} / {seconds(info.duration_us)}</span>
      <StudioButton onClick={() => void saveFrame()} disabled={!picture}><Save size={14}/> Save frame</StudioButton>
    </div>}
    {note && <StudioAlert tone="success">{note}</StudioAlert>}
    <RecordSection projectPath={projectPath} onRecorded={async clip => { await refresh(); setPath(clip); }}/>
    <CameraSection projectPath={projectPath} videoPath={path}/>
  </StudioPanel>;
}

function CameraSection({ projectPath, videoPath }: { projectPath: string; videoPath: string }) {
  const [cameras, setCameras] = useState<CameraDevice[]>([]);
  const [device, setDevice] = useState('');
  const [shot, setShot] = useState<Shot | null>(null);
  const [error, setError] = useState('');
  const [busy, setBusy] = useState(false);

  const list = useCallback(async () => {
    try {
      const r = await op(projectPath, 'camera_list');
      const cams: CameraDevice[] = r.cameras ?? [];
      setCameras(cams);
      setDevice(d => d || cams[0]?.id || '');
      setError('');
    } catch (e) { setError(message(e)); }
  }, [projectPath]);

  useEffect(() => { if (projectPath) void list(); }, [projectPath, list]);

  async function grab(save: boolean) {
    const id = device === 'video-file' ? `file:${videoPath}` : device;
    if (!id) return;
    setBusy(true);
    try {
      const out = save ? `captures/camera_${Date.now()}.png` : undefined;
      setShot(await op(projectPath, 'camera_grab', { device: id, max_width: 640, wait_ms: 4000, ...(out ? { out } : {}) }));
      setError('');
    } catch (e) { setError(message(e)); }
    finally { setBusy(false); }
  }

  const mode = cameras.find(c => c.id === device)?.modes[0];
  return <section className="vid__camera" aria-label="Camera">
    <h3 className="vid__heading">Camera</h3>
    <div className="vid__row">
      <label className="vid__file">Source<StudioSelect value={device} onChange={e => setDevice(e.target.value)}>
        {!cameras.length && !videoPath && <option value="">No camera found</option>}
        {cameras.map(c => <option key={c.id} value={c.id}>{c.name} ({c.facing})</option>)}
        {videoPath && <option value="video-file">The selected video as a camera</option>}
      </StudioSelect></label>
      <StudioButton variant="ghost" aria-label="Look for cameras again" onClick={() => void list()}><RefreshCw size={14}/></StudioButton>
      <StudioButton onClick={() => void grab(false)} disabled={busy || !device}><Camera size={14}/> Take picture</StudioButton>
      <StudioButton onClick={() => void grab(true)} disabled={busy || !device}><Save size={14}/> Save</StudioButton>
    </div>
    {mode && device !== 'video-file' && <div className="vid__meta"><span>{mode.width}×{mode.height}{mode.fps ? ` @ ${mode.fps} fps` : ''} {mode.format}</span></div>}
    {error && <StudioAlert tone="danger">{error}</StudioAlert>}
    {shot && <figure className="vid__view">
      <img src={`data:image/png;base64,${shot.png_base64}`} alt={`Camera picture ${shot.width}×${shot.height}`}/>
    </figure>}
    {shot && <div className="vid__meta"><span>{shot.width}×{shot.height} from {shot.backend}</span>{shot.out && <span>Saved {shot.out}</span>}</div>}
  </section>;
}

function RecordSection({ projectPath, onRecorded }: { projectPath: string; onRecorded: (path: string) => Promise<void> }) {
  const [length, setLength] = useState(5);
  const [map, setMap] = useState('');
  const [replay, setReplay] = useState('');
  const [clip, setClip] = useState<Clip | null>(null);
  const [error, setError] = useState('');
  const [busy, setBusy] = useState(false);

  async function record() {
    setBusy(true); setError('');
    try {
      const params: Record<string, unknown> = { seconds: length };
      if (map.trim() !== '') params.map = Number(map);
      if (replay.trim() !== '') params.replay_seconds = Math.min(60, Math.max(0.5, Number(replay) || 5));
      const c: Clip = await op(projectPath, 'clip_record', params);
      setClip(c);
      await onRecorded(c.path);
    } catch (e) { setError(message(e)); }
    finally { setBusy(false); }
  }

  return <section className="vid__camera" aria-label="Record a clip">
    <h3 className="vid__heading">Record a clip</h3>
    <div className="vid__row">
      <label className="vid__file vid__field">Seconds<StudioInput type="number" min={0.5} max={60} step={0.5} value={length}
        onChange={e => setLength(Math.min(60, Math.max(0.5, Number(e.target.value) || 5)))}/></label>
      <label className="vid__file vid__field">Map<StudioInput type="number" min={0} placeholder="start screen" value={map}
        onChange={e => setMap(e.target.value)}/></label>
      <label className="vid__file vid__field">Replay<StudioInput type="number" min={0.5} max={60} step={0.5} placeholder="off" value={replay}
        aria-label="Instant replay: keep only the last seconds" onChange={e => setReplay(e.target.value)}/></label>
      <StudioButton onClick={() => void record()} disabled={busy}><Circle size={14}/> {busy ? 'Recording…' : 'Record'}</StudioButton>
    </div>
    <div className="vid__meta"><span>In a running game the player records with Clip.Record (F6); with game.json clips.replaySeconds, Clip.SaveReplay (F5) saves the last seconds.</span></div>
    {error && <StudioAlert tone="danger">{error}</StudioAlert>}
    {clip && <div className="vid__meta">
      <span>Saved {clip.path}</span>
      {clip.duration_us !== undefined && <span>{seconds(clip.duration_us)} s</span>}
      {clip.video && <span>{clip.video} {clip.width}×{clip.height}, {clip.frames} pictures</span>}
      <span>{megabytes(clip.bytes)}</span>
    </div>}
  </section>;
}
