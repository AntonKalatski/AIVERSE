import { useId, useState } from 'react';
import { invoke } from '../bridge';
import { StudioButton, StudioField, StudioInput, StudioSection, StudioSelect } from '../ui';

type Layer = { field?: string; level?: string };
export type SeasonSettings = {
  fields: string[];
  cover: Layer & { lift?: number; ice?: Layer };
  water: { floodMax?: number };
};

export default function TerrainSeasonInspector({ value, project, onChanged }: {
  value: SeasonSettings; project: string; onChanged: () => void;
}) {
  const id = useId();
  const { cover, fields, water } = value;
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState('');
  const [saved, setSaved] = useState(false);
  async function save(form: FormData) {
    setBusy(true);
    setError('');
    try {
      const params = Object.fromEntries(form);
      const { result } = await invoke('studio.op', {
        op: 'terrain_season_set', expectedProject: project,
        params: { ...params, snowLift: Number(params.snowLift), floodMax: Number(params.floodMax) },
      });
      if (result && typeof result === 'object' && 'error' in result) throw new Error(String(result.error));
      setSaved(true);
      onChanged();
    } catch (e) { setError(e instanceof Error ? e.message : String(e)); }
    finally { setBusy(false); }
  }
  return <StudioSection title="Seasonal cover">
    <form className="au-stack" onChange={() => setSaved(false)}
      onSubmit={e => { e.preventDefault(); void save(new FormData(e.currentTarget)); }}>
      {(['snow', 'ice'] as const).map(kind => {
        const layer = kind === 'snow' ? cover : cover.ice;
        const label = kind === 'snow' ? 'Snow' : 'Ice';
        return <div key={kind} className="au-grid">
          <StudioField label={label+' field'} htmlFor={id+kind}>
            <StudioSelect name={kind+'Field'} id={id+kind} disabled={busy} defaultValue={layer?.field ?? ''}>
              <option value="">Off</option>
              {layer?.field && !fields.includes(layer.field) && <option value={layer.field}>{layer.field} (missing)</option>}
              {fields.map(name => <option key={name} value={name}>{name}</option>)}
            </StudioSelect>
          </StudioField>
          <StudioField label={label+' source'} htmlFor={id+kind+'Mode'}>
            <StudioSelect name={kind+'Mode'} id={id+kind+'Mode'} disabled={busy} defaultValue={layer?.level ?? 'amount'}>
              <option value="amount">Field amount</option><option value="physis">PHYSIS threshold</option>
            </StudioSelect>
          </StudioField>
        </div>;
      })}
      <div className="au-grid">
        <StudioField htmlFor={id+'lift'} label="Snow lift (m)">
          <StudioInput id={id+'lift'} name="snowLift" type="number" step="any" min={0} max={2} required disabled={busy} defaultValue={cover.lift ?? 0.15}/>
        </StudioField>
        <StudioField htmlFor={id+'rise'} label="Max water rise (m)">
          <StudioInput id={id+'rise'} name="floodMax" type="number" step="any" min={0} max={10} required disabled={busy} defaultValue={water.floodMax ?? 0}/>
        </StudioField>
      </div>
      {!fields.length && <p>Create shared grid fields in Fields to enable snow or ice.</p>}
      <StudioButton type="submit" disabled={busy} variant="primary">Apply seasonal cover</StudioButton>
      {error && <p role="alert">{error}</p>}
      {saved && <p role="status">Saved</p>}
    </form>
  </StudioSection>;
}
