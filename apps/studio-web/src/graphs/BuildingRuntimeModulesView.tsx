import {useEffect,useMemo,useState} from 'react';
import {invoke,nativeConnected} from '../bridge';
import {StudioAlert,StudioBadge,StudioButton,StudioField,StudioInput,StudioSection} from '../ui';

// Runtime functional modules (doors, gates, operable windows, sliding roof).
// "Rehearsal" runs the native runtime owners headless (building_module_simulate):
// every button appends a command to the script at the current tick and the
// whole session is re-simulated deterministically, so the timeline, collision,
// navigation and events shown are the engine's own results, not a browser model.
// "Live" reads the states of a running play session (building_module_list).
type Obj=Record<string,unknown>;
const object=(v:unknown):v is Obj=>!!v&&typeof v==='object'&&!Array.isArray(v);
type Action='open'|'close'|'toggle';
interface Step{tick:number;socket:string;action:Action;speed:number}
interface ModuleRow{socketId:string;kind:string;permille:number;open:boolean;moving:boolean;targetOpen:boolean;stepPermille:number;traversable:boolean;passable?:boolean;navigable?:boolean}
interface Sim{ok:boolean;error?:string;modules:ModuleRow[];timeline:Array<{tick:number;modules:ModuleRow[]}>;events:Array<{socketId:string;event:string;tick:number;permille:number}>;replay?:{rerunMatches:boolean;snapshotRestoreMatches:boolean};finalChecksum?:string}
const rows=(v:unknown):ModuleRow[]=>Array.isArray(v)?v.filter(object).map(r=>({
 socketId:String(r.socketId??''),kind:String(r.kind??''),permille:Number(r.permille??0),open:r.open===true,moving:r.moving===true,
 targetOpen:r.targetOpen===true,stepPermille:Number(r.stepPermille??0),traversable:r.traversable===true,
 passable:typeof r.passable==='boolean'?r.passable:undefined,navigable:typeof r.navigable==='boolean'?r.navigable:undefined})):[];
function parseSim(v:unknown):Sim{
 if(!object(v))throw Error('Invalid module simulation reply');
 return {ok:v.ok===true,error:typeof v.error==='string'?v.error:undefined,modules:rows(v.modules),
  timeline:Array.isArray(v.timeline)?v.timeline.filter(object).map(t=>({tick:Number(t.tick),modules:rows(t.modules)})):[],
  events:Array.isArray(v.events)?v.events.filter(object).map(e=>({socketId:String(e.socketId),event:String(e.event),tick:Number(e.tick),permille:Number(e.permille)})):[],
  replay:object(v.replay)?{rerunMatches:v.replay.rerunMatches===true,snapshotRestoreMatches:v.replay.snapshotRestoreMatches===true}:undefined,
  finalChecksum:typeof v.finalChecksum==='string'?v.finalChecksum:undefined};
}
const state=(m:ModuleRow)=>m.moving?(m.targetOpen?'opening':'closing'):m.open?'open':m.permille===0?'closed':'partly open';

