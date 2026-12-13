import { useEffect, useId, useRef, useState } from 'react';
import { invoke } from '../bridge';
import type { StudioMarkupPoint, StudioMarkupResult, StudioMarkupScope, StudioMarkupStroke, StudioMarkupTool, StudioMarkupObjectField, StudioMarkupObjectDraft, StudioMarkupObjectTransaction, StudioMarkupHistoryEntry } from '../types';
import { StudioAlert, StudioButton, StudioField, StudioInput, StudioTextarea, StudioSelect, createPanelInput } from '../ui';
import type { PanelInputEvent } from '../ui';
import { gameMarkupPoint } from './gameMarkupGeometry';
import { MarkupPollFence, markupFrameKey } from './markupFrameLifecycle';
import { MARKUP_NOTE_MAX_BYTES, markupBadgePoint, markupHasInstruction, markupNoteValid, markupWireStrokes } from './markupNotes';
import './GameMarkup.css';

type Tool=StudioMarkupTool|'redact';
type Frame={epoch:string;serial:string;tick?:string;revision?:string;width:number;height:number;image:string};
type Preview={previewId:string;text:string;image:string;inspectCandidates:string[]};
type DraftStroke={tool:Tool;points:StudioMarkupPoint[]};
type Props={scope:StudioMarkupScope;surface?:'game'|'scene';onReady:(ready:boolean)=>void;onClosed:()=>void;onError:(error:string)=>void;onClose:()=>void};

