import {useEffect, useRef, useState} from 'react';
import {ArrowRight, RefreshCw} from 'lucide-react';
import {invoke, nativeConnected} from '../../bridge';
import {tr, useLocale} from '../../locale';
import type {StudioSnapshot, PulseFrame, PulseOp, PulseSnapshotOp, PulseSummary, PulseLocation, PulseMetrics, PulseComparison, PulseDetail} from '../../types';
import {StudioAlert, StudioBadge, StudioButton, StudioEmptyState, StudioField, StudioIconButton, StudioInput,
  StudioListRow, StudioPanel, StudioProgress, StudioSection, StudioSelect, StudioSkeleton, StudioTabs} from '../../ui';
import {projectCells, frameId, readPulse, readSnapshot, type SnapshotResult, ms, delta, heat} from '../pulse';
import PulseProjectPlan from '../PulseProjectPlan';
import {verifiedPlan,frameSources,sourceLabels,type SourceGroup} from '../pulseMap';
import {Timeline, Resources, FrameContext, Survey, Experiment, Reproduction} from '../PulseDiagnostics';
import './PulseProfilerPanel.css';

type Source = 'capture' | 'survey' | 'experiment' | 'reproduction';
type Tab = 'map' | 'situations' | 'timeline' | 'resources' | 'frame' | 'compare';
type Text = (key:string)=>string;
const location = (row:PulseLocation) => [row.region, row.cell?.join(', '),
  row.yawDeg == null ? null : row.yawDeg + '–' + (row.yawDeg + 45) + '°'].filter(Boolean).join(' · ');
function Metrics({m,t}:{m:PulseMetrics;t:Text}) {
  return <dl className="pulse-stats">
    <div><dt>{t('Frames')}</dt><dd>{m.frames}</dd></div>
    <div><dt>{t('Frame p95')}</dt><dd>{ms(m.p95Ms)}</dd></div>
    <div><dt>GPU p95</dt><dd>{ms(m.gpuP95Ms)}</dd></div>
    <div><dt>{t('Peak')}</dt><dd>{ms(m.peakMs)}</dd></div>
    <div><dt>{t('Over budget')}</dt><dd>{m.overBudget} / {m.frames}</dd></div>
    <div><dt>{t('Excess time')}</dt><dd>{ms(m.lostMs)}</dd></div>
  </dl>;
}

const fallback={
  dirty:'The open project has unsaved changes. Showing the capture grid.',
  mismatch:'The project or map differs from the recording. Showing the capture grid.',
  stale:'The open map changed. Reload the capture for a new plan.',
  unsupported:'This scene has no planar terrain. Showing the capture grid.',
  unverified:'Map identity unavailable. Showing the capture grid.',
};
function MapView({data,selected,select,t,snapshot,pending,inspect}:{
  data:PulseSummary;selected:number;select:(index:number)=>void;t:Text;
  snapshot:StudioSnapshot|null;pending:boolean;inspect:(frame:number)=>void;
}) {
  const [layer,setLayer] = useState<number|null>(null);
  const [grid,setGrid]=useState(false);
  const plan=verifiedPlan(data,snapshot);
  const groups = data.hotspots;
  const {xs,zs,cells,layers} = projectCells(groups,layer);
  const chosen = groups[selected];
  if (!groups.length) return <StudioEmptyState title={t('No camera or region samples')}/>;
  return <div className="pulse-columns">
    <StudioSection title={t('Peak frame time · XZ')} actions={layers.length > 1 ?
      <StudioSelect aria-label={t('Height slice')} value={layer ?? ''} onChange={e=>{
        const y = e.target.value === '' ? null : Number(e.target.value);
        setLayer(y); select(groups.findIndex(g=>y === null || g.cell?.[1] === y));
      }}>
        <option value="">{t('All heights')}</option>
        {layers.map(y=><option key={y} value={y}>Y = {y}</option>)}
      </StudioSelect>:undefined}>
      {cells.size ? <>
        {plan.status==='ready' ?
          <StudioTabs label={t('Map view')} selected={grid?'grid':'plan'}
            items={[{id:'plan',label:t('Project map')},{id:'grid',label:t('Capture grid')}]}
            onChange={v=>setGrid(v==='grid')}/> : <small>{t(fallback[plan.status])}</small>}
        {plan.status==='ready' && !grid ?
          <PulseProjectPlan data={data} map={plan.map} layer={layer} selected={selected} t={t} pending={pending}
            inspect={(frame,index)=>{select(index);inspect(frame);}}/> :
        <div className="pulse-scroll">
          <div className="pulse-map" style={{gridTemplateColumns:'max-content repeat('+xs.length+', minmax(var(--pulse-width),1fr))'}}>
            <span>Z ↓ X →</span>{xs.map(x=><span key={x}>{x}</span>)}
            {zs.map(z=><div key={z} className="pulse-line">
              <span>{z}</span>
              {xs.map(x=>{
                const cell = cells.get(x+','+z);
                if (!cell) return <span key={x} className="pulse-gap" aria-hidden="true"/>;
                const title = location(groups[cell.index]) + ' · ' + ms(cell.peak);
                return <StudioButton key={x} size="sm" variant="ghost" aria-label={title} title={title}
                  aria-pressed={chosen?.cell?.[0]===x && chosen.cell[2]===z}
                  onClick={()=>select(cell.index)}>
                  <span className={'pulse-tile pulse-'+heat(cell.peak,data.budgetMs)}>{cell.peak.toFixed(1)}</span>
                </StudioButton>;
              })}
            </div>)}
          </div>
        </div>}
        <div className="pulse-key">
          <span className="pulse-success">≤ {ms(data.budgetMs)}</span>
          <span className="pulse-warning">&gt; {ms(data.budgetMs)}</span>
          <span className="pulse-danger">&gt; {ms(2 * data.budgetMs)}</span>
        </div>
        <small>{t('Each cell shows the highest peak among the listed groups. Blank cells have no displayed samples.')}</small>
      </>:<StudioEmptyState title={t('No camera positions')}/>}
    </StudioSection>
    <StudioSection title={t('Region · XYZ · yaw')} actions={<StudioBadge>{groups.filter(g=>layer===null || g.cell?.[1]===layer).length} / {data.coverage.locationGroups}</StudioBadge>}>
      <div className="pulse-list">
        {groups.map((g,i)=>layer===null || g.cell?.[1]===layer ?
          <StudioListRow key={i} label={location(g)} selected={i===selected} onClick={()=>select(i)}
            meta={<span className={'pulse-'+heat(g.peakMs,data.budgetMs)}>{ms(g.peakMs)}</span>}/>:null)}
      </div>
    </StudioSection>
  </div>;
}

