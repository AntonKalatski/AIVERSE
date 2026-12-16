import {useId, useState} from 'react';
import {StudioAlert, StudioButton, StudioCheckbox, StudioField, StudioInput, StudioSection, StudioSelect} from '../ui';

type Json = Record<string, unknown>;
type Props = {
  nodes: Json[];
  picked?: string;
  busy: boolean;
  edit: (commands: Json[]) => Promise<void>;
};
const object = (v: unknown): v is Json => !!v && typeof v === 'object' && !Array.isArray(v);
const fields = [
  ['tufts', 'Tufts', 384, 0, 2048, 1],
  ['length', 'Length (m)', .035, .0001, 1, .0001],
  ['radius', 'Radius (m)', .003, .00001, .5, .00001],
  ['taper', 'Length gradient', 0, -.95, .95, .01],
  ['fade', 'Darken start (−) or end (+)', 0, -1, 1, .01],
  ['softness', 'Long fur softness', 0, 0, 1, .01],
  ['clump', 'Long fur clumping', 0, 0, 1, .01],
  ['guard', 'Guard hair lift', 0, 0, 1, .01],
  ['lockWidth', 'LOD0 lock width (m)', 0, 0, 1, .0001],
  ['occlusion', 'Baked shadow between locks', 0, 0, 1, .01],
  ['shadowDiffusion', 'Sun shadow diffusion (m)', 0, 0, 1, .0001],
  ['exposure', 'Undercoat exposure (EV)', 0, -2, 2, .01],
  ['lay', 'Lean along growth', .65, 0, 3, .01],
  ['density', 'Undercoat density', .8, 0, 1, .01],
  ['relief', 'Normal strength', .55, 0, 1, .01],
  ['repeat', 'Repeats across growth', 1, .125, 32, .001],
  ['along', 'Repeats along growth', 1, .125, 32, .001],
  ['comb', 'Comb across UV', .35, -1, 1, .01],
  ['variation', 'Tone variation', .6, 0, 1, .01],
  ['seed', 'Seed', 7, 0, 1000000, 1],
] as const;

