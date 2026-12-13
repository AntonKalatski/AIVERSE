import {useEffect, useId, useMemo, useState} from 'react';
import {invoke} from '../bridge';
import {parseFieldDraft} from '../propertyLogic';
import {StudioAlert, StudioButton, StudioCheckbox, StudioField, StudioInput, StudioSection, StudioSelect, StudioSkeleton} from '../ui';
import './UiSprites.css';

const finishes = [
  ['auto', 'Generate a style'],
  ['illustrated', 'Illustrated · 100 designs'],
  ['modern', 'Modern · soft edges'], ['flat', 'Flat · solid colors'],
  ['candy', 'Candy · glossy'], ['pixel', 'Pixel · stepped'],
  ['relic', 'Relic · gilded'], ['neon', 'Neon · cut corners'],
];
function newSeed() {
  return String(crypto.getRandomValues(new Uint32Array(1))[0]);
}

const outputs = {
  atlas: 'Full atlas', frame: 'Frame', button: 'Button', checkbox: 'Checkbox',
  radio: 'Radio button', switch: 'Switch', slider: 'Slider', progress: 'Progress bar',
  buttons: 'Button set · 16 roles × 4 states',
};
const sizes = {
  frame: [480, 300], button: [240, 80], checkbox: [48, 48], radio: [48, 48],
  switch: [96, 48], slider: [320, 48], progress: [320, 32],
};
const channels = {border:'Border', ornament:'Ornament', surface:'Surface', mark:'Mark'};
const patchAxes = {horizontal:'Horizontal edges', vertical:'Vertical edges', centerMode:'Center'};
const patchModes = {stretch:'Stretch', repeat:'Repeat', round:'Round', mirror:'Mirror'};
type Axis = keyof typeof patchAxes;
type Mode = keyof typeof patchModes;
type Patch = Record<Axis, Mode>;
type Output = keyof typeof outputs;
type Channel = keyof typeof channels;
type Tints = Partial<Record<Channel, string>>;
type Component = Tints & Partial<Patch> & {
  kind: Exclude<Output, 'atlas'>;
  width?: number; height?: number; state?: string;
  checked?: boolean; value?: number; transparent?: boolean;
};
type Recipe = {style: string; scale: number; accent?: string; seed?: number; variant?: number; expanded: boolean; component?: Component};
type Preview = {seed?: number; variant?: number; design?: {contour: string; surface: string; ornament: string}; png_base64: string; accent: string; sprites: Record<string, unknown>; parts?: Record<string, unknown>};

