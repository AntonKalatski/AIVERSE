import {useEffect, useRef, useState} from 'react';
import {ArrowRight} from 'lucide-react';
import type {PulseSummary, PulseFrame, PulseInterval, PulseExperiment, PulseSurvey, PulseMemory, PulseReproduction} from '../types';
import {StudioBadge, StudioButton, StudioEmptyState, StudioSection} from '../ui';
import {ms, delta, bytes, heat, laneFrame, outcomes} from './pulse';

type Text = (key:string)=>string;
type Navigation = {t:Text; pending:boolean; inspect:(frame:number)=>void};
type CaptureView = Navigation & {data:PulseSummary};

const metricNames:Record<string,string> = {
  footprintBytes:'Process footprint', workingSetBytes:'Working set', rssBytes:'RSS', wasmHeapBytes:'Wasm heap',
  availableBytes:'Available memory', textureBytes:'Texture bytes', bufferBytes:'Buffer bytes',
  unknownTextures:'Textures of unknown size', unknownBuffers:'Buffers of unknown size',
  pendingTypes:'Types pending', pendingVariants:'Variants pending', stalls:'Stalls to date',
  loadedTypes:'Loaded types', cachedModels:'Cached models', gpuTextures:'GPU textures',
  type_wait:'Wait', type_prepare:'Prepare', type_load:'Load',
};
const name = (t:Text,key:string) => t(metricNames[key] ?? key);
const span = (b:PulseInterval) => '#'+b.firstFrame+(b.lastFrame===b.firstFrame?'':'–'+b.lastFrame);
const elapsed = (value:number) => value.toFixed(2)+' s';

function Jump({frame,nav}:{frame:number;nav:Navigation}) {
  return <StudioButton size="sm" disabled={nav.pending} onClick={()=>nav.inspect(frame)}>
    {nav.t('Inspect')} #{frame}<ArrowRight size={13}/>
  </StudioButton>;
}

function Trend({t,early,late,change,frames}:{t:Text;early:number|null;late:number|null;change:number|null;frames:number}) {
  return <>
    <div className="pulse-pair"><span>{t('Frame p95')} · {ms(early)} → {ms(late)}</span><b>Δ {delta(change)}</b></div>
    <small>{t('Frames per window')} {frames}</small>
  </>;
}

export function Timeline(nav:CaptureView) {
  const {t,data}=nav, {timeline:bins=[],budgetMs,endurance:e,frameHistory:h}=data;
  const [index,select]=useState(()=>Math.max(0,bins.findIndex(b=>b.worstFrame===data.summary.worstFrame)));
  const selected=bins[index], scale=Math.max(budgetMs,...bins.map(b=>b.ms));
  const graph=useRef<HTMLDivElement>(null);
  useEffect(()=>{
    const box=graph.current;
    if (box && bins.length)box.scrollLeft=box.scrollWidth*(index+0.5)/bins.length-box.clientWidth/2;
  },[bins.length]);
  return <>
    {selected ? <StudioSection title={t('Peak frame time by interval')} actions={<StudioBadge>{bins.length}</StudioBadge>}>
      <div className="pulse-scroll" ref={graph}>
        <div style={{minWidth:bins.length*9+'px'}}>
        <div className="pulse-timeline">
          {bins.map((b,i)=>{
            const title=span(b)+' · '+ms(b.ms)+' · '+t('Worst frame')+' #'+b.worstFrame;
            return <StudioButton key={b.firstFrame} variant="ghost" title={title} aria-label={title} aria-pressed={i===index}
              onClick={()=>select(i)}>
              <span className={'pulse-'+heat(b.ms,budgetMs)} style={{height:100*b.ms/scale+'%'}}/>
            </StudioButton>;
          })}
          <i aria-hidden="true" style={{bottom:100*budgetMs/scale+'%'}}/>
        </div>
        <div className="pulse-key">
          <span>#{bins[0].firstFrame}</span>
          <span>#{bins.at(-1)!.lastFrame}</span>
        </div>
        </div>
      </div>
      <div className="pulse-pair">
        <small>{t('Budget line')} {ms(budgetMs)}</small>
        <b>{t('Frames')} {span(selected)} · {ms(selected.ms)}</b>
        <Jump frame={selected.worstFrame} nav={nav}/>
      </div>
      <dl className="pulse-stats">
        <div><dt>{t('Over budget')}</dt><dd>{selected.overBudget} / {selected.frames}</dd></div>
        <div><dt>{t('GPU peak')}</dt><dd>{ms(selected.gpuMs)}</dd></div>
        <div><dt>{t('GPU samples')}</dt><dd>{selected.gpuSamples} / {selected.frames}</dd></div>
        {selected.memoryMetric && <div><dt>{name(t,selected.memoryMetric)} · {t('Peak')}</dt><dd>{bytes(selected.memoryBytes)} <small>n={selected.memorySamples}</small></dd></div>}
      </dl>
      <small>{t('Peaks in one interval can come from different frames.')}</small>
    </StudioSection> : <StudioEmptyState title={t('No intervals recorded')}/>}
    <div className="pulse-columns">
      {e && e.windowFrames>0 && <StudioSection title={t('Capture window')} actions={e.elapsedSeconds!=null?<StudioBadge>{elapsed(e.elapsedSeconds)}</StudioBadge>:undefined}>
        <Trend t={t} early={e.earlyP95Ms} late={e.lateP95Ms} change={e.deltaP95Ms} frames={e.windowFrames}/>
        <div><StudioBadge tone={e.sameObservedMix==null?'neutral':e.sameObservedMix?'success':'warning'}>
          {t(e.sameObservedMix==null?'Sample mix unknown':e.sameObservedMix?'Matching sample mix':'Sample mix differs')}
        </StudioBadge></div>
      </StudioSection>}
      {h && <StudioSection title={t('Full session')} actions={<StudioBadge>{elapsed(h.lastTime-h.firstTime)}</StudioBadge>}>
        <Trend t={t} early={h.firstP95Ms} late={h.lastP95Ms} change={h.deltaP95Ms} frames={h.windowFrames}/>
        <div><small>#{h.firstFrame}–{h.lastFrame} · {t('Frames')} {h.frames}</small></div>
      </StudioSection>}
    </div>
  </>;
}

