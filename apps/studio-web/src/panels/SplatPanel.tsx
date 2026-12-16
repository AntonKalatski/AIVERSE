import { useCallback, useEffect, useRef, useState } from 'react';
import { MapPin, PackageCheck, RefreshCw } from 'lucide-react';
import { StudioAlert, StudioBadge, StudioButton, StudioCheckbox, StudioEmptyState, StudioInput, StudioPanel, StudioSection, StudioSelect } from '../ui';
import { invoke } from '../bridge';
import './ToolPanel.css';
import './SplatPanel.css';

// Scans (Gaussian splatting): the game's scan files (.ply / .splat / .spz / .aspl / .gltf / .glb), what is inside them (splats, SH
// degree, bounds, chunks), a CPU preview you can orbit, conversion to the engine's .aspl and placing a scan on the
// map as an object with components.SplatScene (drawn by the game client). Ops: splat_* (apps/editor/core/SplatOps.cpp).
// Guide: docs/splats.md.
// eslint-disable-next-line @typescript-eslint/no-explicit-any
type OpResult = any;
interface ScanFile { path: string; format: string; bytes: number }
interface Placement { token: string; index: number; type: string; id: string; x: number; z: number }
interface Info { placements?: Placement[]; format: string; splats: number; declared: number; dropped: number; sh_degree: number; sh_degree_source: number;
  chunks: number; bounds?: { min: number[]; max: number[] }; warnings: string[] }
interface Picture { png_base64: string; width: number; height: number; visible: number }

const message = (e: unknown) => e instanceof Error ? e.message : String(e);
const op = async (project: string, name: string, params: Record<string, unknown> = {}): Promise<OpResult> =>
  (await invoke('studio.op', { expectedProject: project, op: name, params })).result;
const megabytes = (b: number) => b >= 1 << 20 ? `${(b / (1 << 20)).toFixed(1)} MB` : `${Math.max(1, Math.round(b / 1024))} KB`;
const size = (b?: { min: number[]; max: number[] }) => b ? b.max.map((v, i) => (v - b.min[i]).toFixed(1)).join(' × ') + ' m' : '';

