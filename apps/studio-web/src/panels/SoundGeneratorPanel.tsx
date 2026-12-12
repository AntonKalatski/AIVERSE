import { useEffect, useMemo, useRef, useState } from 'react';
import { Pause, Play, Save, Sparkles, Copy } from 'lucide-react';
import { StudioAlert, StudioBadge, StudioButton, StudioEmptyState, StudioInput, StudioPanel, StudioSelect, StudioTabs, StudioTextarea } from '../ui';
import { invoke } from '../bridge';
import './ToolPanel.css';
import './SoundGeneratorPanel.css';

// Sound Generator: describe an effect, an ambience or a piece of music in words, hear it (music as adaptive stems with
// an intensity slider, like setMusicIntensity in the game), then save it to audio.json as a description ("generate":
// deterministic, editable on pause in MARKUP) or as baked files. Ops: audio_generate_* (apps/editor/core/SoundGenOps.cpp).
type Kind = 'effect' | 'ambient' | 'music';
// eslint-disable-next-line @typescript-eslint/no-explicit-any
type OpResult = any;
interface Stem { name: string; intensity: number; seconds: number; peak: number; rms: number; channels: number; sampleRate: number; wav_base64?: string }
interface Preview { provider: string; summary: string; matched: string[]; ignored: string[]; stems: Stem[]; bpm?: number; loopSeconds?: number; synth?: unknown; generate: unknown }
interface Provider { id: string; name: string; kinds: string[]; runtime: boolean; remote: boolean }

const message = (e: unknown) => e instanceof Error ? e.message : String(e);
const op = async (project: string, name: string, params: Record<string, unknown> = {}): Promise<OpResult> =>
  (await invoke('studio.op', { expectedProject: project, op: name, params })).result;

const EXAMPLES: Record<Kind, string[]> = {
  effect: ['heavy distant explosion', 'retro coin pickup', 'laser shot', 'sword slash', 'шаги по гравию', 'тяжёлый взрыв', 'magic spell'],
  ambient: ['wind', 'rain', 'campfire crackle', 'engine hum', 'дождь', 'космический гул'],
  music: ['tense battle, 140 bpm, minor', 'calm exploration', 'epic orchestral boss theme', 'retro happy menu', 'грустный лофай', 'загадочный эмбиент'],
};

function bytesOf(b64: string): Uint8Array {
  const s = atob(b64);
  const out = new Uint8Array(s.length);
  for (let i = 0; i < s.length; ++i) out[i] = s.charCodeAt(i);
  return out;
}

/** Peak envelope of a 16-bit PCM WAV for a small waveform picture. */
function envelope(b64: string, buckets = 160): number[] {
  const bytes = bytesOf(b64);
  const view = new DataView(bytes.buffer);
  const pcm = new Int16Array(bytes.buffer.slice(44));
  const channels = view.getUint16(22, true) || 1;
  const frames = Math.floor(pcm.length / channels);
  const out: number[] = [];
  for (let b = 0; b < buckets; ++b) {
    let m = 0;
    const a = Math.floor(b * frames / buckets), e = Math.floor((b + 1) * frames / buckets);
    for (let f = a; f < e; ++f) m = Math.max(m, Math.abs(pcm[f * channels]) / 32768);
    out.push(m);
  }
  return out;
}

function Wave({ b64 }: { b64: string }) {
  const env = useMemo(() => envelope(b64), [b64]);
  const top = Math.max(0.05, ...env);
  return <svg className="sg__wave" viewBox={`0 0 ${env.length} 40`} preserveAspectRatio="none" aria-hidden="true">
    {env.map((v, i) => { const h = Math.max(0.5, 38 * v / top); return <rect key={i} x={i} y={20 - h / 2} width={0.8} height={h}/>; })}
  </svg>;
}

/** Plays music stems in sync and fades them in by intensity, the way the engine's adaptive layers do. */
class StemPlayer {
  private ctx: AudioContext | null = null;
  private nodes: { gain: GainNode; source: AudioBufferSourceNode; at: number }[] = [];
  async play(stems: Stem[], intensity: number) {
    this.stop();
    this.ctx = new AudioContext();
    const ctx = this.ctx;
    const buffers = await Promise.all(stems.map(s => ctx.decodeAudioData(bytesOf(s.wav_base64 ?? '').buffer.slice(0) as ArrayBuffer)));
    const start = ctx.currentTime + 0.05;
    this.nodes = buffers.map((buf, i) => {
      const source = ctx.createBufferSource();
      source.buffer = buf; source.loop = true;
      const gain = ctx.createGain();
      gain.gain.value = intensity >= stems[i].intensity ? 1 : 0;
      source.connect(gain).connect(ctx.destination);
      source.start(start);
      return { gain, source, at: stems[i].intensity };
    });
  }
  intensity(v: number) {
    if (!this.ctx) return;
    for (const n of this.nodes) n.gain.gain.linearRampToValueAtTime(v >= n.at ? 1 : 0, this.ctx.currentTime + 1.5);
  }
  stop() {
    for (const n of this.nodes) { try { n.source.stop(); } catch { /* already stopped */ } }
    this.nodes = [];
    void this.ctx?.close();
    this.ctx = null;
  }
  get playing() { return this.ctx !== null; }
}

