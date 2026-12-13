// Moving parts and joints section of the modeling workbench (4.1.0). Every action is the MCP operation agents use:
// modeling_joints (list), modeling_joint_set (add / change / remove a joint; "Pivot at picked point" sends the picked
// surface point as pivotWorld), modeling_joint_pose (the value slider saves one revision on release),
// modeling_joint_sweep (check the range against the rest of the model), modeling_joint_clip (an open / close clip) and
// modeling_joint_physics (Box3D scene). The slider is ordinary widget editing, not a physical action mapping.
import {useEffect,useState} from 'react';
import {StudioBadge,StudioButton,StudioField,StudioInput,StudioSection,StudioSelect} from '../ui';

type Json=Record<string,unknown>;
type Op=(name:string,params:Json)=>Promise<Json>;
const isObject=(v:unknown):v is Json=>!!v&&typeof v==='object'&&!Array.isArray(v);
const TYPES=['hinge','slider','ball','fixed'] as const;
const AXES:Record<string,number[]>={'X':[1,0,0],'-X':[-1,0,0],'Y':[0,1,0],'-Y':[0,-1,0],'Z':[0,0,1],'-Z':[0,0,-1]};
const fmt=(v:unknown,digits=2)=>typeof v==='number'?v.toFixed(digits):'—';

