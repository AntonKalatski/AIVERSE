import { useEffect, useRef, useState } from 'react';
import { invoke } from '../bridge';
import type { StudioMarkupHistoryEntry, StudioMarkupHistoryResult, StudioMarkupAgentRun, StudioMarkupVisualVerdict, StudioMarkupRecheckProvenance, StudioMarkupRetentionKind } from '../types';
import { StudioAlert, StudioButton, StudioEmptyState, StudioField, StudioInput, StudioSelect, StudioTextarea } from '../ui';
import { filterMarkupHistory, eligibleMarkupRecheck, type MarkupArchiveFilter } from './markupHistoryFilter';
import './MarkupHistoryPanel.css';

type OpenRecord={id:string;surface:'game'|'scene';text:string;image:string;finalImage?:string};
type Action='historyOpen'|'historyDelete'|'historyCopyText'|'historyExport'|'historyAgentReview'|'historyAgentRuns';
type AgentReview={recordId:string;id:string;prompt:string};
type VisualDraft={runId:string;captureId:string;verdict:StudioMarkupVisualVerdict;
  review?:{id:string;image:string;text:string;provenance:StudioMarkupRecheckProvenance}};
const isId=(value:unknown):value is string=>typeof value==='string'&&/^[0-9a-f]{64}$/.test(value);
const isImage=(value:unknown):value is string=>typeof value==='string'&&value.startsWith('data:image/png;base64,');
function runLabel(run:StudioMarkupAgentRun):string {
  if(run.running)return 'Running in this Studio';
  switch(run.state){
    case 'prepared':return 'Start not confirmed';
    case 'submitted':return 'Submitted · exit not recorded';
    case 'refused':return 'Start refused';
    case 'exited':return run.exitCode===0?'Process exited (0) · see independent visual verdicts':
      'Process exited ('+String(run.exitCode)+') · review required';
  }
}
function openRecord(result:StudioMarkupHistoryResult,id:string):OpenRecord {
  if(result.historyId!==id||(result.historySurface!=='game'&&result.historySurface!=='scene')||
    typeof result.text!=='string'||!isImage(result.image)||
    (result.finalImage!==undefined&&!isImage(result.finalImage)))
    throw Error('Invalid local MARKUP record');
  return {id,surface:result.historySurface,text:result.text,image:result.image,finalImage:result.finalImage};
}
export default function MarkupHistoryPanel({project,connected,showAgent}:{project:string;connected:boolean;showAgent:()=>void}) {
  const [rows,setRows]=useState<StudioMarkupHistoryEntry[]>([]);
  const [query,setQuery]=useState('');
  const [filter,setFilter]=useState<MarkupArchiveFilter>('all');
  const [record,setRecord]=useState<OpenRecord|null>(null);
  const [agentReview,setAgentReview]=useState<AgentReview|null>(null);
  const [agentClient,setAgentClient]=useState<'codex'|'claude-code'>('codex');
  const [submitted,setSubmitted]=useState(false);
  const [agentRuns,setAgentRuns]=useState<StudioMarkupAgentRun[]>([]);
  const [orphanRuns,setOrphanRuns]=useState<StudioMarkupAgentRun[]|null>(null);
  const [referenceDraft,setReferenceDraft]=useState<{runId:string;url:string}|null>(null);
  const [visualDraft,setVisualDraft]=useState<VisualDraft|null>(null);
  const [journalWarning,setJournalWarning]=useState('');
  const [busy,setBusy]=useState(false),[error,setError]=useState(''),[message,setMessage]=useState('');
  const [loaded,setLoaded]=useState(false);
  const generation=useRef(0);
  const pending=useRef(false);
  useEffect(()=>{
    const token=++generation.current;
    pending.current=false;
    setBusy(false);setRows([]);setRecord(null);setAgentReview(null);setSubmitted(false);setAgentRuns([]);setOrphanRuns(null);setReferenceDraft(null);setVisualDraft(null);setJournalWarning('');setLoaded(false);setError('');setMessage('');
    if(project&&connected){
      pending.current=true;setBusy(true);
      void invoke('studio.markupHistory',{expectedProject:project,action:'historyList'})
        .then(result=>{
          if(token!==generation.current)return;
          if(!Array.isArray(result.history))throw Error('Local MARKUP history unavailable');
          setRows(result.history.slice(0,32).filter(row=>isId(row.id)));
          setLoaded(true);
        })
        .catch(e=>{if(token===generation.current)setError(String(e));})
        .finally(()=>{if(token===generation.current){pending.current=false;setBusy(false);}});
    }
    return ()=>{++generation.current;pending.current=false;};
  },[project,connected]);
  const run=async(action:Action|'historyList',id='')=>{
    if(!project||!connected||pending.current)return;
    if(action!=='historyList'&&!isId(id))return;
    const token=generation.current;
    pending.current=true;setBusy(true);setError('');setMessage('');
    if(action==='historyOpen'){setRecord(null);setAgentRuns([]);setJournalWarning('');}
    if(action==='historyOpen'||action==='historyList'||action==='historyDelete'){setReferenceDraft(null);setVisualDraft(null);setOrphanRuns(null);}
    if(action==='historyOpen'||action==='historyList'||action==='historyDelete'||action==='historyAgentReview'){
      setAgentReview(null);setSubmitted(false);
    }
    try{
      const result=action==='historyList'
        ?await invoke('studio.markupHistory',{expectedProject:project,action})
        :await invoke('studio.markupHistory',{expectedProject:project,action,historyId:id});
      if(token!==generation.current)return;
      if(action==='historyList'){
        if(!Array.isArray(result.history))throw Error('Local MARKUP history unavailable');
        const next=result.history.slice(0,32).filter(row=>isId(row.id));
        setRows(next);setLoaded(true);
        if(record&&!next.some(row=>row.id===record.id&&row.surface!=='invalid')){
          setRecord(null);setAgentRuns([]);setJournalWarning('');
        }
      }else if(action==='historyOpen'||action==='historyAgentRuns'){
        if(result.historyId!==id)throw Error('MARKUP agent run scope changed');
        if(action==='historyOpen')setRecord(openRecord(result,id));
        setAgentRuns(Array.isArray(result.agentRuns)?result.agentRuns.slice(0,128):[]);
        setJournalWarning(result.agentJournalWarning??'');
      }else if(action==='historyAgentReview'){
        if(result.historyId!==id||typeof result.agentReviewId!=='string'||!result.agentReviewId||
           typeof result.agentPrompt!=='string'||!result.agentPrompt||
           new TextEncoder().encode(result.agentPrompt).length>20000)
          throw Error('Invalid MARKUP agent request review');
        setAgentReview({recordId:id,id:result.agentReviewId,prompt:result.agentPrompt});
      }else if(!result.cancelled){
        if(action==='historyDelete'){
          setRows(old=>old.filter(row=>row.id!==id));setRecord(old=>old?.id===id?null:old);
        }
        setMessage(result.message??'');
      }
    }catch(e){if(token===generation.current)setError(String(e));}
    finally{if(token===generation.current){pending.current=false;setBusy(false);}}
  };
  const submitAgent=async()=>{
    if(!project||!connected||pending.current||!record||!agentReview||agentReview.recordId!==record.id)return;
    const token=generation.current,review=agentReview;
    pending.current=true;setBusy(true);setError('');setMessage('');setSubmitted(false);
    try{
      const result=await invoke('studio.markupHistory',{expectedProject:project,action:'historyAgentStart',
        historyId:review.recordId,agentReviewId:review.id,client:agentClient});
      if(token!==generation.current)return;
      if(!result.cancelled){
        if(result.agentSubmitted!==true||result.historyId!==review.recordId||
           typeof result.agentRunId!=='string'||!/^[0-9a-f]{32}$/.test(result.agentRunId))
          throw Error('Agent submission could not be confirmed');
        setSubmitted(true);setMessage(result.message??'Request submitted; verification pending.');
        setJournalWarning(result.agentJournalWarning??'');
        // Status is read back from the journal, never inferred from submission.
        try{
          const next=await invoke('studio.markupHistory',{expectedProject:project,action:'historyAgentRuns',historyId:review.recordId});
          if(token!==generation.current)return;
          if(next.historyId!==review.recordId||!Array.isArray(next.agentRuns))throw Error('Agent journal readback unavailable');
          setAgentRuns(next.agentRuns.slice(0,128));
          setJournalWarning(next.agentJournalWarning??'');
        }catch{if(token===generation.current)setJournalWarning('Agent was submitted; journal refresh failed. Do not retry automatically.');}
      }
    }catch(e){if(token===generation.current){
      setError(String(e));setJournalWarning('Agent start could not be confirmed. Refresh runs and inspect the Agent panel before preparing another request.');
    }}
    finally{if(token===generation.current){setAgentReview(null);pending.current=false;setBusy(false);}}
  };
  const submitReference=async()=>{
    if(!project||!connected||pending.current||!record||!referenceDraft||
       !/^[0-9a-f]{32}$/.test(referenceDraft.runId)||!referenceDraft.url||referenceDraft.url.length>256||
       !agentRuns.some(r=>r.id===referenceDraft.runId&&(r.state==='submitted'||r.state==='exited')))return;
    const token=generation.current,draft=referenceDraft,id=record.id;
    pending.current=true;setBusy(true);setError('');setMessage('');
    try{
      const result=await invoke('studio.markupHistory',{expectedProject:project,action:'historyAgentReference',
        historyId:id,agentRunId:draft.runId,referenceUrl:draft.url});
      if(token!==generation.current||result.cancelled)return;
      if(result.historyId!==id||!Array.isArray(result.agentRuns))throw Error('MARKUP reference readback unavailable; refresh runs before retrying');
      setAgentRuns(result.agentRuns.slice(0,128));setReferenceDraft(null);setMessage(result.message??'');
    }catch(e){if(token===generation.current)setError(String(e));}
    finally{if(token===generation.current){pending.current=false;setBusy(false);}}
  };
  const freshIntent=async(runId:string,cancel=false)=>{
    if(!project||!connected||pending.current||!record)return;
    if(!cancel&&!agentRuns.some(run=>run.id===runId&&run.state==='exited'&&!run.running&&
       (run.freshCaptures?.length??0)<8&&(run.rechecks?.length??0)<8))return;
    const token=generation.current,id=record.id;
    pending.current=true;setBusy(true);setError('');setMessage('');
    try{
      const result=cancel
        ?await invoke('studio.markupHistory',{expectedProject:project,historyId:id,action:'historyRecheckCancel'})
        :await invoke('studio.markupHistory',{expectedProject:project,historyId:id,agentRunId:runId,action:'historyRecheckArm'});
      if(token!==generation.current||result.cancelled)return;
      if(!cancel&&result.historyId!==id)throw Error('Fresh capture intent scope changed');
      setMessage(result.message??'');setVisualDraft(null);
    }catch(e){if(token===generation.current)setError(String(e));}
    finally{if(token===generation.current){pending.current=false;setBusy(false);}}
  };
  const refreshOrphans=async()=>{
    if(!project||!connected||pending.current)return;
    const token=generation.current;
    pending.current=true;setBusy(true);setError('');setMessage('');
    try{
      const result=await invoke('studio.markupHistory',{expectedProject:project,action:'historyOrphanRuns'});
      if(token!==generation.current)return;
      if(!Array.isArray(result.orphanRuns))throw Error('Local orphan journal list unavailable');
      setOrphanRuns(result.orphanRuns.slice(0,128));
    }catch(e){if(token===generation.current){setError(String(e));setOrphanRuns(null);}}
    finally{if(token===generation.current){pending.current=false;setBusy(false);}}
  };
  const removeMetadata=async(run:StudioMarkupAgentRun,kind:StudioMarkupRetentionKind,target='',orphan=false)=>{
    if(!project||!connected||pending.current||run.running)return;
    const id=orphan?run.feedbackId:record?.id;
    if(!isId(id)||!/^[0-9a-f]{32}$/.test(run.id))return;
    const token=generation.current;
    pending.current=true;setBusy(true);setError('');setMessage('');
    try{
      const result=await invoke('studio.markupHistory',{expectedProject:project,action:'historyRetention',historyId:id,
        agentRunId:run.id,retentionKind:kind,target});
      if(token!==generation.current||result.cancelled)return;
      if(result.historyId!==id||!Array.isArray(result.agentRuns))throw Error('Retention readback unavailable; refresh History');
      if(orphan)setOrphanRuns(old=>old?.filter(r=>r.id!==run.id)??null);
      else setAgentRuns(result.agentRuns.slice(0,128));
      setVisualDraft(null);setReferenceDraft(null);setAgentReview(null);setMessage(result.message??'');
    }catch(e){if(token===generation.current)setError(String(e));}
    finally{if(token===generation.current){pending.current=false;setBusy(false);}}
  };
  const reviewVisual=async(save:boolean)=>{
    if(!project||!connected||pending.current||!record||!visualDraft||!isId(visualDraft.captureId)||
       (save&&!visualDraft.review))return;
    const run=agentRuns.find(r=>r.id===visualDraft.runId&&r.state==='exited'&&!r.running);
    if(!run||(run.rechecks?.length??0)>=8||!eligibleMarkupRecheck(rows,record.id,record.surface,run.rechecks??[],visualDraft.captureId))return;
    const token=generation.current,draft=visualDraft,id=record.id;
    pending.current=true;setBusy(true);setError('');setMessage('');
    try{
      const scope={expectedProject:project,historyId:id,agentRunId:draft.runId,captureId:draft.captureId};
      const result=save&&draft.review
        ?await invoke('studio.markupHistory',{...scope,action:'historyRecheckSave',recheckReviewId:draft.review.id,verdict:draft.verdict})
        :await invoke('studio.markupHistory',{...scope,action:'historyRecheckPreview'});
      if(token!==generation.current)return;
      if(result.cancelled){setVisualDraft(null);return;}
      if(result.historyId!==id)throw Error('MARKUP visual recheck scope changed');
      if(save){
        if(!Array.isArray(result.agentRuns))throw Error('Verdict readback unavailable; refresh runs');
        setAgentRuns(result.agentRuns.slice(0,128));setVisualDraft(null);setMessage(result.message??'');
      }else{
        if(result.captureId!==draft.captureId||typeof result.recheckReviewId!=='string'||
           !result.recheckReviewId||!isImage(result.recheckImage)||typeof result.recheckText!=='string'||
           (result.recheckProvenance!=='user-confirmed-archive'&&result.recheckProvenance!=='user-confirmed-native-fresh'))
          throw Error('Invalid visual recheck preview');
        setVisualDraft({...draft,review:{id:result.recheckReviewId,image:result.recheckImage,text:result.recheckText,provenance:result.recheckProvenance}});
      }
    }catch(e){if(token===generation.current){setError(String(e));setVisualDraft(null);}}
    finally{if(token===generation.current){pending.current=false;setBusy(false);}}
  };
  if(!project||!connected)return <StudioEmptyState title="MARKUP History" description="Open a project in native Studio to browse its saved local feedback. No game session is required."/>;
  const visible=filterMarkupHistory(rows,query,filter);
  const captures=rows.filter(row=>row.id!==record?.id&&row.surface===record?.surface&&!row.comparison);
  return <section className="markup-history" aria-busy={busy} aria-label="Local MARKUP history">
    <div className="au-stack markup-history__tools">
      <strong>Local feedback and verified changes</strong>
      <span className="markup-history__hint">Read-only archive. Opening a record does not restore or mutate the simulation.</span>
      <StudioField label="Search summary or record ID"><StudioInput aria-label="Search summary or record ID" value={query} maxLength={256} placeholder="Search feedback" onChange={e=>setQuery(e.target.value)}/></StudioField>
      <div className="au-row markup-history__actions">
        <StudioSelect aria-label="Filter MARKUP records" value={filter} onChange={e=>setFilter(e.target.value as MarkupArchiveFilter)}>
          <option value="all">All records</option><option value="game">Game</option><option value="scene">Scene</option>
          <option value="comparison">Comparisons</option><option value="invalid">Damaged records</option>
        </StudioSelect>
        <StudioButton size="sm" disabled={busy} onClick={()=>void run('historyList')}>Refresh</StudioButton>
        <span className="markup-history__hint">{visible.length} / {rows.length} records</span>
      </div>
      <div className="au-row markup-history__actions">
        <StudioButton size="sm" disabled={busy} onClick={()=>void refreshOrphans()}>Find orphaned runs</StudioButton>
        {orphanRuns!==null&&<StudioButton size="sm" disabled={busy} onClick={()=>setOrphanRuns(null)}>Close orphan list</StudioButton>}
      </div>
      {orphanRuns!==null&&<div className="au-stack">
        <span className="markup-history__hint">Runs with missing or damaged source archives. Removing a run deletes only its local metadata.</span>
        {!orphanRuns.length&&<span>No orphaned runs.</span>}
        {orphanRuns.map(run=><div key={run.id} className="au-stack">
          <strong>{run.client} · {run.id.slice(0,12)} · {run.state}</strong>
          <StudioInput aria-label="Orphaned feedback ID" value={run.feedbackId??''} readOnly/>
          <span>{(run.references??[]).length} links · {(run.rechecks??[]).length} verdicts · {(run.freshCaptures??[]).length} receipts</span>
          <StudioButton size="sm" disabled={busy||run.running} onClick={()=>void removeMetadata(run,'run','',true)}>Remove orphaned run</StudioButton>
        </div>)}
      </div>}
      {error&&<StudioAlert tone="danger">{error}</StudioAlert>}
      {message&&<StudioAlert>{message}</StudioAlert>}
      {busy&&<span role="status">Reading local archive…</span>}
    </div>
    <div className="markup-history__body">
      <div className="markup-history__list" aria-label="Saved feedback">
        {visible.map(row=><div className="markup-history__row" key={row.id}>
          <StudioButton disabled={busy||row.surface==='invalid'} aria-pressed={record?.id===row.id}
            onClick={()=>void run('historyOpen',row.id)}>
            <span className="markup-history__summary"><strong>{row.surface==='invalid'?'Damaged':row.comparison?'Comparison':row.surface==='game'?'Game':'Scene'} · {row.id.slice(0,8)}</strong>
              <span>{row.summary}</span></span>
          </StudioButton>
          <StudioButton size="sm" disabled={busy} onClick={()=>void run('historyDelete',row.id)}>Delete</StudioButton>
        </div>)}
        {loaded&&!visible.length&&<p className="markup-history__hint">No matching records.</p>}
      </div>
      <div className="markup-history__detail">
        {record?<div className="au-stack">
          <strong>{record.surface==='game'?'Game':'Scene'} · {record.id.slice(0,12)}</strong>
          <div className="au-row markup-history__actions">
            <StudioButton size="sm" disabled={busy} onClick={()=>void run('historyCopyText',record.id)}>Copy text</StudioButton>
            <StudioButton disabled={busy} onClick={()=>void run('historyExport',record.id)}>Export feedback bundle</StudioButton>
            <StudioButton variant="primary" disabled={busy} onClick={()=>void run('historyAgentReview',record.id)}>Prepare agent request</StudioButton>
          </div>
          <div className="markup-history__images">
            <figure><figcaption>{record.finalImage?'Before · reviewed annotation':'Reviewed annotation'}</figcaption><img src={record.image} alt="Archived reviewed MARKUP annotation"/></figure>
            {record.finalImage&&<figure><figcaption>Final · verified result or restored frame</figcaption><img src={record.finalImage} alt="Archived verified final MARKUP frame"/></figure>}
          </div>
          <StudioTextarea aria-label="Archived feedback text" readOnly rows={10} value={record.text}/>
          <div className="au-stack">
            <div className="au-row markup-history__actions">
              <strong>Agent run history</strong>
              <StudioButton size="sm" disabled={busy} onClick={()=>void run('historyAgentRuns',record.id)}>Refresh runs</StudioButton>
              <StudioButton size="sm" disabled={busy} onClick={showAgent}>Open Agent panel</StudioButton>
            </div>
            {journalWarning&&<StudioAlert tone="warning">{journalWarning}</StudioAlert>}
            {!agentRuns.length&&!journalWarning&&<span className="markup-history__hint">No recorded agent runs.</span>}
            {agentRuns.map(run=><div key={run.id} className="au-stack">
              <strong>{run.client} · {run.id.slice(0,12)}</strong>
              <span>{runLabel(run)}</span>
              <StudioButton size="sm" disabled={busy||run.running} onClick={()=>void removeMetadata(run,'run')}>Remove local run and metadata</StudioButton>
              {(run.rechecks??[]).map(check=><div key={check.captureId} className="au-stack">
                <strong>Visual verdict: {check.verdict}</strong>
                <span>{check.provenance==='user-confirmed-native-fresh'?'Native post-exit capture':'Manual archive'} · {check.captureId.slice(0,12)} · user-confirmed</span>
                {!captures.some(row=>row.id===check.captureId)&&<span>Capture not in current archive list; refresh to check availability.</span>}
                <StudioInput aria-label="Visual recheck capture ID" value={check.captureId} readOnly/>
                <StudioButton size="sm" disabled={busy||run.running} onClick={()=>void removeMetadata(run,'verdict',check.captureId)}>Remove verdict</StudioButton>
              </div>)}
              {(run.freshCaptures??[]).filter(c=>!(run.rechecks??[]).some(v=>v.captureId===c.captureId)).map(c=>
                <div key={c.captureId} className="au-stack">
                  <span>Native post-exit capture · verdict pending · {c.captureId.slice(0,12)}</span>
                  <span>Frame {c.frame}</span>
                  <StudioButton size="sm" disabled={busy||run.running} onClick={()=>void removeMetadata(run,'receipt',c.captureId)}>Remove receipt</StudioButton>
                  {captures.some(row=>row.id===c.captureId)?
                    <StudioButton size="sm" disabled={busy} onClick={()=>setVisualDraft({runId:run.id,captureId:c.captureId,verdict:'unresolved'})}>Review this capture</StudioButton>:
                    <span>Refresh archive to check capture availability.</span>}
                </div>)}
              {run.state==='exited'&&!run.running&&(run.rechecks?.length??0)<8&&<div className="au-stack">
                {(run.freshCaptures?.length??0)<8&&<StudioButton size="sm" disabled={busy} onClick={()=>void freshIntent(run.id)}>Arm fresh native capture</StudioButton>}
                <StudioButton size="sm" disabled={busy} onClick={()=>void freshIntent(run.id,true)}>Cancel pending capture intent</StudioButton>
                <StudioButton size="sm" disabled={busy} onClick={()=>setVisualDraft({runId:run.id,captureId:'',verdict:'unresolved'})}>Review another capture</StudioButton>
              </div>}
              {visualDraft?.runId===run.id&&<div className="au-stack">
                <StudioAlert>Reproduce the same defect and save a reviewed Game or Scene capture. A native post-exit receipt is available only through the armed capture workflow. Scenario equivalence remains your judgment.</StudioAlert>
                <StudioField label="Separate reviewed capture">
                  <StudioSelect aria-label="Visual recheck capture" value={visualDraft.captureId} disabled={busy}
                    onChange={e=>setVisualDraft({...visualDraft,captureId:e.target.value,review:undefined,verdict:'unresolved'})}>
                    <option value="">Select capture</option>
                    {captures.filter(row=>!(run.rechecks??[]).some(check=>check.captureId===row.id)).map(row=>
                      <option key={row.id} value={row.id}>{row.id.slice(0,12)} · {row.summary}</option>)}
                  </StudioSelect>
                </StudioField>
                <StudioButton size="sm" disabled={busy||!visualDraft.captureId} onClick={()=>void reviewVisual(false)}>Load comparison</StudioButton>
                {visualDraft.review&&<div className="au-stack">
                  <div className="markup-history__images">
                    <figure><figcaption>Original · {record.id.slice(0,12)}</figcaption><img src={record.image} alt="Original reviewed defect"/></figure>
                    <figure><figcaption>Recheck · {visualDraft.captureId.slice(0,12)}</figcaption><img src={visualDraft.review.image} alt="Separate reviewed capture"/></figure>
                  </div>
                  <StudioAlert>{visualDraft.review.provenance==='user-confirmed-native-fresh'?'Native post-exit capture receipt present.':'Manual archive comparison; chronology is not verified.'} This does not prove the same scenario or a fix.</StudioAlert>
                  <StudioTextarea aria-label="Recheck capture text" readOnly rows={5} value={visualDraft.review.text}/>
                  <StudioField label="Your visual verdict">
                    <StudioSelect aria-label="Visual verdict" value={visualDraft.verdict} disabled={busy}
                      onChange={e=>setVisualDraft({...visualDraft,verdict:e.target.value as StudioMarkupVisualVerdict})}>
                      <option value="unresolved">Unresolved / inconclusive</option>
                      <option value="pass">Pass · defect not observed</option>
                      <option value="fail">Fail · defect persists</option>
                    </StudioSelect>
                  </StudioField>
                  <StudioButton variant="primary" disabled={busy} onClick={()=>void reviewVisual(true)}>Confirm verdict</StudioButton>
                </div>}
                <StudioButton size="sm" disabled={busy} onClick={()=>setVisualDraft(null)}>Cancel recheck</StudioButton>
              </div>}
              {(run.references??[]).map(ref=><div key={ref.url} className="au-stack">
                <span>{ref.kind} · User-confirmed (not remotely verified)</span>
                <StudioInput aria-label="Associated GitHub reference" value={ref.url} readOnly/>
                <StudioButton size="sm" disabled={busy||run.running} onClick={()=>void removeMetadata(run,'reference',ref.url)}>Remove local link</StudioButton>
              </div>)}
              {(run.state==='submitted'||run.state==='exited')&&(run.references?.length??0)<8&&
                <StudioButton size="sm" disabled={busy} onClick={()=>setReferenceDraft({runId:run.id,url:''})}>Associate GitHub reference</StudioButton>}
              {referenceDraft?.runId===run.id&&<div className="au-stack">
                <StudioField label="GitHub issue, pull request or full commit URL">
                  <StudioInput aria-label="GitHub reference URL" maxLength={256} value={referenceDraft.url} disabled={busy}
                    placeholder="https://github.com/owner/repo/issues/123" onChange={e=>setReferenceDraft({runId:run.id,url:e.target.value})}/>
                </StudioField>
                <div className="au-row markup-history__actions">
                  <StudioButton size="sm" disabled={busy||!referenceDraft.url} onClick={()=>void submitReference()}>Review and save</StudioButton>
                  <StudioButton size="sm" disabled={busy} onClick={()=>setReferenceDraft(null)}>Cancel</StudioButton>
                </div>
              </div>}
            </div>)}
            <span className="markup-history__hint">Process exit is not evidence that the defect is fixed. Archived run IDs are local, not provider task IDs.</span>
          </div>
          {agentReview?.recordId===record.id&&<div className="au-stack">
            <StudioAlert>Review the exact request before sending. Only this archived text is included; images must be shared separately using the exported bundle.</StudioAlert>
            <StudioTextarea aria-label="Reviewed MARKUP agent request" readOnly rows={12} value={agentReview.prompt}/>
            <div className="au-row markup-history__actions">
              <StudioSelect aria-label="Agent client" disabled={busy} value={agentClient}
                onChange={e=>setAgentClient(e.target.value==='claude-code'?'claude-code':'codex')}>
                <option value="codex">Codex</option><option value="claude-code">Claude Code</option>
              </StudioSelect>
              <StudioButton variant="primary" disabled={busy} onClick={()=>void submitAgent()}>Send reviewed request</StudioButton>
              <StudioButton disabled={busy} onClick={()=>setAgentReview(null)}>Cancel review</StudioButton>
            </div>
          </div>}
          {submitted&&<div className="au-stack">
            <StudioAlert>Request submitted, not verified or fixed. Inspect the existing Agent panel for live output.</StudioAlert>
            <StudioButton disabled={busy} onClick={showAgent}>Open Agent panel</StudioButton>
          </div>}
          <span className="markup-history__hint">Export writes the archived redacted text and PNG images to a user-selected JSON file. Nothing is sent to an agent automatically.</span>
        </div>:<StudioEmptyState title="Select a record" description="Open an archived remark or comparison to inspect the reviewed evidence."/>}
      </div>
    </div>
  </section>;
}