function MemoryRow({label,m,nav,session=false}:{label:string;m:PulseMemory;nav:Navigation;session?:boolean}) {
  return <tr>
    <th>{name(nav.t,label)}</th><td>{m.samples}</td><td>{bytes(m.firstBytes)}</td><td>{bytes(m.lastBytes)}</td>
    <td>{bytes(m.deltaBytes,true)}</td><td>{bytes(m.peakBytes)}</td>
    <td>{session?'#'+m.peakFrame:<Jump frame={m.peakFrame} nav={nav}/>}</td>
  </tr>;
}

export function Resources(nav:CaptureView) {
  const {t,data}=nav, {memory={},memoryHistory:h,resources=[],streaming}=data;
  return <>
    <StudioSection title={t('Associated resources')} actions={<StudioBadge>{resources.length} / {data.coverage.resourceGroups ?? resources.length}</StudioBadge>}>
      {resources.length ? <div className="pulse-scroll"><table>
        <thead><tr><th>{t('Resource ID')}</th><th>{t('Worst frame')}</th><th>{t('Over budget')}</th>
          <th>{t('Excess time')}</th><th>{t('Host peak')}</th><th>{t('Samples')}</th></tr></thead>
        <tbody>{resources.map(r=><tr key={r.kind+':'+r.id}>
          <th>{r.id} · {name(t,r.kind)}</th><td><Jump frame={r.worstFrame} nav={nav}/></td>
          <td>{r.overBudget} / {r.frames}</td><td>{ms(r.lostMs)}</td><td>{ms(r.peakMs)}</td><td>{r.msSamples}</td>
        </tr>)}</tbody>
      </table></div> : <div><small>{t('No resource samples')}</small></div>}
      <small>{t('Excess time covers whole frames. Resources can overlap. An association does not establish a cause.')}</small>
    </StudioSection>
    {streaming && <StudioSection title={t('Streaming peaks')} actions={<StudioBadge>{streaming.samples}</StudioBadge>}>
      <dl className="pulse-stats">
        {Object.entries(streaming.peaks).map(([k,v])=>v==null?null:<div key={k}><dt>{name(t,k)}</dt><dd>{v}</dd></div>)}
        {streaming.stallSamples>0 && <div><dt>{t('New stalls')}</dt><dd>{streaming.stallDelta ?? '—'}</dd></div>}
      </dl>
    </StudioSection>}
    <StudioSection title={t('Memory')}>
      {h || Object.keys(memory).length ? <div className="pulse-scroll"><table>
        <thead><tr><th>{t('Metric')}</th><th>{t('Samples')}</th><th>{t('First sample')}</th><th>{t('Last sample')}</th>
          <th>Δ</th><th>{t('Peak')}</th><th>{t('Peak frame')}</th></tr></thead>
        <tbody>
          {!!Object.keys(memory).length && <tr><th colSpan={7}>{t('Capture window')}</th></tr>}
          {Object.entries(memory).map(([k,m])=><MemoryRow key={k} label={k} m={m} nav={nav}/>)}
          {h && <>
            <tr><th colSpan={7}>{t('Full session')} · #{h.firstFrame}–{h.lastFrame} · {elapsed(h.lastTime-h.firstTime)}</th></tr>
            <MemoryRow label={h.metric} m={h} nav={nav} session/>
          </>}
        </tbody>
      </table></div> : <small>{t('No memory samples')}</small>}
    </StudioSection>
  </>;
}