function Coat({node, busy, edit}: Pick<Props, 'busy' | 'edit'> & {node: Json}) {
  const id = useId();
  const saved = object(node.fur) ? node.fur : {};
  const [values, setValues] = useState<Record<string, string>>(() =>
    Object.fromEntries(fields.map(([key, , fallback]) => [key, String(saved[key] ?? (key === 'along' ? saved.repeat : undefined) ?? fallback)])));
  const [style, setStyle] = useState(String(saved.style ?? 'short'));
  const [splitTips, setSplitTips] = useState(saved.splitTips === true);
  const [flow, setFlow] = useState(String(saved.flow ?? 'v'));
  const [size, setSize] = useState(Number(saved.size ?? 256));
  const [columns, setColumns] = useState(String(saved.columns ?? Math.min(size / 4, 96)));
  const [rows, setRows] = useState(String(saved.rows ?? Math.max(3, Math.floor(Number(columns) * 3 / 16))));
  const bound = Object.values(saved).some(v => object(v) && 'param' in v);
  const invalid = fields.some(([key, , , lo, hi, step]) => {
    const n = Number(values[key]);
    return values[key].trim() === '' || !Number.isFinite(n) || n < lo || n > hi || (step === 1 && !Number.isInteger(n));
  }) || Number(values.lockWidth) > Number(values.length) || Number(values.radius) * 2 > Number(values.length) || !Number.isInteger(Number(columns)) ||
    Number(columns) < 8 || Number(columns) > size / 2 || !Number.isInteger(Number(rows)) ||
    Number(rows) < 2 || Number(rows) > size / 4;
  const count = Number(values.tufts);
  const locks = style !== 'short' && Number(values.lockWidth) > 0
    ? Math.ceil((count - Math.floor(count / 4)) / 2) : 0;
  const save = (remove: boolean) => {
    const value = {...node};
    if (remove) delete value.fur;
    else value.fur = {...saved, size, flow, style, splitTips, columns: Number(columns), rows: Number(rows), ...Object.fromEntries(fields.map(([key]) => [key, Number(values[key])]))};
    void edit([{op: 'put', collection: 'nodes', id: node.id, value}]);
  };
  if (bound) return <StudioAlert>Edit the linked values in Parameters.</StudioAlert>;
  return <div className="au-stack">
    <StudioField label="Coat pattern" htmlFor={id+'style'}>
      <StudioSelect id={id+'style'} disabled={busy} value={style} onChange={e => setStyle(e.target.value)}>
        {['short', 'natural', 'spotted', 'wavy'].map(s => <option key={s} value={s}>{s}</option>)}
      </StudioSelect>
    </StudioField>
    <StudioField label="Tile size" htmlFor={id+'size'}>
      <StudioSelect id={id+'size'} disabled={busy} value={size} onChange={e => setSize(Number(e.target.value))}>
        {[64,128,256,512].map(n => <option key={n} value={n}>{n} × {n}</option>)}
      </StudioSelect>
    </StudioField>
    <StudioField label={`Columns (8–${size / 2})`} htmlFor={id+'cols'}>
      <StudioInput id={id+'cols'} type="number" disabled={busy} min={8} max={size/2} value={columns}
        onChange={e => setColumns(e.target.value)}/>
    </StudioField>
    <StudioField label={`Rows (2–${size / 4})`} htmlFor={id+'rows'}>
      <StudioInput id={id+'rows'} type="number" disabled={busy} min={2} max={size/4} value={rows}
        onChange={e => setRows(e.target.value)}/>
    </StudioField>
    <StudioField label="Growth direction" htmlFor={id+'flow'}>
      <StudioSelect id={id+'flow'} disabled={busy} value={flow} onChange={e => setFlow(e.target.value)}>
        {['v', '-v', 'u', '-u'].map(axis => <option key={axis} value={axis}>{axis.toUpperCase()}</option>)}
      </StudioSelect>
    </StudioField>
    {fields.map(([key, label, , min, max, step]) =>
      <StudioField key={key} label={label} htmlFor={id+key}>
        <StudioInput id={id+key} type="number" disabled={busy} min={min} max={max} step={step} value={values[key]}
          onChange={e => setValues({...values, [key]: e.target.value})}/>
      </StudioField>)}
    {style !== 'short' && <StudioCheckbox label="Three tips per LOD0 lock" checked={splitTips}
      disabled={busy || !locks} onChange={event => setSplitTips(event.target.checked)}/>}
    {invalid ? <StudioAlert>Check ranges, tile size and radius. Radius must fit within half the length and lock width within the length.</StudioAlert> :
      <p className="modeling-workbench__hint">Extra triangles {3*count + (splitTips ? 4*locks : 0)}
        {node.lod !== false && count > 0 && <> · mid {3*Math.floor(count/4)} · far 0</>}.
        {locks > 0 && <> · curved locks {locks} · tips per lock {splitTips ? 3 : 1}</>}
        {Number(values.relief) === 0 ? ' Color only.' : ' Color and normal maps.'}</p>}
    <div className="au-row">
      <StudioButton variant="primary" size="sm" disabled={busy || invalid} onClick={() => save(false)}>
        {node.fur ? 'Update coat' : 'Add coat'}
      </StudioButton>
      {!!node.fur && <StudioButton size="sm" disabled={busy} onClick={() => save(true)}>Remove coat</StudioButton>}
    </div>
  </div>;
}

export default function ModelingFur({nodes, picked, busy, edit}: Props) {
  const id = useId();
  const [target, setTarget] = useState('');
  const eligible = nodes.filter(n => object(n.geometry) && !n.construction && !n.skin && !n.bake);
  const node = eligible.find(n => n.id === target) ?? eligible.find(n => n.id === picked) ?? eligible[0];
  return <StudioSection title="FUR">
    {!node ? <p className="modeling-workbench__hint">Choose a rigid model with UVs and an opaque material.</p> :
      <div className="au-stack">
        <StudioField label="Node" htmlFor={id}>
          <StudioSelect id={id} disabled={busy} value={String(node.id)} onChange={e => setTarget(e.target.value)}>
            {eligible.map(n => <option key={String(n.id)} value={String(n.id)}>{String(n.id)}</option>)}
          </StudioSelect>
        </StudioField>
        <Coat key={String(node.id)+JSON.stringify(node.fur)} node={node} busy={busy} edit={edit}/>
      </div>}
  </StudioSection>;
}