function Timings({title,values,count}:{title:string;values:Record<string,number>;count:number}) {
  const entries = Object.entries(values).sort((a,b)=>b[1]-a[1]);
  return <StudioSection title={title} actions={<StudioBadge>{entries.length} / {count}</StudioBadge>}>
    {entries.map(([label,value])=><div className="pulse-timing" key={label}>
      <span>{label}</span><b>{ms(value)}</b>
      <StudioProgress value={value} max={entries[0][1]} label={label}/>
    </div>)}
  </StudioSection>;
}

function HostTimings({frame,t}:{frame:PulseFrame;t:Text}) {
  const [group,select]=useState<'all'|SourceGroup>('all');
  const {all,sources}=frameSources(frame);
  const options=sources.map(({id,values})=>{
    const count=Object.keys(values).length;
    return {id,label:t(sourceLabels[id])+' · '+count,disabled:!count};
  });
  const selected=sources.find(s=>s.id===group);
  const count=selected?Object.keys(selected.values).length:frame.scopeCount;
  return <>
    {options.some(o=>!o.disabled) && <StudioTabs<'all'|SourceGroup> label={t('Host scope groups')} selected={group}
      items={[{id:'all',label:t('All')},...options]} onChange={select}/>}
    <Timings title={selected?t(sourceLabels[selected.id]):t('Host scopes')} values={selected?.values??all} count={count}/>
  </>;
}