export function BuildingRuntimeModulesView({style,recipe,disabled}:{style:string;recipe:Obj|null;disabled?:boolean}){
 const [script,setScript]=useState<Step[]>([]),[tick,setTick]=useState(0),[speed,setSpeed]=useState('100');
 const [sim,setSim]=useState<Sim|null>(null),[error,setError]=useState(''),[busy,setBusy]=useState(false),[cursor,setCursor]=useState(0);
 const [scene,setScene]=useState('1'),[live,setLive]=useState<Obj|null>(null),[liveOn,setLiveOn]=useState(false);
 const recipeKey=useMemo(()=>JSON.stringify(recipe??{}),[recipe]);
 useEffect(()=>{setScript([]);setTick(0);setSim(null);setCursor(0);},[recipeKey,style]);
 const horizon=Math.max(40,tick+40);
 const run=async(next:Step[])=>{
  if(!recipe||!style)return;
  setBusy(true);
  try{
   const reply=await invoke('studio.op',{op:'building_module_simulate',params:{style,recipe,ticks:horizon,defaultSpeed:100,
    script:next.map(s=>({tick:s.tick,socket:s.socket,action:s.action,...(s.speed?{speed:s.speed}:{})}))}});
   const parsed=parseSim(reply.result);setSim(parsed);setError(parsed.ok?'':parsed.error??'Simulation failed');
   setCursor(Math.min(parsed.timeline.length-1,Math.max(0,tick)));
  }catch(e){setError(String(e));}
  finally{setBusy(false);}
 };
 useEffect(()=>{if(recipe&&style&&nativeConnected())void run(script);/* eslint-disable-next-line react-hooks/exhaustive-deps */},[recipeKey,style]);
 const command=(socket:string,action:Action)=>{
  const s=Math.max(0,Math.min(250,Math.round(Number(speed)||0)));
  const next=[...script,{tick,socket,action,speed:s}];setScript(next);void run(next);
 };
 useEffect(()=>{
  setLive(null);
  if(!liveOn)return;
  let alive=true,timer:ReturnType<typeof setTimeout>|undefined;
  const poll=async()=>{
   try{
    const reply=await invoke('studio.op',{op:'building_module_list',params:{sceneId:scene}});
    if(!alive)return;
    const r=reply.result;
    if(object(r)&&r.available===true&&object(r.snapshot)){setLive(r.snapshot);}
    else{setLive(null);setError(object(r)?String(r.reason??'No live runtime'):'No live runtime');}
   }catch(e){if(alive){setLive(null);setError(String(e));}}
   finally{if(alive)timer=setTimeout(()=>void poll(),500);}
  };
  void poll();return()=>{alive=false;if(timer!==undefined)clearTimeout(timer);};
 },[liveOn,scene]);
 const lift=live&&object(live.authoredLift)?live.authoredLift:null;
 const floorLabel=(v:unknown)=>typeof v==='number'&&Number.isInteger(v)?String(v+1):'—';
 const frame=sim?.timeline[Math.min(cursor,(sim?.timeline.length??1)-1)];
 const shown=frame?.modules??sim?.modules??[];
 return <StudioSection title="Runtime modules">
  <small className="abg__note">Doors, gates, operable windows and the sliding roof open and close during play as engine state.
   Commands are rehearsed on the native runtime: collision, navigation, events and replay below come from the engine.</small>
  {!recipe&&<StudioAlert>Switch to functional properties to rehearse runtime modules.</StudioAlert>}
  {error&&<StudioAlert tone="warning">{error}</StudioAlert>}
  <div className="au-row">
   <StudioField label="Command tick" htmlFor="abg-modules-tick">
    <StudioInput id="abg-modules-tick" type="number" min={0} max={3900} value={String(tick)} disabled={busy||disabled}
     onChange={e=>setTick(Math.max(0,Math.min(3900,Math.round(Number(e.target.value)||0))))}/>
   </StudioField>
   <StudioField label="Speed, ‰ per tick (0 = default)" htmlFor="abg-modules-speed">
    <StudioInput id="abg-modules-speed" type="number" min={0} max={250} value={speed} disabled={busy||disabled}
     onChange={e=>setSpeed(e.target.value)}/>
   </StudioField>
  </div>
  <div className="au-stack" role="list" aria-label="Functional modules">
   {shown.map(m=><div key={m.socketId} role="listitem" className="au-row">
    <strong>{m.socketId}</strong> <StudioBadge>{m.kind}</StudioBadge> <StudioBadge>{state(m)}</StudioBadge>
    <meter min={0} max={1000} value={m.permille} aria-label={m.socketId+' opening'}/> <small>{(m.permille/10).toFixed(1)}%</small>
    {m.passable!==undefined&&<small>{m.passable?'passable':'blocked'}</small>}
    {m.navigable!==undefined&&<small>{m.navigable?'nav path':'no nav path'}</small>}
    <StudioButton size="sm" disabled={busy||disabled||!recipe} onClick={()=>command(m.socketId,'open')}>Open</StudioButton>
    <StudioButton size="sm" disabled={busy||disabled||!recipe} onClick={()=>command(m.socketId,'close')}>Close</StudioButton>
    <StudioButton size="sm" disabled={busy||disabled||!recipe} onClick={()=>command(m.socketId,'toggle')}>Toggle</StudioButton>
   </div>)}
  </div>
  {sim&&sim.timeline.length>0&&<StudioField label={'Timeline tick '+(frame?.tick??0)} htmlFor="abg-modules-cursor">
   <input id="abg-modules-cursor" type="range" min={0} max={sim.timeline.length-1} value={Math.min(cursor,sim.timeline.length-1)}
    onChange={e=>setCursor(Number(e.target.value))}/>
  </StudioField>}
  {sim&&<small>{script.length} command(s) · {sim.events.length} event(s) · replay {sim.replay?.rerunMatches&&sim.replay?.snapshotRestoreMatches?'matches':'MISMATCH'} · checksum {sim.finalChecksum}</small>}
  {sim&&sim.events.length>0&&<ul aria-label="Module events">{sim.events.slice(-24).map((e,i)=><li key={i}><small>tick {e.tick}: {e.socketId} {e.event} ({(e.permille/10).toFixed(1)}%)</small></li>)}</ul>}
  <div className="au-row">
   <StudioButton size="sm" variant="secondary" disabled={busy||!script.length} onClick={()=>{const next=script.slice(0,-1);setScript(next);void run(next);}}>Undo last command</StudioButton>
   <StudioButton size="sm" variant="secondary" disabled={busy||!script.length} onClick={()=>{setScript([]);void run([]);}}>Clear script</StudioButton>
  </div>
  <StudioField label="Live play session scene ID" htmlFor="abg-modules-scene">
   <StudioInput id="abg-modules-scene" value={scene} onChange={e=>setScene(e.target.value.replace(/[^0-9]/g,''))}/>
  </StudioField>
  <StudioButton size="sm" variant="secondary" onClick={()=>setLiveOn(v=>!v)}>{liveOn?'Stop live view':'Watch live play session'}</StudioButton>
  {liveOn&&live&&<div className="au-stack" aria-label="Live modules">{rows(live.modules).map(m=><small key={m.socketId}>{m.socketId} · {m.kind} · {state(m)} · {(m.permille/10).toFixed(1)}%{m.traversable?' · traversable':''}</small>)}</div>}
  {liveOn&&lift&&<div className="au-stack" aria-label="Imported lift live state">
   <strong>Imported lift · {String(lift.feature??'')}</strong>
   {lift.available!==true?<StudioAlert tone="warning">Committed lift state unavailable (graph update, recovery or scene inactive).</StudioAlert>:<>
    <div className="au-row"><StudioBadge>{String(lift.phase??'unknown')}</StudioBadge>
     <small>Floor {floorLabel(lift.currentFloor)} → {floorLabel(lift.targetFloor)} / {String(lift.floorCount??'—')}</small>
    </div>
    <div className="au-row"><small>Passengers: {String(lift.passengerCount??'—')}</small>
     <small>Queued trips: {String(lift.queuedTrips??'—')}</small></div>
    <small>Cabin elevation: {typeof lift.platformYmm==='number'?(lift.platformYmm/1000).toFixed(3)+' m':'—'} · revision {String(lift.revision??'—')}</small>
    <details><summary>Committed authored nodes</summary>
     <div className="au-stack">{Array.isArray(lift.nodes)&&lift.nodes.filter(object).slice(0,82).map(n=>
      <small key={String(n.id)}>{String(n.id)} · {Array.isArray(n.translationM)?n.translationM.map(v=>typeof v==='number'?v.toFixed(3):'—').join(', '):'—'} m
       {typeof n.openFraction==='number'&&n.openFraction>0?' · '+Math.round(n.openFraction*100)+'% open':''}</small>)}</div>
    </details>
   </>}
  </div>}
 </StudioSection>;
}
