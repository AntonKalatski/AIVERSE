import { useEffect, useState } from 'react';
import { Gauge, Play, RefreshCw } from 'lucide-react';
import { StudioAlert, StudioBadge, StudioButton, StudioEmptyState, StudioPanel, StudioSelect } from '../ui';
import { invoke } from '../bridge';
import './ToolPanel.css';
import './NeuralModelsPanel.css';

// Neural models (SYNAPSE): the game's ONNX models and SYNDS1 datasets. Inspect a model (inputs, outputs, operators,
// execution plan, deterministic-ready flag), run it once on zero or random inputs, time it, and summarize a dataset.
// Ops: neural_model_list / neural_model_info / neural_run / neural_benchmark / neural_dataset_info
// (apps/editor/core/NeuralModelOps.cpp). Read-only: nothing in the project changes.
// eslint-disable-next-line @typescript-eslint/no-explicit-any
type OpResult = any;
interface FileEntry { path: string; bytes: number }
interface Io { name: string; shape: (number | string)[]; type?: string }

const message = (e: unknown) => e instanceof Error ? e.message : String(e);
const op = async (project: string, name: string, params: Record<string, unknown> = {}): Promise<OpResult> =>
  (await invoke('studio.op', { expectedProject: project, op: name, params })).result;
const kb = (n: number) => n < 1024 ? `${n} B` : n < 1048576 ? `${(n / 1024).toFixed(1)} KB` : `${(n / 1048576).toFixed(1)} MB`;
const shape = (s: (number | string)[]) => `[${s.join(', ')}]`;

