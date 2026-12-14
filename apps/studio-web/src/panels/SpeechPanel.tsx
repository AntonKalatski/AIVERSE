import { useEffect, useMemo, useState } from 'react';
import { Mic, Save, Trash2, Wand2 } from 'lucide-react';
import { StudioAlert, StudioBadge, StudioButton, StudioCheckbox, StudioEmptyState, StudioInput, StudioPanel, StudioSelect, StudioTextarea } from '../ui';
import { invoke } from '../bridge';
import './ToolPanel.css';
import './SpeechPanel.css';

// Speech (VOCE): the game's voices from audio.json "speech", tuned with sliders and heard on a line with word timing and
// mouth keys; baked external voices (Piper, a cloud TTS) list their lines and bake the missing ones. Ops: speech_*
// (apps/editor/core/SpeechOps.cpp), the same the MCP agent uses.
// eslint-disable-next-line @typescript-eslint/no-explicit-any
type OpResult = any;
interface Voice {
  name: string; pitch: number; pitchRange: number; formantScale: number; rate: number; breathiness: number; roughness: number;
  tilt: number; volume: number; whisper: boolean; robot: boolean; seed: number; vary: boolean; lang: string; sound?: string; baked?: string; neural?: string; speaker?: number;
}
interface Word { text: string; start: number; end: number; phonemes: string; lang: string }
interface Key { time: number; viseme: string; weight: number }
interface Preview { source: string; ipa?: string; seconds: number; words: Word[]; visemes: Key[]; wav_base64?: string; summary: string; warnings: string[] }
interface Line { voice: string; key: string; text: string; status: string; error?: string }

const message = (e: unknown) => e instanceof Error ? e.message : String(e);
const op = async (project: string, name: string, params: Record<string, unknown> = {}): Promise<OpResult> =>
  (await invoke('studio.op', { expectedProject: project, op: name, params })).result;

// Ranges of speech::validate (engine/audio/speech/SpeechRender.cpp).
const SLIDERS: { key: keyof Voice; label: string; min: number; max: number; step: number }[] = [
  { key: 'pitch', label: 'Pitch, Hz', min: 40, max: 600, step: 1 },
  { key: 'pitchRange', label: 'Intonation', min: 0, max: 4, step: 0.05 },
  { key: 'formantScale', label: 'Vocal tract', min: 0.6, max: 1.6, step: 0.01 },
  { key: 'rate', label: 'Rate', min: 0.25, max: 4, step: 0.05 },
  { key: 'breathiness', label: 'Breath', min: 0, max: 1, step: 0.01 },
  { key: 'roughness', label: 'Roughness', min: 0, max: 1, step: 0.01 },
  { key: 'tilt', label: 'Darkness', min: 0.3, max: 2.5, step: 0.05 },
  { key: 'volume', label: 'Volume', min: 0, max: 1, step: 0.01 },
];
const EXAMPLES = ['Стой! Кто идёт?', 'Здравствуй, путник. Дорога на север закрыта.', 'Hello, traveller. The north road is closed.',
  'Я нашёл *древний* з+амок. [pause 300] Идём.', 'Mission complete. Returning to base.'];
const VISEME_CLASS: Record<string, string> = { silence: 'sp__vis--sil', aa: 'sp__vis--aa', ee: 'sp__vis--ee', oh: 'sp__vis--oh', fv: 'sp__vis--fv', mbp: 'sp__vis--mbp' };

function bytesOf(b64: string): Uint8Array {
  const s = atob(b64);
  const out = new Uint8Array(s.length);
  for (let i = 0; i < s.length; ++i) out[i] = s.charCodeAt(i);
  return out;
}

function envelope(b64: string, buckets = 240): number[] {
  const bytes = bytesOf(b64);
  const pcm = new Int16Array(bytes.buffer.slice(44));
  const out: number[] = [];
  for (let b = 0; b < buckets; ++b) {
    let m = 0;
    const a = Math.floor(b * pcm.length / buckets), e = Math.floor((b + 1) * pcm.length / buckets);
    for (let i = a; i < e; ++i) m = Math.max(m, Math.abs(pcm[i]) / 32768);
    out.push(m);
  }
  return out;
}

/** Waveform with word spans above and the mouth keys below, all on one time axis. */
function Timeline({ preview }: { preview: Preview }) {
  const env = useMemo(() => preview.wav_base64 ? envelope(preview.wav_base64) : [], [preview.wav_base64]);
  const top = Math.max(0.05, ...env);
  const W = env.length || 240, T = Math.max(preview.seconds, 0.01);
  const x = (t: number) => (t / T) * W;
  return <svg className="sp__timeline" viewBox={`0 0 ${W} 72`} preserveAspectRatio="none" role="img"
    aria-label={`Waveform ${preview.seconds.toFixed(2)} seconds with ${preview.words.length} words`}>
    {preview.words.map((w, i) => <rect key={'w' + i} className={i % 2 ? 'sp__span sp__span--b' : 'sp__span'} x={x(w.start)} y={0} width={Math.max(0.5, x(w.end) - x(w.start))} height={52}/>)}
    {env.map((v, i) => { const h = Math.max(0.5, 44 * v / top); return <rect key={i} className="sp__bar" x={i} y={26 - h / 2} width={0.8} height={h}/>; })}
    {preview.visemes.map((k, i) => {
      const next = preview.visemes[i + 1]?.time ?? T;
      return <rect key={'v' + i} className={'sp__vis ' + (VISEME_CLASS[k.viseme] ?? '')} x={x(k.time)} y={56} width={Math.max(0.3, x(next) - x(k.time))} height={14}/>;
    })}
  </svg>;
}

