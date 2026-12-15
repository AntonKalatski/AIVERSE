// Modeling workbench (modeling library stage M6): preview with face picking and drag gizmos, document parameters,
// built-in parts, joints (ModelingJointsPanel.tsx), generators (ModelingGenerators.tsx) and Lua model scripts. Every change goes through the same MCP operations agents use
// (modeling_pick, modeling_gizmo, modeling_sculpt, modeling_edit, modeling_script, modeling_preview), so revisions, undo and
// validation stay in the native host. Pointer input is resolved by InputFlow (studio.panelInput); the DOM only
// forwards samples.
import {useCallback,useEffect,useRef,useState} from 'react';
import {invoke} from '../bridge';
import {StudioAlert,StudioButton,StudioField,StudioInput,StudioSection,StudioSelect,StudioTabs,StudioTextarea,createPanelInput,type PanelInputEvent} from '../ui';
import ModelingGenerators from './ModelingGenerators';
import ModelingFur from './ModelingFur';
import ModelingBakePanel from './ModelingBakePanel';
import ModelingReferencePanel from './ModelingReferencePanel';
import ModelingDestructionPanel from './ModelingDestructionPanel';
import ModelingJointsPanel from './ModelingJointsPanel';
import './ModelingWorkbench.css';
import ModelingSculptControls,{SCULPT_DEFAULTS,sculptMaskShown,sculptRequest,type SculptPoint,type SculptSettings} from './ModelingSculpt';

type Json=Record<string,unknown>;
type Tool='orbit'|'translate'|'rotate'|'scale'|'sculpt';
// at: the clicked preview point (0..1) and the view it was picked in, for the on-preview marker.
type Pick={node:string;triangle:number;normal:number[];position:number[];select:Json;at:[number,number];view:{yaw:number;pitch:number}};
const TOOLS:ReadonlyArray<{id:Tool;label:string}>=[{id:'orbit',label:'Orbit'},{id:'translate',label:'Move'},{id:'rotate',label:'Rotate'},{id:'scale',label:'Scale'},{id:'sculpt',label:'Sculpt'}];
const SCRIPT_EXAMPLE=`-- Lua model script: loops, math, parts, parameters
local n = parameter("count", 6)
material{id = "metal", preset = "steel"}
for i = 0, n - 1 do
  local a = i / n * math.pi * 2
  node{id = "pillar" .. i, material = "metal", translation = {math.cos(a), 0.5, math.sin(a)},
       geometry = {kind = "cylinder", radius = 0.08, height = 1}}
end
node{id = "roof", translation = {0, 1.05, 0}, geometry = {kind = "cylinder", radius = 1.2, height = 0.1}}
`;
const isObject=(v:unknown):v is Json=>!!v&&typeof v==='object'&&!Array.isArray(v);
async function op(name:string,params:Json):Promise<Json>{
  const reply=await invoke('studio.op',{op:name,params});
  const result=reply.result;
  if(!isObject(result))throw new Error(name+': invalid reply');
  if(typeof result.error==='string')throw new Error(result.error);
  return result;
}