export default function NeuralModelsPanel({ projectPath }: { projectPath: string }) {
  const [models, setModels] = useState<FileEntry[]>([]);
  const [datasets, setDatasets] = useState<FileEntry[]>([]);
  const [model, setModel] = useState('');
  const [dataset, setDataset] = useState('');
  const [info, setInfo] = useState<OpResult>(null);
  const [run, setRun] = useState<OpResult>(null);
  const [bench, setBench] = useState<OpResult>(null);
  const [data, setData] = useState<OpResult>(null);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState('');

  async function refresh() {
    setError('');
    try {
      const r = await op(projectPath, 'neural_model_list');
      setModels(r.models); setDatasets(r.datasets);
      if (!model && r.models.length) setModel(r.models[0].path);
      if (!dataset && r.datasets.length) setDataset(r.datasets[0].path);
    } catch (e) { setError(message(e)); }
  }
  useEffect(() => { if (projectPath) void refresh(); }, [projectPath]);   // eslint-disable-line react-hooks/exhaustive-deps

  useEffect(() => {
    setInfo(null); setRun(null); setBench(null);
    if (!model) return;
    op(projectPath, 'neural_model_info', { model }).then(setInfo, e => setError(message(e)));
  }, [model, projectPath]);
  useEffect(() => {
    setData(null);
    if (!dataset) return;
    op(projectPath, 'neural_dataset_info', { path: dataset }).then(setData, e => setError(message(e)));
  }, [dataset, projectPath]);

  async function runOnce(random: boolean) {
    if (!info) return;
    setBusy(true); setError('');
    try {
      const inputs: Record<string, number[]> = {};
      if (random) for (const i of info.inputs as Io[]) {
        const n = i.shape.reduce<number>((a, d) => a * (typeof d === 'number' && d > 0 ? d : 1), 1);
        inputs[i.name] = Array.from({ length: n }, () => Math.round((Math.random() * 2 - 1) * 1000) / 1000);
      }
      setRun(await op(projectPath, 'neural_run', { model, inputs }));
    } catch (e) { setError(message(e)); }
    finally { setBusy(false); }
  }
  async function benchmark() {
    setBusy(true); setError('');
    try { setBench(await op(projectPath, 'neural_benchmark', { model, runs: 50 })); }
    catch (e) { setError(message(e)); }
    finally { setBusy(false); }
  }

  if (!projectPath) return <StudioEmptyState title="No project" description="Open a game to inspect its neural models."/>;

  return <StudioPanel title="Neural Models" subtitle="ONNX models and training datasets of the game (SYNAPSE runtime)" className="nm">
    <div className="nm__row">
      <label>Model<StudioSelect value={model} onChange={e => setModel(e.target.value)}>
        {models.length === 0 && <option value="">no .onnx files in the game</option>}
        {models.map(m => <option key={m.path} value={m.path}>{m.path} ({kb(m.bytes)})</option>)}
      </StudioSelect></label>
      <StudioButton onClick={() => void refresh()} title="Scan the game folder again"><RefreshCw size={14}/> Rescan</StudioButton>
    </div>
    {error && <StudioAlert tone="danger">{error}</StudioAlert>}
    {info && <section className="nm__card" aria-label="Model">
      <div className="nm__badges">
        <StudioBadge tone={info.supported ? 'success' : 'danger'}>{info.supported ? 'supported' : 'not supported'}</StudioBadge>
        <StudioBadge tone={info.deterministic ? 'accent' : 'neutral'}>{info.deterministic ? 'deterministic-ready (integer)' : 'float model'}</StudioBadge>
        <span className="nm__meta">{info.parameters.toLocaleString()} parameters, opset {info.opset}{info.producer ? `, ${info.producer}` : ''}</span>
      </div>
      {!info.supported && <StudioAlert tone="danger">{info.error}</StudioAlert>}
      <table className="nm__table"><tbody>
        {(info.inputs as Io[]).map(i => <tr key={'i' + i.name}><th>input</th><td>{i.name}</td><td>{shape(i.shape)}</td><td>{i.type}</td></tr>)}
        {(info.outputs as Io[]).map(o => <tr key={'o' + o.name}><th>output</th><td>{o.name}</td><td>{shape(o.shape)}</td><td/></tr>)}
      </tbody></table>
      <div className="nm__ops">{(info.operators as string[]).map(o => <span key={o} className="nm__op">{o}</span>)}</div>
      {info.plan && <div className="nm__meta">
        Plan: {info.plan.steps} steps, arena {kb(info.plan.arenaFloats * 4)}, weights {kb(info.plan.weightFloats * 4)},
        {' '}{info.plan.foldedNodes} folded, {info.plan.fusedActivations} fused activations, {info.plan.multiplyAdds.toLocaleString()} multiply-adds per run
      </div>}
      {info.sidecar && <div className="nm__meta">Locomotion model: {info.sidecar.joints?.length} joints, speed scale {info.sidecar.speedScale} m/s</div>}
      {info.supported && <div className="nm__row">
        <StudioButton loading={busy} onClick={() => void runOnce(false)}><Play size={14}/> Run on zeros</StudioButton>
        <StudioButton loading={busy} onClick={() => void runOnce(true)}><Play size={14}/> Run on random input</StudioButton>
        <StudioButton loading={busy} onClick={() => void benchmark()}><Gauge size={14}/> Benchmark</StudioButton>
      </div>}
      {run && <div className="nm__result">
        <div className="nm__meta">CPU reference run: {run.ms.toFixed(3)} ms</div>
        {Object.entries(run.outputs as Record<string, OpResult>).map(([name, o]) => <div key={name} className="nm__values">
          <b>{name}</b> {shape(o.shape)}: {(o.values as number[]).slice(0, 16).map(v => v.toFixed(4)).join(', ')}{o.values.length > 16 ? ', ...' : ''}
        </div>)}
      </div>}
      {bench && <div className="nm__meta">Benchmark: {bench.cpuMs.toFixed(4)} ms per CPU run ({bench.cpuGmacs} GMAC/s, {bench.runs} runs); GPU: {bench.gpu}</div>}
    </section>}
    <div className="nm__row">
      <label>Dataset<StudioSelect value={dataset} onChange={e => setDataset(e.target.value)}>
        {datasets.length === 0 && <option value="">no .synds files in the game</option>}
        {datasets.map(d => <option key={d.path} value={d.path}>{d.path} ({kb(d.bytes)})</option>)}
      </StudioSelect></label>
    </div>
    {data && <section className="nm__card" aria-label="Dataset">
      <div className="nm__meta">{data.summary}{data.ticks?.length ? `, ticks ${data.ticks[0]}..${data.ticks[1]}` : ''}</div>
      <table className="nm__table"><thead><tr><th/><th>#</th><th>min</th><th>max</th><th>mean</th></tr></thead><tbody>
        {(data.observationColumns as OpResult[]).map((c, i) => <tr key={'o' + i}><th>{i === 0 ? 'observation' : ''}</th><td>{i}</td><td>{c.min}</td><td>{c.max}</td><td>{c.mean}</td></tr>)}
        {(data.actionColumns as OpResult[]).map((c, i) => <tr key={'a' + i}><th>{i === 0 ? 'action' : ''}</th><td>{i}</td><td>{c.min}</td><td>{c.max}</td><td>{c.mean}</td></tr>)}
      </tbody></table>
    </section>}
  </StudioPanel>;
}