function frameFrom(v:StudioMarkupResult,surface:'game'|'scene'):Frame {
  if(!v.active||!v.ready||!v.epoch||!v.serial||(surface==='game'?!v.tick:!v.revision)||!v.image?.startsWith('data:image/png;base64,')||
    !Number.isInteger(v.width)||!Number.isInteger(v.height)||!v.width||!v.height||
    v.width<1||v.height<1||v.width>1280||v.height>1280)throw Error('Invalid native MARKUP frame');
  return {epoch:v.epoch,serial:v.serial,tick:v.tick,revision:v.revision,width:v.width,height:v.height,image:v.image};
}
function markGraphic(s:DraftStroke,f:Frame,key:number,arrowId:string) {
  const first=s.points[0],last=s.points[s.points.length-1];
  const x=first[0]*f.width,y=first[1]*f.height,X=last[0]*f.width,Y=last[1]*f.height;
  if(s.tool==='redact')return <rect key={key} className="game-markup__redaction" x={Math.min(x,X)} y={Math.min(y,Y)} width={Math.abs(X-x)} height={Math.abs(Y-y)}/>;
  if(s.tool==='rectangle')return <rect key={key} x={Math.min(x,X)} y={Math.min(y,Y)} width={Math.abs(X-x)} height={Math.abs(Y-y)} vectorEffect="non-scaling-stroke"/>;
  if(s.tool==='ellipse')return <ellipse key={key} cx={(x+X)/2} cy={(y+Y)/2} rx={Math.abs(X-x)/2} ry={Math.abs(Y-y)/2} vectorEffect="non-scaling-stroke"/>;
  if(s.tool==='arrow')return <line key={key} x1={x} y1={y} x2={X} y2={Y} markerEnd={'url(#'+arrowId+')'} vectorEffect="non-scaling-stroke"/>;
  return <polyline key={key} points={s.points.map(p=>p[0]*f.width+','+p[1]*f.height).join(' ')} vectorEffect="non-scaling-stroke"/>;
}
export default function GameMarkup({scope,surface='game',onReady,onClosed,onError,onClose}:Props) {
  const method=surface==='scene'?'studio.sceneMarkup':'studio.gameMarkup';
  const [frame,setFrame]=useState<Frame|null>(null);
  const frameRef=useRef<Frame|null>(null);
  const replaceFrame=(value:Frame|null)=>{frameRef.current=value;setFrame(value);};
  const [tool,setTool]=useState<Tool>('rectangle');
  const [strokes,setStrokes]=useState<StudioMarkupStroke[]>([]);
  const [redactions,setRedactions]=useState<[StudioMarkupPoint,StudioMarkupPoint][]>([]);
  const [comment,setComment]=useState(''),[terms,setTerms]=useState('');
  const [active,setActive]=useState<DraftStroke|null>(null);
  const [preview,setPreview]=useState<Preview|null>(null);
  const [history,setHistory]=useState<StudioMarkupHistoryEntry[]|null>(null);
  const [archived,setArchived]=useState<{id:string;surface:string;text:string;image:string;finalImage?:string}|null>(null);
  const [inspection,setInspection]=useState<{ref:string;text:string;fields:StudioMarkupObjectField[]}|null>(null);
  const [fieldIndex,setFieldIndex]=useState(''),[proposed,setProposed]=useState('');
  const [objectDraft,setObjectDraft]=useState<StudioMarkupObjectDraft|null>(null);
  const [reviewId,setReviewId]=useState('');
  const [scopeAvailable,setScopeAvailable]=useState(false);
  const [outcomeAvailable,setOutcomeAvailable]=useState(false);
  const [outcomeFrameAvailable,setOutcomeFrameAvailable]=useState(false);
  const [comparisonReview,setComparisonReview]=useState<{id:string;serial:string;before:string;final:string}|null>(null);
  const [transaction,setTransaction]=useState<StudioMarkupObjectTransaction|null>(null);
  const [beforeFrame,setBeforeFrame]=useState<Frame|null>(null);
  const [comparedDraft,setComparedDraft]=useState<StudioMarkupObjectDraft|null>(null);
  const [verifiedFrameKey,setVerifiedFrameKey]=useState<string|null>(null);
  const clearObjectReview=()=>{setObjectDraft(null);setReviewId('');};
  const clearDraft=()=>{setFieldIndex('');setProposed('');clearObjectReview();};
  const nativeStatus=(result:StudioMarkupResult)=>{
    setScopeAvailable(result.objectScopeAvailable===true);
    setOutcomeAvailable(result.objectOutcomeAvailable===true);
    setOutcomeFrameAvailable(result.objectOutcomeFrameAvailable===true);
    if(!result.objectOutcomeFrameAvailable)setComparisonReview(null);
    const tx=result.objectTransaction?.active===true?result.objectTransaction:null;
    setTransaction(tx);
    setVerifiedFrameKey(tx?.acceptAvailable&&result.ready?markupFrameKey(result):null);
    if(!tx){setBeforeFrame(null);setComparedDraft(null);}
    // Keep recovery controls visible even when the native readback failed.
    if(tx?.refreshFailed||tx?.state==='recovery')callbacks.current.onReady(true);
  };
  const [error,setError]=useState(''),[message,setMessage]=useState(''),[rpcWorking,setWorking]=useState(false);
  const [drawingPending,setDrawingPending]=useState(false);
  const drawingPendingRef=useRef(false),drawingSvg=useRef<SVGSVGElement|null>(null);
  const working=rpcWorking||drawingPending;
  const drag=useRef<{stroke:DraftStroke}|null>(null);
  const live=useRef(false),work=useRef(false),refreshing=useRef(false);
  const pollFence=useRef(new MarkupPollFence());
  const beginWork=()=>{pollFence.current.invalidate();work.current=true;setWorking(true);};
  const [refreshAvailable,setRefreshAvailable]=useState(false);
  const callbacks=useRef({onReady,onClosed,onError});callbacks.current={onReady,onClosed,onError};
  const id=useId(),arrowId='markup-arrow-'+id.replace(/[^a-zA-Z0-9_-]/g,'');
  useEffect(()=>{
    live.current=true;
    let stopped=false,inFlight=false;
    const poll=async()=>{
      if(stopped||inFlight||refreshing.current||work.current)return;
      const token=pollFence.current.token();
      const current=()=>!stopped&&!work.current&&pollFence.current.accepts(token);
      inFlight=true;
      try{
        const result=await invoke(method,{...scope,action:'status'});
        if(!current())return;
        setRefreshAvailable(surface==='game'&&result.refreshAvailable===true);
        if(surface==='game')nativeStatus(result);
        if(!result.active){if(result.error)callbacks.current.onError(result.error);callbacks.current.onClosed();return;}
        if(result.error)callbacks.current.onError(result.error);
        if(!result.ready&&frameRef.current){
          drag.current=null;setActive(null);setStrokes([]);setRedactions([]);setComment('');
          replaceFrame(null);setPreview(null);setInspection(null);setComparisonReview(null);clearDraft();
          callbacks.current.onReady(result.objectTransaction?.refreshFailed===true||result.objectTransaction?.state==='recovery');
        }
        if(result.ready){
          const key=markupFrameKey(result);
          if(!key)throw Error('Native MARKUP status is missing frame identity');
          if(key===markupFrameKey(frameRef.current))return;
          const value=frameFrom(await invoke(method,{...scope,action:'frame'}),surface);
          if(!current())return;
          if(markupFrameKey(value)!==key)throw Error('Native frame changed during readback');
          if(frameRef.current){drag.current=null;setActive(null);setStrokes([]);setRedactions([]);setComment('');setPreview(null);setInspection(null);setComparisonReview(null);clearDraft();}
          replaceFrame(value);callbacks.current.onReady(true);
        }
      }catch(e){if(current())callbacks.current.onError(String(e));}
      finally{inFlight=false;}
    };
    void poll();const timer=window.setInterval(()=>void poll(),600);
    return ()=>{stopped=true;live.current=false;window.clearInterval(timer);};
  },[scope,method,surface]);
  const invalidate=()=>{setComparisonReview(null);setPreview(null);setInspection(null);clearDraft();setMessage('');setError('');};
  const drawingEnabled=!!frame&&!transaction&&!beforeFrame;
  const drawingLatest=useRef({frame,drawingEnabled,tool,strokes,redactions,invalidate});
  drawingLatest.current={frame,drawingEnabled,tool,strokes,redactions,invalidate};
  useEffect(()=>{
    const svg=drawingSvg.current;
    if(!svg||!frame||!drawingEnabled)return;
    let attached=true,geometry=svg.getBoundingClientRect();
    const current=()=>attached&&live.current&&drawingLatest.current.frame===frame&&
      drawingLatest.current.drawingEnabled&&frameRef.current===frame;
    const cancelDraft=()=>{drag.current=null;setActive(null);};
    const receive=(events:PanelInputEvent[])=>{
      if(!current())return;
      if(work.current){cancelDraft();return;}
      const rect=svg.getBoundingClientRect();
      if(rect.width!==geometry.width||rect.height!==geometry.height){
        geometry=rect;input.cancel();return;
      }
      const point=(e:PanelInputEvent,clamp:boolean)=>gameMarkupPoint(
        {left:0,top:0,width:geometry.width,height:geometry.height},frame.width,frame.height,e.x,e.y,clamp);
      const appendPoint=(e:PanelInputEvent)=>{
        const d=drag.current,p=point(e,true);if(!d||!p)return;
        const last=d.stroke.points[d.stroke.points.length-1];
        if(last[0]===p[0]&&last[1]===p[1])return;
        const points=d.stroke.tool==='pen'?(d.stroke.points.length<1024?[...d.stroke.points,p]:d.stroke.points):[d.stroke.points[0],p];
        d.stroke={tool:d.stroke.tool,points};setActive(d.stroke);
      };
      for(const event of events){
        if(event.kind==='dragCancel'||event.kind==='cancel'){cancelDraft();continue;}
        if(event.kind==='dragStart'){
          const latest=drawingLatest.current,p=point(event,false);
          if(!p||drag.current||(latest.tool==='redact'?latest.redactions.length>=32:latest.strokes.length>=128))continue;
          latest.invalidate();
          const stroke={tool:latest.tool,points:[p]};drag.current={stroke};setActive(stroke);
        }else if(event.kind==='drag')appendPoint(event);
        else if(event.kind==='dragEnd'&&drag.current){
          appendPoint(event);const s=drag.current.stroke;cancelDraft();
          const a=s.points[0],b=s.points[s.points.length-1];if(s.points.length<2)continue;
          if(s.tool==='redact'){
            if(a[0]!==b[0]&&a[1]!==b[1])setRedactions(v=>v.length<32?[...v,[a,b]]:v);
          }else if(s.points.some(p=>p[0]!==a[0]||p[1]!==a[1])){
            const completed:StudioMarkupStroke={tool:s.tool,points:s.points};
            setStrokes(v=>v.length<128?[...v,completed]:v);
          }
        }
      }
    };
    const input=createPanelInput(async(_method,{samples})=>{
      const result=await invoke(method,{...scope,action:'drawingInput',frameEpoch:frame.epoch,serial:frame.serial,samples});
      if(!result.active||!result.ready||result.epoch!==frame.epoch||result.serial!==frame.serial||
         result.lease!==scope.lease||!Array.isArray(result.drawingEvents))throw Error('Native MARKUP drawing frame changed');
      return {events:result.drawingEvents,focused:result.drawingFocused};
    },{
      panel:'markup',viewport:surface,gestureOnly:true,onEvents:receive,
      onCancel:()=>{if(current())cancelDraft();},
      onPending:pending=>{if(attached){drawingPendingRef.current=pending;setDrawingPending(pending);}},
      onError:e=>{if(current()){cancelDraft();setError(String(e));}}
    });
    const detach=input.attach(svg);
    const observer=typeof ResizeObserver==='undefined'?null:new ResizeObserver(()=>{
      const rect=svg.getBoundingClientRect();
      if(rect.width!==geometry.width||rect.height!==geometry.height){geometry=rect;input.cancel();}
    });
    observer?.observe(svg);
    return ()=>{
      attached=false;observer?.disconnect();detach();drag.current=null;
      drawingPendingRef.current=false;if(live.current){setActive(null);setDrawingPending(false);}
    };
  },[scope,method,surface,frame,drawingEnabled]);
  const notesValid=strokes.every(s=>markupNoteValid(s.note??''));
  const setNote=(index:number,note:string)=>{invalidate();setStrokes(v=>v.map((s,i)=>i===index?{...s,note}:s));};
  const review=async()=>{
    if(!frame||work.current||drawingPendingRef.current||drag.current||!markupHasInstruction(strokes,comment)||!notesValid||!strokes.length)return;
    beginWork();invalidate();
    try{
      const r=await invoke(method,{...scope,action:'preview',draft:{epoch:frame.epoch,serial:frame.serial,strokes:markupWireStrokes(strokes),comment,redactions,terms}});
      if(!r.previewId||typeof r.text!=='string'||!r.image?.startsWith('data:image/png;base64,'))throw Error('Invalid native export preview');
      const inspectCandidates=surface==='game'&&Array.isArray(r.inspectCandidates)?r.inspectCandidates.filter(v=>typeof v==='string'&&/^[0-9]{1,20}$/.test(v)).slice(0,32):[];
      if(live.current)setPreview({previewId:r.previewId,text:r.text,image:r.image,inspectCandidates});
    }catch(e){if(live.current)setError(String(e));}
    finally{work.current=false;if(live.current)setWorking(false);}
  };
  const copy=async(action:'copyText'|'copyImage'|'historySave')=>{
    if(!preview||work.current||drawingPendingRef.current) return;beginWork();setError('');setMessage('');
    try{const r=await invoke(method,{...scope,action,previewId:preview.previewId});
      if(live.current){setMessage(r.message||'Native result unavailable');if(action==='historySave')setHistory(null);}
    }catch(e){if(live.current)setError(String(e));}
    finally{work.current=false;if(live.current)setWorking(false);}
  };
  const reviewOutcome=async()=>{
    if(surface!=='game'||work.current||drawingPendingRef.current||drag.current||transaction||!outcomeFrameAvailable||!frame)return;
    const serial=frame.serial;
    beginWork();setError('');setMessage('');setComparisonReview(null);
    try{
      const result=await invoke('studio.gameMarkup',{...scope,action:'historyReviewOutcome',serial,redactions});
      if(!result.outcomeReviewId||result.serial!==serial||
         !result.image?.startsWith('data:image/png;base64,')||
         !result.finalImage?.startsWith('data:image/png;base64,'))
        throw Error('Verified comparison review unavailable');
      if(live.current)setComparisonReview({id:result.outcomeReviewId,serial,before:result.image,final:result.finalImage});
    }catch(e){if(live.current)setError(String(e));}
    finally{work.current=false;if(live.current)setWorking(false);}
  };
  const saveOutcome=async(mode:'metadata'|'comparison')=>{
    if(surface!=='game'||work.current||drawingPendingRef.current||drag.current||transaction||!outcomeAvailable)return;
    if(mode==='comparison'&&(!outcomeFrameAvailable||!comparisonReview||comparisonReview.serial!==frame?.serial))return;
    beginWork();setError('');setMessage('');
    try{
      const result=await invoke('studio.gameMarkup',{...scope,action:'historySaveOutcome',mode,
        outcomeReviewId:mode==='comparison'?comparisonReview?.id:undefined});
      if(!result.historyId)throw Error('Verified Object archive unavailable');
      if(live.current){setMessage(result.message??'Verified outcome saved');setHistory(null);}
    }catch(e){if(live.current)setError(String(e));}
    finally{work.current=false;if(live.current)setWorking(false);}
  };
  const historyAction=async(action:'historyList'|'historyOpen'|'historyDelete',historyId='')=>{
    if(work.current||drawingPendingRef.current||drag.current||transaction)return;
    beginWork();setError('');setMessage('');
    try{
      if(action==='historyDelete'){
        const result=await invoke('studio.markupHistory',{expectedProject:scope.expectedProject,action,historyId});
        if(live.current&&!result.cancelled){
          setArchived(null);setHistory(v=>v?.filter(row=>row.id!==historyId)??null);setMessage(result.message??'');
        }
        return;
      }
      const result=action==='historyList'?await invoke(method,{...scope,action}):
        await invoke(method,{...scope,action,historyId});
      if(!live.current)return;
      if(action==='historyOpen'){
        if(result.historyId!==historyId||typeof result.text!=='string'||
           !result.image?.startsWith('data:image/png;base64,')||!result.historySurface)
          throw Error('Invalid archived MARKUP record');
        if(result.finalImage!==undefined&&!result.finalImage.startsWith('data:image/png;base64,'))
          throw Error('Invalid archived final MARKUP image');
        setArchived({id:historyId,surface:result.historySurface,text:result.text,image:result.image,finalImage:result.finalImage});
      }else{
        if(!Array.isArray(result.history))throw Error('Local MARKUP history unavailable');
        setHistory(result.history.slice(0,32));setArchived(null);
      }
    }catch(e){if(live.current)setError(String(e));}
    finally{work.current=false;if(live.current)setWorking(false);}
  };
  const inspect=async(ref:string)=>{
    if(surface!=='game'||!preview||work.current||drawingPendingRef.current||!preview.inspectCandidates.includes(ref))return;
    beginWork();setError('');setInspection(null);clearDraft();
    try{
      const r=await invoke('studio.gameMarkup',{...scope,action:'inspect',previewId:preview.previewId,ref});
      if(typeof r.inspection!=='string')throw Error('Native MARKUP inspection unavailable');
      const fields=Array.isArray(r.livePatchFields)?r.livePatchFields.slice(0,128):[];
      if(live.current)setInspection({ref,text:r.inspection,fields});
    }catch(e){if(live.current)setError(String(e));}
    finally{work.current=false;if(live.current)setWorking(false);}
  };
  const chosen=fieldIndex!==''?inspection?.fields[Number(fieldIndex)]:undefined;
  const reviewObjectDraft=async()=>{
    if(surface!=='game'||!preview||!inspection||!frame||!chosen||!proposed.trim()||work.current||drawingPendingRef.current) return;
    beginWork();setError('');clearObjectReview();
    try{
      const r=await invoke('studio.gameMarkup',{...scope,action:'objectDraft',previewId:preview.previewId,
        ref:inspection.ref,component:chosen.component,field:chosen.field,expectedCurrent:chosen.current,proposed});
      const draft=r.objectDraft;
      if(!draft||draft.state!=='draft_only'||draft.epoch!==frame.epoch||draft.serial!==frame.serial||draft.tick!==frame.tick)
        throw Error('Native Object draft unavailable or stale');
      if(live.current){setObjectDraft(draft);setReviewId(typeof r.objectReviewId==='string'?r.objectReviewId:'');setScopeAvailable(r.objectScopeAvailable===true);}
    }catch(e){if(live.current)setError(String(e));}
    finally{work.current=false;if(live.current)setWorking(false);}
  };
  const refresh=async()=>{
    if(surface!=='game'||!frame?.tick||!refreshAvailable||work.current||drawingPendingRef.current||drag.current)return;
    refreshing.current=true;beginWork();setError('');
    try{
      const result=await invoke('studio.gameMarkup',{...scope,action:'refresh',serial:frame.serial,tick:frame.tick});
      if(!result.active||result.ready)throw Error('Native refresh was not admitted');
      if(live.current){
        // Pixel annotations and redactions never transfer to a different frame.
        invalidate();setStrokes([]);setRedactions([]);setActive(null);setComment('');replaceFrame(null);
        setRefreshAvailable(false);callbacks.current.onReady(false);
      }
    }catch(e){if(live.current)setError(String(e));}
    finally{refreshing.current=false;work.current=false;if(live.current)setWorking(false);}
  };
  const objectAction=async(action:'objectPreview'|'objectAccept'|'objectRollback')=>{
    if(surface!=='game'||work.current||drawingPendingRef.current||drag.current)return;
    const patch=transaction?.patchId;
    if(action==='objectPreview'){
      if(!scopeAvailable||!preview||!reviewId||!objectDraft||!frame||transaction)return;
      setBeforeFrame(frame);setComparedDraft(objectDraft);
    }else if(!patch||!transaction||
       (action==='objectAccept'&&(!transaction.acceptAvailable||!scopeAvailable||!frame||verifiedFrameKey!==markupFrameKey(frame)))||
       (action==='objectRollback'&&!transaction.rollbackAvailable))return;
    refreshing.current=true;beginWork();setError('');setMessage('');
    try{
      const result=action==='objectPreview'
        ?await invoke('studio.gameMarkup',{...scope,action,previewId:preview!.previewId,objectReviewId:reviewId})
        :action==='objectAccept'
          ?await invoke('studio.gameMarkup',{...scope,action,patchId:patch!,serial:frame!.serial})
          :await invoke('studio.gameMarkup',{...scope,action,patchId:patch!});
      if(!live.current)return;
      nativeStatus(result);setMessage(result.message??'');
      if(action==='objectPreview')clearObjectReview();
      if(!result.ready){
        invalidate();replaceFrame(null);setStrokes([]);setRedactions([]);setActive(null);setComment('');
        callbacks.current.onReady(result.objectTransaction?.refreshFailed===true||result.objectTransaction?.state==='recovery');
      }
    }catch(e){
      if(live.current){
        setError(String(e));clearObjectReview();
        // Native publication may have happened even if the request failed.
        // Query status before offering any further mutation.
        try{
          const status=await invoke('studio.gameMarkup',{...scope,action:'status'});
          if(live.current){nativeStatus(status);if(!status.ready){replaceFrame(null);callbacks.current.onReady(status.objectTransaction?.refreshFailed===true||status.objectTransaction?.state==='recovery');}}
        }catch{/* polling will retry; never infer that a failed call restored the world */}
      }
    }finally{refreshing.current=false;work.current=false;if(live.current)setWorking(false);}
  };
  if(transaction||beforeFrame){
    const recovery=transaction?.refreshFailed||transaction?.state==='recovery';
    return <section className="game-markup" data-native-overlay role="region" aria-label="Local Object transaction">
      <div className="game-markup__toolbar au-row">
        <strong>MARKUP · Local Object transaction</strong>
        <StudioButton disabled={working} onClick={onClose}>Close / restore</StudioButton>
      </div>
      <StudioAlert tone={recovery?'danger':undefined}>{recovery
        ?'Verified presentation failed. Roll back if available, or Stop the game to retire the old simulation.'
        :transaction?.state==='restoring'?'Restoring and verifying the original simulation.':transaction?.acceptAvailable?'Review the verified new frame before accepting.':'Waiting for native confirmation or verified readback.'}</StudioAlert>
      {comparedDraft&&<span>{comparedDraft.target} · {comparedDraft.before} → {comparedDraft.proposed}</span>}
      <div className="game-markup__comparison">
        {beforeFrame&&<figure><figcaption>Before · tick {beforeFrame.tick}</figcaption><img src={beforeFrame.image} alt="Local frame before change"/></figure>}
        {transaction?.acceptAvailable&&frame&&markupFrameKey(frame)===verifiedFrameKey&&<figure><figcaption>After · tick {frame.tick}</figcaption><img src={frame.image} alt="Verified local frame after change"/></figure>}
      </div>
      <div className="au-row">
        <StudioButton variant="primary" disabled={working||!scopeAvailable||!transaction?.acceptAvailable||!frame||markupFrameKey(frame)!==verifiedFrameKey} onClick={()=>void objectAction('objectAccept')}>Accept</StudioButton>
        <StudioButton disabled={working||!transaction?.rollbackAvailable} onClick={()=>void objectAction('objectRollback')}>Rollback</StudioButton>
      </div>
      <span>Comparison images stay in this local panel and are not exported or sent to an agent.</span>
      {error&&<StudioAlert tone="danger">{error}</StudioAlert>}
      {message&&<StudioAlert>{message}</StudioAlert>}
    </section>;
  }
  if(!frame)return null;
  return <section className="game-markup" data-native-overlay role="region" aria-label={surface==='scene'?'Scene frame markup':'Game frame markup'}>
    <div className="game-markup__toolbar au-row">
      <strong>MARKUP · {surface==='scene'?'revision '+frame.revision:'tick '+frame.tick}</strong>
      {(['pen','rectangle','ellipse','arrow','redact'] as const).map(t=>
        <StudioButton key={t} size="sm" variant={tool===t?'primary':'secondary'} aria-pressed={tool===t}
          disabled={working||!!active} onClick={()=>setTool(t)}>{t==='redact'?'Redact':t[0].toUpperCase()+t.slice(1)}</StudioButton>)}
      <StudioButton size="sm" disabled={working||!!active||!strokes.length} onClick={()=>{invalidate();setStrokes(v=>v.slice(0,-1));}}>Undo mark</StudioButton>
      <StudioButton size="sm" disabled={working||!!active||!redactions.length} onClick={()=>{invalidate();setRedactions(v=>v.slice(0,-1));}}>Undo redaction</StudioButton>
      {surface==='game'&&<StudioButton size="sm" disabled={working||!!active||!refreshAvailable} onClick={()=>void refresh()}>Refresh frame (clears marks)</StudioButton>}
      {surface==='game'&&outcomeAvailable&&<StudioButton size="sm" disabled={working||!!active} onClick={()=>void saveOutcome('metadata')}>Save outcome (before only)</StudioButton>}
      {surface==='game'&&outcomeFrameAvailable&&<StudioButton size="sm" disabled={working||!!active} onClick={()=>void reviewOutcome()}>Review Before / Final</StudioButton>}
      <StudioButton size="sm" disabled={working||!!active} onClick={()=>void historyAction('historyList')}>Local history</StudioButton>
      <StudioButton size="sm" disabled={working} onClick={onClose}>Close</StudioButton>
    </div>
    <div className="game-markup__image">
      <svg ref={drawingSvg} tabIndex={0} viewBox={'0 0 '+frame.width+' '+frame.height} preserveAspectRatio="xMidYMid meet" aria-label="Captured native frame, draw to annotate">
        <defs><marker id={arrowId} markerWidth="7" markerHeight="7" refX="6" refY="3" orient="auto-start-reverse"><path className="game-markup__arrow" d="M0 0 L6 3 L0 6 Z"/></marker></defs>
        <image href={frame.image} width={frame.width} height={frame.height} preserveAspectRatio="none"/>
        <g className="game-markup__marks">
          {strokes.map((s,i)=>markGraphic(s,frame,i,arrowId))}
        </g>
        <g className="game-markup__badges" aria-hidden="true">
          {strokes.map((s,i)=>{const [u,v]=markupBadgePoint(s.points);const r=Math.max(8,Math.min(frame.width,frame.height)*0.022);
            const cx=Math.max(r,Math.min(frame.width-r,u*frame.width)),cy=Math.max(r,Math.min(frame.height-r,v*frame.height));
            return <g key={i}><circle cx={cx} cy={cy} r={r}/><text x={cx} y={cy} fontSize={r*1.15} textAnchor="middle" dominantBaseline="central">{i+1}</text></g>;})}
        </g>
        <g className="game-markup__marks">
          {redactions.map((p,i)=>markGraphic({tool:'redact',points:p},frame,128+i,arrowId))}
          {active&&markGraphic(active,frame,200,arrowId)}
        </g>
      </svg>
    </div>
    <div className="game-markup__details au-stack">
      {strokes.length>0&&<div className="game-markup__notes au-stack" role="group" aria-label="Mark notes">
        {strokes.map((s,i)=>{const note=s.note??'';const bad=!markupNoteValid(note);
          return <div key={i} className="game-markup__note au-row">
            <span className="game-markup__note-badge" aria-hidden="true">{i+1}</span>
            <StudioInput id={id+'-note-'+i} aria-label={'Note for mark '+(i+1)} aria-invalid={bad||undefined} value={note} disabled={working}
              maxLength={MARKUP_NOTE_MAX_BYTES} onChange={e=>setNote(i,e.target.value)} placeholder={'What to do at mark '+(i+1)+'?'}/>
          </div>;})}
      </div>}
      <StudioField label="Comment" htmlFor={id+'-comment'}>
        <StudioTextarea id={id+'-comment'} value={comment} disabled={working} maxLength={8192} rows={2}
          onChange={e=>{invalidate();setComment(e.target.value);}} placeholder="Overall comment (optional when marks have notes)"/>
      </StudioField>
      <StudioField label="Scrub words (comma-separated)" htmlFor={id+'-terms'}>
        <StudioInput id={id+'-terms'} value={terms} disabled={working} maxLength={4096}
          onChange={e=>{invalidate();setTerms(e.target.value);}} placeholder="Names or project terms to redact"/>
      </StudioField>
      <div className="au-row">
        <StudioButton variant="primary" loading={working} disabled={working||!!active||!strokes.length||!markupHasInstruction(strokes,comment)||!notesValid||new TextEncoder().encode(comment).length>8192} onClick={()=>void review()}>Review export</StudioButton>
        <span>{strokes.length}/128 marks · {redactions.length}/32 redactions</span>
      </div>
      {error&&<StudioAlert tone="danger">{error}</StudioAlert>}
      {message&&<StudioAlert>{message}</StudioAlert>}
      {surface==='game'&&outcomeFrameAvailable&&<StudioAlert>For a comparison archive, select Redact and draw new masks on the final frame if needed, then Review Before / Final. Original masks are not copied automatically.</StudioAlert>}
      {comparisonReview&&comparisonReview.serial===frame.serial&&outcomeFrameAvailable&&<div className="au-stack">
        <StudioAlert>Review both images for confidential content. Save comparison writes exactly these two reviewed images locally; it does not send them to an agent.</StudioAlert>
        <div className="game-markup__comparison">
          <figure><figcaption>Before · reviewed annotation</figcaption><img src={comparisonReview.before} alt="Reviewed redacted before image"/></figure>
          <figure><figcaption>Final · verified result or restored frame</figcaption><img src={comparisonReview.final} alt="Reviewed redacted final image"/></figure>
        </div>
        <StudioButton disabled={working||!!active} onClick={()=>void saveOutcome('comparison')}>Save reviewed comparison</StudioButton>
      </div>}
      {history&&<div className="au-stack">
        <div className="au-row"><strong>Saved local feedback</strong><StudioButton size="sm" disabled={working} onClick={()=>{setHistory(null);setArchived(null);}}>Hide history</StudioButton></div>
        <StudioAlert>Archived records are read-only and do not restore the world or current annotation.</StudioAlert>
        {!history.length&&<span>No saved feedback for this project.</span>}
        {history.map(row=><div key={row.id} className="au-stack">
          <span>{row.surface} · {row.id.slice(0,8)} · {row.summary}</span>
          <div className="au-row">
            <StudioButton size="sm" disabled={working||row.surface==='invalid'} onClick={()=>void historyAction('historyOpen',row.id)}>Open</StudioButton>
            <StudioButton size="sm" disabled={working} onClick={()=>void historyAction('historyDelete',row.id)}>Delete local record</StudioButton>
          </div>
        </div>)}
        {archived&&<div className="au-stack">
          <strong>Archived {archived.surface} feedback · {archived.id.slice(0,8)}</strong>
          {archived.finalImage?<div className="game-markup__comparison">
            <figure><figcaption>Before</figcaption><img src={archived.image} alt="Archived redacted before image"/></figure>
            <figure><figcaption>Final verified frame</figcaption><img src={archived.finalImage} alt="Archived redacted final image"/></figure>
          </div>:<img className="game-markup__preview" src={archived.image} alt="Archived reviewed redacted MARKUP"/>}
          <StudioTextarea readOnly value={archived.text} rows={8}/>
        </div>}
      </div>}
      {preview&&<>
        <StudioAlert>Review the exact exported image and text. Copying is local and does not send anything to an agent.</StudioAlert>
        <img className="game-markup__preview" src={preview.image} alt="Redacted annotated export preview"/>
        {surface==='game'&&<div className="au-stack">
          <strong>Marked ECS objects · local read-only</strong>
          <StudioAlert>Opaque candidates only, with no possible RmlUi bounds overlap. Other HUD, transparency and equal-depth ownership are not certified. Choose explicitly; no selection or edit is applied.</StudioAlert>
          {preview.inspectCandidates.length?<div className="au-row">
            {preview.inspectCandidates.map(ref=><StudioButton key={ref} size="sm" disabled={working} aria-pressed={inspection?.ref===ref} onClick={()=>void inspect(ref)}>Inspect {ref}</StudioButton>)}
          </div>:<span>No eligible candidates. Review again if GPU evidence is still pending.</span>}
          {inspection&&<>
            <StudioField label={'Entity '+inspection.ref} htmlFor={id+'-inspection'}>
              <StudioTextarea id={id+'-inspection'} readOnly value={inspection.text} rows={10}/>
            </StudioField>
            <strong>LivePatch Object · {scopeAvailable?'local Debug preview':'draft only'}</strong>
            <StudioAlert>{scopeAvailable?'Review a proposed value, then explicitly confirm in the native Studio dialog. This changes only the paused local simulation.':'Local publication is unavailable in this build or session. Review a proposed value locally; nothing is applied or sent.'}</StudioAlert>
            {inspection.fields.length?<StudioField label="Registered field" htmlFor={id+'-live-field'}>
              <StudioSelect id={id+'-live-field'} value={fieldIndex} disabled={working} onChange={e=>{
                const next=e.target.value;setFieldIndex(next);clearObjectReview();setError('');
                setProposed(next===''?'':inspection.fields[Number(next)]?.current??'');
              }}>
                <option value="">Choose field</option>
                {inspection.fields.map((field,i)=><option key={i} value={String(i)}>{field.component}.{field.field} ({field.kind})</option>)}
              </StudioSelect>
            </StudioField>:<span>No readable registered LiveEdit fields for this object.</span>}
            {chosen&&<>
              <span>Current: {chosen.current}</span>
              <StudioField label={chosen.kind==='vec3'?'Proposed [x,y,z]':'Proposed value'} htmlFor={id+'-live-value'}>
                <StudioInput id={id+'-live-value'} value={proposed} maxLength={128} disabled={working}
                  onChange={e=>{setProposed(e.target.value);clearObjectReview();setError('');}}/>
              </StudioField>
              <StudioButton disabled={working||!proposed.trim()} onClick={()=>void reviewObjectDraft()}>Review Object draft</StudioButton>
            </>}
            {objectDraft&&<>
              <StudioAlert>Parsed by the Object patch reader. No change has been applied yet.</StudioAlert>
              {scopeAvailable&&<StudioButton variant="primary" disabled={working||!reviewId||!refreshAvailable} onClick={()=>void objectAction('objectPreview')}>Preview local change</StudioButton>}
              <span>{objectDraft.target} · {objectDraft.before} → {objectDraft.proposed}</span>
              <StudioField label="Unsigned Object payload (local)" htmlFor={id+'-live-payload'}>
                <StudioTextarea id={id+'-live-payload'} readOnly value={objectDraft.payload} rows={4}/>
              </StudioField>
            </>}
          </>}
        </div>}
        <StudioField label="Agent task" htmlFor={id+'-export'}>
          <StudioTextarea id={id+'-export'} readOnly value={preview.text} rows={5}/>
        </StudioField>
        <div className="au-row">
          <StudioButton disabled={working} onClick={()=>void copy('copyText')}>Copy text</StudioButton>
          <StudioButton disabled={working} onClick={()=>void copy('copyImage')}>Copy image</StudioButton>
          <StudioButton disabled={working} onClick={()=>void copy('historySave')}>Save local feedback</StudioButton>
        </div>
      </>}
    </div>
  </section>;
}
