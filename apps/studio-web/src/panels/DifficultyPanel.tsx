import {useEffect, useRef, useState, type ReactNode} from 'react';
import {invoke} from '../bridge';
import {useLocale} from '../locale';
import {createPanelInput, StudioButton, StudioInput, StudioPanel, StudioSection, StudioTextarea} from '../ui';
import {options,changeMode, clearMeasurements, count, importSpec, initial, paint, percent, type Fit, type Pair, type Spec} from './difficulty';
import {DifficultyProfiles,parameterName} from './DifficultyProfiles';
import './DifficultyPanel.css';

import {DifficultyStudy, type CurveDocument as Document} from './DifficultyStudy';
type Translate = (en:string, ru:string)=>string;
const pct=(x:number)=>percent(x)+'%';
const rate=(n:number)=>Math.min(100,Math.max(0,n))/100;
const bounded=(n:number,max=1024)=>Math.min(max,Math.max(1,Math.round(n)));

async function operation<T>(project:string, name:string, params:Record<string,unknown>={}) {
  const reply=await invoke('studio.op',{op:'balance_curve_'+name,expectedProject:project,params});
  return reply.result as T;
}

function NumberField({label,value,set,max,min,increment}:{label:string;value:number;set:(n:number)=>void;max:number;min:number;increment:number}) {
  const [text,setText]=useState<string>();
  return <StudioInput type="number" aria-label={label} min={min} max={max} step={increment} value={text??value}
    onChange={e=>{
      const v=e.currentTarget.value;
      setText(v);
      if (v!=='' && Number.isFinite(Number(v))) set(Number(v));
    }} onBlur={()=>setText(undefined)}/>;
}