export default function SoundGeneratorPanel({ projectPath }: { projectPath: string }) {
  const [kind, setKind] = useState<Kind>('effect');
  const [text, setText] = useState(EXAMPLES.effect[0]);
  const [seed, setSeed] = useState(0);
  const [variations, setVariations] = useState(3);
  const [bpm, setBpm] = useState(0);
  const [bars, setBars] = useState(8);
  const [keyName, setKeyName] = useState('');
  const [providers, setProviders] = useState<Provider[]>([]);
  const [provider, setProvider] = useState('');
  const [preview, setPreview] = useState<Preview | null>(null);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState('');
  const [note, setNote] = useState('');
  const [name, setName] = useState('');
  const [mode, setMode] = useState('describe');
  const [intensity, setIntensity] = useState(1);
  const [playing, setPlaying] = useState(false);
  const player = useRef(new StemPlayer());

  useEffect(() => {
    if (!projectPath) return;
    op(projectPath, 'audio_generate_providers').then(r => setProviders(r.providers ?? [])).catch(e => setError(message(e)));
    return () => player.current.stop();
  }, [projectPath]);
  useEffect(() => { player.current.stop(); setPlaying(false); setPreview(null); setNote(''); setMode('describe'); }, [kind]);

  const usable = providers.filter(p => p.kinds.includes(kind === 'music' ? 'music' : kind === 'ambient' ? 'ambient' : 'effect') ||
    (kind === 'ambient' && p.kinds.includes('effect')));
  const builtin = !provider || provider === 'sfx.procedural' || provider === 'music.procedural';

  const params = (): Record<string, unknown> => {
    const p: Record<string, unknown> = { kind, text };
    if (seed) p.seed = seed;
    if (provider) p.provider = provider;
    if (kind === 'music') { p.bars = bars; if (bpm) p.bpm = bpm; if (keyName) p.key = keyName; p.includeAudio = true; }
    else p.variations = variations;
    return p;
  };

  async function generate() {
    if (!text.trim()) return;
    setBusy(true); setError(''); setNote('');
    player.current.stop(); setPlaying(false);
    try { setPreview(await op(projectPath, 'audio_generate_preview', params())); }
    catch (e) { setError(message(e)); }
    finally { setBusy(false); }
  }

  async function save() {
    if (!name.trim()) { setError('Enter a name for the sound or music in audio.json'); return; }
    setBusy(true); setError('');
    try {
      const p = params();
      delete p.includeAudio;
      if (kind === 'music') delete p.kind;
      const r = await op(projectPath, kind === 'music' ? 'audio_generate_music' : 'audio_generate_sound',
        { ...p, name, mode: builtin ? mode : 'bake', ...(kind === 'ambient' ? { bus: 'ambient', loop: true } : {}) });
      setNote(r.summary ?? 'Saved');
    } catch (e) { setError(message(e)); }
    finally { setBusy(false); }
  }

  async function copyPatch() {
    if (!name.trim()) { setError('Enter the name of the sound or music to change in the running game'); return; }
    try {
      const r = await op(projectPath, 'audio_generate_livepatch', kind === 'music'
        ? { target: 'music', name, text, bars, ...(bpm ? { bpm } : {}), ...(seed ? { seed } : {}) }
        : { target: 'sound', name, text, variations, preview: true, ...(seed ? { seed } : {}) });
      await navigator.clipboard?.writeText(JSON.stringify({ kind: r.kind, target: r.target, payload_base64: r.payload_base64 }));
      setNote(`Copied ${r.target}: send it with livepatch_propose while the game is paused in MARKUP`);
    } catch (e) { setError(message(e)); }
  }

  async function togglePlay() {
    if (!preview) return;
    if (player.current.playing) { player.current.stop(); setPlaying(false); return; }
    try { await player.current.play(preview.stems, intensity); setPlaying(true); } catch (e) { setError(message(e)); }
  }

  if (!projectPath) return <StudioEmptyState title="No project" description="Open a game to generate sounds for it."/>;

  return <StudioPanel title="Sound Generator" subtitle="Describe a sound or music in words, listen, save to audio.json" className="sg">
    <StudioTabs<Kind> label="What to generate" selected={kind} onChange={k => { setKind(k); setText(EXAMPLES[k][0]); }}
      items={[{ id: 'effect', label: 'Effect' }, { id: 'ambient', label: 'Ambience' }, { id: 'music', label: 'Music' }]}/>
    <div className="sg__form">
      <StudioTextarea aria-label="Description" rows={2} value={text} onChange={e => setText(e.target.value)}
        onKeyDown={e => { if (e.key === 'Enter' && (e.metaKey || e.ctrlKey)) void generate(); }}/>
      <div className="sg__chips">{EXAMPLES[kind].map(x => <button key={x} type="button" className="sg__chip" onClick={() => setText(x)}>{x}</button>)}</div>
      <div className="sg__row">
        <label>Provider<StudioSelect value={provider} onChange={e => setProvider(e.target.value)}>
          <option value="">Built-in (procedural)</option>
          {usable.filter(p => !p.id.endsWith('.procedural')).map(p => <option key={p.id} value={p.id}>{p.name}{p.remote ? ' (model)' : ''}</option>)}
        </StudioSelect></label>
        <label>Seed<StudioInput type="number" min={0} value={seed} onChange={e => setSeed(Math.max(0, Number(e.target.value) || 0))}/></label>
        {kind !== 'music' && <label>Takes<StudioInput type="number" min={1} max={8} value={variations} onChange={e => setVariations(Math.min(8, Math.max(1, Number(e.target.value) || 1)))}/></label>}
        {kind === 'music' && <>
          <label>BPM<StudioInput type="number" min={0} max={240} value={bpm} placeholder="auto" onChange={e => setBpm(Math.min(240, Math.max(0, Number(e.target.value) || 0)))}/></label>
          <label>Bars<StudioInput type="number" min={2} max={64} value={bars} onChange={e => setBars(Math.min(64, Math.max(2, Number(e.target.value) || 8)))}/></label>
          <label>Key<StudioSelect value={keyName} onChange={e => setKeyName(e.target.value)}>
            <option value="">auto</option>{['C', 'C#', 'D', 'Eb', 'E', 'F', 'F#', 'G', 'Ab', 'A', 'Bb', 'B'].map(k => <option key={k}>{k}</option>)}
          </StudioSelect></label>
        </>}
        <StudioButton variant="primary" loading={busy} onClick={() => void generate()}><Sparkles size={14}/> Generate</StudioButton>
      </div>
    </div>
    {error && <StudioAlert tone="danger">{error}</StudioAlert>}
    {preview && <div className="sg__result">
      <div className="sg__summary"><StudioBadge tone="accent">{preview.provider}</StudioBadge> {preview.summary}</div>
      <div className="sg__words">
        {preview.matched.map(w => <span key={'m' + w} className="sg__word sg__word--used">{w}</span>)}
        {preview.ignored.map(w => <span key={'i' + w} className="sg__word" title="not used">{w}</span>)}
      </div>
      {kind === 'music' && <div className="sg__mix">
        <StudioButton onClick={() => void togglePlay()}>{playing ? <Pause size={14}/> : <Play size={14}/>} {playing ? 'Stop' : 'Play mix'}</StudioButton>
        <label className="sg__intensity">Intensity {intensity.toFixed(2)}
          <input type="range" min={0} max={1} step={0.05} value={intensity}
            onChange={e => { const v = Number(e.target.value); setIntensity(v); player.current.intensity(v); }}/></label>
        {preview.bpm ? <span className="sg__meta">{Math.round(preview.bpm)} bpm, loop {preview.loopSeconds?.toFixed(1)} s</span> : null}
      </div>}
      <ul className="sg__stems">{preview.stems.map(s => <li key={s.name} className={kind === 'music' && intensity < s.intensity ? 'sg__stem sg__stem--off' : 'sg__stem'}>
        <div className="sg__stem-head"><b>{s.name}</b>
          {kind === 'music' && <span className="sg__meta">fades in at {s.intensity.toFixed(2)}</span>}
          <span className="sg__meta">{s.seconds.toFixed(2)} s, peak {(s.peak * 100).toFixed(0)}%</span></div>
        {s.wav_base64 && <Wave b64={s.wav_base64}/>}
        {s.wav_base64 && kind !== 'music' && <audio controls preload="none" src={'data:audio/wav;base64,' + s.wav_base64}/>}
      </li>)}</ul>
      <div className="sg__save">
        <StudioInput aria-label="Name in audio.json" placeholder={kind === 'music' ? 'music name, e.g. battle' : 'sound name, e.g. explosion'}
          value={name} onChange={e => setName(e.target.value.replace(/[^A-Za-z0-9_.-]/g, ''))}/>
        {builtin && <StudioSelect aria-label="How to save" value={mode} onChange={e => setMode(e.target.value)}>
          <option value="describe">Keep description (tiny, editable)</option>
          <option value="bake">Bake WAV files</option>
          {kind !== 'music' && <option value="synth">Editable synth layers</option>}
        </StudioSelect>}
        <StudioButton variant="primary" loading={busy} onClick={() => void save()}><Save size={14}/> Save to audio.json</StudioButton>
        {builtin && <StudioButton onClick={() => void copyPatch()} title="LivePatch for a game paused in MARKUP"><Copy size={14}/> MARKUP patch</StudioButton>}
      </div>
      {note && <StudioAlert tone="success">{note}</StudioAlert>}
    </div>}
  </StudioPanel>;
}
