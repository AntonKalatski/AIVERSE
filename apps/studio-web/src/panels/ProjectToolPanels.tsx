import InputKeyCapture from './InputKeyCapture';
import ContextBindingWarnings from './ContextBindingWarnings';
import PreviewInputSettings from './PreviewInputSettings';
import { changeInputAction } from './inputActionReferences';
import InputTriggers from './InputTriggers';
import InputModifiers from './InputModifiers';
import type { StudioScriptMessage } from '../types';
import { useCallback, useEffect, useMemo, useRef, useLayoutEffect, useState, type KeyboardEvent } from 'react';
import { AlertTriangle, CheckCircle2, FilePlus2, Play, Plus, RefreshCw, RotateCcw, Save, ScanSearch, Trash2 } from 'lucide-react';
import { invoke } from '../bridge';
import type { StudioInputAsset, StudioInputInfo, StudioSnapshot } from '../types';
import './ToolPanel.css';
import './ProjectToolPanels.css';
import { StudioLoader } from '../ui';

const message = (e: unknown) => e instanceof Error ? e.message : String(e);
const op = async (name: string, params: Record<string, unknown> = {}) => (await invoke('studio.op', { op: name, params })).result as Record<string, any>;
type Ctx = { snapshot: StudioSnapshot | null; commitSnapshot: (s: StudioSnapshot) => void };
const refreshSnapshot = (ctx: Ctx) => void invoke('studio.snapshot', {}).then(ctx.commitSnapshot).catch(() => {});

/* ---------------- Fog of war (rules.json fogOfWar through rules_merge) ---------------- */
function rgbHex(c: unknown, def: string): string {
  if (!Array.isArray(c) || c.length < 3) return def;
  const channels = c.slice(0, 3).map(v => {
    const n = Number(v);
    const byte = n <= 1 ? n * 255 : n;
    return Math.round(Math.min(255, Math.max(0, byte))).toString(16).padStart(2, '0');
  });
  return '#' + channels.join('');
}
const hexRgb = (h: string) => [1, 3, 5].map(i => {
  const byte = parseInt(h.slice(i, i + 2), 16);
  // VisibilityField treats 1 as full intensity. Encode byte 1 in normalized form.
  return byte === 1 ? 1 / 255 : byte;
});

function Slider({ label, value, min, max, step = .01, onCommit }: { label: string; value: number; min: number; max: number; step?: number; onCommit: (v: number) => void }) {
  const [v, setV] = useState(value);
  useEffect(() => setV(value), [value]);
  return <label className="ptp__row"><span>{label}</span>
    <input type="range" min={min} max={max} step={step} value={v} onChange={e => setV(Number(e.target.value))}
      onPointerUp={() => v !== value && onCommit(v)} onKeyUp={() => v !== value && onCommit(v)}/>
    <output>{step >= 1 ? v : v.toFixed(2)}</output></label>;
}
function Segmented<T extends string>({ value, options, onChange }: { value: T; options: [T, string][]; onChange: (v: T) => void }) {
  return <div className="ptp__seg" role="radiogroup">{options.map(([id, label]) =>
    <button key={id} type="button" role="radio" aria-checked={value === id} className={value === id ? 'is-on' : ''} onClick={() => onChange(id)}>{label}</button>)}</div>;
}

// Look presets (engine/view/FogStyle.h kFogPresets; MCP fog_preset).
const FOG_PRESETS: [string, string, string][] = [
  ['classic', 'Classic', 'Dark cover over the unknown, dimmed explored ground'],
  ['memory', 'Grey memory', 'Remembered ground greyed and cold, live colour only in sight'],
  ['clouds', 'Clouds', 'Drifting clouds over the unknown, haze over the remembered'],
  ['paper', 'Paper map', 'Parchment with an ink edge, memory in sepia'],
  ['tactical', 'Tactical', 'Dark grid over the unknown, hologram memory, glowing sight rim'],
  ['pixel', 'Pixel cells', 'Hard cells with dithered edges, retro'],
];
const PRESET_PATTERN: Record<string, string> = { clouds: 'clouds', paper: 'paper', tactical: 'tactical', pixel: 'pixel' };