function Graph({spec,fit,edit,disabled,t}:{spec:Spec;fit?:Fit;edit:(s:Spec)=>void;disabled:boolean;t:Translate}) {
  const svg=useRef<SVGSVGElement>(null);
  const [ink,setInk]=useState<Spec>();
  const [width,setWidth]=useState(420);
  useEffect(()=>{
    const node=svg.current!;
    const size=new ResizeObserver(()=>setWidth(Math.max(180,node.clientWidth)));
    size.observe(node);
    return ()=>size.disconnect();
  },[]);
  const live=useRef({spec,edit});
  live.current={spec,edit};
  useEffect(()=>{
    const node=svg.current;
    if (!node || disabled) return;
    let stroke:{origin:Spec;draft:Spec;last:Pair}|undefined;
    const cancel=()=>{stroke=undefined;setInk(undefined);};
    const input=createPanelInput((method,params)=>invoke(method,params),{
      panel:'balance',viewport:'difficulty',gestureOnly:true,
      onCancel:cancel,onError:cancel,onEvents:events=>{
        for (const e of events) {
          if (e.kind==='dragCancel'||e.kind==='cancel') {cancel();continue;}
          const s=live.current.spec;
          if (stroke && stroke.origin!==s) cancel();
          const rect=node.getBoundingClientRect();
          const pos:Pair=[1+(e.x*width/rect.width-42)/(width-64)*(count(s)-1),(190-e.y*220/rect.height)/170];
          if (e.kind==='select') live.current.edit(paint(s,pos,pos));
          if (e.kind==='dragStart') stroke={origin:s,draft:s,last:pos};
          if (stroke && (e.kind==='drag'||e.kind==='dragEnd')) {
            stroke.draft=paint(stroke.draft,stroke.last,pos);
            stroke.last=pos;
            setInk(stroke.draft);
            if (e.kind==='dragEnd') { live.current.edit(stroke.draft);cancel(); }
          }
        }
      }
    });
    const detach=input.attach(node);
    return ()=>{detach();cancel();};
  },[disabled,width]);
  const s=ink??spec;
  const n=count(s);
  const x=(i:number)=>n===1?width/2:42+(width-64)*(i-1)/(n-1);
  const y=(p:number)=>190-170*p;
  const points=s.curve??s.rules!.map(([lo],i):Pair=>[i+1,lo]);
  const line=(pairs:Pair[])=>pairs.map(([i,p])=>x(i)+','+y(p)).join(' ');
  const high=s.rules?.map(([,hi],i):Pair=>[i+1,hi]);
  const ticks=[...new Set(width<320?[1,Math.ceil(n/2),n]:[1,Math.ceil(n/4),Math.ceil(n/2),Math.ceil(n*.75),n])];
  const target=t('Target','Цель'), observed=t('Bot matches','Матчи ботов');
  return <div className="dc-chart">
    <div className="dc-row"><strong>{t('Loss rate','Доля поражений')}</strong><span className="dc-goal">━ {target}</span>{fit && <span className="dc-measured">┄ {observed}</span>}</div>
    <svg ref={svg} role="img" aria-label={t('Loss rate by level','Доля поражений по уровням')} viewBox={`0 0 ${width} 220`} preserveAspectRatio="none">
      {[0,.25,.5,.75,1].map(p=><g key={p}><text x="35" y={y(p)+4} textAnchor="end">{pct(p)}</text>
        <line x1="42" x2={width-22} y1={y(p)} y2={y(p)}/></g>)}
      {ticks.map(i=><g key={i}><line x1={x(i)} x2={x(i)} y1="20" y2="190"/>
        <text x={x(i)} y="210" textAnchor="middle">{i}</text></g>)}
      <polygon className="dc-fill" points={line([...points,...(high?.slice().reverse()??[[n,0],[1,0]] as Pair[])])}/>
      <polyline points={line(points)}/>
      {high && <polyline points={line(high)}/>}
      {points.length<=48 && [...points,...(high??[])].map(([i,p],k)=><circle key={k} cx={x(i)} cy={y(p)} r="4"/>)}
      {!ink && fit && <g className="dc-results">
        <polyline points={line(fit.levels.map(l=>[l.level,l.lossRate]))}/>
        {n<=48 && fit.levels.map(l=><circle key={l.level} cx={x(l.level)} cy={y(l.lossRate)} r="3"/>)}
      </g>}
    </svg>
    <small>{t('Draw across levels or edit the numbers below.','Рисуйте по уровням или меняйте числа ниже.')}</small>
  </div>;
}

function Heatmap({fit,t}:{fit:Fit;t:Translate}) {
  const [picked,pick]=useState(1);
  const row=fit.levels[Math.min(picked,fit.levels.length)-1];
  if(!row)return null;
  const labels={target:t('On target','В цели'),near:t('Within 5 pp','До 5 п. п.'),hard:t('Too hard','Сложно'),
    easy:t('Too easy','Легко'),sensitive:t('Build sensitive','Зависит от прокачки'),unknown:t('Indistinguishable','Нет различий')};
  const settings=row.preset?fit.settings?.[row.preset]:undefined;
  const visible=new Set(fit.levels.map(r=>r.heat??'unknown'));
  return <section className="dc-heat">
    <div className="dc-row"><strong>{t('Difficulty heatmap','Тепловая карта')}</strong>
      <small>{t('Levels','Уровней')} · {fit.levels.length}</small></div>
    <div className="dc-cells">{fit.levels.map(r=>{
      const label=labels[r.heat??'unknown'];
      return <StudioButton key={r.level} size="sm" data-heat={r.heat??'unknown'} aria-pressed={row===r}
        title={label} aria-label={t('Level ','Уровень ')+r.level+' · '+label} onClick={()=>pick(r.level)}>{r.level}</StudioButton>;
    })}</div>
    <div className="dc-row dc-legend">{Object.entries(labels).filter(([id])=>[...visible].some(v=>v===id)).map(([id,label])=>
      <small key={id}><i data-heat={id}/>{label}</small>)}</div>
    <div className="dc-focus" aria-live="polite">
      <strong>{t('Level','Уровень')} {row.level} · {labels[row.heat??'unknown']}</strong>
      <p>{t('Target','Цель')} {[...new Set(row.target.map(pct))].join('–')} · {t('Measured','Факт')} {pct(row.lossRate)} · Δ {row.deviation>0?'+':''}{percent(row.deviation)} {t('pp','п. п.')}</p>
      {row.matches!==undefined&&<p>{t('Losses','Поражения')} {row.losses} / {row.matches}
        {row.matches<20&&<> · {t('Small sample','Малая выборка')}</>}</p>}
      {row.comparisonDelta!==undefined&&<p>{t('Hero Lv.','Герой ур.')} {row.comparisonLevel} · {pct(row.lossRate+row.comparisonDelta)} · Δ {percent(row.comparisonDelta)} {t('pp','п. п.')}</p>}
      {row.preset&&<strong>{row.preset}</strong>}
      {settings&&<div className="dc-row">{options.map(key=>settings[key]!==undefined&&
        <span key={key}>{parameterName(key,t)} <b>{settings[key]}</b></span>)}</div>}
    </div>
    {visible.has('sensitive')&&<small>{t('A second hero level changed the observed loss rate by at least 20 pp.',
      'При смене уровня героя доля поражений изменилась минимум на 20 п. п.')}</small>}
  </section>;
}

