import { useCallback, useEffect, useRef, useState } from 'react';
import { MapPin, PackageCheck, RefreshCw } from 'lucide-react';
import { StudioAlert, StudioBadge, StudioButton, StudioEmptyState, StudioPanel, StudioSelect } from '../ui';
import { invoke } from '../bridge';
import './ToolPanel.css';
import './SplatPanel.css';

// Scans (Gaussian splatting): the game's scan files (.ply / .splat / .spz / .aspl), what is inside them (splats, SH
// degree, bounds, chunks), a CPU preview you can orbit, conversion to the engine's .aspl and placing a scan on the
// map as an object with components.SplatScene (drawn by the game client). Ops: splat_* (apps/editor/core/SplatOps.cpp).
// Guide: docs/splats.md.
// eslint-disable-next-line @typescript-eslint/no-explicit-any
type OpResult = any;
interface ScanFile { path: string; format: string; bytes: number }
interface Info { format: string; splats: number; declared: number; dropped: number; sh_degree: number; sh_degree_source: number;
  chunks: number; bounds?: { min: number[]; max: number[] }; warnings: string[] }
interface Picture { png_base64: string; width: number; height: number; visible: number }

const message = (e: unknown) => e instanceof Error ? e.message : String(e);
const op = async (project: string, name: string, params: Record<string, unknown> = {}): Promise<OpResult> =>
  (await invoke('studio.op', { expectedProject: project, op: name, params })).result;
const megabytes = (b: number) => b >= 1 << 20 ? `${(b / (1 << 20)).toFixed(1)} MB` : `${Math.max(1, Math.round(b / 1024))} KB`;
const size = (b?: { min: number[]; max: number[] }) => b ? b.max.map((v, i) => (v - b.min[i]).toFixed(1)).join(' × ') + ' m' : '';

export default function SplatPanel({ projectPath }: { projectPath: string }) {
  const [files, setFiles] = useState<ScanFile[]>([]);
  const [path, setPath] = useState('');
  const [info, setInfo] = useState<Info | null>(null);
  const [picture, setPicture] = useState<Picture | null>(null);
  const [yaw, setYaw] = useState(30);
  const [pitch, setPitch] = useState(20);
  const [type, setType] = useState('');
  const [types, setTypes] = useState<string[]>([]);
  const [x, setX] = useState(0);
  const [z, setZ] = useState(0);
  const [error, setError] = useState('');
  const [note, setNote] = useState('');
  const busy = useRef(false);

  const refresh = useCallback(async () => {
    setError('');
    try {
      const r = await op(projectPath, 'splat_list');
      const list: ScanFile[] = r.scans ?? [];
      setFiles(list);
      setPath(p => p && list.some(f => f.path === p) ? p : list[0]?.path ?? '');
      const rules = await op(projectPath, 'rules_list').catch(() => null);
      const names: string[] = (rules?.types ?? []).map((t: { id?: string; name?: string }) => t.id ?? t.name ?? '').filter(Boolean);
      setTypes(names);
      setType(t => t && names.includes(t) ? t : names[0] ?? '');
    } catch (e) { setError(message(e)); }
  }, [projectPath]);

  useEffect(() => { if (projectPath) void refresh(); }, [projectPath, refresh]);

  useEffect(() => {
    setInfo(null); setPicture(null); setNote('');
    if (!path) return;
    op(projectPath, 'splat_info', { path }).then(setInfo).catch(e => setError(message(e)));
  }, [projectPath, path]);

  const show = useCallback(async () => {
    if (!path || busy.current) return;
    busy.current = true;
    try {
      const p: Picture = await op(projectPath, 'splat_preview', { path, yaw, pitch, width: 480, height: 320 });
      setPicture(p); setError('');
    } catch (e) { setError(message(e)); }
    finally { busy.current = false; }
  }, [projectPath, path, yaw, pitch]);

  useEffect(() => { if (info) void show(); }, [info, show]);

  async function convert() {
    if (!path) return;
    const out = path.replace(/\.[^.]+$/, '') + '.aspl';
    try {
      const r = await op(projectPath, 'splat_convert', { path, out: out === path ? out.replace(/\.aspl$/, '_v2.aspl') : out });
      setNote(`Saved ${r.out}: ${megabytes(r.bytes_in)} → ${megabytes(r.bytes_out)}`);
      await refresh();
    } catch (e) { setError(message(e)); }
  }

  async function place() {
    if (!path || !type) return;
    try {
      const r = await op(projectPath, 'splat_place', { path, type, x, z });
      setNote(r.summary ?? 'Placed');
    } catch (e) { setError(message(e)); }
  }

  if (!projectPath) return <StudioEmptyState title="No project" description="Open a game to see its scans."/>;

  return <StudioPanel title="Scans" subtitle="Gaussian splat scans of the game: contents, preview, .aspl, place on the map" className="spl">
    <div className="spl__row">
      <label className="spl__file">File<StudioSelect value={path} onChange={e => setPath(e.target.value)} disabled={!files.length}>
        {!files.length && <option value="">No .ply / .splat / .spz / .aspl scans in the game</option>}
        {files.map(f => <option key={f.path} value={f.path}>{f.path} ({f.format}, {megabytes(f.bytes)})</option>)}
      </StudioSelect></label>
      <StudioButton variant="ghost" aria-label="Refresh the list" onClick={() => void refresh()}><RefreshCw size={14}/></StudioButton>
    </div>
    {error && <StudioAlert tone="danger">{error}</StudioAlert>}
    {info && <div className="spl__meta">
      <StudioBadge tone={info.format === 'aspl' ? 'success' : 'neutral'}>{info.format}</StudioBadge>
      <span>{info.splats.toLocaleString()} splats{info.dropped ? ` (${info.dropped} invalid dropped)` : ''}</span>
      <span>SH {info.sh_degree}{info.sh_degree_source !== info.sh_degree ? ` of ${info.sh_degree_source}` : ''}</span>
      {info.bounds && <span>{size(info.bounds)}</span>}
      {info.chunks > 0 && <span>{info.chunks} chunks</span>}
    </div>}
    {info?.warnings.map(w => <StudioAlert key={w} tone="warning">{w}</StudioAlert>)}
    {picture && <figure className="spl__view">
      <img src={`data:image/png;base64,${picture.png_base64}`} width={picture.width} height={picture.height} alt={`Preview of ${path}`}/>
    </figure>}
    {info && <div className="spl__row">
      <input className="spl__orbit" type="range" min={-180} max={180} value={yaw} aria-label="Turn" onChange={e => setYaw(Number(e.target.value))}/>
      <input className="spl__orbit" type="range" min={-80} max={80} value={pitch} aria-label="Tilt" onChange={e => setPitch(Number(e.target.value))}/>
      <StudioButton onClick={() => void convert()} disabled={info.format === 'aspl'}><PackageCheck size={14}/> Convert to .aspl</StudioButton>
    </div>}
    {info && <div className="spl__row">
      <label className="spl__file">Object type<StudioSelect value={type} onChange={e => setType(e.target.value)} disabled={!types.length}>
        {types.map(t => <option key={t} value={t}>{t}</option>)}
      </StudioSelect></label>
      <label className="spl__file">x<input className="spl__num" type="number" value={x} onChange={e => setX(Number(e.target.value))}/></label>
      <label className="spl__file">z<input className="spl__num" type="number" value={z} onChange={e => setZ(Number(e.target.value))}/></label>
      <StudioButton onClick={() => void place()} disabled={!type}><MapPin size={14}/> Place on the map</StudioButton>
    </div>}
    {note && <StudioAlert tone="success">{note}</StudioAlert>}
  </StudioPanel>;
}
