// SHATTER section of the Modeling workbench: bake a node into a destruction asset (destruction_bake), inspect it
// (destruction_inspect) and run it headless with the game's destruction tick (destruction_preview). Ordinary form
// widgets only; no pointer actions are resolved here (picking stays in the workbench's InputFlow context).
import {useEffect,useState} from 'react';
import {invoke} from '../bridge';
import {StudioAlert,StudioButton,StudioField,StudioInput,StudioSection,StudioSelect} from '../ui';
import {previewRequest,summarizePreview,type Json,type PreviewSummary,type RuntimeForm,type ShotForm} from '../destructionPreview';

const isObject=(v:unknown):v is Json=>!!v&&typeof v==='object'&&!Array.isArray(v);
async function op(name:string,params:Json):Promise<Json>{
  const reply=await invoke('studio.op',{op:name,params});
  const result=reply.result;
  if(!isObject(result))throw new Error(name+': invalid reply');
  if(typeof result.error==='string')throw new Error(result.error);
  return result;
}

export default function ModelingDestructionPanel({name,revision,nodeIds,busy,run}:{name:string;revision:number;nodeIds:string[];busy:boolean;
  run:(work:()=>Promise<Json|void>)=>Promise<void>}){
  const [node,setNode]=useState('');
  const [pieces,setPieces]=useState(8);
  const [seed,setSeed]=useState(1);
  const [info,setInfo]=useState<Json|null>(null);
  const [shot,setShot]=useState<ShotForm>({kind:'chunk',chunk:'',amount:100000,at:[0,0.5,0],radius:1});
  const [ticks,setTicks]=useState(60);
  const [runtime,setRuntime]=useState<RuntimeForm>({enabled:false,pieces:6,grid:12,maxLevel:2,minSize:0.25,bondPerFace:4});
  const [result,setResult]=useState<PreviewSummary|null>(null);
  const [error,setError]=useState('');
  useEffect(()=>{if(!nodeIds.includes(node))setNode(nodeIds[0]??'');},[nodeIds,node]);
  const inspect=async()=>{
    try{setError('');setInfo(await op('destruction_inspect',{name}));}catch(e){setInfo(null);setError(String(e));}
  };
  useEffect(()=>{setResult(null);void inspect();},[name,revision]);  // eslint-disable-line react-hooks/exhaustive-deps
  const bake=()=>run(async()=>{const r=await op('destruction_bake',{name,node,pieces,seed,expectedRevision:revision});await inspect();return r;});
  const preview=async()=>{
    try{setError('');setResult(summarizePreview(await op('destruction_preview',previewRequest(name,[shot],ticks,runtime,'gameplay'))));}
    catch(e){setResult(null);setError(String(e));}
  };
  const warnings=Array.isArray(info?.warnings)?info!.warnings.map(String):[];
  const num=(set:(v:number)=>void)=>(e:{target:{value:string}})=>set(Number(e.target.value));
  return <StudioSection title="Destruction (SHATTER)">
    {error&&<StudioAlert tone="danger">{error}</StudioAlert>}
    <StudioField label="Node"><StudioSelect aria-label="Node to fracture" value={node} onChange={e=>setNode(e.target.value)}>
      {nodeIds.map(id=><option key={id} value={id}>{id}</option>)}</StudioSelect></StudioField>
    <StudioField label="Pieces"><StudioInput type="number" min={2} max={32} value={pieces} onChange={num(setPieces)}/></StudioField>
    <StudioField label="Seed"><StudioInput type="number" min={1} value={seed} onChange={num(setSeed)}/></StudioField>
    <StudioButton size="sm" disabled={busy||!node} onClick={()=>void bake()}>Bake destruction asset</StudioButton>
    {info&&<p className="modeling-workbench__note">{`${info.chunks} chunks, ${info.bonds} bonds, ${info.levels} levels, ${info.anchoredChunks} anchored`}</p>}
    {warnings.map(w=><StudioAlert key={w} tone="warning">{w}</StudioAlert>)}
    {info&&<>
      <StudioField label="Shot"><StudioSelect aria-label="Shot kind" value={shot.kind} onChange={e=>setShot({...shot,kind:e.target.value==='area'?'area':'chunk'})}>
        <option value="chunk">Hit a chunk</option><option value="area">Blast at a point</option></StudioSelect></StudioField>
      {shot.kind==='chunk'
        ?<StudioField label="Chunk id"><StudioInput value={shot.chunk} onChange={e=>setShot({...shot,chunk:e.target.value})}/></StudioField>
        :<>{(['x','y','z'] as const).map((axis,i)=><StudioField key={axis} label={axis}><StudioInput type="number" step={0.1} value={shot.at[i]}
            onChange={e=>{const at=[...shot.at] as [number,number,number];at[i]=Number(e.target.value);setShot({...shot,at});}}/></StudioField>)}
          <StudioField label="Radius, m"><StudioInput type="number" min={0.01} max={128} step={0.1} value={shot.radius} onChange={e=>setShot({...shot,radius:Number(e.target.value)})}/></StudioField></>}
      <StudioField label="Amount"><StudioInput type="number" min={1} value={shot.amount} onChange={e=>setShot({...shot,amount:Number(e.target.value)})}/></StudioField>
      <StudioField label="Ticks"><StudioInput type="number" min={1} max={2000} value={ticks} onChange={num(setTicks)}/></StudioField>
      <StudioField label="Split pieces at runtime"><input type="checkbox" checked={runtime.enabled} onChange={e=>setRuntime({...runtime,enabled:e.target.checked})}/></StudioField>
      {runtime.enabled&&<StudioField label="Runtime pieces"><StudioInput type="number" min={2} max={32} value={runtime.pieces} onChange={e=>setRuntime({...runtime,pieces:Number(e.target.value)})}/></StudioField>}
      <StudioButton size="sm" disabled={busy} onClick={()=>void preview()}>Preview</StudioButton>
    </>}
    {result&&<p className="modeling-workbench__note">{`Standing ${result.standing}, broken ${result.broken}, fallen ${result.fallen}; `+
      `split pieces ${result.splitPieces}, debris ${result.debrisBodies} (${result.restingBodies} resting)`}</p>}
  </StudioSection>;
}