export function FrameContext({ctx,t}:{ctx:PulseFrame['ctx'];t:Text}) {
  const {pacing,resources,memory,streaming}=ctx;
  const metrics={...memory,...streaming};
  return <>
    {pacing && <StudioSection title={t('Outside host body')}>
      <div className="pulse-pair"><span>{t('Through endFrame')}</span><b>{ms(pacing.endFrameMs)}</b></div>
      <div className="pulse-pair"><span>{t('Until next host frame')}</span><b>{ms(pacing.nextFrameMs)}</b></div>
    </StudioSection>}
    {!!resources?.length && <StudioSection title={t('Associated resources')}>
      {resources.map((r,i)=><div className="pulse-pair" key={i}>
        <span>{r.id} · {name(t,r.kind)} {r.count!=null?'×'+r.count:''}</span><b>{ms(r.ms)}</b>
      </div>)}
      <small>{t('An association does not establish a cause.')}</small>
    </StudioSection>}
    {!!Object.keys(metrics).length && <StudioSection title={t('Memory and streaming')}>
      {Object.entries(metrics).map(([k,v])=><div className="pulse-pair" key={k}>
        <span>{name(t,k)}</span><b>{k.endsWith('Bytes')?bytes(v):v}</b>
      </div>)}
    </StudioSection>}
  </>;
}

export function Survey(nav:Navigation & {data:PulseSurvey;capture?:string}) {
  const {t,data,capture}=nav, {summary:s,lanes}=data;
  return <StudioSection title={t('Map survey')} actions={<StudioBadge>{s.fps} FPS</StudioBadge>}>
    <dl className="pulse-stats">
      <div><dt>{t('Lanes')}</dt><dd>{s.rows}</dd></div>
      <div><dt>{t('Frames')}</dt><dd>{s.frames}</dd></div>
      <div><dt>{t('Over budget')}</dt><dd>{s.overBudget} / {s.frames}</dd></div>
    </dl>
    <div className="pulse-scroll"><table>
      <thead><tr><th>{t('Lane')}</th><th>X → X</th><th>Z</th><th>{t('Peak')}</th><th>{t('Worst frame')}</th>
        <th>{t('Frame p95')}</th><th>{t('Over budget')}</th><th>{t('Excess time')}</th><th>SHA-256</th></tr></thead>
      <tbody>{lanes.map(l=>{
        const target=laneFrame(l,capture);
        return <tr key={l.row}>
          <th>{l.row}</th><td>{l.startX} → {l.endX}</td><td>{l.z}</td>
          <td className={'pulse-'+heat(l.peakMs,1000/s.fps)}>{ms(l.peakMs)}</td>
          <td>{target==null?'#'+l.worstFrame:<Jump frame={target} nav={nav}/>}</td>
          <td>{ms(l.p95Ms)}</td><td>{l.overBudget} / {l.frames}</td><td>{ms(l.lostMs)}</td>
          <td title={l.captureSha256}>{l.captureSha256.slice(0,8)}</td>
        </tr>;
      })}</tbody>
    </table></div>
    <small>{t('Inspect a lane by selecting its recording in AIVERSE_PULSE_CAPTURE before launching Studio.')}</small>
  </StudioSection>;
}