export default function ModelingWorkbench({projectPath,onChanged}:{projectPath:string;onChanged?:()=>void}){
  const [models,setModels]=useState<string[]>([]);
  const [name,setName]=useState('');
  const [doc,setDoc]=useState<Json|null>(null);
  const [revision,setRevision]=useState(0);
  const [image,setImage]=useState('');
  const [view,setView]=useState({yaw:.65,pitch:.4});
  const [tool,setTool]=useState<Tool>('orbit');
  const [pick,setPick]=useState<Pick|null>(null);
  const [pickMiss,setPickMiss]=useState(false);
  const [parts,setParts]=useState<Json[]>([]);
  const [script,setScript]=useState(SCRIPT_EXAMPLE);
  const [log,setLog]=useState<string[]>([]);
  const [distance,setDistance]=useState(0.1);
  const [error,setError]=useState('');
  const [busy,setBusy]=useState(false);
  const [sculpt,setSculpt]=useState<SculptSettings>(SCULPT_DEFAULTS);
  const [sculptNode,setSculptNode]=useState('');
  const [stroke,setStroke]=useState<SculptPoint[]>([]);
  const strokeRef=useRef<SculptPoint[]>([]);
  // Stage M10: gizmo snap steps (0 = free) and edge tools for the picked node.
  const [snap,setSnap]=useState({move:0,angle:0});
  const [bevel,setBevel]=useState(0.05);
  const surface=useRef<HTMLDivElement>(null);
  const drag=useRef({dx:0,dy:0});
  const state=useRef({name,revision,view,tool,pick,snap,sculpt,sculptNode});
  state.current={name,revision,view,tool,pick,snap,sculpt,sculptNode};

  const load=useCallback(async(model:string)=>{
    if(!model){setDoc(null);setImage('');return;}
    const r=await op('modeling_get',{name:model});
    setDoc(isObject(r.document)?r.document:null);setRevision(Number(r.revision));
  },[]);
  useEffect(()=>{
    if(!projectPath)return;
    void op('modeling_list',{}).then(r=>{
      const list=Array.isArray(r.models)?r.models.map(String):[];
      setModels(list);setName(n=>n||list[0]||'');
    }).catch(e=>setError(String(e)));
    void op('modeling_catalog',{}).then(r=>setParts(Array.isArray(r.parts)?r.parts.filter(isObject):[])).catch(()=>{});
  },[projectPath]);
  useEffect(()=>{setPick(null);setPickMiss(false);setSculptNode('');void load(name).catch(e=>setError(String(e)));},[name,load]);
  // Preview of the current revision in the bind pose (clip ""), the pose modeling_pick and modeling_gizmo use.
  useEffect(()=>{
    if(!name||!revision)return;
    let live=true;
    void op('modeling_preview',{name,expectedRevision:revision,clip:'',useGraph:false,yaw:view.yaw,pitch:view.pitch})
      .then(r=>{if(live&&typeof r.png_base64==='string')setImage('data:image/png;base64,'+r.png_base64);})
      .catch(e=>{if(live)setError(String(e));});
    return ()=>{live=false;};
  },[name,revision,view]);

  // onChanged is usually an inline arrow from the parent, new on every parent render. Keep it in a ref so `run` (and
  // the InputFlow effect below) stay stable: re-attaching the panel input on each render cancelled every press.
  const changed=useRef(onChanged);
  changed.current=onChanged;
  const run=useCallback(async(work:()=>Promise<Json|void>)=>{
    setBusy(true);setError('');
    try{
      const r=await work();
      if(r&&isObject(r.document)){setDoc(r.document);setRevision(Number(r.revision));changed.current?.();}
    }catch(e){setError(String(e));}
    finally{setBusy(false);}
  },[]);
  const edit=(commands:Json[])=>run(()=>op('modeling_edit',{name,expectedRevision:revision,commands}));

  // InputFlow events from the preview surface.
  useEffect(()=>{
    const element=surface.current;
    if(!element||!name)return;
    const input=createPanelInput((method,params)=>invoke(method,params),{
      panel:'modeling',viewport:'modeling-preview',
      onError:e=>setError(String(e)),
      onEvents:(events:PanelInputEvent[])=>{
        const {width,height}=element.getBoundingClientRect();
        const s=state.current;
        const at=(e:PanelInputEvent):SculptPoint=>[Math.min(1,Math.max(0,e.x/Math.max(1,width))),Math.min(1,Math.max(0,e.y/Math.max(1,height))),e.amount??1];
        // Sculpt: one stroke (or one click dab) = one modeling_sculpt call = one revision.
        const sendStroke=(points:SculptPoint[])=>{
          strokeRef.current=[];setStroke([]);
          if(!points.length)return;
          void run(async()=>{
            const r=await op('modeling_sculpt',{name:s.name,expectedRevision:s.revision,yaw:s.view.yaw,pitch:s.view.pitch,
              ...(s.sculptNode?{node:s.sculptNode}:{}),...sculptRequest(s.sculpt,points)});
            if(typeof r.node==='string')setSculptNode(r.node);
            return r;
          });
        };
        for(const e of events){
          if(s.tool==='sculpt'){
            if(e.kind==='select')sendStroke([at(e)]);
            else if(e.kind==='dragStart'||e.kind==='drag'){
              strokeRef.current=e.kind==='dragStart'?[at(e)]:[...strokeRef.current,at(e)];setStroke(strokeRef.current);
            }else if(e.kind==='dragEnd')sendStroke([...strokeRef.current,at(e)]);
            else if(e.kind==='dragCancel'||e.kind==='cancel'){strokeRef.current=[];setStroke([]);}
            else if(e.kind==='undo'||e.kind==='redo')void run(()=>op(e.kind==='undo'?'modeling_undo':'modeling_redo',{name:s.name,expectedRevision:s.revision}));
            continue;
          }
          if(e.kind==='select'&&width>0&&height>0){
            const x=Math.min(1,Math.max(0,e.x/width)),y=Math.min(1,Math.max(0,e.y/height)),view=s.view;
            void run(async()=>{
              const r=await op('modeling_pick',{name:s.name,yaw:view.yaw,pitch:view.pitch,x,y});
              setPickMiss(!r.hit);
              setPick(r.hit?{node:String(r.node),triangle:Number(r.triangle),normal:(r.normal as number[])??[],position:(r.position as number[])??[],
                select:isObject(r.select)?r.select:{},at:[x,y],view}:null);
            });
          }else if(e.kind==='dragStart'){drag.current={dx:0,dy:0};}
          else if(e.kind==='drag'){drag.current.dx+=(e.dx??0)/Math.max(1,width);drag.current.dy+=(e.dy??0)/Math.max(1,height);}
          else if(e.kind==='dragCancel'||e.kind==='cancel'){drag.current={dx:0,dy:0};}
          else if(e.kind==='dragEnd'){
            const {dx,dy}=drag.current;drag.current={dx:0,dy:0};
            if(s.tool==='orbit'||!s.pick)setView(v=>({yaw:v.yaw-dx*Math.PI,pitch:Math.min(1.4,Math.max(-.9,v.pitch+dy*Math.PI))}));
            else void run(()=>op('modeling_gizmo',{name:s.name,expectedRevision:s.revision,node:s.pick!.node,mode:s.tool,dx,dy,yaw:s.view.yaw,pitch:s.view.pitch,snap:s.snap}));
          }else if(e.kind==='undo'||e.kind==='redo'){
            void run(()=>op(e.kind==='undo'?'modeling_undo':'modeling_redo',{name:s.name,expectedRevision:s.revision}));
          }else if(e.kind==='delete'&&s.pick){
            const node=s.pick.node;setPick(null);
            void run(()=>op('modeling_edit',{name:s.name,expectedRevision:s.revision,commands:[{op:'remove',collection:'nodes',id:node}]}));
          }
        }
      }
    });
    return input.attach(element);
  },[name,run]);

  if(!projectPath)return null;
  const nodes=Array.isArray(doc?.nodes)?(doc!.nodes as unknown[]).filter(isObject):[];
  const parameters=isObject(doc?.parameters)?Object.entries(doc!.parameters as Json).filter(([,v])=>typeof v==='number') as [string,number][]:[];
  const picked=pick?nodes.find(n=>n.id===pick.node):undefined;
  // Nodes the sculpt tool can work on (own geometry, not instances); the target defaults to the chosen node, then the
  // picked one, then the first such node, so mask and prepare work before any preview hit.
  const sculptable=nodes.filter(n=>isObject(n.geometry)&&!n.instance).map(n=>String(n.id));
  const sculptTarget=sculptNode||(pick&&sculptable.includes(pick.node)?pick.node:'')||sculptable[0]||'';
  const extrude=()=>{
    if(!picked||!isObject(picked.geometry))return;
    const geometry={...picked.geometry};
    const modifiers=Array.isArray(geometry.modifiers)?[...geometry.modifiers]:[];
    modifiers.push({kind:'extrude',select:pick!.select,distance});
    void edit([{op:'put',collection:'nodes',id:String(picked.id),value:{...picked,geometry:{...geometry,modifiers}}}]);
  };
  const addModifier=(modifier:Json)=>{
    if(!picked||!isObject(picked.geometry))return;
    const geometry={...picked.geometry};
    const modifiers=Array.isArray(geometry.modifiers)?[...geometry.modifiers]:[];
    modifiers.push(modifier);
    void edit([{op:'put',collection:'nodes',id:String(picked.id),value:{...picked,geometry:{...geometry,modifiers}}}]);
  };
  const mirrorPicked=()=>{
    if(!picked)return;
    let k=1;while(nodes.some(n=>n.id===`${picked.id}.mirror${k}`))++k;
    void run(()=>op('modeling_mirror',{name,expectedRevision:revision,node:String(picked.id),newId:`${picked.id}.mirror${k}`,axis:'x'}));
  };
  const addPart=(part:string)=>{
    let k=1;while(nodes.some(n=>n.id===part+k))++k;
    void edit([{op:'put',collection:'nodes',id:part+k,value:{instance:{part}}}]);
  };
  // Sculpt helpers: the trailing sculpt modifier's showMask flag and a remesh before sculpting (one revision each).
  const nodeGeometry=(node:string)=>{const n=nodes.find(x=>x.id===node);return n&&isObject(n.geometry)?{n,g:n.geometry}:null;};
  const setShowMask=(node:string,on:boolean)=>{
    const found=nodeGeometry(node);if(!found)return;
    const modifiers=Array.isArray(found.g.modifiers)?[...found.g.modifiers]:[];
    const last=modifiers.length?modifiers[modifiers.length-1]:null;
    if(!isObject(last)||last.kind!=='sculpt'){setError('Sculpt the node first: the mask view belongs to its sculpt modifier.');return;}
    modifiers[modifiers.length-1]={...last,showMask:on};
    void edit([{op:'put',collection:'nodes',id:node,value:{...found.n,geometry:{...found.g,modifiers}}}]);
  };
  const prepare=(node:string,resolution:number)=>{
    const found=nodeGeometry(node);if(!found)return;
    const modifiers=Array.isArray(found.g.modifiers)?[...found.g.modifiers]:[];
    modifiers.push({kind:'remesh',resolution,dimension:96});
    setSculptNode(node);
    void edit([{op:'put',collection:'nodes',id:node,value:{...found.n,geometry:{...found.g,modifiers}}}]);
  };
  const runScript=()=>run(async()=>{
    const r=await op('modeling_script',{name,expectedRevision:revision,source:script});
    setLog(Array.isArray(r.log)?r.log.map(String):[]);setPick(null);
    return r;
  });

  return <div className="modeling-workbench">
    <div className="au-row">
      <StudioField label="Model" htmlFor="modeling-model">
        <StudioSelect id="modeling-model" value={name} onChange={e=>setName(e.target.value)}>
          {models.map(m=><option key={m} value={m}>{m}</option>)}
        </StudioSelect>
      </StudioField>
      <span className="modeling-workbench__revision">revision {revision||'—'}</span>
    </div>
    {error&&<StudioAlert tone="danger">{error}</StudioAlert>}
    {!models.length&&<StudioAlert>Create a model with Create below (or ask the agent), then edit it here.</StudioAlert>}
    {name&&<>
      <StudioTabs label="Preview tool" items={TOOLS} selected={tool} onChange={setTool}/>
      <div ref={surface} className="modeling-workbench__preview" aria-label="Model preview: select a face, drag to orbit or edit" aria-busy={busy}>
        {image?<img src={image} alt={'Preview of '+name} draggable={false}/>:<span>Rendering preview…</span>}
        {stroke.length>0&&<svg className="modeling-workbench__stroke" viewBox="0 0 1 1" preserveAspectRatio="none" aria-hidden="true">
          <polyline points={stroke.map(p=>p[0]+','+p[1]).join(' ')} vectorEffect="non-scaling-stroke"/>
        </svg>}
        {/* Picked face: a marker where it was clicked (while the view is unchanged) and the node name on the preview. */}
        {tool!=='sculpt'&&pick&&pick.view.yaw===view.yaw&&pick.view.pitch===view.pitch&&
          <span className="modeling-workbench__marker" style={{left:`${pick.at[0]*100}%`,top:`${pick.at[1]*100}%`}} aria-hidden="true"/>}
        {tool!=='sculpt'&&(pick||pickMiss)&&<span className="modeling-workbench__badge" role="status">
          {pick?`Selected: ${pick.node}`:'No face under the cursor'}</span>}
      </div>
      {tool==='sculpt'&&<ModelingSculptControls settings={sculpt} onChange={setSculpt} node={sculptTarget} nodes={sculptable}
        onNode={setSculptNode} busy={busy}
        showMask={sculptMaskShown(nodes,sculptTarget)}
        onShowMask={on=>setShowMask(sculptTarget,on)}
        onMask={brush=>{const node=sculptTarget;
          void run(async()=>{const r=await op('modeling_sculpt',{name,expectedRevision:revision,node,stroke:{brush}});setSculptNode(node);return r;});}}
        onPrepare={resolution=>prepare(sculptTarget,resolution)}/>}
      {tool!=='sculpt'&&<p className="modeling-workbench__hint">{pick?`Selected ${pick.node} (triangle ${pick.triangle}). Drag with ${TOOLS.find(t=>t.id===tool)!.label} to edit it.`:'Select a face to pick its node; drag to orbit.'}</p>}
      {pick&&picked&&isObject(picked.geometry)&&<div className="au-row">
        <StudioField label="Extrude distance" htmlFor="modeling-extrude">
          <StudioInput id="modeling-extrude" type="number" step={0.01} value={distance} onChange={e=>setDistance(Number(e.target.value))}/>
        </StudioField>
        <StudioButton size="sm" disabled={busy} onClick={extrude}>Extrude face</StudioButton>
      </div>}
      <StudioSection title="Snap and edges">
        <div className="au-row">
          <StudioField label="Move step (m)" htmlFor="modeling-snap-move">
            <StudioInput id="modeling-snap-move" type="number" min={0} step={0.05} value={snap.move} onChange={e=>setSnap(v=>({...v,move:Math.max(0,Number(e.target.value)||0)}))}/>
          </StudioField>
          <StudioField label="Turn step (°)" htmlFor="modeling-snap-angle">
            <StudioInput id="modeling-snap-angle" type="number" min={0} step={5} value={snap.angle} onChange={e=>setSnap(v=>({...v,angle:Math.max(0,Number(e.target.value)||0)}))}/>
          </StudioField>
        </div>
        {pick&&picked&&isObject(picked.geometry)?<div className="au-row">
          <StudioField label="Edge size (m)" htmlFor="modeling-bevel">
            <StudioInput id="modeling-bevel" type="number" min={0.001} step={0.01} value={bevel} onChange={e=>setBevel(Number(e.target.value))}/>
          </StudioField>
          <StudioButton size="sm" disabled={busy} onClick={()=>addModifier({kind:'bevelEdges',amount:bevel})}>Chamfer edges</StudioButton>
          <StudioButton size="sm" disabled={busy} onClick={()=>addModifier({kind:'fillet',amount:bevel})}>Round edges</StudioButton>
          <StudioButton size="sm" disabled={busy} onClick={()=>addModifier({kind:'symmetrize',axis:'x'})}>Symmetrize X</StudioButton>
          <StudioButton size="sm" disabled={busy} onClick={mirrorPicked}>Mirrored copy</StudioButton>
        </div>:<p className="modeling-workbench__hint">Select a face to chamfer, round, symmetrize or mirror its node.</p>}
      </StudioSection>
      <StudioSection title="Parameters">
        {parameters.length?parameters.map(([k,v])=><StudioField key={k+revision} label={k} htmlFor={'modeling-param-'+k}>
          <StudioInput id={'modeling-param-'+k} type="number" step={0.01} defaultValue={v} disabled={busy}
            onBlur={e=>{const n=Number(e.target.value);if(Number.isFinite(n)&&n!==v)void edit([{op:'parameters',values:{[k]:n}}]);}}/>
        </StudioField>):<p className="modeling-workbench__hint">No document parameters. Nodes bind them with {'{"param":"name"}'}.</p>}
      </StudioSection>
      <StudioSection title="Parts">
        <div className="modeling-workbench__parts">
          {parts.map(p=><StudioButton key={String(p.id)} size="sm" disabled={busy} title={String(p.description??'')} onClick={()=>addPart(String(p.id))}>{String(p.id)}</StudioButton>)}
        </div>
      </StudioSection>
      <ModelingGenerators op={op} run={run} model={name} revision={revision} nodes={nodes} busy={busy}/>
      <ModelingJointsPanel name={name} revision={revision} nodes={nodes} picked={pick?.node??''}
        pickedPoint={pick&&pick.position.length===3?pick.position:null} busy={busy} run={run} call={op}/>
      <ModelingFur key={name} nodes={nodes} picked={pick?.node} busy={busy} edit={edit}/>
      <ModelingBakePanel name={name} revision={revision} nodes={nodes} busy={busy} run={run} call={op}/>
      <StudioSection title="Lua script" actions={<StudioButton size="sm" disabled={busy} onClick={()=>void runScript()}>Run and save</StudioButton>}>
        <StudioTextarea aria-label="Lua model script" rows={10} spellCheck={false} value={script} onChange={e=>setScript(e.target.value)}/>
        {log.length>0&&<pre className="modeling-workbench__log">{log.join('\n')}</pre>}
      </StudioSection>
      <ModelingReferencePanel name={name} revision={revision} busy={busy} nodeIds={nodes.map(n=>String(n.id))} edit={edit}/>
      <ModelingDestructionPanel name={name} revision={revision} busy={busy} nodeIds={nodes.map(n=>String(n.id))} run={run}/>
    </>}
  </div>;
}