export default function SpeechPanel({ projectPath }: { projectPath: string }) {
  const [voices, setVoices] = useState<Voice[]>([]);
  const [presets, setPresets] = useState<string[]>([]);
  const [selected, setSelected] = useState('default');
  const [edit, setEdit] = useState<Voice | null>(null);
  const [preset, setPreset] = useState('');
  const [newName, setNewName] = useState('');
  const [text, setText] = useState(EXAMPLES[0]);
  const [preview, setPreview] = useState<Preview | null>(null);
  const [lines, setLines] = useState<Line[] | null>(null);
  const [busy, setBusy] = useState('');
  const [error, setError] = useState('');
  const [note, setNote] = useState('');

  async function reload(keep?: string) {
    const r = await op(projectPath, 'speech_voices');
    setVoices(r.voices ?? []);
    setPresets(r.presets ?? []);
    const name = keep ?? selected;
    const v = (r.voices as Voice[]).find(x => x.name === name) ?? r.voices[0];
    setSelected(v.name);
    setEdit({ ...v });
    setPreset('');
  }

  useEffect(() => {
    if (!projectPath) return;
    reload('default').catch(e => setError(message(e)));
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [projectPath]);
  useEffect(() => { setLines(null); }, [selected]);

  const definition = (): Record<string, unknown> => {
    if (!edit) return {};
    const d: Record<string, unknown> = {};
    if (preset) d.preset = preset;
    for (const s of SLIDERS) d[s.key] = edit[s.key];
    d.whisper = edit.whisper; d.robot = edit.robot; d.vary = edit.vary; d.seed = edit.seed; d.lang = edit.lang;
    if (edit.sound) d.sound = edit.sound;
    if (edit.baked) d.baked = edit.baked;
    if (edit.neural) d.neural = edit.neural;
    if (edit.speaker) d.speaker = edit.speaker;
    return d;
  };

  async function run(label: string, fn: () => Promise<void>) {
    setBusy(label); setError(''); setNote('');
    try { await fn(); } catch (e) { setError(message(e)); } finally { setBusy(''); }
  }

  const speak = () => run('speak', async () => {
    if (!text.trim()) return;
    // a saved voice with baked lines plays its file; while editing, the sliders are heard
    const saved = voices.find(v => v.name === selected);
    const unchanged = saved && edit && !preset && JSON.stringify(saved) === JSON.stringify(edit);
    setPreview(await op(projectPath, 'speech_preview', unchanged && selected !== 'default' ? { text, voice: selected } : { text, define: definition() }));
  });
  const save = () => run('save', async () => {
    const name = selected === 'default' ? newName : selected;
    if (!name) { setError('Name the voice to save it (the built-in default cannot be changed)'); return; }
    const r = await op(projectPath, 'speech_voice_set', { name, voice: definition() });
    setNote(r.summary);
    await reload(name);
  });
  const remove = () => run('delete', async () => {
    const r = await op(projectPath, 'speech_voice_set', { name: selected, voice: null });
    setNote(r.summary);
    await reload('default');
  });
  const listLines = () => run('lines', async () => { setLines((await op(projectPath, 'speech_lines', { voice: selected })).lines ?? []); });
  const bake = () => run('bake', async () => {
    const r = await op(projectPath, 'speech_bake', { voice: selected });
    setNote(r.summary);
    setLines((await op(projectPath, 'speech_lines', { voice: selected })).lines ?? []);
  });

  if (!projectPath) return <StudioEmptyState title="No project" description="Open a game to give its characters voices."/>;
  const isNew = selected === 'default';
  const savedBaked = voices.find(v => v.name === selected)?.baked;

  return <StudioPanel title="Speech" subtitle="Character voices (VOCE): tune, listen, bake external voices" className="sp">
    <div className="sp__row">
      <label>Voice<StudioSelect value={selected} onChange={e => { const v = voices.find(x => x.name === e.target.value); setSelected(e.target.value); if (v) setEdit({ ...v }); setPreset(''); }}>
        {voices.map(v => <option key={v.name} value={v.name}>{v.name}{v.neural ? ' (neural)' : v.baked ? ' (baked)' : ''}</option>)}
      </StudioSelect></label>
      <label>Start from<StudioSelect value={preset} onChange={e => setPreset(e.target.value)}>
        <option value="">current values</option>{presets.map(p => <option key={p}>{p}</option>)}
      </StudioSelect></label>
      {edit && <label>Language<StudioSelect value={edit.lang} onChange={e => setEdit({ ...edit, lang: e.target.value })}>
        <option value="auto">auto</option><option value="ru">ru</option><option value="en">en</option>
      </StudioSelect></label>}
    </div>
    {preset && <p className="sp__meta">The preset sets the base; the sliders below then override it when you save.</p>}
    {edit && <div className="sp__sliders">
      {SLIDERS.map(s => <label key={s.key}>{s.label} <span className="sp__meta">{Number(edit[s.key]).toFixed(s.step < 1 ? 2 : 0)}</span>
        <input type="range" min={s.min} max={s.max} step={s.step} value={Number(edit[s.key])}
          onChange={e => setEdit({ ...edit, [s.key]: Number(e.target.value) })}/></label>)}
      <div className="sp__checks">
        <StudioCheckbox label="Whisper" checked={edit.whisper} onChange={e => setEdit({ ...edit, whisper: e.target.checked })}/>
        <StudioCheckbox label="Robot" checked={edit.robot} onChange={e => setEdit({ ...edit, robot: e.target.checked })}/>
        <StudioCheckbox label="Vary per character" checked={edit.vary} onChange={e => setEdit({ ...edit, vary: e.target.checked })}/>
      </div>
      <label className="sp__wide">Baked lines folder (external voice)
        <StudioInput placeholder={`speech/${isNew ? 'name' : selected}`} value={edit.baked ?? ''}
          onChange={e => setEdit({ ...edit, baked: e.target.value.replace(/[^A-Za-z0-9_./-]/g, '') || undefined })}/></label>
      <label className="sp__wide">Neural model on the device (Piper .onnx, its .onnx.json beside it)
        <StudioInput placeholder="voices/ru-irinia-medium.onnx" value={edit.neural ?? ''}
          onChange={e => setEdit({ ...edit, neural: e.target.value.replace(/[^A-Za-z0-9_./-]/g, '') || undefined })}/></label>
    </div>}
    <div className="sp__form">
      <StudioTextarea aria-label="Line to speak" rows={2} value={text} onChange={e => setText(e.target.value)}/>
      <div className="sp__chips">{EXAMPLES.map(x => <button key={x} type="button" className="sp__chip" onClick={() => setText(x)}>{x}</button>)}</div>
      <div className="sp__row">
        <StudioButton variant="primary" loading={busy === 'speak'} onClick={() => void speak()}><Mic size={14}/> Speak</StudioButton>
        {isNew && <StudioInput aria-label="New voice name" placeholder="new voice name, e.g. guard" value={newName}
          onChange={e => setNewName(e.target.value.replace(/[^A-Za-z0-9_.-]/g, ''))}/>}
        <StudioButton loading={busy === 'save'} onClick={() => void save()}><Save size={14}/> {isNew ? 'Save as new voice' : 'Save voice'}</StudioButton>
        {!isNew && <StudioButton loading={busy === 'delete'} onClick={() => void remove()}><Trash2 size={14}/> Delete</StudioButton>}
      </div>
    </div>
    {error && <StudioAlert tone="danger">{error}</StudioAlert>}
    {note && <StudioAlert tone="success">{note}</StudioAlert>}
    {preview && <div className="sp__result">
      <div className="sp__row"><StudioBadge tone={preview.source === 'synth' ? 'neutral' : 'accent'}>{preview.source}</StudioBadge>
        <span className="sp__meta">{preview.summary}</span></div>
      {preview.ipa && <div className="sp__meta" title="Symbols sent to the neural model">{preview.ipa}</div>}
      <Timeline preview={preview}/>
      {preview.wav_base64 && <audio controls autoPlay src={'data:audio/wav;base64,' + preview.wav_base64}/>}
      <ul className="sp__words">{preview.words.map((w, i) => <li key={i} className="sp__word" title={w.phonemes}>
        <b>{w.text}</b> <span className="sp__meta">{w.start.toFixed(2)}–{w.end.toFixed(2)} s</span> <code>{w.phonemes}</code></li>)}</ul>
      {preview.warnings.map(w => <StudioAlert key={w} tone="warning">{w}</StudioAlert>)}
    </div>}
    {savedBaked && <div className="sp__lines">
      <div className="sp__row"><b>Baked lines</b> <span className="sp__meta">{savedBaked}/</span>
        <StudioButton loading={busy === 'lines'} onClick={() => void listLines()}>Show lines</StudioButton>
        <StudioButton loading={busy === 'bake'} onClick={() => void bake()}><Wand2 size={14}/> Bake missing</StudioButton></div>
      {lines && (lines.length === 0
        ? <p className="sp__meta">No lines yet: add them to audio/speech_lines.json or call sound.say("...", {'{'}voice = "{selected}"{'}'}) in Lua.</p>
        : <ul className="sp__list">{lines.map(l => <li key={l.key}>
            <StudioBadge tone={l.status === 'kept' || l.status === 'baked' ? 'success' : l.status === 'pending' ? 'neutral' : 'danger'}>{l.status}</StudioBadge>
            <span>{l.text}</span>{l.error && <span className="sp__meta"> {l.error}</span>}</li>)}</ul>)}
      <p className="sp__meta">Providers live in audio/speech_providers.json (docs/speech.md, “External and neural voices”). Lines without a file are synthesized.</p>
    </div>}
  </StudioPanel>;
}