function FrameView({data,t}:{data:PulseSummary|PulseDetail;t:Text}) {
  const f = data.view==='summary' ? data.worst : data.frame;
  const contrast = data.contrast, outside = contrast.outsideBody;
  return <>
    <div className="au-row">
      <StudioBadge tone="accent">#{f.f} · {ms(f.ms)}</StudioBadge>
      <span>{t('Host')} {ms(f.body)}</span>
      {f.outsideBodyMs != null && <span>{t('Outside host body')} {ms(f.outsideBodyMs)}</span>}
      <span>GPU {ms(f.gpu?.ms)}</span>
      {f.ctx.region && <span>{f.ctx.region}</span>}
      {f.ctx.eye && <span>XYZ {f.ctx.eye.map(v=>v.toFixed(2)).join(', ')}</span>}
      {f.ctx.yaw!=null && <span>{t('Yaw')} {(f.ctx.yaw*180/Math.PI).toFixed(1)}°</span>}
      {f.ctx.tick!=null && Number.isSafeInteger(f.ctx.tick) && <span>{t('Tick')} {f.ctx.tick}</span>}
      {f.trigger && <StudioBadge tone="warning">{t('Trigger')} · {f.trigger}</StudioBadge>}
      {f.ctx.events?.map(e=><StudioBadge key={e}>{e}</StudioBadge>)}
    </div>
    <div className="pulse-columns">
      <div className="au-stack">
        <HostTimings key={f.f} frame={f} t={t}/>
        <FrameContext ctx={f.ctx} t={t}/>
      </div>
      <div className="au-stack">
        {f.gpu?.passCount ? <Timings title={t('GPU passes')} values={f.gpu.p} count={f.gpu.passCount}/>
          :<StudioSection title={t('GPU passes')}><small>{t('No GPU pass timings')}</small></StudioSection>}
        {outside && <StudioSection title={t('Outside host body')} actions={<StudioBadge>{outside.samples}</StudioBadge>}>
          <div className="pulse-pair">
            <span>p50 {ms(outside.referenceP50Ms)} → {ms(outside.ms)}</span><b>{delta(outside.deltaMs)}</b>
          </div>
        </StudioSection>}
        <StudioSection title={t('Increases vs. matching in-budget frames')} actions={<StudioBadge>{contrast.inBudgetPeers}</StudioBadge>}>
          {contrast.increases.length ? contrast.increases.map(row=><div className="pulse-pair" key={row.domain+':'+row.label}>
            <span>{row.domain} · {row.label}</span>
            <span>p50 {ms(row.referenceP50Ms)} · n={row.samples} · <b>{delta(row.deltaMs)}</b></span>
          </div>) : <small>{t('No comparable increases')}</small>}
        </StudioSection>
        <small>{t('Scopes can overlap. Bars are relative to the longest scope in each column.')}</small>
      </div>
    </div>
  </>;
}

function Comparison({data,t}:{data:PulseComparison;t:Text}) {
  const c=data.compare, a=c.baseline, b=data.summary;
  return <>
    <div className="au-row">
      <StudioBadge tone={c.sameObservedMix?'success':'warning'}>{t(c.sameObservedMix?'Matching sample mix':'Sample mix differs')}</StudioBadge>
      <StudioBadge tone={c.sameObservedRoute===true?'success':c.sameObservedRoute===false?'warning':'neutral'}>
        {t(c.sameObservedRoute==null?'Route unknown':c.sameObservedRoute?'Matching route':'Routes differ')}
      </StudioBadge>
    </div>
    <div className="pulse-scroll"><table>
      <thead><tr><th></th><th>{t('Baseline')} · {data.baselineSha256.slice(0,8)}</th><th>{t('Current')} · {data.captureSha256.slice(0,8)}</th><th>Δ</th></tr></thead>
      <tbody>
        <tr><th>{t('Frame p95')}</th><td>{ms(a.p95Ms)}</td><td>{ms(b.p95Ms)}</td><td>{delta(c.deltaP95Ms)}</td></tr>
        <tr><th>{t('Peak')}</th><td>{ms(a.peakMs)}</td><td>{ms(b.peakMs)}</td><td>{delta(c.deltaPeakMs)}</td></tr>
        <tr><th>GPU p95</th><td>{ms(a.gpuP95Ms)}</td><td>{ms(b.gpuP95Ms)}</td><td>{delta(c.deltaGpuP95Ms)}</td></tr>
        <tr><th>{t('GPU samples')}</th><td>{a.gpuSamples}/{a.frames}</td><td>{b.gpuSamples}/{b.frames}</td><td>—</td></tr>
      </tbody>
    </table></div>
    <small>{t('Compare identical hardware, settings and cache conditions. These differences do not establish a cause.')}</small>
  </>;
}