export default function SplatPanel({ projectPath, epoch }: { projectPath: string; epoch?: string }) {
  const [files, setFiles] = useState<ScanFile[]>([]);
  const [path, setPath] = useState('');
  const [info, setInfo] = useState<Info | null>(null);
  const [picture, setPicture] = useState<Picture | null>(null);
  const [placement, setPlacement] = useState('');
  const [revision, setRevision] = useState(0);
  const [cell, setCell] = useState(0.25);
  const [crop, setCrop] = useState<string[] | null>(null);
  const [alignGround, setAlignGround] = useState(false);
  const [opacity, setOpacity] = useState('0');
  const [scale, setScale] = useState('1');
  const [saving, setSaving] = useState(false);
  const [stream, setStream] = useState(false);
  const [baking, setBaking] = useState(false);
  const [lighting, setLighting] = useState<{folder?: string; exists: boolean} | null>(null);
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
      setRevision(n => n + 1);
      setPath(p => p && list.some(f => f.path === p) ? p : list[0]?.path ?? '');
      const lights = await op(projectPath, 'lightbake_get').catch(() => null);
      setLighting(lights?.bake ?? null);
      const rules = await op(projectPath, 'rules_list').catch(() => null);
      const names: string[] = (rules?.types ?? []).map((t: { id?: string; name?: string }) => t.id ?? t.name ?? '').filter(Boolean);
      setTypes(names);
      setType(t => t && names.includes(t) ? t : names[0] ?? '');
    } catch (e) { setError(message(e)); }
  }, [projectPath]);

  useEffect(() => { if (projectPath) void refresh(); }, [projectPath, refresh]);

  useEffect(() => {
    setCrop(null); setOpacity('0'); setScale('1'); setAlignGround(false);
    setPlacement(''); setNote(''); setError('');
  }, [projectPath, path]);

  useEffect(() => {
    setInfo(null); setPicture(null);
    if (!path) return;
    let cancelled = false;
    op(projectPath, 'splat_info', { path }).then(next => {
      if (!cancelled) setInfo(next);
    }).catch(e => { if (!cancelled) setError(message(e)); });
    return () => { cancelled = true; };
  }, [projectPath, path, revision]);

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

  const edited = crop !== null || alignGround || Number(opacity) !== 0 || Number(scale) !== 1;
  const valid = opacity !== '' && Number(opacity) >= 0 && Number(opacity) <= 1 &&
    Number(scale) > 0 && Number.isFinite(Number(scale)) && (!crop || crop.every((value, i) =>
      value !== '' && Number.isFinite(Number(value)) && (i >= 3 || Number(value) <= Number(crop[i + 3]))));

  async function convert() {
    if (!path || saving || !valid) return;
    const stem = path.replace(/\.[^.]+$/, '') + (edited ? '.edited' : '') + (stream ? '.stream' : '');
    let out = stem + '.aspl';
    for (let n = 2; files.some(f => f.path === out); n++) out = stem + '.' + n + '.aspl';
    setSaving(true);
    setNote('');
    try {
      const r = await op(projectPath, 'splat_convert', { path, out, compress: !stream, alignGround,
        minOpacity: Number(opacity), scale: Number(scale), ...(crop ? { crop: crop.map(Number) } : {}) });
      setNote(`Saved ${r.out} with ${r.splats.toLocaleString()} splats (${r.filtered} removed, ${megabytes(r.bytes_out)})`);
      await refresh();
    } catch (e) { setError(message(e)); }
    finally { setSaving(false); }
  }

  const currentPlacement = info?.placements?.find(item => item.token === placement);
  async function bake() {
    if (!path || baking || (placement && (!currentPlacement || !epoch))) return;
    const out = path + (placement ? '.map-' + placement.slice(0, 12) : '') + '.proxy.json';
    setBaking(true);
    setError('');
    setNote('');
    try {
      const r = (await invoke('studio.op', { expectedProject: projectPath, op: 'splat_proxy',
        ...(placement ? { expectedDocumentEpoch: epoch } : {}),
        params: { path, cell, out, ...(placement ? { placement } : {}) } })).result as OpResult;
      setNote(`Saved ${r.out} with ${r.triangles.toLocaleString()} triangles in ${r.space === 'world' ? 'map' : 'scan'} coordinates`);
    } catch (e) { setError(message(e)); }
    finally { setBaking(false); }
  }

  async function bakeAmbient() {
    if (!epoch || !lighting?.folder || lighting.exists || !path || baking) return;
    setBaking(true);
    setError('');
    setNote('');
    try {
      await invoke('studio.op', { expectedProject: projectPath, expectedDocumentEpoch: epoch, op: 'splat_light',
        params: { path, bakeFolder: lighting.folder } });
      setLighting({ ...lighting, exists: true });
      setNote('Saved ambient light for this map. Reload the map in the game to see it.');
    } catch (e) { setError(message(e)); }
    finally { setBaking(false); }
  }

  async function place() {
    if (!path || !type) return;
    try {
      const r = await op(projectPath, 'splat_place', { path, type, x, z });
      setNote(r.summary ?? 'Placed');
      setRevision(n => n + 1);
    } catch (e) { setError(message(e)); }
  }

  if (!projectPath) return <StudioEmptyState title="No project" description="Open a game to see its scans."/>;

  return <StudioPanel title="Scans" subtitle="Gaussian splat scans of the game: contents, preview, .aspl, place on the map" className="spl">
    <div className="spl__row">
      <label className="spl__file">File<StudioSelect value={path} onChange={e => setPath(e.target.value)} disabled={!files.length || saving || baking}>
        {!files.length && <option value="">No .ply / .splat / .spz / .aspl / .gltf / .glb scans in the game</option>}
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
    </div>}
    {info && <StudioSection title="Convert scan">
      <div className="spl__row">
        <StudioCheckbox label="Crop to bounds (m)" disabled={!info.bounds} checked={crop !== null} onChange={e => {
          const b = info.bounds;
          setCrop(e.target.checked && b ? [...b.min.map(v => String(v - 0.0001)), ...b.max.map(v => String(v + 0.0001))] : null);
        }}/>
        <StudioCheckbox label="Center base at origin" checked={alignGround} onChange={e => setAlignGround(e.target.checked)}/>
      </div>
      {crop && ['Min X', 'Min Y', 'Min Z', 'Max X', 'Max Y', 'Max Z'].map((label, i) =>
        <label key={label} className="spl__file">{label}
          <StudioInput type="number" step="any" value={crop[i]} onChange={e =>
            setCrop(crop.map((v, j) => i === j ? e.target.value : v))}/>
        </label>)}
      <div className="spl__row">
        <label className="spl__file">Min opacity<StudioInput type="number" min={0} max={1} step={0.05} value={opacity}
          onChange={e => setOpacity(e.target.value)}/></label>
        <label className="spl__file">Scale<StudioInput type="number" min={0} step="any" value={scale}
          onChange={e => setScale(e.target.value)}/></label>
      </div>
      {!valid && <StudioAlert tone="warning">Check bounds, opacity (0–1) and positive scale.</StudioAlert>}
      <div className="spl__row">
        <StudioCheckbox label="Store uncompressed for streaming" checked={stream} onChange={e => setStream(e.target.checked)}/>
        <StudioButton onClick={() => void convert()} disabled={saving || !valid || (info.format === 'aspl' && !stream && !edited)}>
          <PackageCheck size={14}/>{saving ? 'Saving…' : 'Save new .aspl'}
        </StudioButton>
      </div>
    </StudioSection>}
    {info && <div className="spl__row">
      <label className="spl__file">Bake coordinates
        <StudioSelect value={placement} disabled={baking} onChange={e => setPlacement(e.target.value)}>
          <option value="">Scan origin</option>
          {placement && !currentPlacement && <option value={placement} disabled>Placement changed. Choose again.</option>}
          {info.placements?.map(item => <option value={item.token} key={item.token}>
            Map · {item.id || item.type} #{item.index} ({item.x}, {item.z})
          </option>)}
        </StudioSelect>
      </label>
      <label className="spl__file">Proxy cell (m)<StudioInput className="spl__num" type="number" step={0.05} min={0.01} max={10}
        value={cell} onChange={e => setCell(Number(e.target.value))}/></label>
      <StudioButton disabled={baking || cell < 0.01 || cell > 10 || Boolean(placement && (!currentPlacement || !epoch))} onClick={() => void bake()}>
        {baking ? 'Baking…' : 'Bake collision and navigation'}
      </StudioButton>
    </div>}
    {info && lighting?.folder && <StudioSection title="Map lighting">
      {lighting.exists ? <StudioAlert tone="neutral">This map already has baked lighting.</StudioAlert> :
        <div className="spl__row">
          <span>Use the scan center for one ambient probe across the map. Keep scan and world axes aligned.</span>
          <StudioButton disabled={baking || !epoch} onClick={() => void bakeAmbient()}>Bake ambient for this map</StudioButton>
        </div>}
    </StudioSection>}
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