export default function DifficultyPanel({project,advanced}:{project:string;advanced:ReactNode}) {
  const locale=useLocale();
  const t:Translate=(en,ru)=>locale==='ru'?ru:en;
  const [doc,setDoc]=useState<Document>();
  const [draft,setDraft]=useState(initial);
  const [past,setPast]=useState<Spec[]>([]), [future,setFuture]=useState<Spec[]>([]);
  const [result,setResult]=useState<{spec:Spec;fit:Fit}>();
  const [busy,setBusy]=useState(false), [error,setError]=useState(''), [source,setSource]=useState('');
  const [tools,showTools]=useState(false), [confirm,setConfirm]=useState(false);
  const fit=result?.spec===draft?result.fit:undefined;
  const dirty=JSON.stringify(doc?.spec??initial())!==JSON.stringify(draft);
  const check=(spec:Spec)=>operation<Fit>(project,'preview',{spec});
  function edit(next:Spec) {
    setPast(p=>[...p.slice(-49),draft]);setFuture([]);setDraft(next);setConfirm(false);setError('');
  }
  async function request(task:()=>Promise<void>) {
    setBusy(true);setError('');setConfirm(false);
    try {await task();} catch(e){setError(String(e));} finally {setBusy(false);}
  }
  function load() {
    void request(async()=>{
      const saved=await operation<Document>(project,'get');
      if (saved.spec) await check(saved.spec);
      setDoc(saved);setDraft(saved.spec??initial());setPast([]);setFuture([]);
    });
  }
  useEffect(()=>{if(project) load();},[project]);
  useEffect(()=>{
    if (!doc) return;
    let ignore=false;
    const timer=setTimeout(()=>void check(draft).then(fit=>{
      if(!ignore) setResult({spec:draft,fit});
    }).catch(e=>{if(!ignore) setError(String(e));}),220);
    return ()=>{ignore=true;clearTimeout(timer);};
  },[draft,doc]);
  const rows=draft.curve??draft.rules!;
  const presets=draft.presets;
  const step=Math.max(0,presets.length-1);
  const number=(label:string,value:number,set:(n:number)=>void,max=2147483647,min=0,increment=1)=>
    <NumberField {...{label,value,set,max,min,increment}}/>;
  const button=(label:string,action:()=>void,disabled=false)=><StudioButton size="sm" disabled={disabled||busy} onClick={action}>{label}</StudioButton>;
  const updateRows=(next:Pair[])=>edit(draft.curve?{...draft,curve:next}:{...draft,rules:next});
  const misses=fit?.levels.filter(l=>!l.inRange).length;
  const flat=fit?.warnings.includes('identicalLossRates');
  const toggle=button(tools?t('Difficulty','Сложность'):t('Other tools','Другие инструменты'),()=>showTools(!tools));
  if (tools || !project) return <div className="dc-tools">{project && toggle}{advanced}</div>;
  return <StudioPanel title={t('Difficulty','Сложность')} actions={toggle} className="dc-panel"
    footer={<div className="dc-row">
      <StudioButton size="sm" variant="primary" loading={busy} disabled={!fit||flat||!dirty||!!doc?.experiment||doc?.canRollback} onClick={()=>request(async()=>{
        const saved=await operation<Document>(project,'set',{spec:draft,expectedVersion:doc?.version});
        setDoc(saved);setDraft(saved.spec??initial());
      })}>{draft.presets.length?t('Apply to project','Применить к проекту'):t('Save targets','Сохранить цели')}</StudioButton>
      <span role="status">{dirty?t('Unsaved','Есть изменения'):doc?.spec?t('Saved','Сохранено'):''}</span>
      {button(confirm?t('Discard changes','Сбросить правки'):t('Reload','Перечитать'),()=>dirty&&!confirm?setConfirm(true):load())}
    </div>}>
    {error && <div role="alert">{error}</div>}
    <fieldset disabled={busy||!doc}>
      <div className="dc-row">
        <strong>{draft.curve?t('Curve','Кривая'):t('Ranges','Диапазоны')}</strong>
        {button(draft.curve?t('Use ±5 pp','Задать ±5 п. п.'):t('Use midpoints','Взять середины'),()=>{
          if (fit) edit(changeMode(draft,fit.levels));
          else void request(async()=>edit(changeMode(draft,(await check(draft)).levels)));
        },!fit && !!presets.length)}
        {button(t('Undo','Отменить'),()=>{setFuture([draft,...future]);setDraft(past.at(-1)!);setPast(past.slice(0,-1));setError('');},!past.length)}
        {button(t('Redo','Повторить'),()=>{setPast([...past,draft]);setDraft(future[0]);setFuture(future.slice(1));setError('');},!future.length)}
      </div>
      <DifficultyProfiles key={project} {...{project,edit,operation,t,number}} s={draft}/>
      <Graph spec={draft} fit={presets.length?fit:undefined} edit={edit} disabled={busy||!doc} t={t}/>
      {fit&&presets.length>0&&<Heatmap fit={fit} t={t}/>}
      {doc&&<DifficultyStudy key={'study-'+project} {...{doc,project,operation,request,dirty,draft,edit,number,t}} saved={value=>{
        setDoc(value);setDraft(value.spec??initial());setPast([]);setFuture([]);
      }}/>}
      <StudioSection title={draft.curve?t('Control points','Точки кривой'):t('Allowed loss rates','Допустимые границы')}>
        <div className="dc-list">
          {rows.map(([a,b],i)=>{
            const set=(pair:Pair)=>updateRows(rows.map((r,j)=>i===j?pair:r));
            return <div className="dc-point" key={i}>
              {draft.curve ? <label>{t('Level','Уровень')}{number('№',a,v=>set([i===0?1:Math.max(rows[i-1][0]+1,Math.min((rows[i+1]?.[0]??1025)-1,bounded(v))),b]),i===0?1:1024,1)}</label>
                : <label>#{i+1} min % {number('min %',percent(a),v=>set([Math.min(rate(v),b),b]),100,0,.1)}</label>}
              <label>{draft.curve?t('Target %','Цель %'):'max %'}{number('%',percent(b),v=>set([a,Math.max(draft.curve?0:a,rate(v))]),100,0,.1)}</label>
              {button('−',()=>updateRows(rows.filter((_,j)=>i!==j)),rows.length===1||!!draft.curve&&i===0)}
            </div>;
          })}
        </div>
        {button(t('Add level','Добавить уровень'),()=>updateRows([...rows,draft.curve?[count(draft)+1,rows.at(-1)![1]]:[...rows.at(-1)!]]),count(draft)>=1024)}
      </StudioSection>
      <StudioSection title={t('Measured presets','Результаты матчей')}>
        {!presets.length && <p>{t('Add match counts or import a calibration report.','Добавьте результаты матчей или загрузите отчёт калибровки.')}</p>}
        <div className="dc-list">{presets.map((p,i)=>{
          const update=(patch:Partial<typeof p>)=>edit({...draft,presets:presets.map((old,j)=>j===i?{...p,...patch}:old)});
          return <fieldset key={i} className="dc-sample" disabled={!!draft.tuning||!!p.comparison}>
            <label>ID<StudioInput disabled={!!draft.cohorts?.length} maxLength={64} value={p.id} onChange={e=>update({id:e.target.value})}/></label>
            <label>{t('Losses','Поражения')}{number(t('Losses','Поражения'),p.losses,v=>update({losses:v,starts:undefined}),p.matches)}</label>
            <label>{t('Matches','Матчи')}{number(t('Matches','Матчи'),p.matches,v=>update({matches:v,starts:undefined}),2147483647,1)}</label>
            {button('−',()=>edit(presets.length===1?clearMeasurements(draft):{...draft,presets:presets.filter((_,j)=>j!==i),maxStep:Math.min(draft.maxStep??step,Math.max(0,step-1))}),!!draft.cohorts?.length)}
          </fieldset>;
        })}</div>
        <div className="dc-row">
          {button(t('Add preset','Добавить набор'),()=>edit({...draft,presets:[...presets,{id:'p'+(presets.length+1),matches:0,losses:0}],maxStep:presets.length===1?1:draft.maxStep}),presets.length>=32||!!draft.cohorts?.length||!!draft.tuning||!!presets[0]?.comparison)}
          {presets.length>0&&button(t('Clear measurements','Очистить замеры'),()=>edit(clearMeasurements(draft)))}
          {step>0 && <label>{t('Max step','Макс. шаг')}{number('Δ',draft.maxStep??step,v=>edit({...draft,maxStep:Math.max(0,Math.min(step,Math.round(v)))}),step)}</label>}
        </div>
        <details><summary>{t('Import JSON','Импорт JSON')}</summary>
          <StudioTextarea aria-label="JSON" rows={4} value={source} placeholder="curve.py · JSON" onChange={e=>setSource(e.target.value)}/>
          {button(t('Validate and load','Проверить и загрузить'),()=>request(async()=>{
            const next=importSpec(JSON.parse(source),draft);
            await check(next);edit(next);setSource('');
          }),!source.trim())}
        </details>
      </StudioSection>
      {fit && presets.length>0 && <StudioSection title={t('Level plan','План уровней')}>
        {flat && <p role="alert">{t('Identical rates. No preset selected.','Доли поражений совпадают. Набор не выбран.')}</p>}
        {fit.warnings.includes('oppositeStartOutcomes') && <p role="alert">{t('Results reverse when sides swap.','После смены сторон исходы противоположны.')}</p>}
        <p>{t('Outside target','Вне цели')} · {misses} / {fit.levels.length}</p>
        <div className="dc-list"><table><thead><tr><th>№</th><th>ID</th><th>{t('Target','Цель')}</th><th>{t('Result','Факт')}</th><th>Δ</th></tr></thead>
          <tbody>{fit.levels.map(l=><tr key={l.level}><td>{l.level}{l.profile&&' · '+l.profile}{l.heroLevel&&' · '+t('Lv. ','ур. ')+l.heroLevel}</td><td>{l.preset??'—'}</td>
            <td>{[...new Set(l.target.map(pct))].join('–')}</td><td>{pct(l.lossRate)}</td>
            <td className={l.inRange?'dc-goal':'dc-measured'}>{l.deviation>0?'+':''}{percent(l.deviation)}</td></tr>)}</tbody>
        </table></div>
      </StudioSection>}
    </fieldset>
  </StudioPanel>;
}