export function Experiment({data,t}:{data:PulseExperiment;t:Text}) {
  const {summary:s,runs}=data;
  return <>
    <StudioSection title={'ABBA · '+t(s.setting==='lod'?'Model LOD':s.setting==='textures'?'Texture detail':s.setting==='shadows'?'Shadows':'Post-processing')} actions={<StudioBadge>{t('Matching route')}</StudioBadge>}>
      <div className="pulse-scroll"><table>
        <thead><tr><th>{t('Run')}</th><th>{t('Level')}</th><th>{t('Frame p95')}</th><th>GPU p95</th><th>{t('GPU samples')}</th></tr></thead>
        <tbody>{runs.map(({variant:v,summary:r},i)=><tr key={i}>
          <th>#{i+1} · {v}</th><td>{v==='A'?s.a:s.b}</td><td>{ms(r.p95Ms)}</td>
          <td>{ms(r.gpuP95Ms)}</td><td>{r.gpuSamples} / {r.frames}</td>
        </tr>)}</tbody>
      </table></div>
    </StudioSection>
    {s.visual && <StudioSection title={t('Changed pixels (>16/255)')}>
      <p>A ↔ B · {s.visual.pairRatios.map(x=>(100*x).toFixed(2)+'%').join(' / ')}</p>
      <p>A ↔ A / B ↔ B · {s.visual.controlRatios.map(x=>(100*x).toFixed(2)+'%').join(' / ')}</p>
    </StudioSection>}
    <StudioSection title={t('Paired differences')}>
      <div className="pulse-scroll"><table>
        <thead><tr><th>A → B</th><th>Δ {t('Frame p95')}</th><th>Δ GPU p95</th></tr></thead>
        <tbody>{s.pairs.map(p=><tr key={p.baseline}>
          <th>#{p.baseline} → #{p.candidate}</th><td>{delta(p.deltaP95Ms)}</td><td>{delta(p.deltaGpuP95Ms)}</td>
        </tr>)}</tbody>
      </table></div>
      <div className="pulse-key">
        <b>{t('Repeat drift')} · Δ p95</b>
        <span>A #1 → #4 · {delta(s.control.aDeltaP95Ms)}</span>
        <span>B #2 → #3 · {delta(s.control.bDeltaP95Ms)}</span>
      </div>
      <small>{t('GPU differences require full coverage in both runs. These results are descriptive.')}</small>
    </StudioSection>
  </>;
}

export function Reproduction(nav:Navigation & {data:PulseReproduction;capture?:string}) {
  const {t,data,capture}=nav, {summary:s,runs,pairs}=data;
  return <StudioSection title={'ABBA · '+t(outcomes[s.status])} actions={<StudioBadge>{t('Matching route')}</StudioBadge>}>
    <div className="au-row">
      <StudioBadge>{t(s.mode==='camera'?'Camera replay':'Match and camera replay')}</StudioBadge>
      <span>{s.sameBuild?t('Same build')+' · '+data.clientSha256.slice(0,8):
        'A '+data.clientSha256.slice(0,8)+' → B '+data.candidateSha256.slice(0,8)}</span>
      <span>{t('Lane')} {s.row} · {t('Frame')} #{s.frame} · {ms(s.ms)}</span>
      {Number.isSafeInteger(s.tick) && <span>{t('Tick')} {s.tick}</span>}
      <span>{t('Budget line')} {ms(s.budgetMs)}</span>
      {capture===data.captureSha256 && <Jump frame={s.frame} nav={nav}/>}
    </div>
    <div className="pulse-scroll"><table>
      <thead><tr><th>{t('Run')}</th><th>{t('Frame')}</th><th>ms</th><th>{t('Frame p95')}</th><th>{t('Peak')}</th><th>SHA-256</th></tr></thead>
      <tbody>{runs.map((r,i)=><tr key={i}>
        <th>#{i+1} · {r.variant}</th><td>{r.captureSha256===capture?<Jump frame={r.frame} nav={nav}/>:'#'+r.frame}</td>
        <td className={'pulse-'+heat(r.ms,s.budgetMs)}>{ms(r.ms)}</td><td>{ms(r.p95Ms)}</td>
        <td>{ms(r.peakMs)}</td><td title={r.captureSha256}>{r.captureSha256.slice(0,8)}</td>
      </tr>)}</tbody>
    </table></div>
    <StudioSection title={t('Paired differences')}>
      {pairs.map(p=><div key={p.baseline} className="pulse-pair">
        <b>A #{p.baseline} → B #{p.candidate}</b><span>Δ {t('Frame')} {delta(p.deltaMs)}</span>
        <span>Δ p95 {delta(p.deltaP95Ms)}</span>
      </div>)}
      <small>{t('Maximum repeat drift')} · {ms(s.maxControlDeltaMs)}. {t('An association does not establish a cause.')}</small>
    </StudioSection>
  </StudioSection>;
}