export default function UiSprites({project}: {project: string}) {
  const id = useId();
  const [style, setStyle] = useState('auto');
  const [seed, setSeed] = useState(newSeed);
  const painted = style === 'illustrated';
  const [variant, setVariant] = useState(1);
  const automatic = style === 'auto' || painted;
  const [expanded, setExpanded] = useState(true);
  const validSeed = !automatic || (/^\d{1,10}$/.test(seed) && Number(seed) <= 4294967295);
  const [scale, setScale] = useState(1);
  const [output, setOutput] = useState<Output>('atlas');
  const [width, setWidth] = useState('');
  const [height, setHeight] = useState('');
  const [state, setState] = useState('normal');
  const [checked, setChecked] = useState(true);
  const [value, setValue] = useState(65);
  const [transparent, setTransparent] = useState(false);
  const [patches, setPatches] = useState<Record<'frame' | 'button', Patch>>({
    frame: {horizontal:'mirror', vertical:'mirror', centerMode:'mirror'},
    button: {horizontal:'stretch', vertical:'stretch', centerMode:'stretch'},
  });
  const patch = output === 'frame' || output === 'button' ? patches[output] : undefined;
  const [tints, setTints] = useState<Tints>({});
  const single = output !== 'atlas' && output !== 'buttons';
  const toggle = output === 'checkbox' || output === 'radio' || output === 'switch';
  const meter = output === 'slider' || output === 'progress';
  const hasMark = toggle || meter || output === 'buttons';
  const max = 4096 / scale;
  function sizeError(key: string, draft: string) {
    if (!single) return;
    const parsed = parseFieldDraft({key, label:key, value:draft, type:'number', integer:true, min:1, max}, draft);
    return parsed.ok ? undefined : parsed.error;
  }
  const widthError = sizeError('width', width), heightError = sizeError('height', height);
  const canPreview = validSeed && !widthError && !heightError;
  function selectOutput(next: Output) {
    setOutput(next);
    if (next !== 'atlas' && next !== 'buttons') {
      setWidth(String(sizes[next][0]));
      setHeight(String(sizes[next][1]));
    }
  }
  const [accent, setAccent] = useState('');
  const [name, setName] = useState('');
  const [frame, setFrame] = useState<{recipe: Recipe; data: Preview}>();
  const [error, setError] = useState('');
  const [path, setPath] = useState('');
  const [saving, setSaving] = useState(false);
  const component = useMemo<Component | undefined>(() => {
    if (output === 'atlas') return;
    const colors = {...tints};
    if (!hasMark) delete colors.mark;
    return {
      kind:output, ...colors, ...patch,
      ...(single ? {width:Number(width), height:Number(height), state} : {}),
      ...(toggle ? {checked} : {}),
      ...(meter ? {value} : {}),
      ...(output === 'frame' ? {transparent} : {}),
    };
  }, [output, tints, hasMark, single, width, height, state, toggle, checked, meter, value, transparent, patch]);
  const recipe = useMemo<Recipe>(() => ({
    style, scale, expanded, ...(component ? {component} : {}), ...(painted ? {variant} : {}), ...(accent ? {accent} : {}), ...(automatic ? {seed:Number(seed)} : {}),
  }), [style, scale, accent, automatic, seed, expanded, painted, variant, component]);
  const preview = frame?.recipe === recipe ? frame.data : undefined;
  const base = painted ? `art-${variant}-${seed}` : automatic ? `${style}-${seed}` : style;
  const pack = name || (component ? `${base}-${output}${single ? '-'+state : ''}` : base);
  const valid = /^[a-zA-Z0-9_-]{1,48}$/.test(pack);

  useEffect(() => {
    let live = true;
    setError('');
    setPath('');
    if (!canPreview) return;
    const timer = setTimeout(() => {
      void invoke('studio.op', {op:'ui_sprites_preview', expectedProject:project, params:recipe})
        .then(({result}) => {
          if (!live) return;
          const data = result as Preview;
          if (!data?.png_base64) throw new Error('Sprite preview unavailable');
          if (automatic && data.seed !== recipe.seed) throw new Error('Preview seed mismatch');
          if (recipe.variant && data.variant !== recipe.variant) throw new Error('Preview variant mismatch');
          setFrame({recipe, data});
        }).catch(e => { if (live) setError(String(e)); });
    }, 140);
    return () => { live = false; clearTimeout(timer); };
  }, [project, recipe, canPreview, automatic]);

  async function create() {
    if (!preview || !valid || saving) return;
    setSaving(true);
    setError('');
    try {
      const {result} = await invoke('studio.op', {
        op:'ui_sprites_create', expectedProject:project, params:{...recipe, name:pack},
      });
      const {stylesheet} = result as {stylesheet?: string};
      if (!stylesheet) throw new Error('Pack creation was not confirmed');
      setPath(stylesheet);
    } catch (e) { setError(String(e)); }
    finally { setSaving(false); }
  }

  return <div className="au-stack ui-sprites">
    <StudioSection title="Sprite sheet">
      <div className="ui-sprites__options">
        <StudioField label="Output" htmlFor={id+'-output'}>
          <StudioSelect id={id+'-output'} disabled={saving} value={output} onChange={e => selectOutput(e.target.value as Output)}>
            {Object.entries(outputs).map(([key,label]) => <option key={key} value={key}>{label}</option>)}
          </StudioSelect>
        </StudioField>
        <StudioField label="Style" htmlFor={id+'-style'}>
          <StudioSelect id={id+'-style'} disabled={saving} value={style}
            onChange={e => { setStyle(e.target.value); setAccent(''); }}>
            {finishes.map(([key,label]) => <option key={key} value={key}>{label}</option>)}
          </StudioSelect>
        </StudioField>
        {painted && <StudioField label="Artwork" htmlFor={id+'-variant'}>
          <StudioSelect id={id+'-variant'} disabled={saving} value={variant} onChange={e => setVariant(Number(e.target.value))}>
            {['Kingdoms','Depths','Stations','Alien'].map((group,g) =>
              <optgroup key={group} label={group}>{Array.from({length:25},(_,i) => {
                const n=g*25+i+1;
                return <option value={n} key={n}>{group} · {n}</option>;
              })}</optgroup>)}
          </StudioSelect>
        </StudioField>}
        {!component && <StudioField label="Resources" htmlFor={id+'-pack'}>
          <StudioSelect id={id+'-pack'} disabled={saving} value={expanded?'50':'10'}
            onChange={e => setExpanded(e.target.value==='50')}>
            <option value="50">All 50 icons</option>
            <option value="10">Basic 10 icons</option>
          </StudioSelect>
        </StudioField>}
        <StudioField label="Resolution" htmlFor={id+'-scale'}>
          <StudioSelect id={id+'-scale'} disabled={saving} value={scale} onChange={e => setScale(Number(e.target.value))}>
            {[1,2].map(n => <option key={n} value={n}>{n}×{!component && ` · ${640*n} × ${(expanded?480:224)*n}`}</option>)}
          </StudioSelect>
        </StudioField>
        <StudioField label="Accent" htmlFor={id+'-accent'}>
          <span className="au-row">
            <StudioInput id={id+'-accent'} type="color" disabled={saving || !frame}
              value={accent || frame?.data.accent || '#000000'} onChange={e => setAccent(e.target.value)}/>
            <StudioButton disabled={saving || !accent} onClick={() => setAccent('')}>Reset</StudioButton>
          </span>
        </StudioField>
      </div>
      {automatic && <div className="ui-sprites__seed">
        <StudioField label={painted?'Palette seed':'Style seed'} htmlFor={id+'-seed'} error={validSeed ? undefined : 'Enter a number from 0 to 4294967295.'}>
          <StudioInput id={id+'-seed'} inputMode="numeric" value={seed} disabled={saving}
            onChange={e => setSeed(e.target.value)}/>
        </StudioField>
        {painted && <StudioButton disabled={saving} onClick={() => {
          const next = newSeed();
          setVariant((variant + Number(next)%99)%100+1);
          setSeed(next);
        }}>New design</StudioButton>}
        <StudioButton disabled={saving || (painted && !!accent)} onClick={() => setSeed(newSeed())}>{painted?'New palette':'New style'}</StudioButton>
      </div>}
      {single && <div className="ui-sprites__options ui-sprites__dimensions">
        <StudioField label="Width" htmlFor={id+'-width'} error={widthError}>
          <StudioInput type="number" min={1} max={max} step={1} disabled={saving} id={id+'-width'}
            value={width} onChange={e => setWidth(e.target.value)}/>
        </StudioField>
        <StudioField label="Height" htmlFor={id+'-height'} error={heightError}>
          <StudioInput type="number" min={1} max={max} step={1} disabled={saving} id={id+'-height'}
            value={height} onChange={e => setHeight(e.target.value)}/>
        </StudioField>
        <StudioField label="State" htmlFor={id+'-state'}>
          <StudioSelect id={id+'-state'} disabled={saving} value={state} onChange={e => setState(e.target.value)}>
            <option value="normal">Normal</option>
            <option value="hover">Hover</option>
            <option value="pressed">Pressed</option>
            <option value="disabled">Disabled</option>
          </StudioSelect>
        </StudioField>
        {toggle && <StudioCheckbox label={output==='switch'?'On':'Checked'} disabled={saving} checked={checked}
          onChange={e => setChecked(e.target.checked)}/>}
        {meter && <StudioField label={`Value · ${value}%`} htmlFor={id+'-value'}>
          <StudioInput id={id+'-value'} type="range" min={0} max={100} disabled={saving} value={value}
            onChange={e => setValue(Number(e.target.value))}/>
        </StudioField>}
        {output === 'frame' && <StudioCheckbox label="Transparent center" disabled={saving}
          checked={transparent} onChange={e => setTransparent(e.target.checked)}/>}
      </div>}
      {patch && <div className="ui-sprites__options ui-sprites__dimensions">
        {(Object.keys(patchAxes) as Axis[]).map(axis => (
          <StudioField key={axis} label={patchAxes[axis]} htmlFor={id+'-'+axis}>
            <StudioSelect id={id+'-'+axis} value={patch[axis]}
              disabled={saving || (axis === 'centerMode' && output === 'frame' && transparent)}
              onChange={e => setPatches({...patches, [output]:{...patch, [axis]:e.target.value as Mode}})}>
              {Object.entries(patchModes).map(([key,label]) => <option key={key} value={key}>{label}</option>)}
            </StudioSelect>
          </StudioField>
        ))}
      </div>}
      {component && <StudioSection className="ui-sprites__colors" title="Color overrides"
        actions={<StudioButton size="sm" disabled={saving || !Object.keys(tints).length} onClick={() => setTints({})}>Reset all</StudioButton>}>
        <div className="ui-sprites__options">
          {(Object.keys(channels) as Channel[]).filter(key => key !== 'mark' || hasMark).map(key => (
            <div className="au-row" key={key}>
              <StudioCheckbox label={channels[key]} checked={!!tints[key]} disabled={saving || !frame}
                onChange={e => {
                  const next = {...tints};
                  if (e.target.checked) next[key] = accent || frame?.data.accent;
                  else delete next[key];
                  setTints(next);
                }}/>
              {tints[key] ? <StudioInput type="color" aria-label={channels[key]+' color'} disabled={saving}
                value={tints[key]} onChange={e => setTints({...tints, [key]:e.target.value})}/> : <small>Auto</small>}
            </div>
          ))}
        </div>
      </StudioSection>}
      {preview ? <figure className={single?'ui-sprites__single':undefined}>
        <img src={'data:image/png;base64,'+preview.png_base64} alt={style+' '+outputs[output]}/>
        <figcaption>{single ? `${Number(width)*scale} × ${Number(height)*scale} px` : `${Object.keys(preview.sprites).length} sprites`}
          {preview.parts && ` · ${Object.keys(preview.parts).length} parts`}
          {preview.design && ` · ${preview.design.contour} · ${preview.design.surface} · ${preview.design.ornament}`}
        </figcaption>
      </figure> : canPreview && !error && <StudioSkeleton height={160}/>}
    </StudioSection>
    <StudioSection title="New pack">
      <div className="au-stack">
        <StudioField label="Folder name" htmlFor={id+'-name'} error={valid ? undefined : 'Use letters, numbers, underscores or hyphens.'}>
          <StudioInput id={id+'-name'} placeholder={pack} value={name} maxLength={48} disabled={saving}
            onChange={e => { setName(e.target.value); setPath(''); setError(''); }}/>
        </StudioField>
        <small>Creates PNG, RCSS and JSON{component && ' with separate PNG parts'}{patch && ' and patch.png'} in ui/sprites/{pack}/. Existing folders are preserved.</small>
        <StudioButton variant="primary" loading={saving} disabled={!valid || !preview || !!path}
          onClick={() => void create()}>Create sprite pack</StudioButton>
        {path && <StudioAlert tone="success">Created {path}. Link this stylesheet in your RML screen.</StudioAlert>}
      </div>
    </StudioSection>
    {error && <StudioAlert tone="danger">{error}</StudioAlert>}
  </div>;
}