export function FogPanel(ctx: Ctx & { playing: boolean; openGame: () => void }) {
  const [starting, setStarting] = useState(false);
  const [hasFogSettings, setHasFogSettings] = useState(false);
  const [fog, setFog] = useState<Record<string, any>>({});
  const [error, setError] = useState('');
  const path = ctx.snapshot?.project.path ?? '';
  const read = useCallback(async () => {
    // Whole rules (no path): a game without a fogOfWar block is not an error.
    try {
      const rules = (await op('rules_get')).value;
      const settings = rules?.fogOfWar;
      setHasFogSettings(settings !== undefined);
      setFog(settings && typeof settings === 'object' && !Array.isArray(settings) ? settings : {});
      setError('');
    }
    catch (e) { setError(message(e)); }
  }, []);
  useEffect(() => { if (path) void read(); }, [path, ctx.snapshot, read]);
  const set = async (key: string, value: unknown) => {
    try { await op('rules_merge', { path: 'fogOfWar', value: { [key]: value } }); await read(); refreshSnapshot(ctx); }
    catch (e) { setError(message(e)); }
  };
  const previewInGame = async () => {
    setStarting(true);
    try {
      const game = await invoke('studio.gameState', {});
      if (!game.active && !game.loading) await invoke('studio.gameStart', { entry: 'map' });
      ctx.openGame();
    } catch (e) { setError(message(e)); }
    finally { setStarting(false); }
  };
  if (!path) return <div className="tool__empty">Open a project to edit its fog of war.</div>;
  const mode = fog.mode === 'off' ? 'none' : (fog.mode ?? 'full');
  const grid = fog.grid && typeof fog.grid === 'object' ? fog.grid : fog.grid === true ? { show: 'fog', alpha: .12 } : null;
  const gridShow = !grid || Number(grid.alpha ?? .12) <= 0 ? 'none' : grid.show === 'always' ? 'all' : (grid.show ?? 'fog');
  const num = (k: string, d: number) => typeof fog[k] === 'number' ? fog[k] : d;
  const preset: string = typeof fog.preset === 'string' ? fog.preset : 'classic';
  const memoryMode = fog.memory === true ? 'structures' : fog.memory === 'units' ? 'all' : typeof fog.memory === 'string' ? fog.memory : 'none';
  const nested = (obj: string, k: string, d: number) => fog[obj] && typeof fog[obj] === 'object' && typeof fog[obj][k] === 'number' ? fog[obj][k] : d;
  const volumeOn: boolean = fog.volume && typeof fog.volume === 'object' ? fog.volume.enabled !== false : fog.volume === true;
  const setNested = (obj: string, k: string, v: unknown) => set(obj, { ...(fog[obj] && typeof fog[obj] === 'object' ? fog[obj] : {}), [k]: v });
  const applyPreset = async (id: string) => {
    try { await op('fog_preset', { preset: id }); await read(); refreshSnapshot(ctx); }
    catch (e) { setError(message(e)); }
  };
  return <div className="ptp">
    {error && <div className="tool__error" role="alert">{error}</div>}
    <div className="ptp__scroll">
      <h4>Mode <small>affects the game</small></h4>
      <Segmented value={mode} options={[['full', 'Full'], ['explored', 'Explored'], ['none', 'No fog']]} onChange={v => void set('mode', v)}/>
      <p className="ptp__hint">{mode === 'full' ? 'Black map; explored areas are darker.' : mode === 'explored' ? 'Map open; enemies only inside vision.' : 'Everyone sees everything.'}</p>
      <label className="ptp__check"><input type="checkbox" checked={fog.shareAllies ?? true} onChange={e => void set('shareAllies', e.target.checked)}/>Allies share vision</label>
      <label className="ptp__check"><input type="checkbox" checked={fog.lineOfSight ?? false} onChange={e => void set('lineOfSight', e.target.checked)}/>3D line of sight over heights</label>
      {fog.lineOfSight && <Slider label="Rock height" value={num('rockHeight', 2)} min={0} max={6} step={.1} onCommit={v => void set('rockHeight', Math.round(v * 10) / 10)}/>}
      <h4>Memory <small>optional</small></h4>
      <Segmented value={memoryMode} options={[['none', 'Off'], ['structures', 'Structures'], ['all', 'Structures and units']]} onChange={v => void set('memory', v)}/>
      <p className="ptp__hint">{memoryMode === 'none' ? 'Explored ground shows terrain only.' : 'Players see the last state they saw as ghosts and can order attacks on them; units go where it was seen.'}</p>
      <h4>3D fog <small>optional</small></h4>
      <label className="ptp__check"><input type="checkbox" checked={volumeOn} onChange={e => void setNested('volume', 'enabled', e.target.checked)}/>Volumetric layer over the map</label>
      {volumeOn && <>
        <Segmented value={fog.volume?.style === 'shroud' ? 'shroud' : 'clouds'} options={[['clouds', 'Cloud bank'], ['shroud', 'Dark shroud']]} onChange={v => void setNested('volume', 'style', v)}/>
        {fog.volume?.style === 'shroud' && <Slider label="Edge smoke" value={nested('volume', 'edge', .5)} min={0} max={3} onCommit={v => void setNested('volume', 'edge', +v.toFixed(2))}/>}
        <Slider label="Layer height" value={nested('volume', 'height', 6)} min={.5} max={30} step={.1} onCommit={v => void setNested('volume', 'height', +v.toFixed(1))}/>
        <Slider label="Density" value={nested('volume', 'density', 2.5)} min={0} max={8} onCommit={v => void setNested('volume', 'density', +v.toFixed(2))}/>
        <Slider label="Over memory" value={nested('volume', 'explored', .12)} min={0} max={1} onCommit={v => void setNested('volume', 'explored', +v.toFixed(2))}/>
        <Slider label="Cloud size" value={nested('volume', 'scale', 5)} min={.5} max={40} step={.1} onCommit={v => void setNested('volume', 'scale', +v.toFixed(1))}/>
        <Slider label="Coverage" value={nested('volume', 'coverage', .7)} min={0} max={1} onCommit={v => void setNested('volume', 'coverage', +v.toFixed(2))}/>
        <Slider label="Softness" value={nested('volume', 'softness', .3)} min={.01} max={1} onCommit={v => void setNested('volume', 'softness', +v.toFixed(2))}/>
        <Slider label="Self shadow" value={nested('volume', 'selfShadow', 1)} min={0} max={1} onCommit={v => void setNested('volume', 'selfShadow', +v.toFixed(2))}/>
        <label className="ptp__row"><span>Colour</span><input type="color" value={rgbHex(fog.volume?.color, '#ccd1db')} onChange={e => void setNested('volume', 'color', hexRgb(e.target.value))}/></label>
      </>}
      <p className="ptp__hint">{volumeOn ? 'Clouds over never-seen ground, thin over memory, clear in sight. Drawn on HDR frames (PRISMA); weak GPUs keep the flat fog.' : 'Off: flat fog only.'}</p>
      <h4>Preset</h4>
      <div className="ptp__seg" role="radiogroup">{FOG_PRESETS.map(([id, label, hint]) =>
        <button key={id} type="button" role="radio" title={hint} aria-checked={preset === id} className={preset === id ? 'is-on' : ''}
          onClick={() => void applyPreset(id)}>{label}</button>)}</div>
      <p className="ptp__hint">A preset sets the whole look; the settings below override it.</p>
      <h4>Look</h4>
      <label className="ptp__check"><input type="checkbox" checked={fog.show ?? true} onChange={e => void set('show', e.target.checked)}/>Draw fog</label>
      <label className="ptp__row"><span>Color</span><input type="color" value={rgbHex(fog.color, '#080a0e')} onChange={e => void set('color', hexRgb(e.target.value))}/></label>
      <Slider label="Unexplored" value={num('unexplored', .92)} min={0} max={1} onCommit={v => void set('unexplored', +v.toFixed(2))}/>
      <Slider label="Explored" value={num('explored', .47)} min={0} max={1} onCommit={v => void set('explored', +v.toFixed(2))}/>
      <label className="ptp__row"><span>Style</span>
        <select className="au-input" value={fog.style ?? 'smooth'} onChange={e => void set('style', e.target.value)}>
          <option value="smooth">Soft edges</option><option value="cells">Cells</option><option value="grid">Cells with grid</option><option value="pattern">Pattern (classic)</option>
        </select></label>
      <Slider label="Softness, cells" value={num('softness', 2)} min={0} max={6} step={1} onCommit={v => void set('softness', v)}/>
      <Slider label="Reveal fade, s" value={num('fade', .3)} min={0} max={3} onCommit={v => void set('fade', +v.toFixed(2))}/>
      <Slider label="Cloudy edges" value={num('noise', 0)} min={0} max={1} onCommit={v => void set('noise', +v.toFixed(2))}/>
      <Slider label="Layer height" value={num('height', 1.3)} min={0} max={4} onCommit={v => void set('height', +v.toFixed(2))}/>
      <label className="ptp__row"><span>Cover</span>
        <select className="au-input" value={fog.pattern ?? PRESET_PATTERN[preset] ?? 'flat'} onChange={e => void set('pattern', e.target.value)}>
          <option value="flat">Flat</option><option value="clouds">Clouds</option><option value="paper">Paper</option><option value="tactical">Tactical grid</option><option value="pixel">Pixels</option>
        </select></label>
      <Slider label="Pattern scale" value={num('patternScale', 1)} min={.2} max={8} onCommit={v => void set('patternScale', +v.toFixed(2))}/>
      <label className="ptp__row"><span>Second color</span><input type="color" value={rgbHex(fog.color2, '#8c94a8')} onChange={e => void set('color2', hexRgb(e.target.value))}/></label>
      <label className="ptp__row"><span>Explored color</span><input type="color" value={rgbHex(fog.exploredColor ?? fog.color, '#080a0e')} onChange={e => void set('exploredColor', hexRgb(e.target.value))}/></label>
      <h4>Rim and remembered ground</h4>
      <Slider label="Rim" value={nested('edge', 'strength', typeof fog.edge === 'number' ? fog.edge : 0)} min={0} max={1} onCommit={v => void setNested('edge', 'strength', +v.toFixed(2))}/>
      <Slider label="Rim width" value={nested('edge', 'width', .08)} min={.01} max={.5} onCommit={v => void setNested('edge', 'width', +v.toFixed(2))}/>
      <label className="ptp__row"><span>Rim color</span><input type="color" value={rgbHex(fog.edge?.color, '#ffffff')} onChange={e => void setNested('edge', 'color', hexRgb(e.target.value))}/></label>
      <Slider label="Desaturate memory" value={nested('memoryGrade', 'desaturate', 0)} min={0} max={1} onCommit={v => void setNested('memoryGrade', 'desaturate', +v.toFixed(2))}/>
      <Slider label="Darken memory" value={nested('memoryGrade', 'darken', 0)} min={0} max={1} onCommit={v => void setNested('memoryGrade', 'darken', +v.toFixed(2))}/>
      <Slider label="Scanlines" value={nested('memoryGrade', 'scanlines', 0)} min={0} max={1} onCommit={v => void setNested('memoryGrade', 'scanlines', +v.toFixed(2))}/>
      <label className="ptp__row"><span>Memory tint</span><input type="color" value={rgbHex(fog.memoryGrade?.tint, '#ffffff')} onChange={e => void setNested('memoryGrade', 'tint', hexRgb(e.target.value))}/></label>
      <Slider label="Ghost opacity" value={nested('memoryLook', 'opacity', .85)} min={0} max={1} onCommit={v => void setNested('memoryLook', 'opacity', +v.toFixed(2))}/>
      <Slider label="Ghost desaturate" value={nested('memoryLook', 'desaturate', .6)} min={0} max={1} onCommit={v => void setNested('memoryLook', 'desaturate', +v.toFixed(2))}/>
      <h4>Cell grid</h4>
      <Segmented value={gridShow} options={[['none', 'None'], ['fog', 'In fog'], ['all', 'Everywhere']]}
        onChange={v => void set('grid', { ...(grid ?? {}), show: v, alpha: grid && Number(grid.alpha ?? .12) > 0 ? (grid.alpha ?? .12) : .15 })}/>
      {gridShow !== 'none' && <>
        <Slider label="Line brightness" value={Number(grid?.alpha ?? .12)} min={0} max={1} onCommit={v => void set('grid', { ...grid, alpha: +v.toFixed(2) })}/>
        <label className="ptp__row"><span>Line color</span><input type="color" value={rgbHex(grid?.color, '#ffffff')} onChange={e => void set('grid', { ...grid, color: hexRgb(e.target.value) })}/></label>
      </>}
      <div className="ptp__actions">
        <button type="button" className="au-button au-button--sm" disabled={!hasFogSettings} onClick={() => void op('rules_delete', { path: 'fogOfWar' }).then(read).then(() => refreshSnapshot(ctx)).catch(e => setError(message(e)))}>
          <RotateCcw size={13}/>Reset to defaults</button>
        <button type="button" className="au-button au-button--sm" disabled={starting}
          onClick={ctx.playing ? ctx.openGame : () => void previewInGame()}>
          <Play size={13}/>{ctx.playing ? 'Show game' : 'Play map'}</button>
        <span className="ptp__hint">rules.json → fogOfWar</span>
      </div>
    </div>
  </div>;
}