function Profiler({project,snapshot:studio}:{project:string;snapshot:StudioSnapshot|null}) {
  const locale=useLocale(), t=(key:string)=>tr(locale,key);
  const connected=nativeConnected();
  const [source,setSource]=useState<Source>('capture');
  const [snapshot,setSnapshot]=useState<SnapshotResult>();
  const [fps,setFps]=useState(60), [size,setSize]=useState(8);
  const [data,setData]=useState<PulseSummary>(), [detail,setDetail]=useState<PulseDetail>(), [compare,setCompare]=useState<PulseComparison>();
  const [tab,setTab]=useState<Tab>('map'), [group,setGroup]=useState(0), [event,setEvent]=useState(0);
  const [id,setId]=useState(''), [pending,setPending]=useState(false), [error,setError]=useState('');
  const generation=useRef(0), panel=useRef<HTMLDivElement>(null);

  async function load(op:PulseOp|PulseSnapshotOp,frame?:number) {
    if (!project || !connected) return;
    const token=++generation.current;
    setError(''); setPending(true);
    if (op==='pulse_summary') {
      setData(undefined); setDetail(undefined); setCompare(undefined); setTab('map'); setGroup(0); setEvent(0);
    }
    try {
      if (op==='pulse_survey_report' || op==='pulse_experiment_report' || op==='pulse_reproduction_report') {
        setSnapshot(undefined);
        const response=await invoke('studio.op',{expectedProject:project,op,params:{}});
        if(token===generation.current)setSnapshot(readSnapshot(op,response.result));
        return;
      }
      const document=studio?.graphDocument;
      const response=await invoke('studio.op',{expectedProject:project,op,
        ...(op==='pulse_summary' && document?{expectedDocumentEpoch:document.epoch,expectedDocumentRevision:document.revision}:{}),
        params:{fps,cellSize:size,limit:20,...(frame==null?{}:{frame})}});
      if(token!==generation.current)return;
      const result=readPulse(op,response.result,op==='pulse_summary'?undefined:data?.captureSha256,frame);
      if(result.view==='summary'){ setData(result); setId(String(result.summary.worstFrame)); }
      if(result.view==='frame'){ setSource('capture'); setDetail(result); setTab('frame'); panel.current?.closest('.au-panel__body')?.scrollTo(0,0); }
      if(result.view==='compare')setCompare(result);
    } catch (e) {
      if(token!==generation.current)return;
      if(e instanceof Error && e.message==='changed') {
        setData(undefined); setError('Capture changed. Reload the overview.');
      } else if (op==='pulse_survey_report') setError('Check AIVERSE_PULSE_SURVEY and reload the report.');
      else if (op==='pulse_reproduction_report') setError('Check AIVERSE_PULSE_REPRODUCTION and reload the report.');
      else if (op==='pulse_experiment_report') setError('Check AIVERSE_PULSE_EXPERIMENT and reload the report.');
      else setError(op==='pulse_compare'?'Check AIVERSE_PULSE_BASELINE and retry.':op==='pulse_frame'?
        'Could not load this frame. Check the ID and reload.':'Set AIVERSE_PULSE_CAPTURE before launching Studio, then open a valid recording.');
    } finally { if(token===generation.current)setPending(false); }
  }
  useEffect(()=>{
    // Defer the initial read so a discarded StrictMode mount never starts a second query.
    const timer=window.setTimeout(()=>void load('pulse_summary'),0);
    return ()=>{++generation.current;window.clearTimeout(timer);};
  },[fps,size,connected,project]);
  const inspect=(frame:number)=>{setId(String(frame));void load('pulse_frame',frame);};
  const selected=tab==='map'?data?.hotspots[group]:tab==='situations'?data?.situations[event]:undefined;
  const label=selected && ('cell' in selected ? location(selected) : selected.events.join(' + '));
  const canRead=!!project && connected;
  const capture=source==='capture', digest=capture?data?.captureSha256:snapshot?.reportSha256;
  const nav={t,pending,inspect};
  function open(next:Source) {
    setSource(next); setError('');
    if (next==='capture') {
      if (!data || capture)void load('pulse_summary');
    } else void load(`pulse_${next}_report`);
  }
  const reload=t(capture?'Reload capture':'Reload report');
  return <StudioPanel title="PULSE" className="pulse-profiler"
    subtitle={t(capture?'Local capture':'Report snapshot')+(digest?' · '+digest.slice(0,8):'')}
    actions={<>
      {capture && <>
      <StudioField label={t('Target FPS')} htmlFor="pulse-fps">
        <StudioSelect id="pulse-fps" disabled={!canRead || pending} value={fps} onChange={e=>setFps(Number(e.target.value))}>
          {[30,60,90,120,144,240].map(v=><option key={v}>{v}</option>)}
        </StudioSelect>
      </StudioField>
      <StudioField label={t('Cell size')} htmlFor="pulse-size">
        <StudioSelect id="pulse-size" disabled={!canRead || pending} value={size} onChange={e=>setSize(Number(e.target.value))}>
          {[1,2,4,8,16,32,64,128].map(v=><option key={v}>{v}</option>)}
        </StudioSelect>
      </StudioField>
      </>}
      <StudioIconButton aria-label={reload} title={reload} icon={<RefreshCw size={15}/>} disabled={!canRead || pending} onClick={()=>open(source)}/>
    </>}>
    <div ref={panel} className="au-stack">
      {!project?<StudioEmptyState title={t('Open a project')}/>:!connected?<StudioEmptyState title={t('Native Studio required')}/>:null}
      {canRead && <StudioTabs<Source> label={t('Data source')} selected={source} onChange={next=>{if(next!==source)open(next);}}
        items={(['capture','survey','experiment','reproduction'] as const).map((id,i)=>({
          id,label:t(['Capture','Map survey','Experiment','Reproduction'][i]),disabled:pending
        }))}/>}
      {pending && <StudioSkeleton aria-label={t(capture?'Reading capture':'Reading report')}/>}
      {error && <StudioAlert tone="danger">{t(error)}</StudioAlert>}
      {source==='survey' && snapshot?.view==='survey' && <Survey {...nav} data={snapshot} capture={data?.captureSha256}/>}
      {source==='experiment' && snapshot?.view==='experiment' && <Experiment data={snapshot} t={t}/>}
      {source==='reproduction' && snapshot?.view==='reproduction' && <Reproduction {...nav} data={snapshot} capture={data?.captureSha256}/>}
      {capture && data && <>
        <Metrics m={data.summary} t={t}/>
        <div className="pulse-pair">
          <StudioTabs<Tab> label="PULSE" selected={tab} onChange={next=>{
            setTab(next);setError('');
            if(next==='compare' && !compare)void load('pulse_compare');
            if(next==='frame' && !detail)inspect(data.summary.worstFrame);
          }} items={(['map','situations','timeline','resources','frame','compare'] as const).map((id,i)=>({
            id,label:t(['Map','Situations','Timeline','Resources','Frame','Compare'][i]),disabled:pending
          }))}/>
          <StudioButton size="sm" disabled={pending} onClick={()=>inspect(data.summary.worstFrame)}>
            {t('Worst frame')} #{data.summary.worstFrame}<ArrowRight size={13}/>
          </StudioButton>
        </div>
        {tab==='map' && <MapView data={data} t={t} selected={group} select={setGroup} snapshot={studio} pending={pending} inspect={inspect}/>}
        {tab==='situations' && <StudioSection title={t('Event associations')} actions={<StudioBadge>{data.situations.length} / {data.coverage.situationGroups}</StudioBadge>}>
          <div className="pulse-list">
            {data.situations.map((g,i)=><StudioListRow key={i} label={g.events.join(' + ')} selected={event===i} onClick={()=>setEvent(i)}
              meta={ms(g.peakMs)}/>)}
          </div>
          {!data.situations.length && <StudioEmptyState title={t('No recorded events')}/>}
          <small>{t('Frames with event context')} {data.coverage.eventContextFrames} / {data.summary.frames} · {t('An association does not establish a cause.')}</small>
        </StudioSection>}
        {selected && label && <StudioSection title={label} actions={<StudioButton variant="primary" size="sm" disabled={pending} onClick={()=>inspect(selected.worstFrame)}>{t('Inspect')} #{selected.worstFrame}<ArrowRight size={13}/></StudioButton>}>
          <Metrics m={selected} t={t}/>
        </StudioSection>}
        {tab==='timeline' && <Timeline {...nav} data={data}/>}
        {tab==='resources' && <Resources {...nav} data={data}/>}
        {tab==='frame' && <>
          <div className="pulse-pair">
            <StudioInput aria-label={t('Frame ID')} value={id} inputMode="numeric" disabled={pending} onChange={e=>setId(e.target.value)}/>
            <StudioButton disabled={pending || frameId(id)==null} onClick={()=>inspect(Number(id))}>{t('Inspect')}</StudioButton>
            {data.coverage.triggerFrames.filter(Number.isSafeInteger).map(v=><StudioButton key={v} disabled={pending} onClick={()=>inspect(v)}>{t('Trigger')} #{v}</StudioButton>)}
          </div>
          <FrameView data={detail??data} t={t}/>
        </>}
        {tab==='compare' && compare && <Comparison data={compare} t={t}/>}
        <small>{t('Positioned frames')} {data.coverage.positionedFrames}/{data.summary.frames} · {t('GPU samples')} {data.summary.gpuSamples}/{data.summary.frames}</small>
      </>}
    </div>
  </StudioPanel>;
}

export default function PulseProfilerPanel({snapshot}:{snapshot:StudioSnapshot|null}) {
  const project=snapshot?.project.path??'';
  return <Profiler key={JSON.stringify([project,snapshot?.graphDocument?.epoch])} project={project} snapshot={snapshot}/>;
}