export default function ModelingJointsPanel({name,revision,nodes,picked,pickedPoint,busy,run,call}:{name:string;revision:number;nodes:Json[];
  picked:string;pickedPoint:number[]|null;busy:boolean;run:(work:()=>Promise<Json|void>)=>Promise<void>;call:Op}){
  const [joints,setJoints]=useState<Json[]>([]);
  const [node,setNode]=useState('');
  const [type,setType]=useState<typeof TYPES[number]>('hinge');
  const [axis,setAxis]=useState('Y');
  const [low,setLow]=useState(0);
  const [high,setHigh]=useState(90);
  const [values,setValues]=useState<Record<string,number>>({});
  const [report,setReport]=useState<Record<string,string>>({});
  const [physics,setPhysics]=useState('');
  const [error,setError]=useState('');
  useEffect(()=>{
    if(!name||!revision)return;
    let live=true;
    void call('modeling_joints',{name}).then(r=>{
      if(!live)return;
      const list=Array.isArray(r.joints)?r.joints.filter(isObject):[];
      setJoints(list);
      setValues(Object.fromEntries(list.filter(j=>typeof j.value==='number').map(j=>[String(j.node),Number(j.value)])));
    }).catch(e=>{if(live)setError(String(e));});
    return ()=>{live=false;};
  },[name,revision,call]);
  // The form edits the picked node by default, starting from its saved joint.
  const target=node||picked||'';
  useEffect(()=>{
    const saved=joints.find(j=>j.node===target);
    if(!saved)return;
    setType((TYPES as readonly string[]).includes(String(saved.type))?saved.type as typeof TYPES[number]:'hinge');
    const a=Array.isArray(saved.axis)?(saved.axis as number[]):[];
    const key=Object.entries(AXES).find(([,v])=>v.every((c,i)=>Math.abs(c-(a[i]??0))<1e-4));
    if(key)setAxis(key[0]);
    if(Array.isArray(saved.limits)){setLow(Number(saved.limits[0]));setHigh(Number(saved.limits[1]));}
  },[target,joints]);
  if(!nodes.length)return null;
  const unit=type==='slider'?'m':'°';
  const spec=(pivotAtPick:boolean):Json=>{
    const j:Json={type,axis:AXES[axis]};
    if(type==='hinge'||type==='slider')j.limits=[low,high];
    if(type==='ball')j.cone=Math.max(0,Math.min(180,high));
    if(pivotAtPick&&pickedPoint)j.pivotWorld=pickedPoint;
    else{const saved=joints.find(x=>x.node===target);if(saved&&Array.isArray(saved.pivot))j.pivot=saved.pivot;}
    const v=values[target];
    if(typeof v==='number'&&(type==='hinge'||type==='slider'))j.value=Math.min(high,Math.max(low,v));
    return j;
  };
  const save=(pivotAtPick:boolean)=>run(()=>call('modeling_joint_set',{name,expectedRevision:revision,node:target,joint:spec(pivotAtPick)}));
  const remove=()=>run(()=>call('modeling_joint_set',{name,expectedRevision:revision,node:target,joint:null}));
  const pose=(joint:string,value:number)=>run(()=>call('modeling_joint_pose',{name,expectedRevision:revision,save:true,values:{[joint]:value}}));
  const sweep=(joint:string)=>run(async()=>{
    const r=await call('modeling_joint_sweep',{name,node:joint,samples:37});
    const u=r.unit==='m'?' m':'°';
    const range=Array.isArray(r.freeRange)&&r.freeRange.length===2?`free ${fmt(r.freeRange[0])}…${fmt(r.freeRange[1])}${u}`:'blocked at the current value';
    const hits=[typeof r.hitBelow==='number'?`hits at ${fmt(r.hitBelow)}${u}`:'',typeof r.hitAbove==='number'?`hits at ${fmt(r.hitAbove)}${u}`:''].filter(Boolean).join(', ');
    setReport(x=>({...x,[joint]:hits?`${range}; ${hits}`:`${range}; no contact in the range`}));
  });
  const clip=(j:Json)=>run(()=>{
    const lim=Array.isArray(j.limits)?(j.limits as number[]):[0,90];
    return call('modeling_joint_clip',{name,expectedRevision:revision,clip:`${String(j.node)}_open`,
      keys:{[String(j.node)]:[[0,lim[0]],[1,lim[1]],[2,lim[0]]]}});
  });
  const exportPhysics=()=>run(async()=>{
    const r=await call('modeling_joint_physics',{name});
    setPhysics(JSON.stringify({bodies:r.bodies,joints:r.joints},null,1));
  });
  const nodeIds=nodes.map(n=>String(n.id));
  return <StudioSection title="Moving parts and joints" actions={joints.length>0&&
    <StudioButton size="sm" disabled={busy} onClick={()=>void exportPhysics()}>Physics scene</StudioButton>}>
    {error&&<p className="modeling-workbench__hint" role="alert">{error}</p>}
    {joints.map(j=>{
      const id=String(j.node);
      const lim=Array.isArray(j.limits)?(j.limits as number[]):j.type==='slider'?[-1,1]:[-180,180];
      const scalar=j.type==='hinge'||j.type==='slider';
      return <div key={id} className="modeling-joints__row">
        <div className="au-row">
          <strong>{id}</strong> <StudioBadge>{String(j.type)}</StudioBadge>
          {typeof j.parameter==='string'&&<StudioBadge>param {j.parameter}</StudioBadge>}
          {scalar&&<StudioButton size="sm" disabled={busy} onClick={()=>void sweep(id)}>Check range</StudioButton>}
          {scalar&&<StudioButton size="sm" disabled={busy} onClick={()=>void clip(j)}>Open/close clip</StudioButton>}
        </div>
        {scalar&&<StudioField label={`Value (${j.type==='slider'?'m':'°'})`} htmlFor={'joint-'+id}>
          <input id={'joint-'+id} type="range" min={lim[0]} max={lim[1]} step={j.type==='slider'?0.01:1} disabled={busy||!!j.instance}
            value={values[id]??0} onChange={e=>setValues(v=>({...v,[id]:Number(e.target.value)}))}
            onPointerUp={e=>void pose(id,Number((e.target as HTMLInputElement).value))}
            onKeyUp={e=>void pose(id,Number((e.target as HTMLInputElement).value))}/>
          <span className="modeling-workbench__hint">{fmt(values[id],j.type==='slider'?3:0)}</span>
        </StudioField>}
        {report[id]&&<p className="modeling-workbench__hint" role="status">{report[id]}</p>}
      </div>;
    })}
    {!joints.length&&<p className="modeling-workbench__hint">No joints yet. Pick a part (a lid, a door, a wheel) and add a hinge or slider below.</p>}
    <div className="au-row">
      <StudioField label="Part" htmlFor="joint-node">
        <StudioSelect id="joint-node" value={target} onChange={e=>setNode(e.target.value)}>
          <option value="">—</option>
          {nodeIds.map(n=><option key={n} value={n}>{n}</option>)}
        </StudioSelect>
      </StudioField>
      <StudioField label="Joint" htmlFor="joint-type">
        <StudioSelect id="joint-type" value={type} onChange={e=>setType(e.target.value as typeof TYPES[number])}>
          {TYPES.map(t=><option key={t} value={t}>{t}</option>)}
        </StudioSelect>
      </StudioField>
      {type!=='fixed'&&<StudioField label="Axis" htmlFor="joint-axis">
        <StudioSelect id="joint-axis" value={axis} onChange={e=>setAxis(e.target.value)}>
          {Object.keys(AXES).map(a=><option key={a} value={a}>{a}</option>)}
        </StudioSelect>
      </StudioField>}
      {(type==='hinge'||type==='slider')&&<>
        <StudioField label={`Min (${unit})`} htmlFor="joint-low"><StudioInput id="joint-low" type="number" step={type==='slider'?0.05:5} value={low} onChange={e=>setLow(Number(e.target.value))}/></StudioField>
        <StudioField label={`Max (${unit})`} htmlFor="joint-high"><StudioInput id="joint-high" type="number" step={type==='slider'?0.05:5} value={high} onChange={e=>setHigh(Number(e.target.value))}/></StudioField>
      </>}
      {type==='ball'&&<StudioField label="Cone (°)" htmlFor="joint-cone"><StudioInput id="joint-cone" type="number" min={0} max={180} step={5} value={high} onChange={e=>setHigh(Number(e.target.value))}/></StudioField>}
    </div>
    <div className="au-row">
      <StudioButton size="sm" variant="primary" disabled={busy||!target||(type!=='ball'&&type!=='fixed'&&low>=high)} onClick={()=>void save(false)}>
        {joints.some(j=>j.node===target)?'Update joint':'Add joint'}</StudioButton>
      <StudioButton size="sm" disabled={busy||!target||!pickedPoint||picked!==target} title="Turn about the point picked on the preview"
        onClick={()=>void save(true)}>Pivot at picked point</StudioButton>
      {joints.some(j=>j.node===target)&&<StudioButton size="sm" disabled={busy} onClick={()=>void remove()}>Remove joint</StudioButton>}
    </div>
    {physics&&<pre className="modeling-workbench__log" aria-label="Physics scene JSON">{physics}</pre>}
  </StudioSection>;
}
