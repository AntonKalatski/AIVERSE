// Generators section of the modeling workbench (docs/modeling.md, "Generators"): pick a generator, set the
// parameters you care about (empty = drawn from the seed), browse seeded variants and either add a generator node
// to the open model or save the result as a new model. Every action is an MCP operation agents use too
// (modeling_generators, modeling_variants, modeling_generate, modeling_edit).
import {useEffect,useState} from 'react';
import {StudioButton,StudioField,StudioInput,StudioSection,StudioSelect} from '../ui';

type Json=Record<string,unknown>;
type Param={name:string;default:number;min:number;max:number;vary?:number[];integer?:boolean;description:string};
type Kind={id:string;description:string;styles:string[];parameters:Param[]};
type Variant={seed:number;parameters:Json;summary?:{size?:number[];triangles?:number;warnings?:string[]}};
const isObject=(v:unknown):v is Json=>!!v&&typeof v==='object'&&!Array.isArray(v);

export default function ModelingGenerators({op,run,model,revision,nodes,busy}:{
  op:(name:string,params:Json)=>Promise<Json>;
  run:(work:()=>Promise<Json|void>)=>Promise<void>;
  model:string;revision:number;nodes:Json[];busy:boolean;
}){
  const [kinds,setKinds]=useState<Kind[]>([]);
  const [kind,setKind]=useState('building');
  const [values,setValues]=useState<Record<string,string>>({});
  const [seed,setSeed]=useState(1);
  const [variants,setVariants]=useState<Variant[]>([]);
  const [newName,setNewName]=useState('');
  useEffect(()=>{
    void op('modeling_generators',{}).then(r=>setKinds(Array.isArray(r.kinds)?(r.kinds as Kind[]):[])).catch(()=>{});
  },[op]);
  useEffect(()=>{setValues({});setVariants([]);},[kind]);
  const spec=kinds.find(k=>k.id===kind);
  const parameters=():Json=>{
    const out:Json={};
    for(const [k,v] of Object.entries(values))if(v.trim()!==''&&Number.isFinite(Number(v)))out[k]=Number(v);
    return out;
  };
  const browse=()=>run(async()=>{
    const r=await op('modeling_variants',{kind,parameters:parameters(),seed,count:8});
    setVariants(Array.isArray(r.variants)?(r.variants as Variant[]):[]);
  });
  const addToModel=(s:number)=>{
    let k=1;while(nodes.some(n=>n.id===kind+k))++k;
    return run(()=>op('modeling_edit',{name:model,expectedRevision:revision,
      commands:[{op:'put',collection:'nodes',id:kind+k,value:{generator:{kind,seed:s,parameters:parameters()}}}]}));
  };
  const saveAsModel=(s:number)=>run(async()=>{
    const name=newName.trim()||`${kind}-${s}`;
    await op('modeling_generate',{kind,parameters:parameters(),seed:s,name});
  });
  return <StudioSection title="Generators">
    <div className="au-row">
      <StudioField label="Generator" htmlFor="modeling-gen-kind">
        <StudioSelect id="modeling-gen-kind" value={kind} onChange={e=>setKind(e.target.value)}>
          {kinds.map(k=><option key={k.id} value={k.id} title={k.description}>{k.id}</option>)}
        </StudioSelect>
      </StudioField>
      <StudioField label="Seed" htmlFor="modeling-gen-seed">
        <StudioInput id="modeling-gen-seed" type="number" min={0} step={1} value={seed} onChange={e=>setSeed(Math.max(0,Math.floor(Number(e.target.value)||0)))}/>
      </StudioField>
    </div>
    {spec&&<p className="modeling-workbench__hint">{spec.description}{spec.styles.length?` Styles: ${spec.styles.map((s,i)=>`${i} ${s}`).join(', ')}.`:''} Empty fields vary with the seed.</p>}
    <div className="modeling-workbench__generator-params">
      {spec?.parameters.map(p=><StudioField key={kind+p.name} label={p.name} htmlFor={'modeling-gen-'+p.name}>
        <StudioInput id={'modeling-gen-'+p.name} type="number" step={p.integer?1:0.05} min={p.min} max={p.max} title={p.description}
          placeholder={p.vary?`${p.vary[0]}…${p.vary[1]}`:String(p.default)} value={values[p.name]??''}
          onChange={e=>setValues(v=>({...v,[p.name]:e.target.value}))}/>
      </StudioField>)}
    </div>
    <div className="au-row">
      <StudioButton size="sm" disabled={busy||!spec} onClick={()=>void browse()}>Show 8 variants</StudioButton>
      <StudioButton size="sm" disabled={busy||!spec||!model} onClick={()=>void addToModel(seed)}>Add to model</StudioButton>
      <StudioField label="New model name" htmlFor="modeling-gen-name">
        <StudioInput id="modeling-gen-name" value={newName} placeholder={`${kind}-${seed}`} onChange={e=>setNewName(e.target.value)}/>
      </StudioField>
      <StudioButton size="sm" disabled={busy||!spec} onClick={()=>void saveAsModel(seed)}>Save as new model</StudioButton>
    </div>
    {variants.length>0&&<ul className="modeling-workbench__variants">
      {variants.map(v=><li key={v.seed}>
        <span>seed {v.seed}{v.summary?.size?` · ${v.summary.size.map(x=>Number(x).toFixed(1)).join(' × ')} m`:''}{v.summary?.triangles?` · ${v.summary.triangles} tris`:''}</span>
        <StudioButton size="sm" disabled={busy} onClick={()=>setSeed(v.seed)}>Use seed</StudioButton>
        <StudioButton size="sm" disabled={busy||!model} onClick={()=>void addToModel(v.seed)}>Add</StudioButton>
      </li>)}
    </ul>}
    {variants.length===0&&isObject(spec)&&<p className="modeling-workbench__hint">Variants list each seed with its size; pick one to add it or save it as a model.</p>}
  </StudioSection>;
}