/* ---------------- Scripts (Lua) ---------------- */
interface ScriptFile { path: string; role: string }
function ScriptPlayLog({playing}:{playing:boolean}) {
  const [rows,setRows] = useState<StudioScriptMessage[]>([]);
  const [errorsOnly,setErrorsOnly] = useState(false);
  const [failure,setFailure] = useState('');
  useEffect(() => {
    let live = true, timer = 0;
    setRows([]); setFailure('');
    if (!playing) return;
    async function refresh() {
      try {
        const next = await invoke('studio.gameScriptLog',{});
        if (live) {setRows(next);setFailure('');}
      } catch (e) { if (live) setFailure(message(e)); }
      if (live) timer = window.setTimeout(refresh,750);
    }
    void refresh();
    return () => {live=false;window.clearTimeout(timer);};
  },[playing]);
  const list = useRef<HTMLDivElement>(null);
  const follow = useRef(true);
  useEffect(() => { if(follow.current && list.current) list.current.scrollTop=list.current.scrollHeight; },[rows,errorsOnly]);
  const errors = rows.filter(row=>row.error);
  const shown = errorsOnly ? errors : rows;
  return <>
    <div className="ptp__edhead"><b>Play-test log</b>
      {playing && !failure && rows.length>0 && <span className="scripts-page__error-count" data-errors={errors.length>0}>
        {errors.length} {errors.length===1?'error':'errors'}
      </span>}<label><input type="checkbox" checked={errorsOnly}
      onChange={e=>setErrorsOnly(e.target.checked)}/> Errors only</label></div>
    <div ref={list} className="console__list transcript-lines" aria-label="Lua play-test log"
      onScroll={e=>{const el=e.currentTarget;follow.current=el.scrollHeight-el.clientHeight-el.scrollTop<24;}}>
      {shown.map((row,i)=><div key={i} className="transcript-line" data-level={row.error?'Errors':'Info'}>
        <span title="Simulation tick">{row.tick}</span><code><small className="scripts-page__source">{row.source==='view'?'View':'Simulation'}</small>{row.text}</code></div>)}
      {(!shown.length || failure) && <p className="ptp__hint">{failure || (!playing ? 'Play the map to see its Lua messages.' : errorsOnly ? 'No Lua errors.' : 'Waiting for Lua messages…')}</p>}
    </div>
  </>;
}
export function ScriptsPanel(ctx: Ctx & {location:{path:string;line:number}|null;consumeLocation:()=>void;playing:boolean}) {
  const path = ctx.snapshot?.project.path ?? '';
  const [files, setFiles] = useState<ScriptFile[]>([]);
  const [missing, setMissing] = useState<string[]>([]);
  const [filesCollapsed,setFilesCollapsed]=useState(false);
  const [fileFilter,setFileFilter]=useState('');
  const [current, setCurrent] = useState('');
  const [text, setText] = useState('');
  const [saved, setSaved] = useState('');
  const [status, setStatus] = useState<{ ok: boolean; text: string } | null>(null);
  const [check, setCheck] = useState<{ errors: string[]; log: string[]; ok: boolean } | null>(null);
  const [busy, setBusy] = useState(false);
  const [newPath, setNewPath] = useState<string | null>(null);
  const list = useCallback(async () => {
    try { const r = await op('script_list'); setFiles(r.files ?? []); setMissing(r.missing ?? []); }
    catch (e) { setStatus({ ok: false, text: message(e) }); }
  }, []);
  useEffect(() => { if (path) void list(); else { setFiles([]); setCurrent(''); } }, [path, list]);
  const dirty = text !== saved;
  const editor = useRef<HTMLTextAreaElement>(null);
  const loadVersion = useRef(0);
  const pendingRead = useRef<number|null>(null);
  const [selection,setSelection] = useState<{line:number}|null>(null);
  const [restart,setRestart] = useState<boolean|null>(null);
  const [updatingRestart,setUpdatingRestart] = useState(false);
  useEffect(() => {
    let active=true;
    void invoke('studio.scriptWatch',{}).then(r=>{if(active)setRestart(r.restart);})
      .catch(e=>{if(active)setStatus({ok:false,text:message(e)});});
    return ()=>{active=false;};
  },[]);
  const changeRestart = async (value:boolean) => {
    setUpdatingRestart(true);
    try {const r=await invoke('studio.scriptWatch',{restart:value});setRestart(r.restart);}
    catch(e){setStatus({ok:false,text:message(e)});}
    finally{setUpdatingRestart(false);}
  };
  const [view,setView] = useState<'source'|'log'>('source');
  useLayoutEffect(() => {
    if (!selection || !editor.current) return;
    const el = editor.current;
    const lines = el.value.split('\n');
    const index = Math.min(lines.length, Math.max(1,selection.line))-1;
    const start = lines.slice(0,index).reduce((n,line)=>n+line.length+1,0);
    el.focus();
    el.setSelectionRange(start,start+lines[index].length);
    el.scrollTop = Math.max(0,index*parseFloat(getComputedStyle(el).lineHeight)-el.clientHeight/2);
  }, [selection]);
  const open = async (p: string, line?:number) => {
    setView('source');
    if (p === current) {
      pendingRead.current=null;
      if (line) setSelection({line});
      return;
    }
    if (dirty && !window.confirm('Discard unsaved changes to ' + current + '?')) return;
    const version = ++loadVersion.current;
    pendingRead.current=version;
    try { const r = await op('script_read', { path: p }); if(version !== pendingRead.current)return; if(line)setSelection({line}); setCurrent(p); setText(r.text ?? ''); setSaved(r.text ?? ''); setStatus(null); }
    catch (e) { if(version === pendingRead.current)setStatus({ ok: false, text: message(e) }); }
    finally { if(version === pendingRead.current)pendingRead.current=null; }
  };
  useEffect(() => {
    if (!ctx.location) return;
    const {path:file,line} = ctx.location;
    ctx.consumeLocation();
    setFileFilter('');void open(file,line);
  }, [ctx.location]);
  const save = async (p = current, body = text, createFile = false) => {
    if (!p || busy) return;
    const version=loadVersion.current;
    setBusy(true);
    try { await op('script_write', { path: p, text: body, ...(createFile ? { register:true, createOnly:true } : {}) });
      if (createFile) setNewPath(null);
      if (version === loadVersion.current) {
        if (createFile) {setFileFilter('');setText(body);setView('source');}
        setSaved(body);setCurrent(p);setStatus({ok:true,text:'Saved '+p});
      }
      await list(); refreshSnapshot(ctx); }
    catch (e) { setStatus({ ok: false, text: message(e) }); }
    finally { setBusy(false); }
  };
  const runCheck = async () => {
    setBusy(true); setCheck(null);
    try { const r = await op('script_check', { seconds: 30 }); setCheck({ ok: !!r.ok, errors: r.errors ?? [], log: r.log ?? [] }); }
    catch (e) { setStatus({ ok: false, text: message(e) }); }
    finally { setBusy(false); }
  };
  const create = async () => {
    let p = (newPath ?? '').trim();
    if (!p) return;
    if (!p.startsWith('scripts/')) p = 'scripts/' + p;
    if (!p.endsWith('.lua')) p += '.lua';
    if (busy) return;
    if (dirty && !window.confirm('Discard unsaved changes to ' + current + '?')) return;
    setView('source');
    const body = p.startsWith('scripts/view/')
      ? 'view.on_frame(function(dt)\n  -- Update the presentation here.\nend)\n'
      : 'function on_start()\n  game.message(0, "Game started")\nend\n\non("unit_died", function(event)\n  -- Handle the unit event here.\nend)\n';
    await save(p,body,true);
  };
  const onKey = (e: KeyboardEvent<HTMLTextAreaElement>) => {
    if ((e.metaKey || e.ctrlKey) && e.key === 's') { e.preventDefault(); void save(); return; }
    if (e.key === 'Tab') {
      e.preventDefault();
      const el = e.currentTarget, s = el.selectionStart, end = el.selectionEnd;
      const next = text.slice(0, s) + '  ' + text.slice(end);
      setText(next);
      requestAnimationFrame(() => { el.selectionStart = el.selectionEnd = s + 2; });
    }
  };
  const lines = useMemo(() => text.split('\n').length, [text]);
  const query=fileFilter.trim().toLowerCase();
  const visibleFiles=files.filter(f=>(f.path+' '+f.role).toLowerCase().includes(query));
  const visibleMissing=missing.filter(p=>p.toLowerCase().includes(query));
  if (!path) return <div className="tool__empty">Open a project to edit its Lua scripts.</div>;
  return <div className="ptp ptp--split scripts-page">
    <aside className={'ptp__files'+(filesCollapsed?' scripts-files-collapsed':'')}>
      <div className="ptp__fileshead"><b>Scripts</b>
        <button type="button" className="au-button au-button--sm scripts-files-toggle" aria-expanded={!filesCollapsed} onClick={()=>setFilesCollapsed(v=>!v)}>{filesCollapsed?'Show files':'Hide files'}</button>
        <button type="button" className="au-button au-button--icon au-button--ghost au-button--sm" title="New script" disabled={busy} aria-label="New script" onClick={() => {setFilesCollapsed(false);setNewPath(files.length ? '' : 'main.lua');}}><FilePlus2 size={13}/></button>
        <button type="button" className="au-button au-button--icon au-button--ghost au-button--sm" title="Refresh" onClick={() => void list()}><RefreshCw size={13}/></button></div>
      {newPath !== null && <form className="ptp__new" onSubmit={e => { e.preventDefault(); void create(); }}>
        <label>Script path<input aria-label="Script path" autoFocus className="au-input" placeholder="scripts/name.lua" value={newPath} onChange={e => setNewPath(e.target.value)}
          onKeyDown={e => e.key === 'Escape' && setNewPath(null)}/></label>
        <small>Use view/ for a presentation script.</small>
        <button type="submit" className="au-button au-button--sm au-button--primary" disabled={busy || !newPath.trim()}>Create script</button>
        <button type="button" className="au-button au-button--sm" disabled={busy} onClick={()=>setNewPath(null)}>Cancel</button></form>}
      <input type="search" className="au-input" aria-label="Filter scripts" placeholder="Filter by path or role…" value={fileFilter} onChange={e=>setFileFilter(e.currentTarget.value)}/>
      {query && !visibleFiles.length && !visibleMissing.length && <p className="ptp__hint" role="status">No matching scripts.</p>}
      {visibleFiles.map(f => <button key={f.path} type="button" className={'ptp__file' + (f.path === current ? ' is-on' : '')} onClick={() => void open(f.path)} title={f.role}>
        <span>{f.path.replace(/^scripts\//, '')}</span><small>{f.role.startsWith('module') ? 'module' : f.role}</small></button>)}
      {visibleMissing.map(m => <div key={m} className="ptp__file is-missing" title="Listed in rules or the map, file not found"><AlertTriangle size={11}/><span>{m}</span></div>)}
      {!query && !files.length && !missing.length && <p className="ptp__hint">No scripts yet.</p>}
    </aside>
    <section className="ptp__editor">
      <nav className="console__views" aria-label="Script views">
        <button type="button" aria-pressed={view==='source'} onClick={()=>setView('source')}>Source</button>
        <button type="button" aria-pressed={view==='log'} onClick={()=>setView('log')}>Play-test log</button>
        <label className="scripts-page__restart"><input type="checkbox" checked={restart===true}
          disabled={restart===null || updatingRestart} onChange={e=>void changeRestart(e.target.checked)}/> Restart on Lua changes</label>
      </nav>
      {view === 'log' ? <ScriptPlayLog playing={ctx.playing}/> : <>
      <div className="ptp__edhead">
        <b>{current || 'No script open'}{dirty && ' •'}</b>
        <button type="button" className="au-button au-button--sm au-button--primary" disabled={!current || !dirty || busy} onClick={() => void save()}><Save size={13}/>Save</button>
        <button type="button" className="au-button au-button--sm" disabled={busy} onClick={() => void runCheck()} title="Compile every script and run a 30 s bot match on the open map">
          {busy ? <StudioLoader size={16}/> : <Play size={13}/>}Check</button>
      </div>
      {status && <div className={'ptp__status ' + (status.ok ? 'is-ok' : 'is-error')} role={status.ok ? 'status' : 'alert'}>{status.text}</div>}
      <div className="ptp__code">
        <pre className="ptp__gutter" aria-hidden>{Array.from({ length: lines }, (_, i) => i + 1).join('\n')}</pre>
        <textarea aria-label="Lua source" ref={editor} spellCheck={false} value={text} disabled={!current} onChange={e => setText(e.target.value)} onKeyDown={onKey}
          onScroll={e => { const g = e.currentTarget.previousElementSibling as HTMLElement | null; if (g) g.scrollTop = e.currentTarget.scrollTop; }}/>
      </div>
      {check && <div className={'ptp__check-out ' + (check.ok ? 'is-ok' : 'is-error')}>
        <b>{check.ok ? <><CheckCircle2 size={12}/> No errors</> : <><AlertTriangle size={12}/> {check.errors.length} error{check.errors.length > 1 ? 's' : ''}</>}</b>
        {check.errors.map((e, i) => <div key={'e' + i} className="ptp__err">{e}</div>)}
        {check.log.slice(-40).map((l, i) => <div key={'l' + i}>{l}</div>)}
      </div>}
    </>}
    </section>
  </div>;
}

/* ---------------- Input actions (input/actions.json) ---------------- */
type InputAction = StudioInputAsset['actions'][number];
type InputContext = StudioInputAsset['contexts'][number];
type InputMapping = InputContext['mappings'][number];
function InputActionName({ name, rename, reject }: { name: string; rename: (value: string) => void; reject: () => void }) {
  const [draft, setDraft] = useState(name);
  useEffect(() => setDraft(name), [name]);
  return <input className="au-input" aria-label="Action name" value={draft}
    onChange={e => { setDraft(e.target.value); rename(e.target.value); }}
    onKeyDown={e => { if (e.key === 'Enter') e.currentTarget.blur(); }}
    onBlur={() => { if (draft !== name) { setDraft(name); reject(); } }}/>;
}
export function InputPanel(ctx: Ctx) {
  const path = ctx.snapshot?.project.path ?? '';
  const [conflictReport, setConflictReport] = useState<{asset: StudioInputAsset; project: string; total: number;
    rows: { higher: string; lower: string; shadowed: boolean }[] } | null>(null);
  const [capturePolicy, setCapturePolicy] = useState('swap');
  const [info, setInfo] = useState<StudioInputInfo | null>(null);
  const [asset, setAsset] = useState<StudioInputAsset>({ version: 1, actions: [], contexts: [] });
  const [dirty, setDirty] = useState(false);
  const [status, setStatus] = useState<{ ok: boolean; text: string } | null>(null);
  const load = useCallback(async () => {
    try { const r = await invoke('studio.inputGet', {}); setInfo(r); setAsset(r.asset); setDirty(false); setStatus(r.error ? { ok: false, text: r.error } : null); }
    catch (e) { setStatus({ ok: false, text: message(e) }); }
  }, []);
  useEffect(() => { if (path) void load(); }, [path, load]);
  const edit = (next: StudioInputAsset) => { setAsset(next); setDirty(true); };
  const save = async () => {
    try { const r = await invoke('studio.inputSet', { asset }); setInfo(r); setAsset(r.asset); setDirty(false); setStatus({ ok: true, text: 'Saved ' + r.path }); }
    catch (e) { setStatus({ ok: false, text: message(e) }); }
  };
  if (!path) return <div className="tool__empty">Open a project to edit its input actions.</div>;
  const setAction = (i: number, a: Partial<InputAction>) => edit({ ...asset, actions: asset.actions.map((x, n) => n === i ? { ...x, ...a } : x) });
  const setContext = (i: number, c: Partial<InputContext>) => edit({ ...asset, contexts: asset.contexts.map((x, n) => n === i ? { ...x, ...c } : x) });
  const setMapping = (ci: number, mi: number, m: Partial<InputMapping>) =>
    setContext(ci, { mappings: asset.contexts[ci].mappings.map((x, n) => n === mi ? { ...x, ...m } : x) });
  const bindKey = (ci: number, mi: number, code: string) => {
    const mappings = asset.contexts[ci].mappings;
    const conflicts = mappings.filter((m, i) => i !== mi && m.control.device === 'keyboard' && m.control.code === code);
    if (conflicts.length && capturePolicy === 'reject') {
      setStatus({ ok: false, text: 'That key is already used in this context.' });
      return;
    }
    if (conflicts.length > 1 && capturePolicy === 'swap') {
      setStatus({ ok: false, text: 'Cannot swap a key used by multiple bindings.' });
      return;
    }
    setContext(ci, { mappings: mappings.map((m, i) => {
      if (i === mi) return { ...m, control: { device: 'keyboard', code } };
      if (capturePolicy === 'swap' && m === conflicts[0]) return { ...m, control: mappings[mi].control };
      return m;
    }) });
    setStatus({ ok: true, text: 'Bound ' + code + ' to ' + mappings[mi].action + '.' });
  };
  const codes = (device: string): string[] => device === 'keyboard' ? info?.keys ?? [] : device === 'gamepadButton' ? info?.padButtons ?? []
    : device === 'gamepadAxis' ? info?.padAxes ?? [] : device === 'xrButton' ? info?.xrButtons ?? []
    : device === 'xrAxis' ? info?.xrAxes ?? [] : device === 'mouseButton' ? ['left', 'right', 'middle', 'x1', 'x2']
    : device === 'mouseAxis' || device === 'mouseWheel' ? ['x', 'y'] : [];
  const unique = (base: string, taken: string[]) => { let n = base, i = 2; while (taken.includes(n)) n = base + i++; return n; };
  const nextId = () => 1 + Math.max(0, ...asset.contexts.flatMap(c => c.mappings.map(m => m.id ?? 0)));
  return <div className="ptp ptp--input">
    <div className="ptp__edhead">
      {info?.presets && (['fps', 'rts', 'xr'] as const).filter(key => info.presets![key]).map(key =>
        <button type="button" key={key} className="au-button au-button--sm" title="Replace the draft bindings. Save to write them to the project."
          onClick={() => { edit(info.presets![key]!); setStatus({ ok: true, text: key.toUpperCase() + ' defaults loaded into the draft.' }); }}>
          Use {key.toUpperCase()} defaults
        </button>)}
      <button type="button" className="au-button au-button--sm" onClick={() => {
        void invoke('studio.inputConflicts', { asset }).then(report => setConflictReport({ ...report, asset, project: path }))
          .catch(e => setStatus({ ok: false, text: message(e) }));
      }}>Check conflicts</button>
      <label>On key conflict <select className="au-input" value={capturePolicy} onChange={e => setCapturePolicy(e.target.value)}>
        <option value="swap">Swap keys</option><option value="reject">Reject duplicate</option><option value="allow">Allow duplicate</option>
      </select></label>
      <b>{info?.path ?? 'input/actions.json'}{!info?.exists && ' (new)'}{dirty && ' •'}</b>
      <button type="button" className="au-button au-button--sm au-button--primary" disabled={!dirty} onClick={() => void save()}><Save size={13}/>Save</button>
      <button type="button" className="au-button au-button--sm" disabled={!dirty} onClick={() => void load()}><RotateCcw size={13}/>Revert</button>
    </div>
    {status && <div className={'ptp__status ' + (status.ok ? 'is-ok' : 'is-error')} role={status.ok ? 'status' : 'alert'}>{status.text}</div>}
    <div className="ptp__scroll">
      <PreviewInputSettings/>
      {conflictReport?.asset === asset && conflictReport.project === path && <section aria-label="Control conflicts">
        <h4>Control conflicts ({conflictReport.total})</h4>
        {conflictReport.total === 0 ? <p>No shared controls in active contexts.</p> :
          <table className="ptp__table"><thead><tr><th>Earlier binding</th><th>Later binding</th><th>Result</th></tr></thead>
            <tbody>{conflictReport.rows.map((row, i) => <tr key={i}><td>{row.higher}</td><td>{row.lower}</td>
              <td>{row.shadowed ? 'Later binding shadowed' : 'Shared control'}</td></tr>)}</tbody></table>}
        {conflictReport.total > conflictReport.rows.length && <p>Showing the first {conflictReport.rows.length} conflicts.</p>}
      </section>}
      <h4>Actions <small>what the player can do</small>
        <button type="button" className="au-button au-button--ghost au-button--sm" onClick={() => edit({ ...asset, actions: [...asset.actions, { name: unique('Action', asset.actions.map(a => a.name)), type: 'bool' }] })}><Plus size={12}/>Action</button></h4>
      <table className="ptp__table ptp__table--rows"><tbody>
        {asset.actions.map((a, i) => <tr key={i}>
          <td><InputActionName name={a.name} rename={value => {
            const next = changeInputAction(asset, i, value);
            if (next !== asset) edit(next);
          }} reject={() => setStatus({ ok: false, text: 'Enter a unique, nonempty action name.' })}/></td>
          <td><select className="au-input" value={a.type} onChange={e => setAction(i, { type: e.target.value as InputAction['type'] })}>
            {['bool', 'axis1D', 'axis2D', 'axis3D'].map(t => <option key={t}>{t}</option>)}</select></td>
          <td><InputModifiers items={a.modifiers} onChange={modifiers => setAction(i, { modifiers })}/></td>
          <td><InputTriggers items={a.triggers} actions={asset.actions} onChange={triggers => setAction(i, { triggers })}/></td>
          <td><button type="button" className="au-button au-button--icon au-button--ghost au-button--sm" title="Delete action"
            onClick={() => edit(changeInputAction(asset, i, null))}><Trash2 size={12}/></button></td>
        </tr>)}
      </tbody></table>
      {!asset.actions.length && <p className="ptp__hint">No actions. Add one, then bind keys to it in a context.</p>}
      <h4>Contexts <small>sets of bindings, higher priority wins</small>
        <button type="button" className="au-button au-button--ghost au-button--sm" onClick={() => edit({ ...asset, contexts: [...asset.contexts, { name: unique('Gameplay', asset.contexts.map(c => c.name)), priority: 0, active: true, mappings: [] }] })}><Plus size={12}/>Context</button></h4>
      {asset.contexts.map((c, ci) => <div key={ci} className="ptp__ctx">
        <div className="ptp__ctxhead">
          <input className="au-input" value={c.name} onChange={e => setContext(ci, { name: e.target.value })}/>
          <label>Priority <input className="au-input ptp__narrow" type="number" value={c.priority ?? 0} onChange={e => setContext(ci, { priority: Math.round(Number(e.target.value) || 0) })}/></label>
          <label className="ptp__check"><input type="checkbox" checked={c.active ?? false} onChange={e => setContext(ci, { active: e.target.checked })}/>Active</label>
          <button type="button" className="au-button au-button--icon au-button--ghost au-button--sm" title="Delete context" onClick={() => edit({ ...asset, contexts: asset.contexts.filter((_, n) => n !== ci) })}><Trash2 size={12}/></button>
        </div>
        <ContextBindingWarnings actions={asset.actions} context={c}/>
        <table className="ptp__table ptp__table--rows"><tbody>
          {c.mappings.map((m, mi) => <tr key={mi}>
            <td><select aria-label="Bound action" className="au-input" value={m.action} onChange={e => setMapping(ci, mi, { action: e.target.value })}>
              {asset.actions.map(a => <option key={a.name}>{a.name}</option>)}</select></td>
            <td><select aria-label="Input device" className="au-input" value={m.control.device} onChange={e => setMapping(ci, mi, { control: { device: e.target.value, code: codes(e.target.value)[0] ?? 0 } })}>
              {(info?.devices ?? []).map(d => <option key={d}>{d}</option>)}</select></td>
            <td>{codes(m.control.device).length
              ? <select aria-label="Control" className="au-input" value={String(m.control.code)} onChange={e => setMapping(ci, mi, { control: { ...m.control, code: e.target.value } })}>
                  {codes(m.control.device).map(k => <option key={k}>{k}</option>)}</select>
              : <input className="au-input ptp__narrow" type="number" value={Number(m.control.code) || 0} onChange={e => setMapping(ci, mi, { control: { ...m.control, code: Math.round(Number(e.target.value) || 0) } })}/>}</td>
            <td>{(m.control.device === 'touch' || m.control.device === 'gamepadAxis' || m.control.device === 'gamepadButton' || m.control.device === 'voice' || m.control.device === 'xrButton' || m.control.device === 'xrAxis') &&
              <label>{m.control.device.startsWith('xr') ? 'Hand' : 'Device index'} <select className="au-input ptp__narrow" value={m.control.deviceIndex ?? 0}
                onChange={e => setMapping(ci, mi, { control: { ...m.control, deviceIndex: Number(e.target.value) } })}>
                {Array.from({ length: m.control.device === 'touch' ? 32 : m.control.device.startsWith('xr') ? 2 : 4 }, (_, index) =>
                  <option key={index} value={index}>{m.control.device.startsWith('xr') ? (index ? 'right hand' : 'left hand') : index}</option>)}
              </select></label>}</td>
            <td><InputModifiers items={m.modifiers} onChange={modifiers => setMapping(ci, mi, { modifiers })}/></td>
            <td><InputTriggers items={m.triggers} actions={asset.actions} onChange={triggers => setMapping(ci, mi, { triggers })}/></td>
            <td><InputKeyCapture keys={info?.keys ?? []} bind={code => bindKey(ci, mi, code)}/></td>
            <td className="ptp__consume"><label className="ptp__check" title="Stop lower-priority contexts from seeing this input"><input type="checkbox" checked={m.consume ?? false} onChange={e => setMapping(ci, mi, { consume: e.target.checked })}/>Consume</label></td>
            <td><button type="button" className="au-button au-button--icon au-button--ghost au-button--sm" title="Delete binding" onClick={() => setContext(ci, { mappings: c.mappings.filter((_, n) => n !== mi) })}><Trash2 size={12}/></button></td>
          </tr>)}
        </tbody></table>
        <button type="button" className="au-button au-button--ghost au-button--sm" disabled={!asset.actions.length}
          onClick={() => setContext(ci, { mappings: [...c.mappings, { id: nextId(), action: asset.actions[0].name, control: { device: 'keyboard', code: 'Space' }, consume: false }] })}><Plus size={12}/>Binding</button>
      </div>)}
      <p className="ptp__hint">Input actions are presentation only: the deterministic simulation never reads them.</p>
    </div>
  </div>;
}

/* ---------------- Asset Audit ---------------- */
export function AuditPanel(ctx: Ctx) {
  const path = ctx.snapshot?.project.path ?? '';
  const [result, setResult] = useState<{ missing: { source: string; reference: string }[]; scanned: number; truncated: boolean } | null>(null);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState('');
  const scan = async () => {
    setBusy(true);
    try { setResult(await invoke('studio.assetAudit', {})); setError(''); }
    catch (e) { setError(message(e)); }
    finally { setBusy(false); }
  };
  useEffect(() => { setResult(null); }, [path]);
  if (!path) return <div className="tool__empty">Open a project to audit its asset references.</div>;
  return <div className="ptp">
    <div className="ptp__edhead">
      <button type="button" className="au-button au-button--sm au-button--primary" disabled={busy} onClick={() => void scan()}>
        {busy ? <StudioLoader size={16}/> : <ScanSearch size={13}/>}Scan references</button>
      {result && <span className="ptp__meta">{result.scanned} files checked · {result.missing.length} missing{result.truncated && ' · limit reached, partial'}</span>}
    </div>
    {error && <div className="tool__error" role="alert">{error}</div>}
    <div className="ptp__scroll">
      {result && !result.missing.length && <p className="ptp__ok"><CheckCircle2 size={13}/>No broken references found. This is a text scan of JSON, Lua, RML and RCSS files, not a full asset graph.</p>}
      {!!result?.missing.length && <table className="ptp__table ptp__audit">
        <thead><tr><th>File</th><th>Missing reference</th></tr></thead>
        <tbody>{result.missing.map((r, i) => <tr key={i}><td>{r.source}</td><td className="ptp__err">{r.reference}</td></tr>)}</tbody>
      </table>}
      {!result && <p className="ptp__hint">Finds quoted paths to images, models, sounds, scripts and UI files that point at no file in the project or the engine.</p>}
    </div>
  </div>;
}
